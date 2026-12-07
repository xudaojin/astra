# astra_std_msgs 模块详细设计

**参考实现**：ROS 2 Jazzy 的 `std_msgs/msg` 包。形状的权威来源是 rosidl 为每个消息机器生成的
IDL（本机 `ROS 2 Jazzy 的 std_msgs/msg/*.idl`）：成员名、成员顺序、成员类型逐字段照抄，
只改命名空间与 §2.1 列出的 10 个 struct 名。生成物（C++ 结构体、schema 表、DDS 描述符、
类型注册表）与其它消息包一样，全部来自 `astra_generate_idl_types()`
（`docs/07-idl-first-roadmap.md`），本包没有一行手写编解码。

## 1. 目标与非目标

### 1.1 目标

- 给 Astra 提供"像 ROS 2 那样拿来就能用"的常用消息：标量包装、`Header`、
  `MultiArrayLayout` 与 10 个 `*MultiArray`，一共 30 个类型（§2.2）。
- 每个类型都是**真实 DDS 类型**：`idlc -l c` 为它生成 `dds_topic_descriptor_t`，
  `m_typename` 等于 IDL 全限定名（`astra_std_msgs::msg::Header`），因此 Cyclone 后端的
  typed topic 可以直接使用它（`docs/design/astra_rmw_cyclonedds_cpp.md`）。
- 一个包一个顶层目录、一个类型注册表、一个 .deb：`astra_std_msgs/` 与
  `share/astra/types/astra_std_msgs/`（`docs/09-type-registry.md` §2）。

### 1.2 非目标

- **不做兼容别名**：ROS 2 的 `std_msgs::msg::String` 在本包里就是
  `astra_std_msgs::msg::String`，没有同名 `typedef`。IDL 层不可能表达同名类型（§2.1），
  而 C++ 层加别名只会让"DDS 类型名是什么"这个问题有两个答案。
- **不提供 `rosidl` 生态的 API**（`msg__struct`、`get_message_type_support`、
  `msg/…__type_support.h` 等）：Astra 的对应物是 `TypeSupport<T>` 与类型注册表。
- **不装 IDL 源文件**（只装生成的头文件与注册表）：目前消费者无法在"自己的 .idl 里
  嵌入一个 Header"（§7 限制 4）。

## 2. 消息清单与 ROS 2 对照表

ROS 2 Jazzy 的 `std_msgs/msg` 一共 **30** 个消息（`ls ROS 2 Jazzy 的 std_msgs/msg/*.idl | wc -l` = 30）。
任务书正文里写"31 个"，但它列出的名字正好也是 30 个；本包以文件系统里的实测为准，数量断言写在
CTest 里（§6）。

### 2.1 与内建类型同名的 10 个 struct：用 IDL 的标识符转义，**不改名**

OMG IDL 的标识符**大小写不敏感**，所以 `struct String` 与内建类型 `string` 是同一个标识符，
直接写会语法错误（实测 `idlc` 连 ROS 2 自己生成的 `Int8.idl` 都拒：`Int8.idl:13:12: syntax error`；
rosidl 用的是它自己的词法分析器，所以 ROS 2 能反着来）。

IDL 对此有**标准做法**：标识符加前导下划线表示"这就是我想要的名字"，即**转义标识符**。
实测 `idlc` 与 `astra_idl_gen` 都接受，并且**产出的名字不含下划线**：

    struct _String { string data; };   →   struct String   /  type_name "astra_std_msgs::msg::String"

因此本包的 10 个 struct 写成 `_String`、`_Char`、`_Int8` … `_UInt64`，而**对外名字与 ROS 2 完全一致**：

| IDL 里写 | 生成的 C++ / DDS 类型名 | 冲突的内建类型 |
|---|---|---|
| `_String` | `astra_std_msgs::msg::String` | `string` |
| `_Char` | `astra_std_msgs::msg::Char` | `char` |
| `_Int8` … `_Int64` | `astra_std_msgs::msg::Int8` … `Int64` | `int8` … `int64` |
| `_UInt8` … `_UInt64` | `astra_std_msgs::msg::UInt8` … `UInt64` | `uint8` … `uint64` |

**没有 rename、没有 `Data`/`Value` 后缀**：成员名、成员顺序、成员类型、类型名全部与 ROS 2 逐字对应，
线上字节自然也一致。examples 里的 demo 消息也已按同一写法改成 `_String`，全树不再有因关键字冲突而改名的类型。

