# astra_rmw 模块详细设计

> 状态：M3 契约冻结稿（后端 ABI v1）。本文与实现不一致时以本文为准，改实现前先改本文。
> 上游契约：`docs/00-system-architecture.md` §3（依赖矩阵）、§5（错误模型）、§7（线程模型）、§11（扩展点）；
> `docs/02-wire-protocol.md` §2（信封 IDL）、§3（topic 与 schema 校验）、§6（QoS 映射）、§8（版本演进）；
> `docs/03-decisions.md` D2（rmw 不得依赖 astra_logging）、D6（契约先于实现）。
> 评审顺序：§1 边界 → §3 对外契约 → §6 扩展点不变量 → §7 测试 → §8 可执行验收命令。

## 1. 定位与边界

### 1.1 一句话定位

`astra_rmw` 是 Astra 与底层通信实现之间的**唯一**边界：它冻结 Participant / Publisher / Subscription /
WaitSet / GuardCondition / QoS / 发现 / 错误的抽象接口，定义"后端可插拔"的插件 ABI 与注册表，
并提供**所有后端都必须通过的后端契约测试套件**。

### 1.2 做什么（5 条）

| 编号 | 职责                                                | 落点                                                                                                            |
|----|---------------------------------------------------|---------------------------------------------------------------------------------------------------------------|
| R1 | 冻结通信抽象接口与错误模型（`Result` + `ErrorCode`）             | `include/astra/rmw/{types,qos,publisher,subscription,wait_set,guard_condition,participant}.hpp`               |
| R2 | 定义后端插件 ABI（三个 C 符号 + `kBackendAbiVersion`）与进程内注册表 | `backend.hpp`、`backend_registry.hpp`、`src/backend_registry.cc`                                                |
| R3 | 提供线协议信封的**唯一一份** IDL 副本（不生成代码、不链接 DDS）            | `include/astra/rmw/dds/wire_message.idl`                                                                      |
| R4 | 提供后端契约测试套件（gtest 参数化）与进程内参考后端                     | `testing/backend_contract.hpp`（在 `include/` 之外，不安装）+ `src/backend_contract.cc` + `test/fake_backend.{hpp,cc}` |
| R5 | 只通过 `LogSink` 注入点暴露诊断，自身不打日志、不打印                  | `log_sink.hpp`                                                                                                |

### 1.3 不做什么（防职责膨胀）

1. **不实现任何 DDS 细节**：不出现 `dds_`/`eprosima::`/`org::eclipse` 符号，不链接任何 DDS SDK；
   Cyclone/Fast DDS 各自由 `astra_rmw_<vendor>_cpp` 以插件形式实现（`docs/00` §11）。
2. **不做类型序列化**：拿到的永远是 `SerializedMessage` 的字节；`payload` 对本模块与所有后端都是不透明字节，
   类型识别（`type_name`/`schema_hash`）由 `astra_typesupport` 产生、由本模块原样搬运。
3. **不做 executor / 回调调度**：只有 `WaitSet` 的阻塞等待与 `GuardCondition` 的边沿唤醒，没有线程池、
   没有回调注册、没有 callback group。谁在哪个线程执行用户代码由 `astra_rcl` 决定（`docs/00` §7）。
4. **不做日志实现**：不依赖 `astra_logging`（D2），未安装 `LogSink` 时后端**静默**，故障只经 `Result` 上报。
5. **不做服务 / client / 录制 / 安全**：v1 只冻结 pub/sub 通路；`<service>_request`/`<service>_reply` 的命名规则
   （`docs/02` §3）已在线协议里预留，接口留到引入 service 的下一个 ABI 版本。

### 1.4 依赖规则（与 `docs/00` §3 对齐）

| 允许               | 用途                                                     | 禁止                                                           |
|------------------|--------------------------------------------------------|--------------------------------------------------------------|
| `astra::rcutils` | `shared_library`（dlopen/dlclose）与线程局部 error state      | `astra_logging`、`astra_typesupport`、`astra_clock`、任何 DDS SDK |
| C++17 标准库        | 容器、字符串、`std::mutex`/`std::condition_variable`（仅注册表与测试） | gtest（只在测试目标与 build-tree 专用的 `astra_rmw_contract_testing` 里） |
| 系统 API           | `dlopen`/`dlsym`/`dlclose`（经 rcutils 封装，不直接调用）         | `printf`/`fprintf`/`std::cerr` 等直接输出                         |

```text
astra_rmw -> astra_rcutils -> C++ 标准库 / POSIX dl
astra_rmw <- astra_rcl、astra_rmw_<vendor>_cpp（依赖方向单一，反向不允许）
```

`astra_rmw` 之所以连 `astra_typesupport` 都不依赖：`docs/00` §3 只允许"仅抽象的 typesupport"，
而 v1 需要的只是两个字符串（`type_name`/`schema_hash`），把它们定义成本模块的普通字段比引入一个
模块依赖更省，也让插件可以被第三方在没有 typesupport 的进程里复用。

## 2. 依赖

### 2.1 依赖清单

| 依赖                 | 传递方式                                                                   | 具体用途                                                                                                                                        | 若不满足                                                   |
|--------------------|------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------|
| `astra::rcutils`   | `PUBLIC`（公共头不 include 它，但它是本模块的基础设施依赖，链接期需要）                           | `astra_rcutils_shared_library_{init,load,get_symbol,unload,fini}`、`astra_rcutils_get_error_state`（把 dlopen/dlsym 的失败文本搬进 `Result::message`） | 本模块无法构建                                                |
| `Threads::Threads` | `PRIVATE`                                                              | `BackendRegistry` 内部 `std::mutex`；单例的 thread-safe 静态初始化                                                                                     | 允许构建，但注册表在多线程下不可用                                      |
| `${CMAKE_DL_LIBS}` | `PRIVATE`                                                              | `dlopen` 家族的链接期依赖（rcutils 已封装，本模块不直接调用）                                                                                                     | `LoadLibrary` 链接失败                                     |
| gtest              | **仅** `ASTRA_BUILD_TESTS` 下的 `astra_rmw_contract_testing` 与 5 个测试可执行文件 | 契约套件与单测                                                                                                                                     | 库本身不受影响；该目标**既不安装也不进 `astraTargets` 导出集**，生产包里不会出现测试依赖 |

### 2.2 为什么不是 logging、不是 typesupport

- **不是 logging**（D2）：后端插件会被第三方复用；若 rmw 链接 logging，日志后端的任何变化都会逼 DDS 插件重编，
  而插件是跨厂商、跨版本的二进制边界。替代方案是注入点 `LogSink`（§3.4），由 `astra_rcl`（允许依赖 logging）
  在 `Init()` 时注册转发实现。
- **不是 typesupport**：本模块不需要知道 Protobuf；它只知道"有一个类型名和一个 schema hash"。
  这条边界让 `astra_rmw` 可以在没有 protobuf 的环境里被单独构建与测试（本模块只依赖 rcutils 就是证据）。

### 2.3 依赖方向图

```text
astra_rcl ──────────────┐
                        ├──> astra_rmw ──> astra_rcutils ──> C++17 / POSIX
astra_rmw_<vendor>_cpp ─┤
astra_rmw_fastrtps_cpp ─┘
```

### 2.4 本模块不得被谁依赖 / 不得依赖谁

没有任何模块禁止依赖 `astra_rmw`（它是 rcl 与所有后端的基础）；但**本模块不得依赖**任何运行期模块，
也不得在公共头里出现 `astra_rcl`/`astra_rclcpp`/`dds` 的名字。检查方式见 §7.4。

## 3. 对外接口契约

### 3.0 通用约定（对全部头文件生效）

1. **命名空间**：`astra::rmw`；测试套件在 `astra::rmw::testing`；参考后端在 `astra::rmw::fake`（仅测试）。
2. **头文件自包含**：`include/` 下的 10 个 `.hpp` 每个都能被单独编译（`astra_add_header_check` 生成 10 个 TU 强制）；
   第 11 个测试头 `testing/backend_contract.hpp` 在 `src/backend_contract.cc` 里是**首个** include，同样自包含。
3. **错误前缀**：所有失败 `Result::message` 形如 `"astra_rmw: <Class>::<Method>: <detail>"`；
   参考后端用 `"astra_rmw: fake_backend: ..."`，真实后端用 `"astra_rmw_cyclonedds: ..."`（`docs/00` §5）。
4. **不抛异常**：虚函数不抛；唯一的 `try/catch` 在 `LoadLibrary`（插件构造函数可能抛）与注册表的
   容器分配失败处，且都转成 `Result`。不 `abort`、不 `exit`。
5. **头文件不定义全局状态**：无单例静态成员，唯一进程级状态是 `BackendRegistry::Instance()` 的函数局部静态。
6. **ABI 规则**：虚函数顺序、结构体布局、插件三符号一起构成本模块的 ABI。新增虚函数必须**追加到末尾**，
   并在同一次提交里把 `kBackendAbiVersion` 加一；`LoadLibrary` 会拒绝版本不符的插件。
7. **确定性的"最后手段"**：所有 `*out` 参数在失败时被置 `nullptr`；所有布尔输出在失败时被置 `false`。

### 3.1 头文件清单

