# astra_common_interfaces 模块详细设计

**参考实现**：ROS 2 Jazzy 的 `common_interfaces` 仓库（`builtin_interfaces`、`std_msgs`、
`geometry_msgs`、`sensor_msgs`、`nav_msgs`、`stereo_msgs`、`trajectory_msgs`、
`visualization_msgs`、`shape_msgs`、`diagnostic_msgs`）。形状的权威来源是 rosidl 为每个消息机器生成的
IDL（本机 `ROS 2 Jazzy 的 <pkg>/msg/*.idl`）：文件名、成员名、成员顺序、成员类型逐字段照抄，
只改 §2.2/§2.3 列出的转义。生成物（C++ 结构体、schema 表、TypeSupportPtr 桥、DDS 描述符、
类型注册表）全部来自 `astra_generate_idl_types()`（`docs/07-idl-first-roadmap.md`），本模块
没有一行手写编解码、没有一行手写类型。

## 1. 目标与非目标

### 1.1 目标

- 用**一个模块目录、十个消息包**取代原来的 `astra_std_msgs` 与 `astra_builtin_interfaces` 两个
  目录，与 ros2/common_interfaces「一个 repo 多个包」的组织方式一致：
  `astra_common_interfaces/{builtin_interfaces,std_msgs,geometry_msgs,sensor_msgs,nav_msgs,stereo_msgs,trajectory_msgs,visualization_msgs,shape_msgs,diagnostic_msgs}/msg/*.idl`。
- **IDL 类型名用 ROS 2 原名**（`std_msgs::msg::Header`、`builtin_interfaces::msg::Time`、
  `geometry_msgs::msg::Pose`、`sensor_msgs::msg::Image`、`nav_msgs::msg::Odometry`、
  `visualization_msgs::msg::Marker`），只有
  目录名与模块名带 `astra_`。于是 DDS 类型名（`dds_topic_descriptor_t::m_typename`）、
  schema、注册表条目、C++ 全限定名四处同一个名字，和 ROS 2 完全一致。
- 一共 **124 个消息**（2 / 30 / 33 / 27 / 8 / 1 / 4 / 12 / 4 / 3），每个都是**真实 DDS 类型**：`idlc -l c` 为它生成
  `dds_topic_descriptor_t`，Cyclone 后端的 typed topic 可以直接用。
- **每包一个 .deb**：`astra-builtin-interfaces`、`astra-std-msgs`、`astra-geometry-msgs`、
  `astra-sensor-msgs`、`astra-nav-msgs`、`astra-stereo-msgs`、`astra-trajectory-msgs`、
  `astra-visualization-msgs`、`astra-shape-msgs`、`astra-diagnostic-msgs`，
  每个 .deb 只装自己的库、自己的生成头、
  自己的注册表 `share/astra/types/<package>/index.json`。

### 1.2 非目标

- **不做兼容别名**：ROS 2 的 `std_msgs::msg::String` 在这里就是 `std_msgs::msg::String`，
  没有带 `astra_` 前缀的第二套类型名。旧的两个模块目录与它们的类型名整体删除，不保留 typedef 桥
  （§8 第 1 条给了唯一的例外：四个成员名）。
- **不提供 rosidl 生态的 API**（`msg__struct`、`get_message_type_support`、
  `msg/…__type_support.h`）：Astra 的对应物是 `TypeSupport<T>` 与类型注册表。
- **不装 .idl 源文件**：只装生成头与注册表（§8 限制 2）。
- **不提供 Python/CLI 常量**：`const` 声明照抄进 .idl，生成器的 C 投影会输出 `#define`，
  C++ 投影目前不生成静态成员（§8 限制 3）。

## 2. 包与消息清单

### 2.1 十个包

| 包 | .idl 目录 | 消息数 | CMake 目标 | install COMPONENT | .deb |
|---|---|---|---|---|---|
| builtin_interfaces | `builtin_interfaces/msg/` | 2 | `astra_common_interfaces__builtin_interfaces` | `astra_builtin_interfaces` | astra-builtin-interfaces |
| std_msgs | `std_msgs/msg/` | 30 | `astra_common_interfaces__std_msgs` | `astra_std_msgs` | astra-std-msgs |
| geometry_msgs | `geometry_msgs/msg/` | 33 | `astra_common_interfaces__geometry_msgs` | `astra_geometry_msgs` | astra-geometry-msgs |
| sensor_msgs | `sensor_msgs/msg/` | 27 | `astra_common_interfaces__sensor_msgs` | `astra_sensor_msgs` | astra-sensor-msgs |
| nav_msgs | `nav_msgs/msg/` | 8 | `astra_common_interfaces__nav_msgs` | `astra_nav_msgs` | astra-nav-msgs |
| stereo_msgs | `stereo_msgs/msg/` | 1 | `astra_common_interfaces__stereo_msgs` | `astra_stereo_msgs` | astra-stereo-msgs |
| trajectory_msgs | `trajectory_msgs/msg/` | 4 | `astra_common_interfaces__trajectory_msgs` | `astra_trajectory_msgs` | astra-trajectory-msgs |
| visualization_msgs | `visualization_msgs/msg/` | 12 | `astra_common_interfaces__visualization_msgs` | `astra_visualization_msgs` | astra-visualization-msgs |
| shape_msgs | `shape_msgs/msg/` | 4 | `astra_common_interfaces__shape_msgs` | `astra_shape_msgs` | astra-shape-msgs |
| diagnostic_msgs | `diagnostic_msgs/msg/` | 3 | `astra_common_interfaces__diagnostic_msgs` | `astra_diagnostic_msgs` | astra-diagnostic-msgs |

