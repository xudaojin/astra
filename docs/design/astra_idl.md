# astra_idl 模块详细设计

> **状态提示（S6-2 / docs/03 D22）**：本模块的 protobuf 路径（`.proto` + `protoc` + `astra_gen` +
> `astra_generate_messages()` + `google.protobuf.FileDescriptorSet`）已经**整体退场**。当前只有一条路径：
> IDL（§9 起）。本文 §1–§3 与 §3.5 保留当时的 protobuf 设计作为历史，protobuf 相关段落一律按「已退场」阅读。

> 契约来源：`docs/00-system-architecture.md` §3（依赖矩阵）、`docs/02-wire-protocol.md` §4/§5
> （序列化与 schema hash）、`docs/03-decisions.md` D5/D6（超级构建、契约先于实现）。
> 本文与实现不一致时以本文为准，先改本文再改代码。

## 1. 定位与边界

一句话：**构建期工具链**，把 `.idl` 变成"C++ 成员结构体 + 运行期 schema 表 + 类型注册表"，
并把这件事包装成其他模块可以直接调用的 CMake 集成函数（`astra_generate_idl_types`）。

### 1.1 做什么

1. （已退场）通过 `protoc` 从 `.proto` 生成 `<stem>.pb.h` / `<stem>.pb.cc`（`astra_generate_messages` 负责调用）。
2. 提供生成器可执行文件 `astra_gen`：读 `protoc --descriptor_set_out --include_imports` 产出的
   `google.protobuf.FileDescriptorSet`，为每个**非 `google/` 前缀**的 proto 文件生成
   `<stem>.astra.hpp` / `<stem>.astra.cc`（类型名常量、schema hash 常量、`TypeSupport` 工厂、
   静态注册）。
3. 实现 `docs/02-wire-protocol.md` §5 的 schema hash：依赖优先的 `FileDescriptorProto` 字节拼接、
   自实现 SHA-256、取小写十六进制前 32 字符。
4. 提供 `astra_generate_messages(TARGET … PROTOS … [INCLUDE_DIRS …])` CMake 函数：构建目录内生成
   全部产物、自动建立对 `astra_gen` 的构建依赖、把生成物接入目标。
5. 保证确定性：输出顺序按 proto 文件名排序、重复运行字节级一致；无消息的文件不产出任何文件。
6. 唯一路径（IDL-first，见 §9）：`idl_msgs_gen` 直接读 `.idl`，生成 C++ 成员结构体与运行期
   schema 表（`astra::typesupport::TypeDescriptor`，契约见 `docs/08-type-model.md`）与 `types/` 注册表，
   入口是 `astra_generate_idl_types()`。第 1–5 条描述的 protobuf 路径已随 S6-2 删除。

### 1.2 不做什么（职责边界）

1. **不做运行时序列化**：protobuf 字节 ↔ 对象由 `astra_typesupport` 完成；
   `astra_idl` 只在构建期产出代码，运行期不参与任何一次收发。
2. **不定义 DDS 类型**：`astra::dds::WireMessage` 归 `astra_rmw`，两个 DDS 后端各自生成，
   与本模块无关。
3. **不做 `.proto` 语法解析**：`protoc` 的 `FileDescriptorSet` 是唯一输入；本模块不实现
   lexer/parser，也不猜测 `.proto` 语义。
4. **不实现 protobuf 运行时**，不分发 protobuf 头文件，不包装 `google::protobuf::Message`。
5. **不提供运行期符号**：`libastra_idl.a` 只被 `astra_gen` 与测试链接；任何运行期模块都不得依赖它。

### 1.3 依赖规则

- 允许：Cyclone IDL AST（仅构建期、PRIVATE，见 §2.4）。不再允许 Protobuf：D22 之后没有 protobuf 依赖。
- 禁止：**任何运行期 Astra 模块**（`astra_rcutils`/`astra_rcpputils`/`astra_logging`/
  `astra_clock`/`astra_typesupport`/`astra_rmw`/`astra_rcl`/`astra_rclcpp`/`astra_parameters`）。
  唯一例外是 §7.3 的集成测试，它链接 `astra::typesupport` 验证生成代码契约，**不进公开符号、
  不进安装物**。
- 不得被依赖：任何运行期模块不得 `target_link_libraries(… astra::idl …)`。

## 2. 依赖

### 2.1 第三方依赖

| 依赖                 | 版本/来源                                                               | 用途                                       | 不符合时的行为           |
|--------------------|---------------------------------------------------------------------|------------------------------------------|-------------------|
| Cyclone IDL AST（`libcycloneddsidl`） | vendored Cyclone DDS 11.0.1 的 stage（`-DASTRA_IDL_CYCLONE_STAGE=` 可换外部安装） | `idl_msgs_gen` 解析 `.idl`（§2.4） | 配置期 `FATAL_ERROR` |

protobuf（`libprotobuf` + `protoc`）的两行已在 S6-2 删除（docs/03 D22）：本模块不再有 protobuf 依赖，
也不再需要 protoc 插件（`protoc-gen-astra`）这条路。

**硬约束（已核实）**：本机 `libprotoc` 无 dev 包，`google/protobuf/compiler` 头文件不存在，
因此**不能写 protoc 插件**（`protoc-gen-astra`）。`astra_gen` 因此是一个独立进程：
protoc 只负责产出 descriptor set，Astra 侧的全部代码生成在本进程内完成。

### 2.2 Astra 模块依赖

- 运行期：**无**。
- 构建期：**无 Astra 模块**，只有 Cyclone IDL AST（§2.4）。
- 生成物契约依赖：生成的 `<stem>_types.cc` / `<stem>_type_support.cc` 引用 `astra::typesupport` 的
  schema 表与 ops 表类型。这是**产物契约**，不是 `astra_idl` 的依赖：`astra_idl` 不包含、不链接、
  不安装 `astra_typesupport`。

依赖方向：

```
.idl --(libcycloneddsidl)--> idl_msgs_gen --(写出)--> <ns>/<snake_case>.hpp / <stem>_types.cc /
                                                          <stem>_type_support.cc / types/*.json
                                                                  |
                                                        (被编译，链接 astra::typesupport)
```

### 2.3 `libastra_idl` 的第三方依赖：已退场（原 PRIVATE + LINK_ONLY 传递）

S6-2 之前 `libastra_idl` 私有链接 `astra::protobuf`（descriptor 解析、canonical set 序列化），
本节描述那套 PRIVATE / LINK_ONLY 传递规则。protobuf 退场后（docs/03 D22）本模块的第三方依赖
只剩 Cyclone IDL AST，它同样以 PRIVATE 方式链接（§2.4），安装出去的 `astra::idl` 不要求使用方
看到任何第三方 include 目录或库。

### 2.4 构建期依赖（仅 IDL 路径）：Cyclone IDL AST

IDL 路径（§9）用 vendored Cyclone 的 IDL AST 库（上游导出为 `CycloneDDS::idl`，
树内 stage 里是 `libcycloneddsidl` + `idl/*.h`）解析 `.idl`。它**只**被
`src/idl_frontend.cc` 包含，且是 PRIVATE、**构建期**依赖：

| 方面 | 说明 |
|---|---|
| 公开头 | `generator.hpp` / `idl_generator.hpp` / `idl_type_descriptor.hpp` 都不含任何 `idl/` 头，消费者 `#include <astra/idl/...>` 不会拉进 Cyclone |
| 运行期 | 不变：`libastra_idl` 仍不参与任何一次收发，`libcycloneddsidl` 只在生成器进程里存在 |
| 依赖来源 | 树内由 `astra_cyclonedds` 的 stage 提供（`<build>/third_party/cyclone`）；也可用 `-DASTRA_IDL_CYCLONE_STAGE` 指向已安装的 Cyclone DDS |
| 构建顺序 | 全新 build 目录里 stage 尚未装出，此时用 `-L/-l` 命名库路径并由 `add_dependencies(astra_idl astra_cyclonedds_vendored)` 排序（Ninja 不接受"没有生成规则的链接输入"，见 `astra_idl/CMakeLists.txt` 注释） |
| 换用外部 Cyclone | `-DASTRA_IDL_CYCLONE_STAGE=<install prefix>`：不再需要树内 stage |
| 没有 protobuf-only 开关 | `include/astra/idl/idl_generator.hpp` 是公开头，装了头却没有实现是库无法兑现的契约，因此 IDL 路径不可关闭；只想要 protobuf 路径的环境应当不构建本模块 |

分层的含义：模块顺序表里 `astra_cyclonedds` 在 `astra_idl` 之前，因此这条构建期依赖**不新增环**；
但它是本模块第一次依赖另一个 Astra 模块（此前 §2.2 写的是"构建期无依赖"），故在此单列。

## 3. 对外接口契约

本模块的对外接口有三层：C++ 库头文件、`astra_gen` 命令行、生成的代码与 CMake 函数。

### 3.1 头文件清单

| 头文件                                        | 安装 | 自包含                                   | 说明                                     |
|--------------------------------------------|----|---------------------------------------|----------------------------------------|
| `include/astra/idl/generator.hpp`          | 是  | 是（`<string>`、`<vector>`，不引入 protobuf） | 唯一的公开头文件；`astra_add_header_check` 独立编译 |
| `include/astra/idl/detail/sha256.hpp`      | 否  | 是                                     | 私有：SHA-256 实现                          |
| `include/astra/idl/detail/schema_hash.hpp` | 否  | 是（引入 protobuf descriptor）             | 私有：依赖闭包/拓扑序/schema hash                |
| `include/astra/idl/detail/codegen.hpp`     | 否  | 是（引入 protobuf descriptor）             | 私有：文本渲染                                |
| `src/generate.cc`                          | —  | —                                     | 公开 API 的实现                             |

公开头文件刻意**不出现 protobuf 类型**：`generate()` 的入参是 descriptor set 的路径，而不是
`FileDescriptorSet` 对象。这样安装出来的头文件不把 protobuf 变成使用方的编译期依赖；配合 §2.3 的
PRIVATE 依赖（导出为 `$<LINK_ONLY:…>`），使用方既不需要 protobuf 头，也不需要自己再链接 protobuf。

### 3.2 `generator.hpp` 接口

```cpp
namespace astra { namespace idl {

struct SkippedFile {
  std::string file_name;  // descriptor 里的名字，如 "astra/msg/v1/enums.proto"
  std::string reason;     // "no message definitions (enums: 2, services: 1)"
};

struct GenerateResult {
  std::vector<std::string> written;  // 相对 out_dir 的文件名，按生成顺序
  std::vector<SkippedFile> skipped;  // 按 file_name 升序
  std::string error;                 // 空 = 成功
  bool ok() const noexcept { return error.empty(); }
};

GenerateResult generate(const std::string& descriptor_path, const std::string& output_dir);

} }  // namespace astra::idl
```

`generate()` 契约：

- **前置条件**：`descriptor_path` 指向
  `protoc --descriptor_set_out --include_imports` 产出的 `FileDescriptorSet`（被列文件的
  import 必须都在集合内，否则无法计算闭包 hash）；`output_dir` 是可写目录或可创建的路径。
- **后置条件（成功）**：`written` 列出写出的全部文件（每个有消息的 proto 贡献
  `<stem>.astra.hpp` 再 `<stem>.astra.cc`；proto 文件按名字升序处理）；`skipped` 列出被跳过的
  proto 及原因；产物是 descriptor 字节的纯函数，**同一输入两次运行逐字节相同**。
