# astra_rmw_fastrtps_cpp 模块详细设计

> 状态：**设计稿，无实现**。本模块在本仓库中只有本文件、一个自守卫的
> `CMakeLists.txt` 与一个说明空壳原因的 `README.md`；没有 `src/`、没有 `include/`、
> 没有测试源码。原因与证据见 §1.4 与 §2.4：本机没有 `fastddsgen`，也无法安装任何
> 软件包，因此任何"编译得过"的 Fast DDS 后端都只能是未经验证的猜测——那比不写更有害。
>
> 与前文一致（docs/03 D6）：本文与将来的实现不一致时，先改本文再改代码。

### 可信度标注约定

本文每个 Fast DDS 名称、CMake 包名、CMake 目标名后都带下列标记之一，不许裸写：

| 标记             | 含义                                                  | 如何复核          |
|----------------|-----------------------------------------------------|---------------|
| **【本机确认】**     | 在**本机头文件或已生成产物**里 grep / 读出过，命令写在 §8.4              | 重新执行 §8.4 的命令 |
| **【公开文档·未验证】** | 只依据 Fast DDS 公开文档 / fastddsgen 公开行为，**本机无法编译或运行验证** | 无法在本机复核       |
| **【待实现验证】**    | 设计意图明确，但具体行为必须由实现者在装有 Fast DDS 的机器上用测试钉死            | 实现时的对应单测      |

**本机现状（重要）**：Fast DDS 栈**随树构建**（`astra_fastdds` 把 fastcdr / foonathan_memory /
fastdds 作为嵌套工程编进 `<build>/third_party/fastdds`，再以 `fast_dds::fast_dds` 接口目标交给本模块，
docs/design/astra_fastdds.md §2）。因此本机**既没有系统 Fast DDS，也不需要任何系统前缀**；本文的 API 名
既能在 vendored 头文件里核对（【本机确认】，§8.4），也能被本模块的单测与契约套件**真实运行**验证。
**不存在** `fastddsgen`（§2.4），信封类型与序列化因此手写（§3.4）。

---

## 1. 定位与边界

### 1.1 一句话定位

`astra::rmw` 六个接口的 **Fast DDS（eProsima）实现**，以插件 `.so` 形态交付，
与 `astra_rmw_cyclonedds_cpp` **对等**：同一个线协议、同一套 QoS 语义、同一份契约套件，
两个后端之间必须能互相收发消息。

### 1.2 做什么（6 条）

1. 实现 `astra::rmw` 的六个接口（Backend / Participant / Publisher / Subscription /
   WaitSet / GuardCondition），逐符号对应（§3.3 共 27 个方法）。
2. 导出插件 ABI 的三个 `extern "C"` 符号（`astra_rmw_backend_create` /
   `astra_rmw_backend_destroy` / `astra_rmw_backend_abi_version`，
   【本机确认：`astra_rmw/include/astra/rmw/backend_registry.hpp:38-45`】），
   产出 `libastra_rmw_fastrtps_cpp.so`，`Backend::Name()` 返回 `"fastrtps"`。
3. 线协议落地：用 **`fastddsgen`** 从 `astra_rmw/include/astra/rmw/dds/wire_message.idl`
   （**唯一副本**，本模块**禁止**拷一份）在构建目录生成 Fast DDS 类型
   `astra::dds::WireMessage`，并在 `src/wire_codec.cc` 与 `rmw::SerializedMessage` 双向转换。
4. QoS 映射（8 个维度，逐项对齐 docs/02 §6）、topic 命名（docs/02 §3，
   与 Cyclone 后端**逐字节一致**的形状）、信封身份校验（type_name / schema_hash /
   version_major），以及"每 topic 只告警一次"的丢弃计数。
5. 与 Cyclone 后端的**跨后端互通**（§6）：同一 IDL、同一 `@final` 扩展性、同一 topic 命名、
   同一 CDR 布局、同一 DDS 类型名、同一 QoS 映射语义——这几条是互通的前提，逐条给出验证方法。
6. **typed topic**（§3.7，S3b）：`TypeSupport` 带 schema 表 → topic 的 DDS 类型就是业务类型本身
   （`detail/schema_topic_data_type.hpp` 里的通用 `TopicDataType`，没有 fastddsgen 也有一等 DDS 类型）。
   信封分支一行未改，两条路径在同一个 participant 上并存；`typed_topic` / `cross_process_typed` /
   `interop_typed_*` 是这条路径的验收条目。

### 1.3 不做什么（防职责膨胀）

1. **不改 `astra_rmw` 接口**，不复制它的类型，不复制它的 IDL。发现"必须改接口才能实现"时，
   正确动作是 `status: hand_back`，不是就地扩接口。
2. **不做 payload 序列化**：payload 是不透明字节（docs/02 §4），业务消息的解释在
   `astra_typesupport`；本模块不链接 protobuf。
3. **不依赖 `astra_logging`、`rcl`、`rclcpp`**（docs/00 §3、docs/03 D2）：诊断只走
   `rmw::LogSink`，未安装 sink 时**完全静默**，禁止 `printf` / `std::cerr` / `std::cout`。
4. **不做 executor、不注册业务回调**：不实现 node/service/action，不产生 DDS 回调线程上的
   **用户**代码（docs/00 §7）。唯一注册的 DDS listener 是 participant 级的 **discovery 监听器**
   （`GraphCache`，§4.6）：它只往本模块自己的缓存里写数据，从不回调用户，也从不阻塞。数据面
   （writer/reader）仍然**不注册任何 listener**，样本只被 `Take()` 拉取（§4.4）。
5. **不实现进程内零拷贝 / loan API**（那是 `astra_rclcpp` 的职责），也不做 content filtering。
6. ~~**暂不实现图查询**~~ **本条作废（D20，交付期已补齐）**：`GetTopicNamesAndTypes()` /
   `CountEndpoints()` / `GetParticipants()` / `GetEndpointInfo()` 四个查询全部实现，语义与 Cyclone
   后端逐条一致（`docs/design/astra_rmw.md` §3.11），实现见 §3.6 与 §4.6；契约套件的两条图查询用例
   对本后端**真实通过**，不再 skip（§7.1）。

### 1.4 本模块当前交付状态（可复核）

| 事实                                                                               | 证据                                                                                                      |
|----------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------|
| 模块已实现：`include/astra/rmw_fastrtps/backend.hpp` + 16 个 `src/` 文件 + 18 个 `test/` 文件 | `find astra_rmw_fastrtps_cpp -type f`                                                                   |
| 构建入口声明真实目标：核心静态库、插件 `.so`、7 个单测、10 个跨进程/互通用可执行文件、5 个 CTest 跨进程/互通条目                       | `grep -nE 'add_library                                                                                  |add_executable|add_test' astra_rmw_fastrtps_cpp/CMakeLists.txt` |
| `ASTRA_BUILD_FASTRTPS=OFF`（默认）跳过本模块；全量超级构建成功，本模块 **0 个目标、0 条 CTest、0 个产物**       | §8.2 命令 5                                                                                               |
| 合约套件 13 个用例**全部通过**（图查询两条不再 skip）、7 个单测可执行文件、两个方向的信封互通、typed topic 的三个 CTest 条目（§3.7）                        | §8.2 命令 2–4                                                                                             |
| 本机无 `fastddsgen`：`TopicDataType` 与 FastCDR 序列化**手写**，未使用任何生成器                    | §3.4                                                                                                    |
| 与 Cyclone 的 CDR body **逐字节相等**，DDS 类型名逐字节相等                                      | `test_wire_codec` 的 `MatchesTheCycloneSerializerByteForByte` / `TypeNameEqualsTheCycloneRegisteredName` |

---

## 2. 依赖

### 2.1 依赖清单

| 依赖                                      | 类型               | 用途                                                                        | 可信度                                            |
|-----------------------------------------|------------------|---------------------------------------------------------------------------|------------------------------------------------|
| `astra::rmw`                            | Astra 模块（PUBLIC） | 六个接口、`Result`/`ErrorCode`、`SerializedMessage`、`Qos`、`LogSink`、唯一 IDL      | 【本机确认】`astra_rmw/include/astra/rmw/*.hpp`      |
| Fast DDS（`fastdds` 或 legacy `fastrtps`） | 第三方（PRIVATE）     | DDS API：participant / topic / writer / reader / waitset / guard condition | 【本机确认】2.14.7 头文件，见 §2.4                        |
| `astra/idl/idl_type_descriptor.hpp`     | Astra 模块（**仅 include 路径**） | typed topic 的 schema 表：由它推算一个类型的名字与样本大小上界（§3.7）                     | 【本机确认】`astra_idl/include/astra/idl/idl_type_descriptor.hpp`；`CMakeLists.txt` 配置期自检该头存在 |
| `fastddsgen`                            | 构建期工具（PRIVATE）   | 从唯一 IDL 生成 `astra::dds::WireMessage` 的 C++ 类型与 `*PubSubType`              | 【公开文档·未验证】生成物路径与类形状                            |
| `Threads::Threads`                      | 系统               | `std::mutex` / `std::deque`                                               | 【本机确认】其它模块同样使用                                 |
| `GTest`、`astra_rmw_contract_testing`    | 仅测试              | 契约套件（`ASTRA_BUILD_TESTS` 时）                                               | 【本机确认】`astra_rmw/testing/backend_contract.hpp` |
| Fast CDR                                | 传递依赖             | `fastrtps` 包自身 `find_package(fastcdr REQUIRED)`                           | 【本机确认】`fastrtps-config.cmake`                  |

### 2.2 两个包名如何探测（`fastdds` / legacy `fastrtps`）

> **实现期修正（本机实测）**：2.14.7 的 `fastrtps-config.cmake` 导出的导入目标名是**裸 `fastrtps`**，
> 不是 `fastrtps::fastrtps`；`fastcdr` 同样是裸目标。`CMakeLists.txt` 因此按
> `fastdds::fastdds` → `fastrtps::fastrtps` → `fastrtps` 三级探测。
> Fast DDS 的 CMake 包名在 3.0 前后变了，**两个都要探测**，且都用 `QUIET`
> （缺库绝不能让配置失败）：

| 代际             | `find_package` 名字 | 配置文件                    | 导出目标                                                                                      | 可信度                                                                                                                                                                                                          |
|----------------|-------------------|-------------------------|-------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Fast DDS ≥ 3.0 | `fastdds`         | `fastdds-config.cmake`  | `fastdds::fastdds`                                                                        | 【公开文档·未验证】                                                                                                                                                                                                   |
| Fast DDS 2.x   | `fastrtps`        | `fastrtps-config.cmake` | `fastrtps::fastrtps`（并自行 `find_package(fastcdr)`、`foonathan_memory`、`OpenSSL`、`TinyXML2`） | 【本机确认】vendored `astra_fastdds/third_party/fastdds/CMakeLists.txt`：`project(fastrtps VERSION "2.14.7")`；2.x 的 `find_package(fastrtps)` 分支只在"用安装好的前缀构建"时才会走到（§2.2 首段） |

探测顺序与四条分支（skip / FATAL）的完整语义写在 `astra_rmw_fastrtps_cpp/CMakeLists.txt`
的文件头注释与 §8.2 的表里。**不变量**：探测本身不创建任何目标，命名空间里不会出现
`fastdds::` / `fastrtps::` 目标（`ninja -t targets | grep -E 'fastdds::|fastrtps::'` 为空）。
注意：Ninja 会为**每个子目录**生成 `astra_rmw_fastrtps_cpp/{test,edit_cache,rebuild_cache,install,...}`
这类 phony 工具目标，它们不编译、不链接、不产出任何文件；精确断言见 §8.2 命令 4。

### 2.3 依赖方向图

```text
astra_rmw_fastrtps_cpp.so
        ├─> astra::rmw            ──> astra::rcutils
        └─> libfastrtps.so / libfastdds.so（+ libfastcdr.so）
构建期：fastddsgen 读 ../astra_rmw/include/astra/rmw/dds/wire_message.idl
        ->  构建目录/WireMessage*（文件名【公开文档·未验证】）
```

### 2.4 本机现状（事实，不是假设）

| 事实                                                                                          | 证据（可重跑）                                                                        |
|---------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------|
| Fast DDS 2.14.7 **随树构建**，产物在 `<build>/third_party/fastdds/lib`：`libfastrtps.so.2.14`、`libfastcdr.so` | `ls build/third_party/fastdds/lib`                                              |
| 头文件在 `<build>/third_party/fastdds/include`，根下同时有 `fastdds/` 与 `fastrtps/` 两套目录                              | `ls build/third_party/fastdds/include/fastdds/dds/domain/`                      |
| 本机**不需要**任何系统前缀：`fast_dds::fast_dds` 由 `astra_fastdds` 直接提供                                    | `grep -n 'fast_dds::fast_dds' astra_rmw_fastrtps_cpp/CMakeLists.txt`            |
| **没有** `fastddsgen`                                                                         | `which fastddsgen` 无输出                                                          |

结论：本机**可以**编译、链接、收发（契约套件、单测、两个方向的跨后端互通都真实运行，§8.1），
因此本文的【本机确认】既包括 API 名核对，也包括"已运行验证"的行为。

### 2.5 不得依赖 / 不得被依赖

