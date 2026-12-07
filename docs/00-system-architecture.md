# Astra 中间件系统架构设计（M0 契约冻结稿）

> 本文是 Astra 的顶层设计文档，冻结跨模块契约。各子模块的详细设计文档位于
> `docs/design/astra_<模块名>.md`，必须先于该模块代码存在，并与本文冲突时以本文为准。
> 参考对象：ROS 2（rcl / rmw / rclcpp 分层），但**不是** ROS 2 的复刻，取舍见各节说明。

## 1. 目标与非目标

### 1.1 目标

| 编号 | 目标                                 | 可验证标准                                           |
|----|------------------------------------|-------------------------------------------------|
| G1 | 进程间通信：基于 DDS，IDL（XCDR1 线格式）作为消息定义与序列化格式 | 两个进程通过 DDS 互通，消息语义正确                    |
| G2 | 进程内通信：同进程发布订阅走零拷贝直投，不经过序列化与 DDS    | 单测断言发布路径未调用 serialize                           |
| G3 | 通信实现可替换：DDS 后端以插件形式隔离，多后端共用一份线协议   | 后端切换只改字符串/编译开关，不改 rcl/rclcpp 代码                 |
| G4 | 用户层 API 面向 C++，运行时核心面向 C ABI       | `astra_rcl` 头文件为纯 C 接口；`astra_rclcpp` 为 RAII 封装 |
| G5 | 时间可仿真：系统/稳态/仿真三种时间源可切换             | 仿真时钟注入后 `Node::now()` 返回仿真时间                    |
| G6 | 每个模块可独立测试，失败可定位                    | `ctest` 全绿；错误路径有单测覆盖                            |

### 1.2 非目标（本期明确不做）

- 不做 DDS 厂商 API 的透传封装；`rclcpp` 层不得出现任何 `dds::`/`eprosima::` 符号。
- Python 客户端就是 `astra_rclpy`（ctypes 直连 C ABI，见 docs/design/astra_rclpy.md）；Rust 绑定不在本期。
- 不做 rosbag 式录制回放、不做 roslaunch 式进程编排（`astra_tools` 只做查询与诊断）。
- 不做安全插件（DDS Security）与真实车载时间同步（gPTP/PTP 落地到 `astra_clock` 的 `TimeSource` 扩展点，本期只提供仿真源与系统源）。

## 2. 总体分层

```text
                       用户代码（examples/）
                    +------------------+------------------+
                    |                                     |
              astra_rclcpp                        astra_rclpy   (Python API: Context/Node/
        (C++ API: Node/Publisher/              Publisher/Subscription/Timer/
       Subscription/Executor/IntraProcess)     Executor, ctypes 直连 C ABI)
                    |                                     |
                    +------------------+------------------+
                              |
                        astra_rcl    (C ABI 运行时: context/node/pub/sub/timer/wait/guard_condition)
             +----------------+----------------+------------------+
             |                |                |                  |
      astra_parameters  astra_components   astra_tools      astra_clock
             |                |                |                  |
             +----------------+----------------+------------------+
                              |
                   astra_typesupport   (类型识别/序列化/注册/schema hash)
                              |
                           astra_rmw    (通信抽象: participant/pub/sub/service/client/qos/wait_set/LogSink)
                       +------+------+
                       |             |
        astra_rmw_cyclonedds_cpp   astra_rmw_fastrtps_cpp   (后端插件，仅 link DDS SDK)
                       |             |
                  Cyclone DDS    Fast DDS
                              |
                  astra_rcutils / astra_rcpputils / astra_logging   (基础设施，无通信知识)
                              |
                      astra_idl (构建期: .proto -> 代码 + 类型元信息)
```

### 2.1 两条数据通路

```text
进程内（intra-process）:
  Publisher::publish(msg)
      -> IntraProcessManager::deliver(topic, type_id, shared_ptr<Message>)
      -> Subscription 回调（同一对象，零序列化、零拷贝）
      -> 若无匹配的进程内订阅，回落到进程间通路

进程间（inter-process）:
  Publisher::publish(msg)
      -> typesupport::serialize(msg) -> bytes
      -> rmw::publish(SerializedMessage{type_name, schema_hash, seq, stamp, bytes})
      -> 后端: CDR 编码 WireMessage -> DDS DataWriter
      -> 对端 DDS DataReader -> rmw::take() -> typesupport::deserialize -> 用户消息
```

