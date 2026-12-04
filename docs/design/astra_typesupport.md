# astra_typesupport 模块详细设计

> 状态：契约冻结稿（M2）
> 上游契约：`docs/00-system-architecture.md` §3/§4/§5/§6/§11、`docs/02-wire-protocol.md` §3/§4/§5、
> `docs/01-module-design-template.md`、`docs/03-decisions.md` D6/D7/D8
> 实现语言：C++17，头文件 `.hpp`，源文件 `.cc`，命名空间 `astra::typesupport`

## 1. 定位与边界

**一句话定位**：消息在 Astra 运行时的身份与字节转换——把「这是哪个消息类型、它的 schema 是什么、字节怎么来怎么去」
抽象成 `TypeSupport`，并提供进程级类型注册表，供 `astra_idl` 生成的代码注册、供 `astra_rmw`/`astra_rcl` 查询。

### 1.1 做什么

1. **类型身份**：`TypeSupport::type_name()`（全限定名，如 `"astra.msg.v1.VehicleState"`）与
   `schema_hash()`（32 位小写十六进制，`docs/02-wire-protocol.md` §5）。
2. **字节转换**：`serialize`（消息 → bytes，先按 `ByteSizeLong()` 定长再写）、`deserialize`（bytes → 消息，
   热路径直接吃 `const uint8_t* + size`，不做输入拷贝）。
3. **类型擦除下的所有权**：`create_message()` 返回 `std::unique_ptr<void, MessageDeleter>`，
   运行时无需知道具体类型即可创建与销毁消息。
4. **类型注册与查询**：`TypeRegistry`（注册 / 查找 / 枚举 / 清空，`std::shared_mutex`），
   以及生成代码调用的自由函数 `register_type_support()`（失败时同时设置 rcutils 错误状态）。
5. **Protobuf 适配与生成代码契约**：`ProtobufTypeSupport<MessageT>` 模板（唯一实现）加上 §3.4 冻结的
   `astra_generated::<符号名>_*` 符号形状。两者共同构成 `astra_idl` 的落地接口。

### 1.2 不做什么

1. **不生成代码**：`.proto` → 代码与元信息属于 `astra_idl`；本模块只定义并**验证**它生成的符号形状（§3.4），
   不调用 protoc、不解析 `.proto`、不计算 schema hash。
2. **不认识 DDS**：没有 topic、sample、信封、CDR；`WireMessage` 及其编码属于 `astra_rmw` 与后端插件。
3. **不做 QoS / 发现 / 图信息**：属于 `astra_rmw`、`astra_rcl`。
4. **不依赖 rcl / rclcpp / rmw / logging / clock**：不打印任何内容、不读时钟、不做日志上报；
   故障只用「返回值 + 线程局部 error state」表达（架构 §5 的 C 基础设施层模型）。
5. **不做 schema 兼容性演进与版本协商**：hash 只做相等比较（线协议 §3/§5）；不匹配时丢弃样本是接收端策略，
   不在本模块实现。

### 1.3 依赖规则

- 允许依赖：C++17 标准库、`astra::rcutils`（错误状态）、protobuf **运行库**。
- 禁止依赖：`astra_rcl` / `astra_rmw` / 任何 DDS SDK / `astra_logging` / `astra_clock` / `astra_rcpputils`。
- 反向：`astra_rmw`、`astra_rcl`、`astra_rclcpp` 依赖本模块；本模块不反向引用任何上层模块——
  `nm -u libastra_typesupport.a` 中只允许出现 `astra_rcutils_*`（§8.2 第 7 条，实测只有
  `astra_rcutils_set_error_state_with_ret`）。

## 2. 依赖

| 依赖                                                           | 用途                                                                                                         |
|--------------------------------------------------------------|------------------------------------------------------------------------------------------------------------|
| `<google/protobuf/message.h>`（protobuf 3.21 运行库）             | `ByteSizeLong()` / `SerializeToArray()` / `ParseFromArray()` / `GetCachedSize()` / `IsInitialized()` / 虚析构 |
| `<memory>`                                                   | `std::unique_ptr<void, MessageDeleter>`、`std::shared_ptr<const TypeSupport>`                               |
| `<vector>`、`<cstdint>`、`<cstddef>`                           | 字节缓冲区与长度（`std::vector<std::uint8_t>`）                                                                      |
| `<map>`、`<shared_mutex>`、`<string>`                          | 注册表容器（有序，顺带保证 `type_names()` 有序）与读写锁                                                                       |
| `<cstring>`                                                  | 类型名 / schema hash 的逐字比较                                                                                    |
| `<new>`、`<type_traits>`、`<utility>`、`<limits>`、`<exception>` | `new (std::nothrow)`、`static_assert`、`std::move`、`INT_MAX` 上界、反序列化异常边界                                     |
| `astra::rcutils`（`astra/rcutils/error_handling.hpp`）         | 线程局部 error state 与 `ASTRA_RCUTILS_SET_ERROR`                                                               |
| `Threads::Threads`（pthread）                                  | `std::shared_mutex`（库）与 `std::thread`（测试）的底层实现                                                             |
| gtest（仅测试）                                                   | 单测框架                                                                                                       |
| `protoc`（仅测试构建期，经 CMake 变量 `ASTRA_PROTOC_EXECUTABLE`）        | 把 test-only `.proto` 编译成 `vehicle_state.pb.{h,cc}`                                                         |

依赖方向图：

```text
   protobuf 运行库                 astra_rcutils（错误状态）
          |                              |
          +--------------+---------------+
                         |
                 astra_typesupport        （本模块）
                         |
        astra_rmw / astra_rcl / astra_rclcpp
```

与 `docs/00-system-architecture.md` §3 的对齐：矩阵中本模块「允许依赖 `astra_rcutils`、Protobuf」、
「禁止依赖具体 DDS 后端」。实现完全一致：唯一的 Astra 依赖是 `astra::rcutils`，protobuf 只用到运行库，
没有任何 DDS 符号。

protobuf 为什么是**公开**依赖：`include/astra/typesupport/protobuf_type_support.hpp` 直接
`#include <google/protobuf/message.h>` 并在模板体里使用 `google::protobuf::Message`，使用者 instantiate 模板时
必须能看到该头文件与 `libprotobuf`，因此 `CMakeLists.txt` 用
`target_include_directories(astra_typesupport SYSTEM PUBLIC <protobuf include dir>)` 与
`target_link_libraries(astra_typesupport PUBLIC <protobuf library>)` 导出**解析后的路径**，而不是导出
`astra::protobuf`：`astra_find_protobuf()` 把 `astra::protobuf` 建成一个**不在 `astraTargets` 导出集**里的
INTERFACE 目标，顶层 `install(EXPORT astraTargets ...)` 会拒绝引用它的目标（`cmake/astra_protobuf.cmake`
在本模块边界之外，不改）。测试目标用 `astra::protobuf` 即可——它们不安装、不导出。