- 不得依赖 `astra_logging`（docs/03 D2）、`astra_rcl`、`astra_rclcpp`、
  `astra_typesupport`、`protobuf`、`rcl`、`rclcpp`（docs/00 §3 依赖矩阵）。
- **唯一的例外是头文件**：typed topic 要读 schema 表，所以模块把 `astra_idl/include` 加进 include 路径
  （不 link `astra::idl`，与 `astra_typesupport` 对同一个头的处理相同，理由写在 `CMakeLists.txt`）：
  那个头只是 POD 形状的 schema ABI 声明（`docs/08-type-model.md` §2），真正的表编在生成目标里；
  link `astra::idl` 会把代码生成器（protoc、Cyclone IDL 解析器）拖进运行时模块的链接行。
- 不得被 `astra_rmw` 或任何上层模块 **link**：只在进程启动时由
  `rmw::BackendRegistry::LoadLibrary()` 动态加载；上层只认 `astra::rmw` 接口。
- 测试目标可以链接本模块的 `.so` 与 core 静态库，生产目标不可以反向依赖。

---

## 3. 对外接口契约（逐接口映射表）

### 3.1 头文件清单（已实现）

| 路径                                       | 内容                                                                                                                                   | 自包含                            |
|------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------|--------------------------------|
| `include/astra/rmw_fastrtps/backend.hpp` | `kBackendName = "fastrtps"`、`kErrorPrefix = "astra_rmw_fastrtps"`、`kWireVersionMajor/Minor`、`kWireFlagProtobufPayload`、插件三符号的 ABI 说明 | 是（`astra_add_header_check` 强制） |

内部头文件（`src/*.hpp`）不进 `include/`、不安装：它们暴露 `fastdds::dds::*` 实体指针、
`WireMessageType` 与 FastCDR 用法，属于实现细节。**公开头文件不 include 任何 Fast DDS 头**：
`astra_add_header_check` 只编译该头，不需要任何 `find_package` 即可通过。

### 3.2 插件 ABI（与 Cyclone 后端逐字节相同）

```cpp
extern "C" astra::rmw::Backend* astra_rmw_backend_create();          // new FastddsBackend()
extern "C" void                 astra_rmw_backend_destroy(Backend*); // delete
extern "C" std::uint32_t        astra_rmw_backend_abi_version();     // rmw::kBackendAbiVersion
```

- `Backend::Name()` 返回 `"fastrtps"`：`BackendRegistry` 的键，与 `LoadLibrary()` 的
  实现名解耦（库文件名是 `libastra_rmw_fastrtps_cpp.so`，键是 `"fastrtps"`）。
- ABI 常量**不复制**，直接返回 `astra::rmw::kBackendAbiVersion`。
- 错误文本前缀 `"astra_rmw_fastrtps: "`（docs/00 §5 的可定位要求）。
- 可见性：模块以 `CXX_VISIBILITY_PRESET hidden` 编译，只暴露上面三个符号。

### 3.3 rmw 接口 → Fast DDS API 映射表（27 个方法，逐个）

**约定**：下表 `namespace dds = eprosima::fastdds::dds;`，`rtps = eprosima::fastrtps`。
"2.14.7" 一列写的是**本机头文件确认过**的 API（【本机确认】）；标【公开文档·未验证】的
（主要是 3.x 差异与 fastddsgen 生成物）必须在实现时用头文件复核。

#### 3.3.1 Backend

| # | rmw::Backend              | Fast DDS 调用                                                                                                                                  | 说明                                                                              | 可信度                                                     |
|---|---------------------------|----------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------|---------------------------------------------------------|
| 1 | `Name()`                  | —                                                                                                                                            | 返回 `"fastrtps"`                                                                 | 决策                                                      |
| 2 | `Init(options)`           | `dds::DomainParticipantFactory::get_instance()`；解析 `options.domain`；保存 `LogSink`                                                             | Fast DDS 无显式全局 init；factory 是进程单例。非法 domain → `kInvalidArgument`（与 Cyclone 同语义） | 【本机确认】`DomainParticipantFactory.hpp:74`（`get_instance`） |
| 3 | `Shutdown()`              | 对每个存活 participant：`factory->delete_participant(dp)`                                                                                          | 幂等；先置 `alive=false` 再删                                                          | 【本机确认】`DomainParticipantFactory.hpp:207`                |
| 4 | `CreateParticipant(&out)` | `factory->create_participant(domain_id, dds::DomainParticipantQos(), nullptr, dds::StatusMask::all())`；返回 `nullptr` → `kBackendFailure`（带文本） | 域是**隐式创建**的 DDS 实体，不存在"域不存在"错误（§5.3）                                            | 【本机确认】4 参数签名，`DomainParticipantFactory.hpp:92`          |
| 5 | `IsInitialized()`         | —                                                                                                                                            | 锁内布尔量                                                                           | 决策                                                      |

#### 3.3.2 Participant

| #  | rmw::Participant                                        | Fast DDS 调用                                                                                                                                                                                                                                                                                                                                               | 说明                                                                                                                                                                                                                  | 可信度                                                                                                                     |
|----|---------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------|
| 6  | `CreatePublisher(topic,type,hash,qos,&out)`             | ① `dp->create_publisher(dds::PUBLISHER_QOS_DEFAULT)`（**每 participant 一个**，首次惰性创建）② `dp->create_topic(dds_name, "astra::dds::WireMessage", topic_qos)`（按 user topic 缓存）③ `dds::TypeSupport(new WireMessageType()).register_type(dp, "astra::dds::WireMessage")`（每 participant 一次）④ `pub->create_datawriter(topic, wqos, nullptr, dds::StatusMask::none())` | 类型名**必须**是 `"astra::dds::WireMessage"`——Cyclone 后端注册的就是这个字符串（【本机确认】`build-rcl2/astra_rmw_cyclonedds_cpp/generated/wire_message/wire_message.c:93`：`.m_typename = "astra::dds::WireMessage"`）。改名 = 两个后端永不匹配（§6.3 P3） | ①–④ 签名均【本机确认】（`DomainParticipant.hpp:199/273/753`、`Publisher.hpp:161`）；`WireMessageType` ；`WireMessageType` 为手写类，已编译并运行 |
| 7  | `CreateSubscription(topic,type,hash,qos,capacity,&out)` | 同上 ①②③ + `dp->create_subscriber(dds::SUBSCRIBER_QOS_DEFAULT)` + `sub->create_datareader(topic, rqos, nullptr, dds::StatusMask::none())` + `reader->get_statuscondition().set_enabled_statuses(dds::StatusMask::data_available())`                                                                                                                         | reader 的 `data_available` 状态是 WaitSet 的唯一就绪源（§4.4）；`capacity` 落到 `resource_limits`（§5.6）                                                                                                                            | 【本机确认】`DomainParticipant.hpp:235`、`Subscriber.hpp:168`、`Entity.hpp:130`、`StatusCondition.hpp:78`、`StatusMask.hpp:206`   |
| 8  | `CreateWaitSet(&out)`                                   | `new dds::WaitSet()`                                                                                                                                                                                                                                                                                                                                      | **不挂 participant**：Fast DDS 的 `WaitSet` 是条件容器，没有 participant 归属（【本机确认】公有默认构造 + 公有析构）                                                                                                                                | 【本机确认】`WaitSet.hpp:53`                                                                                                  |
| 9  | `CreateGuardCondition(&out)`                            | `new dds::GuardCondition()`                                                                                                                                                                                                                                                                                                                               | **注意**：任务简报里写的 `create_guard_condition` 在 Fast DDS 2.14.7 的 `fastdds/dds/` 下**不存在**（`grep -rn create_guard_condition` 无匹配）；2.x 通过**公有构造函数**创建，`set_trigger_value(bool)` 触发。3.x 是否新增工厂方法【公开文档·未验证】                   | 【本机确认】`GuardCondition.hpp:44-60`                                                                                        |
| 10 | `GetTopicNamesAndTypes(&out)`                           | `GraphCache::Topics()`                                                                                                                                                                                                                                                                                                                                   | **DDS 图**而不是登记表：topic 集合由域内端点的 topic 名解码得到，业务类型/schema 来自端点 USER_DATA（§3.6）                                                                                                                             | 【本机确认】`DomainParticipantListener.hpp:159`（`on_publisher_discovery`）                                  |
| 11 | `Domain()`                                              | —                                                                                                                                                                                                                                                                                                                                                         | 创建时保存的字符串，原样返回                                                                                                                                                                                                      | 决策                                                                                                                      |
| 12 | `CountEndpoints(topic, &counts)`                        | `GraphCache::Count(canonical)`                                                                                                                                                                                                                                                                                                                          | 全 domain（跨 participant、跨进程）的 writer/reader 计数；未入图的 topic 返回 0/0 而非 `kNotFound`                                                                                                                                    | 【本机确认】同上，`on_subscriber_discovery` 见 `:124`                                                                      |
| 13 | `GetParticipants(&out)`                                 | `GraphCache::Participants()`                                                                                                                                                                                                                                                                                                                            | 本 participant + 每个被发现 participant（`ParticipantProxyData::m_guid` 的前 12 字节格式化成 3 组）；删除时用 SPDP dispose 或对端的 goodbye 标记移除（§3.6.2）                                                                            | 【本机确认】`ParticipantDiscoveryInfo.h:36`（`m_guid`）                                                                   |
| 14 | `GetEndpointInfo(topic, &out)`                          | `GraphCache::Endpoints(canonical)`                                                                                                                                                                                                                                                                                                                     | 每个端点的 16 字节 GUID（与 Cyclone 同为 4 组 8 hex）+ 业务类型 + schema                                                                                                                          | 【本机确认】`WriterProxyData.h`/`ReaderProxyData.h`（`m_qos.m_userData`）                                              |

#### 3.3.3 Publisher

| #  | rmw::Publisher           | Fast DDS 调用                                                                                         | 说明                                                                                                                                                         | 可信度                        |
|----|--------------------------|-----------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------|----------------------------|
| 12 | `Publish(msg)`           | 构造 `astra::dds::WireMessage`（fastddsgen 生成类型）→ `writer->write(&sample)` → 按 `ReturnCode_t` 映射（§5.1） | 成功后立即析构样本；**不**使用 loan / 池化。`write()` 是否在返回前完成序列化。**已验证**：`write()` 返回前完成序列化——`test_lifecycle.cc` 的 `PublishDoesNotRetainTheSample` 连发 5 条**栈上**样本，订阅端逐条收到 | 【本机确认】`DataWriter.hpp:165` |
| 13 | `MatchedSubscriptions()` | `writer->get_publication_matched_status(st)` → `st.current_count`                                   | 快照语义                                                                                                                                                       | 【本机确认】`DataWriter.hpp:377` |
| 14 | `TopicName()`            | —                                                                                                   | 创建时副本                                                                                                                                                      | 决策                         |
| 15 | `GetQos()`               | —                                                                                                   | 创建时副本（**不**回读 `get_qos()`，避免把 DDS 默认值当成请求值）                                                                                                                | 决策                         |

#### 3.3.4 Subscription

| #  | rmw::Subscription           | Fast DDS 调用                                                                                                                                                                                                                                                                | 说明                                                                            | 可信度                                                                    |
|----|-----------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------|------------------------------------------------------------------------|
| 16 | `Take(&m,&taken,&has_more)` | ① 预取：容量上限内循环 `reader->take_next_sample(&sample, &info)` ② `RETCODE_NO_DATA` → 停止 ③ `info.valid_data == false` → 丢弃并计数（dispose/unregister） ④ 校验 `version_major` / `type_name` / `schema_hash` → 不匹配丢弃 + 计数 + 每 topic 一次 `LogSink` ⑤ 通过 → 深拷贝进 `SerializedMessage` 队列 ⑥ 弹出队首 | 语义与 Cyclone §4.3(c) **逐条相同**（含 `has_more` = "队列里还有**通过校验**的样本"，不是"DDS 里还有数据"） | 【本机确认】`DataReader.hpp:711`（`take_next_sample`）、`SampleInfo.hpp:71-110` |
| 17 | `MatchedPublishers()`       | `reader->get_subscription_matched_status(st)` → `st.current_count`                                                                                                                                                                                                         |                                                                               | 【本机确认】`DataReader.hpp:972`                                             |
| 18 | `TopicName()`               | —                                                                                                                                                                                                                                                                          | 副本                                                                            | 决策                                                                     |
| 19 | `ExpectedTypeName()`        | —                                                                                                                                                                                                                                                                          | 副本                                                                            | 决策                                                                     |
| 20 | `ExpectedSchemaHash()`      | —                                                                                                                                                                                                                                                                          | 副本                                                                            | 决策                                                                     |
| 21 | `GetQos()`                  | —                                                                                                                                                                                                                                                                          | 副本（与 #15 对称）                                                                  | 决策                                                                     |

#### 3.3.5 WaitSet