```text
Python（astra_rclpy，只有字节级通路）:
  Publisher.publish(msg)
      -> astra_rclpy.codec.encode(msg)   （schema 驱动的 XCDR1 编码，与 typesupport 逐字节一致）
      -> astra_rcl_publish_serialized(pub, bytes, size)   （信封仍是 publisher 的 type identity）
      -> rmw -> 对端 take_serialized -> astra_rclpy.codec.decode -> 生成的消息类实例
```

**关键契约**：进程内通路与进程间通路对外语义一致（顺序、QoS 过滤结果、回调线程由 executor 决定）；
差异只体现在性能与 `shared_ptr` 别名（进程内两条通路共享同一个消息实例，用户不得强转修改）。
Python 侧没有 intra-process 直投（它传的是字节，不是 `shared_ptr`），语义上与进程间通路同一条。

## 3. 模块依赖矩阵（强制执行）

| 模块                       | 允许依赖                                                    | 禁止依赖                           |
|--------------------------|---------------------------------------------------------|--------------------------------|
| astra_rcutils            | C/C++ 标准库                                               | 一切 Astra 模块                    |
| astra_rcpputils          | astra_rcutils                                           | RCL/RMW/DDS/日志                 |
| astra_logging            | astra_rcutils                                           | RCL/RMW/DDS                    |
| astra_clock              | astra_rcutils                                           | RCL/RMW/DDS/日志                 |
| astra_idl                | Cyclone DDS IDL AST（构建期，`astra_cyclonedds` 的 stage；D22 后无 protobuf） | 运行期全部模块                        |
| astra_typesupport        | astra_rcutils                                           | 具体 DDS 后端、第三方消息运行库            |
| astra_rmw                | astra_rcutils、astra_typesupport（仅抽象）                    | Cyclone/Fast DDS、astra_logging |
| astra_rmw_cyclonedds_cpp | astra_rmw、Cyclone DDS SDK                               | astra_rcl/rclcpp/logging       |
| astra_rmw_fastrtps_cpp   | astra_rmw、Fast DDS SDK                                  | astra_rcl/rclcpp/logging       |
| astra_rcl                | astra_rmw、astra_typesupport、astra_rcutils               | 具体 DDS SDK                     |
| astra_rclcpp             | astra_rcl、astra_rcpputils、astra_typesupport、astra_clock、astra_logging（Node::get_logger，见 D17） | 具体 DDS SDK |
| astra_rclpy              | astra_rcl（运行期，ctypes）；astra_idl（构建期产出消息类与注册表） | 具体 DDS SDK、astra_typesupport（不链接） |
| astra_parameters         | astra_rcl、astra_rcutils                                 | 具体 DDS SDK                     |
| astra_components         | astra_rclcpp、astra_rcpputils                            | 具体 DDS SDK                     |
| astra_tools              | astra_rcl/rclcpp 公开接口                                   | 具体 DDS SDK                     |

### 3.1 日志为什么不能进 rmw（以及它如何落地）

依赖表把 `astra_logging` 排除在 `astra_rmw` 之外，因为后端插件会被第三方复用，日志后端一变就得重编 DDS 插件。
所以 `astra_rmw` **只**通过两条机制对外暴露故障信息：

1. 返回码 + 错误状态（`astra_rcutils_error_state_t`），由 `rcl` 转成用户可见错误；
2. 抽象日志注入点：`astra::rmw::LogSink`（namespace/level/message 的函数指针集合），由 `astra_rcl`（它允许依赖 logging）
   在初始化时注册转发实现。未注册时后端**静默**，绝不自行打印到 stderr。

同样的约束适用于计数器/诊断：`rmw` 暴露 `node graph` 查询接口，`astra_tools` 通过公开接口读取。

## 4. 代码规范（Google C++ Style + 本仓库约定）

