# Astra 示例

示例只讲「怎么写节点」：每个源文件都是继承 `astra::Node` 的完整程序，写法与 ROS 2 教程一一对应。
消息类型全部来自 `examples/idl/*.idl`（IDL-first，D18）：这个目录里**只有 IDL**——
一次 `astra_generate_idl_types()` 就把字符串与状态两套类型都生成出来，没有第二种 schema 语言。

| 文件 | 说明 |
|---|---|
| `src/publisher.cc` | 继承 `astra::Node` 的发布节点：100 ms 墙钟定时器向 `chatter` 发 `astra::demo::strings::String` |
| `src/subscriber.cc` | 继承 `astra::Node` 的订阅节点：收到后打印 |
| `readme_example.cc` | 与 `astra_rclcpp/README.md` §4 那段片段逐字一致的程序 |
| `idl/std_string.idl` | `astra::demo::strings::String` —— std_msgs/String 的对应物 |
| `idl/vehicle_state.idl` | README 片段使用的消息 `astra::msg::VehicleState` |
| `idl/status.idl` | 车辆状态上报的消息集：9 个 struct + 聚合帧 `StatusSnapshot` |
| `src/status_publisher.cc` | **系统状态**发布端：1 Hz 把六路状态（设备/内存/GPU/磁盘/网络/负载）合成的一帧发出去 |
| `src/status_subscriber.cc` | **系统状态**订阅端：订阅一帧并按组打印摘要 |
| `src/imu_pub_node.cc` | **IMU** 发布端：100 Hz 定时器发 `sensor_msgs::msg::Imu`，header 用 `astra::clock::SystemClock` 打时间戳，协方差是定长 `double[9]` |
| `src/imu_sub_node.cc` | **IMU** 订阅端：打印 `frame_id`、从 `header.stamp` 算出的延迟、四元数与角速度/加速度及协方差首项 |
| `test/two_process.sh` | ctest 的两进程驱动（字符串 demo） |
| `test/imu_two_process.sh` | ctest 的两进程驱动（IMU demo，断言跨 `sensor_msgs`/`std_msgs`/`geometry_msgs` 三包的字段全部到齐） |
| `test/status_two_process.sh` | ctest 的两进程驱动（状态 demo，断言一帧里六组标记全部跨进程） |
| `external_consumer/` | 独立 CMake 工程：只用**安装后**的包生成 IDL 类型并两进程收发 |

## IDL 类型是公开成员结构体

`astra_idl` 生成的 C++ 类型就是 ROS 2 那种结构体（docs/08-type-model.md §3）：

```cpp
astra::demo::strings::String message;
message.data = "Hello, ASTRA! message #0";          // 成员赋值，不是 set_data()
ALOGI << message.data;                                              // 读成员，不是 data()

aos::status::msg::DiskInfoList disks;
disks.disks.push_back(aos::status::msg::DiskInfo{});           // sequence<T> -> std::vector<T>
aos::status::msg::DiskInfo& root = disks.disks.back();
root.device = "/dev/nvme0n1";
uplink.ip_addresses.push_back("192.168.9.40");                 // sequence<string> -> std::vector<std::string>
```

没有 setter/getter，也没有 `mutable_xxx()`/`add_xxx()`：字段就是成员，`sequence<T>` 就是 `std::vector<T>`。
这是 D18 承认的用户可见破坏性变化（docs/08 §3.1），examples 在 S5 统一改写成这个形状。

## `String` 为什么叫 `_String`（生成的类型名是 `String`）

`std_msgs/msg/String` 的对应物在 IDL 里**不能**叫 `String`：IDL 关键字大小写不敏感，`string` 是内置类型，
`struct String` 会被 idlc 直接拒绝（docs/07-idl-first-roadmap.md §4.1）。所以类型名是
`astra::demo::strings::String`，命名空间仍是 `astra::demo::strings`。

外部消费者示例踩的是同一个坑的另一个关键字：`sequence` 也是 IDL 关键字，所以
`SensorSample.sequence` 叫 `sequence_number`（见 `external_consumer/idl/sensor.idl`）。

## 构建

```bash
cmake -S . -B build -G Ninja
cmake --build build -j
```

整个 `examples/` 只有一个消息目标 `astra_example_idl_msgs`：

```cmake
astra_generate_idl_types(TARGET astra_example_idl_msgs
    IDLS idl/std_string.idl idl/vehicle_state.idl idl/status.idl
    PACKAGE astra_examples
    INSTALL_REGISTRY
    INSTALL_HEADERS astra/demo/strings astra/msg aos/status/msg
    TYPE_SUPPORT_BRIDGE)
```

- `TYPE_SUPPORT_BRIDGE`：加上那个唯一允许实例化 XCDR1 编解码器的 TU，`type_support_of<T>()` 才有
  `TypeSupportPtr`——没有它就**编不过发布端**（docs/design/astra_typesupport.md §9.10）。
- `INSTALL_REGISTRY`：类型注册表装到 `<prefix>/share/astra/types/astra_examples`，工具可以不链接生成类型
  就解码载荷（docs/09-type-registry.md §2）。
- `INSTALL_HEADERS`：按**命名空间目录**把生成头装到 prefix（`include/astra/demo/strings/`、
  `include/astra/msg/`、`include/aos/status/msg/`），和注册表一样归 astra-idl.deb。
- 生成头一个类型一个文件，**文件路径就是类型的 IDL 全限定名**（命名空间每一段是一级目录，
  文件名是类型名的 rosidl snake_case 写法）：`astra::demo::strings::String` →
  `astra/demo/strings/string.hpp`，
  所以源码里写 `#include "astra/demo/strings/string.hpp"`（include 根仍是生成目录，见
  docs/08-type-model.md）。