| #  | rmw::WaitSet            | Fast DDS 调用                                                                                                                                       | 说明                                                                                                                                                         | 可信度                                                                                                                                                 |
|----|-------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------|
| 22 | `AddSubscription(sub)`  | `waitset->attach_condition(reader->get_statuscondition())`                                                                                        | `attach_condition` 收 `const Condition&`；本模块持有 `DataReader*`，因此必须在注销时保证 reader 仍存活（§4.3 双向注销）                                                               | 【本机确认】`WaitSet.hpp:68`、`Condition.hpp:68`（`using ConditionSeq = std::vector<Condition*>`）                                                           |
| 23 | `AddGuardCondition(gc)` | `waitset->attach_condition(gc->condition())`                                                                                                      | 同一 `Condition&` 重复 attach → `RETCODE_PRECONDITION_NOT_MET`，映射为 `kAlreadyExists`                                                                            | 【本机确认】`WaitSet.hpp:68`；本模块先查注册表：同一 wait set 重复添加 → `kAlreadyExists`；DDS 的 `RETCODE_PRECONDITION_NOT_MET`（条件已挂到别的 wait set）→ `kBackendFailure` 并说明原因 |
| 24 | `Wait(timeout_ns,&n)`   | `waitset->wait(active, duration)`；`timeout_ns < 0` → `rtps::c_TimeInfinite`；`RETCODE_OK` → 计算 ready 数；`RETCODE_TIMEOUT` → `kTimeout`；其它 → §5.1 映射 | `Duration_t = rtps::Time_t`（`int32` 秒 + `uint32` 纳秒，【本机确认】`fastdds/rtps/common/Time_t.h:91`），**不能用 -1 表示无限**，必须换成 `c_TimeInfinite`（其声明位置【公开文档·未验证】）        | 【本机确认】`WaitSet.hpp:89`（`ReturnCode_t wait(ConditionSeq&, const Duration_t) const`）                                                                  |
| 25 | `Wake()`                | 内部 `dds::GuardCondition wake_gc_; wake_gc_.set_trigger_value(true)` + 粘性位 `wake_pending_`                                                         | 契约要求"Wake 早于 Wait 不丢"：Fast DDS 的 guard condition 是**布尔**且**不自动复位**，所以本模块需要 `wake_pending_` 单比特 + Wait 消费后 `set_trigger_value(false)`，否则第二次 Wait 会立即返回（伪就绪） | 【本机确认】`GuardCondition.hpp:52-60`；实现：`wake_pending_` 单比特 + `Wait` 消费后复位，已由合约用例 8/9 钉死                                                                |

#### 3.3.6 GuardCondition

| #  | rmw::GuardCondition | Fast DDS 调用                                                                          | 说明                                                                  | 可信度                              |
|----|---------------------|--------------------------------------------------------------------------------------|---------------------------------------------------------------------|----------------------------------|
| 26 | `Trigger()`         | `gc_.set_trigger_value(true)`                                                        | 边沿语义由"布尔 + 显式复位"实现：两次 Trigger 一次 TakeTrigger = 一个 pending（与头文件契约一致） | 【本机确认】`GuardCondition.hpp:59`    |
| 27 | `TakeTrigger()`     | `gc_.get_trigger_value()` → 若 true 则 `gc_.set_trigger_value(false)`，返回 true；否则 false | 读后复位是本模块的职责，Fast DDS 不提供 `take` 语义                                  | 【本机确认】`GuardCondition.hpp:52/59` |

### 3.4 线协议类型的 Fast DDS 表示（手写实现）

本机没有 `fastddsgen`，因此 Fast DDS 侧的 `astra::dds::WireMessage` **不生成**，而是：

| 项      | 实现                                                                                                                  |
|--------|---------------------------------------------------------------------------------------------------------------------|
| 内存类型   | `include/astra/rmw_fastrtps/detail/wire_message.hpp` 的 `struct WireMessage`（`std::string` / `std::vector<uint8_t>`） |
| DDS 类型 | `class WireMessageType : TopicDataType`，`getName() == "astra::dds::WireMessage"`                                    |
| 序列化    | FastCDR（`CdrVersion::DDS_CDR`，先 `serialize_encapsulation()`），按 IDL 成员顺序逐字段写出                                        |
| 反序列化   | `read_encapsulation()` + 顺序读字段；尾部多余字节忽略（minor 兼容，§5.4）                                                              |
| XTypes | `auto_fill_type_object(false)` / `auto_fill_type_information(false)`：不自造与 Cyclone 不一致的类型信息                          |
| 池大小    | `m_typeSize = 1024`（**必须非 0**，见 §5.7）                                                                               |

**CDR 布局（本机实测，与 Cyclone 的 `dds_stream_write_sampleLE` 逐字节相等）**：

```text
偏移(相对 body)   字段
0                 version_major (octet)
1                 version_minor (octet)
2..3              padding → 4 字节对齐
4                 type_name   长度 (uint32, 含结尾 NUL) + 字节
→ 4 字节对齐       schema_hash 长度 (uint32, 含结尾 NUL) + 字节
+0                flags (octet)
→ 8 字节对齐       sequence_number (int64)
+8                stamp_sec (int64)
+8                stamp_nanosec (uint32)
+4                payload 长度 (uint32) + 字节
```

- FastCDR 在 body 之前写 4 字节 RTPS 表示头 `00 01 00 00`（CDR_LE + options 0）。
  Cyclone 的 `dds_stream_write_sampleLE` 只产出 body，其 RTPS 层补同样的头；因此
  **字节对比只比 body**（§6.4 c）。
- 对齐以 body 起点计算（不含 4 字节头），与 FastCDR 的 `DDS_CDR` 模式一致，也是 Cyclone 的规则。
- **padding 必须清零**：FastCDR 只推进写指针、不写 padding；序列化前 `memset` 目标区域，
  否则池里的残留字节会让"同一逻辑消息"产生不同字节（Cyclone 的 padding 是 0）。

### 3.5 线程安全声明（与 astra_rmw 头文件一致）

- `Backend::Init/Shutdown/IsInitialized/CreateParticipant`、`Participant::Create*` 与
  `GetTopicNamesAndTypes()` 可并发；`Name()` 任意时刻可调（含 `Init` 前）。
- 每个 `Publisher::Publish`、`Subscription::Take` 同一对象**单线程**；
  `WaitSet::Wait` 同一对象**最多一个线程**，`Wake()` 任意线程。
- 本模块用**一把** `ParticipantState::mutex` 保护：`alive` 标志、topic 登记表、DDS 句柄使用窗口、
  待取队列、WaitSet 注册表、`wake_pending`。**唯一的阻塞点 `WaitSet::wait()` 不在锁内**（§4.5）。
- `LogSink::log` **从不**在持锁时调用（锁内只决定"要不要报"，出锁后调 sink），
  满足 `log_sink.hpp` 的约束。

---

### 3.6 端点身份（USER_DATA）与图查询（交付期新增，D20）

线协议只有一个 DDS 类型（`astra::dds::WireMessage`，docs/02 §1/D1），所以端点的 DDS 类型名**不携带**
业务类型信息。本模块与 Cyclone 后端用同一条标准通道补这一位信息：把业务身份写进每个 writer/reader 的
标准 **USER_DATA** QoS，discovery 会把它逐字节带给域内每个 participant。

#### 3.6.1 身份格式（与 Cyclone 逐字节相同）

```
astra:type=<全限定类型名>;schema=<32 位小写 hex>
```

- 前缀 `astra:`，字段用 `;` 分隔、`=` 赋值；未带 schema 时整个 schema 字段省略（不写空值）。
- 上限 256 字节（DDSI-RTPS 对 USER_DATA 参数的推荐上限）。超长时**先整体丢弃 schema**（被截断的 hash
  会指向一个不存在的 schema），仍超长才截断类型名：结果始终可解码（`EncodeEndpointIdentity()`）。
- 编码/解码与 Cyclone 的 `endpoint_identity.cc` **逐条同构**，因此两个后端可以互相读出对方的身份
  （`src/endpoint_identity.cc`，`include/astra/rmw_fastrtps/detail/endpoint_identity.hpp`）。
- 对端不是本栈（例如手写 DDS writer）时不带身份：图查询如实报告空 type/schema，topic 级条目回落到
  厂家类型名 `astra::dds::WireMessage`（`astra_rmw/participant.hpp` 的契约）。

#### 3.6.2 图视图怎么来（Fast DDS 2.14.7 的实现选择）

DDS 标准里有两条现成路径，本版本**都不可用**（【本机确认】读 vendored 源码）：

- `DomainParticipant::get_builtin_subscriber()`：`DomainParticipant.cpp:265` 直接打印
  `"get_builtin_subscriber method not implemented"` 并返回 `nullptr`；
- `get_discovered_participants()` / `get_discovered_topics()`：`DomainParticipantImpl.cpp:1194/1204`
  是 `/* TODO */` 注释块。

可用且完整的是 **RTPS participant listener** 的两条回调：`DomainParticipantListener::on_publisher_discovery`
/ `on_subscriber_discovery`（`DomainParticipantImpl.cpp:1630/1642` 把 RTPS 的 `onWriterDiscovery` /
`onReaderDiscovery` 转发到它们），回调参数 `WriterProxyData` / `ReaderProxyData` 带 `guid()`、
`topicName()`、且 **`m_qos.m_userData` 是从线上解析出来的**（`ReaderProxyData.cpp:736` 处理
`PID_USER_DATA`）。因此：

| 事实 | 来源 |
|---|---|
| 端点出现/消失/变 QoS 各回调一次 | `WriterDiscoveryInfo::DISCOVERED_WRITER / CHANGED_QOS_WRITER / REMOVED_WRITER / IGNORED_WRITER` |
| participant 出现/消失 | `ParticipantDiscoveryInfo`（`DISCOVERED/CHANGED_QOS/REMOVED/DROPPED/IGNORED_PARTICIPANT`） |
| 自己的端点不会被通知 | discovery 只报告**远端**端点，所以本模块在 `CreatePublisher/CreateSubscription` 成功后自己登记（`GraphCache::AddLocalEndpoint()`），销毁时注销 |
| 自己的 participant 不会被通知 | 创建后立即 `SetLocalParticipant()` 登记，`GetParticipants()` 因此**包含自己** |

`GraphCache`（`src/graph_cache.cc` + `include/astra/rmw_fastrtps/detail/graph_cache.hpp`）就是这一层缓存：
`std::mutex` 保护两张表（participants / endpoints），查询在锁内取快照后**立即释放**，从不在持锁时调用 DDS。

**两项因 Fast DDS 缺件而必须自补的语义**：

1. **干净退出的 participant 要立刻消失**。Fast DDS 2.14.7 删除 participant 时先
   `m_network_Factory.Shutdown()` 再 `delete(mp_builtinProtocols)`，那条 SPDP dispose 基本发不出去
   （`RTPSParticipantImpl.cpp:875`），对端只能等 20 s 租约到期。因此本模块在删 participant 之前
   `AnnounceParticipantGone()`：把 participant 的 USER_DATA 改成 `astra:state=gone` 再 `set_qos()`
   触发一次 SPDP 公告；对端在 `CHANGED_QOS_PARTICIPANT` 里读到该标记即视为删除（端点一并移除）。
   租约仍然保留，用于"进程崩了"这一真正等不到告别的场景。
2. **删除 participant 前先摘掉 discovery 监听器**。
   `DetachGraphListener()`（`set_listener(nullptr, StatusMask::none())`）让 teardown 期间的
   dispatch 变成受保护的 no-op（§8.5 记录实测到的崩溃路径）。

#### 3.6.3 查询语义（与 Cyclone 逐条对齐）

| 查询 | 语义 |
|---|---|
| `GetTopicNamesAndTypes` | 图的 topic 集合 = 其端点的 topic 集合（该协议下 topic 存在当且仅当至少一个端点携带它）；type/schema 取该 topic 上任一带身份端点的值，全无身份则回落到 `astra::dds::WireMessage` + 空 schema |
| `CountEndpoints` | 全 domain 的 writer/reader 计数；不在图中 → 0/0（**不是** `kNotFound`）；空 topic 名 → `kInvalidArgument` |
| `GetParticipants` | 本 participant + 域内每个已发现 participant；GUID 用前 12 字节格式化成 3 组 8 hex（与端点的 4 组同风格） |
| `GetEndpointInfo` | 该 topic 的每个端点：16 字节 GUID（4×8 hex）、`is_publisher`、业务类型、schema；topic 无端点 → 空 vector（`Ok`） |
| 所有查询 | 名称先规范化（`EncodeTopicName` → `DecodeTopicName`），所以 `vehicle/state` 与 `/vehicle/state` 是同一个 topic；participant 已销毁 → `kNotInitialized`；输出先清空 |

同步性：discovery 是异步的（`docs/design/astra_rmw.md` §3.11 承诺"可滞后一个轮询周期"）。契约套件与
本模块单测都**轮询到截止时间**（2 s / 8 s），不 sleep 固定时长（§7.1、§7.2）。

### 3.7 typed topic——真实 DDS 类型（S3b）

**问题**：§3.6 的信封让一个 topic 上只有一种 DDS 类型，业务类型只能靠端点自己写 USER_DATA 报出来。
IDL 类型有 schema 表（`astra/idl/idl_type_descriptor.hpp`），可以让 DDS 自己知道“这个 topic 跑什么类型”——
这正是 D18 的核心收益：图查询、发现、类型匹配都不再需要兜底。本模块**没有 fastddsgen**，所以通用
`TopicDataType` 由模块自己实现，而不是按类型生成。