## 3. 对外接口契约

### 3.0 通用约定（对全部头文件生效）

- 头文件位于 `astra_typesupport/include/astra/typesupport/`，全部自包含；`astra_add_header_check` 把
  3 个公开头各自编译成一个 TU（`header_self_containment/0..2.cc`）作为构建期契约。
- 命名空间 `astra::typesupport`；类名 `PascalCase`，函数/方法 `snake_case`，数据成员 `snake_case_`。
- **错误模型**（架构 §5）：可失败函数返回 `bool`，失败时设置**调用线程**的 rcutils error state；
  错误文案形如 `"<file>:<line>: astra_typesupport: <消息>"`——`file:line` 由 `ASTRA_RCUTILS_SET_ERROR` 自动加，
  `astra_typesupport:` 前缀指明来源模块。唯一的异常是容器分配失败（`std::string`/`std::vector` 抛出的
  `std::bad_alloc`），本模块不转换它：错误状态的核心用途是「诊断」，而 `bad_alloc` 必须向上传播。
- **指针与生命周期**：`type_name()`/`schema_hash()` 返回的指针在**该 TypeSupport 对象存活期间**有效
  （`ProtobufTypeSupport` 持有 `std::string` 成员，构造后不再修改）。
  `TypeSupportPtr` 是 `std::shared_ptr<const TypeSupport>`：注册表里发布的是同一个对象，
  调用方拿到的永远是 const 接口。
- **线程安全**：默认「同一对象可并发只读调用」，逐项声明见 §3.6。
- **字节序与格式**：本模块不解释字节内容，`serialize` 产出的就是「该消息的 protobuf 二进制」
  （线协议 §4），信封、CDR、topic 名一律不在这里。

### 3.1 头文件清单

| 头文件                                           | 引入的公开内容                                                                  | 自包含 include                                                                                                                                                                                               |
|-----------------------------------------------|--------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `astra/typesupport/type_support.hpp`          | `MessageDeleter`、`TypeSupport`、`TypeSupportPtr`、`is_valid_schema_hash()` | `<cstddef>`、`<cstdint>`、`<memory>`、`<vector>`                                                                                                                                                             |
| `astra/typesupport/protobuf_type_support.hpp` | `ProtobufTypeSupport<MessageT>`                                          | `<google/protobuf/message.h>`、`astra/rcutils/error_handling.hpp`、`type_support.hpp`、`<cstddef>`、`<cstdint>`、`<exception>`、`<limits>`、`<memory>`、`<new>`、`<string>`、`<type_traits>`、`<utility>`、`<vector>` |
| `astra/typesupport/type_registry.hpp`         | `TypeRegistry`、`register_type_support()`                                 | `type_support.hpp`、`<map>`、`<shared_mutex>`、`<string>`、`<vector>`                                                                                                                                         |

`type_support.hpp` 不含任何 protobuf / rcutils 头文件：类型无关的核心只依赖标准库，这是「运行时核心不绑定
Protobuf」的结构保证（§6.1）。

### 3.2 `type_support.hpp`——类型无关的核心

```cpp
namespace astra {
namespace typesupport {

struct MessageDeleter {
  void operator()(void* message) const;
};

class TypeSupport {
 public:
  virtual ~TypeSupport();

  virtual const char* type_name() const = 0;
  virtual const char* schema_hash() const = 0;

  virtual bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const = 0;
  virtual bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const = 0;
  bool deserialize(const std::vector<std::uint8_t>& buffer, void* message) const;

  virtual std::unique_ptr<void, MessageDeleter> create_message() const = 0;

  bool matches(const char* type_name, const char* schema_hash) const;
};

using TypeSupportPtr = std::shared_ptr<const TypeSupport>;

bool is_valid_schema_hash(const char* hash);

}  // namespace typesupport
}  // namespace astra
```

| 成员                                    | 前置                                                                                          | 后置                                                                                     | 错误路径                                                                                                      |
|---------------------------------------|---------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------|
| `MessageDeleter::operator()(message)` | `message` 必须是 `create_message()` 返回的指针（即消息的 `google::protobuf::Message` 基类子对象地址）或 `nullptr` | 调用虚析构并释放 `new (std::nothrow)` 分配的内存；`nullptr` 直接返回（失败的 `create_message()` 必须可销毁）       | 不抛；传非法指针对应 UB（调用方违反前置条件）                                                                                  |
| `type_name()`                         | 无                                                                                           | 全限定名，非空，指针随对象存活                                                                        | 不抛                                                                                                        |
| `schema_hash()`                       | 无                                                                                           | 32 个小写十六进制字符，非空，指针随对象存活                                                                | 不抛                                                                                                        |
| `serialize(message, buffer)`          | `message` 是该类型消息的指针                                                                         | 成功：`buffer` 恰为序列化字节（空消息为 0 字节），返回 `true`；失败：返回 `false`，设置 error state，`buffer` **被清空** | `message == nullptr`、超过 proto 的 `INT_MAX` 上限、protobuf 序列化失败；`buffer` 扩容失败抛 `std::bad_alloc`               |
| `deserialize(data, size, message)`    | `message` 是该类型消息的指针；`data == nullptr` 仅当 `size == 0`                                        | 成功：`message` 的内容即该字节序列，返回 `true`；失败：返回 `false`，设置 error state                          | 空指针、`size` 超过 `INT_MAX`、字节非法。**不抛异常**（解析器抛出的任何异常都在函数内被捕获并转成 `false`）；失败后 `message` 内容未定义（可能被部分写入），调用方必须丢弃 |
| `deserialize(buffer, message)`（非虚）    | 同三参数版本                                                                                      | 等价于 `deserialize(buffer.data(), buffer.size(), message)`，**不拷贝**                       | 同三参数版本                                                                                                    |
| `create_message()`                    | 无                                                                                           | 默认构造的消息，由 `MessageDeleter` 销毁；分配失败返回空 `unique_ptr` 并设置 error state                     | 构造抛出的异常被捕获并转成「空指针 + error state」                                                                          |
| `matches(name, hash)`                 | 两个参数都可为 `nullptr`/空串                                                                        | 每个参数**非空时**才逐字比较；`matches(nullptr, nullptr) == true`                                   | 不抛                                                                                                        |
| `is_valid_schema_hash(hash)`          | `hash` 可为 `nullptr`                                                                         | 恰好 32 个小写十六进制字符（`[0-9a-f]`）时为 `true`，其余（`nullptr`、空串、31/33 字符、大写、非 hex、含空格）一律 `false`  | 不抛，无分配，最多读 33 字节                                                                                          |

