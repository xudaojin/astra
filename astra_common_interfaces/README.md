# astra_common_interfaces

ROS 2 `common_interfaces` 的 Astra 移植：**一个模块目录、五个消息包**，一共 100 个消息，
全部由 `astra_generate_idl_types()` 生成（没有一行手写编解码）。详细设计见
`docs/design/astra_common_interfaces.md`，注册表契约见 `docs/09-type-registry.md`。

## 1. 五个包

| 包 | 消息数 | .deb | 依赖（类型层面） |
|---|---|---|---|
| `builtin_interfaces` | 2 | astra-builtin-interfaces | — |
| `std_msgs` | 30 | astra-std-msgs | builtin_interfaces |
| `geometry_msgs` | 33 | astra-geometry-msgs | std_msgs, builtin_interfaces |
| `sensor_msgs` | 27 | astra-sensor-msgs | std_msgs, geometry_msgs, builtin_interfaces |
| `nav_msgs` | 8 | astra-nav-msgs | std_msgs, geometry_msgs, builtin_interfaces |

一个消息一个 .idl，文件名与 ROS 2 的 `.idl` 逐字一致（`std_msgs/msg/Header.idl`、
`nav_msgs/msg/Odometry.idl` …），成员名/顺序/类型是 ROS 2 同名文件的逐字段副本。

## 2. 用法

```cpp
#include "std_msgs/msg/header.hpp"
#include "nav_msgs/msg/odometry.hpp"

nav_msgs::msg::Odometry odometry;
odometry.header.frame_id = "odom";     // std_msgs::msg::Header
odometry.header.stamp.sec = 1;         // builtin_interfaces::msg::Time
odometry.pose.pose.position.x = 1.0;   // geometry_msgs::msg::PoseWithCovariance
```

```cmake
target_link_libraries(my_node PRIVATE astra::nav_msgs)   # 传递闭包带 std/geometry/builtin
```

类型名就是 ROS 2 的名字（`std_msgs::msg::Header`、`nav_msgs::msg::Odometry`），
生成头是命名空间路径 + rosidl 的 snake_case 文件名（`std_msgs/msg/header.hpp`、
`nav_msgs/msg/odometry.hpp`，装在
`<prefix>/include` 下），注册表在 `<prefix>/share/astra/types/<package>/index.json`。

## 3. 构建与测试

```bash
cmake -S . -B build-ci -G Ninja -DCMAKE_INSTALL_PREFIX=/opt/astra
ninja -C build-ci
ctest --test-dir build-ci -R "astra_(builtin_interfaces|std_msgs|geometry_msgs|sensor_msgs|nav_msgs)\.idl_package" --output-on-failure
```

一个包一个 CTest（`astra_<package>.idl_package`）：类型数、注册表归属、`m_typename` 与
跨包嵌套类型的往返。同一时刻只跑一棵树的 ctest（DDS 域会互相踩）。

## 4. 目录

    astra_common_interfaces/
    ├── CMakeLists.txt              # 5 个 target、5 个 install COMPONENT、5 个 CTest
    ├── builtin_interfaces/msg/*.idl
    ├── std_msgs/msg/*.idl
    ├── geometry_msgs/msg/*.idl
    ├── sensor_msgs/msg/*.idl
    ├── nav_msgs/msg/*.idl
    └── test/test_<package>.cc      # 一个包一个 CTest
