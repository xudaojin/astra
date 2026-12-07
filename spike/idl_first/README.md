# IDL-first S0 侦察 spike（D18）

用真实产物回答两个未知，并把结论、坑、S1 的输入一次写清。**本目录不动任何 astra 模块**：
不依赖 astra 的任何库，只依赖 vendored Cyclone（staged 安装）+ 它的 idlc。

## 怎么跑

```bash
# 默认用树内 stage：<repo>/build/third_party/cyclone
./spike/idl_first/run.sh

# 换一个 Cyclone 安装（需要 idlc + libddsc + libcycloneddsidl）
ASTRA_CYCLONEDDS_STAGE=/opt/cyclone ./spike/idl_first/run.sh

# 保留 build 目录（默认成功后自动删掉）
SPIKE_KEEP_BUILD=1 ./spike/idl_first/run.sh
```

脚本做的事：idlc 生成 C 类型与描述符 → cmake 构建 → 跑 Q1 的 AST 遍历 → 跑同进程收发 →
跑跨进程收发 → 校验 `dds_get_name` / `dds_get_type_name` / builtin `DCPSTopic` 的 `type_name`。
环境：Cyclone DDS V11.0.1（vendored，随树构建于 `build/third_party/cyclone`），GCC 9.5，x86_64 Linux。
（`ASTRA_CYCLONEDDS_STAGE` 是本 spike 自己的旋钮，仓库里并没有这个已导出的变量；不设就默认用树内 stage。）

## 问题 1：能不能用 vendored idlc 的 AST 做代码生成？

**能——AST 是可直接使用的库（`libcycloneddsidl.so`，导出为 `CycloneDDS::idl`），头文件随安装导出。**
我们的程序 `ast_dump.cc` 只是 `find_package(CycloneDDS)` + 链接 `CycloneDDS::idl`，就 parse 了真实 .idl 并
遍历出 struct / 成员名 / 成员类型 / 是否 sequence / 嵌套 struct / 枚举 / extensibility。

关键调用（全部来自 `idl/processor.h` 与 `idl/tree.h`，没有一行来自 idlc 生成器）：

```c
idl_create_pstate(IDL_FLAG_EXTENDED_DATA_TYPES | IDL_FLAG_ANONYMOUS_TYPES |
                   IDL_FLAG_ANNOTATIONS, NULL, &pstate);
idl_parse_string(pstate, text.c_str());      /* 只需要一段文本 */
/* 顶层定义：pstate->root 起，沿 ->next 走
   模块成员：module->definitions + idl_next()
   成员名：idl_identifier(declarator)
   类型：idl_is_sequence() / idl_is_struct() / idl_is_string() / idl_bound() / idl_type()
   注解：idl_is_extensible(node, IDL_APPENDABLE)、idl_is_optional(member) */
```

证据（`ast_dump status.idl` 的尾部与汇总）：

```
    struct aos::status::msg::StatusSnapshot [appendable]
      device : aos::status::msg::DeviceInfo (struct)
      memory : aos::status::msg::MemoryInfo (struct)
      gpu : aos::status::msg::GpuInfo (struct)
      disks : aos::status::msg::DiskInfoList (struct)
      networks : aos::status::msg::NetworkInfoList (struct)
      load : aos::status::msg::LoadInfo (struct)
      stamp_ns : long long
SUMMARY structs=9 members=48 sequence_members=4 struct_members=6 enum_members=0
```

9 个 struct / 48 个成员 / 4 个 sequence 成员 / 6 个嵌套 struct 成员，与 `status.idl` 手数一致：
成员列表、成员顺序、类型、sequence-ness、嵌套引用都能拿到，S1 的 schema 表需要的声明信息这里都有。

### AST 给不了的（S1 要自己补）

1. **布局 / 偏移**：AST 只有声明，没有 offset、size、align，也没有 CDR ops 表；schema 表的 offset 要自己按 IDL 规则算，
   或者生成 C 结构后用 `offsetof` 反推。
2. **`#include`**：解析器不认识 `#include`（`directive.c` 只处理 `#line` 与 `#pragma keylist`）；
   idlc 是 parse 之前先跑**内嵌 mcpp** 展开，再把文本喂给 `idl_parse`。我们实测：`cpp -P -x c` 先展开再
   `idl_parse_string`，多文件 IDL 就能正常遍历（`probe_main.idl` + `probe_base.idl`）。
3. **重开模块**：同一模块出现两次（include 场景几乎必然）会产生**两个同名兄弟节点**，不是一个合并节点，
   遍历时需按作用域合并，否则漏类型或重复生成。实测 `probe_main.idl` 输出两段 `module probe`。