- 头文件 `.hpp`，源文件 `.cc`，文件与目录 `snake_case`。
- **目录布局（强制）**：
    - `include/astra/<模块命名空间>/*.hpp` —— 公开 API，必须自包含；
    - `include/astra/<模块命名空间>/detail/*.hpp` —— 实现细节头：**不承诺 API 稳定性**，但**默认随包安装**。
      原因：C++ 模板的公开头会 `#include` detail 头（如 `astra_rclcpp/node.hpp` 引 `detail/node_impl.hpp`），
      不装就等于发一个编译不过的包。只有确认"没有公开头引用它们"的模块才可以用
      `astra_add_module(... NO_INSTALL_DETAIL)` 排除（当前是两个 DDS 后端：它们的 codec 头依赖构建期生成的 DDS 类型）；
    - `src/` —— **只放 `.cc`**，不得出现任何头文件；
    - `test/` —— 测试源码与测试专用头（可以出现 `.hpp`）。
    - 两条机械守护：CTest `astra.structure.no_headers_in_src`（`cmake/check_structure.cmake`）在 `src/` 出现 `.hpp` 时直接失败；
      `astra_add_header_check` 仍逐个头文件独立编译（只覆盖公开头，detail 头允许依赖生成头）。
    - **每个 C/C++ 源文件（`.cc`/`.hpp`/`.c`）都必须以 Waytous Apache-2.0 许可注释头开始**（作者 xudaojin，2026-11-05），
    由 CTest `astra.style.license_header`（`cmake/check_license_header.cmake`）机械守住。
    例外与理由：
    - `astra_idl/test/golden/*` —— 生成器输出的逐字节基准，加头就必须让生成器也吐出来，而那属于用户代码；
    - `.sh` / `.proto` / `.cmake` / `CMakeLists.txt` —— C 风格注释块在这些语言里是语法错误或非惯用写法，不在本条覆盖范围。
  - 来源注记：这条规则不是一开始就有的——两个并行开发的批次各自长出了"私有头放 `src/`"与"私有头放 `include/**/detail/`"
      两种风格，
      评审时才发现。所以现在写进文档并用测试守住，而不是靠约定。
- 命名空间：`astra::rcutils`、`astra::rcpputils`、`astra::logging`、`astra::clock`、`astra::idl`、
  `astra::typesupport`、`astra::rmw`、`astra::rcl`、`astra::rclcpp`、`astra::parameters`、
  `astra::components`、`astra::tools`。C 接口的实现文件用 `extern "C"` 包裹。
- C 接口命名：类型 `astra_rcutils_xxx_t`，函数 `astra_rcutils_xxx`，错误码 `ASTRA_RCUTILS_RET_*`；
  **C 接口不得抛出异常**，不得使用 STL 类型作为参数。
- C++ 接口：类名 `PascalCase`，函数 `snake_case`（Google 风格），成员变量 `snake_case_`。
- 头文件自包含：每个头文件能被单独编译（`#include` 自身即可编译）。
- 不引入 `-Werror`；但 `-Wall -Wextra` 下必须零警告。
- C++ 标准：C++17（系统默认 gcc 9.5 可用；不依赖 gcc 13 特性）。

## 5. 错误模型

| 层次         | 机制                                            | 约定                                                                |
|------------|-----------------------------------------------|-------------------------------------------------------------------|
| C 基础设施/运行时 | `astra_rcutils_ret_t` + 线程局部 error state      | 每个可失败函数必须设置 error state（`ASTRA_RCUTILS_SET_ERROR`），不得返回 OK 并在别处报错 |
| C++ 层      | 由返回码转换异常（`rcpputils::throw_from_rcutils_ret`） | 用户可见 API 在参数非法/资源耗尽时抛异常；热路径（publish/take）返回 bool 或错误码，避免异常穿过回调    |
| 回调内部       | 异常必须被 executor 捕获                             | 回调抛出的异常由 Executor 捕获并上报 error state，不传播到 `spin()` 之外              |
| RMW 后端     | `rmw::Result`（code + message）                 | 后端不得 `abort/exit`；DDS 错误码映射为 `rmw::ErrorCode`                     |

不变量：**任何返回失败的接口，错误信息必须可读且指明来源模块**，形如
`"astra_rmw_cyclonedds: dds_create_writer failed: OUT_OF_RESOURCES"`。