- **错误路径**：失败时 `error` 非空、`ok()==false`；失败前已写出的文件**不回滚**
  （生成器不做事务，见 §5.2）。错误消息一律可定位：`file '<name>'` + 行号（descriptor 仍带
  `SourceCodeInfo` 时）/ import 名。
- **不完全输入**：`descriptor_path` 为空、`output_dir` 为空、文件读不到、内容不是
  `FileDescriptorSet`、集合里出现重名文件、两个 proto 归一到同一个 `<stem>`、import 缺失、
  import 成环、输出目录建不出来——全部走错误路径，不产生半成品"成功"。
- **空集合**：合法输入，返回成功且两个列表都为空。

### 3.3 `astra_gen` 命令行契约

```
astra_gen <descriptor_set.pb> <out_dir>
```

- **参数个数不为 2**：stderr 打印 `usage: astra_gen <descriptor_set.pb> <out_dir>` 与两行参数说明，
  退出码 **2**。
- **成功**：stdout 依 proto 文件名顺序输出

  ```
  astra_gen: skip '<file>': <reason>
  astra_gen: generated '<name>'
  astra_gen: <N> file(s) written, <M> file(s) skipped
  ```

  退出码 **0**（有文件被跳过也是成功）。
- **失败**：stderr 打印 `astra_gen: error: <可定位原因>`，退出码 **1**；stdout 已打印的成功项保留。
- 不读环境变量、不读 stdin、不写除 `out_dir` 之外的任何路径。

### 3.4 生成代码契约（与 astra_typesupport 共同冻结）

对 proto 文件 `astra/msg/v1/vehicle_state.proto`（package `astra.msg.v1`，消息
`VehicleState`）：

- **文件名**：`stem` = proto 文件名的 basename 去掉扩展名（`vehicle_state`），产物
  `<stem>.astra.hpp` / `<stem>.astra.cc`，扁平放在 `out_dir`。
- **符号**：全限定名把 `.` 换成 `_`（`astra_msg_v1_VehicleState`）；C++ 类型名把 `.` 换成
  `::` 并加前导 `::`（`::astra::msg::v1::VehicleState`）；头文件 guard =
  大写 stem + `_ASTRA_HPP_`。
- **覆盖范围**：每个 message（含嵌套 message）生成"三件套"；**enum / service 不生成任何东西**；
  没有任何 message 的文件整个跳过（不产出文件）。

`vehicle_state.astra.hpp`（逐字，`header.astra.hpp` 同构）：

```cpp
#ifndef VEHICLE_STATE_ASTRA_HPP_
#define VEHICLE_STATE_ASTRA_HPP_
#include <memory>
#include "astra/typesupport/protobuf_type_support.hpp"
#include "vehicle_state.pb.h"
namespace astra_generated {
extern const char astra_msg_v1_VehicleState_type_name[];
extern const char astra_msg_v1_VehicleState_schema_hash[];
::astra::typesupport::TypeSupportPtr astra_msg_v1_VehicleState_type_support();
}  // namespace astra_generated
#endif  // VEHICLE_STATE_ASTRA_HPP_
```

`vehicle_state.astra.cc`（逐字，`vehicle_state` 只有一个 message 时；嵌套 message `Wheel` 会
在 `namespace astra_generated` 内多出一组同样的定义，并在同一个匿名 namespace 里多一个
`…_Wheel_registered`）：

```cpp
#include "vehicle_state.astra.hpp"
#include "astra/typesupport/type_registry.hpp"
namespace astra_generated {
const char astra_msg_v1_VehicleState_type_name[] = "astra.msg.v1.VehicleState";
const char astra_msg_v1_VehicleState_schema_hash[] = "<32 hex>";
::astra::typesupport::TypeSupportPtr astra_msg_v1_VehicleState_type_support() {
  static const ::astra::typesupport::TypeSupportPtr instance =
      std::make_shared<::astra::typesupport::ProtobufTypeSupport<::astra::msg::v1::VehicleState>>(
          astra_msg_v1_VehicleState_type_name, astra_msg_v1_VehicleState_schema_hash);
  return instance;
}
}  // namespace astra_generated
namespace {
[[maybe_unused]] const bool astra_msg_v1_VehicleState_registered =
    ::astra::typesupport::register_type_support(
        ::astra_generated::astra_msg_v1_VehicleState_type_support());
}  // namespace
```

与冻结片段的**三处说明**（第 1 条为已裁定项，见 §8.3）：

1. `.astra.cc` 的第二行 `#include "astra/typesupport/type_registry.hpp"` 是必须的：
   `register_type_support()` 声明在 `type_registry.hpp`，`protobuf_type_support.hpp` →
   `type_support.hpp` 不含它，只有片段里的单条 include 时生成代码无法编译。
   `astra_typesupport` 自己的参考样例（`test/handwritten_generated_sample.cc`）同样显式包含该头。
   契约所有者已裁定保留双 include（生成代码只包含它真正使用的头，避免让只想序列化的使用方
   被传递拉进注册表）。`.hpp` 与符号名、字符串常量、调用形状全部与冻结片段一致。
2. 冻结片段里的 `// "astra.msg.v1.VehicleState"` 与 `// 32 位小写 hex` 是**注释说明**，不是要
   生成的注释；产物不写这两条注释。
3. 上面两个代码块沿用冻结片段的示例消息 `astra.msg.v1.VehicleState`（规则与名字无关）；
   仓库自己的夹具用**模块私有包** `astra.test.idl.v1`（§7.3），所以 `test/golden/` 里的符号是
   `astra_test_idl_v1_*`、哈希是夹具自己的值。真实哈希由 §4.2(b) 计算，不在本文档里写死。

#### 3.4.1 ADL 钩子（与 astra_rclcpp 冻结）

除了三件套，生成的头文件还在**消息自己的 C++ 命名空间**（即 proto package）里额外声明一个
`inline` 重载，让客户端模板层（`node->create_publisher<MessageT>()`）能用**实参依赖查找**从
`MessageT` 找到类型支持，而生成代码不需要 include 客户端层、客户端层也不需要为每个消息写 trait
特化：

```cpp
namespace astra { namespace msg { namespace v1 {
inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(VehicleState*) {
  return ::astra_generated::astra_msg_v1_VehicleState_type_support();
}
} } }  // namespace astra::msg::v1
```

规则（逐条与 `astra_rclcpp` 对齐）：

- **命名空间 = proto package**，按 `.` 逐层展开；因此对任意 `T*` 做非限定调用
  `astra_msg_type_support(p)` 都能靠 ADL 找到（关联命名空间就是 T 所在的 package）。
- **没有 package 的 proto**：钩子落在**全局命名空间**（夹具 `no_package.proto` 覆盖这一分支，
  见 §7）。
- **嵌套 message** 同样放在 package 命名空间里，参数类型是 package 内的相对类型名
  （`Outer::Inner`），因此它和父消息构成同一命名空间下的重载集合，互不遮挡。
- `inline`（头文件内定义，可被任意多个 TU 包含）。
- 只依赖 `astra/typesupport/protobuf_type_support.hpp`（`TypeSupportPtr`），**不引用 rcl/rclcpp**；
  函数体只调用本头文件前面已声明的 `astra_generated::<sym>_type_support()`。
- 每个 message（含嵌套）各一个重载；enum/service 不生成钩子。

### 3.5 `astra_generate_messages()` CMake 契约（已退场，S6-2 删除）

```cmake
astra_generate_messages(TARGET <target>
                        PROTOS <a.proto> [<b.proto> ...]
                        [INCLUDE_DIRS <dir> ...])
```

- **调用时机**：必须在 `add_executable()` / `add_library()` **之后**；对不存在的目标调用是
  `FATAL_ERROR`。
- **前置**：`astra_gen` 目标存在（否则 `FATAL_ERROR` 并提示把 `astra_idl` 加进构建）、
  `${ASTRA_PROTOC_EXECUTABLE}` 可用（否则先 `astra_find_protobuf()`）。
- **生成物**：`${CMAKE_CURRENT_BINARY_DIR}/astra_generated/<target>/` 下的
  `<stem>.pb.h`、`<stem>.pb.cc`、`<stem>.astra.hpp`、`<stem>.astra.cc`，以及一次性的
  `<target>.descriptor.pb`。
- **构建依赖**：`protoc` 两条自定义命令依赖 `.proto` 文件；`astra_gen` 那条用
  `$<TARGET_FILE:astra_gen>` 作为命令，并 `DEPENDS astra_gen`，因此构建顺序自动正确。
- **接入目标**：全部 `.cc` 与头文件通过 `target_sources()` 加入目标；生成目录
  `target_include_directories(<target> PUBLIC …)` 传递；`target_link_libraries(<target> PUBLIC
  astra::protobuf)`（`.pb.cc` 与生成头都需要 protobuf 头）。
- **使用方还需要** `astro::typesupport`——`astra_generate_messages` **不会**替你链接它：
  `astra_idl` 不依赖运行期模块（§1.3），所以那条链接由调用方写
  （示例见 §8.2 第 5 条）。
- **`PROTOS` 语义**：必须列出所有要生成、要编译的 `.proto`（含被 import 的非 `google/` proto）。
  每个 proto 以自己的目录 + `INCLUDE_DIRS` 作为 `-I` 根、以绝对路径传给 protoc，因此产物扁平；
  import 必须通过这些根解析（同目录时用裸文件名）。
- **无消息的 proto 可以出现在 `PROTOS` 里**：它仍会得到 `.pb.h/.pb.cc`（被 import 时需要），
  但 `astra_gen` 不为它生成 `.astra.*`。CMake 在配置期用一次 protoc 探测
  （`--descriptor_set_out` + `--decode` 判断 `message_type`）决定哪些 `.astra.cc` 属于构建产物，
  避免"声明了永远不出现的构建输出"。`.proto` 被登记为 `CMAKE_CONFIGURE_DEPENDS`，改动后会重新探测。
- **错误**：目标不存在、`astra_gen` 缺失、protoc 缺失、protoc 拒绝某个 proto、descriptor 无法解码、
  两个 `PROTOS` 归一到同一 `<stem>`——全部 `FATAL_ERROR` 并给出可定位信息。
- **限制**：生成物是构建产物——它只存在于构建目录，`install(TARGETS)` 不会安装
  `<gen_dir>` 下的 `.pb.h`/`.astra.hpp`，所以 `astra_generate_messages` 只服务构建树内的目标。
  需要发布消息代码的工程应把生成目录纳入自己的打包/发布流程，而不是把该目标塞进安装导出集。

### 3.6 公开符号与实现一一对应

| 符号                                    | 声明位置                                  | 实现位置                                                    | 说明                                               |
|---------------------------------------|---------------------------------------|---------------------------------------------------------|--------------------------------------------------|
| `astra::idl::SkippedFile::file_name`  | `include/astra/idl/generator.hpp`     | `src/generate.cc`（填充）                                   | descriptor 内的文件名                                 |
| `astra::idl::SkippedFile::reason`     | 同上                                    | `src/codegen.cc::render_file`                           | `no message definitions (enums: N, services: M)` |
| `astra::idl::GenerateResult::written` | 同上                                    | `src/generate.cc`                                       | 生成顺序的文件名列表                                       |
| `astra::idl::GenerateResult::skipped` | 同上                                    | `src/generate.cc`                                       | 按文件名升序                                           |
| `astra::idl::GenerateResult::error`   | 同上                                    | `src/generate.cc`/`src/schema_hash.cc`/`src/codegen.cc` | 空 = 成功                                           |
| `astra::idl::GenerateResult::ok()`    | 同上（内联）                                | 头文件内联                                                   | `error.empty()`                                  |
| `astra::idl::generate()`              | 同上                                    | `src/generate.cc::generate`                             | 读 → 解析 → 排序 → 校验 → 逐文件 hash → 渲染 → 写盘            |
| `astra_generate_messages`（CMake）      | `cmake/astra_generate_messages.cmake` | 同文件                                                     | 见 §3.5                                           |
| `astra_gen`（可执行文件）                    | —                                     | `src/astra_gen.cc::main`                                | 见 §3.3                                           |