不变量（本模块所有实现共享）：

1. **类型擦除入口统一**：`serialize`/`deserialize`/`create_message` 交换的 `void*` 永远是「消息对象的地址」，
   它对单继承的消息同时也是 `google::protobuf::Message` 基类子对象的地址。因此用户可以把自己的
   `MessageT*` 直接交给 `serialize`/`deserialize`，也可以把 `create_message()` 的结果原样交回。
2. **失败即无声**：失败时只写 error state，绝不打印、绝不 abort（架构 §5：基础设施不得自行退进程）。
3. **空消息合法**：空消息序列化为 0 字节，`deserialize(nullptr, 0, msg)` 必须成功——否则「默认值消息」无法往返。

### 3.3 `protobuf_type_support.hpp`——唯一实现

```cpp
template <typename MessageT>
class ProtobufTypeSupport final : public TypeSupport {
 public:
  static_assert(std::is_base_of_v<::google::protobuf::Message, MessageT>, "...");

  using TypeSupport::deserialize;   // 见下方「重载隐藏」说明
  ProtobufTypeSupport(std::string type_name, std::string schema_hash);

  const char* type_name() const override;
  const char* schema_hash() const override;
  bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const override;
  bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const override;
  std::unique_ptr<void, MessageDeleter> create_message() const override;

 private:
  std::string type_name_;
  std::string schema_hash_;
};
```

| 成员               | 前置/参数         | 后置                                                                                                                                             | 错误路径                                        |
|------------------|---------------|------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------|
| 构造函数             | 两个字符串；**不校验** | 保存副本；`type_name()`/`schema_hash()` 返回其 `c_str()`                                                                                               | 不抛（除 `std::string` 的 `bad_alloc`）           |
| `serialize`      | 同基类           | `buffer.resize(ByteSizeLong())` 后 `SerializeToArray`，并要求 `GetCachedSize()` 与预期字节数一致；空消息走 `buffer.clear()` 分支，不调用 `SerializeToArray`（避免向空缓冲区写入） | 同基类；`ByteSizeLong() > INT_MAX` 视为失败         |
| `deserialize`    | 同基类           | 内部用 `ParseFromArray`，`size == 0` 时传一个指向局部常量的有效指针（protobuf 要求非空指针），不读该字节                                                                        | 同基类；捕获 `std::exception` 与 `...` 后返回 `false` |
| `create_message` | 无             | `new (std::nothrow) MessageT()`，经 `Message*` 转成 `void*` 后交给 `MessageDeleter`                                                                   | 构造异常/分配失败 → 空 `unique_ptr` + error state    |
| `static_assert`  | 编译期           | `MessageT` 必须派生自 `google::protobuf::Message`，否则编译失败                                                                                            | —                                           |

**重载隐藏**：派生类里声明的 `deserialize(const uint8_t*, size_t, void*)` 会隐藏基类的
`deserialize(const vector<uint8_t>&, void*)`。模板里显式写 `using TypeSupport::deserialize;`，
让持有具体类型 `ProtobufTypeSupport<T>` 的调用方也能用便利重载；不写这一行，便利重载只对
`TypeSupport&`/`TypeSupportPtr` 可见（实现里没有新增符号，只是可见性修复）。

**为什么模板而不是 `.cc`**：`astra_idl` 生成 `ProtobufTypeSupport<生成的消息>` 的 instantiate，
本模块永远不需要知道任何具体消息类型——新增消息类型不需要重新编译本模块（§6.2 的不变量）。

### 3.4 生成代码契约（与 `astra_idl` 的冻结接口）

对 proto 消息 `astra.msg.v1.VehicleState`，生成器必须产出如下形状（符号名 = proto 全限定名把 `.` 换成 `_`）：

```cpp
// vehicle_state.astra.hpp
#include "astra/typesupport/type_support.hpp"

namespace astra_generated {
extern const char astra_msg_v1_VehicleState_type_name[];      // "astra.msg.v1.VehicleState"
extern const char astra_msg_v1_VehicleState_schema_hash[];    // 32 个小写十六进制
::astra::typesupport::TypeSupportPtr astra_msg_v1_VehicleState_type_support();
}  // namespace astra_generated
```

```cpp
// vehicle_state.astra.cc
#include "vehicle_state.astra.hpp"
#include <memory>
#include "astra/typesupport/protobuf_type_support.hpp"
#include "astra/typesupport/type_registry.hpp"
#include "vehicle_state.pb.h"

using ::astra::typesupport::ProtobufTypeSupport;   // 生成器在 .cc 顶部放 using 声明，
using ::astra::typesupport::TypeSupportPtr;        // 因此下方可以直接写裸 TypeSupportPtr

namespace {
TypeSupportPtr make() {
  return std::make_shared<ProtobufTypeSupport<::astra::msg::v1::VehicleState>>(
      ::astra_generated::astra_msg_v1_VehicleState_type_name,
      ::astra_generated::astra_msg_v1_VehicleState_schema_hash);
}
}  // namespace

const char astra_generated::astra_msg_v1_VehicleState_type_name[] = "astra.msg.v1.VehicleState";
const char astra_generated::astra_msg_v1_VehicleState_schema_hash[] = "<32 hex>";

TypeSupportPtr astra_generated::astra_msg_v1_VehicleState_type_support() {
  static TypeSupportPtr ts = make();
  return ts;
}

[[maybe_unused]] const bool astra_msg_v1_VehicleState_registered =
    ::astra::typesupport::register_type_support(
        astra_generated::astra_msg_v1_VehicleState_type_support());
```

冻结规则（逐条都有测试锁定，见 §7.1 的 `generated_sample` 与 `handwritten_generated_sample.{hpp,cc}`）：

1. **符号名**：`<符号名> = proto 全限定名，把点号替换成下划线`；三个符号
   `_type_name`、`_schema_hash`、`_type_support()` 都在命名空间 `astra_generated` 中声明。
