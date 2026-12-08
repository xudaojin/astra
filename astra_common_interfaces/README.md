# astra_common_interfaces

ROS 2 `common_interfaces` 的 Astra 移植：**一个模块目录、十个消息包**，一共 124 个消息，
全部由 `astra_generate_idl_types()` 生成（没有一行手写编解码）。详细设计见
`docs/design/astra_common_interfaces.md`，注册表契约见 `docs/09-type-registry.md`。

## 1. 十个包

| 包 | 消息数 | .deb | 依赖（类型层面） |
|---|---|---|---|
| `builtin_interfaces` | 2 | astra-builtin-interfaces | — |
| `std_msgs` | 30 | astra-std-msgs | builtin_interfaces |
| `geometry_msgs` | 33 | astra-geometry-msgs | std_msgs, builtin_interfaces |
| `sensor_msgs` | 27 | astra-sensor-msgs | std_msgs, geometry_msgs, builtin_interfaces |
| `nav_msgs` | 8 | astra-nav-msgs | std_msgs, geometry_msgs, builtin_interfaces |
| `stereo_msgs` | 1 | astra-stereo-msgs | std_msgs, sensor_msgs, builtin_interfaces |
| `trajectory_msgs` | 4 | astra-trajectory-msgs | std_msgs, geometry_msgs, builtin_interfaces |
| `visualization_msgs` | 12 | astra-visualization-msgs | std_msgs, geometry_msgs, sensor_msgs, builtin_interfaces |
| `shape_msgs` | 4 | astra-shape-msgs | geometry_msgs, builtin_interfaces |
| `diagnostic_msgs` | 3 | astra-diagnostic-msgs | std_msgs, builtin_interfaces |

一个消息一个 .idl，文件名与 ROS 2 的 `.idl` 逐字一致（`std_msgs/msg/Header.idl`、
`nav_msgs/msg/Odometry.idl`、`visualization_msgs/msg/Marker.idl` …），成员名/顺序/类型是
ROS 2 同名文件的逐字段副本。三个例外集中在标识符上（设计文档 §2.2/§2.3）：
`std_msgs` 的十个与 IDL 内建类型同名的 struct（`struct _String` …）与
`PointField`/`InteractiveMarkerControl` 的常量（`_INT8` …、`_FIXED`）用转义标识符，
四个与自身 struct 只差大小写的成员（`Illuminance.illuminance_` 等）加尾部下划线。

## 2. 用法

```cpp
#include "std_msgs/msg/header.hpp"
#include "nav_msgs/msg/odometry.hpp"

nav_msgs::msg::Odometry odometry;
odometry.header.frame_id = "odom";     // std_msgs::msg::Header
odometry.header.stamp.sec = 1;         // builtin_interfaces::msg::Time
odometry.pose.pose.position.x = 1.0;   // geometry_msgs::msg::PoseWithCovariance
```

一条 include 就够，嵌套类型的头由同一条 include 闭包带进来：

```cpp
#include "visualization_msgs/msg/marker.hpp"   // Marker + Pose + Duration + CompressedImage + UVCoordinate + MeshFile

visualization_msgs::msg::Marker marker;
marker.header.frame_id = "map";        // std_msgs::msg::Header
marker.pose.position.x = 1.0;          // geometry_msgs::msg::Pose
marker.lifetime.sec = 5;               // builtin_interfaces::msg::Duration
marker.texture.format = "png";         // sensor_msgs::msg::CompressedImage
marker.uv_coordinates.resize(1);       // visualization_msgs::msg::UVCoordinate
```

```cmake
target_link_libraries(my_node PRIVATE astra::nav_msgs)            # 传递闭包带 std/geometry/builtin
target_link_libraries(my_node PRIVATE astra::visualization_msgs)  # 带 std/geometry/sensor/builtin
```

类型名就是 ROS 2 的名字（`std_msgs::msg::Header`、`nav_msgs::msg::Odometry`、
`visualization_msgs::msg::Marker`），
生成头是命名空间路径 + rosidl 的 snake_case 文件名（`std_msgs/msg/header.hpp`、
`nav_msgs/msg/odometry.hpp`、`visualization_msgs/msg/marker.hpp`，装在
`<prefix>/include` 下），注册表在 `<prefix>/share/astra/types/<package>/index.json`。

## 3. 构建与测试

```bash
cmake -S . -B build-ci -G Ninja -DCMAKE_INSTALL_PREFIX=/opt/astra
ninja -C build-ci
ctest --test-dir build-ci -R "astra_(builtin_interfaces|std_msgs|geometry_msgs|sensor_msgs|nav_msgs|stereo_msgs|trajectory_msgs|visualization_msgs|shape_msgs|diagnostic_msgs)\.idl_package" --output-on-failure
```

一个包一个 CTest（`astra_<package>.idl_package`）：类型数、注册表归属、`m_typename` 与
跨包嵌套类型的往返。同一时刻只跑一棵树的 ctest（DDS 域会互相踩）。

## 4. 目录

    astra_common_interfaces/
    ├── CMakeLists.txt                  # 10 个 target、10 个 install COMPONENT、10 个 CTest
    ├── builtin_interfaces/msg/*.idl     #   2
    ├── std_msgs/msg/*.idl               #  30
    ├── geometry_msgs/msg/*.idl          #  33
    ├── sensor_msgs/msg/*.idl            #  27
    ├── nav_msgs/msg/*.idl               #   8
    ├── stereo_msgs/msg/*.idl            #   1
    ├── trajectory_msgs/msg/*.idl        #   4
    ├── visualization_msgs/msg/*.idl     #  12
    ├── shape_msgs/msg/*.idl             #   4
    ├── diagnostic_msgs/msg/*.idl        #   3
    └── test/test_<package>.cc           # 一个包一个 CTest