| 头文件                                                 | 自包含        | 内容                                                                               | 实现                                                                                                |
|-----------------------------------------------------|------------|----------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------|
| `include/astra/rmw/types.hpp`                       | 是          | `SerializedMessage`、`ErrorCode`、`Result`、`TopicNameAndType`、`EndpointCounts`、`ParticipantInfo`、`EndpointInfo`、`kBackendAbiVersion` | `src/types.cc`                                                                                    |
| `include/astra/rmw/qos.hpp`                         | 是          | `Reliability`、`Durability`、`History`、`Liveliness`、`Qos`、`operator==`、`IsValid`   | `src/qos.cc`                                                                                      |
| `include/astra/rmw/log_sink.hpp`                    | 是          | `LogSink`                                                                        | 纯结构体，无 `.cc`                                                                                      |
| `include/astra/rmw/publisher.hpp`                   | 是          | `Publisher`                                                                      | `src/publisher.cc`（仅虚析构）                                                                          |
| `include/astra/rmw/subscription.hpp`                | 是          | `Subscription`                                                                   | `src/subscription.cc`                                                                             |
| `include/astra/rmw/wait_set.hpp`                    | 是          | `WaitSet`                                                                        | `src/wait_set.cc`                                                                                 |
| `include/astra/rmw/guard_condition.hpp`             | 是          | `GuardCondition`                                                                 | `src/guard_condition.cc`                                                                          |
| `include/astra/rmw/participant.hpp`                 | 是          | `Participant`                                                                    | `src/participant.cc`                                                                              |
| `include/astra/rmw/backend.hpp`                     | 是          | `Backend`、`BackendOptions`                                                       | `src/backend.cc`                                                                                  |
| `include/astra/rmw/backend_registry.hpp`            | 是          | `BackendRegistry`、插件三符号、三个函数指针别名                                                 | `src/backend_registry.cc`                                                                         |
| `testing/backend_contract.hpp`（**在 `include/` 之外**） | 是（需 gtest） | `BackendFactory`、`BackendContractTest`                                           | `src/backend_contract.cc`（编译进 build-tree 专用的 `astra_rmw_contract_testing`，不进 `astra_rmw`、不安装、不导出） |
| `include/astra/rmw/dds/wire_message.idl`            | 非头文件       | 线协议信封（原样落盘 `docs/02` §2）                                                         | 不需要实现                                                                                             |

> `testing/backend_contract.hpp` 是**测试工件**：它 `#include <gtest/gtest.h>`，不属于后端 ABI，
> 只允许被测试目标包含；`astra_rmw` 库本身从不包含它（因此插件永远不需要 gtest）。
> 它**故意放在 `include/` 之外**：`astra_add_module` 会 `install(DIRECTORY include/ ...)`，
> 放进去就等于把 gtest 依赖塞进用户的生产包。需要它的目标通过 build-tree 专用 target
> `astra_rmw_contract_testing`（OBJECT，`target_include_directories` 指向模块目录与仓库根，
> `PUBLIC` 链接 `astra::rmw` + `GTest::gtest`）拿到包含路径，写作
> `#include "astra_rmw/testing/backend_contract.hpp"`。该 target 不 `install`、不进 `astraTargets`。

### 3.2 `types.hpp`——信封、错误与结果

```cpp
struct SerializedMessage {           // 一条待发/已收的消息
  std::string type_name;             // 必填，Protobuf 全限定名
  std::string schema_hash;           // 必填，32 位小写十六进制
  std::vector<std::uint8_t> payload; // 可为空（空消息的合法编码），字节内可含 NUL
  std::int64_t sequence_number{0};   // 发布者内单调递增，0 = 未设置
  std::int64_t stamp_sec{0};         // 发布时刻秒
  std::uint32_t stamp_nanosec{0};    // 纳秒部分，[0, 1e9)
};
```

不变量：

- `type_name` 与 `schema_hash` 必须非空，否则 `Publisher::Publish` 返回 `kInvalidArgument`；
  后端**不校验** 32 位十六进制格式（那是 `astra_typesupport`/`astra_idl` 的职责），只做相等比较。
- `payload` 是任意字节：后端不得当 C 字符串处理（契约用例 b 的样本里故意含 `0x00` 与 `0xFF`）。
- 所有权：`Publish(const&)` 借用、`Take(SerializedMessage*)` 拷贝；后端在调用返回后不得持有引用。

```cpp
enum class ErrorCode { kOk, kInvalidArgument, kNotInitialized, kAlreadyExists, kNotFound,
                       kQosIncompatible, kSchemaMismatch, kProtocolVersionMismatch,
                       kSerializeFailed, kDeserializeFailed, kBackendFailure,
                       kUnsupported, kTimeout };   // kOk == 0，值初始化即成功

struct Result {
  ErrorCode code{ErrorCode::kOk};
  std::string message;
  explicit operator bool() const noexcept;      // 仅 kOk 为 true
  static Result Ok();                           // code=kOk, message 空
  static Result Error(ErrorCode, std::string);  // 失败 + 可定位 message
  const char* code_name() const;                // "kQosIncompatible" 等，越界为 "kUnknown"
};
```

- **前置条件**：无（值语义）。
- **后置条件**：`Error()` 的 `message` 非空且带模块前缀；`Ok()` 的 `message` 为空。
- **错误路径**：本类型不失败；`code_name()` 永不返回 `nullptr`。
- **`kTimeout` 的语义例外**：`WaitSet::Wait` 用 `kTimeout` 表示**正常**的超时到期（不是故障），
  因此调用方做超时判断时必须比较 `code`，不能只看 `operator bool`。这条例外只此一处。
- **零漂移保证**：`src/types.cc` 里 `kErrorCodeNames[]` 与枚举由 `static_assert` 对齐，
  新增错误码忘了加名字时**编译失败**（`docs/03` D6 的机制化落实）。

```cpp
struct TopicNameAndType { std::string name; std::string type_name; std::string schema_hash; };
constexpr std::uint32_t kBackendAbiVersion = 2;   // 1 = 首个冻结版本；2 = 追加三个图查询（§3.11）
```

- `name` 是**用户态** topic 名（`/vehicle/state`），不是厂商编码后的 `astra__vehicle__state`，
  这样调用方可以直接与自己传给 `CreatePublisher` 的字符串比较（`docs/02` §3 的命名规则是后端的内部事）。
- `schema_hash` 允许为空，仅表示"后端此刻还学不到"（`docs/02` §7 的缓存缺失场景）。

图查询的另外三个返回值（ABI 2，语义见 §3.11）：

```cpp
struct EndpointCounts {                     // topic 在域内的端点数量
  std::size_t publishers{0};                // 写者
  std::size_t subscribers{0};               // 读者
};

struct ParticipantInfo {                    // 域内的一个 participant
  std::string guid;                         // 不透明、域内唯一；只定义相等与稳定性
};

struct EndpointInfo {                       // topic 的一个端点
  std::string guid;                         // 端点身份（DDS GUID 的文本形式）
  bool is_publisher{false};                 // true = 写者，false = 读者
  std::string type_name;                    // 该端点承载的**业务类型**；学不到时为空
  std::string schema_hash;                  // 该业务类型的 schema hash；没有时为空
};
```

`EndpointInfo::type_name` 是这四个结构里唯一带业务类型的地方，也是"单信封线协议"必须
付的代价：DDS 侧每个端点/主题的 `type_name` 都是 `astra::dds::WireMessage`，业务类型名
只能由端点自己在发现数据里报出来（§3.11 第 3 条）。

### 3.3 `qos.hpp`——六个维度与合法性

`Reliability{kReliable,kBestEffort}`、`Durability{kVolatile,kTransientLocal}`、
`History{kKeepLast,kKeepAll}`、`Liveliness{kAutomatic,kManualByTopic}`。

```cpp
struct Qos {
  Reliability reliability{kReliable};
  Durability durability{kVolatile};
  History history{kKeepLast};
  std::uint32_t depth{10};              // 仅 kKeepLast 有意义
  std::int64_t deadline_ns{0};          // 0 = 不检测
  std::int64_t lifespan_ns{0};          // 0 = 无限
  Liveliness liveliness{kAutomatic};
  std::int64_t liveliness_lease_ns{0};  // 0 = 厂商默认
};
bool operator==(const Qos&, const Qos&);        // 逐字段
bool IsValid(const Qos&, std::string* error);   // error 可空
```

`IsValid` 的判定（唯一实现，`src/qos.cc`）：

| 输入                               | 结果       | `*error`                                        |
|----------------------------------|----------|-------------------------------------------------|
| `history==kKeepLast && depth==0` | false    | `Qos: history is kKeepLast but depth is 0`      |
| `deadline_ns < 0`                | false    | `Qos: deadline_ns must not be negative`         |
| `lifespan_ns < 0`                | false    | `Qos: lifespan_ns must not be negative`         |
| `liveliness_lease_ns < 0`        | false    | `Qos: liveliness_lease_ns must not be negative` |
| `history==kKeepAll && depth==0`  | **true** | 清空                                              |
| 其它                               | true     | 清空                                              |

为什么 `kKeepLast + depth==0` 非法：厂商 QoS 里 `KEEP_LAST` 的 `depth` 必须 ≥ 1，
传 0 时 Cyclone/Fast DDS 会各自"猜"一个值或直接拒绝 —— 这会让同一份 `Qos` 在两个后端上有两种结果，
破坏 `docs/02` §6 要求的"逐行可校验映射"。在进入后端之前拒绝，错误就只有一个来源。

### 3.4 `log_sink.hpp`——唯一诊断通道

```cpp
struct LogSink {
  void (*log)(void* user_data, int level, const char* message) = nullptr;  // 可空 = 未安装
  void* user_data = nullptr;
};
```

- `level`：`0=debug, 1=info, 2=warning, 3=error`（数值是契约，文案不是）。
- 调用约定：由**产生诊断的那个线程同步调用**，且**不持锁**（后端必须先解锁再调，避免回调重入死锁）；
  `message` 只在本次调用内有效。
- 未安装时后端**完全静默**（`docs/00` §3.1、D2），参考后端的 `WithoutASinkDroppedSamplesStaySilent` 用例守住这条。
- 后端**不得**自己 `printf`/`fprintf`/`std::cerr`。证明方式见 §7.4（源码静态检查 + LogSink 用例）。

### 3.5 实体接口——五个类，逐符号

