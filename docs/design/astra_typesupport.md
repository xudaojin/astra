# astra_typesupport 模块详细设计

> **状态提示（S6-2 / docs/03 D22）**：本模块的 protobuf 路径已经**整体退场**——
> `protobuf_type_support.hpp`、`ProtobufTypeSupport<MessageT>`、`google::protobuf::Message` 与 CMake 的 `astra::protobuf` 都不存在了。
> 本文 §1–§8 保留当时的 protobuf 设计作为历史，当前实现是 §9 的 IDL 路径（唯一的 `TypeSupportHandle` 实现是 `idl_type_support_bridge.hpp` 的 IDL 适配器）；
> protobuf 相关的段落一律按「已退场」阅读。


> 状态：契约冻结稿（M2）
> 上游契约：`docs/00-system-architecture.md` §3/§4/§5/§6/§11、`docs/02-wire-protocol.md` §3/§4/§5、
> `docs/01-module-design-template.md`、`docs/03-decisions.md` D6/D7/D8
> 实现语言：C++17，头文件 `.hpp`，源文件 `.cc`，命名空间 `astra::typesupport`

## 1. 定位与边界

**一句话定位**：消息在 Astra 运行时的身份与字节转换——把「这是哪个消息类型、它的 schema 是什么、字节怎么来怎么去」
抽象成 `TypeSupportHandle`，并提供进程级类型注册表，供 `astra_idl` 生成的代码注册、供 `astra_rmw`/`astra_rcl` 查询。

### 1.1 做什么

1. **类型身份**：`TypeSupportHandle::type_name()`（全限定名，如 `"astra.msg.v1.VehicleState"`）与
   `schema_hash()`（32 位小写十六进制，`docs/02-wire-protocol.md` §5）。
2. **字节转换**：`serialize`（消息 → bytes，先按 `ByteSizeLong()` 定长再写）、`deserialize`（bytes → 消息，
   热路径直接吃 `const uint8_t* + size`，不做输入拷贝）。
3. **类型擦除下的所有权**：`create_message()` 返回 `std::unique_ptr<void, MessageDeleter>`，
   运行时无需知道具体类型即可创建与销毁消息。
4. **类型注册与查询**：`TypeRegistry`（注册 / 查找 / 枚举 / 清空，`std::shared_mutex`），
   以及生成代码调用的自由函数 `register_type_support()`（失败时同时设置 rcutils 错误状态）。
5. **Protobuf 适配与生成代码契约**：`ProtobufTypeSupport<MessageT>` 模板（唯一实现）加上 §3.4 冻结的
   `astra_generated::<符号名>_*` 符号形状。两者共同构成 `astra_idl` 的落地接口。
6. **IDL 类型的 CDR 编解码**（S2）：`TypeSupport<T>`（`idl_type_support.hpp`）以生成的 `T_descriptor`
   为唯一输入做 XCDR1 序列化/反序列化，字节与 Cyclone DDS 逐字节一致——编码规则、证据与不支持项见 §9。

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
- IDL 路径（S2）额外需要一个**头文件**依赖：`astra/idl/idl_type_descriptor.hpp`（astra_idl 的 schema ABI 头，
  `docs/08-type-model.md` §2）。它是 include 路径依赖、不是链接依赖——描述符表编译进使用方——所以既不进
  `nm -u` 的未定义符号，也不进 deb 的 `Depends`；安装后两个模块的公开头同在 `<prefix>/include`（§9.1）。

## 2. 依赖

| 依赖                                                           | 用途                                                                                                         |
|--------------------------------------------------------------|------------------------------------------------------------------------------------------------------------|
| `<google/protobuf/message.h>`（protobuf 3.21 运行库）             | `ByteSizeLong()` / `SerializeToArray()` / `ParseFromArray()` / `GetCachedSize()` / `IsInitialized()` / 虚析构 |
| `<memory>`                                                   | `std::unique_ptr<void, MessageDeleter>`、`std::shared_ptr<const TypeSupportHandle>`                               |
| `<vector>`、`<cstdint>`、`<cstddef>`                           | 字节缓冲区与长度（`std::vector<std::uint8_t>`）                                                                      |
| `<map>`、`<shared_mutex>`、`<string>`                          | 注册表容器（有序，顺带保证 `type_names()` 有序）与读写锁                                                                       |
| `<cstring>`                                                  | 类型名 / schema hash 的逐字比较                                                                                    |
| `<new>`、`<type_traits>`、`<utility>`、`<limits>`、`<exception>` | `new (std::nothrow)`、`static_assert`、`std::move`、`INT_MAX` 上界、反序列化异常边界                                     |
| `astra::rcutils`（`astra/rcutils/error_handling.hpp`）         | 线程局部 error state 与 `ASTRA_RCUTILS_SET_ERROR`                                                               |
| `Threads::Threads`（pthread）                                  | `std::shared_mutex`（库）与 `std::thread`（测试）的底层实现                                                             |
| gtest（仅测试）                                                   | 单测框架                                                                                                       |
| `astra_idl_gen`（仅测试构建期，经 `astra_generate_idl_types`）        | 把 test-only `.idl` 生成成结构体 + schema 表 + ops 表（S6 之前这里是 protoc 生成 `.pb.{h,cc}`） |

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
- **指针与生命周期**：`type_name()`/`schema_hash()` 返回的指针在**该 TypeSupportHandle 对象存活期间**有效
  （`ProtobufTypeSupport` 持有 `std::string` 成员，构造后不再修改）。
  `TypeSupportPtr` 是 `std::shared_ptr<const TypeSupportHandle>`：注册表里发布的是同一个对象，
  调用方拿到的永远是 const 接口。