**一个消息一个 .idl 文件**，文件名与 ROS 2 的 .idl 文件名逐字一致（124 个文件 = 2 + 30 + 33 + 27
+ 8 + 1 + 4 + 12 + 4 + 3），每个文件里是：

    module <package> { module msg { <一个 struct 或一个 struct 加它的 _Constants 模块>; }; };

包内引用与跨包引用都写成 ROS 2 的 #include 形式（`#include "std_msgs/msg/Header.idl"`），
区别只是后者靠 `IDL_DEPENDS` 解析（§4）。文件头的注释块说明来源与全部差异，所以
"这个文件与 ROS 2 的差在哪"永远在文件自己身上，不靠文档记忆。

消息清单就是 `ls <package>/msg/*.idl`；成员表不再抄进文档：**成员名/顺序/类型是 ROS 2
的同名 .idl 逐字副本**，转义只发生在 §2.2/§2.3 列出的标识符上。

- `std_msgs`：Bool, Byte, ByteMultiArray, Char, ColorRGBA, Empty, Float32, Float32MultiArray,
  Float64, Float64MultiArray, Header, Int8, Int8MultiArray, Int16, Int16MultiArray, Int32,
  Int32MultiArray, Int64, Int64MultiArray, MultiArrayDimension, MultiArrayLayout, String, UInt8,
  UInt8MultiArray, UInt16, UInt16MultiArray, UInt32, UInt32MultiArray, UInt64, UInt64MultiArray
- `geometry_msgs`：Accel, AccelStamped, AccelWithCovariance, AccelWithCovarianceStamped, Inertia,
  InertiaStamped, Point, Point32, PointStamped, Polygon, PolygonInstance, PolygonInstanceStamped,
  PolygonStamped, Pose, Pose2D, PoseArray, PoseStamped, PoseWithCovariance,
  PoseWithCovarianceStamped, Quaternion, QuaternionStamped, Transform, TransformStamped, Twist,
  TwistStamped, TwistWithCovariance, TwistWithCovarianceStamped, Vector3, Vector3Stamped,
  VelocityStamped, VelocityWithCovarianceStamped, Wrench, WrenchStamped
- `sensor_msgs`：BatteryState, CameraInfo, ChannelFloat32, CompressedImage, FluidPressure,
  Illuminance, Image, Imu, JointState, Joy, JoyFeedback, JoyFeedbackArray, LaserEcho, LaserScan,
  MagneticField, MultiDOFJointState, MultiEchoLaserScan, NavSatFix, NavSatStatus, PointCloud,
  PointCloud2, PointField, Range, RegionOfInterest, RelativeHumidity, Temperature, TimeReference
- `nav_msgs`：Goals, GridCells, MapMetaData, OccupancyGrid, Odometry, Path, Trajectory,
  TrajectoryPoint
- `builtin_interfaces`：Duration, Time
- `stereo_msgs`：DisparityImage
- `trajectory_msgs`：JointTrajectory, JointTrajectoryPoint, MultiDOFJointTrajectory,
  MultiDOFJointTrajectoryPoint
- `visualization_msgs`：ImageMarker, InteractiveMarker, InteractiveMarkerControl,
  InteractiveMarkerFeedback, InteractiveMarkerInit, InteractiveMarkerPose, InteractiveMarkerUpdate,
  Marker, MarkerArray, MenuEntry, MeshFile, UVCoordinate
- `shape_msgs`：Mesh, MeshTriangle, Plane, SolidPrimitive
- `diagnostic_msgs`：DiagnosticArray, DiagnosticStatus, KeyValue

### 2.2 与 IDL 内建类型同名的 struct：用转义标识符，**不改名**

OMG IDL 的标识符**大小写不敏感**，所以 `struct String` 与内建类型 `string` 是同一个标识符，
直接写是语法错误（`idlc` 连 ROS 2 自己生成的 `Int8.idl` 都拒）。IDL 的标准做法是**转义
标识符**（前导下划线）：`idlc` 与 `idl_msgs_gen` 都接受，并且**产出的名字不含下划线**。

    struct _String { string data; };   →   struct String   /  type_name "std_msgs::msg::String"