### 2.2 完整对照表

| ROS 2 `std_msgs/msg` | Astra `astra_std_msgs::msg` | 成员（顺序即线上顺序） |
|---|---|---|
| `Bool` | `Bool` | `boolean data` |
| `Byte` | `Byte` | `octet data` |
| `ByteMultiArray` | `ByteMultiArray` | `MultiArrayLayout layout`, `sequence<octet> data` |
| `Char` | `Char` | `uint8 data` |
| `ColorRGBA` | `ColorRGBA` | `float r`, `float g`, `float b`, `float a` |
| `Empty` | `Empty` | `uint8 structure_needs_at_least_one_member` |
| `Float32` | `Float32` | `float data` |
| `Float32MultiArray` | `Float32MultiArray` | `layout`, `sequence<float> data` |
| `Float64` | `Float64` | `double data` |
| `Float64MultiArray` | `Float64MultiArray` | `layout`, `sequence<double> data` |
| `Header` | `Header` | `builtin_interfaces::msg::Time stamp`, `string frame_id` |
| `Int8` | `Int8` | `int8 data` |
| `Int8MultiArray` | `Int8MultiArray` | `layout`, `sequence<int8> data` |
| `Int16` | `Int16` | `int16 data` |
| `Int16MultiArray` | `Int16MultiArray` | `layout`, `sequence<int16> data` |
| `Int32` | `Int32` | `int32 data` |
| `Int32MultiArray` | `Int32MultiArray` | `layout`, `sequence<int32> data` |
| `Int64` | `Int64` | `int64 data` |
| `Int64MultiArray` | `Int64MultiArray` | `layout`, `sequence<int64> data` |
| `MultiArrayDimension` | `MultiArrayDimension` | `string label`, `uint32 size`, `uint32 stride` |
| `MultiArrayLayout` | `MultiArrayLayout` | `sequence<MultiArrayDimension> dim`, `uint32 data_offset` |
| `String` | `String` | `string data` |
| `UInt8` | `UInt8` | `uint8 data` |
| `UInt8MultiArray` | `UInt8MultiArray` | `layout`, `sequence<uint8> data` |
| `UInt16` | `UInt16` | `uint16 data` |
| `UInt16MultiArray` | `UInt16MultiArray` | `layout`, `sequence<uint16> data` |
| `UInt32` | `UInt32` | `uint32 data` |
| `UInt32MultiArray` | `UInt32MultiArray` | `layout`, `sequence<uint32> data` |
| `UInt64` | `UInt64` | `uint64 data` |
| `UInt64MultiArray` | `UInt64MultiArray` | `layout`, `sequence<uint64> data` |

每个 struct 都带 `@appendable`（`docs/07-idl-first-roadmap.md` §5 的 D18 默认），
ROS 2 的生成物不写可扩展性注解，这是第二处刻意差异。

## 3. 类型名与命名空间

IDL 的 module 逐字映射成 C++ 命名空间，所以三层的名字是：

| 层 | `Header` 的写法 |
|---|---|
| IDL / DDS 类型名（`dds_topic_descriptor_t::m_typename`、`TypeSupport<T>::TypeName()`） | `astra_std_msgs::msg::Header` |
| C++ 类型 | `astra_std_msgs::msg::Header`（生成头 `astra_std_msgs_msg_Header.hpp`） |
| C 符号（idlc 产出） | `astra_std_msgs_msg_Header_desc`，在生成头里以 `extern "C"` 声明于同一命名空间内 |
| CMake 目标 | `astra::std_msgs`（`astra_add_module` 的短名，`docs/03-decisions.md` D10） |
| 类型注册表 | `<prefix>/share/astra/types/astra_std_msgs/index.json` |

包自身唯一的**手写**符号是 `astra::std_msgs::package_name()`（`include/astra/std_msgs/package.hpp`）：
它返回注册表目录名 `"astra_std_msgs"`，让"找注册表"这件事不靠在工具里写死字符串。
它在一个**不同**的命名空间（`astra::std_msgs`）里，因为 `astra_std_msgs::msg` 属于生成器。

