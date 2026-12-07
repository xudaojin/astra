# IDL-first 迁移路线（D18）

目标：消息定义与线格式统一到 **IDL**，每个消息都是真实 DDS 类型；用户 API（`class X : public astra::Node`、
`create_publisher<T>(topic, 10)`）**不变**。决策依据见 `docs/03-decisions.md` D18/D19。

## 1. 总原则

1. **一个 schema 来源**：`.idl`。`.proto` 不再是消息定义——S6-2 之后树里没有任何 protobuf（D22）。
2. **不做 fastddsgen**：不把 JVM + ANTLR 拖进构建链。共享代码由我们自己的 **IDL→C++ 生成器**产出：
   解析用 vendored Cyclone 的 idlc AST（随树构建），输出 C++ 类型 + 一份运行时 **schema 表**。
3. **两个后端吃同一份 schema 表**：Cyclone 用 `dds_topic_descriptor_t`（idlc 的 `-l c` 产物）或动态类型；
   Fast DDS 用一份**通用 `TopicDataType`**（按 schema 表做 CDR），因此两边不需要各自的生成器。
4. **API 稳定**：`create_publisher<T>` 等签名不变；变的是 `T` 的来源。

## 2. 阶段

| 阶段 | 内容 | 验收 | 回退点 |
|---|---|---|---|
| **S0 侦察**（1–2 天） | 用 vendored idlc 的 AST 解析一个真实 `.idl`；生成 C++ 类型；用 idlc 的 `-l c` 描述符建**真实 DDS 类型**，同进程 + 跨进程收发 | `dds_get_topic`/`dds_get_name` 显示**业务类型名**（不是信封）；跨进程收到全部字段 | 能随时丢弃，不动现有模块 |
| **S1 代码生成** | `astra_idl` v2：IDL→C++ 类型 + schema 表；golden 测试；`T` 的 setter/getter 与今天 protobuf 类相近 | 用 S1 生成 `StatusSnapshot` 等类型，既有用例编译通过 | protobuf 生成路径保留（两者并存） |
| **S2 类型支持** | `astra_typesupport` v2：按 schema 表做 CDR 编解码 + TypeObject/类型名；替换 protobuf TypeSupport | 与 Cyclone/Fast DDS 自带序列化**字节级一致** | 保留旧 TypeSupport 直到 S3 |
| **S3 后端切换** | rmw 去掉信封：Cyclone 走真实 topic 描述符；Fast DDS 走通用 `TopicDataType` | 跨后端双向互通（逐字段）+ `astra topic info` 直接显示业务类型 | 双栈窗口（信封可回退一个版本） |
| **S4 上层适配** | rcl/rclcpp 去掉 schema_hash 依赖（改由 XTypes/TypeObject 把关）；intra-process 直投适配新类型 | 全部 CTest 绿，含 ASAN | — |
| **S5 收口** | examples（status demo 改写为 IDL）、`astra_tools` 的 echo/info 走真实类型、文档与打包 | 出包 16 个 deb，外部消费者用新 API 构建运行 | — |

## 3. proto → IDL 映射表（迁移现有 `.proto` 用）

| protobuf | IDL | 备注 |
|---|---|---|
| `string` | `string` | UTF-8 一致 |
| `int32/64`, `uint32/64` | `long`/`long long`/`unsigned long`/... | 位宽一一对应 |
| `float`/`double` | `float`/`double` | |
| `bool` | `boolean` | |
| `repeated T` | `sequence<T>` | 无界序列；要定长用 `@bound` |
| `repeated T`（packed 数值） | `sequence<T>` | CDR 里不等价于 protobuf packed，**逐条迁移时不要假设线格式兼容** |
| 嵌套 `message` | 嵌套 `struct` | |
| `enum` | `enum` | 注意 protobuf 允许任意 int，IDL enum 需 `@bit_bound` 或加兜底值 |
| `bytes` | `sequence<octet>` | |
| `map<K,V>` | `map<K,V>`（IDL 4.2） | Cyclone 支持 `DDS_DYNAMIC_MAP`；Fast DDS 2.14 支持映射类型，需实测 |
| `oneof` | `union`（带 `@discriminator`） | 迁移时要显式给出 discriminator |
| `optional T` | `@optional T` | 语义接近，但存在性判断 API 会变 |
| 字段号 | **无对应物** | IDL 靠成员顺序 + `@id`；hashid 模式下与字段号无关。迁移后兼容性由 DDS `@appendable` 规则管 |

**结论**：`.proto` 迁移不是纯文本替换——`map`/`oneof`/`optional`/packed 语义要逐条确认，线格式确实会变（D18 已承认）。