## 运行（两个终端，**不需要设置任何环境变量**）

```bash
# 终端 1
./build/examples/astra_example_subscriber --domain-id 7

# 终端 2
./build/examples/astra_example_publisher --domain-id 7
```

两个程序都支持 `--count N`：发/收满 N 条后自己退出（默认一直运行到 `Ctrl+C`）。
两进程自动化用例就是这么用的：

```bash
bash examples/test/two_process.sh \
    ./build/examples/astra_example_subscriber \
    ./build/examples/astra_example_publisher 7 3
```

## 预期输出（实测）

```text
--- subscriber ---
2026-12-07 15:59:12.233 [INFO] [astra_example_subscriber] Subscriber node started
2026-12-07 15:59:12.689 [INFO] [astra_example_subscriber] Received: 'Hello, ASTRA! message #1'
2026-12-07 15:59:12.789 [INFO] [astra_example_subscriber] Received: 'Hello, ASTRA! message #2'
2026-12-07 15:59:12.889 [INFO] [astra_example_subscriber] Received: 'Hello, ASTRA! message #3'
--- publisher ---
2026-12-07 15:59:12.338 [INFO] [astra_example_publisher] Publisher node started
2026-12-07 15:59:12.438 [INFO] [astra_example_publisher] Publishing: 'Hello, ASTRA! message #0'
2026-12-07 15:59:12.538 [INFO] [astra_example_publisher] Publishing: 'Hello, ASTRA! message #1'
...
two-process round trip OK (3 samples)
```

行格式是 `时间戳 [级别] [进程名] 消息`（D24）：**进程名**那一栏让两路日志一眼分得清谁是谁
（`astra_example_subscriber` / `astra_example_publisher`），不是节点名、也不是 logger 名。
发布端发 `samples + 10` 条：10 Hz 下发满 13 条时订阅端早已收够 3 条，所以订阅端从 #1 开始收是发现延迟的正常表现。

## 系统状态 demo（aos.status.msg，单 topic）

`status_publisher` 每秒把**一整帧** `StatusSnapshot` 发到单一 topic `/aos/status`，`status_subscriber`
订阅后按组打印。一帧内六组状态是同一时刻采集的，所以订阅端拿到的快照自洽（不会出现"内存是上一秒、
磁盘是这一秒"）。

```idl
// examples/idl/status.idl：聚合帧，成员顺序即旧字段号 1..7
@appendable
struct StatusSnapshot {
  DeviceInfo device;
  MemoryInfo memory;
  GpuInfo gpu;
  DiskInfoList disks;
  NetworkInfoList networks;
  LoadInfo load;
  long long stamp_ns;              // int64
};
```

| topic | 消息 | 帧内演示到的 IDL 特性 |
|---|---|---|
| `/aos/status` | `aos::status::msg::StatusSnapshot` | 嵌套 struct + `sequence<float>`（每核使用率）+ `sequence<DiskInfo>`/`sequence<NetworkInfo>` + `sequence<string>` + `long long` |

```bash
# 终端 1
./build/examples/astra_example_status_subscriber --domain-id 12

# 终端 2（--count 3 表示发 3 轮后退出；不加则一直发到 Ctrl+C）
./build/examples/astra_example_status_publisher --domain-id 12 --count 3
```

实测输出（订阅端；一帧打印成多行便于对照，缩进行属于同一帧）：

```text
2026-12-07 16:05:26.361 [INFO] [astra_example_status_subscriber] Subscriber node started: listening on /aos/status
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber] frame #1 stamp_ns=1796630727465732396 DeviceInfo: model=orin-agx cpu=Cortex-A78AE machine=HT-TEST-0001 cores=8 usage=32.5% temp=54.5C cores_reported=8
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   MemoryInfo: used=9.6 GiB of 16.0 GiB
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   GpuInfo: GA10B usage=45.0% freq=918/1300 MHz temp=48.0C
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   DiskInfo: /dev/nvme0n1 (APP) on / mounted=1 used=312.0/512.0 GiB rw=3.8/1.4 MB/s
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   DiskInfo: /dev/nvme1n1 (DATA) on /data mounted=1 used=224.0/1024.0 GiB rw=1.0/2.4 MB/s
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   NetworkInfo: eth0 up=1 speed=1000 Mbit/s rx=122.1 kB/s tx=62.5 kB/s ip=192.168.9.40,fe80::1c2d:3e4f:5a6b:7c8d
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   NetworkInfo: enp1s0 up=1 speed=2500 Mbit/s rx=2929.7 kB/s tx=48.8 kB/s ip=10.0.0.2
2026-12-07 16:05:27.616 [INFO] [astra_example_status_subscriber]   LoadInfo: 1.25 0.98 0.75
```

自动化用例 `examples.status_two_process`：先起订阅端，再让发布端发 `rounds + 2` 帧（首帧可能早于发现完成），
然后逐项断言**一帧里六组状态的标记都出现过** —— 只收到一部分会判定失败。

## 外部消费者（只用安装后的包）

`external_consumer/` 是独立 CMake 工程（超级构建不包含它）：`find_package(astra)` +
`astra_generate_idl_types()` + `astra::rclcpp`，没有任何 Astra 源码。构建与运行见
`external_consumer/README.md`。

## 与测试的契约

`test/two_process.sh` 依赖三条判据，改文案要同步改脚本：

| 判据 | 用途 |
|---|---|
| `Subscriber node started` | 订阅端就绪（脚本等到它再起发布端） |
| `Received: '` | 确认真的收到了数据 |
| **退出码** | 两端都只在完成 `--count` 后才返回 0 —— 这是权威判据，日志 grep 只是二次确认 |

IDL 切换没有改动这三条文案：日志打印的是字段**值**，不是类型来源，所以断言字符串保持原样。