```cpp
class Publisher {                                  // src/publisher.cc: ~Publisher()
 public:
  virtual ~Publisher();
  virtual Result Publish(const SerializedMessage&) = 0;
  virtual std::size_t MatchedSubscriptions() const = 0;
  virtual const std::string& TopicName() const = 0;
  virtual const Qos& GetQos() const = 0;
};

class Subscription {                               // src/subscription.cc
 public:
  virtual ~Subscription();
  virtual Result Take(SerializedMessage*, bool* taken, bool* has_more) = 0;  // 非阻塞
  virtual std::size_t MatchedPublishers() const = 0;
  virtual const std::string& TopicName() const = 0;
  virtual const std::string& ExpectedTypeName() const = 0;
  virtual const std::string& ExpectedSchemaHash() const = 0;
  virtual const Qos& GetQos() const = 0;                       // 读者侧 QoS，原值
};

class WaitSet {                                    // src/wait_set.cc
 public:
  virtual ~WaitSet();
  virtual Result AddSubscription(Subscription*) = 0;
  virtual Result AddGuardCondition(GuardCondition*) = 0;
  virtual Result Wait(std::int64_t timeout_ns, std::size_t* ready_count) = 0;  // <0 = 无限
  virtual Result Wake() = 0;
};

class GuardCondition {                             // src/guard_condition.cc
 public:
  virtual ~GuardCondition();
  virtual Result Trigger() = 0;
  virtual bool TakeTrigger() = 0;
};

class Participant {                                // src/participant.cc
 public:
  virtual ~Participant();
  virtual Result CreatePublisher(const std::string& topic, const std::string& type_name,
                                 const std::string& schema_hash, const Qos& qos,
                                 std::unique_ptr<Publisher>* out) = 0;
  virtual Result CreateSubscription(const std::string& topic, const std::string& type_name,
                                    const std::string& schema_hash, const Qos& qos,
                                    std::size_t capacity,
                                    std::unique_ptr<Subscription>* out) = 0;
  virtual Result CreateWaitSet(std::unique_ptr<WaitSet>* out) = 0;
  virtual Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) = 0;
  virtual Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const = 0;  // 真实图，§3.11
  virtual const std::string& Domain() const = 0;
  // ABI 2 追加，顺序在 Domain() 之后（§6.3）：
  virtual Result CountEndpoints(const std::string& topic, EndpointCounts* counts) const;   // 默认 kUnsupported
  virtual Result GetParticipants(std::vector<ParticipantInfo>* out) const;                 // 默认 kUnsupported
  virtual Result GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const;  // 默认 kUnsupported
};
```

逐函数的契约：

| 函数                                                                                               | 前置               | 后置 / 输出                                                                              | 错误路径                                                                                                              |
|--------------------------------------------------------------------------------------------------|------------------|--------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------|
| `Publisher::Publish`                                                                             | 消息 identity 非空   | 已投递或（无匹配订阅时）不阻塞地丢弃                                                                   | `kInvalidArgument` 空 identity、`kNotInitialized` participant/backend 已销毁、`kQosIncompatible`、`kBackendFailure`      |
| `Publisher::MatchedSubscriptions`                                                                | —                | 当前匹配数快照，可为 0                                                                         | 无（不失败）                                                                                                            |
| `Publisher::TopicName` / `GetQos`                                                                | —                | 创建时给定值，**在 participant 销毁后仍有效**（对象自有数据）                                              | 无                                                                                                                 |
| `Subscription::Take`                                                                             | 三个输出指针非空         | 取到样本 → `taken=true`；队列空 → `Ok()` 且 `taken=false`；`has_more` 表示队列还剩样本                 | `kInvalidArgument` null 指针、`kNotInitialized`；失败时 `taken=false, has_more=false`                                    |
| `Subscription::MatchedPublishers`                                                                | —                | 匹配数快照                                                                                | 无                                                                                                                 |
| `Subscription::ExpectedTypeName` / `ExpectedSchemaHash`                                          | —                | 创建时给定的期望身份；不匹配的样本被丢弃（`docs/02` §3）                                                   | 无                                                                                                                 |
| `Subscription::GetQos`                                                                           | —                | 创建时传入的读者 QoS，逐字段原值返回（`capacity` 只会被后端向上取整，**不得**改写 `Qos`）                            | 无                                                                                                                 |
| `WaitSet::AddSubscription` / `AddGuardCondition`                                                 | 实体非空且属于同一后端      | 进入监视集合                                                                               | `kInvalidArgument` null/异后端实体、`kAlreadyExists` 重复注册、`kNotInitialized`                                             |
| `WaitSet::Wait`                                                                                  | `ready_count` 非空 | 有实体就绪或 `Wake()` → `Ok()` 且 `*ready_count` 为就绪实体数；超时 → `kTimeout` 且 `*ready_count==0` | `kInvalidArgument` null、`kNotInitialized`（含阻塞期间被销毁）                                                               |
| `WaitSet::Wake`                                                                                  | —                | 让并发（或下一次）`Wait` 立即返回；**不丢失**：先 Wake 后 Wait 也立即返回                                     | `kNotInitialized`                                                                                                 |
| `GuardCondition::Trigger`                                                                        | —                | 置位并唤醒所有监视它的 WaitSet；边沿语义（两次 Trigger = 一个待消费触发）                                       | `kNotInitialized`                                                                                                 |
| `GuardCondition::TakeTrigger`                                                                    | —                | 消费一个待处理触发                                                                            | 不失败：无可消费或已销毁时返回 false                                                                                             |
| `Participant::CreatePublisher` / `CreateSubscription` / `CreateWaitSet` / `CreateGuardCondition` | `out` 非空         | `*out` 为对象或 `nullptr`                                                                | `kInvalidArgument`（空 identity、非法 QoS、`capacity==0`、null out）、`kNotInitialized`、`kAlreadyExists`、`kBackendFailure` |
| `Participant::GetTopicNamesAndTypes`                                                             | `out` 非空         | 先 `clear()` 再填入**域内全部 topic**（跨 participant、跨进程，§3.11）                              | `kInvalidArgument`、`kNotInitialized`、`kUnsupported`、`kBackendFailure`                                              |
| `Participant::CountEndpoints`                                                                    | `counts` 非空、topic 非空 | 该 topic 的写者/读者数量；不在图里 → 两个 0（**不是** `kNotFound`）                                    | `kInvalidArgument`、`kNotInitialized`、`kUnsupported`、`kBackendFailure`                                             |
| `Participant::GetParticipants`                                                                   | `out` 非空         | 域内每个 participant 的 guid，含自己；顺序不保证                                                       | `kInvalidArgument`、`kNotInitialized`、`kUnsupported`、`kBackendFailure`                                             |
| `Participant::GetEndpointInfo`                                                                   | `out` 非空、topic 非空 | 该 topic 的每个端点：guid、读写、业务类型名与 schema hash；无端点 → 空 vector                                | `kInvalidArgument`、`kNotInitialized`、`kUnsupported`、`kBackendFailure`                                             |
| `Participant::Domain`                                                                            | —                | `BackendOptions::domain` 的副本，生命周期内稳定                                                 | 无                                                                                                                 |

> **订阅端 QoS 是 v1 的一部分，不是可选项。** DDS 匹配会比较读写两端的 reliability / durability /
> history / deadline：读者若静默回落到后端默认值，reliable 写者配默认 best-effort 读者会被判**不兼容**，
> 表现为"订阅收不到数据但没有任何报错"——正是 `docs/00` §8 禁止的静默降级。因此
> `CreateSubscription` 必须携带读者 QoS，`Subscription::GetQos()` 返回其原值以便诊断；
> 非法 QoS（`kKeepLast+depth==0`、负 deadline/lifespan/lease）→ `kInvalidArgument`，
> `capacity==0` 同样拒绝，两者都由契约用例 `InvalidArgumentsAreRejected` 与
> `SubscriptionQosIsHonoured` 断言。

### 3.6 `backend.hpp`——后端生命周期

```cpp
class Backend {                                     // src/backend.cc
 public:
  virtual ~Backend();
  virtual const char* Name() const = 0;             // 非空，注册表键
  virtual Result Init(const struct BackendOptions&) = 0;
  virtual Result Shutdown() = 0;
  virtual Result CreateParticipant(std::unique_ptr<Participant>* out) = 0;
  virtual bool IsInitialized() const = 0;
};

struct BackendOptions {                             // 冻结布局
  std::string domain{"0"};
  LogSink log_sink{};
};
```

- `Init`：**幂等**——已初始化时再次调用返回 `Ok()` 且不改变状态；`Shutdown` 后再次 `Init` 是全新初始化。
  错误：`kInvalidArgument`（domain 不可用）、`kAlreadyExists`、`kUnsupported`、`kBackendFailure`。
- `Shutdown`：幂等；已销毁的 participant 之后调用其任何操作返回 `kNotInitialized`，对象仍可安全析构。
- `CreateParticipant`：未 `Init` 或已 `Shutdown` → `kNotInitialized`（**不得崩溃**，契约用例 a）。
- `Name()` 可在任何时刻调用（包括 `Init` 前），因为注册表在 `Init` 之前就要用它当键。

### 3.7 `backend_registry.hpp`——插件 ABI 与注册表

插件必须导出的三个 `extern "C"` 符号（`backend_registry.hpp` 里已声明，后端只需定义）：

```cpp
astra::rmw::Backend* astra_rmw_backend_create(void);
void                 astra_rmw_backend_destroy(astra::rmw::Backend*);
std::uint32_t        astra_rmw_backend_abi_version(void);   // 必须返回 kBackendAbiVersion
```

对应的函数指针别名：`BackendCreateFunction`、`BackendDestroyFunction`、`BackendAbiVersionFunction`。