## 4. 迁移期约定

- **并存窗口**：S1–S3 期间 protobuf 与 IDL 两套代码生成都在树里；`examples` 先只保留一套（IDL），
  protobuf 生成器只为旧的兼容用例保留，S5 删除。
- **禁止混用**：一个 topic 的类型来源在同一版本内唯一，不能一半信封一半 typed（否则类型匹配必然失败）。
- **文档先行**：每个阶段先改 `docs/design/astra_*.md` 再动代码（与既有纪律一致）。

## 5. 已知风险

| 风险 | 处置 |
|---|---|
| idlc 的 AST 是**内部 API**（vendored，我们锁版本） | 只在 `astra_idl` 内封装一层薄适配；升级 Cyclone 时该文件是唯一改动点 |
| `map`/`oneof` 在两后端行为不一致 | S2 先用 `sequence<struct>` 表达 map，验证通过再启用原生 `map` |
| 动态类型/描述符的**性能** | 高频 topic（图像/点云）用 idlc 生成的**静态描述符**；动态类型只用于工具 |
| 线格式不兼容 | 双栈窗口一个版本；发布说明明确写出 |
| XTypes 兼容规则（`@final/@appendable/@mutable`） | 默认 `@appendable`；每个消息在 IDL 里显式标注，评审时检查 |

## 6. S6：protobuf 退场（用户已确认全面切换）——**已完成（S6-1 + S6-2）**

状态：全部完成，判定记录见 `docs/03-decisions.md` **D22**。S6-1 完成参数/示例的 IDL 迁移与临时线格式，
S6-2 完成码器修复 + 基础设施删除 + 文档收口。

| 步骤 | 内容 | 验收 | 状态 |
|---|---|---|---|
| S6.1 | astra_parameters 的参数值改为自有 value 类型 | 参数用例全绿，无 protobuf 包含 | 完成（S6-1） |
| S6.2 | 删除 cmake/astra_protobuf.cmake 与 astra::protobuf 目标 | 整树 find_package(Protobuf) 只剩 vendored DDS（实际为 0） | 完成（S6-2） |
| S6.3 | 打包：BUILD_DEPENDS 删 libprotobuf-dev / protobuf-compiler；deb Depends 里 libprotobuf* 归零 | dpkg-deb -f 抽查 | 完成（S6-2） |
| S6.4 | 文档收口：docs/00–07 里"protobuf 定义消息"的表述全部改为 IDL | 全文 grep 无残留 | 完成（S6-2） |
| S6.5 | 码器修复：`decode_sequence()` 改为按下标写，`sequence<boolean>`（`std::vector<bool>`）可用 | 空/单元素/多元素往返 + 与 idlc 生成 C 代码逐字节一致 | 完成（S6-2） |

**门槛**：`grep -r "google/protobuf" --include=*.cc --include=*.hpp` 在第三方之外为空 —— 已达成（源码树为空；
只有 `build*/`、`install*/` 的历史产物里还有旧副本）。
**历史**：`.proto` / `astra_gen` / `astra_generate_messages()` / `ProtobufTypeSupport<>` / `astra::protobuf`
都已在 S6-2 从树里删除，本文其余章节保留当时的迁移推理，不再代表当前实现。

## 7. 若 S0 判否：IDL 解析器兜底方案

若 vendored idlc 的 AST 无法作为库复用（内部 API 不对外），S1 退化为自己写一个 IDL 子集解析器：

1. 覆盖我们实际需要的语法：module / struct / sequence / array / enum / union / typedef / @annotations；
2. 预计 1–2 周，产出与 idlc 一致的类型模型；生成器仍只写一份 C++ 代码 + schema 表，两个后端不受影响；
3. 风险：与 idlc 对同一 IDL 的解释可能不一致 —— 用"同一 IDL 分别经 idlc 与我们的解析器、比较字段布局"的差分测试守住。
## 8. S0 结论（已完成，2026-12-05，产物在 spike/idl_first/）

两个问题都用真实产物回答；`./spike/idl_first/run.sh` 一键复跑，结尾打印 `SPIKE RESULT: PASS`（我本人也复跑过一遍）。

### 8.1 能不能用 vendored idlc 的 AST 做代码生成 —— **能**

- staged 安装导出 `libcycloneddsidl.so` + `include/idl/*.h` + CMake 目标 `CycloneDDS::idl`；
  用 `idl_create_pstate(IDL_FLAG_EXTENDED_DATA_TYPES|ANONYMOUS_TYPES|ANNOTATIONS)` + `idl_parse_string` 即可遍历：
  struct 全限定名、成员名/顺序/类型、`sequence<T>`（含 bound）、嵌套 struct、enum、`@appendable`、`@optional`。