- **线程安全**：默认「同一对象可并发只读调用」，逐项声明见 §3.6。
- **字节序与格式**：本模块不解释字节内容，`serialize` 产出的就是「该消息的 protobuf 二进制」
  （线协议 §4），信封、CDR、topic 名一律不在这里。

### 3.1 头文件清单

| 头文件                                           | 引入的公开内容                                                                  | 自包含 include                                                                                                                                                                                               |
|-----------------------------------------------|--------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `astra/typesupport/type_support.hpp`          | `MessageDeleter`、`TypeSupportHandle`、`TypeSupportPtr`、`is_valid_schema_hash()` | `<cstddef>`、`<cstdint>`、`<memory>`、`<vector>`                                                                                                                                                             |
| `astra/typesupport/type_registry.hpp`         | `TypeRegistry`、`register_type_support()`                                 | `type_support.hpp`、`<map>`、`<shared_mutex>`、`<string>`、`<vector>`                                                                                                                                         |
| `astra/typesupport/idl_type_support.hpp`      | `TypeSupport<T>`（IDL 路径的 XCDR1 编解码，S2）                                  | `astra/idl/idl_type_descriptor.hpp`、`astra/rcutils/error_handling.hpp`、`astra/typesupport/detail/aggregate_members.hpp`、`<array>`、`<cstddef>`、`<cstdint>`、`<cstring>`、`<optional>`、`<string>`、`<type_traits>`、`<utility>`、`<vector>` |

`type_support.hpp` 不含任何 protobuf / rcutils 头文件：类型无关的核心只依赖标准库，这是「运行时核心不绑定
Protobuf」的结构保证（§6.1）。

### 3.2 `type_support.hpp`——类型无关的核心