## 4. 依赖关系

    astra_builtin_interfaces::msg::Time          ← Header 的 stamp（跨包）
        ↑ #include "builtin_interfaces.idl"
    astra_std_msgs::msg::Header
    astra_std_msgs::msg::MultiArrayLayout        ← 10 个 *MultiArray 的 layout（包内）
        ↑ 同文件内的前向声明顺序
    astra_std_msgs::msg::MultiArrayDimension

- **包内依赖**（`MultiArrayLayout` ← `MultiArrayDimension`、10 个 `*MultiArray` ←
  `MultiArrayLayout`）：ROS 2 用 `#include "std_msgs/msg/MultiArrayLayout.idl"` 表达，
  三个类型因此在同一个文件里按"被依赖者先声明"排列（`MultiArrayDimension`、
  `MultiArrayLayout` 在最前）。IDL 要求先声明后使用，ROS 2 是靠 include 图得到同一顺序。
- **跨包依赖**（`Header` ← `astra_builtin_interfaces::msg::Time`）：
  `std_msgs.idl` 首行 `#include "builtin_interfaces.idl"`，靠 `astra_generate_idl_types()`
  的 `IDL_DEPENDS astra_builtin_interfaces` 解析。一个被依赖的消息包在生成时发布三个目标属性，
  消费方（含传递闭包 A→B→C）读它们：

  | 属性 | 被谁用 | 为什么 |
  |---|---|---|
  | `ASTRA_IDL_INCLUDE_DIRS` | `astra_idl_gen` **与** `idlc` 的 `-I` | 两个工具的预处理都要找到被 import 的 `.idl` |
  | `ASTRA_IDL_HEADER_DIRS` | 本目标 `PUBLIC`（`BUILD_INTERFACE`） | 生成的 `Header.hpp` include 生成器写出的 `astra_builtin_interfaces_msg_Time.hpp` |
  | `ASTRA_IDL_DDS_DIRS` | 本目标 `SYSTEM PRIVATE` | `idlc` 为 `std_msgs.idl` 写的 `std_msgs.h` 里 include 的是裸文件名 `builtin_interfaces.h`，要能找到被依赖包的 dds 目录 |

  另外 `IDL_DEPENDS` 会 `target_link_libraries(... PUBLIC <dep>)`（被 import 类型的描述符与
  ops 表在那个库里）并 `add_dependencies`（生成顺序）。所以仓库里既没有手写的跨包 include，
  也没有被 import 类型的副本：形状只有一个来源，
  `astra_builtin_interfaces/idl/builtin_interfaces.idl`。

## 5. 生成与安装

```cmake
# astra::builtin_interfaces 不在 PUBLIC_DEPS 里：跨包依赖只声明一次（IDL_DEPENDS），
# 那个调用同时负责 -I、生成头目录、链接与构建顺序。
astra_add_module(NAME astra_std_msgs
    SOURCES src/package.cc
    PUBLIC_DEPS astra::idl)

astra_generate_idl_types(TARGET astra_std_msgs
    IDLS idl/std_msgs.idl
    IDL_DEPENDS astra_builtin_interfaces
    PACKAGE astra_std_msgs
    INSTALL_REGISTRY
    TYPE_SUPPORT_BRIDGE)
```

一次调用产出三样东西（都挂在同一个目标上）：

1. **C++ 类型 + schema 表**：`astra_std_msgs_msg_*.hpp` 30 个 + `std_msgs_types.cc`
   （同一目录还会生成 import 闭包里的 `astra_builtin_interfaces_msg_{Time,Duration}.hpp`，
   它们**不安装**——那是 `astra_builtin_interfaces` 的头文件；schema 表里也带着这两条，
   同一个闭包语义，见 §7 限制 1）；
2. **TypeSupportPtr 桥**：`std_msgs_type_support.cc`（`TYPE_SUPPORT_BRIDGE`，
   `docs/design/astra_typesupport.md` §9.10），没有它 `type_support_of<T>()` 链接不上；
3. **DDS 描述符**：`idlc -l c` 的 `dds/std_msgs.c`，`m_typename` 是 IDL 全限定名。

安装（`COMPONENT astra_std_msgs`，即 `astra-std-msgs.deb`）：

    <prefix>/lib/libastra_std_msgs.so
    <prefix>/include/astra/std_msgs/package.hpp
    <prefix>/include/astra_std_msgs_msg_*.hpp          # 30 个，平铺
    <prefix>/share/astra/types/astra_std_msgs/         # 30 个类型，随本包的 .deb 安装