2. **`_type_name`** 是 proto 全限定名（与 `Descriptor::full_name()` 一致）；**`_schema_hash`**
   是 `hex(SHA-256(FileDescriptorSet(该 .proto 及其依赖)))[0:32]`（线协议 §5），由 `astra_idl` 在生成期计算，
   本模块只要求它是 32 个小写十六进制（`is_valid_schema_hash`，注册时强制）。
3. **`_type_support()` 必须返回同一个实例**：函数内 `static TypeSupportPtr`（C++11 起的线程安全初始化），
   因此多次调用得到同一个对象，注册表里存的也是它。
4. **注册对象**：`[[maybe_unused]] const bool <符号名>_registered` 位于**全局命名空间**（TU 级，
   `const` 默认内部链接），初值来自 `register_type_support(...)`。`[[maybe_unused]]` 是契约的一部分：
   没有它，`-Wall` 会对「定义了但没用到」的 TU 级变量报警（本仓库要求零警告）。
5. **静态初始化期：注册必须能安全发生。** `TypeRegistry::instance()` 是**函数内静态**且构造函数无依赖
   （内部只有 `shared_mutex` 与空 `map`），所以第一个注册它的 TU 会顺带完成注册表构造；注册表不引用
   任何其它静态对象，不存在静态初始化顺序问题。注册对象本身是 `bool`，没有析构函数，也不会在退出期
   回调注册表。
6. **生成物不依赖本模块的其它符号**：只用到 §3.2/§3.3/§3.5 的公开符号（`ProtobufTypeSupport`、
   `TypeSupportPtr`、`register_type_support`），不碰 `TypeRegistry` 内部实现。
7. **同名同 hash 重复注册是幂等的**（多个 TU 编译同一 proto 时合法）；同名不同 hash 注册失败并写 error，
   文案含类型名与两个 hash（§3.5）。**这是跨版本混链的探测手段**：不会静默采用错误 schema。

`astra_idl` 不允许生成第二套注册表或第二种符号形状；改动本节等同改 `astra_idl` 的生成契约，
需要同步 `docs/03-decisions.md` D7。

测试用的**手写样例**：`astra_typesupport/test/handwritten_generated_sample.{hpp,cc}` 逐字按上面两段写，
配合 test-only `astra_typesupport/test/proto/vehicle_state.proto`（`package astra.msg.v1`）经 `protoc` 生成的
`vehicle_state.pb.{h,cc}` 编译进 `astra_typesupport.generated_sample` 测试二进制。
它不是生成器，只是「契约可编译、可静态注册、可端到端往返」的活证据；真实生成物由 `astra_idl` 产出。

### 3.5 `type_registry.hpp`——注册表

```cpp
class TypeRegistry {
 public:
  static TypeRegistry& instance();

  bool register_type(TypeSupportPtr ts, std::string* error);
  TypeSupportPtr find(const std::string& type_name) const;
  bool has(const std::string& type_name) const;
  std::vector<std::string> type_names() const;
  void clear();

  TypeRegistry(const TypeRegistry&) = delete;
  TypeRegistry& operator=(const TypeRegistry&) = delete;

 private:
  TypeRegistry();
  ~TypeRegistry();

  mutable std::shared_mutex mutex_;
  std::map<std::string, TypeSupportPtr> types_;
};

bool register_type_support(TypeSupportPtr ts);
```

| 成员                          | 前置                                     | 后置                                                                 | 错误路径                      |
|-----------------------------|----------------------------------------|--------------------------------------------------------------------|---------------------------|
| `instance()`                | 无                                      | 进程内唯一实例，首次调用构造；无依赖、无 I/O                                           | 不抛（除 `map` 的 `bad_alloc`） |
| `register_type(ts, error)`  | `ts` 可为 `nullptr`；`error` 可为 `nullptr` | 见下方语义；成功时**不写** `*error`                                           | 见下方五条失败分支                 |
| `find(name)`                | 任意字符串                                  | 已注册时返回同一个 `TypeSupportPtr`（引用计数 +1），未注册返回 `nullptr`（**不抛异常**）      | 不抛                        |
| `has(name)`                 | 同上                                     | 是否已注册                                                              | 不抛                        |
| `type_names()`              | 无                                      | 全部类型名，**按字典序**（`std::map` 遍历序）                                     | 分配失败抛 `bad_alloc`         |
| `clear()`                   | 无                                      | 清空注册表；已发出的 `TypeSupportPtr` 仍持有对象（`shared_ptr` 语义），清空后可重新注册任意 hash | 不抛                        |
| `register_type_support(ts)` | 同 `register_type`                      | 成功返回 `true`；失败返回 `false` **并**把注册表的诊断写进调用线程的 rcutils error state   | 同 `register_type`         |

`register_type` 的语义（冻结）：

1. `ts == nullptr` → `false`，error `"astra_typesupport: register_type: type support is null"`。
2. `type_name()` 为 `nullptr`/空串 → `false`，error 指明 type name 为空。
3. `!is_valid_schema_hash(schema_hash())` → `false`，error 含类型名与实际 hash 文本
   （注册表的不变量：**每个条目都带合法 hash**，因此 `find()` 的结果可以直接用于线协议比较）。
4. 同名同 hash（不同对象也算）→ 幂等 `true`，保留**第一个**注册的实例，不动注册表。
5. 同名不同 hash → `false`，error 形如
   `"astra_typesupport: register_type: schema hash conflict for type 'astra.msg.v1.VehicleState': registered '<h1>', got '<h2>'"`，
   注册表不变。

`register_type_support` 的 error state 文案就是上面第 1-5 条的文本，前面由 rcutils 加上
`type_registry.cc:<line>: ` 前缀，因此用户看到的是
`"type_registry.cc:123: astra_typesupport: register_type: schema hash conflict ..."`——
模块名、函数名、两个 hash 齐全（架构 §5 的不变量）。

### 3.6 线程安全声明

| 类型/函数                         | 可从多线程并发调用 | 说明                                                                                      |
|-------------------------------|-----------|-----------------------------------------------------------------------------------------|
| `TypeSupport`（及其实现）           | 是（只读）     | 所有访问器与 `serialize/deserialize/create_message` 都是 const；`ProtobufTypeSupport` 只读两个不可变字符串 |
| `MessageDeleter`              | 是         | 无状态                                                                                     |
| `is_valid_schema_hash`        | 是         | 纯函数，无分配、无全局状态                                                                           |
| `TypeRegistry::instance()`    | 是         | 函数内静态，C++11 起初始化线程安全                                                                    |
| `register_type` / `clear`     | 是（写者互斥）   | `std::unique_lock<std::shared_mutex>`                                                   |
| `find` / `has` / `type_names` | 是（读者并发）   | `std::shared_lock`；返回的是 `shared_ptr` 拷贝，出锁后对象仍存活                                        |
| `register_type_support`       | 是         | 转发 `register_type` + 写**本线程** error state                                               |
| 错误状态                          | 每线程独立     | rcutils error state 是 thread-local，不要跨线程读取                                              |