```cpp
namespace astra {
namespace typesupport {

struct MessageDeleter {
  void operator()(void* message) const;
};

class TypeSupportHandle {
 public:
  virtual ~TypeSupportHandle();

  virtual const char* type_name() const = 0;
  virtual const char* schema_hash() const = 0;

  virtual bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const = 0;
  virtual bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const = 0;
  bool deserialize(const std::vector<std::uint8_t>& buffer, void* message) const;

  virtual std::unique_ptr<void, MessageDeleter> create_message() const = 0;

  bool matches(const char* type_name, const char* schema_hash) const;
};

using TypeSupportPtr = std::shared_ptr<const TypeSupportHandle>;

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

### 3.3 `protobuf_type_support.hpp`——已退场（原「唯一实现」）

该头文件与 `ProtobufTypeSupport<MessageT>` 模板在 S6-2 删除（docs/03 D22）：它 instantiate
`google::protobuf::Message`，是 protobuf 路径的最后一块。现在 `astra::typesupport::TypeSupportHandle`
的唯一实现是 `idl_type_support_bridge.hpp` 里的 IDL 适配器（§9.10），释放路径是
`IdlTypeSupportOps::destroy_message`（没有「默认 delete」可回退）。


### 3.4 生成代码契约（protobuf 时代，历史）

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
 配合 test-only `astra_typesupport/test/idl/vehicle_state.idl`（`module astra.msg.v1`）经 `astra_generate_idl_types(TYPE_SUPPORT_BRIDGE)` 生成的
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
| `TypeSupportHandle`（及其实现）           | 是（只读）     | 所有访问器与 `serialize/deserialize/create_message` 都是 const；`ProtobufTypeSupport` 只读两个不可变字符串 |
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
| `type_support.hpp`          | `MessageDeleter`、`TypeSupportHandle`、`TypeSupportPtr`（别名，无符号） | `MessageDeleter::operator()`、`TypeSupportHandle::~TypeSupportHandle`、`TypeSupportHandle::deserialize(vector)`、`TypeSupportHandle::matches`、`is_valid_schema_hash`                     | 5      |
| `type_registry.hpp`         | `TypeRegistry`、`register_type_support()`                | `TypeRegistry::instance`、`register_type`、`find`、`has`、`type_names`、`clear`、`TypeRegistry::TypeRegistry`、`TypeRegistry::~TypeRegistry`、`register_type_support` | 9      |
| **合计**                      | 4 个公开类型/别名（无模板；`ProtobufTypeSupport` 已随 S6-2 删除）       | —                                                                                                                                                             | **14** |

纯虚函数（`type_name`、`schema_hash`、`serialize`、`deserialize(3 参)`、`create_message`）不需要实现，
但它们的**签名**属于冻结契约；`TypeSupportHandle` 的 vtable 与 RTTI 落在 `libastra_typesupport.a`
（`nm` 可见 `V vtable for astra::typesupport::TypeSupportHandle`），因为析构函数是 out-of-line 的——这也是
「基类必须有唯一 vtable 锚点」的常规做法。§8.2 给出交叉核对该表的命令。

## 4. 内部结构

### 4.1 文件划分

| 文件                                                    | 职责                                                                                         |
|-------------------------------------------------------|--------------------------------------------------------------------------------------------|
| `include/astra/typesupport/type_support.hpp`          | 类型无关核心：`MessageDeleter`、`TypeSupportHandle` 的声明、`TypeSupportPtr`、`is_valid_schema_hash`          |
| `src/type_support.cc`                                 | `MessageDeleter::operator()`（转发到 `destroy`，null 即报契约违约）、基类 out-of-line 成员、hash 校验     |
| `include/astra/typesupport/type_registry.hpp`         | `TypeRegistry` 与 `register_type_support` 的声明                                               |
| `src/type_registry.cc`                                | `shared_mutex` 保护的 `map`、注册语义与错误文案、error state 转发                                          |
| `test/idl/vehicle_state.idl`                        | **仅测试**：`astra::msg::v1::VehicleState` 与 wire 不兼容的 `WheelSpeed`，构建期由 `astra_generate_idl_types` 生成结构体 + ops 表 |
| `test/test_idl_type_support_bridge.cc`                 | **仅测试**：`make_idl_type_support()` 适配器——往返 / 空消息 / 大 sequence / 二进制 / 垃圾字节 / 表被拒（13 用例） |
| `test/test_type_support.cc`                           | 基类语义、`matches`、vector 便利重载、`is_valid_schema_hash`（5 用例）                                    |
| `test/test_idl_generated_sample.cc`                   | **仅测试**：生成表契约——每个函数指针非空、名字与哈希与生成头一致、注册表往返、`matches`、垃圾字节被拒（7 用例） |
| `test/test_message_deleter.cc`                        | `create_message` 的对象类型、往返正确性与生命周期（5 用例，由 ASAN/LSan 判定释放正确）                                 |
| `test/test_type_registry.cc`                          | 注册 / 查找 / 枚举 / 清空 / 冲突 / 错误文案 / 并发（10 用例）                                                  |
| `CMakeLists.txt`                                      | `astra_add_module` / `astra_add_header_check` / `astra_add_test` / test-only `astra_generate_idl_types` 规则 |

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
              └─ types_["astra.msg.v1.VehicleState"] = <生成的 TypeSupportHandle>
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
| 垃圾字节（非法 tag、截断 varint、超长 length-delimited、尾部多余字节）    | `false`，error 含字节数；**不崩溃、不抛异常**；之后该 TypeSupportHandle 仍可正常使用                                                                                              |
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

实现 `TypeSupportHandle` 的新子类即可：**不需要修改** `type_support.hpp`、`TypeRegistry`、`ProtobufTypeSupport`、
`CMakeLists.txt` 的源码列表。不变量「`TypeSupportHandle` 是多态替换点、核心不认识 protobuf」由两点守住：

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
| `astra_typesupport.idl_type_support_bridge` | `test/test_idl_type_support_bridge.cc`                                  | 13  | 身份来自生成的 ops 表（`type_name`/`schema_hash` 与表逐字相同）；序列化**替换**而非追加缓冲；默认消息往返；20000 个 double 的 sequence 往返（>160 KB）；8192 字节全 0-255 `sequence<octet>` 往返；null 消息 / null 数据**返回 false**（后者 error state 含 `data is null`）；垃圾字节被拒且不留下半解数据（XCDR 的拒绝不总是写 error state，断言的是拒绝本身）；失败后仍可正常使用；const 基类指针可用；**表里有空函数指针被拒**、**schema hash 不合法被拒**（二者都是 S6 之后唯一的身份防线） |
| `astra_typesupport.message_deleter`       | `test/test_message_deleter.cc`                                           | 5   | `MessageDeleter(nullptr)` 不崩；失败的 `create_message()`（空 `unique_ptr`）可 `reset()`/`release()`；擦除的 `void*` 指向一个可用的 IDL 聚合（`static_cast` 回类型、写字段、先销毁再反序列化往返一致，证明序列化不借用消息），释放走表自己的 `destroy_message`（聚合不能按 protobuf 基类 delete）；1000 次 create/destroy 由 **ASAN+LSan 判定**；`unique_ptr` 移动后只释放一次 |
| `astra_typesupport.type_registry`         | `test/test_type_registry.cc`                                             | 10  | 未注册 `find` 返回 `nullptr`（非异常）、`has` 为假；注册后 `find` 返回同一对象、`type_names` 有序；同名同 hash 幂等并保留第一个实例；同名不同 hash 失败且 error 文案含类型名与**两个** hash、注册表不变；`clear()` 后可换 hash 重新注册；null / 空名 / 非法 hash 被拒（含 `error == nullptr`）；`register_type_support` 失败时写 rcutils error state（含模块名前缀）；`instance()` 唯一；**4 线程 × 1000 次并发 register/find/has/type_names 无崩溃、失败计数为 0** |
| `astra_typesupport.generated_sample`      | `test/test_idl_generated_sample.cc`                                 | 7   | 生成表契约：每个函数指针非空；`type_name`/`schema_hash` 与生成头的 `TypeDescriptor` 一致且哈希合法；同一文件的两个类型有两个身份；注册表注册后 `find` 返回同一对象；`matches` 接受自己的身份、拒绝别的 hash；经注册表完成「创建 → 填字段 → 序列化 → 反序列化 → 逐字段比对」；垃圾字节被拒 |

合计 **64** 个用例（`--gtest_list_tests` 计数；S6 之前是 63，多出的是 `idl_type_support_bridge` 对适配器的直接覆盖）。

### 7.2 契约测试

1. **头文件自包含**：`astra_add_header_check` 把 3 个公开头各自编译成一个 TU（`header_self_containment/0..2.cc`）。
2. **生成代码契约**：S6 之前这一步把手写样例与真实 `protoc` 输出一起编译；现在由 `astra_idl_gen` 在构建期生成 `test/idl/vehicle_state.idl` 的结构体与 ops 表，`generated_sample` 用真实生成表断言 §3.4 的符号形状。
   `[[maybe_unused]]` 与静态注册在 `-Wall -Wextra -Wpedantic` 下零警告。
3. **符号契约**：`nm` 统计的 14 个公开 out-of-line 符号与 §3.7 一致（§8.2 第 6 条）。
4. **依赖契约**：`nm -u` 中只出现 `astra_rcutils_set_error_state_with_ret`（§8.2 第 7 条）。
5. **可替换性**：测试里的两个非 protobuf `TypeSupportHandle` 实现（`RecordingTypeSupport`、`StubTypeSupport`）
   通过注册表全部用例，锁定「核心不认识 protobuf」（§6.1）。

### 7.3 外部依赖与 mock

- **test-only IDL**：`test/idl/vehicle_state.idl` 由 `astra_generate_idl_types(... TYPE_SUPPORT_BRIDGE)` 在构建期生成结构体、schema 表与 ops 表
  到 `<build>/astra_generated_idl/<target>`（S6 之前这里是 protoc 生成 `vehicle_state.pb.{h,cc}`）。
  生成代码与本模块同选项编译，因此**也在**零警告契约之内——它们是本模块自己的生成器产物。

- **schema hash 的来源**：S6 之前样例里的字面量按线协议 §5 由 `protoc` 的 `FileDescriptorSet` 手工推导；现在每个类型的哈希由 `astra_idl_gen` 生成期算好，写进生成头旁的 `TypeDescriptor` 与 ops 表。
  本模块只负责校验格式（`is_valid_schema_hash`）并断言「生成头的 descriptor 与 ops 表说的是同一个哈希」。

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

1. `cmake -S . -B build-typesupport -G Ninja -DASTRA_ONLY="astra_rcutils;astra_typesupport"` 配置成功（顶层文件未修改；
   这个子集里 §9 的 2 个 IDL 测试按 STATUS 跳过——它们要 `astra_idl` 与 `astra_cyclonedds`，
   用 `ASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_typesupport;astra_idl"` 才会注册）。