- **必须补的三件事**：
  1. **没有 `#include` 支持**（idlc 自己 parse 前先跑内嵌 mcpp）→ 先 `cpp -P` 展开再解析；
  2. **重开模块**（include 后几乎必然）会产生同名兄弟节点 → 遍历时按作用域合并；
  3. AST 头无 `extern "C"` 而库是 C 符号 → C++ 侧手包一层薄适配（升级 Cyclone 时这是唯一改动点）。
- **AST 给不了**：offset/size/align、CDR ops 表。因此 schema 表**不存偏移**，S2 的编码器按成员顺序**顺序算对齐**（与 protobuf 编码器同法）。
- 本版 idlc **不支持 IDL 4.2 `map`**（实测 syntax error）→ map 一律降级为 `sequence<struct Pair>`；`docs/08-type-model.md` 已按此收紧。

### 8.2 能不能从 IDL 得到真实 DDS 类型 —— **能**（同进程 + 跨进程）

```text
[same-process]  dds_get_type_name(topic) = aos::status::msg::StatusSnapshot
[same-process]  builtin DCPSTopic[spike_status].type_name = aos::status::msg::StatusSnapshot
[cross-process] received StatusSnapshot stamp_ns=1700000000000000000, every field matches
```

- 描述符自带 XTypes 元数据（`m_flagset=DDS_TOPIC_XTYPES_METADATA` + serialized TypeInformation），D18 说的"类型匹配交给 DDS"是现成的；
- 覆盖 `sequence<float>` / `sequence<string>` / `sequence<struct>` / 嵌套 struct / `long long`。

### 8.3 踩到并记录的坑

| 坑 | 处置 |
|---|---|
| Cyclone 11 的 `dds_read/dds_take` 返回 **loan**，必须 `dds_return_loan` | 用生成代码的 `<Type>_free` 去 free 会 double free / SIGSEGV（gdb 栈落在 `dds_reader_delete → heap_loan_free`）；写进 S3 后端注意事项 |
| `DCPSTopic` 需要 `ENABLE_TOPIC_DISCOVERY` | 树内已 ON（依赖 `ENABLE_TYPE_DISCOVERY`），图查询任务已依赖此前提 |
| C 符号被拍平（`aos_status_msg_*`） | 只影响 `-l c` 产物，不影响 C++ API |
| stage 无 rpath | 跑 spike 时设 `LD_LIBRARY_PATH`；正式包靠 `ldconfig`（docs/06 已记） |

### 8.4 对 S1 的输入（据此定稿）

1. AST 够用 → **S1 用它**，并把它封在 `astra_idl` 内的一个薄适配层里；
2. S1 产 **C++ 类型 + schema 表声明**（不产 CDR ops）；
3. **Cyclone 后端继续吃 idlc `-l c` 的静态描述符**（S3 阶段），自产 `m_ops` 不是本期目标；
4. Fast DDS 侧由 S2 的 schema 表驱动通用 `TopicDataType` 实现，仍不需要 fastddsgen。
### 4.1 迁移中发现的强制改名（IDL 关键字与非敏感大小写）

| protobuf 类型名 | IDL 中可行的名字 | 原因 |
|---|---|---|
| `String`（std_msgs 对应物） | `_String`（生成的类型名仍是 `String`） | IDL 标识符大小写不敏感，`struct String` 与内建 `string` 是同一标识符；用标准转义标识符（前导下划线）即可，idlc 与 astra_idl_gen 都会去掉它，所以不需要改名 |
| 字段名 `sequence` | `sequence_number` | 同一规则作用于**成员名**：`sequence` 是容器关键字（`examples/external_consumer/idl/sensor.idl` 实测报错） |
| 字段名 `namespace` | `namespace_` | 同上（列表：`string sequence struct union enum interface module attribute const long short double float boolean char octet any switch case default readonly namespace …`） |

实测：直接写 `struct String` 会在 `std_string.idl:9:8` 报 syntax error；写成 `struct _String` 后 idlc 与 astra_idl_gen 都接受，生成 `struct String` 与 type_name `astra::demo::strings::String`（`examples/idl/std_string.idl` 已按此改回）。
这是一条**必须在迁移表里写明**的规则：凡与 IDL 关键字同名的类型/字段都要改名（`string`/`sequence`/`struct`/`union`/`enum`/`interface`/`module`/`attribute`/`const`/`long`/`short`/`double`/`float`/`boolean`/`char`/`octet`/`any`/`switch`/`case`/`default`/`readonly` 等）。