### 3.7 公开符号与实现的一一对应

下表统计「定义在 `.cc` 里的公开符号」（`nm -C -g --defined-only` 可见的 `T astra::typesupport::...`，
去重后共 **14** 个）。模板成员、`inline` 成员与 `using` 声明在头文件内联展开，不产生独立符号；
`.cc` 内部匿名命名空间的辅助（`is_lowercase_hex`、`set_error`、`or_null_marker`）不导出，不属于公开契约。

| 头文件                         | 公开类型                                                    | out-of-line 符号                                                                                                                                                | 数量     |
|-----------------------------|---------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------|--------|
| `type_support.hpp`          | `MessageDeleter`、`TypeSupport`、`TypeSupportPtr`（别名，无符号） | `MessageDeleter::operator()`、`TypeSupport::~TypeSupport`、`TypeSupport::deserialize(vector)`、`TypeSupport::matches`、`is_valid_schema_hash`                     | 5      |
| `protobuf_type_support.hpp` | `ProtobufTypeSupport<MessageT>`（模板，全部内联）                | 无                                                                                                                                                             | 0      |
| `type_registry.hpp`         | `TypeRegistry`、`register_type_support()`                | `TypeRegistry::instance`、`register_type`、`find`、`has`、`type_names`、`clear`、`TypeRegistry::TypeRegistry`、`TypeRegistry::~TypeRegistry`、`register_type_support` | 9      |
| **合计**                      | 5 个公开类型/别名（含 1 个模板）                                     | —                                                                                                                                                             | **14** |

纯虚函数（`type_name`、`schema_hash`、`serialize`、`deserialize(3 参)`、`create_message`）不需要实现，
但它们的**签名**属于冻结契约；`TypeSupport` 的 vtable 与 RTTI 落在 `libastra_typesupport.a`
（`nm` 可见 `V vtable for astra::typesupport::TypeSupport`），因为析构函数是 out-of-line 的——这也是
「基类必须有唯一 vtable 锚点」的常规做法。§8.2 给出交叉核对该表的命令。

## 4. 内部结构

### 4.1 文件划分

| 文件                                                    | 职责                                                                                         |
|-------------------------------------------------------|--------------------------------------------------------------------------------------------|
| `include/astra/typesupport/type_support.hpp`          | 类型无关核心：`MessageDeleter`、`TypeSupport` 的声明、`TypeSupportPtr`、`is_valid_schema_hash`          |
| `src/type_support.cc`                                 | `MessageDeleter::operator()`（`delete static_cast<Message*>`）、基类 out-of-line 成员、hash 校验     |
| `include/astra/typesupport/protobuf_type_support.hpp` | `ProtobufTypeSupport<MessageT>` 模板（serialize/deserialize/create_message 全部内联）              |
| `include/astra/typesupport/type_registry.hpp`         | `TypeRegistry` 与 `register_type_support` 的声明                                               |
| `src/type_registry.cc`                                | `shared_mutex` 保护的 `map`、注册语义与错误文案、error state 转发                                          |
| `test/proto/vehicle_state.proto`                      | **仅测试**：`astra.msg.v1.VehicleState` 与 wire 不兼容的 `WheelSpeed`，构建期由 `protoc` 生成 `.pb.{h,cc}` |
| `test/handwritten_generated_sample.{hpp,cc}`          | **仅测试**：逐字按 §3.4 写的手写生成物，静态注册自身                                                            |
| `test/test_type_support.cc`                           | 基类语义、`matches`、vector 便利重载、`is_valid_schema_hash`（5 用例）                                    |
| `test/test_protobuf_type_support.cc`                  | 往返 / 空消息 / 大 repeated / 二进制 / 垃圾字节 / 错误状态（14 用例）                                           |
| `test/test_message_deleter.cc`                        | `create_message` 的对象类型、往返正确性与生命周期（5 用例，由 ASAN/LSan 判定释放正确）                                 |
| `test/test_type_registry.cc`                          | 注册 / 查找 / 枚举 / 清空 / 冲突 / 错误文案 / 并发（10 用例）                                                  |
| `test/test_generated_sample.cc`                       | 静态注册、单例、`matches`、端到端往返（5 用例）                                                              |
| `CMakeLists.txt`                                      | `astra_add_module` / `astra_add_header_check` / `astra_add_test` / test-only `protoc` 规则   |

### 4.2 关键算法

**序列化（定长写）**：

```text
if message == null                       -> error, buffer.clear(), false
size = ByteSizeLong()
if size > INT_MAX                        -> error, buffer.clear(), false
if size == 0:                            // 空消息：不需要写目标缓冲
    buffer.clear()
    return IsInitialized()               // 仅 proto2 required 未设时为 false
buffer.resize(size)                      // 只扩容一次，不做追加
ok = SerializeToArray(buffer.data(), size)
if !ok                                   -> error, buffer.clear(), false
if GetCachedSize() != size               -> error, buffer.clear(), false  // protobuf 内部不一致
return true
```

**反序列化（零拷贝入参）**：

```text
if message == null                       -> error, false
if data == null && size != 0             -> error, false
if size > INT_MAX                        -> error, false
source = (size == 0) ? &kNoInput : data  // protobuf 要求非空指针，size==0 时不读该字节
try  { ok = message->ParseFromArray(source, size) }
catch (std::exception&) / catch (...):   -> error, false
if !ok                                   -> error, false
return true
```

**类型擦除的销毁路径**（`MessageDeleter` 只有 `void*`，没有模板参数）：

```text
create_message:  MessageT* raw = new (nothrow) MessageT();
                 void* erased  = static_cast<google::protobuf::Message*>(raw);  // 存基类子对象地址
MessageDeleter:  delete static_cast<google::protobuf::Message*>(message);       // 虚析构 → ~MessageT → 释放
```

两侧都经过 `google::protobuf::Message` 基类子对象，因此 `delete` 是良定义的（基类有虚析构），
不依赖「基类在偏移 0」这类实现细节。`serialize`/`deserialize` 收到用户的 `MessageT*` 时直接
`static_cast<MessageT*>` 回来，同样成立（同一个地址）。

**注册表并发**：