生成头**显式列举**而不是 glob：归属要清楚——`astra_builtin_interfaces_msg_Time.hpp`
属于 `astra_builtin_interfaces`，由那个包安装，glob 会让同一个文件进两个 .deb。链接接口同样把
生成目录与 vendored Cyclone 路径摘掉（`astra_parameters` 是同一做法的先例），否则装出来的
`astraTargets.cmake` 会写上构建机的路径、并让 `find_package(astra)` 去解析一个消费方看不到的
vendored 目标。

注册表随**本包**的 .deb 安装：`astra_generate_idl_types(... REGISTRY_COMPONENT astra_std_msgs)`
（不写时默认 `astra_idl`，`examples` 这类不是模块的消息包仍走旧行为）。
实测（`/opt/astra` 前缀打包）：

    $ dpkg-deb -c astra-std-msgs-*.deb | grep -c share/astra/types
    31                                    # 30 个类型的 JSON + index.json
    $ dpkg-deb -c astra-std-msgs-*.deb | grep -c astra_builtin_interfaces
    0                                     # 那两个类型归 builtin 包的 .deb
    $ dpkg-deb -c astra-idl-*.deb | grep -c types/astra_std_msgs
    0

**包间依赖要显式声明**：`libastra_std_msgs.so` 自己编译了一份 import 来的 builtin 类型，
ELF 里没有 `NEEDED libastra_builtin_interfaces.so`，但 `astra_std_msgs_msg_Header.hpp` 要
include 它的生成头。所以 `packaging/build_debs.py` 的 `RUNTIME_DEPENDS` 里有
`"astra_std_msgs": ["astra-builtin-interfaces"]`——那张表的注释写明了"头文件依赖看不出 ELF"
正是它的用途。反证见 §6 最后一行。

## 6. 测试

```bash
ctest --test-dir build-msgs -R astra_std_msgs --output-on-failure
```

一个 CTest（`astra_std_msgs.idl_package`，`test/test_std_msgs.cc`），五组断言：

| 用例 | 断言 |
|---|---|
| `StdMsgsHeader.RoundTripsEveryFieldIncludingTheImportedTime` | `Header{stamp.sec=-2, stamp.nanosec=3e8, frame_id="base_link"}` 走一遍 `TypeSupport<Header>` 的 Serialize/Deserialize，三个字段逐一相等 |
| `StdMsgsMultiArrayLayout.RoundTripsItsNestedStructSequenceAndOffset` | `MultiArrayLayout`（`sequence<MultiArrayDimension>` + `data_offset`）两维往返，每个 dim 的 label/size/stride 与 offset 逐一相等 |
| `StdMsgsHeader.TheDdsDescriptorNamesTheIdlType` | `TypeSupport<T>::DdsDescriptor()` 等于 idlc 的 C 符号，且 `m_typename == "astra_std_msgs::msg::Header"` / `"…::MultiArrayLayout"`，与 `TypeName()` 一致 |
| `StdMsgsPackage.TheRegistryListsEveryMessageThisPackageDeclares` | 构建树里的 `types/index.json`（安装时原样拷贝的那份）含全部 30 个 `astra_std_msgs::msg::*`（逐个名字 + 计数 30），且 `astra_builtin_interfaces::msg::*` 计数为 **0**：import 来的两个类型归 builtin 包的注册表（§7 限制 1） |
| `StdMsgsPackage.ThePackageNameIsTheRegistryDirectoryName` | `package_name()` 是注册表目录名 |

`Header::stamp` 的类型用 `static_assert(std::is_same<…, astra_builtin_interfaces::msg::Time>` 钉住：
"import 的是那个类型，不是一份副本"是编译期就能证明的事。

**安装面的反证**（为什么 `.deb` 必须声明 `Depends: astra-builtin-interfaces`）：
`test/external_consumer/` 在"两个包都装"的前缀下编译并运行；把前缀里 `astra_builtin_interfaces`
的头文件拿掉（模拟只装 `astra-std-msgs`）后，配置仍然成功、**编译**失败：

    /tmp/prefix-no-builtin-headers/include/astra_std_msgs_msg_Header.hpp:31:10:
    fatal error: astra_builtin_interfaces_msg_Time.hpp: No such file or directory
       31 | #include "astra_builtin_interfaces_msg_Time.hpp"