私有实现符号（不安装、不承诺兼容）见 §4.1。

### 3.7 线程安全声明

- `generate()` **可重入、无全局状态**：多线程对**不同** `output_dir` 并发调用安全；对**同一**
  `output_dir` 并发调用会在文件层面互相覆盖（不保证结果），文档不支持。
- `Sha256` / `RenderedFile` 等私有类型不是线程安全的，按值独占使用。
- `astra_generate_messages` 是 CMake 函数，只在配置期执行，无线程语义。
- 生成代码本身没有可变全局状态：`…_type_support()` 内是函数局部 `static`（C++11 起线程安全），
  `…_registered` 只在静态初始化期写一次。

## 4. 内部结构

### 4.1 文件划分

| 文件                                             | 职责                                                 | 依赖                                    |
|------------------------------------------------|----------------------------------------------------|---------------------------------------|
| `include/astra/idl/generator.hpp`              | 公开 API：`GenerateResult`/`SkippedFile`/`generate()` | 仅标准库                                  |
| `include/astra/idl/detail/sha256.hpp/.cc`      | FIPS 180-4 SHA-256（流式）+ 小写 hex 编码                  | 无                                     |
| `include/astra/idl/detail/schema_hash.hpp/.cc` | `google/` 判定、文件查找、依赖闭包 + 拓扑分层、schema hash          | `sha256.hpp`、protobuf descriptor      |
| `include/astra/idl/detail/codegen.hpp/.cc`     | 名字派生（stem/guard/symbol/C++ 名）、消息收集、文本渲染、诊断行号       | `schema_hash.hpp`、protobuf descriptor |
| `src/generate.cc`                              | 公开 API 实现：读文件、解析、排序、重名/同 stem 校验、建目录、逐文件产出         | 上面三个                                  |
| `src/astra_gen.cc`                             | CLI：参数校验、调用 `generate()`、stdout/stderr 格式、退出码      | `generator.hpp`                       |
| `cmake/astra_generate_messages.cmake`          | CMake 集成函数（§3.5）                                   | `astra_protobuf.cmake`、`astra_gen` 目标 |
| `test/proto/*.proto`                           | 夹具：有消息 / 有 import / 只有 enum+service                | —                                     |
| `test/golden/*`                                | 逐字节黄金文件                                            | —                                     |

### 4.2 关键算法

**(a) 依赖闭包与拓扑分层**（`schema_hash.cc::dependency_order`）

```text
closure(file):
  stack = [file]; visited = {}
  while stack:
    f = pop
    if f in visited: continue
    visited += f
    如果 f 不在 descriptor 集合: 报错 "import ... is not in the descriptor set (run protoc with
                                    --include_imports)"，带 <importing file>:<line>
    如果 f 不是 google/: needed += f
    stack += f.dependency            # google/ 也遍历，但只遍历不输出
order:
  blocked = sorted(needed)
  while blocked:
    layer = [f in blocked | 所有 effective_dependency(f) 已输出]   # 同层保持名字升序
    若 layer 为空: 报错 "dependency cycle among ..."
    order += layer; emitted += layer; blocked -= layer
```

`effective_dependency(f)` = 直接非 `google/` 依赖 **加上** 通过 `google/` 文件间接可达的
非 `google/` 文件（`a.proto → google/x.proto → b.proto` 时 `b` 必须排在 `a` 前）。
顺序因此只取决于文件名与 import 关系，与 descriptor 集合内部的排列无关。

**(b) schema hash**（`schema_hash.cc::compute_schema_hash`，落地 `docs/02` §5）

```text
1. closure = 目标文件 + 其传递依赖中 **非 google/ 前缀** 的文件
   （google/ 文件只用于遍历依赖边，永远不进 payload）
2. 按 (a) 的拓扑序排列：依赖在前，同一层按文件名字典序
3. 对 closure 里的每个 FileDescriptorProto **清除 source_code_info**
4. 依次把每个 FileDescriptorProto 加进**一个新的** google::protobuf::FileDescriptorSet，
   然后**把整个 set 序列化一次**（含 repeated 字段的 framing）
5. schema_hash = hex_lower(SHA-256(该字节串))[0:32]
```

**为什么不用另外两种做法**：

- *裸拼接 FileDescriptorProto 字节*（本模块早期实现）：没有长度前缀/字段 framing，protobuf 把
  "相邻的同字段消息"解析为合并消息，因此不同的 descriptor 组合可能拼出相同字节——不满足单射性，
  不适合作为类型兼容性判据。
- *直接哈希 protoc 写出的整份 `.pb` 文件*：依赖 protoc 的发射顺序（多依赖时不可控）与 framing
  细节，等价于把 hash 绑定到某个 protoc 版本。

**采用该做法的附带理由**：

- 由本模块按拓扑序构造 set 再序列化：既有 framing 带来的无歧义性，又完全不受 protoc 内部实现影响；
  与 `docs/02-wire-protocol.md` §5 的"FileDescriptorSet"措辞一致。
- `source_code_info` 必须清除：否则注释、空行、`protoc` 小版本差异都会改变 hash。
  清除后"改注释不影响、改字段名/类型/依赖会变化"。
- `google/` 文件既不生成也不进 payload（protobuf 运行时布局不应影响业务消息的身份）。

**第三方如何独立复现**：

1. 生成带依赖的 descriptor set：

   ```bash
   protoc --descriptor_set_out=all.pb --include_imports -I <proto 根目录> <stem>.proto
   ```

2. 按上面 5 步写任意语言的实现（protobuf 官方运行时都能读 `FileDescriptorSet`、清
   `source_code_info`、重新序列化），得到 `canonical.pb`，然后

   ```bash
   sha256sum canonical.pb | cut -c1-32
   ```

3. 与本仓库的权威实现对照：`astra_gen all.pb out/` 后，`out/<stem>.astra.cc` 里的
   `..._schema_hash[]` 就是该值。

**特例（可直接用 CLI 复核）**：目标文件没有任何非 `google/` 依赖时，canonical set 与 protoc
自己写出的 `.pb` 字节完全相同（单文件、默认已剥离 source info），因此

```bash
protoc --descriptor_set_out=x.pb -I <proto 根目录> x.proto
sha256sum x.pb | cut -c1-32        # == x 的 schema_hash
```

该性质由 `astra_idl.schema_hash` 的
`SchemaHashFromProtoc.EqualsTheRawDescriptorSetBytesForADependencyFreeFile` 守住。

**(c) 名字派生**（`codegen.cc`）

| 输入           | 规则                                   | 例子                                                   |
|--------------|--------------------------------------|------------------------------------------------------|
| `file_name`  | basename 去掉 `.proto`                 | `astra/msg/v1/vehicle_state.proto` → `vehicle_state` |
| header guard | stem 大写，非字母数字 → `_`，后缀 `_ASTRA_HPP_` | `VEHICLE_STATE_ASTRA_HPP_`                           |
| symbol       | 全限定名 `.` → `_`                       | `astra_msg_v1_VehicleState`                          |
| C++ 类型       | 全限定名 `.` → `::`，前导 `::`              | `::astra::msg::v1::VehicleState`                     |

消息收集是深度优先：父 message 先，随后按 `nested_type` 声明顺序展开；enum/service 不收集。

**(d) 渲染**（`codegen.cc::render_file`）

`header_text` 与 `source_text` 完全由字符串拼接产生（无模板引擎、无时间戳、无随机顺序），
因此重复运行天然字节一致。名字合法性在渲染前校验：package 的每一段与每个 message 名必须是
`[A-Za-z_][A-Za-z0-9_]*`，否则报错并给出 `file '<name>':<line>`（`SourceCodeInfo` 存在时）。`.hpp/` 的
include 顺序固定为 `<memory>` → `astra/typesupport/protobuf_type_support.hpp` → `<stem>.pb.h`。

**(e) 定位信息**（`codegen.cc`/`schema_hash.cc` 的 `format_location`）

`FileDescriptorProto.source_code_info.location` 里按 `path` 精确匹配（import 是路径 `{3,i}`，
package 是 `{2}`，顶层 message 是 `{4,i}`，嵌套 message 是 `{…,3,j}`），命中则输出
`file 'x.proto':<1-based line>`，否则退化为 `file 'x.proto'`。**注意**：`protoc` 默认不写
`SourceCodeInfo`，所以行号是"有则给"的增强信息，不是失败前提。

### 4.3 生命周期与状态机

一次 `generate()` 是单向流程，任一步失败立即返回（已写文件保留）：

```text
[读 descriptor 字节] → [ParseFromString] → [收集非 google 目标 + 文件名字升序]
   → [stem 碰撞校验] → [创建 out_dir] → for 每个目标:
        [dependency_order + compute_schema_hash] → [render_file]
             ├─ 无消息 → 记 skipped，继续
             └─ 有消息 → 写 .hpp → 写 .cc → 记 written
   → [返回 GenerateResult]
```

- 没有 init/fini 之类的状态：`generate()` 是纯函数式的一次性调用。
- 生成代码的"生命周期"只有静态初始化：`…_registered` 在进程启动时把 `TypeSupportPtr` 注册进
  `astra::typesupport::TypeRegistry`，此后只读。

## 5. 失败与边界

### 5.1 错误矩阵

| 触发条件                                 | 位置               | 表现                                                                                                          | 退出码/结果      |
|--------------------------------------|------------------|-------------------------------------------------------------------------------------------------------------|-------------|
| 参数个数 ≠ 2                             | `astra_gen.cc`   | stderr usage                                                                                                | 2           |
| descriptor 打不开                       | `generate.cc`    | `cannot open '<path>': <strerror>`                                                                          | 1 / `error` |
| descriptor 不是 `FileDescriptorSet`    | `generate.cc`    | `cannot parse '<path>' as google.protobuf.FileDescriptorSet …`                                              | 1           |
| 集合内文件重名                              | `generate.cc`    | `file '<name>' appears twice in the descriptor set`                                                         | 1           |
| 两个 proto 归一到同一 stem                  | `generate.cc`    | `files 'a/x.proto' and 'b/x.proto' both generate 'x.astra.*'`                                               | 1           |
| import 缺失                            | `schema_hash.cc` | `file 'a.proto':7: import 'missing.proto' is not in the descriptor set (run protoc with --include_imports)` | 1           |
| import 成环                            | `schema_hash.cc` | `dependency cycle among 'a.proto', 'b.proto' (file 'a.proto')`                                              | 1           |
| 目标文件不在集合中                            | `schema_hash.cc` | `file '<name>' is not in the descriptor set`                                                                | 1           |
| 输出目录建不出来                             | `generate.cc`    | `cannot create output directory '<dir>': <strerror>`                                                        | 1           |
| 写文件失败                                | `generate.cc`    | `cannot create '<path>': …` / `failed while writing …`                                                      | 1           |
| 名字无法变成 C++ 标识符                       | `codegen.cc`     | `file 'x.proto':<line>: message name '…' is not usable …`                                                   | 1           |
| 空 descriptor 路径 / 空输出目录              | `generate.cc`    | `descriptor set path is empty` / `output directory is empty`                                                | 1           |
| `PROTOS` 为空 / 目标不存在 / `astra_gen` 缺失 | CMake            | 配置期 `FATAL_ERROR`                                                                                           | 配置失败        |
| protoc 拒绝某个 proto                    | CMake            | `FATAL_ERROR` 带 protoc stderr                                                                               | 配置失败        |

