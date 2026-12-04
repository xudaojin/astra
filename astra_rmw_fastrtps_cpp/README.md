# astra_rmw_fastrtps_cpp（Fast DDS 后端）

## 1. 状态：已实现并通过跨后端互通

| 项    | 状态                                                                                                               |
|------|------------------------------------------------------------------------------------------------------------------|
| 实现   | `include/astra/rmw_fastrtps/backend.hpp` + `src/`（13 个文件）+ `test/`（9 个文件）                                        |
| 依赖   | 仅 `astra::rmw` + Fast DDS（2.x `fastrtps` 或 3.x `fastdds` 包）+ Threads；不依赖 rcl/rclcpp/logging/typesupport/protobuf |
| 线协议  | 唯一副本 `astra_rmw/include/astra/rmw/dds/wire_message.idl`；本模块**手写** `TopicDataType` + FastCDR（本机无 `fastddsgen`）    |
| 契约套件 | `astra_rmw_contract_testing` 的 11 个用例全绿（经插件符号构造后端）                                                               |
| 互通   | Cyclone → Fast、Fast → Cyclone 两个方向，独立进程、domain 11/12，逐字段校验通过                                                     |
| 验证   | `ctest` 32/32；本模块 ASAN+UBSAN 8/8；默认 OFF 时超级构建照常成功且不产出本模块                                                         |

设计文档：`../docs/design/astra_rmw_fastrtps_cpp.md`（8 节，含逐接口映射、失败映射、
互通前提、实测约束与验收命令）。§8.5 记录"已验证 / 仍未验证"，实现期发现的 Fast DDS
约束（`m_typeSize` 必须非 0、data sharing 必须关闭、发现窗口）也在其中。

## 2. 构建行为：四种组合

`CMakeLists.txt` 先 `find_package(fastdds QUIET)`，再探测 legacy 包名 `fastrtps`
（2.14.7 导出的是裸目标 `fastrtps`，不是 `fastrtps::fastrtps`）：

| Fast DDS 包 | `ASTRA_BUILD_FASTRTPS` | 行为                                                                              |
|------------|------------------------|---------------------------------------------------------------------------------|
| 找不到        | `OFF`（默认）              | `message(STATUS "... skip ... (Fast DDS not installed)")` 后 `return()`；超级构建照常成功 |
| 找不到        | `ON`                   | `FATAL_ERROR`：显式要求的东西不存在，配置期就失败                                                 |
| 找到         | `OFF`                  | `message(STATUS "... skip ... (found, but ... OFF)")` 后 `return()`；不声明目标        |
| 找到         | `ON`                   | 构建核心静态库、插件 `.so`、单测与互通可执行文件                                                     |

```bash
cmake -S . -B build-fd -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rmw_fastrtps_cpp" \
  -DASTRA_BUILD_FASTRTPS=ON -DCMAKE_PREFIX_PATH=/opt/ros/jazzy
cmake --build build-fd
ctest --test-dir build-fd -R 'astra_rmw_fastrtps_cpp\.' --output-on-failure
```

## 3. 定位与职责

与 `astra_rmw_cyclonedds_cpp` **对等**：同一份线协议、同一套 QoS 语义、同一份契约套件。
本模块负责 participant / publisher / subscription / waitset / guard condition 的 Fast DDS
落地、QoS 映射、topic 命名、信封身份校验与错误映射；**不负责** payload 序列化
（在 `astra_typesupport`），也不负责 executor / 回调调度。DDS 线程不调用用户代码：
不安装 listener，只在 `Take` 时拉取并唤醒 wait set。

两个后端必须能互相通信，而不只是各自能和自己通信：

```text
                   astra_rmw
                       |
          +------------+------------+
          |                         |
          v                         v
   Cyclone DDS Backend        Fast DDS Backend
          |                         |
          v                         v
      Cyclone DDS                Fast DDS
          |                         |
          +------------+------------+
                       |
                 DDS Network
```

互通前提与逐条验证方法见设计文档 §6：同一 IDL、同一 `@final`、同一 DDS 类型名
`astra::dds::WireMessage`、同一 topic 命名、同一 CDR 布局（已用"与 Cyclone 序列化器
逐字节相等"的用例钉死）、同一 QoS 映射语义、同一 wire 版本与 flags、同一 domain 且避开 187+。

## 4. 插件形态

`TYPE SHARED`，只导出三个 `extern "C"` 符号（其余符号因 `CXX_VISIBILITY_PRESET hidden`
不可见）：`astra_rmw_backend_create` / `astra_rmw_backend_destroy` /
`astra_rmw_backend_abi_version`。`Backend::Name()` 返回 `"fastrtps"`。
