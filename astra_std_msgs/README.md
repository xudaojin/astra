# astra_std_msgs

ROS 2 `std_msgs/msg` 的 Astra 对应物：30 个常用消息的 **IDL 包**，一个包一个顶层目录，
一次 `astra_generate_idl_types()` 生成 C++ 类型、schema 表、TypeSupportPtr 桥与 DDS 描述符。
详细设计（含逐字段对照表、依赖、限制）见 `docs/design/astra_std_msgs.md`。

## 1. 里面有什么

| 组 | 类型 |
|---|---|
| 标量包装 | `Bool` `Byte` `Char` `ColorRGBA` `Empty` `Float32` `Float64` `String` `Int8` `Int16` `Int32` `Int64` `UInt8` `UInt16` `UInt32` `UInt64` |
| 时间戳头 | `Header`（`stamp` 是 `astra_builtin_interfaces::msg::Time`，`frame_id` 是 string） |
| 多维数组 | `MultiArrayDimension` `MultiArrayLayout` + `ByteMultiArray` 等 10 个 `*MultiArray` |

一共 30 个类型，与 ROS 2 Jazzy 的 `std_msgs/msg` 数量一致
（`ls ROS 2 Jazzy 的 std_msgs/msg/*.idl | wc -l` = 30）。

## 2. 为什么有 10 个名字不一样

IDL 关键字**大小写不敏感**，名字等于内建类型名的 struct 直接是语法错误（`idlc` 与我们自己的
`astra_idl_gen` 用的是同一个 Cyclone 前端）。ROS 2 自己的 `Int8.idl` 过不了 idlc：

    $ idlc -l c -o /tmp/y ROS 2 Jazzy 的 std_msgs/msg/Int8.idl
    …/Int8.idl:13:12: syntax error

所以这 10 个 struct 带 `Data`/`Value` 后缀（`examples/idl/std_string.idl` 的
`String` → `String` 是先例）：

| ROS 2 | Astra | 冲突的内建类型 |
|---|---|---|
| `String` | `String` | `string` |
| `Char` | `Char` | `char` |
| `Int8` / `Int16` / `Int32` / `Int64` | `Int8` / `Int16` / `Int32` / `Int64` | `int8` / `int16` / `int32` / `int64` |
| `UInt8` / `UInt16` / `UInt32` / `UInt64` | `UInt8` / `UInt16` / `UInt32` / `UInt64` | `uint8` / `uint16` / `uint32` / `uint64` |

改名只动类型名：成员名、成员顺序、成员类型与 ROS 2 逐字段相同，所以字节布局一致
（DDS 的类型匹配按类型名，与 ROS 2 节点之间仍需一次显式转换）。

## 3. 怎么用

```cpp
#include "astra_std_msgs_msg_Header.hpp"

astra_std_msgs::msg::Header header;
header.stamp.sec = 12;
header.frame_id = "map";
```

```cmake
find_package(astra REQUIRED)
target_link_libraries(my_node PRIVATE astra::std_msgs)
```

发布/订阅走 `astra::rclcpp` 时不需要别的：生成头里的 `astra_idl_dds_descriptor()` 与
`astra_idl_type_support_ops()` 让 Cyclone 后端拿到真实 DDS 类型。

`Header` 的 `stamp` 是 `astra_builtin_interfaces::msg::Time`，跨包依赖由
`astra_generate_idl_types(... IDL_DEPENDS astra_builtin_interfaces)` 处理：生成器负责 `-I`、
生成头目录、链接与构建顺序，仓库里没有手写的跨包 include，也没有被 import 类型的副本。
`.deb` 里这条依赖同样显式声明（`Depends: astra-builtin-interfaces`），因为 ELF 里看不出它。
只装了这个包、想离线解一段字节的进程读
`<prefix>/share/astra/types/astra_std_msgs/index.json`（`docs/09-type-registry.md`）。

## 4. 构建与测试

```bash
cmake -S . -B build-msgs -G Ninja -DCMAKE_INSTALL_PREFIX=$PWD/install
ninja -C build-msgs
ctest --test-dir build-msgs -R astra_std_msgs --output-on-failure
```

`astra_std_msgs.idl_package` 断言四件事：`Header`（含 import 来的 `Time`）与
`MultiArrayLayout`（嵌套 struct + sequence）的 TypeSupport 往返逐字段相等；
idlc 描述符的 `m_typename` 等于 IDL 全限定名；注册表含全部 30 个类型
（外加闭包里的 2 个 `astra_builtin_interfaces` 类型，见设计文档 §7）。

## 5. 外部消费者

`test/external_consumer/` 是一个独立 CMake 工程，只用装好的前缀证明
`find_package(astra)` + `astra_generate_idl_types()` + `astra_std_msgs::msg::Header`
能编译能跑：

```bash
cmake -S astra_std_msgs/test/external_consumer -B /tmp/consumer \
      -DCMAKE_PREFIX_PATH=$PWD/install
cmake --build /tmp/consumer && /tmp/consumer/consumer
```

## 6. 文件

    astra_std_msgs/
    ├── idl/std_msgs.idl                  # 30 个 struct；Header import builtin_interfaces.idl
    ├── include/astra/std_msgs/package.hpp
    ├── src/package.cc
    ├── test/test_std_msgs.cc             # CTest astra_std_msgs.idl_package
    └── test/external_consumer/           # 只用安装前缀的消费方示例