### 5.2 幂等性与确定性

- 同一 descriptor set 反复生成：文件内容逐字节相同（单测 `Generate.IsByteIdenticalAcrossRuns`、
  `GenCli.RepeatedRunsAreByteIdentical`）。
- 产物集合只取决于非 `google/` 文件是否有 message；与 descriptor 内文件排列无关
  （`Generate.OutputOrderDoesNotDependOnTheDescriptorFileOrder`）。
- 失败时**不做事务回滚**：这是显式取舍——生成器面对的输入是构建期产物，失败会立刻中断构建，
  残留文件下一次成功运行会被覆盖。文档与实现一致（`GenerateResult` 注释同样写明）。

### 5.3 资源与并发

- 无 `new`/`delete`、无裸文件句柄：`std::ifstream/ofstream` + RAII，异常路径不泄漏。
- 内存分配失败按 `std::bad_alloc` 传播（构建期工具，不做降级）。
- 并发：`generate()` 无全局状态；同一 `output_dir` 并发写不支持（§3.7）。

### 5.4 与 astra_typesupport 的 schema hash 对齐（已裁定并落地）

契约所有者把 `docs/02-wire-protocol.md` §5 明确定为 §4.2(b) 的"构造一个 set、序列化一次"，
本模块据此实现。对齐结果：对 `astra_typesupport/test/proto/vehicle_state.proto`
（无 import）算得 `92ef11c1b9d65819860bd1e3d64d4bc1`，与该模块测试夹具
`test/handwritten_generated_sample.cc` 里已有的常量**一致**——两个模块现在对同一协议给出同一个值。

一致性原因：无依赖时 protoc 自己写出的 `.pb` 就是该单文件 set 的一次序列化（默认已剥离
source info），两种算法在数学上是同一串字节；有依赖时只有 §4.2(b) 的顺序规则是确定的。

## 6. 扩展点

1. **新增消息类型**：只加 `.proto` 并在调用方 `astra_generate_messages(PROTOS …)` 里列出，
   **不需要改本模块任何代码**。不变量由
   `GenCli.WritesTheGoldenFilesByteForByte`（夹具之外的文件不会出现在 golden 里）与
   `Generate.ProducesTheFixtureAndSkipsTheMessageFreeFile` 守住。
2. **新增一种产物**（例如给每个文件再生成一个 `<stem>.astra.json`）：只改 `codegen.cc` 的
   `render_file` + `RenderedFile` + CMake 的输出列表；命令行参数、公开头文件、
   `generate()` 签名不变。
3. **支持另一种 IDL（非 protobuf）**：新增"IDL → 内部模型（文件名/消息全名/hash 输入）"的适配层，
   复用 `codegen` 与 `generate` 的渲染/写盘部分；`astra_gen` 的 CLI 契约与 CMake 函数签名不变。
   这正是"不要把模块设计成 protobuf 简单包装"（`astra_idl/README.md`）的落地方式：protobuf 只在
   `schema_hash.cc` 与 `codegen.cc` 的"输入解析"处出现。
4. **新增/删除跳过规则**：只改 `codegen.cc::render_file` 的判定；CMake 侧无需改动——配置期探测
   依据的是 protoc descriptor 里是否有 `message_type`，与渲染规则同源。
5. **不变量**：生成文本只由 `codegen.cc` 产生，因此"改渲染逻辑必须同步 golden"是被
   `GenCli.WritesTheGoldenFilesByteForByte` **强制**的（不同步就红）。

## 7. 测试策略

5 个可执行文件 / 50 个用例（`ctest -R astra_idl`），全部不依赖网络、不写仓库内文件
（临时目录用 `mkdtemp`，析构时删除）。

### 7.1 单元测试清单

`astra_idl.sha256`（7，白盒包含私有 `sha256.hpp`）

| 用例                                    | 断言的不变量                                    |
|---------------------------------------|-------------------------------------------|
| `EmptyString`                         | 空串 = `e3b0c442…b855`（NIST 向量）             |
| `Abc`                                 | `"abc"` = `ba7816bf…15ad`                 |
| `OneMillionA`                         | 100 万个 `a` = `cdc76e5c…2cd0`（多块 + 64 位长度） |
| `TwoBlockMessage`                     | 56 字节向量 = `248d6a61…06c1`（长度域跨块）          |
| `StreamingMatchesOneShot`             | 逐字节 / 7 字节乱序块喂入 = 一次性结果                   |
| `ResetRestartsTheStream`              | `reset()` 丢弃先前数据，结果等于重新开始                 |
| `HexEncodingIsLowercaseAndFixedWidth` | `{00,0f,a0,ff}` → `"000fa0ff"`；空输入 → `""` |

`astra_idl.schema_hash`（15，白盒）

| 用例                                                                          | 断言的不变量                                                            |
|-----------------------------------------------------------------------------|-------------------------------------------------------------------|
| `SchemaHashOrder.IsDependencyFirstAndLayerSorted`                           | `a→{b,c}` 得 `[b,c,a]`（同层升序）                                       |
| `SchemaHashOrder.IgnoresTheDeclarationOrderInsideTheSet`                    | 集合内文件顺序不影响顺序与 hash                                                |
| `SchemaHashOrder.TraversesGoogleFilesButNeverEmitsThem`                     | `a→google→x` 得 `[x,a]`，`google/` 不出现                              |
| `SchemaHashOrder.ReportsAMissingImportWithItsLine`                          | 报错含 `'a.proto':7`、import 名、`--include_imports`                    |
| `SchemaHashOrder.RejectsImportCycles`                                       | 环 → 失败且点名环上文件                                                     |
| `SchemaHashOrder.RejectsAFileThatIsNotInTheSet`                             | 目标不在集合 → 失败且点名                                                    |
| `SchemaHash.Is32LowercaseHexCharacters`                                     | 长度 32、字符集 `[0-9a-f]`                                              |
| `SchemaHash.IsStableForTheSameInput`                                        | 同输入两次一致                                                           |
| `SchemaHash.IgnoresSourceCodeInfo`                                          | 加 `SourceCodeInfo`/注释 → hash 不变                                   |
| `SchemaHash.IsTheHashOfADeterministicallyBuiltSet`                          | hash == 手工按 §4.2(b) 构造的 set 序列化字节的 SHA-256 前 32 位；集合内声明顺序反转不改变结果  |
| `SchemaHash.ChangesWithTheFieldName`                                        | 依赖里字段改名 → hash 变                                                  |
| `SchemaHash.ChangesWithTheFieldType`                                        | 依赖里字段改类型（int64→string）→ hash 变                                    |
| `SchemaHash.CoversTransitiveDependencies`                                   | `a→b→c` 改 `c` → `a`/`b` 的 hash 都变                                 |
| `SchemaHash.ChangesWithTheDependency`                                       | 同文件、依赖内容不同 → hash 不同                                              |
| `SchemaHashFromProtoc.IsStableAndIgnoresCommentsAndSourceInfo`              | 真实 protoc：两次一致、`--include_source_info` 与注释不影响、改名/改类型/改依赖会变        |
| `SchemaHashFromProtoc.EqualsTheRawDescriptorSetBytesForADependencyFreeFile` | 无 import 的文件：hash == `sha256sum` protoc 自己写出的 `.pb`（第三方 CLI 复核路径） |
| `SchemaHashFromProtoc.OrdersTheImportBeforeTheDependingFile`                | 真实夹具顺序 = `[header.proto, vehicle_state.proto]`                    |

`astra_idl.generate`（13，公开 API）

| 用例                                                 | 断言的不变量                                                      |
|----------------------------------------------------|-------------------------------------------------------------|
| `ProducesTheFixtureAndSkipsTheMessageFreeFile`     | 4 个产物 + 1 个 skip（原因含 `no message definitions`），产物 == golden |
| `IsByteIdenticalAcrossRuns`                        | 两次运行文件集合与字节一致                                               |
| `DeclaresNothingForGoogleFiles`                    | 只有 `google/` 文件的集合 → 无产物、无 skip                             |
| `SkipsAFileWithoutMessages`                        | 只有 enum+service → skip 且计数正确                                |
| `ReportsAMissingImport`                            | 错误含文件名、import 名、`--include_imports`                         |
| `RejectsTwoFilesWithTheSameOutputStem`             | `a/x.proto` 与 `b/x.proto` → 报错点名两者                          |
| `RejectsADuplicateFileName`                        | 同名文件两次 → 报错                                                 |
| `FailsOnAnUnreadableDescriptor`                    | 路径不存在 → 错误含路径                                               |
| `FailsOnADescriptorThatIsNotAFileDescriptorSet`    | 垃圾字节 → 错误含 `FileDescriptorSet`                              |
| `FailsWhenTheOutputDirectoryCannotBeCreated`       | 父路径是文件 → `cannot create output directory`                   |
| `RejectsEmptyArguments`                            | 空路径 → 失败                                                    |
| `OutputOrderDoesNotDependOnTheDescriptorFileOrder` | 反序声明 → 同样顺序与字节                                              |
| `AcceptsAnEmptyDescriptorSet`                      | 空集合 → 成功、两个列表为空                                             |

`astra_idl.gen_cli`（6，真实进程）

| 用例                                     | 断言的不变量                                                             |
|----------------------------------------|--------------------------------------------------------------------|
| `WritesTheGoldenFilesByteForByte`      | 产物集合 == golden 集合，且逐字节相等；汇总行正确                                     |
| `SkipsMessageFreeFilesOnStdout`        | stdout 含 `skip 'enum_only.proto': no message definitions`，且无该文件的产物 |
| `ReportsGeneratedFilesInFileNameOrder` | stdout 行序 = 跳过项 + 按 proto 名升序的产物 + 汇总                              |
| `RepeatedRunsAreByteIdentical`         | 两次 stdout 相同、每个文件字节相同                                              |
| `FailsOnAMissingDescriptorSet`         | 退出码 1，stderr 含 `astra_gen: error:` 与路径                             |
| `RejectsAWrongInvocation`              | 退出码 2，stderr 含 usage                                               |

`astra_idl.integration`（6，生成代码 + `astra::typesupport`）

| 用例                                               | 断言的不变量                                                                                                                                  |
|--------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------|
| `RegistersItselfDuringStaticInitialization`      | 静态注册可见：`find("astra.test.idl.v1.VehicleState")` 与工厂函数同一实例；`Header`、`…Wheel` 也在                                                          |
| `TypeNameAndSchemaHashFollowTheContract`         | `type_name` 字符串一致；hash 32 位小写 hex 且 `is_valid_schema_hash`；嵌套消息独立身份、同文件同 hash                                                           |
| `ProtobufRoundTripThroughTheTypeErasedInterface` | serialize→deserialize 字段/枚举/重复字段一致                                                                                                      |
| `CreateMessageReturnsAUsableInstance`            | `create_message()` 得到的 `void*` 可写、可序列化、可反序列化                                                                                            |
| `AdlHookFindsTheSameInstance`                    | 非限定调用 `astra_msg_type_support(msg*)`（ADL）取到的实例分别与 `astra_generated::<sym>_type_support()` 指针相等：package 消息、嵌套消息、以及无 package 消息（全局命名空间钩子） |
| `RejectsCorruptedBytes`                          | 非法字节 → 反序列化返回 false                                                                                                                     |
| `RoundTripsAnEmptyMessage`                       | 空消息 0 字节可往返                                                                                                                             |