2. `cmake --build build-typesupport -j` 构建成功，`-Wall -Wextra -Wpedantic` 下 `warning:` 计数为 **0**。
3. `ctest --test-dir build-typesupport -R astra_typesupport --output-on-failure` 7 个测试全绿（共 60 个用例），
   `--repeat until-fail:10` 不出现 flaky。
4. `-fsanitize=address,undefined` 构建下 `ASAN_OPTIONS=detect_leaks=1 ctest -R astra_typesupport` **7/7 全绿、无任何
   sanitizer report**（泄漏 / double free / allocator mismatch / UB 一票否决）。
5. 4 个公开头文件全部被 `astra_add_header_check` 独立编译（`header_self_containment/0..3.cc`；
   §9 的 `idl_type_support.hpp` 是 S2 新增的第 4 个）。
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

# 3) 单测（7 个测试、60 个用例；IDL 路径的 2 个测试需要 astra_idl 与 astra_cyclonedds 在本构建里）
ctest --test-dir build-typesupport -R astra_typesupport --output-on-failure
ctest --test-dir build-typesupport -R astra_typesupport --repeat until-fail:10        # 期望 10 轮全绿

# 4) 用例总数（期望 60）
for t in build-typesupport/astra_typesupport/astra_typesupport_*_test; do
  echo "$t: $($t --gtest_list_tests | grep -c '^  ')"
done