4. **C++ 链接**：AST 头文件没有 `extern "C"` 保护（但库导出的是 C 符号），C++ 里必须手工包一层。
5. **没有错误字符串**：retcode 就是 int32（`IDL_RETCODE_*`），没有 `idl_strerror`，报错要自己映射。
6. **没有 map**：vendored idlc 11.0.1 对 `map<string, long>` 直接给 syntax error（见下文映射表）。

## 问题 2：能不能从 IDL 得到真实 DDS 类型并完成收发？

**能。** `idlc -l c status.idl` 生成 `status.h/.c`（9 个 `dds_topic_descriptor_t`），用它建
participant/topic/writer/reader，同进程与跨进程都收到全字段，并且 DDS 图里的类型就是 IDL 全限定名。

同进程（`idl_status_loopback`）：

```
[same-process] received StatusSnapshot, every field matches
[same-process] dds_get_name(topic)=spike_status
[same-process] dds_get_type_name(topic)=aos::status::msg::StatusSnapshot
[same-process] builtin DCPSTopic[spike_status].type_name=aos::status::msg::StatusSnapshot
[same-process] PASS
```

跨进程（`idl_status_sub` 与 `idl_status_pub`，两个进程、同一 domain、30 帧）：

```
[pub] 1 matched subscription(s) after 50 ms
[pub] wrote 30 samples on domain 71 topic spike_status
[pub] dds_get_name(topic)=spike_status
[pub] dds_get_type_name(topic)=aos::status::msg::StatusSnapshot
[pub] builtin DCPSTopic[spike_status].type_name=aos::status::msg::StatusSnapshot
---
[sub-early] builtin DCPSTopic[spike_status].type_name=aos::status::msg::StatusSnapshot
[sub] reading topic spike_status on domain 71
[cross-process] received StatusSnapshot stamp_ns=1700000000000000000, every field matches
[sub] dds_get_type_name(topic)=aos::status::msg::StatusSnapshot
[sub] builtin DCPSTopic[spike_status].type_name=aos::status::msg::StatusSnapshot
[cross-process] PASS
```

与 D1 的信封对比：这里 `type_name` 是 `aos::status::msg::StatusSnapshot`，不是 `astra::dds::WireMessage`；
描述符还自带 XTypes 元数据（`m_flagset = DDS_TOPIC_XTYPES_METADATA` + serialized TypeInformation/TypeMapping），
即 D18 想要的「类型匹配交给 DDS」这条路上是现成的：

```c
const dds_topic_descriptor_t aos_status_msg_StatusSnapshot_desc =
{
  .m_size = sizeof (aos_status_msg_StatusSnapshot),
  .m_flagset = DDS_TOPIC_XTYPES_METADATA,
  .m_nkeys = 0u,
  .m_typename = "aos::status::msg::StatusSnapshot",
  .m_ops = aos_status_msg_StatusSnapshot_ops,
  .type_information = { .data = TYPE_INFO_CDR_... },
  .type_mapping = { .data = TYPE_MAP_CDR_... }
};
```

## 踩到的坑

1. **sample 是 loan，不是你的内存**：Cyclone 11 的 `dds_read` / `dds_take` 返回中间件持有的 loan，必须
   `dds_return_loan(reader, samples, n)` 还回去。用生成的 `<Type>_free` 或 `dds_builtintopic_free_topic` 去 free，
   会在删实体时二次释放（实测 `double free detected in tcache 2`，gdb 栈落在 `dds_reader_delete -> heap_loan_free`）。
2. **DCPSTopic 需要 `ENABLE_TOPIC_DISCOVERY`**：默认 ON，但依赖 `ENABLE_TYPE_DISCOVERY`；树内 stage 两者都开
   （`build/third_party/cyclone-build/CMakeCache.txt`）。关掉的话 builtin 里没有这个 topic。
3. **C 侧符号名被拍平**：`aos::status::msg::DeviceInfo` 生成 `aos_status_msg_DeviceInfo`，但 DDS type_name 仍是全限定名。
4. **AST 遍历不是纯链表**：`pstate->root` 指向**第一个用户定义**（前面的 builtin 注解声明已跳过，链表头其实是
   `pstate->builtin_root`）；`idl_iterate(node, cur)` 是「取子节点」不是「取下一个」，用错会走进注解节点或直接 assert。
   正确姿势：顶层 `pstate->root + idl_next`，模块 `module->definitions + idl_next`，结构体成员 `struct->members + idl_next`。
5. **默认 extensibility 是 final**：不写 `@appendable` 也不传 `-x appendable` 会有 implicit-extensibility 警告，
   默认值也与 D18 选的 appendable 不一致，所以 `status.idl` 每个 struct 都显式标注。
6. **没有 rpath**：stage 里的 `libddsc.so` 需要 `LD_LIBRARY_PATH`（`run.sh` 已设）。

## proto → IDL：这份 `aos.status.msg` 的翻译