```cpp
class BackendRegistry {                                  // src/backend_registry.cc
 public:
  static BackendRegistry& Instance();
  Result Register(std::string name, std::unique_ptr<Backend> backend);
  Result LoadLibrary(const std::string& path);
  Backend* Find(std::string_view name);
  std::vector<std::string> Names() const;
  Result UnloadAll();
  BackendRegistry(const BackendRegistry&) = delete;      // 单例，不可拷贝
  BackendRegistry& operator=(const BackendRegistry&) = delete;
  // private: BackendRegistry(); ~BackendRegistry(); struct Impl; std::unique_ptr<Impl> impl_;
};
```

| 函数            | 语义                                                   | 错误                                                                                                                                                                                |
|---------------|------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `Register`    | 接管一个已构造后端，键为 `name`                                  | `kInvalidArgument`（空名/null 后端）、`kAlreadyExists`；失败时后端仍由调用方的 `unique_ptr` 销毁（不泄漏）                                                                                                  |
| `LoadLibrary` | dlopen → 解析三符号 → 校验 ABI → `create()` → 按 `Name()` 注册 | `kInvalidArgument` 空路径、`kNotFound` dlopen 失败（message 含路径与 loader 文本）、`kBackendFailure` 缺符号 / create 返回空或抛异常、`kProtocolVersionMismatch` ABI 不符（message 含两个版本号）、`kAlreadyExists` 重名 |
| `Find`        | 返回裸指针，**在下一次 Register/LoadLibrary/UnloadAll 之前有效**   | 无（找不到返回 `nullptr`）                                                                                                                                                                |
| `Names`       | 已排序的名字快照                                             | 无                                                                                                                                                                                 |
| `UnloadAll`   | 逐个：`Shutdown`（若已初始化）→ 销毁后端对象 → `dlclose`             | 整体不失败；第一个关闭失败的库写入 message，其余继续关闭；空注册表返回 `Ok()`                                                                                                                                    |

**顺序是硬要求**：后端对象由插件里的 `new` 构造，其 vtable 与析构代码都在 `.so` 里，
所以"先销毁对象、再关闭映射"不可颠倒；反过来会执行已卸载内存中的代码。

**失败不泄漏句柄**：`LoadLibrary` 用 RAII 包装 `astra_rcutils_shared_library_t`（`LoadedLibrary`），
任何早退路径都会走到析构 → `astra_rcutils_shared_library_fini` → `dlclose`。
这是"类型性质"而不是"每条路径各自的正确性"，因此不可能漏一条分支（§7.5 有运行时证据）。

### 3.8 `dds/wire_message.idl`——唯一副本

```idl
module astra { module dds {
  @final
  struct WireMessage {
    octet          version_major;
    octet          version_minor;
    string         type_name;
    string         schema_hash;
    octet          flags;
    int64          sequence_number;
    int64          stamp_sec;
    uint32         stamp_nanosec;
    sequence<octet> payload;
  };
};};
```

- 本模块**只提供文件**：不生成代码、不链接 DDS、不做 CDR 编解码。两个后端各自用本厂商工具从这一份文件生成。
- **`@final` 必须显式写死**：Cyclone `idlc` 在不声明扩展性时会告警"默认 final，但未来可能改为 appendable"；
  若某厂商某版本真的改了默认值，CDR 是否带 DHEADER 就变了，两个后端会**编译都通过却悄悄不互通**。
  把 `@final` 落在 IDL 里，默认值再变也与本协议无关（`docs/02` §2 已同步）。
- 字段顺序即声明顺序，只允许在末尾追加并升 `version_minor`（`docs/02` §8）；`version_major` 不等必须丢弃 +
  `kProtocolVersionMismatch`。

### 3.9 线程安全声明

| 对象                                                 | 可从多线程并发调用 | 只能单线程             | 说明                                   |
|----------------------------------------------------|-----------|-------------------|--------------------------------------|
| `BackendRegistry` 全部方法                             | 是         | —                 | 内部 `std::mutex`；`Find` 的裸指针有效期见 §3.7 |
| `Backend::Name` / `IsInitialized`                  | 是         | —                 | `IsInitialized` 为 const 且实现需同步       |
| `Backend::Init` / `Shutdown` / `CreateParticipant` | 是         | —                 | 实现方负责同步（参考后端用一把锁）                    |
| `Participant::Create*` / `GetTopicNamesAndTypes` / `CountEndpoints` / `GetParticipants` / `GetEndpointInfo` | 是         | —                 | 同上；图查询允许与 `Create*` 并发（工具线程查图、应用线程建实体，§3.11） |
| `Publisher::Publish` / `Subscription::Take`        | 不同对象可并发   | 同一对象同时只能有一个调用方    | 热路径不加内部锁，顺序由调用方保证                    |
| `Publisher` / `Subscription` 的 const 访问器           | 是         | —                 | 只读自有数据                               |
| `WaitSet::Wait`                                    | 否         | 每个 WaitSet 一个等待线程 | `Wake()` 可从任意线程调用（这是它的存在意义）          |
| `GuardCondition::Trigger` / `TakeTrigger`          | 是         | —                 | 边沿状态在实现内部同步                          |

**后端线程约束（`docs/00` §7）**：后端**不得**在 DDS 内部线程里调用用户代码。允许做的事只有两件：
把样本**入队**、**唤醒** WaitSet。用户代码（回调）由 `astra_rcl` 的 executor 在 `spin` 线程执行。
参考后端在这一点上是模板：`Publish` 持锁入队 + 通知条件变量，解锁后才调用 `LogSink`。

### 3.10 公开符号与实现的一一对应

`nm -C --defined-only build-rmw/astra_rmw/libastra_rmw.a | grep ' T '` 去重后的 `astra::rmw` 符号（**22 个**）：

| #  | 符号                                                                             | 定义位置                      | §3 出处                 |
|----|--------------------------------------------------------------------------------|---------------------------|-----------------------|
| 1  | `astra::rmw::Result::Ok()`                                                     | `src/types.cc`            | §3.2                  |
| 2  | `astra::rmw::Result::Error(ErrorCode, std::string)`                            | `src/types.cc`            | §3.2                  |
| 3  | `astra::rmw::Result::code_name() const`                                        | `src/types.cc`            | §3.2                  |
| 4  | `astra::rmw::operator==(Qos const&, Qos const&)`                               | `src/qos.cc`              | §3.3                  |
| 5  | `astra::rmw::IsValid(Qos const&, std::string*)`                                | `src/qos.cc`              | §3.3                  |
| 6  | `astra::rmw::Publisher::~Publisher()`                                          | `src/publisher.cc`        | §3.5                  |
| 7  | `astra::rmw::Subscription::~Subscription()`                                    | `src/subscription.cc`     | §3.5                  |
| 8  | `astra::rmw::WaitSet::~WaitSet()`                                              | `src/wait_set.cc`         | §3.5                  |
| 9  | `astra::rmw::GuardCondition::~GuardCondition()`                                | `src/guard_condition.cc`  | §3.5                  |
| 10 | `astra::rmw::Participant::~Participant()`                                      | `src/participant.cc`      | §3.5                  |
| 11 | `astra::rmw::Backend::~Backend()`                                              | `src/backend.cc`          | §3.6                  |
| 12 | `astra::rmw::BackendRegistry::Instance()`                                      | `src/backend_registry.cc` | §3.7                  |
| 13 | `astra::rmw::BackendRegistry::Register(std::string, std::unique_ptr<Backend>)` | `src/backend_registry.cc` | §3.7                  |
| 14 | `astra::rmw::BackendRegistry::LoadLibrary(std::string const&)`                 | `src/backend_registry.cc` | §3.7                  |
| 15 | `astra::rmw::BackendRegistry::Find(std::string_view)`                          | `src/backend_registry.cc` | §3.7                  |
| 16 | `astra::rmw::BackendRegistry::Names() const`                                   | `src/backend_registry.cc` | §3.7                  |
| 17 | `astra::rmw::BackendRegistry::UnloadAll()`                                     | `src/backend_registry.cc` | §3.7                  |
| 18 | `astra::rmw::BackendRegistry::BackendRegistry()`                               | `src/backend_registry.cc` | §3.7（私有构造）            |
| 19 | `astra::rmw::BackendRegistry::~BackendRegistry()`                              | `src/backend_registry.cc` | §3.7（析构内 `UnloadAll`） |
| 20 | `astra::rmw::Participant::CountEndpoints(std::string const&, EndpointCounts*) const` | `src/participant.cc` | §3.11（默认实现 kUnsupported） |
| 21 | `astra::rmw::Participant::GetParticipants(std::vector<ParticipantInfo>*) const`      | `src/participant.cc` | §3.11（默认实现 kUnsupported） |
| 22 | `astra::rmw::Participant::GetEndpointInfo(std::string const&, std::vector<EndpointInfo>*) const` | `src/participant.cc` | §3.11（默认实现 kUnsupported） |

其余公开名字都是**头内联或纯数据**（不需要也不应产生符号）：`Result::operator bool`、`Qos`、
`SerializedMessage`、`TopicNameAndType`、`EndpointCounts`、`ParticipantInfo`、`EndpointInfo`、
`LogSink`、`BackendOptions`、`kBackendAbiVersion`、
三个插件符号的**声明**、三个函数指针别名。纯虚函数（如 `Subscription::GetQos`）只占 vtable 槽位，
也不产生符号。ABI 2 的三个图查询默认实现是**非纯虚**函数，所以它们各有符号（20–22）；
这正是"后端可以不支持图查询"能在链接期成立的原因。**虚函数一律在 `.cc` 里定义**（不做纯头内联），
这样每个类的 vtable 只有一个发出点，插件与宿主对同一份 vtable 布局达成一致。

### 3.11 图查询——域内的真实拓扑