## 6. 内存与所有权

- `astra_rcutils` 全部 API 显式接收 `astra_rcutils_allocator_t`；模块默认使用全局默认 allocator，
  便于车载场景替换为内存池。
- 消息所有权：用户层以 `std::shared_ptr<const Message>` 传递；进程内通路直接共享该指针，
  进程间通路序列化完成后即可释放。
- 序列化缓冲区：`SerializedMessage::payload` 由 rmw 分配、typesupport 填充，所有权随消息交给后端；
  后端在 `publish` 返回后不再持有（除非 DDS 内部拷贝）。
- 生命周期：`rclcpp` 对象析构必须幂等；`init()/shutdown()` 可重复调用。

## 7. 线程模型

| 组件                   | 线程            | 说明                                                   |
|----------------------|---------------|------------------------------------------------------|
| `astra_logging`      | 调用线程 + 可选后端线程 | 默认同步输出；启用异步后由后端线程消费有界环形缓冲，满时丢弃 TRACE/DEBUG 并计数       |
| `astra_rmw` 后端       | DDS 内部线程      | listener 只做「入队 + 唤醒」，不做用户回调                          |
| `astra_rcl` executor | 调用 `spin` 的线程 | 单线程 executor 串行执行回调；多线程 executor 按 callback group 分发 |
| `astra_clock`        | 时钟源线程         | 仿真时钟更新可来自任意线程；跳变检测在加锁临界区内完成并回调                       |
| IntraProcessManager  | 发布线程          | 直投在发布线程执行；executor 只负责唤醒等待方                          |

回调组规则（M4 实现）：默认 callback group 内回调互斥；`ReentrantCallbackGroup` 允许并发；
同一个 group 内不同实体的回调顺序不保证，但同一实体内部保证 FIFO。

## 8. QoS 统一语义

用户层只看到 6 个维度，由后端映射为 DDS QoS（映射表见 `docs/02-wire-protocol.md` §6）：

| 维度          | 取值                                     |
|-------------|----------------------------------------|
| history     | `kKeepLast`(depth) / `kKeepAll`        |
| reliability | `kReliable` / `kBestEffort`            |
| durability  | `kVolatile` / `kTransientLocal`        |
| deadline    | `Duration`（0 = 不检测）                    |
| lifespan    | `Duration`（0 = 无限）                     |
| liveliness  | `kAutomatic`(lease) / `kManualByTopic` |

QoS 不兼容（如可靠发布 + 尽力订阅）时：后端返回明确错误，`rcl` 将其上报为
`ASTRA_RCL_RET_QOS_INCOMPATIBLE`，不得静默降级。

## 9. 构建系统

- 单一顶层 CMake 超级构建（`add_subdirectory` 按依赖顺序），不依赖 colcon，也不依赖 ROS 环境。
- 每个模块导出 `astra::<模块短名>` 别名目标（如 `astra::rcutils`），模块间只通过别名链接。
- 选项：`ASTRA_BUILD_TESTS`（默认 ON）、`ASTRA_BUILD_TOOLS`（默认 ON）、`ASTRA_ENABLE_INTRAPROCESS`（默认 ON）、
  `ASTRA_USE_SYSTEM_CYCLONEDDS` / `ASTRA_USE_SYSTEM_FASTDDS`（默认 OFF：用 vendored 源码；置 ON 则改为 `find_package` 外部安装）。
- 依赖探测：两个 DDS 栈是**本仓库的 vendored 子模块**（`astra_cyclonedds` / `astra_fastdds`，见 `docs/06-install-layout.md`），
  对外统一成 `find_package(cyclone_dds REQUIRED)` / `find_package(fast_dds REQUIRED)`；树内构建时直接用模块提供的
  INTERFACE 目标，不需要 find_package。原上游包名（`CycloneDDS`、`fastrtps`）只在转发 config 里出现。
  两个栈都随树构建，因此不再有"库缺失就跳过后端"这条路径。
- 消息定义：只有 IDL（`astra_idl_gen` + idlc，见 docs/03 D22），因此构建期不再探测 protobuf/protoc。

## 10. 测试策略