```text
register_type: unique_lock(mutex_)
               if exists && hash 相同  -> true（保留第一个）
               if exists && hash 不同  -> false + error（含两个 hash）
               else                    -> types_.emplace(name, move(ts)); true
find/has/type_names: shared_lock(mutex_)    // 返回 shared_ptr 拷贝，锁外对象仍存活
clear:          unique_lock(mutex_); types_.clear()
```

**hash 校验**（必须在**注册**这个唯一入口挡住非法 hash，运行时比较才有意义）：

```text
if hash == null                            -> false
for i in [0, 32): if !lower_hex(hash[i])   -> false   // 短串会在其终止符处失败，不会越界
return hash[32] == terminator
```

### 4.3 生命周期与状态机

```text
进程启动
  └─ 任意 TU 的静态初始化调用 register_type_support(...)
        └─ TypeRegistry::instance()  ← 首次调用，构造（无依赖）
              └─ types_["astra.msg.v1.VehicleState"] = <生成的 TypeSupport>
main() 期间：find/has/type_names 读取；register_type 可继续注册（同名同 hash 幂等）
clear()  ：可重复；之后同名可换 hash 重新注册（用于测试与热重载场景）
退出期  ：注册表作为函数内静态被销毁；注册对象是 bool，没有析构回调，不存在「退出期再注册」路径
```

`ProtobufTypeSupport` 的 `_type_support()` 内部 `static TypeSupportPtr` 与注册表里的是**同一个对象**：
测试 `GeneratedSampleTest.AccessorIsASingletonSharedWithTheRegistry` 用 `get()` 相等锁定。

## 5. 失败与边界

| 场景                                                   | 行为                                                                                                                                                  |
|------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------|
| `serialize(nullptr, buffer)`                         | `false`；error state 含类型名与 `serialize`；`buffer` 被清空                                                                                                  |
| 消息字节数超过 proto 的 `INT_MAX` 上限                         | `false`，error 说明超限；不做截断                                                                                                                             |
| `SerializeToArray` 返回 `false`                        | `false`；`buffer` 清空（不会把半截数据当成功结果交出去）                                                                                                                |
| `GetCachedSize() != ByteSizeLong()`                  | 视为失败（protobuf 内部不一致），`buffer` 清空                                                                                                                    |
| `buffer.resize()` 抛出 `bad_alloc`                     | 直接向上抛（本模块不把「内存耗尽」降级成可重试的 `false`）                                                                                                                   |
| 空消息（`ByteSizeLong() == 0`）                           | 成功，`buffer` 为空；不调用 `SerializeToArray`（避免空缓冲区指针）                                                                                                     |
| 仅 proto2 `required` 未设置导致 `IsInitialized() == false` | 空消息路径返回 `false` 并设 error；非空消息由 `SerializeToArray` 拒绝，同样返回 `false`                                                                                   |
| `deserialize(nullptr, 0, msg)`                       | 成功：0 字节即空消息                                                                                                                                         |
| `deserialize(nullptr, n > 0, msg)`                   | `false`，error 说明指针为空但长度非零                                                                                                                           |
| 垃圾字节（非法 tag、截断 varint、超长 length-delimited、尾部多余字节）    | `false`，error 含字节数；**不崩溃、不抛异常**；之后该 TypeSupport 仍可正常使用                                                                                              |
| 消息指针 `nullptr`                                       | `false`，error 含 `message is null`                                                                                                                   |
| 解析器内部抛异常（`bad_alloc` 等）                              | 被捕获 → `false` + error；不逃出 `deserialize`                                                                                                             |
| 解析失败后消息内容                                            | **未定义**（可能已部分写入），调用方必须丢弃；不得把失败的消息发出去                                                                                                                |
| 「另一类型的合法 protobuf 字节」                                | 可能解析成功（未知字段被保留）——**protobuf 无法证明类型归属**，这正是线协议携带 `schema_hash`、运行时用 `matches()` 丢弃样本的原因（测试 `AcceptsAForeignPayloadWhichIsWhySchemaHashExists` 锁定该事实） |
| `create_message()` 分配失败                              | 返回空 `unique_ptr` + error；销毁空指针由 `MessageDeleter` 的 null 检查保证安全                                                                                      |
| `register_type(nullptr, ...)`                        | `false`，error `type support is null`                                                                                                                |
| 空类型名 / 非法 hash                                       | `false`，error 指明原因（含原始 hash 文本）                                                                                                                     |
| 同名不同 hash                                            | `false`，error 含类型名与两个 hash；注册表**不变**                                                                                                                |
| 同名同 hash 重复注册（含并发）                                   | `true`（幂等），保留第一个实例                                                                                                                                  |
| `error == nullptr`                                   | 允许：只返回 `false`，不写诊断                                                                                                                                 |
| `clear()` 之后仍有线程持有 `TypeSupportPtr`                  | 对象存活（`shared_ptr`），但 `find()` 不再返回它；重新注册即可恢复                                                                                                        |
| 并发 `register_type`/`find`/`clear`                    | 锁保证一致；`find` 拿到的是完整快照（`shared_ptr` 拷贝），不会读到半初始化条目                                                                                                   |
| 退出期再注册（析构函数里 `register_type`）                        | 未定义（注册表已销毁）——契约禁止；生成物只在静态初始化期注册                                                                                                                     |

清理与幂等：`clear()` 幂等；`MessageDeleter` 对 `nullptr` 幂等；重复 `deserialize` 覆盖消息内容；
`_type_support()` 的 `static` 保证同一实例；重复注册同 hash 幂等。

## 6. 扩展点

### 6.1 新增一种序列化格式（JSON / CDR / FlatBuffers……）

实现 `TypeSupport` 的新子类即可：**不需要修改** `type_support.hpp`、`TypeRegistry`、`ProtobufTypeSupport`、
`CMakeLists.txt` 的源码列表。不变量「`TypeSupport` 是多态替换点、核心不认识 protobuf」由两点守住：

1. `type_support.hpp` 不 include 任何 protobuf 头文件（§3.1）；
2. 测试里的两个纯手工实现（`RecordingTypeSupport`、`StubTypeSupport`）不具备任何序列化能力，
   仍能通过注册、查找、`matches`、vector 便利重载的全部用例——说明核心只依赖抽象接口。

将来如果要让 `TypeRegistry` 按「格式」区分同名类型（例如同一消息的 protobuf 与 JSON 表示），
做法是新增注册维度而不是改接口；本期不做（线协议只有 protobuf 一种 payload 格式，线协议 §4）。

### 6.2 新增一个消息类型