`status.idl` 把 `examples/proto/status.proto` + `status_snapshot.proto`（package `aos.status.msg`）逐条翻译成
`module aos { module status { module msg { ... } } }`，成员顺序 = protobuf 字段号顺序：

| protobuf | IDL | 说明 |
|---|---|---|
| `string` | `string` | 无界 UTF-8，一致 |
| `int32` / `int64` | `long` / `long long` | 32/64 位有符号 |
| `float` / `double` | `float` / `double` | 一致 |
| `bool` | `boolean` | 一致 |
| `repeated float` / `repeated string` | `sequence<float>` / `sequence<string>` | 无界 sequence |
| 嵌套 message | 嵌套 struct 引用 | 如 `StatusSnapshot.device` |
| `repeated DiskInfo` | `sequence<DiskInfo>`（包在 `DiskInfoList` 里） | 保留包装消息，迁移一一对应 |

这份 proto 里**没有** `map` / `oneof` / `optional` / packed，所以是纯机械映射；线格式仍会变（CDR vs protobuf），
D18 已认过。若以后出现：

- **`map<K,V>`**：IDL 4.2 的 `map` **vendored idlc 11.0.1 不认**（实测 syntax error），所以 S2 只能按路线图回退到
  `sequence<struct Pair { K key; V value; }>`，订阅端自己转 map；等换到支持 map 的 Cyclone 再启用原生 map。
- **`oneof`**：IDL 是 `union` + 显式 discriminator。实测 C 侧形状为 `{ Col _d; union { ... } _u; }`，
  即**用户 API 不再扁平**：取字段先看 `_d`，且 case 必须覆盖取值或给显式 default。迁移时要定 discriminator 类型，并接受 API 形态变化。
- **`optional T`**：IDL `@optional T`。实测 C 侧是**指针**（`char *nickname`、`int32_t *retries`），
  存在性 = 判空，也就是 `has_xxx()` 变成指针判空。注意 `optional string` 与必填 `string` 在 C 里都是 `char*`，
  差别只能靠 schema 表记住；S1 生成 C++ 时要把 has 信息显式带出来。
- **packed**：protobuf packed 数值在 CDR 里没有等价物，线格式必然不同，不要假设兼容。

## 对 S1 的具体输入

1. **AST 够用**：struct / 成员名 / 成员顺序 / 成员类型（含 `sequence<T>` 与 bound）/ 嵌套 struct / enum / `@appendable` /
   `@optional` 都能直接从 AST 取，够生成「C++ 类型 + schema 表」的**声明部分**。
2. **要补的第一件事是偏移与 CDR ops**：AST 不提供 offset / size / ops。schema 表的 offset 要自己按 IDL 规则算，或生成 C 结构后
   用 `offsetof` 取；Cyclone 的 `m_ops`（cdrstream ops）目前由 idlc 生成，若要自产就得复刻这套编码——这是最大不确定项。
   建议 S1 先走「AST 出 C++ 类型 + schema 表，Cyclone 后端仍用 idlc 的 `-l c` 描述符」，跑通后再决定是否自产 ops。
3. **要补的第二件事是 include 展开 + 重开模块合并**：在 astra_idl 的生成器里先跑 `cpp -P`（或 mcpp）再 `idl_parse_string`，
   并按作用域把同名模块的兄弟节点合并。
4. **AST 是内部 API**：升级 Cyclone 时 `idl/tree.h` 的字段（`idl_struct_t::members` 等）与 `pstate->root` 语义都可能变，
   路线图说的「薄适配层」是必要的；本 spike 的 `ast_dump.cc` 就是该适配层的最小样子。
5. **两个后端吃同一份 schema 表**仍成立：本次只验证 Cyclone 侧（idlc 静态描述符），Fast DDS 侧需要自己的 `TopicDataType`，
   schema 表是唯一共用产物；`status.idl` 可以直接作为 S1/S2 的第一份 golden 输入。

## 文件

| 文件 | 作用 |
|---|---|
| `status.idl` | `aos.status.msg` 的 IDL 翻译（9 struct + 1 聚合帧） |
| `ast_dump.cc` | Q1：用 vendored idlc AST 解析并遍历 IDL |
| `idl_status_loopback.c` | Q2：同进程 writer + reader |
| `idl_status_pub.c` / `idl_status_sub.c` | Q2：跨进程收发 |
| `spike_util.c/.h` | `dds_get_name` / `DDS_BUILTIN_TOPIC_DCPSTOPIC` 查询 |
| `status_sample.c/.h` | 一帧样例的填充与逐字段校验 |
| `probe_base.idl` / `probe_main.idl` | include 探针（多文件 IDL） |
| `CMakeLists.txt` / `run.sh` | 构建与一键复跑 |

不进入顶层构建：顶层 `CMakeLists.txt` 没有引用本目录，spike 也不 include 任何 `astra_*` 头。