### 7.2 契约测试

- **文本黄金**：`astra_idl/test/golden/` 与生成物逐字节比较（产物集合也必须相等，防止多生成文件）。
- **确定性**：同输入两次运行字节一致（库级 + CLI 级各一条）。
- **与 protoc 交叉验证**：hash 的"注释/source info 不影响、字段/依赖变化影响"用真实 protoc 输出
  验证（`SchemaHashFromProtoc.*`），不是手工构造的假 descriptor。
- **CMake 契约**：集成测试本身就是 `astra_generate_messages` 的端到端用例——它验证
  `$<TARGET_FILE:astra_gen>` 依赖、`.pb.*` 与 `.astra.*` 同时生成、include 目录传递、
  以及"生成代码 + `astra::typesupport` 能编译并注册"。
- **零警告**：生成代码与手写代码同一套 `-Wall -Wextra -Wpedantic` 编译（`astra_target_defaults`），
  集成测试目标里包含生成的 `.pb.cc`/`.astra.cc`。

### 7.3 外部依赖与 mock

- `protoc`：**真实调用**（测试通过编译期注入的 `ASTRA_IDL_TEST_PROTOC` 路径执行），不 mock——
  descriptor 的字节形态本身就是被测契约的一部分。
- 文件系统：`mkdtemp` 临时目录，析构 `rm -rf`；不写仓库。
- **唯一测试专用依赖**：`astra_idl.integration` 链接 `astra::typesupport`（以及 `astra::rcutils`，
  传递依赖）。这是 §1.3 明确允许的例外：验证生成代码契约必须有运行期注册表。该链接只存在于
  测试目标，不进入 `libastra_idl.a`、不进入安装物。
- **夹具包名必须模块私有**：`test/proto/*.proto` 一律用 `package astra.test.idl.v1;`。
  全限定类型名是运行期身份的键：两个模块若各自定义 `astra.msg.v1.VehicleState`（字段不同），
  schema hash 不同本就是该拦的情况，但作为**测试夹具**会变成地雷——跨模块集成测试同时链接两套
  夹具时，要么同名消息类在链接期重复定义，要么注册表以"同名不同 hash"拒绝，排查成本远高于命名隔离。
  本条同样适用于后续新增的夹具文件。
- **夹具覆盖两个命名空间分支**：`test/proto/*` 里既有带 package 的消息（`astra.test.idl.v1`），
  也有刻意**不带 package** 的 `no_package.proto`（`BareCommand`），后者用于验证 ADL 钩子的
  全局命名空间分支，避免"只测了有 package 的情况"。

## 8. 验收标准

### 8.1 硬性判据

1. `cmake` 配置 + 构建成功，`-Wall -Wextra -Wpedantic` **零警告**（含生成的 `.pb.cc`/`.astra.cc`）。
2. `include/astra/idl/generator.hpp` 通过 `astra_add_header_check` 独立编译
   （`astra_idl_header_check` 目标）。
3. `ctest -R astra_idl` 全绿：5 个测试、50 个用例。
4. golden 逐字节相等；重复运行字节一致。
5. `git status` 只出现 `astra_idl/**` 与 `docs/design/astra_idl.md`。
6. 无第三方库（除 protobuf 运行库）；SHA-256、拓扑排序、文本渲染均为本仓库实现。

### 8.2 Reviewer 可直接执行的命令

```bash
cd <repo>
# 1) 只配置依赖链（其它模块目录可能正在被并行开发）
cmake -S . -B build-idl -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_typesupport;astra_idl" -DASTRA_BUILD_TESTS=ON

# 2) 构建 + 零警告（grep 无输出即通过）
cmake --build build-idl 2>&1 | grep -Ei "warning|error" || echo "no diagnostics"

# 3) 单元/契约/集成测试
ctest --test-dir build-idl --output-on-failure

# 4) 头文件自包含
ls build-idl/astra_idl/CMakeFiles/astra_idl_header_check.dir/header_self_containment/

# 5) 生成器手工冒烟（任意 .proto 目录）
mkdir -p /tmp/idl && protoc --descriptor_set_out=/tmp/idl/d.pb --include_imports \
  -I astra_idl/test/proto astra_idl/test/proto/vehicle_state.proto \
  astra_idl/test/proto/header.proto astra_idl/test/proto/enum_only.proto
build-idl/astra_idl/astra_gen /tmp/idl/d.pb /tmp/idl/out
diff -r /tmp/idl/out astra_idl/test/golden   # 4 个文件逐字节一致

# 6) 安装不破坏 astraTargets 导出，且安装出的 astra_gen 可直接运行
cmake --install build-idl --prefix /tmp/astra_install
grep -n 'add_library(astra::idl' /tmp/astra_install/lib/cmake/astra/astraTargets.cmake
readelf -d /tmp/astra_install/bin/astra_gen | grep -i runpath   # 期望 $ORIGIN/../lib
/tmp/astra_install/bin/astra_gen                                # 期望打印 usage、退出码 2
# 静态构建时额外确认 PRIVATE 依赖以 LINK_ONLY 出现在导出接口里：
#   cmake -S . -B build-idl-static -DASTRA_BUILD_SHARED=OFF ... && cmake --install ...
#   grep -n 'LINK_ONLY:astra::protobuf' /tmp/astra_install_static/lib/cmake/astra/astraTargets.cmake

# 7) 安装包消费者验证（本模块依赖声明的唯一可信判据）
mkdir -p /tmp/astra_consumer && cd /tmp/astra_consumer
cat > CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.16)
project(astra_idl_consumer CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include("/tmp/astra_install/lib/cmake/astra/astraTargets.cmake")
add_executable(consumer main.cc)
# 只链接模块目标：protobuf 必须经 $<LINK_ONLY:> 自动带出，这里不得再写 protobuf
target_link_libraries(consumer PRIVATE astra::idl)
EOF
cat > main.cc <<'EOF'
#include <cstdio>
#include <string>
#include "astra/idl/generator.hpp"
int main(int argc, char** argv) {
  if (argc != 3) return 2;
  const astra::idl::GenerateResult result = astra::idl::generate(argv[1], argv[2]);
  for (const std::string& written : result.written) std::printf("written %s\n", written.c_str());
  if (!result.ok()) { std::fprintf(stderr, "error: %s\n", result.error.c_str()); return 1; }
  return 0;
}
EOF
cmake -S . -B build -G Ninja && cmake --build build
protoc --descriptor_set_out=/tmp/consumer.pb --include_imports -I <repo>/astra_idl/test/proto \
  <repo>/astra_idl/test/proto/vehicle_state.proto \
  <repo>/astra_idl/test/proto/header.proto \
  <repo>/astra_idl/test/proto/enum_only.proto
./build/consumer /tmp/consumer.pb /tmp/consumer_out
diff -r /tmp/consumer_out <repo>/astra_idl/test/golden   # 安装包必须产出同一份字节

# 8) 交付后删除私有构建目录
rm -rf build-idl
```

### 8.3 完成定义（DoD）与待评审项

完成定义：

- 上述 8.2 全绿；
- `docs/design/astra_idl.md`（本文）与实现一致，§3.6 的公开符号表可由
  `grep -n "GenerateResult\|SkippedFile\|generate(" include/astra/idl/generator.hpp` 交叉核对；
- `astra_gen` 与 `astra_generate_messages.cmake` 随模块安装。

已裁定项（记录在案，避免后续反复）：

1. **`.astra.cc` 的 `#include "astra/typesupport/type_registry.hpp"`**：冻结片段的单条 include
   不足让 `register_type_support()` 可见（它声明在 `type_registry.hpp`）。契约所有者裁定：
   **保留双 include**——生成代码只包含自己真正使用的头，`protobuf_type_support.hpp` 不为了别人的
   方便传递包含注册表。
2. **schema hash 的 payload 口径**：契约所有者裁定为 §4.2(b) 的"按拓扑序构造一个
   `FileDescriptorSet`、清除 source info、整体序列化一次"，`docs/02-wire-protocol.md` §5 同步更新；
   裸拼接与 whole-file 两种旧口径均已否决（理由见 §4.2(b)）。两模块的交叉验证值见 §5.4。

## 9. IDL 生成路径（IDL-first，S1）

### 9.1 与 protobuf 路径的关系：并存，不替换

| | protobuf 路径 | IDL 路径 |
|---|---|---|
| 入口可执行文件 | `astra_gen` | `idl_msgs_gen` |
| CMake 函数 | `astra_generate_messages()` | `astra_generate_idl_types()` |
| 输入 | `FileDescriptorSet`（protoc 产出） | `.idl`（内部先用 `cpp -x c -E` 展开 `#include`） |
| 输出 | `<stem>.astra.hpp` / `.cc` | 每类型一个 `<ns>/<snake_case>.hpp` + 每输入一份 `<stem>_types.cc` |
| 产物 | TypeSupport 工厂 + schema hash + 静态注册 | C++ 成员结构体 + 运行期 schema 表（`TypeDescriptor`） |
| 运行期契约 | `ProtobufTypeSupport` / `register_type_support` | `astra::typesupport::TypeDescriptor`（`docs/08-type-model.md` §2） |

两条路径共享同一套基础设施（模块库、参数解析风格、文件写出、确定性输出），但**互不改动**：
`astra_gen`、`astra_generate_messages`、protobuf golden 与既有测试全部保留。迁移期两条路径同时可用，
S5 改写 examples 时才决定谁退场。