| 层级      | 手段                              | 要求                                 |
|---------|---------------------------------|------------------------------------|
| 单元测试    | gtest，每模块 `test/`               | 覆盖错误路径、边界、并发不变量                    |
| 契约测试    | 接口一致性（如 backend 插件表字段齐全、头文件自包含） | 新增后端必须跑通同一份契约测试                    |
| 集成测试    | 同进程多 context、真实 DDS 收发          | `test/integration/`                |
| 跨进程 E2E | 两个可执行文件 + 脚本（`ctest` 内启动）       | `astra_rclcpp` 阶段提供                |
| 跨后端互通   | Cyclone ↔ Fast DDS              | 仅在 Fast DDS 可用时启用，缺库则 SKIP（不得伪装通过） |

命名：测试注册名 `<模块名>.<测试用例名>`，CTest 中可直接 `ctest -R astra_rmw`。

## 11. 扩展点清单

| 扩展             | 改动位置                                             | 不允许改动                   |
|----------------|--------------------------------------------------|-------------------------|
| 新增 DDS 后端      | 新建 `astra_rmw_<vendor>_cpp`，实现 `rmw::Backend` 工厂 | `astra_rmw`/`astra_rcl` |
| 新增消息类型         | 新增 `.proto` + `astra_idl` 生成                     | typesupport 与后端         |
| 新增 Executor 策略 | `astra_rclcpp` 新执行器子类                            | `astra_rcl`             |
| 新增时钟源（PTP/仿真）  | `astra_clock::TimeSource` 实现                     | `astra_clock` 核心        |
| 新增日志后端         | `astra_logging::Sink` 实现                         | 宏接口                     |
| 新增工具子命令        | `astra_tools` 子命令注册表                             | 运行时                     |

## 12. 里程碑（与本仓库开发优先级对应）

| 里程碑 | 模块                                    | 交付判据                        |
|-----|---------------------------------------|-----------------------------|
| M0  | 文档与构建骨架                               | 顶层可配置；探针模块可编译可测             |
| M1  | rcutils / rcpputils / logging / clock | 4 份设计文档 + 4 模块 + 单测全绿       |
| M2  | idl / typesupport                     | `.proto` 可生成类型元信息；序列化往返测试通过 |
| M3  | rmw / rmw_cyclonedds_cpp              | 两进程真实收发；QoS 映射测试            |
| M4  | rcl / rclcpp                          | 用户示例可运行；进程内零拷贝可断言           |
| M5  | rmw_fastrtps_cpp                      | 设计 + 可选构建；有库时跨后端互通通过        |
| M6  | parameters / components / tools       | 参数声明/更新与 CLI 查询可用           |

## 13. 已确认事实、假设与风险

**已核实事实（2026-12 于本机）**

- Cyclone DDS 11.0.1（C 与 C++ 绑定）、`idlc`、`ddsperf/ddsls` 已安装，CMake config 可发现。
- Fast DDS 与 `fastddsgen` **未安装**；本环境 `sudo` 被 no-new-privileges 阻止，无法自行安装。
- gtest 与 CMake config 可用；cmake 3.28；默认 gcc 9.5，另有 gcc-13 / clang-18。

**本期假设（等待你确认后可推翻）**

1. 交付形态：先出详细设计文档，再按里程碑实现；本文冻结的契约优先于各模块 README 示例。
2. Fast DDS 后端：先给设计 + 编译开关 + 契约测试，库可用后再补实现与互通测试。
3. 线协议：单一信封类型（见 `docs/02-wire-protocol.md`），不让后端认识业务消息。
4. 头文件统一 `.hpp`；`astra_rcl` 内部仍是 C ABI。
5. 构建：顶层 CMake 超级构建，不引入 colcon/ament。

**风险**

- R1：`idlc` 生成的 C 类型与本仓库命名冲突 → 生成物放入构建目录私有命名空间，不安装。
- R2：进程内通路与 DDS 通路的 QoS 语义不完全等价（如 reliability 在进程内无意义）→ 在 M4 用文档 +
  单测固定「进程内只保证顺序与 depth 队列语义」，并在设计文档写明。
- R3：（已消解，D22）原"Protobuf 无 CMake config 需手写 find"的风险随 protobuf 退场一起消失。