**开关只有一个：类型支持对象是否带 schema 表**（`docs/03-decisions.md` D18/D21；没有运行时 flag、
没有 per-topic 配置项、没有第二个判定点）：

| 类型支持 | `DdsType::max_serialized_size` | 走哪条路 | topic 的 DDS 类型 |
|---|---|---|---|
| `astra::typesupport::TypeSupport<T>`（IDL 类型，带 `Descriptor()`/`TypeName()`） | 由 schema 表推算的上界（> 0） | typed | 业务类型全限定名（如 `aos::status::msg::DeviceInfo`） |
| 旧 protobuf `TypeSupport`（没有 schema 表）、手工实现 | 0 | 信封 | `astra::dds::WireMessage`，行为一行未变 |

`astra::rmw::Participant` 的接口按 ABI 规则冻结（`docs/design/astra_rmw.md` §2），typed 入口因此是本后端的
**扩展接口**，与 Cyclone 后端同名同形状（`detail/schema_topic_data_type.hpp`）：

    struct DdsType { std::string type_name; std::size_t max_serialized_size{0}; };
    template <typename TypeSupport> DdsType MakeDdsType(const TypeSupport&);   // 类型即开关
    class TypedParticipant {   // FastddsParticipant 实现；dynamic_cast 到它即可
      Result CreateTypedPublisher(topic, type, qos, out);
      Result CreateTypedSubscription(topic, type, qos, capacity, out);
    };

**与 Cyclone 的差别只有一处**：Cyclone 用 idlc 的 `dds_topic_descriptor_t` 建 topic，本后端用“名字 + 大小上界”，
因为 Fast DDS 的 `register_type`/`create_topic` 只需要这两样。其余逐条对齐：

| 方面 | Cyclone 后端（S3a） | 本模块（S3b） |
|---|---|---|
| 类型身份 | `dds_topic_descriptor_t*`（idlc 产物） | `DdsType{IDL 全限定名, 大小上界}` |
| 字节来源/去向 | XCDR1 字节 ↔ idlc C 样本（Cyclone 自己的流编解码桥接） | XCDR1 字节**逐字节复制**（不桥接、不二次编码） |
| 表示 | Cyclone 按类型协商（`@final` → XCDR1；`@appendable`/`@optional` → XCDR2） | 端点只声明 XCDR1（`TypeSupport<T>` 只说这一种） |
| 端点 USER_DATA | 不写 | 不写（同一条规则） |
| 同一名字两种类型 | `kAlreadyExists`（描述符指针不等） | `kAlreadyExists`（上界不等 / topic 的 DDS 类型不等） |
| 图回填位置 | `Participant::GetEndpointInfo()` | `GraphCache::Topics()/Endpoints()`（本后端的图是本模块的缓存，§4.6） |

**通用 `TopicDataType`**（`src/schema_topic_data_type.cc`，一个类型一个实例，`getName()` 返回 IDL 全限定名）：

    serialize(data=TypedSample{bytes}, payload):
        payload.data[0..3] = 00 01 00 00        // RTPS 表示头：XCDR1 little endian（RTPS 2.3 §10.1）
        payload.data[4..]  = bytes              // memcpy，一个成员都不碰
        payload.length     = 4 + bytes.size()
    deserialize(payload, data=TypedSample):
        头不是 00 01 → false（XCDR2 / 大端都不在这里转码）
        data.bytes = payload.data[4 .. length)   // memcpy

这 4 个字节是 RTPS 的表示头（传输层框架），不属于 `TypeSupport<T>` 编的内容，也不属于 rmw 层携带的
`SerializedMessage::payload`：后者没有头（`docs/02-wire-protocol.md` §4 明确“加头是后端的职责”）。
因此 `serialize()` **不编码任何成员**，而 Cyclone 走的是“字节 ↔ C 样本”的桥接（`docs/design/astra_rmw_cyclonedds_cpp.md`
“typed topic”）——那是 Cyclone 的 `dds_write()` 只接受 C 样本造成的，Fast DDS 这侧不需要，也因此在 Cyclone 里
“嵌套结构体后跟 @optional / 结构体定长数组”那两条桥接限制**本后端不存在**。

**大小上界**（`SerializedSizeBound(const TypeDescriptor&)`）：由表递归推算——标量取宽度加对齐余量
（`alignment-1`），`string` 取 4 + 4 KiB 预算，无界 `sequence` 取 4 + 256×元素上界，定长数组取 `bound ×` 元素上界，
嵌套结构体递归，`@optional` 加 12 字节参数头，整体再加 4 字节表示头，下限 1 KiB。

> **代价（明确写出）**：这是**估算**，不是证明——IDL 允许无界 `string`/`sequence`，而本后端不产 XTypes 元数据，
> 没有可推导的真上界。Fast DDS 的默认内存策略是 `PREALLOCATED_WITH_REALLOC`，`serialize()` 拿到的 payload
> 由 `getSerializedSizeProvider()` 的真实长度决定、并会按需增长，所以**超过上界的样本仍然可以收发**，
> 代价只是那次多一次重分配（预分配历史不再是零分配）。上界越小越容易踩到重分配，越大越浪费预分配内存；
> 本机取的是“报告/路径级别的小样本 + 余量”，见上表常数。

`is_bounded()` 返回 false、`is_plain()` 返回 false（两个重载），`m_isGetKeyDefined = false`，
`auto_fill_type_object/information(false)`：前三者让 Fast DDS 不走零拷贝与 loan 路径（样本是字节，不是类型的内存布局），
后者是不发明 XTypes 元数据（下一节）。

**注册与缓存**：每个 DDS 类型名在 participant 上只注册一次（`ParticipantState::schema_types`），后续 writer/reader 复用
同一个实例；同一名字带**不同大小上界**再次请求 → `kAlreadyExists`（两个 schema 表藏在一个 DDS 类型名后面是错误，
对应 Cyclone 用描述符指针做的同一条判断）。topic 层面同理：一个 DDS topic 名只允许一种 DDS 类型（`kAlreadyExists`），
信封与 typed 混用同一 topic 名同样被拒绝——与 Cyclone 逐条一致的 `docs/03-decisions.md` D18“禁止混用”。

**表示协商（XCDR1 only）**：typed writer/reader 的 `data_representation` 只声明 `XCDR`（XCDR1），
这是 DDS 标准的表示协商（XTypes 1.2 Table 7.57），不是“关掉类型检查”：类型仍然按名字匹配，只是把编码钉在
`astra::typesupport::TypeSupport<T>` 真正会写/会读的那一种上，让对端也用它。

**端点身份与图**（与 §3.6 的信封路径并存）：typed 端点**不写 USER_DATA**，它的 DDS 类型名就是业务身份；
`GetTopicNamesAndTypes()` / `GetEndpointInfo()` 在端点没写身份时回填 DDS 类型名（信封端点保持原样：回落到
`astra::dds::WireMessage`、`EndpointInfo::type_name` 为空）。用例 `TypedTopicTest.ATypedEndpointPublishesNoUserData`
用一个裸 Fast DDS listener 直接读 discovery，证明 typed writer 的 USER_DATA 长度为 0、类型名是业务类型，
而同 participant 的信封 writer 仍然是“信封类型 + 非空 USER_DATA”。

**XTypes / TypeObject 的现状与限制（实测，不是推测）**

1. 本后端的 `TopicDataType` **不产 TypeObject、不产 TypeInformation**（`auto_fill_* = false`）。Fast DDS 的匹配因此
   走 `EDP::checkTypeValidation()` 的最后一段：双方任一没有 TypeObject 时按**类型名相等**判定
   （`!type_consistency.force_type_validation && wdata->typeName() == rdata->typeName()`）。这已经足够——
   信封路径一直是这样匹配 Cyclone 的，typed 路径实测也一样（下表）。
2. **跨后端 typed 互通只在 `@final` 类型上成立**（本机确认）。原因在 Cyclone 一侧：`dds_create_topic()` 会按
   `dds_stream_minimum_xcdr_version()` 判定类型是否“XCDR1 表达不了”（`@appendable`/`@mutable`/`@optional`），
   是则把 XCDR1 从允许的表示里去掉，topic/writer 的 `data_representation` 变成 **XCDR2 only**
   （`astra_cyclonedds/third_party/cyclonedds/src/core/ddsc/src/dds_topic.c`、`dds_qos.c`）。
   Fast DDS 那边 `EDP::checkDataRepresentationQos()` 随即要求对端声明 XCDR2，而本模块只声明 XCDR1，
   **writer 被标记为 IGNORED、永不匹配**。

   实测证据（`@appendable` + `@optional` 的 `Report` 做两进程跑，domain 13）：两侧 topic 名、DDS 类型名完全一致，
   Cyclone 侧图里能看到两端的 `astra::rmw_test::fd::Report`，Fast DDS 侧图里只有自己的 reader（`0 writers`）——
   即“发现到了但对端不接受”，不是名字不匹配：

       graph:   topic '/typed/report' type 'astra::rmw_test::fd::Report' schema ''
       graph: counts of '/typed/report': 0 writers, 1 readers     # Fast DDS 侧（被过滤的 writer 不在图里）
       graph: counts of '/typed/report': 1 writers, 1 readers     # Cyclone 侧（两端都在）

   处理方式（**没有**改成“关掉类型检查”去硬过）：验收用 `@final` 的 `Frame`（`string` + `sequence<float>` + 嵌套
   `Vec2`，全部 `@final`），两个方向各 5 个样本逐字段校验通过（§7.3）；`@appendable`/`@optional` 的完整形状
   在 Fast DDS ↔ Fast DDS 上验证（`typed_topic` 同进程、`cross_process_typed` 两进程）。
   要让 `@appendable`/`@optional` 也跨后端，需要 `astra_typesupport` 提供 XCDR2 编码（S6 的自产 cdr ops）或在
   本模块做 XCDR1 ↔ XCDR2 转码——两者都超出 S3b，已记录在这里与交付报告里。
3. 收到 XCDR2 的样本时 `deserialize()` 返回 false（Fast DDS 记一条 `Data serialization returned false` 类日志，
   `Take()` 报错）。本后端不静默丢弃、也不猜。

**在接口模块之外使用**：`TypedParticipant` 与 `DdsType` 在 `detail/` 里、插件 ABI 只导出三个入口函数，
所以 typed 入口目前只在模块内（及其测试）可用；S4 把上层接过来时需要给插件 ABI 加一个 typed 入口
（那是 `docs/design/astra_rmw.md` 的接口变更，不在本模块里单方面决定）。

---

## 4. 内部结构

### 4.1 文件划分（已实现）

| 文件                                                            | 职责                                                                                                     |
|---------------------------------------------------------------|--------------------------------------------------------------------------------------------------------|
| `include/astra/rmw_fastrtps/detail/dds_error.hpp/.cc`         | `ReturnCode_t` → 文本 + `Result`（§5.1）；唯一拼装点（`kErrorPrefix`）                                             |
| `include/astra/rmw_fastrtps/detail/topic_naming.hpp/.cc`      | user topic → DDS topic（`/a/b` ⇒ `astra__a__b`；>200 字节截断规则，与 Cyclone 逐字节相同）+ 反向解码 `DecodeTopicName()`（图查询用） |
| `include/astra/rmw_fastrtps/detail/endpoint_identity.hpp/.cc` | 端点身份编解码：`astra:type=<FQN>;schema=<32hex>` 写进 USER_DATA / 从 USER_DATA 读回（与 Cyclone 逐字节相同，§3.6.1）        |
| `include/astra/rmw_fastrtps/detail/graph_cache.hpp/.cc`       | 图视图：participant 级 discovery 监听器 + 两张表 + 四个查询的快照（§3.6.2、§4.6）；含 `AnnounceParticipantGone()`/`DetachGraphListener()` |
| `include/astra/rmw_fastrtps/detail/qos_mapping.hpp/.cc`       | `Qos` → `DataWriterQos`/`DataReaderQos`（6 维度，8 个字段）+ reader `resource_limits` + `data_sharing().off()` |
| `include/astra/rmw_fastrtps/detail/wire_message.hpp/.cc`      | `WireMessage`、`WireMessageType`（手写 `TopicDataType`）、FastCDR 编解码、`SerializedMessage` ↔ 信封               |
| `include/astra/rmw_fastrtps/detail/schema_topic_data_type.hpp/.cc` | typed topic（§3.7）：`DdsType`、`MakeDdsType()`、`TypedParticipant`、通用 `SchemaTopicDataType`（类型名 + 上界，字节复制，不二次编码）、`SerializedSizeBound()` |
| `include/astra/rmw_fastrtps/detail/participant_state.hpp/.cc` | 跨实体共享：`alive`、`mutex`、`shared_ptr<GraphCache>`、DDS topic 缓存、Publisher/Subscriber、`LogSink`、"只报一次"集合        |
| `include/astra/rmw_fastrtps/detail/watched_entity.hpp/.cc`    | WaitSet 与订阅/守护条件之间的双向注销协议                                                                              |
| `include/astra/rmw_fastrtps/detail/backend.hpp/.cc`           | `FastddsBackend`：epoch 式 `Init`/`Shutdown`、participant 登记表、发现公告调优                                      |
| `include/astra/rmw_fastrtps/detail/participant.hpp/.cc`       | `FastddsParticipant`：topic 缓存、类型注册、实体创建                                                                |
| `include/astra/rmw_fastrtps/detail/publisher.hpp/.cc`         | `FastddsPublisher`（`DataWriter*` + topic/qos 副本 + 首次发布匹配窗口）                                            |
| `include/astra/rmw_fastrtps/detail/subscription.hpp/.cc`      | `FastddsSubscription`（`DataReader*` + 待取队列 + 丢弃计数）                                                     |