四类查询（ABI 2 起；`GetTopicNamesAndTypes` 只是**语义**变了，签名不变）：

| 查询                       | 回答的问题                              | 数据来源                              |
|--------------------------|----------------------------------|----------------------------------|
| `GetTopicNamesAndTypes`   | 域里现在有哪些 topic，业务类型是什么             | 厂商发现数据（DDS builtin topic），见后端子文档 |
| `CountEndpoints`         | 某个 topic 有几个写者、几个读者               | 同上                               |
| `GetParticipants`        | 域里有哪些 participant（只给 guid）        | 同上                               |
| `GetEndpointInfo`        | 某个 topic 的每个端点分别承载什么业务类型/schema  | 同上，加上"端点自报的身份"                   |

**D11 的历史限制已经撤销。** ABI 1 的实现把 `GetTopicNamesAndTypes` 定义为"本 participant 的进程内
登记表"，因为当时的后端没有图枚举能力；ABI 2 要求它是**真实图**：本 participant 的、
同进程其它 participant 的、以及**其它进程**的 topic 都在里面。接口文档（`participant.hpp`）与
各后端文档都是这条语义，谁再用登记表实现它，就是在声明自己只能看见自己。

**语义边界（可判定，不靠"应该"）**

1. **范围**：一个 DDS 域。跨 participant、跨进程；不跨域，也不含"曾经存在过"的历史。
2. **成员资格**：一个 topic 在图中，当且仅当此刻至少有一个端点（写者或读者）承载它；
   最后一个端点销毁后它离开图。发现是异步的，因此**所有**可见性/消失断言都写成带截止时间的轮询：
   本模块对后端的硬要求是 2 s 内（契约用例 `GraphQueryFollowsAnotherParticipant` 与
   `TopicNamesAndTypesAreReported` 就是这么断言的）。
3. **业务类型名不在 DDS 图里**。这是单信封线协议（`docs/02` §1/D1）的直接代价：DDS 侧每个
   topic 与端点的 `type_name` 永远是 `astra::dds::WireMessage`。业务类型名因此只有两个来源：

   1. **端点自报的端点身份**——本版本 Cyclone 后端把它写进标准 DDS `USER_DATA` QoS，
      随发现传播（`docs/design/astra_rmw_cyclonedds_cpp.md` §3.5）。`EndpointInfo::type_name`/
      `schema_hash` 与 `GetTopicNamesAndTypes` 的对应字段都从这里来。
   2. **偷看信封 payload**——rmw 层**不做**：后端不解码 payload（`docs/02` §4），图查询在
      `Take` 之外没有任何样本通道。

   两条都拿不到时（peer 是别的中间件、或是手写的 DDS writer，没写端点身份），图只能如实报告
   **厂商类型名**——也就是信封类型名——并把 `schema_hash` 留空。这不是降级失败，而是可观测的
   事实：文档、`EndpointInfo` 的注释与 `GraphQuery.FallsBackToTheEnvelopeTypeForAPeerWithoutIdentity`
   用例都这么说。
4. **不提供**节点名、命名空间、PID：那是 rclcpp 的 `discovery_info` topic 的事（ROS 2 的`rmw_node_info`
   同理），放进 rmw 层就是把两层的职责搅在一起。`ParticipantInfo` 只有一个 guid。
5. **没有历史的图查询**：四个函数都是"此刻的快照"，不排队、不阻塞、不订阅事件。需要事件流的
   调用方自己做差集（或者用 `WaitSet` 等样本，两件事互不相干）。
6. **后端可以不支持**：`astra_rmw` 为三个新查询提供默认实现，一律返回
   `kUnsupported`（message 说明是哪个后端在哪一层缺能力）。这样一个早于本版本的后端仍然可编译、
   可加载，而不会被强迫假装知道域里有什么——`astra_rmw_fastrtps_cpp` 当前就落在这一档，
   契约套件的图查询用例对它 `GTEST_SKIP`（§7.2）。
7. **失败的形状**与其它接口一致：`kInvalidArgument`（null 输出、空 topic）、`kNotInitialized`
   （participant/backend 已销毁）、`kUnsupported`、`kBackendFailure`（厂商读失败，message 指名
   是哪个 builtin topic 读不出来）。`CountEndpoints` 与 `GetEndpointInfo` 对"不存在的 topic"
   返回 0 计数 / 空 vector——对图查询来说"那里没有东西"是答案，不是错误。

**线程模型**：图查询可以与 `Create*` 并发调用（工具线程查图、应用线程建实体）。后端实现要么
在既有的 participant 锁内完成读取（Cyclone 的做法：读的是 builtin reader 的本地缓存，不碰网络、
不跑在 DDS 回调线程上），要么自己维护快照；**不允许**把用户代码放进 DDS 线程（§3.9 的后端线程约束）。

**参考后端**（`test/fake_backend.cc`）同样按新语义实现：图由**活着的端点**推导，所以
"销毁后从图里消失"在参考后端上也是可判定的——契约套件的图查询用例因此在没有任何 DDS 的情况下
也有意义。

## 4. 内部结构

### 4.1 文件划分

| 文件                                                                                                              | 职责                                                        | 依赖                                          |
|-----------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------|---------------------------------------------|
| `src/types.cc`                                                                                                  | `Result` 三个函数 + `kErrorCodeNames` 与枚举的 `static_assert` 对齐 | 仅标准库                                        |
| `src/qos.cc`                                                                                                    | `operator==`、`IsValid` 的唯一实现                              | 仅标准库                                        |
| `src/publisher.cc` / `subscription.cc` / `wait_set.cc` / `guard_condition.cc` / `participant.cc` / `backend.cc` | 每个接口一个虚析构定义（vtable 锚点）                                    | 对应头                                         |
| `src/backend_registry.cc`                                                                                       | 单例、条目表、`LoadLibrary` 全流程、`UnloadAll` 顺序、RAII 库句柄          | rcutils `shared_library` + `error_handling` |
| `src/backend_contract.cc`                                                                                       | 13 个 `TEST_P` + 夹具实现（编译进 `astra_rmw_contract_testing`）    | gtest + 全部接口头                               |
| `test/fake_backend.hpp` / `.cc`                                                                                 | 进程内参考后端（`Hub` 单锁模型）                                       | 仅接口头                                        |
| `test/plugins/*.cc`                                                                                             | 三个插件夹具：正常 / ABI+1 / 缺 `abi_version`                       | `minimal_backend.hpp`                       |

### 4.2 关键算法

**(1) `LoadLibrary` 的分步与每步的错误码**

```text
path 空?                                        -> kInvalidArgument
library = make_shared<LoadedLibrary>()          // RAII：本函数任何早退都会 fini
library->Init()                                 -> kBackendFailure
library->Load(path)                             -> kNotFound（message: path + dlerror 文本）
dlsym("astra_rmw_backend_create")               -> kBackendFailure
dlsym("astra_rmw_backend_destroy")              -> kBackendFailure
dlsym("astra_rmw_backend_abi_version")          -> kBackendFailure
abi_version() != kBackendAbiVersion             -> kProtocolVersionMismatch（含两个版本号）
backend = create()（异常 -> kBackendFailure）    -> create()==nullptr 时 kBackendFailure
backend->Name() 空                              -> kBackendFailure（先 destroy，再关库）
查重名                                          -> kAlreadyExists（先 destroy，再关库）
insert{name, backend, destroy, library}         // 对象 + 它的 .so 句柄一起入库
```

易错点（实现里都有对应注释）：`insert` 期间**不把库句柄放进条目**，因为 `std::map` 的插入可能抛
`bad_alloc`，而临时条目的析构会 `dlclose` —— 那会在后端对象仍存活时卸载它的代码。
句柄只在插入成功之后才移交给条目（`shared_ptr` 移动是 `noexcept`）。

**(2) `UnloadAll` 的顺序**

```text
lock; entries.swap(drained); unlock        // 持锁时间最短，销毁过程不占锁
for entry in drained:                      // 按 name 字典序，确定性
    if entry.backend->IsInitialized(): entry.backend->Shutdown()   // 忽略结果
    entry.destroy(entry.backend) 或 delete entry.backend
    if entry.library: entry.library->Unload()                     // 现在才 dlclose
第一个 dlclose 失败 -> 记入 message，其余继续
```

**(3) 错误码映射（rcutils → rmw）**

| rcutils 返回                     | rmw `ErrorCode`   | message 里的定位信息                                  |
|--------------------------------|-------------------|-------------------------------------------------|
| `ASTRA_RCUTILS_RET_OK`         | `kOk`             | —                                               |
| load 失败（`RET_ERROR`）           | `kNotFound`       | `cannot load '<path>': <dlopen 文本>`             |
| get_symbol 失败（`RET_NOT_FOUND`） | `kBackendFailure` | `'<path>' does not export <symbol>: <dlsym 文本>` |
| init/fini 失败                   | `kBackendFailure` | `cannot initialize the library handle: <文本>`    |

### 4.3 生命周期与状态机

```text
Backend:  Created ──Init()──> Initialized ──Shutdown()──> ShutDown
             ^                    │  │                       │
             │                    │  └──Init()（幂等，保持 Initialized）
             └────────────────────┴──── Init()（重新初始化）──┘

Participant: Alive ──析构──> Invalid
   其创建的 Publisher/Subscription/WaitSet/GuardCondition 变为 stale：
   可失败方法 -> kNotInitialized；const 访问器 -> 仍返回创建时的值；析构 -> 成功且不重复释放。

Backend 状态与实体的关系：
   Backend::Shutdown() 之后，已存在的实体的可失败方法同样返回 kNotInitialized
   （实体自身的对象内存仍由调用方持有，销毁安全）。
```

### 4.4 参考后端的结构（`test/fake_backend.cc`）