### 9.2 分层与前端适配层

    .idl ──cpp -x c -E──► 平铺文本 + 行来源表 ──libcycloneddsidl──► AST
                                                                     │
                        idl_frontend.cc（全模块唯一接触 idlc AST 的文件）
                                                                     │
                                              TypeModel（拥有自己的 std::string）
                                                                     │
                            idl_codegen.cc ──► 每类型头 <ns>/<snake_case>.hpp + <stem>_types.cc（C++ 投影）
                          type_registry.cc ──► types/*.json（JSON 投影，§10）

- **前端适配层**：`include/astra/idl/detail/idl_frontend.hpp` + `src/idl_frontend.cc`。
  `extern "C"` 包装、`cpp` 预处理与行标记归一化、行号回映、模块合并、AST 遍历、拒绝判定
  全部集中在这里；升级 Cyclone 只改这一个 `.cc`（加上头文件里的 `TypeModel` 定义）。
- **其余代码只见 `TypeModel`**：codegen、generator、CLI、测试都不包含任何 `idl/` 头，也不认识
  `idl_node_t` / `idl_pstate_t`。这是 `docs/07-idl-first-roadmap.md` 要求的"薄适配层"。

### 9.3 预处理与"重开模块"

1. AST 解析器**不认 `#include`**（`directive.c` 只处理 `#line` 与 `#pragma keylist`），
   所以每个输入先独立跑一次 `cpp -x c -E`；`-I` 来自 `INCLUDE_DIRS` 加输入自身目录。
2. cpp 的行标记 `# 5 "x.idl"` 归一化成 `#line 5 "x.idl"`：解析器拒绝行号 0，也拒绝
   `<built-in>` / `<command-line>` 这类伪文件名。归一化的同时记下"平铺文本第 N 行对应哪个文件的
   第几行"，于是：**语法错误由 idlc 自己打出 `file:line:col: 原因`**；AST 里发现的构造
   （`@mutable`、`union`）也能反查回原始文件和行号。
3. 解析后按**全限定名**合并：`#include` 与重开的 `module` 会产生同名兄弟节点，按作用域合并后一个
   类型只产出一份描述符；同名不同定义直接报错（报错里给出两个文件名）。
4. **归属规则**：类型由声明它的那个输入的 `<stem>_types.cc` 定义；只通过 `#include` 进来、没有
   对应输入文件的类型归第一个把它拉进来的输入。于是每个 `_descriptor` 有且只有一个定义，
   `base.idl` + `main.idl` 同时列出时不会出现重复符号。
5. `typedef` 按底层类型展开（`idl_strip`），不生成别名类型。

### 9.4 生成的 C++ 类型（`docs/08-type-model.md` §3 的形状）

    namespace aos { namespace status { namespace msg {

    struct DeviceInfo
    {
        std::string model;
        int32_t cores = 0;
        float usage_percent = 0.0F;
        std::vector<float> core_usage_percent;
    };

    extern const ::astra::typesupport::TypeDescriptor DeviceInfo_descriptor;

    inline const ::astra::typesupport::TypeDescriptor* astra_idl_type_descriptor(const DeviceInfo*)
    {
        return &DeviceInfo_descriptor;
    }

    extern "C" const ::dds_topic_descriptor aos_status_msg_DeviceInfo_desc;

    inline const ::dds_topic_descriptor* astra_idl_dds_descriptor(const DeviceInfo*)
    {
        return &aos_status_msg_DeviceInfo_desc;
    }

    } } }  // namespace aos::status::msg

- 成员映射即 §3：`sequence<T>` → `std::vector<T>`、`string` / `string<n>` → `std::string`、
  `T[N]` → `std::array<T, N>`；标量带 `= 0` / `= 0.0F` / `= false` 默认值，**定长数组带 `{}`**，
  字符串与 sequence 默认构造。`{}` 是必需项而不是风格：`std::array` 自身没有默认成员初始化，
  少了它 `T value;` 的数组元素是未初始化内存，而码器会把它当数据发出去
  （`docs/design/astra_typesupport.md` §9.9 的移交项，本阶段已修）。
- `astra_idl_type_descriptor(const T*)` 是**描述符的 ADL 访问器**（与 protobuf 路径的
  `astra_msg_type_support(T*)` 同构）：放在类型自己的命名空间里，于是
  `astra::typesupport::TypeSupport<T>` 的默认构造能通过参数相关查找拿到表，不必由调用方注入
  （`docs/design/astra_typesupport.md` §9.1）。每个类型（含枚举）各一个，紧随其 `extern` 声明。
- `astra_idl_dds_descriptor(const T*)` 与 `extern "C"` 那行是**真实 DDS 类型**的那一半（§9.10）：
  `idlc -l c` 为同一个 `.idl` 生成 `dds_topic_descriptor_t`，符号名是拍平的全限定名加 `_desc`
  （`aos::status::msg::DeviceInfo` → `aos_status_msg_DeviceInfo_desc`），**由生成器算出来**，使用方从不手写。
  它是 `astra::typesupport::TypeSupport<T>::DdsDescriptor()` 的 ADL 钩子，与 `astra_idl_type_descriptor` 同构。
- 前置声明 `struct dds_topic_descriptor;` 放在**全局作用域**，访问器返回 `::dds_topic_descriptor*`：写在命名
  空间里的 elaborated-type-specifier 会给每个命名空间各造一个新的不完整类型，那样两边就不是同一个类型。
  生成头因此仍不需要 `dds/dds.h`，只做序列化的 TU 不会被拉进 DDS 头。
- 枚举没有 DDS 类型（`idlc -l c` 不为枚举生成描述符），因此只有结构体带这个钩子。
- `@optional T` → `std::optional<T>`：has 信息进 C++ 类型本身（S0 结论），同时 `is_optional` 进制表。
- 引用其它结构体/枚举用 `::aos::status::msg::X` 全限定名，并 `#include "aos/status/msg/x.hpp"`
  （就是该类型的 IDL 路径，见 `docs/08-type-model.md` §3.2），因此每个生成头
  **自成一体**（可单独编译，也满足头文件自包含检查的同一标准）。
- 枚举生成 `enum class X : int32_t`（`docs/08-type-model.md` §5：按底层 int32 编码）。
- **生成头里没有 `using TypeSupport = ...` 成员别名**。D23 之前这是**硬约束**：擦除类
  `astra::typesupport::TypeSupport` 与 IDL 码器模板同名，使用方 TU 一旦看到 class，生成头写出模板名就报
  "is not a template"（S6a 的验收项就是这么撞出来的）。**D23 把擦除类改名为 `TypeSupportHandle` 之后这条硬理由已消失**，
  两个名字可以共处一个 TU（`astra_typesupport.type_support_handle_tu` 用例钉住），所以现在只是**没必要**加：
  码器靠 ADL 钩子 `astra_idl_type_support_ops(const T*)` 取得表，`TypeSupport<T>` 由需要实例化码器的 TU 自己 include。
  生成头因此只 include `astra/idl/idl_type_descriptor.hpp`（`TypeDescriptor` / `FieldDescriptor` / `FieldKind` / `Extensibility`）
  与 `astra/idl/idl_type_support_ops.hpp`（ops 契约：纯函数指针，不依赖 astra_typesupport），仍自成一体、不拉进 DDS 头。
- 生成文件带 Waytous 许可头与 `GENERATED FILE - DO NOT EDIT`。protobuf 路径的历史输出不带许可头，
  本次**未改动**它（改它会动 6 份 protobuf golden，与本任务无关）。

### 9.5 schema 表 ABI

一个输入一份 `<stem>_types.cc`（`status.idl` → `status_types.cc`），内容是
`astra::typesupport::TypeDescriptor` / `FieldDescriptor` 的**定义**；对应的头文件里是 `extern` 声明。
字段表按 IDL 声明顺序：

    const ::astra::typesupport::FieldDescriptor aos_status_msg_DeviceInfo_fields[] = {
        {"model", 0, ::astra::typesupport::FieldKind::kString8, false, -1, nullptr, nullptr,
         ::astra::typesupport::FieldKind::kBool},
        {"core_usage_percent", 3, ::astra::typesupport::FieldKind::kSequence, false, -1, nullptr, nullptr,
         ::astra::typesupport::FieldKind::kFloat32},
        // ...
    };

| 字段 | 取值规则 |
|---|---|
| `id` | 成员带 `@id(N)` 时取 `N`；否则取**声明序号**（0 起），与 §2 原文一致（不是 XTypes 的 autoid 续号） |
| `kind` | 成员自身种类：容器为 `kSequence` / `kArray`，其余为标量 / `kString8` / `kStruct` / `kEnum` |
| `bound` | sequence 上界、array 长度；无界为 `-1`。`string<n>` 的上界**不进制表**（C++ 侧统一 `std::string`） |
| `element` | 元素或引用类型是构造类型时指向它的 `_descriptor`；标量元素`nullptr`（元素的种类由 `element_kind` 给出，见下一行） |
| `is_optional` | `@optional` |
| `next` | 本期恒 `nullptr`（`map` 的 value 槽位保留） |
| `element_kind` | `docs/08-type-model.md` §7.1 追加的第 8 槽：`kind` 为 `kSequence`/`kArray`/`kMap` 时填元素（map 为 key）的 `FieldKind`，复合元素同时由 `element` 指向其描述符；其它 `kind` 下填 `kBool` 占位 |
| `extensibility` | `@appendable` → `kAppendable`；`@final` / 未标注 → `kFinal`；`@mutable` 直接拒绝 |
| `is_enum` / `literal_*` | 枚举置 `true` 并给字面量表；结构体为 `false` + 三个空值 |
| `discriminator_kind` | 联合体判别式类型。本期不生成联合体，恒 `kBool`（§2 没有"未使用"取值） |
| `schema_hash` | S6a 追加的尾部成员（§6 允许尾部追加）：该类型的 wire identity，32 位小写十六进制，与 Python 类的 `__astra_schema_hash__`、
注册表 JSON 推出的 digest **同一个数**（§10.7）。生成表恒有值；手写表可为 `nullptr`，此时 `TypeSupportPtr` 适配层拒绝它 |

结构体成员数为 0 时 `fields = nullptr`、`field_count = 0`（C++ 没有零长数组）。
描述符与字段表都是静态存储、无运行期分配，两个 DDS 后端可以共享同一份表（§4 的"唯一共用产物"）。

### 9.6 CMake 契约

    astra_generate_idl_types(TARGET <target>
                             IDLS <a.idl> [<b.idl> ...]
                             [INCLUDE_DIRS <dir> ...]
                             [TYPE_SUPPORT_BRIDGE]
                             [INSTALL_REGISTRY PACKAGE <name>]
                             [INSTALL_HEADERS <ns-dir> ...]
                             [HEADER_COMPONENT <component>])

- 生成物落在 `<build>/<模块目录>/astra_generated_idl/<target>/`；`<stem>_types.cc` 加入目标，
  生成目录设为该目标的 `PUBLIC` include 目录。
- 每个类型的头落在**它自己 IDL 名字的路径**上（`<ns>/<snake_case>.hpp`，目录是命名空间、文件是
  rosidl 的 snake_case 写法，见 `docs/08-type-model.md` §3.2），
  所以 include 根仍是生成目录，消费者写 `#include "sensor_msgs/msg/imu.hpp"`。
  `INSTALL_HEADERS` 按**命名空间目录**安装（`install(DIRECTORY …/sensor_msgs/msg DESTINATION
  include/sensor_msgs/msg)`），只装调用方列出的那几个目录：生成目录里还有 import 闭包的别的包的
  头，按整目录安装会把同一个文件装进两个 .deb。不传该参数的目标不装任何生成头（默认行为与旧版一致）。
- 除 `<stem>_types.cc` 外，每个输入还产出一份 `<stem>_type_support.cc`（该输入的每个结构体一张
  `astra::typesupport::IdlTypeSupportOps` 表，见 `docs/design/astra_typesupport.md` §9.10）。
  它**只在 `TYPE_SUPPORT_BRIDGE` 打开时**编进目标：那是唯一实例化 XCDR1 码器的 TU，因此也把
  `astra::typesupport` 拉进该目标的依赖；纯生成/纯描述符的目标（golden、schema 表用例）不需要它。
  两个 `.cc` 都是同一条自定义命令的 `OUTPUT`，所以 Ninja 不会缺规则。
- 同一次运行还产出类型注册表 `<gen_dir>/types/`，并由本函数装进
  `<prefix>/share/astra/types/`（`COMPONENT astra_idl`）：JSON 布局、一致性规则与版本纪律见 §10。
- 必须在 `add_executable()` / `add_library()` 之后调用（同 `astra_generate_messages`）；
  两种函数可以在同一个目标上并存。
- 消费者需要能 `#include <astra/idl/idl_type_descriptor.hpp>`（安装物里带）。
- 树内用 `idl_msgs_gen` 目标；只有安装包时回退 `find_program(idl_msgs_gen)`（与 protobuf 路径同构）。
- `IDLS` 要列出该目标需要的每个 `.idl`：重复列同一批文件不会重复生成（§9.3 第 4 条）。
- **同一批 `.idl` 还会跑一次 `idlc -l c`**（§9.10）：C 代码写进 `<gen_dir>/dds/`、作为源文件编进目标，
  该目录设为 `SYSTEM PUBLIC` include 目录（测试要 `#include "status.h"` 才能拼出 C 样本）。因此目标
  还需要 Cyclone DDS 的 C 库（树内 `cyclone_dds::ddsc`；安装包场景回退 `find_package(CycloneDDS)`）
  和一个 C 编译器（函数先用 `check_language(C)` 探测，没有就 `FATAL_ERROR`，不会静默少一半产物）。
  `idlc` 取自 `cyclone_dds::idlc` 目标；安装包场景回退 `ASTRA_IDLC_EXECUTABLE` 或 `find_program(idlc)`。
  vendored 场景另外 `add_dependencies(<target> astra_cyclonedds_vendored)`：`idlc` 二进制是那条
  ExternalProject 装出来的。
- `idlc` 一次只吃一个文件，所以每个输入各一条自定义命令；它们共用同一个 `dds/` 目录，因为被 `#include`
  的那个 `.idl` 生成的 C 头会再 `#include` 兄弟头（`probe_main.h` → `probe_base.h`）。
- **限制**：两个输入同名（不同目录下的 `status.idl`）会争同一个 `dds/<stem>.c`；生成器本身也拒绝同名
  的 `<stem>_types.cc`（§9.7），两者一致。
- 生成的 C 代码是第三方输入：它不经本模块的告警开关编译，零告警口径只覆盖本模块自己的代码。

### 9.7 诊断与拒绝矩阵

所有拒绝都写 `<file>:<line>: <原因>` 到 stderr，`idl_msgs_gen` 退出码 1（用法错误 2）：

| 输入 | 行为 |
|---|---|
| `@mutable` | 拒绝（S2 未实现 EMHEADER 长度前缀编码，`docs/08-type-model.md` §5 明确"生成器遇到直接报错"） |
| `map<K,V>` | 拒绝（vendored idlc 11.0.1 没有 IDL 4.2 `map`，报错里给替代写法 `sequence<struct{K key; V value;}>`） |
| `union` | 拒绝（S1 不生成联合体） |
| `bitmask`（被成员使用时） | 拒绝 |
| `wchar` / `wstring` / `long double` | 拒绝 |
| 多维数组、`sequence<sequence<T>>` | 拒绝（schema 表表达不了嵌套容器） |
| 未解析的 `#include` | 拒绝（`cpp` 的 `file:line:col: fatal error`） |
| 语法错误 | 拒绝（idlc 自己的 `file:line:col: syntax error`） |
| 同一输入列两次 / 两个输入产生同名 `_types.cc` | 拒绝 |

支持：`@final` / `@appendable`、`@optional`、`typedef`（按底层类型展开）、枚举、嵌套结构体、
`sequence<T>`、`T[N]`、`string` / `string<n>`、全部整型/浮点/布尔/`octet`/`char`。

### 9.8 测试

| CTest | 内容 |
|---|---|
| `astra_idl.idl_golden` | 用 `spike/idl_first/status.idl` 与 `test/idl/annotated.idl` 生成，逐字节对比 `test/golden/idl/` 与 `test/golden/idl/annotated/`（后者钉住 `{}` 与 `element_kind` 槽位）；重复运行字节一致；输出顺序与退出码契约 |
| `astra_idl.idl_frontend` | `@mutable` / `map` / `union` / 语法错误 / 未解析 `#include` 各一例（断言信息含文件名与行号）；`#include` + 重开模块合并后不重复、嵌套引用正确 |
| `astra_idl.idl_fields` | 用 `astra_generate_idl_types()` 把生成的类型与 schema 表编进测试目标，断言 9 个 struct 的 `full_name`、字段数、字段名/kind/bound/order 与 IDL 一致；`element_kind` 覆盖 `sequence<float>`、`sequence<string>`、`sequence<DiskInfo>`（`kStruct` + `element` 指针）、`float[4]`（`kArray` + `kFloat32`）与枚举元素（`annotated.idl` 的 `sequence<Color>`）；并断言默认构造的结构体里定长数组成员为 0；`EveryStructCarriesTheDdsDescriptorOfItsOwnType` 断言 `astra_idl_dds_descriptor()` 返回的正是 idlc 产出的那个符号（`aos_status_msg_DeviceInfo_desc`、`probe_main_Payload_desc`、`demo_Annotated_desc`），且描述符的 `m_typename` 等于 IDL 全限定名、与 schema 表的 `full_name` 一致（§9.10） |
| `astra_idl.type_registry` | 类型注册表（§10）：`examples/idl/status.idl` 的 9 条索引与路径、`DeviceInfo` 的 8 个成员（`core_usage_percent` = `sequence` + `float32`）、`StatusSnapshot.device` 的 `struct` + `type`、`annotated.idl` 枚举的 `underlying`/`literals`，以及 JSON 与编进目标的 `TypeDescriptor` 逐成员比对 |

`test/golden/idl/` 沿用 `test/golden/.clang-format`（`DisableFormat: true`）：这些文件是生成器输出，
格式化会破坏逐字节断言。

### 9.9 限制与 S2 输入

1. **标量元素的 kind 已由 `FieldDescriptor::element_kind` 补齐**（`docs/08-type-model.md` §7.1，
   本阶段落地）：`sequence<float>` 的"元素是 float"现在只靠表就可达，标量元素仍是
   `element == nullptr`。`astra_idl.idl_fields` 固定了四类元素的取值（标量 / 字符串 / 结构体 / 枚举）。
2. **`@mutable` / `map` / `union`** 未支持（§9.7）。
3. **不生成 XTypes / TypeObject**：Cyclone 后端吃的是 `idlc -l c` 生成的 `dds_topic_descriptor_t`，
   本模块不自己算 cdr ops；两者的连接点是 §9.10（生成器给出访问器，C 代码由 CMake 函数编进目标）。
4. **不生成 DDS 键与实例状态**、**字符串上界不入库**（`docs/08-type-model.md` §6 的"不覆盖"范围）。
5. 输出顺序：类型按 IDL 声明顺序，输入按 `IDLS` 列出顺序；同一输入内跨命名空间时按命名空间排序分组。
6. **`@id` 与隐式序号可能撞号**：§9.5 的规则是"显式 `@id` 优先，其余取声明序号"（docs/08 §2 原文），
   于是 `@id(7)` 之后第 8 个成员（序号 7）会与它同号。本期按原文实现、不额外校验；若 S2 需要
   id 严格唯一，应在生成器里加一条冲突校验（属规则补充，需先改 docs/08）。

### 9.10 `idlc -l c`：同一次生成里的真实 DDS 类型

IDL 类型要**成为**一个真实 DDS 类型，只差一份 `dds_topic_descriptor_t`（含 XTypes 元数据）——
这是 `idlc -l c` 的产物，本模块不自己算 cdr ops（`docs/07-idl-first-roadmap.md` §8.4 第 3 条）。
于是同一个 `.idl` 在一次构建里走两条互不干扰的生成路径，两条都以它为准：

    x.idl ──idl_msgs_gen───►  C++ 结构体 + schema 表（XCDR1 码器的输入）
      └───idlc -l c────────►  C 结构体 + dds_topic_descriptor_t（DDS 类型的身份）

| 方面 | `idl_msgs_gen` | `idlc -l c` |
|---|---|---|
| 产物 | `<ns>/<snake_case>.hpp`（每类型）+ `<stem>_types.cc`（每输入） | `<stem>.h` / `<stem>.c`（每输入） |
| 落在哪 | `<gen_dir>/` | `<gen_dir>/dds/` |
| 谁编进目标 | `astra_generate_idl_types()` 加 `.cc` | 同函数加 `.c`（需要 C 编译器） |
| 描述符符号 | 生成器**算**出名字并声明 | 由 idlc 定义（C 符号被拍平） |

**拍平规则**：全限定名把 `::` 换成 `_`，再拼 `_desc`。

    aos::status::msg::DeviceInfo  →  aos_status_msg_DeviceInfo_desc
    probe::main::Payload          →  probe_main_Payload_desc
    demo::Annotated              →  demo_Annotated_desc

这条规则由生成器执行，**使用方从不手写符号名**：生成头里只出现访问器，符号由生成器填进去。
`astra_idl.idl_fields` 的 `EveryStructCarriesTheDdsDescriptorOfItsOwnType` 把"生成器算的名字"与"idlc
实际发出的符号"逐个比对，因此规则一旦漂移就会红。

**生成的访问器**（§9.4）：

    struct dds_topic_descriptor;                                  // 全局作用域的前置声明
    ...
    extern "C" const ::dds_topic_descriptor aos_status_msg_DeviceInfo_desc;
    inline const ::dds_topic_descriptor* astra_idl_dds_descriptor(const aos::status::msg::DeviceInfo*)
    {
        return &aos_status_msg_DeviceInfo_desc;
    }

- 与 `astra_idl_type_descriptor(const T*)` **同构、同命名空间**：ADL 从 `T` 找到它，
  `astra::typesupport::TypeSupport<T>::DdsDescriptor()` 就是它的转发（`docs/design/astra_typesupport.md`
  §9.4 之后的访问器）。
- 前置声明放全局作用域，返回类型写 `::dds_topic_descriptor`；写成命名空间内的
  `struct dds_topic_descriptor*` 会**新声明**一个同名不完整类型，两个指针就不同型、也不再是 Cyclone 的 tag。
- 生成头不 include `dds/dds.h`：只做序列化的 TU 不该被拉进 DDS 头（与 `astra/idl/idl_type_descriptor.hpp`
  的"零依赖"口径一致）。
- 没有 DDS 描述符的类型（枚举）不带这个钩子，`DdsDescriptor()` 对它们返回 `nullptr`。

**谁用它**：Cyclone 后端按"类型支持是否提供 `DdsDescriptor()`"决定走真实 DDS 类型还是信封
（`docs/design/astra_rmw_cyclonedds_cpp.md` §3.6，"类型即开关"）；Fast DDS 后端同一份 schema 表走
它自己的 `TopicDataType`，不经过这里。

**测试**：`astra_idl.idl_fields`（上表）、`astra_typesupport.idl_type_support_cyclone` 的
`ExposesTheDdsDescriptorOfTheGeneratedType`（`TypeSupport<T>::DdsDescriptor()` 与 C 符号相等、`m_typename`
等于 `TypeName()`、手写结构体返回 `nullptr`）。

## 10. 类型注册表（`docs/09-type-registry.md` 的落地）

### 10.1 一份模型，三个投影

`ros2 topic echo` 能打印任意消息，靠的是**消息包已安装**（rosidl 的 introspection typesupport）。
我们没有 rosidl，于是把同一份 `TypeModel` 再投影一份 JSON 随 `astra_idl` 安装：任何进程（含
Python 工具）只读 JSON 就能解码，**不需要链接用户的 C++ 类型**。这是"安装消息包"在 Astra 里的
等价物（`docs/09-type-registry.md` §1）。

    TypeModel ─┬─► <full::name>.hpp      C++ 成员结构体（编解码的入口）
               ├─► <stem>_types.cc       TypeDescriptor schema 表（C++ 运行期，§9.5）
               └─► types/*.json          JSON 注册表（跨语言，安装后即"消息包"）

三个投影由**同一次** `generate_idl()` 产出（`render_idl_types()` 之后紧跟
`render_type_registry()`，入参是同一个 `FrontendResult`），所以不存在第二套类型模型：
JSON 里没有 schema 表里没有的东西，也没有反过来。

### 10.2 产物与布局

    <out>/types/index.json                   type_name -> <stem>/<mangled>.json
    <out>/types/<idl-stem>/<mangled>.json    每类型一个

`<out>` 是 `idl_msgs_gen -o` 的目录（构建期即 `<gen_dir>`）。`<mangled>` 与头文件名同源
（全限定名把 `::` 换成 `_`），`<idl-stem>` 与 `idl_file` 取该类型的**归属输入**（§9.3 第 4 条：
声明它的输入，或第一个把它 `#include` 进来的输入），所以目录名永远是"定义它的那份
`<stem>_types.cc`"的 stem。`index.json` 的条目按类型名排序，因此索引与 `IDLS` 的列出顺序无关；
同输入两次运行逐字节一致（§5.2）。每次运行**替换**整个 `types/` 目录，不让上一次运行的 JSON 存活。

**注册表按"声明包"切分。** `render_type_registry()` 只投影**本次运行输入 `.idl` 自己声明**的类型
（`TypeModel::declared_in_input`：`declared_in` 落在 `FrontendResult::inputs` 里）。只靠
`#include` 拉进来的类型不写进本包注册表——它的条目由**声明它的那个包**负责。跨包引用因此靠
**合并解析**：消费方扫描已安装的各包 `types/*/index.json` 合并成一张表（`astra_rclpy.registry`），
同一类型只被一个包描述，不会出现"合并时告警并丢弃后一个"的重复条目。

**被裁的只有注册表这一层。** C++ 头、`<stem>_types.cc` 的 schema 表与 `TypeDescriptor` 仍按归属
输入生成（§9.3 第 4 条）：被 import 的类型在本包里照样有头、有描述符、照样参与编解码，跨包成员
（`Header` 里的 `Time`）编译与解码都不受影响。裁掉的是"谁在自己的 `index.json` 里列出它"。

单类型文件的键（`docs/09-type-registry.md` §3 冻结）：`schema_version`、`type_name`、
`idl_file`、`extensibility`、`fields`；枚举**额外**带 `underlying`（恒 `int32`，与生成的
`enum class X : int32_t` 及 `literal_values` 一致）与 `literals`。

成员键的顺序固定为 `name`、`id`、`kind`、[`type`]、[`element_kind`、[`type`]、`bound`]、
[`optional`]：

- `type`：`kStruct`/`kEnum`/`kUnion` 成员写引用类型的全限定名；容器元素是复合类型时，
  `type` 跟在 `element_kind` 后面（`sequence<DiskInfo>` →
  `"element_kind": "struct", "type": "aos::status::msg::DiskInfo"`）。
- `bound`：只在容器上出现，无界写 `-1`——解码器必须能区分"无界"与"可以预分配的上界"。
- `optional`：只在为 `true` 时出现（缺省等价 `false`）。
- 枚举文件也带 `"fields": []`：消费端对结构体和枚举都走同一个 `fields` 数组，用
  `underlying`/`literals` 的有无区分两者。

`kind` / `element_kind` 的取值是 `FieldKind` 的小写名，一一对应：

    kBool→bool  kInt8→int8  kUInt8→uint8  kInt16→int16  kUInt16→uint16
    kInt32→int32  kUInt32→uint32  kInt64→int64  kUInt64→uint64
    kFloat32→float32  kFloat64→float64  kChar8→char8  kString8→string
    kEnum→enum  kStruct→struct  kUnion→union  kSequence→sequence
    kArray→array  kMap→map

`extensibility` 同样取 `Extensibility` 的小写名（`final` / `appendable` / `mutable`）。
`kUnion`/`kMap` 目前只出现在映射表里：生成器拒绝 union 与 map（§9.7），因此不会出现在产物中。

### 10.3 与 `TypeDescriptor` 的一致性规则

1. **同源**：JSON 与 schema 表都从 `TypeModel` 渲染。`type_registry.cc::json_kind()` 与
   `idl_codegen.cc::field_kind_token()` 是同一张 `FieldKind` 表的两种拼写（小写 / `kXxx`）；
   新增一个 `FieldKind` 必须同时改 `docs/08-type-model.md` §2、`docs/09-type-registry.md` §3
   与这两处映射。
2. **逐槽位对齐**：

   | JSON | `TypeDescriptor` / `FieldDescriptor` |
   |---|---|
   | `type_name` | `TypeDescriptor::full_name` |
   | `extensibility` | `TypeDescriptor::extensibility` |
   | `fields[].name` / `.id` / `.kind` / `.bound` | 同名字段（`bound` 只在容器上有 JSON 键） |
   | `fields[].optional` | `is_optional`（`false` 时不写键） |
   | `fields[].element_kind` | `element_kind`（非容器的 `kBool` 占位不写键） |
   | `fields[].type` | `element->full_name`（`element == nullptr` 时无键） |
   | `underlying` / `literals` | `is_enum` / `literal_names` + `literal_values` |

3. **守卫**：`astra_idl.type_registry` 既按契约逐键断言（§10.6），也把 JSON 与**编进测试目标的**
   `TypeDescriptor` 逐成员比对（`MatchesTheCompiledSchemaTable`）。因此"只改了一处"的漂移会红：
   改 `field_kind_token()` 而不改 `json_kind()`、加字段却漏了 JSON、或改 `element_kind` 的语义。
4. **不做第二真源**：不为 JSON 再解析一次 `.idl`、不缓存另一份模型、不让 CMake 侧参与渲染；
   注册表只会随着 `.idl` 与生成器一起变。

### 10.4 版本纪律

- `schema_version` 当前为 **1**（`astra/idl/detail/type_registry.hpp` 的
  `kTypeRegistrySchemaVersion`）。
- **只允许追加**：新键、新枚举值必须对旧读端可忽略（缺省语义由 `docs/09-type-registry.md` 规定）。
- **破坏性改动**（改名、改语义、改布局）必须升版本**并保留旧读端**：同一工具链要能读上一版注册表，
  且找不到/读不懂类型时的行为只能是"该类型的消息包未安装或版本不匹配，或用 `--raw` 看字节"，
  **不得**静默打印原始字节（`docs/09-type-registry.md` §4.2、§5）。
- `kind` / `extensibility` 的字符串、`types/<stem>/<mangled>.json` 的命名与 `index.json` 的
  布局都属于冻结内容：改它们等于改版本。

### 10.5 CMake 与安装

`astra_generate_idl_types()` 在同一条自定义命令里产出注册表（与 `<stem>_types.cc` 同一次运行），
并把 `<gen_dir>/types` 的**内容**装进该包自己的目录：

    <prefix>/share/astra/types/<PACKAGE>/index.json
    <prefix>/share/astra/types/<PACKAGE>/<idl-stem>/<mangled>.json
                                              (COMPONENT 由 REGISTRY_COMPONENT 指定)

**一个消息包一个目录**：每次调用都只写自己那一个 `index.json`，安装期不再有多条规则抢同一个目标
路径的问题（`PACKAGE` 由 `INSTALL_REGISTRY` 强制要求）。`REGISTRY_COMPONENT` 决定它随哪个 `.deb`
走——消息包写自己的名字（`PACKAGE nav_msgs` + `REGISTRY_COMPONENT astra_nav_msgs` 的注册表在
`astra-nav-msgs.deb` 里），不写时默认 `astra_idl`，给 `examples` 这类不是模块的消息包。

读侧同样只需要前缀路径，不需要 CMake 变量：扫描 `<prefix>/share/astra/types/*/index.json`，按各包
索引里的相对路径取类型文件，并**合并**成一张表。这也是"注册表按声明包切分"的另一半：一个包的
索引可以只描述自己的类型，因为跨包引用由合并补齐，而不是由每个包重复描述一遍（§10.2）。

### 10.6 测试

| CTest | 内容 |
|---|---|
| `astra_idl.type_registry` | 用 `examples/idl/status.idl` 生成后：`types/index.json` 的 `schema_version = 1`、9 个类型、路径为 `status/<mangled>.json` 且文件都在；`DeviceInfo` 的 8 个成员与契约一致（`core_usage_percent` = `sequence` + `element_kind = float32` + `bound = -1`）；`StatusSnapshot.device` = `struct` + `type = aos::status::msg::DeviceInfo`，`DiskInfoList.disks` 同理；`annotated.idl` 的 `demo::Color` 带 `underlying = int32` 与 `RED`/`GREEN`/`BLUE`；`MatchesTheCompiledSchemaTable` 把 JSON 与编进目标的 `TypeDescriptor` 逐成员比对（§10.3 第 3 条）；`ListsOnlyTheTypesTheInputsDeclare` 钉住包边界（§10.2）：只列 `probe_main.idl` 时索引只有本次声明的 `probe::main::Payload`（被 `#include` 的 `probe::base::Header` 既无条目也无目录，但它的头与 schema 表照样生成），两个文件都列为输入时两个类型各出现在自己声明文件对应的目录下 |

`astra_idl.idl_golden` / `astra_idl.idl_frontend` 的输出计数与文件集合也随注册表一起更新：
一次运行写出的文件是"每类型头 + 每输入 `_types.cc` + 每输入 `_type_support.cc` + 每类型 JSON + `index.json`"。

### 10.7 schema hash：一份模型、三个投影同一个数（S6a）

`TypeDescriptor::schema_hash`（§9.5 追加的尾部成员）不是第四个模型，而是**同一个 digest 的第三次投影**：

| 投影 | 位置 | 谁写 |
|---|---|---|
| C++ | 生成表 `TypeDescriptor::schema_hash` | 生成器（`idl_codegen.cc`） |
| Python | `__astra_schema_hash__` 类属性 | 生成器（`python_codegen.cc`） |
| JSON | 没有这个键：由安装出的 `types/<stem>/<mangled>.json` **重算** | 任何消费方（sha256 + 截断） |

三者的算法只有一处（`detail::type_schema_hash()`，`src/type_registry.cc`）：

    hash = hex_lower(SHA-256(render_type_document(type, "")))[0:32]

- 被哈希的是**注册表文档本身**，但 `idl_file` 字段留空：类型声明在哪个 `.idl` 里属于构建布局，
  不能分叉 wire identity（两个项目各自 `#include` 同一份定义仍必须同数）。
- 32 位小写十六进制是 `astra_rcl` 唯一的类型不匹配防线（`docs/02-wire-protocol.md` §5）：订阅端逐字节比对
  `type_name + schema_hash`，不一致就丢样本（`astra_rcl/src/subscription.cc`）。
- 因此**不要**按 C++ 表再算一个 digest：表是投影，文档才是源。设计上两者同源，但如果哪天有人按表算，
  就会与 Python 侧分叉，跨语言链路立刻全丢字节。

**守卫（三方同数的断言）**：`astra_idl.type_registry` 的
`SchemaHashAgreesBetweenSchemaTableRegistryJsonAndPythonClass` 在一次运行里同时产出 JSON 与 Python 模块，
然后断言三者相等：(a) 编进测试目标的 `DeviceInfo_descriptor.schema_hash`、(b) 从 JSON 抹掉 `idl_file` 值
后重算的 digest、(c) Python 模块里 `class DeviceInfo` 的 `__astra_schema_hash__`。
`astra_idl.idl_fields` 另按格式断言每个生成表都带 32 位小写十六进制值、且不同类型不同值。