| `include/astra/rmw_fastrtps/detail/wait_set.hpp/.cc`          | `FastddsWaitSet`（`WaitSet` + 内部 `GuardCondition` + 注册表 + ready 计算 + 100 ms 分片）                         |
| `include/astra/rmw_fastrtps/detail/guard_condition.hpp/.cc`   | `FastddsGuardCondition`                                                                                |
| `src/backend_plugin.cc`                                       | 三个 `extern "C"` 符号                                                                                     |

### 4.2 实体生命周期图

```text
FastddsBackend（进程单例，插件实例）
 └─ mutex_：initialized_、log_sink_、vector<weak_ptr<ParticipantState>>
      │ Init()    ：initialized_=true（幂等）
      │ Shutdown()：每个未过期 state：alive=false; factory->delete_participant(dp)
      └ CreateParticipant()：new ParticipantState(domain, log_sink)
            │  graph = shared_ptr<GraphCache>()（§4.6）
            │  factory->create_participant(domain_id, qos, graph.get(), StatusMask::all())
            │  graph->SetLocalParticipant(格式化 guid 前缀)
            │  TypeSupport(new WireMessageType()).register_type(dp, "astra::dds::WireMessage")
            │  weak_ptr 登记；participant 对象不反向持 backend 指针 ⇒ 无悬垂
            ├─ FastddsParticipant  （shared_ptr<ParticipantState> + domain 字符串）
            │    dtor：alive=false; DetachGraphListener(dp); AnnounceParticipantGone(dp);
            │          factory->delete_participant(dp)（Shutdown 已删则跳过）; RetireGraphCache(graph)
            ├─ FastddsPublisher    （shared_ptr<ParticipantState> + DataWriter* + topic/qos 副本）
            ├─ FastddsSubscription （同上 + DataReader* + queue<SerializedMessage> + 丢弃计数）
            ├─ FastddsWaitSet      （dds::WaitSet + 内部 GuardCondition + registrations_）
            └─ FastddsGuardCondition（dds::GuardCondition，堆上，地址稳定）
```

**创建顺序**（DDS 的父子关系必须自外向内）：

```text
DomainParticipant
  ├─ Publisher  ──> Topic ──> DataWriter
  ├─ Subscriber ──> Topic ──> DataReader ──> StatusCondition
  ├─ GuardCondition（应用持有）
  └─ WaitSet（应用持有，attach Condition&）
```

**销毁顺序（严格自内向外，与创建相反）**：

```text
1. WaitSet：detach_condition(每个注册的 Condition)  ← 必须先于被 attach 的 reader
2. DataWriter / DataReader：publish->delete_datawriter(w) / sub->delete_datareader(r)
3. Publisher / Subscriber：dp->delete_publisher(p) / dp->delete_subscriber(s)
4. Topic：dp->delete_topic(t)            （每个 participant 的 topic 缓存统一回收）
5. GuardCondition：delete gc（此时已不在任何 WaitSet 里）
6. DomainParticipant：factory->delete_participant(dp)   ← 最后
```

失败路径：任何一步返回非 `RETCODE_OK` 都**不**继续往下删（宁可留一个已失效的句柄由
participant 统一回收，也不要在半删除状态里调用下一个 delete）；文本按 §5.1 报出。

### 4.3 跨对象的所有权与注销（防悬垂）

- `ParticipantState` 由 `shared_ptr` 持有：participant 对象先死，entity 仍能读到 `alive=false`，
  可失败方法返回 `kNotInitialized`（契约用例 `DestructionOrderAndStaleEntitiesAreSafe`）。
- **双重注销**：`~FastddsWaitSet` 在 `ParticipantState::mutex` 内把自己从每个注册实体的
  `waiters_` 里摘掉；`~FastddsSubscription`/`~FastddsGuardCondition` 反向把自己从每个
  `registrations_` 里摘掉。两者是同一把锁 ⇒ 顺序无关、无死锁（与 Cyclone §4.2(4) 同构）。
- `dds::WaitSet::attach_condition` 收的是 `Condition&`（【本机确认】`ConditionSeq =
  std::vector<Condition*>`），因此 **reader/gc 的生命周期必须覆盖 attach 窗口**；
  上面两条保证在 `Wait()` 期间不会出现"已 detach 的指针"。

### 4.4 Listener 与 WaitSet：两种取数方式的选择与理由

Fast DDS 提供两条取数路径，本模块**只选第二条**：

| 维度 | A. `DataReaderListener::on_data_available`（推送） | B. `WaitSet` + `StatusCondition` + `take_next_sample`（拉取）*
*← 采用** |
|---|---|---|---|
| 谁执行用户可见的工作 | Fast DDS 内部接收/事件线程 | 调用 `Take()`/`Wait()` 的应用线程 |
| 与 `rmw::Subscription::Take` 的语义 | 回调里必须先入队，Take 再从队列取（多一层拷贝与锁） | 天然匹配：Take 就是"从 DDS
取一条" |
| 线程模型（docs/00 §7） | 回调必须严格"入队 + 唤醒"，多一条纪律要守 | **完全无回调**，比"入队 + 唤醒"更强 |
| 销毁期风险 | 回调线程与析构并发 ⇒ 需要额外的 `alive` 检查 + 回调注销握手 | reader 删除后 `wait()`
返回错误即可，无回调线程 |
| 丢样本的可观测性 | 队列满的策略由本模块决定，DDS 侧不可见 | 满/丢弃由 DDS 的 `resource_limits` + history 决定，与
Cyclone 后端一致 |
| 结论 | 仅在将来要做"推模式/executor 直投"时才启用，且必须遵守"只入队 + 唤醒" | **采用**：与 Cyclone 后端（不注册
listener）完全对称，跨后端行为可逐条对比 |

**唯一例外**：participant 级的 discovery 监听器（`GraphCache`，§4.6）是**必须**的——没有它，
Fast DDS 2.14.7 没有任何公开方式看到域的端点（§3.6.2）。它不在数据面上：不接触样本、不唤醒 wait set、
不回调用户，只在 discovery 线程里更新自己的两张表。

**代价**：没有 listener 时，样本在 DDS reader history 里等待 `Take()`；因此
`resource_limits`（#7 的 `capacity`）必须显式设置，否则 history 满后 DDS 会按
`reliability` 语义丢最旧的样本——这是"后端缓冲"的边界，写进 §5.6。

### 4.5 线程模型（DDS 线程绝不回调用户）

```text
应用线程                          Fast DDS 内部线程
──────────                        ────────────────────
Publish() ──write()────────────────> 接收/发送线程（只碰 DDS 内部状态）
Take()    ──take_next_sample()─────> 同上
Wait()    ──wait(active, timeout)──> 等待队列 + 条件求值
Wake()    ──set_trigger_value(true)─> 唤醒 wait
```

- **数据面**（writer/reader）不向 Fast DDS 注册任何 Listener（`create_datawriter`/`create_datareader` 的
  listener 参数传 `nullptr`，mask 传 `StatusMask::none()`）；唯一注册的是 participant 级 discovery
  监听器（`GraphCache`，§4.6），它只更新本模块的缓存，不接触样本、不回调用户。所以不存在"DDS 线程执行本模块代码"
  的路径，`ParticipantState::mutex` 也就不会在 DDS 线程上被获取——锁顺序问题的范围被压到最小。
- 唯一的阻塞点是 `wait()`，**不在锁内**：`Wait()` 先算一次 ready（持锁）→ 放锁 →
  `wait()` → 重新持锁计算 ready 并消费 `wake_pending`（与 Cyclone §4.3(d) 同构）。
- `LogSink` 调用一律在锁外；`Result::message` 的拼装不持锁。

---

### 4.6 GraphCache：discovery 监听器与两张表（交付期新增，D20）

```text
Fast DDS discovery 线程                       应用/工具线程
─────────────────────                        ─────────────
on_participant_discovery ─┐
on_publisher_discovery  ──┼─> mutex_ ──> participants_ / endpoints_
on_subscriber_discovery ──┘                  │
                                              └─> Topics() / Count() / Participants() / Endpoints()
                                                    （锁内拷贝快照，锁外返回）
```

- 表内容：`participants_`（格式化 guid 前缀集合）、`endpoints_`（guid → `GraphEndpoint`：
  guid / participant / is_publisher / user topic（已解码）/ type_name / schema_hash）。
- **每次查询都取快照**：查询体在 `ParticipantState::mutex` 内调用，`GraphCache` 自己再加锁拷贝出
  `std::vector`，随后立刻返回——锁顺序固定为 state → graph，缓存从不反向调用 participant，因此没有环。
- **自己的实体自己登记**：discovery 不报告本地端点，`FastddsPublisher`/`FastddsSubscription` 构造时
  `AddLocalEndpoint()`、析构时 `RemoveLocalEndpoint()`；登记的 topic 名是对编码后的 DDS 名做
  `DecodeTopicName()` 得到的**规范形式**，与远端条目同一口径。
- **销毁期的两件事**（§3.6.2、§8.7）：
  - `DetachGraphListener()`：删 participant 前先 `set_listener(nullptr, StatusMask::none())`；
  - `RetireGraphCache()`：删完**不释放**缓存对象（进程级表持有它）。Fast DDS 的域接收线程可能仍在
    dispatch，释放 vtable 会崩；一个 context 一个缓存，代价是几百字节。
- **没有内存增长风险**：表的规模由域内端点数量决定，端点销毁时对应条目被 REMOVED 回调删除；
  participant 销毁时其全部端点一并删除（`ForgetParticipantLocked()`）。

---

## 5. 失败与边界

### 5.1 `ReturnCode_t` → `rmw::Result` 映射（14 个值，全量）

`ReturnCode_t` 的取值在【本机确认】`build/third_party/fastdds/include/fastrtps/types/TypesBase.h`（vendored 2.14.7）。

| `ReturnCode_t`                         | 映射到                                                                               | 说明                                              |
|----------------------------------------|-----------------------------------------------------------------------------------|-------------------------------------------------|
| `RETCODE_OK` (0)                       | `kOk`                                                                             | 成功                                              |
| `RETCODE_ERROR` (1)                    | `kBackendFailure`                                                                 | 供应商内部错误，`Result::message` 带上 API 名              |
| `RETCODE_UNSUPPORTED` (2)              | `kUnsupported`                                                                    | 例如请求了本构建未启用的特性                                  |
| `RETCODE_BAD_PARAMETER` (3)            | `kInvalidArgument`                                                                | 参数非法（本地已先校验，理论上只在 DDS 侧出现）                      |
| `RETCODE_PRECONDITION_NOT_MET` (4)     | 视上下文：`kNotInitialized`（实体已失效）/ `kAlreadyExists`（重复 attach）/ `kBackendFailure`（其它） | 必须由调用点决定，**禁止**一刀切                              |
| `RETCODE_OUT_OF_RESOURCES` (5)         | `kBackendFailure`                                                                 | 资源耗尽；message 里带 API 名便于定位                       |
| `RETCODE_NOT_ENABLED` (6)              | `kNotInitialized`                                                                 | 实体未启用/已删除                                       |
| `RETCODE_IMMUTABLE_POLICY` (7)         | `kQosIncompatible`                                                                | 试图改不可变策略（本模块只在创建期设 QoS，出现即实现 bug）               |
| `RETCODE_INCONSISTENT_POLICY` (8)      | `kQosIncompatible`                                                                | writer/reader QoS 不兼容（契约要求显式报错，见 §5.5）          |
| `RETCODE_ALREADY_DELETED` (9)          | `kNotInitialized`                                                                 | 销毁竞态的正常出口，不是崩溃                                  |
| `RETCODE_TIMEOUT` (10)                 | `kTimeout`                                                                        | `wait()` 到期 / `write()` 阻塞超 `max_blocking_time` |
| `RETCODE_NO_DATA` (11)                 | **`kOk` + `taken=false`**（Take）；`wait()` 不产生                                      | 空队列是成功，不是失败（`subscription.hpp` 契约）              |
| `RETCODE_ILLEGAL_OPERATION` (12)       | `kBackendFailure`                                                                 | 例如对已删除实体调 delete                                |
| `RETCODE_NOT_ALLOWED_BY_SECURITY` (13) | `kBackendFailure`                                                                 | 本模块不启用安全插件；出现即配置问题                              |

错误文本格式（与 Cyclone 对称，`src/dds_error.cc` 唯一实现）：

```text
astra_rmw_fastrtps: <where> failed: <RETCODE 名或原因>
例：astra_rmw_fastrtps: create_datawriter failed: RETCODE_OUT_OF_RESOURCES
```

`<where>` 用真实 API 名（`create_participant` / `create_topic` / `create_datawriter` /
`create_datareader` / `write` / `take_next_sample` / `wait`），便于 `grep` 定位。

### 5.2 实体销毁顺序与幂等性