```text
Hub（一实例一份，std::mutex 保护全部字段）
 ├─ domain / log_sink / initialized
 ├─ topics: map<name, TopicNameAndType>
 ├─ subscriptions / publishers / wait_sets: 裸指针登记表（析构时自行注销）
 ├─ warned_topics: set<name>          // schema 告警"每 topic 只报一次"
 └─ dropped_samples: 计数

LifeToken{ atomic<bool> alive }        // participant 与它的所有实体共享，析构即翻转
```

一把锁 + 每 WaitSet 一个 `condition_variable`：等待原语直接以 Hub 的锁为互斥量，
发布者持锁时 `notify_all` 不需要第二把锁，因此**不存在锁顺序问题**（`FakeWaitSet::Wait` 用
`condition_.wait_until(lock, deadline, predicate)`，predicate 检查数据/触发/销毁/唤醒四种就绪源）。

## 5. 失败与边界

### 5.1 失败返回契约

| 场景                                             | 行为                                                                 |
|------------------------------------------------|--------------------------------------------------------------------|
| 参数非法（null out、空 identity、`capacity==0`、非法 QoS） | `kInvalidArgument` + 指明字段名；`*out` 置 `nullptr`                      |
| 未 `Init` / 已 `Shutdown` / participant 已销毁      | `kNotInitialized`，**绝不崩溃**（契约用例 a、h）                               |
| 重名注册 / 重复注册 WaitSet 实体                         | `kAlreadyExists`                                                   |
| 插件缺符号 / create 返回空 / create 抛异常                | `kBackendFailure`，异常被捕获并转成 message                                 |
| ABI 版本不符                                       | `kProtocolVersionMismatch`，message 含 reported 与 required 两个版本      |
| schema/type 不匹配的样本                             | 丢弃，不进队列（`Take` 返回 `Ok()` 且 `taken=false`），经 `LogSink` 每 topic 告警一次 |
| `Wait` 到期                                      | `kTimeout` + `*ready_count==0`（正常结果，不是故障）                          |
| 内存分配失败（注册表容器）                                  | `kBackendFailure` + message，不泄漏已构造对象与已打开句柄                         |
| 插件构造函数抛出的任意异常                                  | `std::exception` 与 `...` 两路都捕获，转 `kBackendFailure`                 |

**关于 `kSchemaMismatch` 为何不由 `Take` 返回**：`docs/02` §3 要求"接收端丢弃并置错误事件
`rmw::ErrorCode::kSchemaMismatch`"。在 v1 的接口里，丢弃是**后端内部事件**（样本根本没进队列），
而 `Take` 是"队列空/非空"的无状态查询——让它为一个从未属于调用方的样本返回错误，会把
"没有数据"和"数据被丢弃"混淆，且契约用例 d 明确要求 `*taken=false`。因此 `kSchemaMismatch` 的
观测面是 **LogSink 告警（每 topic 一次）+ 后端的丢弃计数**，而不是 `Take` 的返回码；
该枚举值保留给"上层主动做身份校验"的 API（service / introspection 引入时）。

### 5.2 析构顺序矩阵

| # | 顺序                           | 结果                                                    | 由谁守住                                  |
|---|------------------------------|-------------------------------------------------------|---------------------------------------|
| 1 | 实体先销毁，再销毁 participant        | 正常；participant 不持有悬垂指针                                | 契约用例 b、g（用例结束时局部变量自然析构）               |
| 2 | **先销毁 participant，实体仍存活**    | 实体变 stale：可失败方法 `kNotInitialized`，const 访问器仍有效；实体析构安全 | 契约用例 h                                |
| 3 | 先销毁 WaitSet，再销毁它监视的实体        | 正常；实体析构时从登记表/监视表注销                                    | 契约用例 h + 参考后端析构                       |
| 4 | 先销毁被监视实体，WaitSet 仍存活         | 正常；实体析构时把自身从每个 WaitSet 的监视列表移除                        | 参考后端 dtor；契约用例 h 的反向顺序                |
| 5 | `Shutdown` 先于 participant 析构 | 正常；`Shutdown` 幂等，participant 析构只清自身                   | 契约用例 a、h                              |
| 6 | `UnloadAll` 时仍有后端对象          | 注册表先 `Shutdown`（若已初始化）再销毁对象，最后 `dlclose`              | `src/backend_registry.cc` + ASAN 泄漏检查 |
| 7 | 进程退出（注册表静态析构）                | 析构函数调用 `UnloadAll`，因此不存在"退出后仍映射的插件"                   | `~BackendRegistry`                    |

### 5.3 幂等性

| 操作                            | 重复调用                                        |
|-------------------------------|---------------------------------------------|
| `Backend::Init`               | `Ok()`，状态不变                                 |
| `Backend::Shutdown`           | `Ok()`                                      |
| `BackendRegistry::UnloadAll`  | `Ok()`（空注册表）                                |
| 实体析构（`unique_ptr::reset` 两次）  | 第二次是空操作                                     |
| `WaitSet::Wake`               | `Ok()`；多次 Wake 不会累积多个"伪就绪"（下一次 `Wait` 消费一次） |
| `GuardCondition::TakeTrigger` | 消费一次后返回 false（不报错）                          |

### 5.4 边界输入速查

| 输入                                         | 期望                                                                          |
|--------------------------------------------|-----------------------------------------------------------------------------|
| `CreatePublisher(..., nullptr)`            | `kInvalidArgument`                                                          |
| `CreateSubscription(..., qos, 0, &out)`    | `kInvalidArgument`（合法 QoS 也不行）                                              |
| `CreateSubscription(..., 非法 qos, 8, &out)` | `kInvalidArgument`（`kKeepLast+depth=0` / 负 deadline / 负 lifespan / 负 lease） |
| `Take(nullptr, &t, &h)`                    | `kInvalidArgument`，不改动其它输出                                                  |
| `Wait(0, &n)`                              | 轮询一次：有就绪 → `Ok`；无 → `kTimeout`（立即返回）                                        |
| `Wait(-1, &n)`                             | 永久阻塞，只有就绪 / `Wake` / 销毁能返回                                                  |
| `IsValid(qos, nullptr)`                    | 允许（不需要理由字符串）                                                                |
| `Qos{depth=0, history=kKeepAll}`           | 合法                                                                          |
| `LoadLibrary("")`                          | `kInvalidArgument`（不触碰 dlopen）                                              |

### 5.5 后端实现者的三条红线

1. **不得在 DDS 线程里调用用户代码**：listener 只做"入队 + 唤醒"（§3.9）。
2. **不得自己打印**：诊断只能走 `LogSink`；未安装就静默。
3. **不得让异常/abort 穿过接口**：厂商错误码映射成 `ErrorCode`，message 带厂商文本与模块前缀。

## 6. 扩展点

### 6.1 新增一个 DDS 后端（**不改本模块任何代码**）

1. 新建目录 `astra_rmw_<vendor>_cpp/`：实现 `Backend` / `Participant` / `Publisher` / `Subscription` /
   `WaitSet` / `GuardCondition` 六个派生类；只链接 `astra::rmw` + 厂商 SDK（`docs/00` §11）。
2. 在该模块的一个 `.cc` 里定义三个插件符号（`backend_registry.hpp` 的注释里有完整模板）。
3. 从 `include/astra/rmw/dds/wire_message.idl` 生成信封代码（构建目录内，不提交、不安装）。
4. 在它自己的 `test/` 里加一行实例化：

   ```cpp
   #include "astra_rmw/testing/backend_contract.hpp"   // 由 astra_rmw_contract_testing 提供包含路径

   using astra::rmw::testing::BackendContractTest;

   INSTANTIATE_TEST_SUITE_P(CycloneDds, BackendContractTest,
                            ::testing::Values(cyclone_backend_factory));
   ```

   该后端模块在 CMake 里只需 `target_link_libraries(<它的契约测试目标> PRIVATE astra_rmw_contract_testing)`。

5. 顶层 `ASTRA_MODULES` 里已经有它（模块目录存在即被构建，`docs/03` D5，无需改顶层文件）。

**不变量**：第 1–4 步之外，`astra_rmw/**` 一个字节都不改。这不是口号，而是 §6.2 的验收方式在守。

### 6.2 不变量与守住方式

| 不变量            | 机制                                                                                      | 违反时的现象                                                              |
|----------------|-----------------------------------------------------------------------------------------|---------------------------------------------------------------------|
| 新增后端不改本模块代码    | 契约套件是**头文件 + 参数化夹具**，后端在自己的测试目标里实例化；本模块不出现任何厂商名字                                        | 若需要改本模块，说明接口漏了某个能力 → 那是接口演进（§6.3），必须升 ABI 并写 ADR                    |
| 契约对任何后端可满足且可判定 | 参考后端 `fake_backend` 跑通同一套 13 个用例（套件本身有 bug 时先暴露在这里）                                     | `astra_rmw.backend_contract` 失败                                     |
| 头文件自包含         | `astra_add_header_check` 生成 10 个 TU（本次构建 10/10 通过）+ 契约头在 `src/backend_contract.cc` 首行包含 | 构建失败                                                                |
| 错误码表不漂移        | `static_assert` 对齐 `kErrorCodeNames` 与 `ErrorCode`                                      | 编译失败                                                                |
| 后端不打印          | 源码静态检查（§7.4）+ `LogSink` 用例                                                              | 检查命令命中代码行 / 用例失败                                                    |
| 失败不泄漏句柄        | `LoadedLibrary` RAII + `LD_DEBUG=files` 证据（§7.5）                                        | 失败的 `.so` 不出现 `destroying link map`                                 |
| 套件不会被静默编译为空    | `astra_rmw_contract_testing` 是 **OBJECT** 库（`TEST_P` 靠静态初始化注册，静态库成员没人引用就不会被拉进链接）        | 用例数不是 11                                                            |
| 测试依赖不进生产包      | `testing/backend_contract.hpp` 在 `include/` 之外；该 target 不 `install`、不进 `astraTargets`   | `cmake --install` 后能 `find` 到 `backend_contract.hpp`，或导出文件里出现 gtest |