**文件名保持 ROS 2 的名字**（`std_msgs/msg/String.idl`），转义只发生在标识符上：

| 文件 | IDL 里写 | 生成的 C++ / DDS 类型名 | 冲突的内建类型 |
|---|---|---|---|
| std_msgs/msg/String.idl | `_String` | `std_msgs::msg::String` | `string` |
| std_msgs/msg/Char.idl | `_Char` | `std_msgs::msg::Char` | `char` |
| std_msgs/msg/Int8.idl … Int64.idl | `_Int8` … `_Int64` | `std_msgs::msg::Int8` … `Int64` | `int8` … `int64` |
| std_msgs/msg/UInt8.idl … UInt64.idl | `_UInt8` … `_UInt64` | `std_msgs::msg::UInt8` … `UInt64` | `uint8` … `uint64` |

逐个实测了另外九个包：`geometry_msgs` / `sensor_msgs` / `nav_msgs` /
`builtin_interfaces` / `stereo_msgs` / `trajectory_msgs` / `visualization_msgs` /
`shape_msgs` / `diagnostic_msgs` 的 struct 名**没有一个**与 IDL 内建类型同名（`Pose`、
`Point`、`Image`、`Odometry`、`Time`、`Range`、`Goals`、`DisparityImage`、`Marker`、
`JointTrajectory`、`Mesh`、`Plane`、`KeyValue` 都不是内建类型），所以 §2.2 的转义
只发生在 `std_msgs` 的十个文件名上。踩坑的是**常量名**，两组：

| 文件 | ROS 2 常量 | 本树常量 | 冲突的内建类型 | 证据 |
|---|---|---|---|---|
| sensor_msgs/msg/PointField.idl | `INT8` … `UINT32` | `_INT8` … `_UINT32` | `int8` … `uint32` | 不转义时 `idlc` 语法错误 |
| visualization_msgs/msg/InteractiveMarkerControl.idl | `FIXED` | `_FIXED` | `fixed`（IDL 4.2 的逻辑定点类型） | `InteractiveMarkerControl.idl:35:15: syntax error`（`idlc`），转义后通过 |

转义只改 IDL 标识符：idlc 写出的 `.h` 里仍是 `#define
sensor_msgs_msg_PointField_Constants_INT8 1` 与 `#define
visualization_msgs_msg_InteractiveMarkerControl_Constants_FIXED 1`，C++ 投影本来就不产出常量
（§8 限制 3），所以没有任何类型名受影响。

### 2.3 唯一无法逐字照抄的四个成员：尾部下划线

`sensor_msgs/Illuminance.idl`（`struct Illuminance { double illuminance; }`）这类形状——
**成员名与自己的 struct 名只差大小写**——被 Cyclone 的 IDL 编译器直接拒绝
（`Declaration 'illuminance' collides with an earlier declaration of 'Illuminance'`），
而 `idl_msgs_gen` 与 `idlc` 用的是同一个前端，本树没有第二条生成路径。ROS 2 自己的
`.idl` 也是同样的报错，所以这不是本树移植时引入的问题。四个消息受影响：

| 文件 | ROS 2 成员 | 本树成员 |
|---|---|---|
| sensor_msgs/msg/Illuminance.idl | `illuminance` | `illuminance_` |
| sensor_msgs/msg/Range.idl | `range` | `range_` |
| sensor_msgs/msg/Temperature.idl | `temperature` | `temperature_` |
| nav_msgs/msg/Goals.idl | `goals` | `goals_` |

代价很小且可验证：XCDR1 线上不带成员名，**字节与 ROS 2 完全一致**（成员顺序与类型没动），
变的只有 C++ 成员名与 ROS 2 的类型哈希。四个文件各自的注释块也写着这一条。

后加的 24 个消息逐个量过：把每个 struct 的每个成员名与自己的 struct 名做**大小写不敏感**
比较，命中数为 0（`Marker` 的 `mesh_file` 对 `MeshFile`、`ImageMarker` 的 `position` 对
`position` 都不是"同名"——前者只差下划线且大小写不同，后者 struct 叫 `ImageMarker`），
所以 §2.3 的四个例外**一个都没有增加**。

### 2.4 固定长度数组：把 typedef 内联到成员上