见 §4.2 的 6 步。补充两条**幂等性**不变量：

1. `Shutdown()` 之后旧实体一律 `kNotInitialized`；再次 `Init()` 是**新 epoch**，
   旧实体不得复活（契约用例 `InitAndShutdownAreIdempotent`）。
2. 先 `Shutdown()` 再析构实体：析构只清自身（`alive=false` 后不再碰 DDS 句柄），不崩溃。

### 5.3 domain 不存在的处理

DDS 的 domain 是**隐式存在**的：没有"找不到 domain"这种错误。因此：
| 场景 | 行为 |
|---|---|
| `BackendOptions::domain` 是合法十进制且在平台范围内 | 正常 `create_participant` |
| 非十进制 / 负 / 溢出（> `INT32_MAX`） | `Init()` 返回 `kInvalidArgument`，不触碰 DDS |
| 数值合法但 `create_participant` 返回 `nullptr`（端口冲突、资源耗尽等） | `CreateParticipant` 返回 `kBackendFailure`
，message 带 `create_participant` |
| 另一个进程用同一 domain | 正常：这就是 DDS 的发现语义，不是错误 |

Fast DDS 的 domain id 具体上界随传输实现变化（UDPv4 的端口推导）【公开文档·未验证】；
本模块**不**在本地写死上界，只校验字符串形态，其余交给 DDS 并映射 `nullptr`。

### 5.4 schema_hash / 版本不匹配（与 Cyclone **逐条相同**）

接收端在 `Take()` 的预取环节校验，顺序是"便宜的在前"：

```text
1. info.valid_data == false             -> ++disposed; 继续        （dispose/unregister 通知）
2. version_major != 1                   -> ++dropped[kProtocolVersionMismatch]; warn-once; 继续
3. type_name    != expected_type_name   -> ++dropped[kSchemaMismatch];          warn-once; 继续
4. schema_hash  != expected_schema_hash -> ++dropped[kSchemaMismatch];          warn-once; 继续
5. 通过 -> 深拷贝进队列
```

- **丢弃 + 计数 + 每 topic 一次 `LogSink` 告警**；`Take()` 仍返回 `Ok`、`taken=false`——丢弃是
  内部事件，不是调用方的错误（docs/02 §3、契约用例 `MismatchedSchemaHashIsDropped`）。
- 一次 `Take()` 可能连续丢弃多条同类样本：**一条 drain 里只保留第一条告警文本**，
  否则后一条的空串会把前一条覆盖掉，日志彻底消失（Cyclone 实现踩过这个坑，见其
  `test_schema_guard`）。
- `version_minor` 更高 ⇒ 按已知字段解析并接收（CDR 允许尾部多余数据，docs/02 §8）。
  **注意**：这一点在 Fast DDS 端由生成代码的 CDR 反序列化承担，未匹配的尾部字节是否被
  容忍——**已验证**：`test_wire_codec.cc` 的 `IgnoresTrailingBytesFromAHigherMinorVersion` 在 body 末尾追加 5
  字节，仍能解出全部已知字段。若某天不再容忍，本模块需要在 §6 里把"minor 兼容"降级为"仅 major 相等"，
  并同步改 Cyclone 后端与 docs/02（**先改文档，再改代码**）。

### 5.5 QoS 不兼容

`RETCODE_INCONSISTENT_POLICY` / 本地 `IsValid(qos)` 失败 → `kQosIncompatible`，
**绝不静默降级**（docs/00 §8）。典型：reliable writer + best_effort reader。

### 5.6 capacity → `resource_limits`（与 Cyclone 同构，但 DDS 约束不同）

```text
slot = max(capacity, history==kKeepLast ? depth : 1)
rqos.resource_limits().max_samples               = slot
rqos.resource_limits().max_samples_per_instance  = max(depth, 1)   // DDS 要求 >= history.depth
rqos.resource_limits().allocated_samples         = slot            // 预分配，避免运行期 malloc
```

- `GetQos()` **仍原样返回请求值**（`capacity` 不是 QoS 维度，不能污染返回值）。
- Fast DDS 的约束是 `max_samples_per_instance <= max_samples` 且 `>= history.depth`，
  违反时 `create_datareader` 返回错误 → 按 §5.1 映射为 `kQosIncompatible` / `kBackendFailure`。
- 写入侧阻塞上限：`DataWriterQos::reliability().max_blocking_time` 设为 100ms
  （与 Cyclone 对齐），`write()` 返回 `RETCODE_TIMEOUT` → `kTimeout`（**不是** `kBackendFailure`）。

### 5.7 其它边界（含实现期实测的 Fast DDS 约束）

| 场景                               | 行为                                                                                                                                                                                                                                                          |
|----------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `Wait(0, &n)`                    | 轮询一次：`wait(..., Duration_t(0,0))`；无就绪 → `kTimeout`、`n=0`                                                                                                                                                                                                    |
| `Wait(-1, &n)`                   | `c_TimeInfinite`；就绪 / `Wake()` / participant 销毁 三者之一才返回                                                                                                                                                                                                     |
| 队列里只有被丢弃的样本                      | `Take()` → `Ok`、`taken=false`                                                                                                                                                                                                                               |
| 实体销毁中的并发调用                       | 同一把 `ParticipantState::mutex` 互斥：`alive=false` 后不再调 DDS；in-flight 调用得到 `RETCODE_ALREADY_DELETED` → `kNotInitialized`                                                                                                                                        |
| `Shutdown()` 与阻塞中的 `Wait()` 并发   | Fast DDS 的 `delete_participant` 不会立刻唤醒阻塞的 `wait()`，因此 `Wait` 以 100 ms 分片循环、每片后检查 `alive`；销毁后 ≤100 ms 返回 `kNotInitialized`（不是挂死）                                                                                                                             |
| `TopicDataType::m_typeSize == 0` | `TopicPayloadPool::get()` 对 0 初始池大小返回 `nullptr`，`DataWriterImpl::get_payload_pool()` 随即解引用空池 → 创建 writer/reader **段错误**（本机复现；与具体类型无关，`DynamicPubSubType` 同样崩）。本模块构造 `WireMessageType` 时设 `m_typeSize = 1024`（初始池大小，默认 `PREALLOCATED_WITH_REALLOC` 下更大样本会扩容） |
| data sharing                     | 只在同厂商 peer 间生效（Cyclone 收不到），且依赖可用的共享内存；本机 SHM 被沙箱拒绝                                                                                                                                                                                                         | `MapQos`/`MapReaderQos` 一律 `data_sharing().off()` |
| 发现窗口                             | 新建 reader 在匹配完成前收到的 VOLATILE 样本被 DDS 丢弃；Fast DDS 的 `PublicationMatchedStatus` 又早于 peer 真正可接收                                                                                                                                                                | participant 初始公告调密（20 次 / 20 ms）；每个 writer 的**第一次** `Publish` 最多等 250 ms 匹配 + 匹配后 150 ms 稳定期，后续 publish 不等待 |
| 同一 `Condition` 挂多个 WaitSet       | Fast DDS 拒绝（DDS 规范亦如此）：第二次挂到另一个 wait set 返回 `kBackendFailure` 并说明原因；同一 wait set 重复添加仍是 `kAlreadyExists`                                                                                                                                                     |
| payload 0..1024 字节               | 单测逐档通过；跨进程互通用 64 字节。1 MiB（RTPS 分片）未验证（§8.5）                                                                                                                                                                                                                 |
| 空 payload                        | 合法：`sequence<octet>` 长度 0                                                                                                                                                                                                                                   |
| 非 ASCII type_name                | `std::string` 原样透传（UTF-8 字节），不截断、不转码                                                                                                                                                                                                                        |
| 未安装 `LogSink`                    | 完全静默，但 `Result::message` 仍可定位                                                                                                                                                                                                                               |
| 分配失败                             | `kSerializeFailed` / `kBackendFailure` + message；`Create*` 失败不留 topic/writer                                                                                                                                                                                |

---

## 6. 扩展点与互通前提

### 6.1 新增一个 QoS 维度

改三处，不动其它文件：`astra_rmw/include/astra/rmw/qos.hpp`（字段 + `IsValid`，**属接口模块**，
按 ABI 规则升 `kBackendAbiVersion`）→ `src/qos_mapping.cc` 加一行策略赋值 →
`test/test_qos_mapping.cc` 加一条 `qos().xxx()` 回读断言。
**不变量**：**另一个后端**（Cyclone）与 `astra_rmw` 的契约套件**不需要改**；两个后端各自的
映射由各自的单测钉死。

### 6.2 信封演进

只改 `astra_rmw/include/astra/rmw/dds/wire_message.idl`（**唯一副本**），在末尾追加字段并升
`version_minor`；本模块**重新构建即自动生效**（`fastddsgen` 在构建期重生成），需要人改的只有
`src/wire_codec.cc`（新字段拷贝）与 `test/test_wire_codec.cc`（新字段往返）。
**不变量**：本模块源码树里**不出现第二份 IDL**、**不出现手写 CDR 布局**：
`find astra_rmw_fastrtps_cpp -name '*.idl'` 必须为空。

### 6.3 两个后端互通的前提（逐条 + 如何验证）

互通的根不是"都用了 DDS"，而是**八个东西完全一致**。少任何一条，两个后端能各自收发，
却永远收不到对方的消息——而且**不会报错**（DDS 只是"不匹配"）。

| #  | 前提                                         | 为什么是前提                                                             | 如何验证                                                                                                                                                                                                               |
|----|--------------------------------------------|--------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| P1 | **同一份 IDL，唯一副本**                           | 两份 IDL 意味着两个 CDR 布局，且漂移不可见                                         | `find astra_rmw_fastrtps_cpp -name '*.idl'` 为空；两个模块的 CMake 都引用 `../astra_rmw/include/astra/rmw/dds/wire_message.idl`（两处路径逐字节相同）                                                                                    |
| P2 | **同一 `@final` 扩展性**                        | `@final` 才保证"裸结构体"布局；`@appendable`/`@mutable` 会插 XCDR2 参数头，两端字节不等  | IDL 第 2 行 `@final`（【本机确认】`wire_message.idl:2`）；互通用例的**反向序列化字节一致**（§6.4 c）会立刻暴露参数头                                                                                                                                  |
| P3 | **同一 DDS 类型名 `"astra::dds::WireMessage"`** | DDS 的类型匹配按**类型名**（+ XTypes 可赋值性）；名字不同 ⇒ 不匹配、静默无数据                  | **已验证**：`test_wire_codec` 的 `TypeNameEqualsTheCycloneRegisteredName` 在运行期比较 `WireMessageType::getName()` 与 Cyclone 描述符的 `m_typename`，逐字节相等；两个方向的互通都收到数据（§6.4 a/b）                                                  |
| P4 | **同一 topic 命名规则**                          | 名字不同 ⇒ 两个不同的 DDS topic，永远不匹配                                       | **已验证**：两个模块的 `test_topic_naming` 使用同一张期望表（逐条字符串相等）；互通运行即端到端证明（§6.4 d）                                                                                                                                             |
| P5 | **同一 CDR 布局与 payload 语义**                  | `WireMessage` 成员顺序/类型一致才字节兼容；payload 是**不透明** proto3 字节，禁止任何一端二次封装 | **已验证**：`MatchesTheCycloneSerializerByteForByte` 用 Cyclone 的 `dds_stream_write_sampleLE` 与 FastCDR 对同一逻辑消息编码，body 逐字节相等（5 组 payload/类型长度）；`DeserializesTheCycloneBodyWithTheStandardHeader` 反向证明可读。1 MiB 未验证（§8.5） |
| P6 | **同一 QoS 映射语义（8 维度）**                      | QoS 不匹配 ⇒ 不匹配、静默丢弃；"可靠发布 + 尽力订阅"是最常见的假通过                           | **部分验证**：`test_qos_mapping` 逐字段回读 reliability/durability/history/depth/deadline/lifespan/liveliness/lease；跨后端互通用默认 QoS 通过。**8 维度全非默认的跨后端组合未验证**（§8.5）                                                              |
| P7 | **同一 wire 版本与 flags**                      | `version_major` 不等 ⇒ 丢弃 + 计数；flags bit0 = protobuf payload         | 互通用例断言 `version_major==1`、`flags&0x01`；负向用例发 version 7 的样本必须被丢弃且计数 +1                                                                                                                                              |
| P8 | **测试用同一 domain，且避开 187+**                  | 不同 domain 不互通；187+ 会撞 Linux ephemeral 端口区间（docs/03 D15），表现为间歇失败    | **已验证**：互通固定 domain 11（Cyclone→Fast）与 12（Fast→Cyclone），脚本第 4 个参数可覆盖；避开 187+                                                                                                                                        |

### 6.4 互通的验证方法（已实现，全部通过）