**"新增后端不改本模块代码"的验收方式（可直接执行）**：

```bash
# 1) 后端作者只新增目录；本模块必须零改动：
git status --porcelain astra_rmw/            # 期望输出为空
# 2) 该后端自己的契约测试目标必须跑起来：
ctest --test-dir build-<vendor> -R 'astra_rmw_<vendor>_cpp' --output-on-failure
# 3) 本模块的参考后端也仍应通过（证明套件没有被"为一个后端定制"）：
ctest --test-dir build-rmw -R astra_rmw.backend_contract --output-on-failure
```

### 6.3 接口演进规则（何时必须升 ABI）

| 变更                                                       | 是否 ABI 变更             | 做法                                                                |
|----------------------------------------------------------|-----------------------|-------------------------------------------------------------------|
| 追加虚函数到某个接口**末尾**                                         | 是                     | 同时 `kBackendAbiVersion += 1`；`LoadLibrary` 会拒绝旧插件并在 message 里说明重建 |
| 在已有虚函数**中间**插入 / 改签名 / 删虚函数                              | 是（破坏 vtable 偏移，等同新界面） | 同上，且必须改 `docs/00` §11 与本文件 §3                                     |
| 给结构体（`Qos` / `SerializedMessage` / `BackendOptions`）追加字段 | 是（大小变化）               | 升版本；若要平滑演进，改为"保留字段 + setter"再谈增量                                  |
| 给已有函数**加参数**（如 `CreateSubscription` 的 `qos`）             | 是（签名变化）               | 同上；**v1 已包含订阅端 QoS**，在此之前的调整属于冻结前修订                               |
| `ErrorCode` 追加枚举值                                        | 否（按值传递，不跨边界存盘）        | 只需同步 `kErrorCodeNames`（`static_assert` 会提醒）                       |
| 新增独立类/头文件（不作为任何接口的基类）                                    | 否                     | 直接加                                                               |

### 6.4 明确不做、留给谁

| 需求                             | 归属                                                 |
|--------------------------------|----------------------------------------------------|
| service / client、事件队列（`Event`） | 下一个 ABI 版本的 `astra_rmw`（`docs/02` §3 已预留 topic 命名） |
| 进程内零拷贝直投                       | `astra_rclcpp`（`docs/00` §2.1），本模块只提供字节通路          |
| 类型注册 / schema hash 计算          | `astra_idl` + `astra_typesupport`                  |
| 日志落地 / 异步环形缓冲                  | `astra_logging`，经 `LogSink` 注入                     |
| DDS QoS 逐项映射                   | 各后端的 `qos_mapping.cc`（`docs/02` §6）                |

## 7. 测试策略

### 7.1 单元测试清单（5 个可执行文件 / 38 个用例）

**`astra_rmw.types`（6）**

| 用例                                          | 断言的不变量                                              |
|---------------------------------------------|-----------------------------------------------------|
| `SerializedMessageDefaultsAreZero`          | 字段默认值全零/空（值初始化可用）                                   |
| `TopicNameAndTypeDefaultsAreEmpty`          | 同上                                                  |
| `ResultOkCarriesNoMessageAndConvertsToTrue` | `Ok()` = kOk + 空 message + true                     |
| `ResultErrorCarriesCodeAndMessage`          | `Error()` 原样保留 code/message，`operator bool` 为 false |
| `CodeNameCoversEveryEnumerator`             | 13 个枚举值逐一有名字、名字唯一、越界为 `kUnknown`                    |
| `BackendAbiVersionIsFrozen`                 | ABI 版本是 2 且为 32 位（追加图查询后升版，§6.3）                |

**`astra_rmw.qos`（5）**

| 用例                              | 断言的不变量                                        |
|---------------------------------|-----------------------------------------------|
| `DefaultsAreValidAndEqual`      | 默认值字段 + `IsValid` 成功时清空 error + 允许 null error |
| `KeepLastWithoutDepthIsInvalid` | `kKeepLast+depth=0` 非法且 explanation 含 depth   |
| `KeepAllWithoutDepthIsValid`    | `kKeepAll+depth=0` 合法（边界另一侧）                  |
| `NegativeDurationsAreInvalid`   | deadline / lifespan / lease 为负各自非法，0 合法       |
| `EqualityCoversEveryDimension`  | 8 个字段逐一影响相等性                                  |

**`astra_rmw.fake_backend`（6）**

| 用例                                              | 断言的不变量                                                     |
|-------------------------------------------------|------------------------------------------------------------|
| `SchemaMismatchIsReportedOnceThroughTheLogSink` | 丢弃 → LogSink 收到 1 条 level=2 且含 schema_hash；第二次不再报；样本未入队 |
| `WithoutASinkDroppedSamplesStaySilent`          | 未安装 sink 时静默且不崩溃                                           |
| `KeepLastDropsTheOldestSamples`                 | capacity=3 发布 5 条 → 可取到 2,3,4，`has_more` 递减                |
| `MalformedPublishIsRejected`                    | 空 type_name → `kInvalidArgument`                           |
| `TwoBackendInstancesDoNotShareTopics`           | 一个后端实例不会把数据投进另一个实例                                         |
| `WaitSetRegistrationIsValidated`                | null 实体 / 重复注册 / null `ready_count` 各自的错误码                 |

**`astra_rmw.backend_registry`（8）**

| 用例                                                  | 断言的不变量                                                                        |
|-----------------------------------------------------|-------------------------------------------------------------------------------|
| `RegisterFindAndNames`                              | 注册后能找到、所有权转移、未知名字返回 nullptr                                                   |
| `DuplicateRegistrationIsRefused`                    | `kAlreadyExists` + message 带名字；表大小不变                                          |
| `InvalidRegistrationArguments`                      | null 后端 / 空名字 → `kInvalidArgument`，注册表不变                                      |
| `UnloadAllDestroysEverythingAndIsIdempotent`        | 清空后 `Find` 为 null，重复 `UnloadAll` 仍 Ok                                         |
| `LoadLibraryFailureNamesPathAndLoaderError`         | 不存在的 .so → `kNotFound`，message 含路径 + dlopen + loader 文本                       |
| `LoadLibraryRegistersAPluginBackend`                | 真插件可加载、可调用（`Init`/`CreateParticipant` 走到 .so 内）、重复加载被拒、`UnloadAll` 后可**重新**加载 |
| `AbiVersionMismatchIsRejected`                      | ABI=2 的插件 → `kProtocolVersionMismatch`，message 含路径与两个版本号                      |
| `MissingSymbolIsRejectedWithoutBreakingTheRegistry` | 缺 `astra_rmw_backend_abi_version` → `kBackendFailure` 且列出符号名；注册表仍可用           |

### 7.2 契约测试清单（`astra_rmw.backend_contract`，13 个参数化用例）

| 用例                                              | 覆盖  | 断言要点                                                                                                                                                                                                                   |
|-------------------------------------------------|-----|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `InitAndShutdownAreIdempotent`                  | (a) | Init 前 `CreateParticipant` → `kNotInitialized` 且输出置空；Init×2、Shutdown×2 均 Ok；`Domain()=="42"`                                                                                                                           |
| `PublishSubscribeRoundTripWithinOneParticipant` | (b) | payload（含 0x00/0xFF）/ type_name / schema_hash / seq / stamp 全保真；空队列 `Take` 返回 Ok + taken=false                                                                                                                         |
| `PublishSubscribeRoundTripAcrossParticipants`   | (c) | 两个 participant 之间送达；送达后 matched 计数 ≥1                                                                                                                                                                                  |
| `MismatchedSchemaHashIsDropped`                 | (d) | 300 ms 观测窗内**从未** `taken`；随后正确的样本仍能到达（证明是"丢该样本"而非"订阅坏了"）                                                                                                                                                               |
| `InvalidArgumentsAreRejected`                   | (e) | 发布端非法 QoS → `CreatePublisher` `kInvalidArgument`；`capacity==0` → `CreateSubscription` `kInvalidArgument`；4 个 null out 与空 identity 均被拒；之后合法参数仍成功                                                                        |
| `SubscriptionQosIsHonoured`                     | (e) | 非默认 QoS（best-effort / transient-local / depth=5 / 1s deadline / 2s lifespan / manual-by-topic 3s lease）创建订阅成功，`GetQos()` 逐字段原值返回且 `operator==` 成立；该组合仍能真正收到样本；非法 QoS（4 种）→ `kInvalidArgument` 且输出置空；`capacity==0` 同样拒绝 |
| `TopicNamesAndTypesAreReported`                 | (f) | 两个 topic 在 2 s 内进入图（发现是异步的，因此带截止时间轮询），且带回 type_name/schema_hash；null 输出 → `kInvalidArgument`                                                                                                                          |
| `GraphQueryFollowsAnotherParticipant`           | (j) | A 建 pub+sub 后，B 在 2 s 内 `CountEndpoints` 得到 pubs≥1/subs≥1、`GetTopicNamesAndTypes` 看到该 topic、`GetParticipants` ≥2 个且 guid 非空；A 销毁后 2 s 内计数归零、topic 离开图、域视图里**少了一个已知 guid**（不断言"只剩一个 participant"：同一个域可能有别的进程）；`kUnsupported` → 该用例 `GTEST_SKIP`（fastrtps 当前即如此）      |
| `EndpointInfoCarriesTheBusinessIdentity`        | (k) | B 在 2 s 内从 `GetEndpointInfo` 看到 A 的写者与读者各一个，两者的 type_name/schema_hash 都等于 A 创建时给的业务身份；不存在的 topic → 空 vector（不是错误）；空 topic/null 输出 → `kInvalidArgument`；`kUnsupported` → `GTEST_SKIP`                                |
| `WaitSetTimesOutWhenNothingIsReady`             | (g) | 50 ms 超时 → `kTimeout` 且 ready==0、实测耗时 ≥45 ms；0 是轮询；-1 由另一线程 `Wake` 唤醒                                                                                                                                                  |
| `WaitSetReturnsForDataAndGuardCondition`        | (g) | 先 Trigger 后 Wait 不丢失；TakeTrigger 只消费一次；跨线程 Trigger 唤醒无限等待；数据唤醒；重复注册 `kAlreadyExists`                                                                                                                                   |
| `DestructionOrderAndStaleEntitiesAreSafe`       | (h) | 销毁 participant 后 Wait/Publish/Take/Trigger 全部 `kNotInitialized` 且不崩溃；访问器仍返回原值；逆序销毁；`Shutdown`×2                                                                                                                        |
| `PublishWithoutSubscriberDoesNotBlock`          | (i) | 无匹配时 8 次 `Publish` 全部 Ok，总耗时 < 2 s                                                                                                                                                                                     |

