# astra_builtin_interfaces 模块详细设计

**参考实现**：ROS 2 Jazzy 的 `builtin_interfaces/msg`（本机
`ROS 2 Jazzy 的 builtin_interfaces/msg/{Duration,Time}.idl` 是形状的权威来源）。
本文件是它唯一的两个类型在 Astra 里的对应物：命名空间换成 `astra_builtin_interfaces`，
成员名、成员顺序、成员类型逐字段相同。

## 1. 目标与非目标

### 1.1 目标

- 提供 `Duration` 与 `Time`：**所有带时间戳的消息**都要用的两个基础类型
  （`astra_std_msgs::msg::Header` 的 `stamp` 就是 `Time`）。
- 一个包一个顶层目录、一个注册表、一个 .deb（`share/astra/types/astra_builtin_interfaces/`）。
- 两个类型都是真实 DDS 类型：idlc 产出的描述符 `m_typename` 等于
  `astra_builtin_interfaces::msg::{Duration,Time}`。
- 形状与 ROS 2 逐字段一致，因此与 ROS 2 的对应类型**线上字节相同**（除了类型名——
  DDS 的类型匹配按类型名，所以 ROS 2 与 Astra 之间并不互通，见 §7）。

### 1.2 非目标

- 不做"时间运算"：`Duration`/`Time` 是消息，不是算术类型。`astra::clock::Duration`
  才是本栈的时钟算术类型（`docs/design/astra_clock.md` §3.2），两者互不替代、互不转换
  （转换是用户代码里的一次显式单位换算）。
- 不在这里放 `Header`：`Header` 属于 `std_msgs` 层（ROS 2 也是这么分的）。
- 不带 `rosidl_runtime_c` 之类的运行时 API：Astra 的对应物是 `TypeSupport<T>`。