ROS 2 用 `typedef double double__36[36];` 再 `double__36 covariance;` 表达固定数组；本树的
IDL 前端只认**写在成员声明上的**数组维度，所以写成 `double covariance[36];`——同一个成员、
同一个顺序、同一个类型（C++ 是 `std::array<double, 36>`，schema 是 `{"kind": "array",
"bound": 36}`，XCDR1 无长度前缀、紧排）。涉及 9 个消息：
`geometry_msgs` 的 AccelWithCovariance、PoseWithCovariance、TwistWithCovariance，
`sensor_msgs` 的 CameraInfo（D/K/R/P）、Imu（三个 9 元协方差）、MagneticField（`double[9]`）、
NavSatFix（`double[9]`），以及 `shape_msgs` 的 MeshTriangle（ROS 2 的 `uint32__3` →
`uint32 vertex_indices[3]`，schema `{"kind": "array", "bound": 3}`）与 Plane（ROS 2 的
`double__4` → `double coef[4]`）。

**有界序列不在此列**：ROS 2 写 `sequence<double, 3>`（`SolidPrimitive.dimensions`），本树的
前端原生支持上界，所以这个成员是逐字照抄的，schema 保留 `"bound": 3`，C++ 仍是
`std::vector<double>`（XCDR1 依旧带 4 字节长度前缀，与 ROS 2 一致）。

## 3. 命名与命名空间

IDL 的 module 逐字映射成 C++ 命名空间，所以四层名字同一个：

| 层 | `Header` 的写法 |
|---|---|
| IDL / DDS 类型名（`m_typename`、`TypeSupport<T>::TypeName()`） | `std_msgs::msg::Header` |
| C++ 类型 | `std_msgs::msg::Header`（生成头 `std_msgs/msg/header.hpp`） |
| C 符号（idlc 产出） | `std_msgs_msg_Header_desc`，在生成头里以 `extern "C"` 声明于同一命名空间内 |
| CMake 目标（树内别名 / 安装导出名） | `astra::std_msgs` |
| 类型注册表 | `<prefix>/share/astra/types/std_msgs/index.json` |
| 生成头安装位置 | `<prefix>/include/std_msgs/msg/header.hpp`（按命名空间分层，124 个，每包一个目录） |

生成头的路径是**命名空间目录 + rosidl 的 snake_case 文件名**（`docs/08-type-model.md` §3.2），例如
`builtin_interfaces/msg/time.hpp`、`geometry_msgs/msg/pose_with_covariance.hpp`（规则与理由见
`docs/08-type-model.md` §3.2）。**没有手写的 package.hpp**：以前的
`astra::std_msgs::package_name()` 只用来避免在工具里写死注册表目录名，现在目录名就是
包名（`std_msgs`），测试与工具直接用这个名字，少一层间接。

CMake 目标的形状：目录一个、包五个，所以原型是 `astra_add_module` 的规则（库 + 导出名 +
一个 install COMPONENT），但由本目录自己创建：

- 目标名 `astra_common_interfaces__<package>`（一个模块多个包，见 §5）；
- 别名 / 导出名 `astra::<package>`，树内与安装后同拼写，消费者写 `astra::std_msgs` 即可；
- install COMPONENT `astra_<package>`，即 §6 的 .deb。

## 4. 包间依赖图

    builtin_interfaces  (Time, Duration)
        ↑
    std_msgs            (Header 的 stamp) ←── diagnostic_msgs（Header 一个上游）
        ↑
    geometry_msgs       (PoseStamped 等的 header) ←── shape_msgs（Point、Polygon）
        ↑         ↑
    sensor_msgs   nav_msgs     (Image/PointCloud2 的 header；Odometry 的 pose/twist → geometry)
        ↑         ↑
        |         └── trajectory_msgs     (Header + Transform/Twist + Duration)
        └── stereo_msgs                  (Image、RegionOfInterest + Header)
            visualization_msgs           (Marker/ImageMarker：Header、ColorRGBA、Pose、Point、
                                          Vector3、Quaternion、CompressedImage、Duration)

箭头方向是"被 import"：包 X 在箭头下方时，X 的 .idl 里出现 `#include "<上游>/msg/….idl"`。
精确到成员级的上游清单（每一条都能在 .idl 的 include 行上对照）：

| 包 | 直接 import 的上游包 |
|---|---|
| builtin_interfaces | — |
| std_msgs | builtin_interfaces |
| geometry_msgs | std_msgs（传递到 builtin_interfaces） |
| sensor_msgs | std_msgs, geometry_msgs |
| nav_msgs | std_msgs, geometry_msgs |
| stereo_msgs | std_msgs, sensor_msgs |
| trajectory_msgs | std_msgs, geometry_msgs, builtin_interfaces |
| visualization_msgs | std_msgs, geometry_msgs, sensor_msgs, builtin_interfaces |
| shape_msgs | geometry_msgs（传递到 builtin_interfaces） |
| diagnostic_msgs | std_msgs（传递到 builtin_interfaces） |