设计约束：**任何时序断言都是"有界截止时间"，不是固定 sleep**（`kDeliveryBudget=3s`、`kPollSlice=20ms`），
因此真实 DDS 后端的异步发现也能通过；唯一例外是 `kDropObservationWindow=300ms`——"某样本永不出现"
只能靠观测窗口表达。契约夹具由 `BackendContractTest` 提供：每个用例一个全新的、**未初始化**的后端实例，
TearDown 里 `Shutdown` 后销毁，用例之间不共享状态。

### 7.3 外部依赖与 mock

| 依赖        | 处理                                                                                                                                                                      |
|-----------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| DDS SDK   | **不依赖**。参考后端是进程内 map 实现，只证明契约自洽可满足                                                                                                                                      |
| 插件 `.so`  | 三个 CMake 夹具：`astra_rmw_test_backend_plugin`（合法）、`astra_rmw_abi_mismatch_plugin`（ABI+1）、`astra_rmw_missing_symbol_plugin`（缺 `abi_version`）；路径经 `$<TARGET_FILE:...>` 编进测试 |
| gtest     | 1.14（系统包）。契约套件编进 build-tree 专用的 `astra_rmw_contract_testing`（OBJECT 库，见 §6.2），不安装、不导出                                                                                   |
| `LogSink` | 测试内用 `SinkCapture` 记录，不打印                                                                                                                                               |

### 7.4 静态检查项（纳入 review 清单）

1. **后端实现里没有直接输出**：
   ```bash
   grep -rnE 'printf|fprintf|fwrite|std::cerr|std::cout|fputs' astra_rmw/src astra_rmw/test
   # 期望：只命中注释行（当前 2 处注释、0 处代码）
   ```
2. **公共头不 include 被禁依赖**（注释里出现模块名是允许的，落进 `#include` 才违规）：
   ```bash
   grep -rnE '^#include' astra_rmw/include/astra/rmw/*.hpp | grep -E 'rcutils|logging|typesupport|clock'
   # 期望：无输出（dds/wire_message.idl 是协议文件，不是头）
   ```
3. **头文件自包含**：`include/` 下 10 个 `.hpp` → 10 个 TU 全部编译出 `.o`；`testing/backend_contract.hpp` 由
   `src/backend_contract.cc` 首个包含，取得同样的单独编译效果（见 §8）。
4. **错误码表与枚举对齐**：由 `static_assert`（编译期，无需脚本）。
5. **虚函数顺序未被改动**：与 §3.10 的接口声明交叉核对；任何顺序改动必然伴随 `kBackendAbiVersion` 变化。

### 7.5 Sanitizer 与加载/卸载证据

- **ASAN + UBSAN**：`-fsanitize=address,undefined -fno-omit-frame-pointer`，5 个测试全绿（§8.2 第 4 条），
  覆盖 dlopen 插件的构造/析构与 `UnloadAll`（LeakSanitizer 在进程退出时检查）。
- **句柄不泄漏的运行时证据**（`LD_DEBUG=files`）：三个夹具各自出现 `opening file ...` 与随后的
  `calling fini` + `destroying link map`；尤其是**校验失败**的 ABI 插件与缺符号插件，同样被卸载：

  ```text
  opening file=libastra_rmw_missing_symbol_plugin.so [0]; direct_opencount=1
  ... symbol lookup error: undefined symbol: astra_rmw_backend_abi_version
  calling fini: libastra_rmw_missing_symbol_plugin.so [0]
  file=libastra_rmw_missing_symbol_plugin.so [0];  destroying link map
  ```

- **可重载证据**：`UnloadAll` 之后再次 `LoadLibrary` 同一路径成功（`LoadLibraryRegistersAPluginBackend`
  的后半段），说明句柄确实被关闭而不是"看起来关了"。

## 8. 验收标准

### 8.1 硬性判据

| # | 判据                                                                     | 本次结果                        |
|---|------------------------------------------------------------------------|-----------------------------|
| 1 | 只构建 `astra_rcutils;astra_rmw` 可配置成功                                    | 通过                          |
| 2 | 构建零警告（`-Wall -Wextra -Wpedantic`）                                      | 通过，`grep -c 'warning:'` = 0 |
| 3 | `ctest -R astra_rmw` 全绿（5 个测试、38 个用例）                                  | 通过，5/5                      |
| 4 | ASAN+UBSAN 同一批测试全绿                                                     | 通过，5/5                      |
| 5 | 头文件自包含（`include/` 10 个 TU + 契约头首个包含）                                   | 通过，10/10                    |
| 6 | 公开符号与 §3.10 一一对应（19 个，`GetQos` 是纯虚函数不产符号）                              | 通过，`nm` 核对                  |
| 7 | 契约套件对参考后端跑通 13 个用例（含 2 个图查询用例）                                     | 通过，13/13                    |
| 8 | 本文 8 节齐全，§3 与实现符号逐一对应                                                  | 通过                          |
| 9 | 安装物不含测试工件：`find <prefix> -name backend_contract.hpp` 为空，导出文件无 gtest 引用 | 通过                          |

### 8.2 Reviewer 可直接执行的命令

```bash
# 0) 在仓库根，且只构建依赖链（其它模块目录可能正在被并行开发）
cd /home/waytous/workspace/astra

# 1) 配置 + 构建 + 零警告
cmake -S . -B build-rmw -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rmw"
cmake --build build-rmw --clean-first 2>&1 | tee /tmp/rmw_build.log | tail -3
grep -c 'warning:' /tmp/rmw_build.log        # 期望 0

# 2) 单测 + 契约测试（5 个测试）
ctest --test-dir build-rmw -R astra_rmw --output-on-failure

# 3) 用例总数（期望 types 6 / qos 5 / backend_contract 13 / fake_backend 6 / backend_registry 8 = 38）
for t in types qos backend_contract fake_backend backend_registry; do
  printf '%s: ' "$t"; ./build-rmw/astra_rmw/astra_rmw_${t}_test --gtest_list_tests | grep -cE '^  ';
done

# 4) ASAN + UBSAN
cmake -S . -B build-rmw-asan -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rmw" -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g' \
  -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g'
cmake --build build-rmw-asan
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  ctest --test-dir build-rmw-asan -R astra_rmw --output-on-failure

# 5) 头文件自包含（include/ 下 10 个 TU 全部编译；测试头由 backend_contract.cc 首个包含）
find astra_rmw/include -name '*.hpp' | wc -l
ls build-rmw/astra_rmw/CMakeFiles/astra_rmw_header_check.dir/header_self_containment/ | wc -l

# 6) 公开符号与 §3.10 交叉核对（去重后期望 22；纯虚函数不产符号）
nm -C --defined-only build-rmw/astra_rmw/libastra_rmw.a | grep -E ' T ' \
  | sed 's/.* T //' | grep '^astra::rmw::' | sed 's/(.*//' | sort -u | wc -l   # 期望 22

# 7) 后端不打印 / 不依赖被禁模块
grep -rnE 'printf|fprintf|fwrite|std::cerr|std::cout' astra_rmw/src astra_rmw/test   # 只应命中注释
grep -rnE '^#include' astra_rmw/include/astra/rmw/*.hpp \
  | grep -E 'rcutils|logging|typesupport|clock'                                        # 期望无输出

# 8) 句柄不泄漏（加载/卸载配对）
LD_DEBUG=files ./build-rmw/astra_rmw/astra_rmw_backend_registry_test 2>&1 \
  | grep -E 'opening file|closing file|destroying link map' | grep astra_rmw_

# 9) 安装物：测试工件与 gtest 依赖都不得出现在前缀里
rm -rf /tmp/rmw-inst && cmake --install build-rmw --prefix /tmp/rmw-inst
find /tmp/rmw-inst -name 'backend_contract.hpp'            # 期望为空
grep -ci gtest /tmp/rmw-inst/lib/cmake/astra/astraTargets.cmake   # 期望 0
grep -n LINK_ONLY /tmp/rmw-inst/lib/cmake/astra/astraTargets.cmake  # 只应有 Threads::Threads / dl

# 10) 交付后清掉私有构建目录，不要把构建产物留在仓库里
rm -rf build-rmw build-rmw-asan
```

### 8.3 完成定义（DoD）

1. 上述 10 步全部按期望输出通过；
2. `docs/00` / `docs/02` / `docs/03` / 顶层 `CMakeLists.txt` / `cmake/` 均未改动；
3. 新增一个后端只需 §6.1 的五步，且 `git status --porcelain astra_rmw/` 为空；
4. 任何未来落在 §6.3 表左列的改动都附带 `kBackendAbiVersion` 变更与本文件的同步修改。