把整个包（含库）拿掉时连 `find_package(astra)` 都会失败（导出的 `astra::builtin_interfaces`
指向一个不存在的 `.so`）。所以 `astra-std-msgs.deb` 的 `Depends` 里那一项不是装饰：

    $ dpkg-deb -f astra-std-msgs-*.deb Depends
    astra-builtin-interfaces, astra-rcutils, libc6, libgcc-s1, libstdc++6

## 7. 限制

1. **注册表是"本包声明的类型"，不是"本次生成的类型闭包"**：`astra_std_msgs/index.json` 有
   **30** 个条目，全部是本包输入 `.idl` 声明的类型；import 来的 `Duration`/`Time` 由
   `astra_builtin_interfaces/index.json` 描述（生成器按"声明包"切分，见
   `docs/09-type-registry.md` §4 第 4 条）。**只有注册表被裁**：`Header` 的 `stamp` 仍是那个
   import 来的类型，头与 schema 表照旧生成，编解码不变。
   代价是读侧必须**合并**各包索引：只装 `astra-std-msgs` 的工具解不出 Header 里 `stamp` 的
   schema——这正是 `Depends: astra-builtin-interfaces` 的另一半理由（另一半是生成头，见下）。
   打包后两个包都要装，合并后 30 + 2 = 32 条，且没有重复条目。
2. **不安装 .idl**：消费者能 `#include "astra_std_msgs_msg_Header.hpp"`，但无法在自己的 .idl 里
   写 `astra_std_msgs::msg::Header header;`（那需要把这个包的 .idl 装到
   `share/astra/idl/astra_std_msgs/`）。`sensor_msgs`/`geometry_msgs` 落地时应该先补这一层。
3. **`Empty` 带一个哑成员**：IDL 不允许空 struct，ROS 2 为此保留
   `structure_needs_at_least_one_member`，本包照抄，所以字节也一致。

## 8. 后续：`geometry_msgs` / `sensor_msgs` 怎么加

同样的配方，一步不多：

1. **建目录**：`astra_geometry_msgs/`（`idl/`、`include/astra/geometry_msgs/package.hpp`、
   `src/package.cc`、`test/`、`README.md`）。
2. **抄形状**：从 rosidl 生成的 `.idl` 逐字段抄成员名/顺序/类型，只把 module 换成
   `astra_geometry_msgs`，每个 struct 加 `@appendable`。
3. **先查名字冲突**：§2.1 的坑对新包同样存在。逐个候选名跑一遍生成器即可（能生成 = 不冲突）：

   ```bash
   for n in Header Pose Point Quaternion Twist Vector3; do
       printf 'module probe { module msg {\nstruct %s { long x; };\n}; };\n' "$n" > /tmp/probe_name.idl
       astra_idl_gen -o /tmp/probe_name /tmp/probe_name.idl > /dev/null 2>&1 || echo "冲突: $n"
   done
   ```
   `geometry_msgs` 的 `Pose`/`Point`/`Quaternion`/`Twist`/`Vector3` 无冲突；
   `Transform` 无冲突但 `TransformStamped` 也无冲突 —— 注意 `string`/`char`/`int8…uint64`
   族的包装类一定会踩。
4. **跨包依赖**：`geometry_msgs` 要 `astra_std_msgs::msg::Header`，做法与本包 §4 完全一样：
   `.idl` 里 `#include "std_msgs.idl"`（或按需拆的 `header.idl`），CMake 里
   `IDL_DEPENDS astra_std_msgs`。生成器负责 `-I`、生成头目录、链接与构建顺序，仓库里不写
   任何手写 include、不放任何副本。
5. **接线**：顶层 `CMakeLists.txt` 的 `ASTRA_MODULES` 放在 `astra_std_msgs` 之后、
   `examples` 之前；`packaging/build_debs.py` 的 `MODULE_DIRS`/`DESCRIPTIONS` 各加一行；
   写 `docs/design/astra_<pkg>.md`（8 节同构）与 `README.md`。
6. **一个 CTest**：往返（至少有嵌套 struct + sequence + import 的类型）、`m_typename`、
   注册表计数，三件事一个可执行文件。