`astra_idl` 从 `.proto` 生成 `.pb.{h,cc}` 加 §3.4 的三个符号与注册对象。**不需要修改本模块的任何文件**，
也不需要重新编译本模块的库（模板在生成物里 instantiate）。不变量由 `generated_sample` 测试锁定：
`test/handwritten_generated_sample.cc` 只包含本模块的公开头文件，就能完成「静态注册 → 按名字查找 →
创建消息 → 序列化 → 反序列化」全链路。

### 6.3 明确不做、留给谁

| 需求                                   | 归属                                            |
|--------------------------------------|-----------------------------------------------|
| `.proto` → 代码、schema hash 计算、生成器 CLI | `astra_idl`                                   |
| 信封 `WireMessage`、CDR 编码、topic 命名     | `astra_rmw` 与后端插件（线协议 §2/§3）                  |
| schema 不匹配的丢弃与「只告警一次」                | `astra_rmw`（线协议 §3）；本模块只提供 `matches()` 与注册表查询 |
| QoS、发现、图信息                           | `astra_rmw` / `astra_rcl`                     |
| 打印/日志上报                              | `astra_logging`（本模块只写 error state，不打印）        |
| 类型 ID / descriptor 分发、跨语言绑定          | 不在本期范围                                        |

## 7. 测试策略

### 7.1 单元测试清单（gtest，5 个可执行文件 / 39 个用例）

| CTest 名                                   | 文件                                                                       | 用例数 | 断言的不变量                                                                                                                                                                                                                                                                                                                                              |
|-------------------------------------------|--------------------------------------------------------------------------|-----|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `astra_typesupport.type_support`          | `test/test_type_support.cc`                                              | 5   | `is_valid_schema_hash` 的正例（全 0 / 全 f / 随机）与负例（null、空、31 或 33 字符、大写、`g`、`x`、首尾空格）；`matches` 只比较非空参数且逐字比较（尾随空格算不同）、`matches(nullptr,nullptr)` 为真；vector 便利重载**原样转发指针与长度**（不拷贝、空 vector 长度为 0）；`TypeSupportPtr` 只暴露 const 接口                                                                                                                           |
| `astra_typesupport.protobuf_type_support` | `test/test_protobuf_type_support.cc`                                     | 14  | 身份来自构造函数；序列化**替换**而非追加缓冲（首字节即 tag）；空消息往返（0 字节）；20000 个 `double` 的 repeated 字段往返（超过 160 KB）；8192 字节全 0-255 二进制 `bytes` 往返；null 消息 / 非法参数 / 垃圾字节 / 尾部多余字节**返回 false 且 error state 非空**；0 字节解析成功；失败后仍可正常使用；通过 `TypeSupportPtr`（const 基类）完成编解码；外部类型的合法字节会被解析（unknown fields）——锁定「必须靠 schema_hash 判类型」                                                   |
| `astra_typesupport.message_deleter`       | `test/test_message_deleter.cc`                                           | 5   | `MessageDeleter(nullptr)` 不崩；失败的 `create_message()`（空 `unique_ptr`）可 `reset()`/`release()`；擦除的 `void*` 确实指向一个可用的 `VehicleState`（`GetDescriptor()->full_name()`、`dynamic_cast`、写字段、先销毁再反序列化往返一致，证明序列化不借用消息）；1000 次 create/destroy 循环由 **ASAN+LSan 判定**无泄漏、无 double free、无 allocator mismatch；`unique_ptr` 移动后被移出方置空、只释放一次                            |
| `astra_typesupport.type_registry`         | `test/test_type_registry.cc`                                             | 10  | 未注册 `find` 返回 `nullptr`（非异常）、`has` 为假；注册后 `find` 返回同一对象、`type_names` 有序；同名同 hash 幂等并保留第一个实例；同名不同 hash 失败且 error 文案含类型名与**两个** hash、注册表不变；`clear()` 后可换 hash 重新注册；null / 空名 / 非法 hash 被拒（含 `error == nullptr`）；`register_type_support` 失败时写 rcutils error state（含模块名前缀）；`instance()` 唯一；**4 线程 × 1000 次并发 register/find/has/type_names 无崩溃、失败计数为 0** |
| `astra_typesupport.generated_sample`      | `test/test_generated_sample.cc` + `test/handwritten_generated_sample.cc` | 5   | 静态初始化期完成注册（**测试二进制不调用 `clear()`**，因此读到的一定是静态注册的结果）；`_type_support()` 是单例且与注册表同一对象；`matches` 接受自己的身份、拒绝其它 hash；经注册表取到 `TypeSupportPtr` 后完成「创建 → 填字段（含二进制 payload）→ 序列化 → 反序列化 → 逐字节比对」；垃圾字节被拒                                                                                                                                                        |

合计 **39** 个用例（`--gtest_list_tests` 计数，见 §8.2 第 4 条）。

### 7.2 契约测试

1. **头文件自包含**：`astra_add_header_check` 把 3 个公开头各自编译成一个 TU（`header_self_containment/0..2.cc`）。
2. **生成代码契约**：§3.4 的手写样例与真实 `protoc` 输出一起编译、链接、运行；样例的
   `[[maybe_unused]]` 与静态注册在 `-Wall -Wextra -Wpedantic` 下零警告。
3. **符号契约**：`nm` 统计的 14 个公开 out-of-line 符号与 §3.7 一致（§8.2 第 6 条）。
4. **依赖契约**：`nm -u` 中只出现 `astra_rcutils_set_error_state_with_ret`（§8.2 第 7 条）。
5. **可替换性**：测试里的两个非 protobuf `TypeSupport` 实现（`RecordingTypeSupport`、`StubTypeSupport`）
   通过注册表全部用例，锁定「核心不认识 protobuf」（§6.1）。

### 7.3 外部依赖与 mock

- **test-only proto**：`test/proto/vehicle_state.proto` 由 `CMakeLists.txt` 里的 `add_custom_command` 在构建期
  用 `ASTRA_PROTOC_EXECUTABLE` 生成 `vehicle_state.pb.{h,cc}` 到 `<build>/generated`。
  生成代码属于第三方输入，**不套用**本模块的 `-Wall -Wextra -Wpedantic` 零警告契约
  （`astra_typesupport_test_messages` 用默认编译选项）。