# 5) 头文件自包含：4 个 TU 全部编译出 .o
ls build-typesupport/astra_typesupport/CMakeFiles/astra_typesupport_header_check.dir/header_self_containment/*.o | wc -l

# 6) 公开符号与 §3.7 交叉核对（去重后期望 14）
nm -C -g --defined-only build-typesupport/astra_typesupport/libastra_typesupport.a | grep ' T astra::typesupport' | sed 's/^[0-9a-f]* T //' | sort -u | wc -l

# 7) 只依赖 astra::rcutils（期望只列出 astra_rcutils_set_error_state_with_ret）
nm -u build-typesupport/astra_typesupport/libastra_typesupport.a | awk '{print $NF}' | grep '^astra_' | sort -u

# 8) 内存正确性：ASAN + UBSAN（期望 7/7 全绿、无 report）
cmake -S . -B build-ts-asan -G Ninja \
  -DASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_typesupport;astra_idl" \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-ts-asan -j
ASAN_OPTIONS=detect_leaks=1 ctest --test-dir build-ts-asan -R astra_typesupport --output-on-failure

# 9) 生命周期：交付后删除私有构建目录，不留在仓库
rm -rf build-typesupport build-ts-asan
```

### 8.3 完成定义（DoD）

- 设计文档 9 节齐全，§3 与实现逐符号对应（§3.7 表加 §8.2 第 6 条），§9 与 §3 的 IDL 头一行对应。
- 构建零警告；60 个用例全绿且不 flaky；ASAN+UBSAN 下同样 7/7 全绿无 report；4 个公开头自包含；生成代码契约有可运行证据。
- 除 `astra_typesupport/**` 与本文档外，仓库中无其它文件被修改；私有构建目录已删除。

## 9. IDL 类型支持（S2）

> 上游契约：`docs/08-type-model.md`（§2 描述符、§3 C++ 类型、§5 编码规则、§7.1 `element_kind`、§7.2 id 唯一性）；
> 生成器形状：`docs/design/astra_idl.md` §9.4/§9.5。本节是 D18（IDL-first）在运行时的落地：
> `TypeSupport<T>` 把生成的 schema 表变成字节，字节与 Cyclone DDS 逐字节相同。

### 9.1 头文件、入口与命名

| 头文件 | 引入的公开内容 | 自包含 include |
|---|---|---|
| `astra/typesupport/idl_type_support.hpp` | `template <typename T> class TypeSupport`（XCDR1 编解码） | `astra/idl/idl_type_descriptor.hpp`、`astra/rcutils/error_handling.hpp`、`astra/typesupport/detail/aggregate_members.hpp`、`<array>`、`<cstddef>`、`<cstdint>`、`<cstring>`、`<optional>`、`<string>`、`<type_traits>`、`<utility>`、`<vector>` |
| `astra/typesupport/detail/aggregate_members.hpp` | C++17 聚合反射（成员计数 + 按声明序访问），仅供实现使用 | `<cstddef>`、`<tuple>`、`<type_traits>`、`<utility>` |

```cpp
namespace astra { namespace typesupport {

template <typename T>
class TypeSupport
{
public:
    using message_type = T;
    TypeSupport() noexcept;                                      // 经 ADL 取生成的 schema 表
    explicit constexpr TypeSupport(const TypeDescriptor& descriptor) noexcept;
    const TypeDescriptor& Descriptor() const noexcept;
    const char* TypeName() const noexcept;                       // descriptor_.full_name
    bool Serialize(const T& message, std::vector<std::uint8_t>* buffer) const;
    bool Deserialize(const std::uint8_t* data, std::size_t size, T* message) const;
};

} }
```

**生成头里没有 `using TypeSupport = ...` 成员别名**（S1 曾有，S6a 移除，D23 之后**不必要**）：别名不带来任何能力——
默认构造已经用 ADL 钩子 `astra_idl_type_descriptor(const T*)` 取到同一张表（下一段），生成代码也不从头里取码器，
而是走 ops 表（§9.10），所以调用方直接写 `astra::typesupport::TypeSupport<T>` 即可，生成结构体保持
`docs/08-type-model.md` §3.1 的纯数据聚合体。S1/S6a 当时移除它还有一条**硬**理由（那个别名与运行时非模板 class
同名，任何使用方 TU 都编译不出来），D23 把运行时类改名成 `TypeSupportHandle` 之后这条理由消失——现在它是
「不必要」，不是「不可能」。本模板因此没有前置声明者：定义在本头，要实例化码器的 TU 自己 include 它
（`#include "astra/typesupport/idl_type_support.hpp"`），`astra/idl/idl_type_descriptor.hpp` 已不再声明它。

**描述符由生成头提供的 ADL 访问器取回**，不是模板参数。生成器在每个类型的头里写一行
（紧随机型的 `extern` 声明，与 protobuf 路径的 `astra_msg_type_support(T*)` 同构）：

```cpp
inline const ::astra::typesupport::TypeDescriptor* astra_idl_type_descriptor(const DeviceInfo*)
{
    return &DeviceInfo_descriptor;
}
```

模板的默认构造用 `astra_idl_type_descriptor(static_cast<const T*>(nullptr))` 做一次无限定的调用，
参数相关查找因此落在 `T` 自己的命名空间里；访问器只返回地址，空指针实参不会被解引用。调用形状：

```cpp
astra::typesupport::TypeSupport<aos::status::msg::DeviceInfo> type_support;
std::vector<std::uint8_t> bytes;
type_support.Serialize(message, &bytes);
```

**带参构造保留**：`explicit TypeSupport(const TypeDescriptor&)` 供"表不在生成头里"的调用方使用——
本模块的拒绝用例正是拿一份被故意改坏的表喂码器（`test_idl_type_support.cc` 的 `SchemaCopy`），
两条构造路径的字节完全一致。

**两个名字，一个 TU（D23）**：本模板是 `TypeSupport<T>`，运行时那个类型擦除的接口是
`TypeSupportHandle`（`astra/typesupport/type_support.hpp`，由 `TypeSupportPtr` 持有）。D23 之前它们
**同名**（当时的运行时 class 也叫 `TypeSupport`），C++ 一个作用域只有一个名字，于是同一个 TU 只能包含
两个头之一，`idl_type_support.hpp` 甚至用一条 `#error` 把这条限制写死（S6a 定稿）。改名之后冲突不存在了：

1. **同一个 TU 可以同时包含两个头**，`#error` 已删除（D23）。钉住这一点的用例是
   `astra_typesupport.type_support_handle_tu`（`test/test_type_support_handle_tu.cc`）：它在**一个** TU 里
   include 两个头 + `idl_type_support_bridge.hpp`，用 `static_assert` 断言 `TypeSupportHandle` 是抽象类、
   `TypeSupport<VehicleState>` 可实例化、`TypeSupportPtr = shared_ptr<const TypeSupportHandle>`，再断言码器与
   适配器对同一份样本产出同一串字节。
2. **生成头仍然不写码器模板名**：生成头只 include `astra/idl/idl_type_descriptor.hpp` 与
   `astra/idl/idl_type_support_ops.hpp`；理由已从「否则编译不过」变成「没必要」（`docs/08-type-model.md` §3.1），
   而 `Publisher<IDL 类型>` 一直可用（`docs/design/astra_rclcpp.md` §3.9）。

**protobuf 的非模板实现随 D18/S6 退场**（D22）：`ProtobufTypeSupport<T>`、`register_type_support()` 都已删除，
`TypeSupportHandle` 现在只有一个实现——§9.10 的 IDL 适配器。
描述符类型目前**声明**在 `astra_idl/include/astra/idl/idl_type_descriptor.hpp`。

依赖：该头只额外需要一个 **include 路径**（astra_idl 的头），**不是链接依赖**——描述符表是编译进使用方的
常量，`nm -u libastra_typesupport.so` 仍然只有 `astra_rcutils_*`。安装后两个模块的公开头都在
`<prefix>/include`，所以安装形态不需要额外的 CMake 依赖声明（`CMakeLists.txt` 的
`ASTRA_IDL_INCLUDE_DIR` 只用于构建树）。

### 9.2 编码规则（XCDR1 / PLAIN_CDR，小端）

- 一个样本 = 一条 CDR 流，对齐原点是第 0 字节；成员按声明顺序紧排，每个成员先对齐到自己的自然对齐
  （1/2/4/8 字节），插入的填充字节写 0。
- 标量：`boolean` / `octet` / `char` 1 字节、`short` / `unsigned short` 2、`long` / `unsigned long` /
  `float` / 枚举 4、`long long` / `unsigned long long` / `double` 8。浮点写 IEEE-754 位型，整数写补码位型。
- `string`：4 字节长度（**含**结尾 NUL）+ UTF-8 字节 + NUL；读侧要求长度 ≥ 1 且结尾必须是 NUL。
- `sequence<T>`：4 字节元素个数 + 元素紧排（每个元素按 T 的自然对齐，相对流起点）；`bound` 只做校验，不进字节。
- `T[N]`：N 个元素紧排，无长度前缀；`bound` 必须等于 C++ `std::array` 的 N。
- 枚举：按底层 `int32` 编码（docs/08 §5）。
- 嵌套 struct：展开成父流的成员，XCDR1 没有 DHEADER，因此 `@final` 与 `@appendable` 的字节完全相同。
- `@optional`：XCDR1 的参数表项，固定 12 字节头 + 载荷（缺失时长度 0、无载荷）：
  - 4 字节短头 `0x00087f01`（PID `0x3f01` = "扩展头跟随"、MU 位置 1、长度字段固定 8）；
  - 8 字节扩展头：`member_id`（取 `FieldDescriptor::id`）+ 载荷字节数；
  - 载荷内部**从载荷自己的第 0 字节重新起算对齐**（子流），写出的长度是载荷真实长度（不补 4）；
  - 样本末尾不补 padding：padding 属于"下一个成员的对齐"，所以最后一个成员是 optional 时样本长度可能不是 4 的倍数。
- 字节序固定小端；每个值逐字节组装，因此与宿主字节序、宿主的对齐规则无关。
- **不含 4 字节封装头**：`Serialize` 产出 DDS 载荷体，加 `0x0001`（CDR_LE）封装头是后端的事（§9.8 第 1 条）。
- 反序列化接受尾部多余字节（`docs/02-wire-protocol.md` §8）；越界、长度自相矛盾、成员 id 与表不符一律报错。

### 9.3 元素 kind：读表（`FieldDescriptor::element_kind`）

`docs/08-type-model.md` §7.1 追加的 `FieldDescriptor::element_kind` 已由 `astra_idl_gen` 填出，
码器**以表为准**决定"一个元素是什么"，不再用 C++ 类型推导线格式：

- 表负责全部线格式事实：成员顺序、成员 `kind`、`is_optional`、`bound`、复合元素的 `element`，
  以及元素的 `element_kind`（`sequence<float>` 的元素是 `kFloat32`，标量元素因此只靠表就可编码）。
- `detail::check_element<T>()` 读 `field.element_kind` 并要求它与生成结构体的元素类型**完全一致**
  （`detail::kind_of<T>()` 只作为被比对的一方存在）；不一致即报错
  `the schema table says the elements are kXxx, the generated C++ element type is kYyy`。
  复合元素另外要求 `field.element != nullptr` 且 `is_enum` 与 C++ 枚举一致。
- `detail::encode_element` / `detail::decode_element` 按 `field.element_kind` 选分支：
  `kStruct` 递归进该描述符的码器，`kEnum` 按底层 int32，`kString8` 写长度前缀，其余按标量。
  分支体里的 `if constexpr` 只用来让"该 C++ 类型无法表示的分支"保持可编译，不参与线格式判断；
  `check_element` 已经挡掉了种类不符的表，因此这些分支不可达。
- 成员侧（非容器）的校验不变：`field.kind` 必须等于 C++ 成员的 kind；容器必须是
  `kSequence`/`kArray`；`std::optional` 必须 `is_optional`；数组 `bound` 必须等于 `std::array` 的 N；
  成员个数必须等于 `field_count`。

### 9.4 与 Cyclone 的字节一致性证据

方法（`test/test_idl_type_support_cyclone.cc`，CTest `astra_typesupport.idl_type_support_cyclone`）：
同一个 `.idl` 在构建期走两条生成路径——`astra_idl_gen` 出 C++ 结构体 + schema 表，`idlc -l c` 出
C 结构体 + `dds_topic_descriptor_t`；测试进程里对同一组值分别调用我们的 `Serialize()` 与 Cyclone 的
`dds_stream_write_sample(..., DDSI_RTPS_CDR_ENC_VERSION_1)`，逐字节比较；相等后再用我们的
`Deserialize()` 读 Cyclone 的字节，并要求"读回的值再序列化"仍得到同一串字节。

覆盖（10 个用例）：`examples/idl/vehicle_state.idl`；`examples/idl/status.idl`（`DeviceInfo` 的
`sequence<float>`、`NetworkInfo` 的 `sequence<string>`、`StatusSnapshot` 的嵌套 struct 与
`sequence<struct>`）；`test/idl/type_support_probe.idl`（全部标量、枚举、定长数组、`@optional` 的三种
存在性组合、末尾 optional 的 padding 边界）。2/8 字节对齐、UTF-8 字符串长度、空序列与全默认值都在比较范围内。

实测（两侧完全相同的成对字节，取自该用例）：

```text
DeviceInfo（sequence<float> + 字符串）77 字节
  astra  : 08 00 00 00 6f 72 69 6e 2d 6e 78 00 08 00 00 00 00 00 2a 42 03 00 00 00 00 00 c0 3f ...
  cyclone: 08 00 00 00 6f 72 69 6e 2d 6e 78 00 08 00 00 00 00 00 2a 42 03 00 00 00 00 00 c0 3f ...

@optional middle（12 字节参数头；长度 0 表示缺失）52 字节
  astra  : 01 7f 08 00 00 00 00 00 00 00 00 00 01 7f 08 00 01 00 00 00 09 00 00 00 05 00 00 00 6f 6e 6c 79 ...
  cyclone: 01 7f 08 00 00 00 00 00 00 00 00 00 01 7f 08 00 01 00 00 00 09 00 00 00 05 00 00 00 6f 6e 6c 79 ...

末尾 @optional（载荷 7 字节，样本不补尾）23 字节
  astra  : 01 00 00 00 01 7f 08 00 01 00 00 00 07 00 00 00 03 00 00 00 68 69 00
  cyclone: 01 00 00 00 01 7f 08 00 01 00 00 00 07 00 00 00 03 00 00 00 68 69 00
```

### 9.5 不支持项（明确返回错误，不半实现）

| 输入 | 行为 |
|---|---|
| `@mutable` 类型 | `Serialize`/`Deserialize` 返回 false，错误含 "@mutable"（需要 EMHEADER + 长度前缀，docs/08 §5 明确 S2 不做） |
| `map` 成员（`kMap`） | false，错误含 "map"（S1 也不生成） |
| `union` 成员（`kUnion`） | false（S1 不生成联合体） |
| 表与生成结构体不一致 | false，错误指出成员名与不一致的原因 |
| 非 Cyclone 的短 PL 头（4 字节、PID ≤ 0x3f00） | 读侧拒绝，只接受扩展形式。Cyclone 只产生扩展形式；Fast DDS 等实现可能产生短形式，属 S3 互通项 |
| XCDR2 | 不支持（docs/08 §5 选定 XCDR1；XCDR2 的 DHEADER 与 4 字节 EMHEADER 布局不同） |
| `wchar`/`wstring`/`long double`/多维数组/嵌套容器 | S1 已拒绝，本层不可能遇到 |
| `string<n>` 上界校验 | 不做：上界不进 schema 表（`docs/design/astra_idl.md` §9.5），字节与校验都不涉及 |
| 未知枚举值 | 读侧接受（按底层整型读，不校验是否为字面量） |

### 9.6 错误模型与缓冲语义

- 与 §3.0 一致：返回 `bool`，失败时设置调用线程的 rcutils error state，文案前缀 `astra_typesupport:`。
- `Serialize` 失败时 `*buffer` 为空；`Deserialize` 失败时 `*message` 回到默认构造值（文档化的"全或无"）。
- 分配失败（`std::bad_alloc`）不转换，向上传播。
- 读侧用 `min_element_size()` 先做元素个数上界检查，损坏样本不会触发巨量分配；`@optional` 载荷在独立子流里
  解码，子流越界立即失败。`-fsanitize=address,undefined`（`ASAN_OPTIONS=detect_leaks=1`）下 §9.7 的
  2 个测试、21 个用例全绿、无 report。

### 9.7 测试

| CTest | 用例 | 内容 |
|---|---|---|
| `astra_typesupport.idl_type_support` | 13 | 往返（标量 / 容器 / `@optional`）、默认构造（ADL 取表）、定长数组成员的默认初始化、`@optional` 头的字面字节、`@mutable` / `map` / 表不一致（含 `element_kind` 不符）/ 空指针 / 损坏样本的拒绝 |
| `astra_typesupport.idl_type_support_cyclone` | 10 | 与 Cyclone 逐字节一致（§9.4）、截断样本拒绝、尾部多余字节接受 |

两个目标的输入都在构建期生成：`astra_generate_idl_types()`（C++ 侧）与 `idlc -l c`（Cyclone 侧），
`idlc` 取 `cyclone_dds::idlc`（astra_cyclonedds 的 stage）。astra_typesupport 因此从 5 个测试 / 39 个用例
长到 7 个测试 / 62 个用例（39 个 protobuf 用例不变，IDL 侧 23 个）；公开头自包含检查从 3 个 TU 长到 4 个。

### 9.8 S3 的接入点

1. **后端拿字节**：`rmw` 发布路径对 `const T&` 调 `TypeSupport<T>::Serialize`，把字节交给后端；Cyclone 后端
   在它前面加 4 字节封装头（`0x0001` = CDR_LE），Fast DDS 同理。字节体已经是 Cyclone 语义，无需再跑一遍
   厂商序列化，也不需要第二个运行时实现。
2. **类型的另一端**：Cyclone 的 `dds_create_topic` 需要 `dds_topic_descriptor_t`（idlc 生成、含 XTypes TypeObject）。
   S3 的两个选项：(a) 后端构建期继续用 idlc 生成描述符，与 S2 的字节路径共享同一个 `.idl`（§9.4 的测试已经
   把两条路的字节钉在一起），或 (b) 由 `TypeDescriptor` 构造 `dds_cdrstream_desc`。两条路都要求
   `TypeName()` 与 idlc 的 `m_typename` 相同——`docs/08 §4` 已把"全限定名 = DDS type_name"写成契约。
3. **`TypeSupport<T>` 的构造**：已交付（§9.1）。生成头里那行 ADL 访问器
   `astra_idl_type_descriptor(const T*)` 加默认构造已经落地，后端直接写
   `TypeSupport<T> type_support;` 即可；序列化 ABI 不变。
   类型注册（`TypeRegistry`）与 `astra_msg_type_support(T*)` 的形状仍由 S3 决定。
4. **命名与收敛**：D23 把运行时的非模板接口改名为 `TypeSupportHandle`，本模板独占 `TypeSupport<T>` 这个名字，
   §9.1 的同名互斥限制（以及那条 `#error`）随之消失；
   若同时把描述符类型从 astra_idl 搬进本模块（`idl_type_descriptor.hpp` 注释里的计划），
   `idl_type_support.hpp` 的 include 行换成模块内的头，本模块对 astra_idl 的 include 路径依赖也随之消失。

### 9.9 已知观察（移交 S1 / S3）

- 生成的 `std::array<T, N>` 成员**已带 `{}` 默认成员初始化**（S1.1 修复）：`T value;` 与 `T value{};`
  的定长数组成员都是 0，不再有未初始化内存被当作数据发出去。证据：
  `astra_typesupport.idl_type_support` 的 `DefaultInitialisesFixedSizeArrays`（值断言 + 两种初始化的
  字节相同）与 `astra_idl.idl_fields` 的 `GeneratedTypesAreOrdinaryAggregates`。
- `FieldDescriptor::id` 目前只用于 `@optional` 头的成员 id 校验；XTypes 兼容性判定（S3）还需要
  `docs/08 §7.2` 的 id 唯一性校验，属生成器侧。

### 9.10 IDL → TypeSupportPtr 适配与跨 TU 隔离（S6a）

> 上游：`docs/design/astra_rclcpp.md` §3.9（`type_support_of<T>()` 的三条来源）。本节说明「一个生成的 IDL 类型怎样拿到 `astra::typesupport::TypeSupportPtr`」以及为什么必须跨 TU。

**问题**：`Publisher<T>`/`Subscription<T>` 只需要一个 `TypeSupportPtr`（`type_name` + `schema_hash` + `serialize`/`deserialize`），而实现它的对象必须同时知道两件事：protobuf 侧的多态基类 `TypeSupportHandle`，以及该类型的 XCDR1 码器 `astra::typesupport::TypeSupport<T>`。这两者在同一个 TU 里**不能共存**（§9.1）。

**结构（三件东西、三个 TU）**：

| 位置 | 内容 | 这个 TU 能看到什么 |
|---|---|---|
| `astra/idl/idl_type_support_ops.hpp`（astra_idl） | `struct IdlTypeSupportOps`：六个函数指针（`type_name`/`schema_hash`/`serialize`/`deserialize`/`create_message`/`destroy_message`），只谈 `void*` 与 `std::vector<std::uint8_t>*` | 无 astra_typesupport；无码器 |
| 生成的 `<stem>_type_support.cc`（每输入一份） | 每个结构体一张 ops 表 + 若干匿名命名空间的自由函数，函数体就是 `TypeSupport<T>().Serialize(...)` 等 | 码器 + 生成的类型头；**没有**运行时的 `class TypeSupportHandle` |
| `astra_typesupport/src/idl_type_support_bridge.cc` | `IdlTypeSupportAdapter final : public TypeSupportHandle`，五个虚函数全部转发到 ops 表；工厂 `make_idl_type_support(ops)` | 运行时的 `class TypeSupportHandle` + ops 头；**没有**码器 |

`astra_rclcpp` 只 include `astra/typesupport/idl_type_support_bridge.hpp`（声明工厂，见下一段），并从生成头里取 `astra_idl_type_support_ops(const T*)` 这个 ADL 钩子拿到表。这样一来：

- `Publisher<IDL 类型>` 的 TU 里只有运行时的 `class TypeSupportHandle` 与 ops 结构体，没有码器模板；
- 实例化码器的唯一 TU 是生成的 `<stem>_type_support.cc`，其中没有那个 class；
- 两者在同一进程里只通过**符号**（`IdlTypeSupportOps` 的函数指针）相遇，不共享任何类型定义。

**钩子与工厂**（形状固定，生成器与桥各写一半）：

    // 生成头（类型自己的命名空间里）
    extern const ::astra::typesupport::IdlTypeSupportOps aos_status_msg_DeviceInfo_type_support_ops;
    inline const ::astra::typesupport::IdlTypeSupportOps* astra_idl_type_support_ops(const DeviceInfo*)
    { return &aos_status_msg_DeviceInfo_type_support_ops; }

    // astra/typesupport/idl_type_support_bridge.hpp（只有运行时的 class）
    TypeSupportPtr make_idl_type_support(const ::astra::typesupport::IdlTypeSupportOps& ops);

**校验**：`make_idl_type_support()` 拒绝不完整的表（任一函数指针为空）与不合法的 `schema_hash`（必须 32 位小写十六进制，`docs/02-wire-protocol.md` §5），返回 `nullptr` 并把原因写进线程 error state；`astra_rclcpp` 的第三个分支把它转成 `RCLError(ASTRA_RCL_RET_NOT_FOUND)`。生成表恒满足两条，手写表必须自己说清楚——schema hash 是 wire 协议上唯一的类型不匹配防线。

**消息生命周期**：`create_message()` 返回 `unique_ptr<void, MessageDeleter>`，而 `MessageDeleter` 默认按protobuf 的基类 delete。IDL 样本是普通聚合体，那样 delete 是未定义行为，因此 `MessageDeleter` 增加一个可选的 `void (*destroy)(void*)`（默认空 = protobuf 语义），适配层把 ops 表的 `destroy_message` 放进去。接口与既有调用点不变（`astra_typesupport.message_deleter` 全部用例仍走默认路径）。

**分层边界（D23 之后）**：`TypeSupportHandle`（运行时接口）与 `TypeSupport<T>`（码器模板）是两个不同的名字，
所以「同名不同物」这条残余风险不复存在，同一个 TU 可以同时包含两个头（`astra_typesupport.type_support_handle_tu`
用例钉住）。仍然存在的唯一纪律是**语义**上的：一个 `TypeSupportPtr` 适配的是某个具体 IDL 类型的 ops 表，
把别的类型的样本指针交给它，和把样本交给错误的码器一样是未定义行为——这一点 `schema_hash` 与 `matches()`
在运行时挡住（§2），与名字无关。ops 间接层（本节的跨 TU 结构）保留的理由也不再是「名字冲突」，而是
**依赖方向**：运行时不 include 码器（§9.1）。

**测试**：`astra_rclcpp.idl_types`（`docs/design/astra_rclcpp.md` §7.5）在一个进程里同时收发 protobuf 与 IDL 两种类型、两个 topic，并跨进程收发 IDL 类型；`astra_typesupport.idl_type_support` 仍覆盖码器本身，`astra_idl.idl_fields` 覆盖生成表。