`trajectory_msgs` 与 `visualization_msgs` 直接 include `builtin_interfaces/msg/Duration.idl`，
`shape_msgs` 与 `diagnostic_msgs` 不直接 include 它——它们的 `.deb` 里仍然要有
`astra-builtin-interfaces`，因为上游包的生成头依赖它（§6 的 `Depends` 表）。

- **包内依赖**（`MultiArrayLayout` ← `MultiArrayDimension`、`Pose` ← `Point`/`Quaternion`、
  `Path` ← `PoseStamped` …）：ROS 2 用 `#include "std_msgs/msg/MultiArrayLayout.idl"` 表达，
  本树照抄同一个 include 串，靠 `INCLUDE_DIRS`（模块根）解析。
- **跨包依赖**：同一套 include 串，靠 `IDL_DEPENDS` 解析。一个被依赖的目标发布三个属性，
  消费方（含传递闭包 A→B→C）读它们（`cmake/astra_generate_idl_types.cmake`）：

  | 属性 | 被谁用 | 为什么 |
  |---|---|---|
  | `ASTRA_IDL_INCLUDE_DIRS` | `idl_msgs_gen` **与** `idlc` 的 `-I` | 两个工具的预处理都要找到被 import 的 `.idl`（这里含模块根） |
  | `ASTRA_IDL_HEADER_DIRS` | 本目标 `PUBLIC`（`BUILD_INTERFACE`） | 生成的 `std_msgs/msg/header.hpp` include 生成器写出的 `builtin_interfaces/msg/time.hpp` |
  | `ASTRA_IDL_DDS_DIRS` | 本目标 `SYSTEM PRIVATE` | `idlc` 为 `std_msgs/msg/Header.idl` 写的 `.c` 里 include 的是 `"builtin_interfaces/msg/Time.h"` |

  另外 `IDL_DEPENDS` 会 `target_link_libraries(... PUBLIC <dep>)`（被 import 类型的描述符与
  ops 表在那个库里）并 `add_dependencies`（生成顺序）。仓库里既没有手写的跨包 include，
  也没有被 import 类型的副本。

## 5. 生成与安装

`CMakeLists.txt` 里十次 `astra_generate_idl_types()`（一个包一次，一个包一个 COMPONENT）：

    astra_common_interfaces_package(PACKAGE builtin_interfaces)
    astra_common_interfaces_package(PACKAGE std_msgs
        UPSTREAM astra_common_interfaces__builtin_interfaces)
    astra_common_interfaces_package(PACKAGE geometry_msgs
        UPSTREAM astra_common_interfaces__std_msgs)
    astra_common_interfaces_package(PACKAGE sensor_msgs
        UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs)
    astra_common_interfaces_package(PACKAGE nav_msgs
        UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs)
    astra_common_interfaces_package(PACKAGE stereo_msgs
        UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__sensor_msgs)
    astra_common_interfaces_package(PACKAGE trajectory_msgs
        UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs)
    astra_common_interfaces_package(PACKAGE visualization_msgs
        UPSTREAM astra_common_interfaces__std_msgs astra_common_interfaces__geometry_msgs
                 astra_common_interfaces__sensor_msgs)
    astra_common_interfaces_package(PACKAGE shape_msgs
        UPSTREAM astra_common_interfaces__geometry_msgs)
    astra_common_interfaces_package(PACKAGE diagnostic_msgs
        UPSTREAM astra_common_interfaces__std_msgs)

`UPSTREAM` 只列直接 import 的目标（builtin_interfaces 由上游的传递闭包带进来），与 §4 的表
一一对应。