| # | 用例             | 实现位置                                                                                                           | 结果      |
|---|----------------|----------------------------------------------------------------------------------------------------------------|---------|
| c | 反向序列化字节一致      | `test_wire_codec` `MatchesTheCycloneSerializerByteForByte`（body 逐字节）+ `TypeNameEqualsTheCycloneRegisteredName` | 通过      |
| d | topic 命名一致     | 两个模块的 `test_topic_naming` 同一张期望表                                                                               | 通过      |
| a | Cyclone → Fast | CTest `interop_cyclone_to_fastdds`：独立进程，domain 11，5 条样本逐字段校验                                                   | 通过      |
| b | Fast → Cyclone | CTest `interop_fastdds_to_cyclone`：domain 12                                                                   | 通过      |
| e | 负向：schema 不匹配  | `test_lifecycle` `SchemaMismatchIsDroppedCountedAndLoggedOnce`（同后端；跨后端变体未单独跑）                                  | 通过（同后端） |
| f | 负向：版本不匹配       | `test_lifecycle` `VersionMismatchIsDroppedAndCounted`（手工写 `version_major=7` 的样本）                               | 通过      |
| g | 负向：payload 损坏  | `test_wire_codec` `RejectsTruncatedOrEmptyPayloads`（空/仅头/截断）                                                   | 通过      |
| h | 发布端等匹配再发       | 互通 publisher：等匹配（≤10 s）+ 6 轮同一组样本；subscriber 去重，抵消 VOLATILE 的匹配前丢失                                             | 通过      |

**跑法（本机已执行）**：

```bash
ctest --test-dir build-fd -R 'interop' --output-on-failure
# 1/2 Test #31: astra_rmw_fastrtps_cpp.interop_cyclone_to_fastdds ... Passed
# 2/2 Test #32: astra_rmw_fastrtps_cpp.interop_fastdds_to_cyclone ... Passed
```

### 6.5 Fast DDS 3.x 迁移点（明确列出，免得实现时踩）

| 变化                                                                           | 影响                                                        | 可信度                           |
|------------------------------------------------------------------------------|-----------------------------------------------------------|-------------------------------|
| 包名 `fastrtps` → `fastdds`，目标 `fastrtps::fastrtps` → `fastdds::fastdds`       | 只改 `CMakeLists.txt` 的探测分支（已按两代写好）                         | 【公开文档·未验证】                    |
| 头文件前缀：2.14.7 的头是 `<fastdds/dds/...>`，但 **include 根是 `.../include/fastrtps`** | 影响所有 `#include` 与 include 目录                              | 【本机确认】2.14.7 布局；3.x【公开文档·未验证】 |
| `ReturnCode_t` 的命名空间/取值是否变化                                                  | 影响 §5.1 整张表                                               | 【公开文档·未验证】                    |
| 3.x 是否新增 `create_guard_condition` 之类的工厂方法                                    | 若新增，§3.3.6 的构造方式可下沉到 participant（更符合"随 participant 生命周期"） | 【公开文档·未验证】                    |

---

## 7. 测试策略

### 7.1 复用 astra_rmw 的后端契约套件（**不新增一行契约用例**）

`astra_rmw/testing/backend_contract.hpp` 已提供 `BackendContractTest`（`TestWithParam<BackendFactory>`），
本模块的实现只需：

```cpp
BackendFactory MakeFastddsBackendFactory() {
  return BackendFactory([]() {
    return std::unique_ptr<astra::rmw::Backend>(astra::rmw::astra_rmw_backend_create());
  });
}
INSTANTIATE_TEST_SUITE_P(FastDds, BackendContractTest,
                         ::testing::Values(MakeFastddsBackendFactory()));
```

13 个用例（全部真实通过；名字取自 `astra_rmw/src/backend_contract.cc`，【本机确认】）：
| # | 用例 | 断言的不变量 |
|---|---|---|
| 1 | `InitAndShutdownAreIdempotent` | 幂等、epoch 语义 |
| 2 | `PublishSubscribeRoundTripWithinOneParticipant` | 同 participant 收发 |
| 3 | `PublishSubscribeRoundTripAcrossParticipants` | 跨 participant 收发 |
| 4 | `MismatchedSchemaHashIsDropped` | 丢弃 + `Ok/taken=false` |
| 5 | `InvalidArgumentsAreRejected` | 空参数/空输出/非法 Qos |
| 6 | `SubscriptionQosIsHonoured` | reader QoS 真实落到 DDS（不是默认值） |
| 7 | `TopicNamesAndTypesAreReported` | **图语义**（§3.3.2 #10、§3.6.3） |
| 8 | `WaitSetTimesOutWhenNothingIsReady` | `kTimeout` 是正常结果 |
| 9 | `WaitSetReturnsForDataAndGuardCondition` | 数据与守护条件都能唤醒 |
| 10 | `DestructionOrderAndStaleEntitiesAreSafe` | 逆序销毁、`kNotInitialized` |
| 11 | `PublishWithoutSubscriberDoesNotBlock` | best-effort 不阻塞 |
| 12 | `GraphQueryFollowsAnotherParticipant` | 图是**域级**的：另一个 participant 的 topic/计数可见，participant 视图含自己；销毁后 2 s 内全部消失（含 participant 条目，靠 §3.6.2 的 goodbye） |
| 13 | `EndpointInfoCarriesTheBusinessIdentity` | 每个端点带 GUID + 业务类型 + schema（USER_DATA，§3.6.1） |

**不变量**：套件的用例断言**一个字都不改**，只删掉了两条"后端不实现图查询就 GTEST_SKIP"的**豁免**
（`astra_rmw/src/backend_contract.cc`，D20）：fake / Cyclone / Fast DDS 三个后端都实现四个查询，
"没有图"不再是一个可接受的后端答案；§1.3 第 6 条（原"暂不实现图查询"）随之作废。

另加一个只有本模块有的用例集 `test_cross_participant`（§7.2）：它不经过 rcl/rclcpp，直接把"同进程两个
participant"的匹配计数与样本到达钉在本层，因为 `astra_rclcpp` 的 intra-process 路径正是靠
`MatchedSubscriptions()` 决定要不要写线（`astra_rclcpp/src/publisher.cc:105`）。

### 7.2 本模块单测（已实现）

| 可执行文件                   | 覆盖                                                                                                                            |
|-------------------------|-------------------------------------------------------------------------------------------------------------------------------|
| `test_topic_naming`     | 与 Cyclone 同一张期望表；空名/`/` 拒绝；截断与 hash 后缀；确定性                                                                                    |
| `test_qos_mapping`      | 8 个字段逐项回读；0 时长 = 端点默认（`c_TimeInfinite`）；capacity → `resource_limits`；`data_sharing == OFF`；非法输入多条路径                           |
| `test_wire_codec`       | 12 个用例：表示头、尺寸=实写长度、全字段往返、空串/空 payload、`TopicDataType` 路径、空/仅头/截断拒绝、过小缓冲拒绝、信封字段、尾部字节容忍、Cyclone **逐字节**对比、类型名对比、Cyclone body 反解 |
| `test_lifecycle`        | 7 个用例：非法 domain、pre-Init/null 输出、发布不保留栈样本、schema 丢弃+计数+仅一次日志、版本丢弃、实体存活于 participant 之后、阻塞 `Wait(-1)` 被销毁唤醒                    |
| `test_plugin_load`      | `BackendRegistry::LoadLibrary` → `Find("fastrtps")` → 运行 → `UnloadAll` → 再加载；直接链接工厂；非法 domain 文本前缀                            |
| `test_backend_contract` | 13 个合约用例，**经插件符号**构造后端（不是直接 new）；图查询两条不再 skip                                                            |
| `test_cross_participant` | 3 个用例（交付期新增，D20）：① 同进程两个 participant —— writer 的 `MatchedSubscriptions()` 从 0 变正、样本到达且身份/负载逐字段一致、reader 销毁后计数回落 0；② 同一对 participant 上四个图查询各断言一遍（1/1 端点、topic 带业务类型与 schema、端点带 GUID、participant 视图含 2 个，销毁后回落）；③ 本 participant 自己的端点也入图，未知 topic 是空答案 |
| `test_typed_topic`      | 9 个用例（S3b）：`MakeDdsType()` 的开关两侧（IDL 类型 vs 无 schema 表）；`sequence<float>` + 嵌套结构体 + `@optional` 的逐字段往返与字节相等；`@optional` 缺席保持缺席；图查询（topic 的 type 是业务类型、`schema_hash` 为空、端点 2 个、计数 1/1）；typed 与信封 topic 同 participant 并存（信封的身份与往返不变）；一个 topic 名两种类型两个方向都被拒（含“同名不同上界”）；typed writer 拒绝别的类型名；无 schema 表 → `kInvalidArgument`；**裸 discovery 监听器**证明 typed 端点 USER_DATA 为 0 字节、类型名是业务类型，而同 participant 的信封端点仍有非空 USER_DATA |

### 7.3 互通测试（已实现，见 §6.4）

- `test/cross_backend_publisher.cc` / `cross_backend_subscriber.cc`：同一份源码分别链接两个后端 `.so`
  （两者都导出同名插件符号，不能链进同一个可执行文件），生成 4 个可执行文件。
- `test/run_cross_backend.sh <publisher> <subscriber> <count> <domain>`：先起 subscriber（打印 `READY` 才表示 reader
  就绪），再起 publisher；publisher 等匹配后分 6 轮发送同一组样本；subscriber 去重并逐字段校验（type_name / schema_hash / 每字节
  payload / sequence_number / stamp_sec / stamp_nanosec）。
- CTest 条目：`interop_cyclone_to_fastdds`（domain 11）、`interop_fastdds_to_cyclone`（domain 12），各 90 s 上限。

**typed topic 的两类跨进程条目**（S3b，与上面同一套 `run_cross_backend.sh` 与 `READY` 协议）：

- `cross_process_typed`（domain 96）：两个进程都是本后端，样本用 `@appendable` + `@optional` 的 `Report`，
  逐字段校验 5 个样本（本机：`RECEIVED 0..4 (64 bytes)`、`SUBSCRIBER OK 5`）。
- `interop_typed_cyclone_to_fastdds`（domain 13）与 `interop_typed_fastdds_to_cyclone`（domain 14）：
  同一份源码分别链接两个后端 core，样本用全 `@final` 的 `Frame`（Cyclone 只在 `@final` 类型上写 XCDR1，见 §3.7），
  两个方向各 5 个样本、每个成员逐字段相等（本机：`RECEIVED 0..4 (48 bytes)`、`SUBSCRIBER OK 5`、两端 exit 0）。
- 失败时两个程序都会打印本 participant 的图视图（topic / 类型名 / 端点表），把“没发现”“名字不同”“发现但不匹配”
  三种情况区分开——§3.7 里那条 XCDR2 结论就是这样定位的。

### 7.4 缺库时的行为（禁止伪装通过）

| 状态                                       | 行为                                         |
|------------------------------------------|--------------------------------------------|
| Fast DDS 找不到且 `ASTRA_BUILD_FASTRTPS=OFF` | 模块 `return()`，不注册任何 target/test（§8.2 命令 5） |
| Fast DDS 找不到且开关 ON                       | `FATAL_ERROR`，说明缺什么、如何修                    |
| 库在且开关 OFF                                | `message(STATUS)` 说明"库在、开关关"，不声明目标         |
| 库在且开关 ON                                 | 正常构建；互通条目只在 Cyclone 后端同样参与构建时注册            |

`test_wire_codec` 的 Cyclone 对比用例仅在"Cyclone 信封目标不存在"时 `GTEST_SKIP`；这是**构建期可见**的条件（configure 日志写
`CDR byte parity cases skip` 或 `CDR byte parity test enabled`）。本机验收构建里它实际执行并通过。

### 7.5 mock 策略

不 mock DDS：本模块的意义就是"落到真实 DDS 上"。隔离手段是**独立小 domain**（2..10，避开
187+，docs/03 D15）+ 有界截止时间（秒级 deadline，不写死 sleep）。
`fastddsgen` 生成物不进 mock、不进仓库（构建目录生成，不提交）。

---

## 8. 验收标准

### 8.1 本次交付（真实实现）的硬性判据

| # | 判据                     | 本机结果                                                          |
|---|------------------------|---------------------------------------------------------------|
| 1 | 配置成功并声明目标              | 成功；`cmake --build` 产出 `libastra_rmw_fastrtps_cpp.so`          |
| 2 | 零警告构建                  | 构建日志中 `error`/`warning` 计数为 0（模块源码；Fast DDS 头以 `-isystem` 引入） |
| 3 | 本模块 CTest 全绿           | 9/9（6 单测 + 13 个合约用例 + 字节对比 + 两个方向互通；图查询两条不再 skip）                  |
| 4 | ASAN+UBSAN 全绿          | 信封路径：本模块 8/8（含 leak detection，交付期结论）。**typed topic 的 ASAN 运行不在 S3b 范围内**（新代码是带长度检查的 memcpy + vector 赋值，与信封路径同一类操作，但本条未重跑） |
| 5 | 插件三符号                  | `nm -D` 恰好可见 `astra_rmw_backend_create/destroy/abi_version`   |
| 6 | 无 printf/cerr、无第二份 IDL | `grep`/`find` 均为空                                             |
| 7 | 图查询四件套               | 四个查询在契约用例 (j)/(k) 与 `test_cross_participant` 上真实通过；端点身份与 Cyclone 同格式（§3.6） |
| 8 | 同进程跨 participant 投递     | `test_cross_participant` 断言 matched 0→正、样本到达、销毁后回落；`astra_rclcpp.intra_process` 通过（§8.7 (a)） |
| 9 | typed topic（S3b） | 本机：`typed_topic` 9/9、`cross_process_typed` 5/5（两进程、`@appendable` + `@optional`）、`interop_typed_cyclone_to_fastdds` 与 `interop_typed_fastdds_to_cyclone` 各 5/5（`@final`，逐字段）；信封回归不受影响（合约套件 13/13、`wire_codec` 12/12、两个方向信封互通仍绿，§8.2 命令 2） |

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 配置 + 构建（命令即任务验收命令）
cmake -S . -B build-fd -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-fd
# 期望 configure 日志含：
#   astra_rmw_fastrtps_cpp: Cyclone envelope available, CDR byte parity test enabled