- **schema hash 的来源**：样例里的字面量 `92ef11c1b9d65819860bd1e3d64d4bc1` 按线协议 §5 的公式手工推导：
  ```bash
  protoc --descriptor_set_out=vehicle_state.desc --include_imports --proto_path=astra_typesupport/test/proto vehicle_state.proto
  sha256sum vehicle_state.desc        # 92ef11c1...1681357f，取前 32 个字符
  ```
  正式生成由 `astra_idl` 自动完成；本模块只校验格式（`is_valid_schema_hash`）并做一致性断言。
- **为什么测试里不再替换全局 `operator new`/`operator delete`**：这种替换无法只作用于被测对象——它拦截整个进程，
  包括 libprotobuf 自身静态初始化期的分配。实测（ASAN）第一版测试就是这样炸的：
  `DescriptorPool::InternalAddGeneratedFile` 在 `OnShutdownRun` 里用 `free` 释放 `operator new` 的指针，
  ASAN 报 `alloc-dealloc-mismatch (operator new vs free)`——**是测试手段的未定义行为，不是库的问题**
  （库侧 `create_message()` 走 `new (std::nothrow) MessageT`，`MessageDeleter` 走
  `delete static_cast<::google::protobuf::Message*>`，分配与释放严格配对）。
  因此 `test_message_deleter.cc` **不做任何全局分配器插桩**，改用两条独立证据：
  1）功能证据——擦除的 `void*` 能当 `google::protobuf::Message*` 用、能 `dynamic_cast` 回具体类型、
  能写字段并经 `serialize`/`deserialize` 往返一致，证明它确实指向正确的 Message 子对象；
  2）生命周期证据——1000 次 create/destroy 与移动后释放，由 **ASAN + LeakSanitizer** 判定：
  泄漏、double free、allocator mismatch 都会让测试失败。
  **取舍**：这放弃了「计数器断言析构次数」，换来不干扰整个进程的分配器。之所以不做「test-only 的 protobuf 派生类」
  来计数析构：`create_message()` 固定构造 `MessageT`，派生类只能靠 `ProtobufTypeSupport<派生类>` 另开一条被测路径，
  且要手写 `google::protobuf::Message` 的全部纯虚（`_InternalParse` 等内部 API），脆弱度高于它带来的信息量；
  真正的分配/释放配对由 sanitizer 直接观测更可靠。
- **为什么 registry 测试与 sample 测试分两个二进制**：registry 用例需要 `clear()` 才能验证幂等/冲突/重注册，
  而 sample 用例必须看到「静态初始化期留下的注册」；放同一个二进制会互相污染。
- **不 mock protobuf**：真实运行库（3.21.12）就是被测对象之一；没有网络、没有 DDS、没有外部服务。

## 8. 验收标准

### 8.1 硬性判据

1. `cmake -S . -B build-typesupport -G Ninja -DASTRA_ONLY="astra_rcutils;astra_typesupport"` 配置成功（顶层文件未修改）。
2. `cmake --build build-typesupport -j` 构建成功，`-Wall -Wextra -Wpedantic` 下 `warning:` 计数为 **0**。
3. `ctest --test-dir build-typesupport -R astra_typesupport --output-on-failure` 5 个测试全绿（共 39 个用例），
   `--repeat until-fail:10` 不出现 flaky。
4. `-fsanitize=address,undefined` 构建下 `ASAN_OPTIONS=detect_leaks=1 ctest -R astra_typesupport` **5/5 全绿、无任何
   sanitizer report**（泄漏 / double free / allocator mismatch / UB 一票否决）。
5. 3 个公开头文件全部被 `astra_add_header_check` 独立编译（`header_self_containment/0..2.cc`）。
6. 本文 §3 列出的每个公开类型/成员/函数都在实现中存在；`nm` 中 **14** 个公开 out-of-line 符号与 §3.7 一一对应。
7. 唯一 Astra 依赖是 `astra::rcutils`：未定义符号中只允许出现 `astra_rcutils_*`。
8. 生成代码契约可编译可运行：`astra_typesupport.generated_sample` 证明静态注册、按名查找与端到端往返。
9. 除 `astra_typesupport/**` 与本文档外没有改动（`git status` 只显示本模块与 `docs/design/astra_typesupport.md`）。

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 只构建依赖链（其它模块目录可能正在被并行开发，不要用全量配置）
cmake -S . -B build-typesupport -G Ninja -DASTRA_ONLY="astra_rcutils;astra_typesupport"

# 2) 构建 + 零警告
cmake --build build-typesupport -j
cmake --build build-typesupport --clean-first -j 2>&1 | grep -c "warning:" || true    # 期望 0

# 3) 单测（5 个测试、39 个用例）
ctest --test-dir build-typesupport -R astra_typesupport --output-on-failure
ctest --test-dir build-typesupport -R astra_typesupport --repeat until-fail:10        # 期望 10 轮全绿

# 4) 用例总数（期望 39）
for t in build-typesupport/astra_typesupport/astra_typesupport_*_test; do
  echo "$t: $($t --gtest_list_tests | grep -c '^  ')"
done

# 5) 头文件自包含：3 个 TU 全部编译出 .o
ls build-typesupport/astra_typesupport/CMakeFiles/astra_typesupport_header_check.dir/header_self_containment/*.o | wc -l

# 6) 公开符号与 §3.7 交叉核对（去重后期望 14）
nm -C -g --defined-only build-typesupport/astra_typesupport/libastra_typesupport.a | grep ' T astra::typesupport' | sed 's/^[0-9a-f]* T //' | sort -u | wc -l

# 7) 只依赖 astra::rcutils（期望只列出 astra_rcutils_set_error_state_with_ret）
nm -u build-typesupport/astra_typesupport/libastra_typesupport.a | awk '{print $NF}' | grep '^astra_' | sort -u

# 8) 内存正确性：ASAN + UBSAN（期望 5/5 全绿、无 report）
cmake -S . -B build-ts-asan -G Ninja -DASTRA_ONLY="astra_rcutils;astra_typesupport" \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-ts-asan -j
ASAN_OPTIONS=detect_leaks=1 ctest --test-dir build-ts-asan -R astra_typesupport --output-on-failure

# 9) 生命周期：交付后删除私有构建目录，不留在仓库
rm -rf build-typesupport build-ts-asan
```

### 8.3 完成定义（DoD）

- 设计文档 8 节齐全，§3 与实现逐符号对应（§3.7 表加 §8.2 第 6 条）。
- 构建零警告；39 个用例全绿且不 flaky；ASAN+UBSAN 下同样 5/5 全绿无 report；3 个公开头自包含；生成代码契约有可运行证据。
- 除 `astra_typesupport/**` 与本文档外，仓库中无其它文件被修改；私有构建目录已删除。