每个调用展开成：

    astra_generate_idl_types(TARGET astra_common_interfaces__<package>
        IDLS <该包 msg/*.idl 全部 2/30/33/27/8/1/4/12/4/3 个>
        INCLUDE_DIRS <模块根>          # #include "std_msgs/msg/Header.idl" 的解析根
        IDL_DEPENDS <上游目标...>      # 跨包 include：-I、生成头目录、链接、构建顺序
        PACKAGE <package>              # share/astra/types/<package>/
        INSTALL_REGISTRY
        REGISTRY_COMPONENT astra_<package>
        INSTALL_HEADERS <package>/msg  # 本包自己的那一级命名空间目录
        HEADER_COMPONENT astra_<package>
        TYPE_SUPPORT_BRIDGE
        PYTHON_PACKAGE <package>       # share/astra/python/<package>/msg/__init__.py
        PYTHON_COMPONENT astra_<package>)

一次调用产出五样东西（都挂在同一个目标上）：

1. **C++ 类型 + schema 表**：每个输入 .idl 一个 `<stem>_types.cc`，每个类型一个头，路径是它的
   IDL 名字（`<package>/msg/<snake_case>.hpp`；同一目录树还会生成 import 闭包里的别的包的头，
   它们**不安装**）；
2. **TypeSupportPtr 桥**：每个输入一个 `<stem>_type_support.cc`（`TYPE_SUPPORT_BRIDGE`，
   `docs/design/astra_typesupport.md` §9.10），没有它 `type_support_of<T>()` 链接不上；
3. **DDS 描述符**：`idlc -l c` 的 `dds/<stem>.c`，`m_typename` 是 IDL 全限定名。
   `idlc` 把文件平铺写出，而它生成的 `.h` 里 `#include` 保留 .idl 的写法
   （`"builtin_interfaces/msg/Time.h"`），所以本目录在 configure 时建一棵**镜像 include 根**
   `build/…/dds_include/<package>/msg/<stem>.h`（符号链接，指向 idlc 写的文件），五个目标
   共用，生成 C 的编译因此能找到同包与上游的 `.h`；
4. **类型注册表**：`types/index.json` + 每类型一个 JSON（§6）；
5. **Python 消息包**：`python/<package>/{__init__.py,msg/__init__.py}`（§5.1），
   `--python-module __init__` 让生成物直接就是 `msg/__init__.py`。

安装（`COMPONENT astra_<package>`，即该包的 .deb）：

    <prefix>/lib/libastra_common_interfaces__<package>.so
    <prefix>/include/<package>/msg/*.hpp        # 只有本包自己的类型
    <prefix>/share/astra/types/<package>/       # 只有本包声明的类型
    <prefix>/share/astra/python/<package>/      # 只有本包声明的类型的 Python 类

生成头按**目录**安装（`INSTALL_HEADERS <package>/msg`，即在 prefix 里保留 `include/<package>/msg/`
这一级），而不是把整个生成目录装进去：那个目录里还有 import 闭包的别的包的头，整目录安装会把同一个头
装进两个 .deb。链接接口与
include 接口同样把生成目录与 vendored Cyclone 路径摘掉（`astra_parameters` 是同一做法的先例），
否则装出来的 `astraTargets.cmake` 会写上构建机的路径、并让 `find_package(astra)` 去解析一个
消费方看不到的 vendored 目标。

### 5.1 Python 接口：九个包 → 九个 Python 包

每个消息包除了 C++ 类型、注册表和生成头，还装一份 Python 投影，目录名就是 IDL 包名，装进
`share/astra/python`（`setup.sh` 唯一放进 `PYTHONPATH` 的目录，与 `astra_rclpy` 同一个根）：

    <prefix>/share/astra/python/
    ├── astra_rclpy/            astra_tools/                     # 已有
    ├── builtin_interfaces/__init__.py  msg/__init__.py          #  2 个类
    ├── std_msgs/__init__.py            msg/__init__.py          # 30 个类
    ├── geometry_msgs/…                                          # 33 个
    ├── sensor_msgs/…                                            # 27 个
    ├── nav_msgs/…                                               #  8 个
    ├── stereo_msgs/…                                            #  1 个
    ├── trajectory_msgs/…                                        #  4 个
    ├── visualization_msgs/…                                     # 12 个
    ├── shape_msgs/…                                             #  4 个
    └── diagnostic_msgs/…                                        #  3 个

```bash
source /opt/astra/setup.bash
python3 -c "from std_msgs.msg import Header; print(Header.__name__)"    # Header
```

三点与 §5 的五样产物一脉相承：

- **归属**：一个包只生成并安装自己**声明**的类型的类，因此 `share/astra/python/<package>/` 与
  `types/<package>/`、`include/<package>/msg/` 一一对应。`std_msgs` 的 `Header` 有成员
  `builtin_interfaces::msg::Time`，但 `builtin_interfaces/msg/__init__.py` 由
  `astra-builtin-interfaces` 出，不是副本。
- **跨包**：生成器把引用写成 `from builtin_interfaces.msg import Time`，只写用到的类、去重、排序
  （规则与失败情形见 `docs/design/astra_rclpy.md` §5.5）。
- **依赖**：Python 侧的 import 关系与 §5 的 `IDL_DEPENDS`、以及 `docs/05-packaging.md` §4 的
  `Depends` 是同一条链，所以装了 `astra-nav-msgs` 就能 import `geometry_msgs`，
  不需要为 Python 另加依赖条目；生成用的 `-I` 列表也与 C++ 完全共用。

## 6. 注册表与打包

十个 .deb，一个包一个：

    astra-builtin-interfaces    2 个类型   share/astra/types/builtin_interfaces/
    astra-std-msgs             30 个类型   share/astra/types/std_msgs/
    astra-geometry-msgs        33 个类型   share/astra/types/geometry_msgs/
    astra-sensor-msgs          27 个类型   share/astra/types/sensor_msgs/
    astra-nav-msgs              8 个类型   share/astra/types/nav_msgs/
    astra-stereo-msgs           1 个类型   share/astra/types/stereo_msgs/
    astra-trajectory-msgs       4 个类型   share/astra/types/trajectory_msgs/
    astra-visualization-msgs   12 个类型   share/astra/types/visualization_msgs/
    astra-shape-msgs            4 个类型   share/astra/types/shape_msgs/
    astra-diagnostic-msgs       3 个类型   share/astra/types/diagnostic_msgs/

一个目录里是十个 install COMPONENT（`astra_common_interfaces_package()` 一个包一个），
CPackDeb（`packaging/cpack.cmake`）把每个 COMPONENT 各自装进一个 .deb，包名由 COMPONENT
推出（`astra_std_msgs` → `astra-std-msgs`，`astra_visualization_msgs` →
`astra-visualization-msgs`）。**每个 .deb
只装自己的注册表**：注册表按 `PACKAGE` 目录安装
（`REGISTRY_COMPONENT`），`astra-idl` 的 .deb 里没有这些目录，十个包之间也互不覆盖。
**Python 文件走同一条规则**：`PYTHON_COMPONENT` 就是该包的 COMPONENT，所以
`astra-std-msgs.deb` 装的是 `share/astra/python/std_msgs/`，`astra-idl.deb` 里一个
`.py` 都没有（装好的前缀里可以用 `dpkg -S share/astra/python/std_msgs/msg/__init__.py` 核对）。

**包间依赖要显式声明**：`libastra_common_interfaces__sensor_msgs.so` 自己编译了 import 来的
std/geometry/builtin 类型吗？没有——但它的**生成头**要 include 上游的生成头，而头是被编译的、
不是被链接的，ELF 里看不出来（`depends` 因此不能只信 `objdump`）。
`packaging/cpack.cmake` 的 `astra_package_depends()` 表如实表达这条链：

    astra_std_msgs           → astra-builtin-interfaces
    astra_geometry_msgs      → astra-std-msgs, astra-builtin-interfaces
    astra_sensor_msgs        → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces
    astra_nav_msgs           → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces
    astra_stereo_msgs        → astra-std-msgs, astra-sensor-msgs, astra-builtin-interfaces
    astra_trajectory_msgs    → astra-std-msgs, astra-geometry-msgs, astra-builtin-interfaces
    astra_visualization_msgs → astra-std-msgs, astra-geometry-msgs, astra-sensor-msgs,
                               astra-builtin-interfaces
    astra_shape_msgs         → astra-geometry-msgs, astra-builtin-interfaces
    astra_diagnostic_msgs    → astra-std-msgs, astra-builtin-interfaces

反证（§7 最后一条）：只装 `astra-std-msgs` 不装 `astra-builtin-interfaces` 时，
`std_msgs/msg/header.hpp` 的 `#include "builtin_interfaces/msg/time.hpp"` 找不到文件，
**配置成功、编译失败**。

## 7. 测试

十个 CTest，一个包一个（`<package> 的 test/test_<package>.cc`），每个三组断言：

| CTest | 往返（含跨包嵌套） | `m_typename` | 注册表 |
|---|---|---|---|
| `astra_builtin_interfaces.idl_package` | Time 与 Duration 的 sec/nanosec（含负秒） | `builtin_interfaces::msg::Time` | 2 条，且只有本包 |
| `astra_std_msgs.idl_package` | `Header`（含 import 的 `builtin_interfaces::msg::Time`）、`MultiArrayLayout`（嵌套 struct + sequence） | `std_msgs::msg::Header` | 30 条，`builtin_interfaces::msg::` 计数 0 |
| `astra_geometry_msgs.idl_package` | `PoseWithCovariance`（嵌套 Pose/Point/Quaternion + `std::array<double,36>`）、`PoseArray`（sequence of nested） | `geometry_msgs::msg::Pose` | 33 条，上游计数 0 |
| `astra_sensor_msgs.idl_package` | `Image`（含 Header → Time，`sequence<uint8>` 像素）、`PointCloud2`（嵌套 PointField sequence） | `sensor_msgs::msg::Image` | 27 条，上游计数 0 |
| `astra_nav_msgs.idl_package` | `Odometry`（Header + PoseWithCovariance + TwistWithCovariance，逐字段相等）、`Path` | `nav_msgs::msg::Odometry` | 8 条，上游计数 0 |
| `astra_stereo_msgs.idl_package` | `DisparityImage`（Header + import 的 `sensor_msgs::msg::Image`/`RegionOfInterest` + 6 个 float） | `stereo_msgs::msg::DisparityImage` | 1 条，上游计数 0 |
| `astra_trajectory_msgs.idl_package` | `JointTrajectory`（Header + `sequence<string>` + 两点 `JointTrajectoryPoint`，逐点比 positions/velocities/accelerations/effort 与 Duration）、`MultiDOFJointTrajectoryPoint`（Transform/Twist） | `trajectory_msgs::msg::JointTrajectory` | 4 条，上游计数 0 |
| `astra_visualization_msgs.idl_package` | `Marker`（Pose + Duration + CompressedImage + `sequence<UVCoordinate>` + MeshFile）、`MarkerArray` | `visualization_msgs::msg::Marker` | 12 条，上游计数 0 |
| `astra_shape_msgs.idl_package` | `Mesh`（`sequence<MeshTriangle>` + `sequence<Point>`）、`Plane`（`std::array<double,4>`）、`SolidPrimitive`（有界序列 + Polygon） | `shape_msgs::msg::Mesh` | 4 条，上游计数 0 |
| `astra_diagnostic_msgs.idl_package` | `DiagnosticArray`（Header + 两条 DiagnosticStatus + 每条两个 KeyValue） | `diagnostic_msgs::msg::DiagnosticArray` | 3 条，上游计数 0 |

跨包"用的是一个类型而不是副本"用 `static_assert(std::is_same<decltype(...)>) 钉住`：
`Header::stamp` 是 `builtin_interfaces::msg::Time`、`Odometry::pose` 是
`geometry_msgs::msg::PoseWithCovariance`、`PoseWithCovariance::covariance` 是
`std::array<double,36>`。

注册表断言读的是**构建树里那份 index.json**（安装时原样拷贝），所以"测试里的计数"和
".deb 里的内容"不会漂移。跑法：

    ctest --test-dir build-ci -R "astra_(builtin_interfaces|std_msgs|geometry_msgs|sensor_msgs|nav_msgs|stereo_msgs|trajectory_msgs|visualization_msgs|shape_msgs|diagnostic_msgs)\.idl_package" --output-on-failure

**注意：同一时刻只跑一棵树的 ctest**——DDS 域会互相踩。

## 8. 限制与后续

1. **四个成员名带尾部下划线**（§2.3）。这是 Cyclone IDL 编译器的硬限制（ROS 2 自己的 .idl
   同样被拒），修法只有改上游编译器或改名字；线上字节不受影响。
2. **不安装 .idl**：消费者能 `#include "std_msgs/msg/header.hpp"`，但无法在自己的 .idl 里写
   ``#include "std_msgs/msg/Header.idl"` 并引用 `std_msgs::msg::Header`（那需要把这 124 个
   .idl 装到 `share/astra/idl/`）。要做的话，安装一份 `<prefix>/share/astra/idl/` 并在
   `astraConfig.cmake` 里把它加进 `INCLUDE_DIRS` 即可，生成本身不用改。
3. **`const` 只有 C 投影**：十四个 `*_Constants` 模块（BatteryState、JoyFeedback、NavSatFix、
   NavSatStatus、PointField、Range、ImageMarker、InteractiveMarkerControl、
   InteractiveMarkerFeedback、InteractiveMarkerUpdate、Marker、MenuEntry、SolidPrimitive、
   DiagnosticStatus）照抄进 .idl，idlc 会输出 `#define`，但 C++ 类型上没有
   对应的 `static constexpr` 成员——生成器的 C++ 投影还不支持常量（`astra_idl` 的能力缺口）。
   `Marker::ARROW`、`SolidPrimitive::BOX` 这类名字目前只在 C 投影（`#define`）里有，
   C++ 消费方得自己抄常量值。
4. **注册表的 `idl_file` 字段**：idlc 前端用 "在源码文本里搜索 `struct <Name>`" 定位声明，
   转义标识符（`struct _String`）搜不到，于是那 10 个类型的 `idl_file` 落到本包第一个输入
   文件上。**只影响这个说明字段**：条目、schema、路径都在本包目录内，合并后也没有重复。
5. **继续加包（`rcl_interfaces`、`actionlib_msgs`、`lifecycle_msgs` …）**：同样的配方，
   一步不多——
   1. 建目录 `<package>/msg/`，从 rosidl 生成的 .idl 逐字段抄（一个消息一个文件，
      文件名照抄）；
   2. 跑一遍 `idl_msgs_gen` + `idlc` 探名字（§2.2 的坑对新包同样存在，成员名与 struct 名
      只差大小写的形状也要探，§2.3）；
   3. `astra_common_interfaces_package(PACKAGE <package> UPSTREAM <上游目标>)` 加一行；
   4. `packaging/cpack.cmake` 的 `_astra_message_components` 加一个 COMPONENT，
      `astra_package_depends()` 与 `astra_package_description()` 各加一条；
   5. 一个 CTest（往返 + `m_typename` + 注册表计数），本节与 `docs/06-install-layout.md`
      的包清单各加一行。
6. **`actionlib` 一类 action 定义**不在 msg 目录里（`action/*.action` → 三个 .idl），
   本树只做 msg 目录；要做需要先决定 action 的生成路径，不在本模块范围内。