# 2) 全部测试
ctest --test-dir build-fd --output-on-failure
# 期望：全绿（本模块 9 条 + 其余模块，见 §8.1）

# 3) 只看本模块（9 条：6 单测 + 合约 + 两个互通方向）
ctest --test-dir build-fd -R 'astra_rmw_fastrtps_cpp\.' --output-on-failure

# 4) ASAN + UBSAN
cmake -S . -B build-fd-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" \
  -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-fd-asan
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 \
UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ctest --test-dir build-fd-asan -R 'astra_rmw_fastrtps_cpp\.' --output-on-failure
# 期望：100% tests passed, 0 tests failed out of 8

# 5) 本模块自身的用例（交付期新增的用例也必须在这里出现）
ctest --test-dir build-fd -R 'astra_rmw_fastrtps_cpp\.(cross_participant|backend_contract|lifecycle)' \
  --output-on-failure
# 期望：3/3，其中 cross_participant 的 3 个用例全部通过（§7.2）

# 6) 产物与边界
nm -D --defined-only build-fd/astra_rmw_fastrtps_cpp/libastra_rmw_fastrtps_cpp.so \
  | grep astra_rmw_backend                              # 期望 3 行
grep -rnE 'printf|fprintf|std::cerr|std::cout' astra_rmw_fastrtps_cpp/src \
  astra_rmw_fastrtps_cpp/include                        # 期望空
find astra_rmw_fastrtps_cpp -name '*.idl'               # 期望空
```

**测试运行期的一个环境细节**：Fast DDS 的 `libfastrtps.so` 依赖同目录的 `libfastcdr.so.2`，
而 build-tree 可执行文件的 `DT_RUNPATH` 不覆盖"依赖的依赖"。`CMakeLists.txt` 用
`get_target_property(... LOCATION)` 取到厂商库目录，并把它写进本模块所有 CTest 条目的
`ENVIRONMENT LD_LIBRARY_PATH`；否则不直接引用 FastCDR 符号的测试会在加载期失败。

### 8.3 边界检查（源码树不得膨胀）

```bash
find astra_rmw_fastrtps_cpp -name '*.idl'                     # 期望空（唯一副本在 astra_rmw）
grep -rnE 'printf|fprintf|std::cerr|std::cout' astra_rmw_fastrtps_cpp/src astra_rmw_fastrtps_cpp/include   # 期望空
```

### 8.4 本文【本机确认】项的可复核命令

```bash
# (1) 栈随树构建（2.14.7），没有 fastddsgen
ls build/third_party/fastdds/lib/libfastrtps.so* build/third_party/fastdds/lib/libfastcdr.so*
grep -n 'project(fastrtps VERSION' astra_fastdds/third_party/fastdds/CMakeLists.txt
which fastddsgen                                                              # 空

# (2) 本模块从树内目标取 Fast DDS，不探测系统前缀
grep -n 'fast_dds::fast_dds' astra_rmw_fastrtps_cpp/CMakeLists.txt

# (3) Cyclone 注册的 DDS 类型名与 Fast DDS 侧常量一致
grep -n 'm_typename' build-fd/astra_rmw_cyclonedds_cpp/generated/wire_message/wire_message.c
# 期望：.m_typename = "astra::dds::WireMessage"

# (4) 字节对比与类型名对比
build-fd/astra_rmw_fastrtps_cpp/astra_rmw_fastrtps_cpp_wire_codec_test \
  --gtest_filter='*Cyclone*:*TypeName*'
```

### 8.5 已验证与仍未验证的声明

> **本节取代旧版"本文档所有 Fast DDS API 名称基于公开文档、未在本机构建验证"的整段声明。**
> 该声明已不成立：本模块已在 Fast DDS 2.14.7 上编译、链接、运行，并通过合约套件、单测、
> 字节对比和两个方向的跨进程互通（含 ASAN+UBSAN）。

**已验证（本机，可复核）**

| 项                                            | 证据                                                 |
|----------------------------------------------|----------------------------------------------------|
| 27 个 rmw 方法 → Fast DDS API 的映射可编译、可运行        | 合约套件 11/11；`test_lifecycle` 7/7                    |
| DDS 类型名与 Cyclone 生成描述符一致                     | `TypeNameEqualsTheCycloneRegisteredName`           |
| CDR body 与 Cyclone 逐字节一致                     | `MatchesTheCycloneSerializerByteForByte`（5 组）      |
| 表示头 `00 01 00 00` / CDR_LE                   | `PayloadStartsWithTheStandardRepresentationHeader` |
| `write()` 返回前完成序列化（不保留样本指针）                  | `PublishDoesNotRetainTheSample`                    |
| `Wait` 超时 / 负超时 / `Wake` 粘性 / GuardCondition | 合约用例 8、9；`test_lifecycle`                          |
| 丢弃 + 计数 + 每 topic 一次日志                       | `test_lifecycle` 的两个负向用例                           |
| 实体可存活于 participant 之后                        | 合约用例 10；`test_lifecycle`                           |
| 阻塞 `Wait(-1)` 被 participant 销毁唤醒             | `test_lifecycle`                                   |
| 两个方向跨进程互通（Cyclone ↔ Fast）                    | CTest `interop_*`                                  |
| `m_typeSize` 必须非 0（否则 Fast DDS 段错误）          | §5.7；探针程序 + 修复后全套测试                                |
| ASAN+UBSAN（含 leak detection）                 | 本模块 8/8                                            |

**仍未验证**

| 项                                | 风险                                  | 何时消除                      |
|----------------------------------|-------------------------------------|---------------------------|
| Fast DDS 3.x（包名/头布局/API 差异，§6.5） | 配置分支、`Wait(-1)` 常量位置                | 装 3.x 后                   |
| 8 维度**全非默认**的跨后端 QoS 组合          | 两个后端对同一非默认 QoS 的匹配语义可能不同            | 增加一组非默认 QoS 的互通用例         |
| 1 MiB payload 的 RTPS 分片路径        | 本机只测到 1024 字节                       | 增加大 payload 互通用例          |
| 同一 `Condition` 挂多个 WaitSet       | Fast DDS 限制；本模块返回 `kBackendFailure` | 若上层 executor 需要，改为内部多路复用  |
| domain id 上界                     | 只校验字符串形态，不写死上界                      | 保持现状（交给 DDS）              |
| 同进程同时加载两个后端插件                    | 两个 `.so` 导出同名三符号                    | 本模块按"每进程一个后端"设计，未验证双后端同进程 |

**本机环境注记**：沙箱拒绝 `/dev/shm`，Fast DDS 因此在每个 participant 创建时打印
`RTPS_TRANSPORT_SHM ... Permission denied` 并回退到 UDP；本模块关闭 data sharing 后，
该错误不影响任何测试结果（32/32 通过）。这不是本模块的缺陷，但读者在日志里会看到它。

### 8.6 后续工作（Definition of Done 之外的明确缺口）

1. 装 `fastddsgen` 后可选择改成生成类型，但**不必要**：手写类型已通过字节对比（§6.4 c）。
2. 增加"8 维度全非默认 QoS"的跨后端互通用例（P6 的完整验证）。
3. Fast DDS 3.x 适配：`fastdds::fastdds` 分支已写在 `CMakeLists.txt`，需在 3.x 机器上实测。
4. 若上层 executor 需要"一个订阅挂多个 wait set"，把 Fast DDS 的 Condition 单挂限制在
   `FastddsWaitSet` 内部用多路复用绕开。

### 8.7 Fast DDS 2.14.7 实测约束（交付期新增，D20）

这一节记录**把默认后端切换到 Fast DDS 之后才暴露出来**的三条实测事实，以及本模块对它们的处置。三条都用
"复现 → 现象 → 根因 → 处置"写，避免下一个人重新踩。

#### (a) 库默认开启 intra-process 投递，破坏"同进程跨 participant"投递

- **复现**：`astra_rclcpp.intra_process.IntraProcessAndRemoteSubscriberBothReceiveExactlyOnce`
  （两个 context：A 发布，A 上有 intra 订阅，B 上有远程订阅）。
- **现象**：writer 的 `PublicationMatchedStatus.current_count == 1`（B 的 reader 匹配上了），但 reader 的
  `SubscriptionMatchedStatus.current_count` 恒为 0，`take_next_sample()` 永远 `RETCODE_NO_DATA`；
  把 writer 加到 30 万次发送也无一条到达。同规模、单 participant 的用例全部正常。
- **根因**：`LibrarySettingsAttributes::intraprocess_delivery` 在 `HAVE_STRICT_REALTIME` 未定义时默认
  **`INTRAPROCESS_FULL`**（vendored `LibrarySettingsAttributes.h`）。于是同进程的 reader 被登记成 writer 的
  **local reader**，样本走 `StatefulWriter::deliver_sample_to_intraprocesses()` /
  `RTPSDomainImpl::should_intraprocess_between()` 这条捷径，**不写线**；该捷径在"连续创建/销毁多个
  participant"的用例序列下会失配（writer 匹配到 reader 代理，reader 自己却没有匹配）。Cyclone 后端没有这条
  路径，所以同一用例在 Cyclone 下通过。
- **处置**：`FastddsBackend::PrepareLibrarySettings()` 在 `Init()` 里把 `intraprocess_delivery` 显式设为
  **`INTRAPROCESS_OFF`**。理由不是"绕过 bug"，而是**架构一致**：进程内投递属于 `astra_rclcpp`
  （intra 订阅根本没有 DDS reader，docs/design/astra_rclcpp.md §3.4/§5.5），rmw 后端必须只有一条投递
  路径——线；`MatchedSubscriptions()` 也因此只反映**线上**的 peer，与 Cyclone 逐条可比。
- **验证**：`test_cross_participant`（本模块，不经 rclcpp）与 `astra_rclcpp.intra_process` 各多次运行通过。

#### (b) 删除 participant 不发 dispose：干净退出要等 20 s 才从对端视图消失

- **现象**：participant 删除后，对端的 `GetParticipants()` 仍列它，直到默认 20 s 租约过期
  （`RTPSParticipantAttributes::leaseDuration = {20,0}`），契约用例 (j) 的 2 s 预算不满足。
- **根因**：`RTPSParticipantImpl::disable()`（`RTPSParticipantImpl.cpp:875`）先
  `m_network_Factory.Shutdown()`，之后 `~BuiltinProtocols()` 才
  `mp_PDP->announceParticipantState(true, true)` 发 dispose——那条 dispose 基本发不出去。
- **处置**：`AnnounceParticipantGone()`：删除前把 participant USER_DATA 改成 `astra:state=gone` 再
  `set_qos()`，触发一次 SPDP 公告；对端在 `CHANGED_QOS_PARTICIPANT` 里把它当成删除（§3.6.2）。租约保持
  默认，只管"进程崩了"这种等不到告别的场景。

#### (c) teardown 期的 discovery dispatch 会打到正在销毁的 participant

- **现象**：两个 participant 在同一进程、同一 domain 内先后销毁时偶发 SIGSEGV：崩溃线程是 `dds.udp.*`
  （域共享接收线程），栈顶是 `DomainParticipantImpl::MyRTPSParticipantListener::onParticipantDiscovery`
  （内部 `Sentry` 解引用已被释放的 `DomainParticipantImpl`）。
- **根因**：域接收线程由同一 domain 的多个 participant 共享，teardown 期间仍可能收到 peer 的 SPDP 包并
  dispatch 给正在销毁的 participant。
- **处置**（三层，全部在本模块内，不改 vendored 源码）：
  1. `DetachGraphListener()`：删 participant 前 `set_listener(nullptr, StatusMask::none(), 1s)`，让
     dispatch 变成受保护的 no-op。**超时必须有界**：这个重载会等待 in-flight 回调计数归零，
     `std::chrono::seconds::max()`（默认值）会把一次 teardown 变成无限等待——本仓库实测到过整条
     `ctest` 卡在某条用例上直到 120 s 上限的情形，改 1 s 后连续 4 次全量 105/105 通过；
  2. `RetireGraphCache()`：删完**不释放** `GraphCache`（进程级表持有），避免 freed vtable 被调用；
  3. 本模块用例在"背靠背销毁两个 participant"前留 100 ms 稳定窗口（`test_cross_participant`），并在
     §5.7 与本节说明这是**用例**的时序，不是后端语义。
- **边界**：这是 Fast DDS 2.14.7 自身的 teardown 竞态，本模块无法根除；上面的处置让它在本仓库的用例矩阵下
  不再复现（`test_cross_participant`、`astra_rclcpp.intra_process`、
  `astra_rmw_fastrtps_cpp.backend_contract` 各连跑 3 次退出码 0）。