## 2. 消息清单与 ROS 2 对照表

    $ ls ROS 2 Jazzy 的 builtin_interfaces/msg/*.idl | wc -l
    2

| ROS 2 `builtin_interfaces/msg` | Astra `astra_builtin_interfaces::msg` | 成员（顺序即线上顺序） |
|---|---|---|
| `Duration` | `Duration` | `int32 sec`, `uint32 nanosec` |
| `Time` | `Time` | `int32 sec`, `uint32 nanosec` |

**rename：无**。两个名字都不是 IDL 内建类型名（`duration`/`time` 不是关键字，
`Duration`/`Time` 也与 `astra_std_msgs` 那边 §2.1 的 10 个冲突名无关），所以这个包是
"只改命名空间"的干净一比一映射。

成员的语义（与 ROS 2 完全一致，抄自它的注释）：

- `sec`：整秒，覆盖 int32 全范围；
- `nanosec`：纳秒，范围 `[0, 1e9)`，**加**到 `sec` 上：
  `-1.7 s` 是 `{sec: -2, nanosec: 3e8}`，`1.7 s` 是 `{sec: 1, nanosec: 7e8}`。
  因此"纳秒"永远是正数，符号只由 `sec` 承担——这是 CDR 里 `int32` + `uint32` 的必然结果，
  不是约定。

每个 struct 带 `@appendable`（`docs/07-idl-first-roadmap.md` §5）：将来加成员（例如
ROS 2 某些版本讨论过的 `clock_type`）不会破坏已有的字节流。

## 3. 类型名与命名空间

| 层 | `Time` 的写法 |
|---|---|
| IDL / DDS 类型名（`m_typename`、`TypeSupport<T>::TypeName()`） | `astra_builtin_interfaces::msg::Time` |
| C++ 类型 | `astra_builtin_interfaces::msg::Time`（生成头 `astra_builtin_interfaces_msg_Time.hpp`） |
| C 符号（idlc） | `astra_builtin_interfaces_msg_Time_desc`，`extern "C"`，声明在生成头的同一命名空间内 |
| CMake 目标 | `astra::builtin_interfaces` |
| 类型注册表 | `<prefix>/share/astra/types/astra_builtin_interfaces/index.json` |

包自身唯一的手写符号是 `astra::builtin_interfaces::package_name()`
（`include/astra/builtin_interfaces/package.hpp`），返回注册表目录名
`"astra_builtin_interfaces"`。它所在命名空间与生成类型（`astra_builtin_interfaces::msg`）
不同，理由与 `astra_std_msgs` 相同：`…::msg` 归生成器所有（`docs/design/astra_std_msgs.md` §3）。

## 4. 依赖关系

    无。这是整棵消息树的**基础包**：

    astra_builtin_interfaces::msg::{Duration,Time}
        ↑
    astra_std_msgs::msg::Header            （Header.stamp 是 Time）
        ↑
    （将来的 geometry_msgs / sensor_msgs 都只经 std_msgs 的 Header 间接依赖它）

`idl/builtin_interfaces.idl` 自身不 `#include` 任何文件、不引用任何外部路径，所以它既可以被
`astra_generate_idl_types()` 直接生成，也可以被别的包 import：`astra_std_msgs` 在自己的
`astra_generate_idl_types()` 调用里写 `IDL_DEPENDS astra_builtin_interfaces`，本包因此发布
`ASTRA_IDL_INCLUDE_DIRS` / `ASTRA_IDL_HEADER_DIRS` / `ASTRA_IDL_DDS_DIRS` 三个目标属性
（机制见 `docs/design/astra_std_msgs.md` §4）。被 import 的类型只有这一份声明，不复制。

## 5. 生成与安装

```cmake
astra_add_module(NAME astra_builtin_interfaces
    SOURCES src/package.cc
    PUBLIC_DEPS astra::idl)

astra_generate_idl_types(TARGET astra_builtin_interfaces
    IDLS idl/builtin_interfaces.idl
    PACKAGE astra_builtin_interfaces
    INSTALL_REGISTRY
    TYPE_SUPPORT_BRIDGE)
```

产出：`astra_builtin_interfaces_msg_{Duration,Time}.hpp`、`builtin_interfaces_types.cc`
（schema 表）、`builtin_interfaces_type_support.cc`（TypeSupportPtr 桥）、`dds/builtin_interfaces.c`
（两个 `dds_topic_descriptor_t`）、`types/index.json` + `types/builtin_interfaces/*.json`。

安装（`COMPONENT astra_builtin_interfaces` → `astra-builtin-interfaces.deb`）：

    <prefix>/lib/libastra_builtin_interfaces.so
    <prefix>/include/astra/builtin_interfaces/package.hpp
    <prefix>/include/astra_builtin_interfaces_msg_Duration.hpp
    <prefix>/include/astra_builtin_interfaces_msg_Time.hpp
    <prefix>/share/astra/types/astra_builtin_interfaces/index.json

生成头显式列举（2 个），与 `astra_std_msgs` 同一规则：glob 迟早会把 import 来的类型也装进这个包。

注册表随**本包**的 .deb 安装——`astra_generate_idl_types(... REGISTRY_COMPONENT astra_builtin_interfaces)`；
不写这个参数时默认仍是 `astra_idl`（`examples` 这类非模块消息包走旧行为）。外部包 include
本包的生成头这件事由 `.deb` 依赖兜住：`astra-std-msgs.deb` 的 `Depends` 里有
`astra-builtin-interfaces`（`packaging/build_debs.py` 的 `RUNTIME_DEPENDS`）。

## 6. 测试

```bash
ctest --test-dir build-msgs -R astra_builtin_interfaces --output-on-failure
```

一个 CTest（`astra_builtin_interfaces.idl_package`，`test/test_builtin_interfaces.cc`）：

| 用例 | 断言 |
|---|---|
| `BuiltinInterfacesTime.RoundTripsTheSignedSecondsAndNanoseconds` | `{sec: -2, nanosec: 3e8}` 往返逐字段相等（负秒 + 无符号纳秒是这对类型的边界） |
| `BuiltinInterfacesDuration.RoundTripsTheSignedSecondsAndNanoseconds` | `{sec: 1, nanosec: 7e8}` 往返逐字段相等 |
| `BuiltinInterfacesTime.TheDdsDescriptorNamesTheIdlType` | 两个类型的 `DdsDescriptor()` 等于 idlc 的 C 符号，`m_typename` 分别等于 `astra_builtin_interfaces::msg::Time` / `…::Duration` |
| `BuiltinInterfacesPackage.TheRegistryListsBothTypes` | 构建树里的 `types/index.json`（安装时原样拷贝）恰好 2 个 `astra_builtin_interfaces::msg::*` 且名字正确 |
| `BuiltinInterfacesPackage.ThePackageNameIsTheRegistryDirectoryName` | `package_name()` 是注册表目录名 |

这个包里注册表计数是**严格等于 2**：注册表按"声明包"切分（`docs/09-type-registry.md` §4 第 4 条），
而本包声明了这两个类型，且不 import 任何包，所以"闭包"与"本包"在这里重合。本包也是
`astra_std_msgs` 的 `Header` 需要的那个注册表：只装 `astra-std-msgs` 时 `stamp` 的 schema 无人描述，
合并两个包后才完整（对比 `astra_std_msgs` §7 限制 1）。

## 7. 限制

1. **与 ROS 2 不互通**：DDS 的类型匹配按**类型名**（+ XTypes 可赋值性），
   `astra_builtin_interfaces::msg::Time` 与 `builtin_interfaces::msg::Time` 是两个类型。
   形状一致只保证"字节布局一致"，不保证"能对话"；要互通得有一个转换节点。
2. **不装 .idl**：消费者能 include 生成头，但不能在自己的 .idl 里引用
   `astra_builtin_interfaces::msg::Time`——本包的 `.idl` 没有装到前缀里。树内的包没这个问题
   （`astra_std_msgs` 用 `IDL_DEPENDS astra_builtin_interfaces`，见 §4）；树外的消费方要等
   §8 的"把 .idl 也装进 `share/astra/idl/<package>/`"落地。
3. **`@appendable` 是刻意差异**：ROS 2 的生成物不写可扩展性注解，本包写。两者在 CDR 上
   都写作 PLAIN_CDR（`docs/02-wire-protocol.md`），字节一致；差异只体现在 XTypes 的可赋值性判断上。

## 8. 后续

- **`astra_std_msgs` 已经落地**：它是本包的第一个消费者（`Header.stamp`），
  跨包 import 的机制写在 `docs/design/astra_std_msgs.md` §4。
- **`geometry_msgs` / `sensor_msgs`**：不直接依赖本包，而是经 `std_msgs::msg::Header`
  间接依赖（ROS 2 的分层也一样）。新增包的完整配方见
  `docs/design/astra_std_msgs.md` §8。
- **`geometry_msgs` 之后值得考虑的事**：把消息包的 .idl 也装到
  `share/astra/idl/<package>/`，这样消费方可以在自己的 .idl 里嵌入 `Header`/`Time`，
  而不必在源码树里建链接（§7 限制 3）。
