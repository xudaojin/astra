# 决策记录（ADR 摘要）

> 本文件记录已经落地的架构决策与**当前假设**。假设一旦被用户推翻，改动只在本文件与受影响模块，
> 不需要重写全部设计文档（受影响处会标注编号）。

## D1 采用单信封线协议（type-erased envelope）

- 决策：DDS 上只有一种类型 `astra::dds::WireMessage`，业务类型名 + protobuf 字节在信封里。
- 理由：两个 DDS 后端不需要为每个业务消息生成类型，跨后端天然互通；新增消息零后端改动。
- 代价：失去 DDS 层内容过滤（由用户层回调过滤替代）。
- 推翻方式：需要 DDS 原生类型化 topic 时，改 `docs/02-wire-protocol.md` 并重做两后端的类型生成。

## D2 rmw 不得依赖 astra_logging

- 决策：`astra_rmw` 只用返回码 + error state，日志通过抽象注入点 `astra::rmw::LogSink` 由 `astra_rcl` 注册。
- 理由：后端插件需要被第三方复用，日志实现变化不应逼 DDS 插件重编。
- 推翻方式：若接受该耦合，可让 rmw 直接链接 logging（会破坏依赖矩阵约束）。

## D3 先 Cyclone DDS，Fast DDS 随后（**前提已更正**）

- **更正（重要）**：最初记录的「本机未安装 Fast DDS」是**错误的**——它只是不在默认搜索路径里。实测：
  `dpkg -l` 有 `ros-jazzy-fastrtps 2.14.7` 与 `ros-jazzy-fastcdr 2.2.8`；
  库在 `/opt/ros/jazzy/lib/libfastrtps.so.2.14.7`；头在 `/opt/ros/jazzy/include/fastrtps`；
  CMake 包在 `/opt/ros/jazzy/share/fastrtps/cmake/fastrtps-config.cmake`。
  默认 shell 里 `find_package(fastrtps)` 得 0，因为它不在 CMake 的默认搜索路径上。
  **Astra 不依赖 ROS**：ROS 在这台机器上只是 Fast DDS 的*提供者*之一，代码里没有任何 rclcpp/rosidl/ament 引用。
  为避免使用者被迫写 `-DCMAKE_PREFIX_PATH=/opt/ros/jazzy`，`astra_rmw_fastrtps_cpp/CMakeLists.txt` 现在自己探测
  `/usr`、`/usr/local`、`/opt/fastdds`、`/opt/ros/*`，也支持 `-DASTRA_FASTDDS_PREFIX=` 与 `FASTRTPS_HOME`/`FASTDDS_HOME`。
  `fastddsgen` 确实缺失；`sudo` 仍被 no-new-privileges 阻止。
- 因此：**跨后端互通测试是可以真做的**，这正好对上根 README 的硬要求（两个后端必须能互相通信）。
- 决策：`astra_rmw_fastrtps_cpp` 由「只出设计」升级为「实现 + 互通测试」；构建入口需自动探测 Fast DDS 前缀
  （`ASTRA_FASTDDS_PREFIX` 缓存变量 + `/opt/ros/*` 探测），缺库时安全跳过。
- 没有 `fastddsgen` ⇒ DDS 类型不能由工具生成：改为**手写 `TopicDataType` + FastCDR 序列化**，
  其 CDR 字节必须与 Cyclone `idlc` 生成的布局完全一致，并由「字节级对比」用例守住（这也是互通的前提）。
- **结果（已达成）**：两个后端已能互相通信——`interop_cyclone_to_fastdds` 与 `interop_fastdds_to_cyclone` 两个跨进程用例各校验
  5 个样本的字段；
  另有 CDR 字节级对比用例（FastCDR 体与 Cyclone `dds_stream_write_sampleLE` 体逐字节相等），把根 README 的硬要求落地成了可执行的测试。
- 教训：环境结论必须来自"带正确搜索路径的实测"，而不是一次默认 shell 的 `which`。

## D4 头文件统一 .hpp，rcl 内部保持 C ABI

- 决策：全部公开头文件 .hpp；`astra_rcl` 仍用 `extern "C"` 与 `_t` 结构体提供稳定 C 接口。
- 理由：根 README「基本开发要求」是全局约定，压过单模块 README 的示例文件名。

## D5 构建：顶层 CMake 超级构建，不用 colcon/ament

- 决策：一个顶层 `CMakeLists.txt` 按依赖顺序 add_subdirectory；模块通过
  `astra_add_module/astra_add_test/astra_add_header_check` 声明。
- 理由：不引入 ROS 工具链依赖；CI 只需 cmake+ninja+ctest。
- 约束：模块目录存在且含 CMakeLists.txt 才被构建，因此新增模块无需改顶层文件。

## D6 契约先于实现，且用机制守住

- 决策：每个模块必须先有 `docs/design/astra_<模块>.md`（8 节模板）；头文件自包含由 `astra_add_header_check` 编译期强制；错误码字符串表由
  `static_assert` 与枚举长度对齐。

## D7 代码生成走 descriptor_set + 独立生成器，不写 protoc 插件

- 事实：本机 protobuf 3.21.12 只有运行库与 `protoc`；`libprotoc` 无 dev 软链、`google/protobuf/compiler/` 头文件不存在 ⇒
  无法编译 protoc 插件。
- 决策：`astra_idl` 的 `astra_gen` 是独立可执行文件，读取 `protoc --descriptor_set_out --include_imports` 产生的
  FileDescriptorSet，链接 `libprotobuf` 运行库生成 Astra 代码（`.astra.hpp/.cc`）。
- 理由：只需 protobuf 运行库；生成器逻辑可单测（黄金文件 + 哈希确定性），不依赖 protoc 内部 API。
- 迁移路径：若将来安装 `libprotoc-dev`，可把生成逻辑包成 `protoc-gen-astra` 插件，CLI 与生成契约不变。
- 生成契约（冻结）：`astra_generated::<符号名>_type_name[]`、`_schema_hash[]`、`_type_support()`，符号名 = proto 全限定名把
  `.` 换成 `_`。

## D8 astra_idl 的集成测试允许链接 astra_typesupport（仅测试）

- 决策：依赖矩阵里 `astra_idl` 不得依赖运行期模块；但其集成测试必须编译并链接生成的代码，而生成的代码按契约引用
  `astra::typesupport`。
- 约束：该依赖只出现在 test 目标，不进入库目标、不安装、不传递给使用者；已在 `docs/design/astra_idl.md` 与本节记录。

## D9 测试夹具的消息包名必须模块私有

- 背景：`astra_typesupport` 与 `astra_idl` 的夹具最初都声明了 `package astra.msg.v1; message VehicleState`，但字段不同。
- 风险：同一个全限定类型名对应两套 schema。运行期由 `schema_hash` 拦截（设计正确），但**测试/集成**
  层面会造成同名消息类重复定义或注册表拒绝，排查成本高。
- 约定：每个模块的测试夹具使用模块私有包名，形如 `astra.test.<模块>.v1`；跨模块集成测试只允许链接一份夹具，或使用互不相同的包名。

## D10 安装导出的目标名必须与树内别名一致（EXPORT_NAME）

- 背景：CMake 的 ALIAS 目标不会被导出，因此安装后的 `astraTargets.cmake` 里曾出现 `astra::astra_idl`，而树内代码写的是
  `astra::idl`——同一模块两套名字，使用者必须记两套。
- 决策：`cmake/astra_module.cmake` 对所有模块设置 `EXPORT_NAME` 为模块短名（`astra_idl` → `idl`），`astra_protobuf` 同样设为
  `protobuf`。
- 验证方式：安装到临时前缀，检查 `astraTargets.cmake` 里出现 `astra::idl`；再建独立消费者工程只链 `astra::idl` 调用
  `astra::idl::generate()`，构建+运行成功且生成物与黄金文件逐字节一致。
- 同类约束：模块链接 protobuf 必须用 `astra::protobuf`（而不是解析后的绝对路径），否则导出集的传递性会断。

## D11 已知能力边界：Graph 查询（发现）在 Cyclone 11.0.1 上只有进程内视图

- 实测：Cyclone DDS 11.0.1 的 C API 里没有 `dds_get_topic_names` 这类图枚举接口（`/usr/include/dds/dds.h` 中不存在），
  只有会阻塞的 `dds_find_topic`。
- 现状：`rmw::Participant::GetTopicNamesAndTypes` 返回**本 participant 已创建的 topic 登记表**，
  不跨 participant、不跨进程；契约测试按这个实际语义断言（用例 f 只要求本 participant 的 topic）。
- 影响：`astra_tools` 的 `astra topic list` / `astra node list` 若要跨进程列出系统全貌，不能只依赖这个接口。
- 后续选项（M6 时决策，尚未实施）：
    1) 用 DDS 内建端点（builtin discovery）自己实现图查询（Cyclone 有 `dds_` 低层 discovery 接口或需要 ddsi 层）；
    2) 借助 Cyclone 自带工具 `ddsls` 的输出；
    3) 在 Astra 层自建轻量注册表（节点/端点上线时广播一次，用普通 topic 承载）。
- 原则：**不把"分类器看不到"伪装成"没有 topic"**；工具在能力受限时必须显式提示视图是进程内的。

## D12 Astra 模块默认编译为共享库（进程级注册表必须唯一）

- 问题：`astra_logging`（sink/level 注册表）、`astra_typesupport`（TypeRegistry）、`astra_rmw`（BackendRegistry）都持有**进程级单例
  **。
  静态链接时每个使用它的 `.so` 各带一份副本，症状是"在 A 里注册的 sink/类型，B 里看不到"——编译链接全通过，行为却错误，极难排查。
- 决策：`cmake/astra_module.cmake` 默认 `TYPE=SHARED`（开关 `ASTRA_BUILD_SHARED`，默认 ON）。插件类目标仍可显式
  `TYPE SHARED`。
- 验证：全量 9 个模块 + 62 个测试在共享库模式下全绿；`libastra_*.so` 每模块恰好一份。
- 推论：跨模块共享的"单例状态"从此可以安全依赖；任何新增的进程级注册表模块都必须用共享库。

## D13 安装产物必须自带 RPATH（共享库带来的连带要求）

- 问题：D12 改成共享库后，安装出去的 `bin/astra_gen` 找不到 `lib/libastra_idl.so`（CMake 默认不写 install RPATH），报 "cannot
  open shared object file"。相同的坑会命中将来所有 `astra_*` 命令行工具与示例可执行文件。
- 决策：在 `cmake/astra_module.cmake` 里对所有模块统一设置
  `INSTALL_RPATH = $ORIGIN;$ORIGIN/../\${CMAKE_INSTALL_LIBDIR}` —— `$ORIGIN` 解决 lib→lib，`$ORIGIN/../lib` 解决 bin→lib。
- 验证：安装到临时前缀后 `readelf -d bin/astra_gen` 的 RUNPATH 为 `$ORIGIN/../lib`，`lib/libastra_rcl.so` 为
  `$ORIGIN:$ORIGIN/../lib`；清空 `LD_LIBRARY_PATH` 直接运行安装版 `astra_gen` 成功，`ldd` 无 "not found"。
- 前提：扁平 install libdir；若将来采用多架构布局（lib/x86_64-linux-gnu），需要重新设计这段 RPATH。

## D14 进程内直投的语义：两种订阅 + 显式 opt-in（默认纯 DDS）

- 结构：`use_intra_process=true` 的订阅**不创建 rmw/rcl 订阅**（没有 DDS reader），只向 IntraProcessManager 注册 ⇒ 它只听本进程；
  由于没有 reader，“每个订阅者恰好收到一次”是**结构性保证**，而不是靠 matched 计数的时序判断。
- 默认值：`SubscriptionOptions::use_intra_process = false`（默认纯 DDS，分布式语义安全）。直投是显式 opt-in，与 ROS 2 默认一致。
- 发布端策略：`kDefault`＝直投 + **总是序列化并写 DDS**（保证进程外订阅者可见、且不重复投递）；
  `kIntraProcessOnly`＝显式声明该 topic 进程外永远收不到（用于纯进程内高带宽管道）。已删除会制造重复投递的 `kMirrorToDds`。
- 被否决的旧默认：`kPreferIntraProcess`（有本地直投订阅就不写 DDS）会让**另一个进程的订阅者静默收不到数据**，
  即“多起一个进程订阅同一 topic 就改变另一个进程的可见性”，不可作为默认语义。
- 未闭合优化项：`matched(DDS)==0 且 durability==volatile` 时跳过序列化（自动获得零拷贝）。需要 `astra_rcl` 暴露 DDS 侧匹配数
  getter；
  在 getter 到位前**不做近似推断**（用本地订阅数推远端就是同一类静默丢数据）。

## D15 测试用 DDS domain 必须避开内核 ephemeral 端口区间

- 事实：Cyclone DDS 的 participant 端口由 domain 推导（约 `7400 + 250*domain`）。domain ≥ 187 会落进 Linux 默认 ephemeral
  区间（本机约 32768–60999），
  随机被其它进程占用，表现为 `ddsi_udp_create_conn: failed to bind ... address in use` 的**间歇性**测试失败。
- 约定：测试一律使用小 domain（本项目用 2..10，端口 7900..9900），并对建 context 加退避重试；生产默认 domain 不受影响。
- 教训：这类“偶发失败”不是加 sleep 或放宽超时能解决的，必须找到端口/资源层面的根因。

## D16 安装包必须能被 `find_package(astra)` 直接使用

- 背景：外部消费者工程实测暴露两处缺口：（1）安装的 `astraTargets.cmake` 引用了 `Threads::Threads`，消费者没
  `find_package(Threads)` 就报错；
  （2）`astra_generate_messages` 硬性要求构建树里存在 `astra_gen` **target**，安装包只有 `bin/astra_gen`
  ，因此装出去的包无法生成消息——而那正是消费者最需要的能力。
- 决策：生成 `astraConfig.cmake` / `astraConfigVersion.cmake`（`CMAKE_PACKAGE_CONFIG_HELPERS`），其中
  `find_dependency(Threads)` + include 导出目标 + 可选 include 生成宏；
  生成宏在无 target 时回退为 `find_program(astra_gen)`，并通过自身路径 `../../..` 推出安装前缀作为搜索提示，同时把
  `DEPENDS astra_gen` 也做成条件式。
- 验证：仓库内 `examples/external_consumer/` 是独立工程（超级构建不包含它），只用 `find_package(astra)` +
  `astra_generate_messages` + `astra::rclcpp`；
  对着 `/tmp/astra-inst` 构建后，两进程运行得到 `talker: matched subscribers = 1` / `listener: received 10 samples`。
- 原则：交付判据是「外部消费者能构建并运行」，而不是「我们自己能构建」。

## D17 C++ 客户端 API 向 ROS 2 惯用法对齐
- 问题：最初的 `astra::rclcpp` 只提供 `Node::make_shared()` 工厂，用户不能写 `class MyNode : public astra::Node`；
  也没有 `get_logger()` 与 printf 风格日志宏；`create_publisher<T>(topic, 10)` 因 `QoS(size_t)` 是 explicit 而编译不过。
  这三处让「照着 ROS 2 教程写」的代码必须改写，是真实的上手成本。
- 决策：(1) `Node` 增加 public 构造函数，可直接继承（`make_shared()` 保留兼容）；
  (2) 新增 `Node::get_logger()` + `astra/rclcpp/logging.hpp` 的 `ALOGI/DEBUG/...` printf 风格宏（内部 vsnprintf 后走 `Logger::log`，不改 astra_logging 接口）；
  (3) `create_publisher/create_subscription` 增加 `size_t depth` 重载；
  (4) 因此 `astra_rclcpp` 依赖 `astra_logging`（原依赖矩阵未列，现补上）。
- 不做：不提供 `RCLCPP_*` 同名宏（与 ROS 2 同时 include 会冲突）；映射关系写在 `astra_rclcpp/README.md`。
- 验收：ROS 2 示例把 `rclcpp::`→`astra::`、日志调用改写为 ALOG*、消息类型换成 Astra 生成的类型后，**其余代码原样编译并两进程运行**。

### D17-rev1 修订：printf 宏退场，日志枚举改名 Kind，默认级别降到 Trace
- 背景：D17 (2) 给客户端层加过一套 printf 风格日志宏（`ASTRA_` 前缀那一族），于是同一棵树里有**两套**
  用户日志接口：流式的 `ALOG*` 与 printf 的 `ASTRA_*`。两套语义不同（一个是表达式流、一个是 printf 格式化
  加 1024 字节截断），行格式却由 astra_logging 决定，用户既不知道选哪个，也不知道为什么同一行有两种拼法。
  同时枚举的旧名与「日志行的组件叫 Level」不一致：枚举名和行里的字段名指向两个概念。
- 决策（**有意破坏公开 API**，预发布阶段不留兼容层）：
  1. **只保留 `ALOG*`**：删除 `astra/rclcpp/logging.hpp` 与 `detail::log_printf`，全树调用点迁到
     六个 `ALOG*` 流式宏（当时还有一个具名变体，D24 删除）。`<astra/rclcpp/rclcpp.hpp>` 仍然把 `alog.hpp` 带进来。
  2. **枚举改名 `Kind`**：旧枚举名、旧计数常量、旧解析函数与 `LogRecord` 的旧字段名**全部从树里消失**，
     改为 `Kind` / `kKindCount` / `parse_kind` / `LogRecord::kind`；行里的字段名是 Level（`{level}`）。
  3. **组件与默认值**：Timestamp / Level / Message 三个组件不可关闭；File Context 与 Function Name 是两个
     默认关闭的开关（`set_file_context_enabled` / `set_function_name_enabled`）；logger 名默认不进行。
  4. **Timestamp 硬性**：ISO 8601 本地时间 `YYYY-MM-DD hh:mm:ss.sss`（毫秒）。pattern 缺 `{time}` 时
     `set_format_pattern` 抛 `std::invalid_argument` 并说明「时间戳不可关闭」；自定义 `set_formatter`
     无法在设置时检查，就在渲染时强制补在最前。
  5. **默认级别 = `Kind::Trace`（0）**：由 `initialize()` 落实，应用显式设过 `set_default_level` 之后
     `initialize()` 不再覆盖。与 ROS 2 的 INFO 默认值不同是有意的：日志默认全开，安静靠应用自己选。
- 不做：不保留旧名字的兼容别名（同义 typedef、转发函数、旧宏），也不保留旧行格式开关。
- 验收：该旧词（大写与小写两种拼法，含出现在驼峰标识符里）在自有 `.hpp/.cc/.md` 里为 0 处；RMW 日志回调
  里那个 `int level` 参数是后端自己的 0..3 标度，随 D2 的决定不并入本次改名。旧的 printf 族宏名（`ASTRA_`
  前缀 + 级别名）在自有代码里为 0 处；一条默认真实日志行形如 `2026-12-07 12:34:56.789 [INFO] message`。

## 待确认假设（用户尚未答复，已按推荐值执行）

1. 交付形态：先文档后代码，按 M0→M6 里程碑推进（当前 M0 完成、M1 进行中）。
2. DDS 后端顺序：先 Cyclone，Fast DDS 留设计+开关（见 D3）。
3. 线协议：单信封（见 D1）。
4. 头文件后缀：全部 .hpp（见 D4）。
5. 构建：顶层 CMake 超级构建（见 D5）。
6. 语言标准：C++17（系统默认 gcc 9.5 可用；不依赖 gcc 13/20 特性）。
7. 进程内通信：在 `astra_rclcpp` 层实现零拷贝直投，`astra_rcl` 只提供 executor/wait 支撑。

## D18 消息与线格式转向 IDL-first（取代 D1 的单信封）

- 背景：D1 选了「单信封 `WireMessage` + protobuf payload」，代价是 **DDS 图里每个 topic 的
  `type_name` 都是同一个信封类型**：`astra topic info` 看不到业务类型，DDS 自身的类型匹配
  （XTypes）也失效，schema 兼容只能靠信封里的 `schema_hash` 自查。实践到工具链阶段后，这个代价
  开始阻碍「像 `ros2 topic list/info/echo` 那样做可观测性」。
- 决策：**消息定义与线格式统一到 IDL**，每个消息是真实的 DDS 类型（与 ROS 2 一致）。
  - schema 的**唯一**来源是 `.idl`（不再有 `.proto` 作为消息定义；protobuf 只保留在参数/工具内部需要的地方）。
  - 每个业务消息对应一个 DDS 类型：`type_name` 即全限定 IDL 名，`T<name>` 由我们的 IDL→C++ 生成器产出。
  - 类型匹配交给 DDS（XTypes TypeObject），不再依赖信封里的 `schema_hash` 做唯一性判断。
- 派生决策（本次一并定，避免后续反复）：
  1. **不 vendor fastddsgen**：它拖 JVM + ANTLR 进构建链，且生成代码风格与本仓库不一致。
     共享代码由**我们自己的 IDL→C++ 生成器**产出：解析用 vendored Cyclone 的 idlc AST（我们已 vendor 并随树构建），
     生成 C++ 类型 + 一份**运行时 schema 表**（字段名/类型/偏移/标签）。
  2. **两个后端都吃同一份 schema 表**：Cyclone 走 `dds_topic_descriptor_t`（idlc 生成的 C 描述符）或动态类型；
     Fast DDS 用一份**通用 `TopicDataType`**（按 schema 表做 CDR 编解码），从而不需要 fastddsgen。
     CDR 编解码由 `astra_typesupport` 提供，复用现有手写 codec 的机器（已通过跨后端字节一致验证）。
  3. **用户 API 不变**：仍是 `create_publisher<T>(topic, 10)` / `class X : public astra::Node`；
     变的是 `T` 由 IDL 生成，而不是 protobuf 类。
- 影响面（按依赖序）：`astra_idl`（protobuf 描述符生成 → IDL 生成）、`astra_typesupport`、`astra_rmw`（信封编解码退场）、
  两个后端、`astra_rcl`/`astra_rclcpp`（schema_hash 相关接口）、`examples`（含 status demo 改写为 IDL）、`astra_tools`。
- 迁移与风险：
  - `aos.status.msg` 等现有 `.proto` 需要**逐条翻译成 IDL**（机械工作，语义映射表见 `docs/07-idl-first-roadmap.md`）；
    翻译期间 protobuf 生成路径保留，二者并存直到 S3 收口。
  - protobuf 生态（跨语言生成、JSON 映射、gRPC）在消息层面不再自动可用；确需与 protobuf 服务互通时，
    在网关侧做一层 IDL↔protobuf 转换，而不是回退到信封。
  - 线格式与 D1 不兼容：跨版本互通需要双栈窗口（新老信封共存一个版本），这是已知成本。
- 验收：`dds_get_topic` 拿到的 `type_name` 是业务类型；`astra topic info` 不依赖 USER_DATA 也能显示类型；
  两个后端对同一 IDL 生成的类型可互通（按字段逐项校验）；`ctest` 全绿。

## D19 图查询与工具的可观测性分工（承接 D11）

- `topic list / info` 的**类型与端点**来自 DDS builtin topic（`DCPSPublication`/`DCPSSubscription`/`DCPSTopic`），
  这是 ROS 2 `rmw_get_topic_names_and_types` 的做法；D18 落地后 `type_name` 就是业务类型，不再需要 USER_DATA 兜底。
- **节点名 / pid / host** 不来自 DDS 图（DDS 里没有这两个概念），走 `/astra/discovery_info`，
  对应 ROS 2 的 `ros_discovery_info`。
- 过渡期（D18 未收口时）在端点 USER_DATA 里写 `astra:type=…;schema=…`，让工具先能看到业务类型。


- **状态：用户已明确决定（2026-12-05）**——protobuf 不再作为消息定义，全面改为 IDL。
  D18 由"建议方案"升级为"已确认方向"，S0–S5 按 docs/07-idl-first-roadmap.md 执行，并新增 S6（protobuf 退场）。

### D18.1 protobuf 退出面（已扫描，2026-12-05）

| 类别 | 位置 | 处置 |
|---|---|---|
| 消息定义与代码生成 | astra_idl（astra_gen 读 FileDescriptorSet）、astra_generate_messages | 由 IDL 生成器取代（S1） |
| 类型支持 | astra_typesupport（TypeSupport 持有 google::protobuf::Message） | 改为 schema 表 + 自有 CDR（S2） |
| 线协议 | astra_rmw 的单信封 WireMessage | 退场，每消息真实 DDS 类型（S3） |
| 上层 | astra_rcl、astra_rclcpp、astra_components、examples 的 CMake 依赖与包含 | 随 S3/S4 移除 |
| 参数 | astra_parameters | 参数值改为自有 value 类型（S6.1） |
| 构建与打包 | cmake/astra_protobuf.cmake、BUILD_DEPENDS 里的 libprotobuf-dev / protobuf-compiler、deb Depends 里的 libprotobuf32t64 | S6 归零 |

**S6 完成门槛**：grep -r "google/protobuf" --include=*.cc --include=*.hpp 在第三方之外为空；
整树 find_package(Protobuf) 只剩 vendored DDS 自身；astra-typesupport 的 deb Depends 不再出现 libprotobuf*。

---

## D20 默认后端切换为 Fast DDS（fastrtps）

**决定**：`ASTRA_RCL_DEFAULT_BACKEND_NAME` 从 `"cyclonedds"` 改为 **`"fastrtps"`**（`astra_rcl/include/astra/rcl/context.hpp`）。
Astra 的默认中间件因此是随树构建的 Fast DDS 2.14.7（`astra_fastdds`），Cyclone 后端保留为可选实现
（`ContextOptions::backend_name = "cyclonedds"`）。两个后端仍然逐字节互通（docs/design/astra_rmw_fastrtps_cpp.md §6.3）。

**理由**

1. **栈随树构建、无系统依赖**：`astra_fastdds` 把 fastcdr / foonathan_memory / fastdds 作为嵌套工程编进
   `<build>/third_party/fastdds`，distro 的 Fast DDS 版本不再决定运行时行为（docs/03 D15 的端口规划也随之简化）。
2. **图查询能力**：D19 要求"域内 topic/端点/participant 可枚举"。Cyclone 11.0.1 的 C API 没有跨进程图枚举
   （D11 记录的缺口），Fast DDS 可以用 participant 级 discovery 监听器补齐——四个查询在交付期全部实现
   （`astra_rmw_fastrtps_cpp` §3.6）。
3. **端点身份的表达力**：两个后端都能把业务类型/schema 放进端点 USER_DATA，因此"默认后端换掉"不会丢掉
   `astra topic list/info`、`astra node list` 的信息（格式统一为 `astra:type=<FQN>;schema=<32hex>`）。

**切换时发现的两个问题与处置**

1. **同进程、跨 participant 投递在 Fast DDS 下不工作（阻塞级，已修）**
   - 现象：`astra_rclcpp.intra_process.IntraProcessAndRemoteSubscriberBothReceiveExactlyOnce` 中，A 的 writer
     报 `current_count == 1`，B 的 reader `current_count == 0`，`take_next_sample()` 永远无数据；30 万次发送
     也无一到达。Cyclone 下同一用例通过。
   - 根因：Fast DDS 库默认 `intraprocess_delivery = INTRAPROCESS_FULL`，同进程的 reader 变成 writer 的
     **local reader**，样本走进程内捷径而不写线；该捷径在连续创建/销毁 participant 的序列下会失配。
   - 处置：`FastddsBackend::PrepareLibrarySettings()` 在 `Init()` 里显式设 `INTRAPROCESS_OFF`——进程内投递是
     `astra_rclcpp` 的职责（D14），rmw 后端只保留一条投递路径（线），`MatchedSubscriptions()` 因此只反映线上
     peer。新增 `astra_rmw_fastrtps_cpp.test_cross_participant` 把该不变量钉在 rmw 层（不依赖 rclcpp）。
2. **默认后端的功能缺口：图查询与端点身份（已补齐）**
   - 原状：`CountEndpoints / GetParticipants / GetEndpointInfo` 走 `kUnsupported`，`GetTopicNamesAndTypes`
     只有本 participant 的登记表，契约套件为这两条对本后端 `GTEST_SKIP`；`astra topic list/info`、`astra node list`
     在默认后端下会退化为"不支持"。
   - 处置：新增 `GraphCache`（participant 级 discovery 监听器 + 两张表）与 `endpoint_identity`（USER_DATA
     身份），四个查询全部实现，语义与 Cyclone 逐条对齐；契约套件的两条 `GTEST_SKIP` **删除**（三个后端都必须
     有图），`astra_rmw_fastrtps_cpp` §1.3 第 6 条（"暂不实现图查询"）随之作废。
   - 附带两条 Fast DDS 2.14.7 的实测约束与处置（SPDP dispose 缺失 → 对端 20 s 才消失；teardown 期 discovery
     dispatch 会打到正在销毁的 participant）：见 `docs/design/astra_rmw_fastrtps_cpp.md` §8.7。

**影响面**：`astra_rcl`（默认名）、`astra_rclcpp` 测试夹具（按默认名解析后端，不再钉死 Cyclone 路径）、
`astra_rmw_fastrtps_cpp`（本次补齐）、文档（本文、docs/design/astra_rclcpp.md §3 的默认值表述、
docs/design/astra_rmw_fastrtps_cpp.md §1.3/§3.6/§4.6/§7/§8.7）。

**验证**：`ctest` 中 `astra_rclcpp.intra_process`、`astra_rcl.log_sink`、`astra_rcl.c_consumer`、
`astra_rmw_fastrtps_cpp.*`（含 `cross_participant` 与 13 条合约用例）在默认后端 = `fastrtps` 下全部通过；
后端名可从 `astra_rclcpp` 的 `Context::rmw_implementation()` 读到（`astra_rclcpp.graph` 用例断言它等于
`ASTRA_RCL_DEFAULT_BACKEND_NAME`）。

## D21 S3 的兼容策略：双栈窗口，但不设切换开关

- 问题：S3 让话题变成真实 DDS 类型（D18），与信封路径的线格式不兼容。需要一个不破坏现有用法的过渡方式。
- **关键观察**：两条路径在代码里由**消息类型本身**区分，不需要任何运行时开关——
  用 protobuf 类型的 `create_publisher<ProtoT>` 走信封；用 IDL 生成类型的 `create_publisher<IdlT>` 走真实 DDS 类型。
  因此"双栈窗口"= 两套类型系统并存，而不是一个 swich 变量。
- 语义边界（必须写清）：**同一个 topic 上不允许混用两种类型系统**。它们的产品是不同 DDS 类型，本就不可互通；
  工具（`astra topic info`）看到的是 DDS 层的真实类型名，因此天然能区分。
- 窗口长度：一个版本。S5 把 examples 切到 IDL 并删 `.proto`；S6 删除 protobuf 与信封，窗口关闭。
- 不做的事：不实现"信封 ↔ 类型化"的在线互转网关（成本高、且会掩盖类型错误）；不保留 per-topic 的开关变量（类型即开关）。
- 验收：同一份构建里，protobuf demo 与 IDL demo 都能跑；`astra topic info` 对 typed topic 显示 IDL 全限定名；
  跨后端（Cyclone ↔ Fast DDS）在 typed topic 上逐字段互通。
---

## D22 protobuf 退场完成（2026-12-07，S6-2）

**决定**：栈里**只有一种消息定义**——IDL（`.idl` + XCDR1）。protobuf 路径（`.proto`、`protoc`、
`google::protobuf::Message`、`ProtobufTypeSupport`、`astra_gen`、`astra_generate_messages()`、
`cmake/astra_protobuf.cmake`、`astra::protobuf`）整体删除，不再保留"可选/遗留"开关。

**删了什么（逐项）**

| 位置 | 删除内容 |
| --- | --- |
| `astra_typesupport` | `include/astra/typesupport/protobuf_type_support.hpp`（`ProtobufTypeSupport` 模板全文）；`src/type_support.cc` 里 `delete static_cast<google::protobuf::Message*>(message)` 的默认释放路径；CMake 的 `astra_find_protobuf()` 与 `astra::protobuf` 链接 |
| `astra_rclcpp` | `type_support.hpp` 的 `<google/protobuf/message.h>` 包含、`HasStaticDescriptor` trait 与 TypeRegistry 回退分支；CMake 的 protobuf 依赖；`type_support_of<T>()` 的文档从"三个来源"改为"两个"（ADL 钩子 + IDL ops 表） |
| `astra_idl` | `astra_gen` 可执行文件、`src/{astra_gen,generate,codegen,schema_hash}.cc`、`include/astra/idl/{generator.hpp,detail/codegen.hpp,detail/schema_hash.hpp}`、`cmake/astra_generate_messages.cmake`、`test/proto/*.proto`、`test/golden/*.astra.hpp|.cc`、`test_{generate,schema_hash,gen_cli,integration}.cc`；CMake 里的 protobuf 分支与 `astra::protobuf` 私有依赖 |
| `cmake/` | `astra_protobuf.cmake`（`astra_find_protobuf()` + `astra_protobuf`/`astra::protobuf` 目标）；`astraConfig.cmake.in` 里 `astra_generate_messages.cmake` + `protoc` 探测 |
| `astra_tools` | 已无二进制对应的 C++ 参考实现层（`include/astra/tools/{cli,graph,output}.hpp`、`src/{cli,graph,output}.cc`）；模块不再有 C++ 库，只剩 Python 包、shim 与测试夹具 |
| `astra_components`/`astra_parameters` | 顶部的 `astra_find_protobuf()` / `astra_generate_messages` 守卫（改为 `astra_generate_idl_types`） |
| `packaging/` 的打包依赖表 | `BUILD_DEPENDS` 里的 `libprotobuf-dev` / `protobuf-compiler` 全部条目（该表已随 python 打包脚本退役；现在包间依赖只有 `packaging/cpack.cmake` 的 `astra_package_depends()` 表） |

**同一提交里的码器修复（S6-2 的 A 部分）**：`astra_typesupport` 的 IDL 码器原先**无法解码
`std::vector<bool>`**——`decode_sequence()` 用 `for (Element& element : value)` 逐元素写入，而
`std::vector<bool>::reference` 是代理类型，绑不到 `bool&`（编译错误）。这是码器缺陷，任何
`sequence<boolean>` 字段都会撞上，不只是参数事件。现在编解码两侧都按下标读写
（`value.resize(n); value[i] = element;`），`sequence<boolean>` 因此可用：`parameter_events.idl` 的
`bool_values` 从迁移期的临时写法 `sequence<octet>` 改回 `sequence<boolean>`，`MakeEventValue()` 的
0/1 映射（`WireBool()`）删除。线格式**没有变**：CDR 的 boolean 本来就是 1 个 octet。

**两条保持不变的边界（评审时容易误判，故写明）**

1. **`astra::typesupport::TypeSupport` 那个"多态类"没有删**：它不是 protobuf 专属物，而是 IDL 路径自己的
   类型擦除接口——`astra_rcl`、`astra_rmw`、`astra_rclcpp` 的公共头里 `TypeSupportPtr` 就是
   `std::shared_ptr<const TypeSupport>`，唯一实现是 `idl_type_support_bridge.hpp` 的 IDL 适配器。
   删掉它要同时改这三个模块（不在 S6-2 边界内），且换不来任何行为收益；D22 之后它只有 IDL 一个实现。
2. **生成头仍不加 `using TypeSupport = …` 别名**：S6a 移除该别名的原因（一个作用域只有一个
   `astra::typesupport::TypeSupport`，码器模板与擦除类同名）在 protobuf 退场后**依然成立**，
   所以"沙盒消失"不等于"要加回来"；重新加回只会让 `Publisher<IDL 类型>` 再次编译不出来。

**判据（验收命令）**

1. `grep -rn "google/protobuf" --include=*.cc --include=*.hpp --include=*.txt --include=*.cmake . | grep -v third_party`
   → 源码树为空（只有 `build*/`、`install*/` 这些**历史构建产物**里还有旧副本，不是源码）。
2. `find . -name "*.proto" | grep -v third_party` → 为空。唯一残留是 vendored 上游
   `astra_cyclonedds/third_party/cyclonedds/fuzz/fuzz_handshake/fuzz_handshake.proto`（Cyclone 自己的模糊测试输入，
   不是我们的消息）。
3. `find_package(Protobuf)` 在整树（第三方外）为 **0**：Cyclone 用 idlc，Fast DDS 不用 protobuf。
4. 全量 `ctest` 全绿；`ninja debs` 产出的 `astra-typesupport`/`astra-rclcpp` 的 `Depends` 里没有 `libprotobuf*`。

**对 API 的影响**：用户可见的消息定义语言只有 IDL；`astra_generate_messages()`、`astra_gen`、
`ProtobufTypeSupport<>`、`astra::protobuf` 目标、`TypeRegistry` 按 protobuf 全名回退查找都不存在了。
`TypeSupportPtr`、`MessageDeleter`、`TypeSupport::serialize/deserialize/matches` 的形状不变，
`MessageDeleter::destroy` 成为唯一的释放路径（没有"默认 delete"可回退）。

---

## D23 类型擦除类改名 `TypeSupportHandle`（2026-12-07，S6-3）

**决定**：`astra::typesupport::TypeSupport`（非模板、类型擦除的运行时接口）改名
`astra::typesupport::TypeSupportHandle`；`TypeSupportPtr` 的名字保留，定义变成
`std::shared_ptr<const TypeSupportHandle>`。**不**保留 `using TypeSupport = TypeSupportHandle;` 之类的兼容别名——
预发布，不留兼容层。

**理由（两条，都是命名层的，不改语义）**

1. **名字如实**：D22 之后这个类只剩 IDL 一个实现（`idl_type_support_bridge.hpp` 的适配器），叫
   `TypeSupport` 容易被读成"用户侧的编解码器"，而它实际是运行时持有的**擦除句柄**：`type_name` + `schema_hash`
   + `serialize/deserialize/create_message` 的 `void*` 接口。
2. **同名冲突彻底消失**：它与 IDL 路径的类模板 `astra::typesupport::TypeSupport<T>`（用户侧编解码器，名字**不动**）
   一直同名，靠"一个 TU 只含一个头"才没冲突——`idl_type_support.hpp` 曾用一条 `#error` 把这条限制写死。
   改名后两个名字分属两个事物，受限的 TU 隔离不再需要。

**影响**

| 面 | 影响 |
| --- | --- |
| `idl_type_support.hpp` | 针对同名冲突的 `#error` **删除**（它已不成立）；同一 TU 可以同时 include 两个头。用例 `astra_typesupport.type_support_handle_tu` 用一个 TU（两头部 + 桥头 + 生成类型）上的 `static_assert` 与"码器/适配器产出同一串字节"钉住这一点（`docs/design/astra_typesupport.md` §9.1） |
| 生成产物 | **字节不变**：`<stem>_type_support.cc` 与 `test/golden/idl/**` 只写模板名 `TypeSupport<T>`、`TypeSupportPtr` 与 `IdlTypeSupportOps`，从不提擦除类。golden 仍按 README 用 `idl_msgs_gen` 重新生成核对（本次 diff 为空） |
| 代码面 | `astra_typesupport`、`astra_rcl`、`astra_rmw`、`astra_rclcpp`、两个 rmw 后端、`astra_idl`（注释与生成契约说明）、`astra_tools` 夹具、`examples`。`astra_rclpy` 不涉及（Python 侧没有这个概念，只用到模板名） |
| 文档 | 本文件与 `docs/design/astra_{typesupport,rcl,rmw,rclcpp}.md`、`docs/08-type-model.md` §3.1 |

**与 D22 的关系（避免两处规则打架）**：D22 "两条保持不变的边界"的第 2 条（生成头仍不加
`using TypeSupport = …` 别名，因为"码器模板与擦除类同名"）**被本条取代**：那条理由已经不成立。别名仍然不加，
但理由是**不必要**——码器靠 ADL 钩子 `astra_idl_type_descriptor(const T*)` 取表，生成结构体保持纯数据聚合体
（`docs/08-type-model.md` §3.1）。D22 第 1 条（擦除类本身不删）仍然成立，它只是改了名字。

**判据（验收命令）**

1. `grep -rn "class TypeSupport\b" --include=*.hpp .`（排除 `third_party/`、`build*/`、`install*/`）
   → 只命中 `astra/typesupport/idl_type_support.hpp` 里的类模板。
2. `grep -rn "TypeSupportHandle" --include=*.hpp --include=*.cc` 覆盖 `astra_typesupport`、`astra_rcl`、
   `astra_rclcpp` 三个客户端模块、两个 rmw 后端与 golden。
3. `astra_typesupport.type_support_handle_tu` 通过（同 TU 双头部）；全量 `ctest` 全绿；`cmake --install` 成功，
   `install/bin` 仍只有 `astra`/`idl_msgs_gen`/`idlc`。


## D24 日志宏收敛为六个，ProgressName（进程名）进入默认行（2026-12-07）

- 背景：用户日志接口曾是「六个档位宏 + 一个具名变体」（`ALOG` 前缀再拼 `_NAMED` 后缀）。同一个概念有两种
  拼法，examples 与 astra_rclcpp 的示例都写成「给一个 logger 名、给一个 Kind，再流式拼消息」——而**行里
  从来没有那个名字**：默认行是「时间戳 [Level] 消息」，`examples/README.md` 里那段
  `[INFO] [subscriber_node]:` 也从来不是真实输出。文档与代码因此各说各话，用户既要猜该用哪种拼法，
  又拿不到他以为会有的「谁打的这条日志」。
- 决策：
  1. **宏集合收敛到 6 个**：`ALOGT/ALOGD/ALOGI/ALOGW/ALOGE/ALOGF`，一档一个名字，全部写默认 logger
     `"astra"`。具名变体连同注释与文档一起从树里删除。**六个宏是用户面**；`LogStream` 的 logger 名参数与
     `Logger::*` 作为**程序化**接口保留（astra_rcl 的 LogSink 桥要把后端 0..3 的标度映射成 `Kind`，
     还要给每个 DDS 后端一个 logger 名，kind 与名字都是运行时值，六个宏表达不了）。
     「恰好 6 个、且旧名字在树里为 0」由 CTest `astra_logging.macro_family` 机器守住，不靠评审记忆。
  2. **组件表**（本条的权威版本）：

     | Component     | Optional | Default  |
     |---------------|----------|----------|
     | Timestamp     | NO       | ENABLED  |
     | ProgressName  | YES      | ENABLED  |
     | Level         | NO       | ENABLED  |
     | Message       | NO       | ENABLED  |
     | File Context  | YES      | DISABLED |
     | Function Name | YES      | DISABLED |

     默认 pattern = `"{time} [{level}] [{progress_name}] {message}"`，即
     `2026-12-07 12:34:56.789 [INFO] [astra_example_publisher] Publishing: '...'`。
  3. **ProgressName = 进程名**，不是 logger 名：优先 `program_invocation_short_name`（`argv[0]` 的
     basename），其次 `/proc/self/exe` 的 basename，兜底 `"astra"`；`initialize()` 时解析一次并缓存，
     因此同一进程的每一行一致，而且没有逐行开销。**理由**：删掉具名变体后 examples 只剩默认 logger，
     若 ProgressName 取 logger 名就永远是 `"astra"`，没有信息量；取进程名则两进程 demo 一眼能看出
     `[astra_example_publisher]` / `[astra_example_subscriber]`，多个进程写同一个终端或同一个
     `FileSink` 时也能分清来源——这正是「默认 ENABLED」的设计意图。
  4. **占位符跟着组件表走**：新增 `{progress_name}`，删除 `{logger}`（logger 名不再是可渲染字段）。
     旧 pattern 在 `set_format_pattern` 处抛 `std::invalid_argument` 并列出 7 个可用占位符，不静默降级。
     `set_progress_name_enabled(false)` 关掉后该组件连同 `[...]` 一起消失（不留 `[]` 或双空格）。
  5. **`Node::get_logger()` 不删**（D17 的成果，程序化过滤/级别/API 句柄），但它不再是日志入口：
     examples 与 astra_rclcpp 示例一律写 `ALOGI << ...`。
- 与 D17 的关系：D17-rev1 把 printf 族收成一套流式接口，却保留了「具名变体」这第二种拼法，并把 logger 名
  写成示例里的日志入口。D24 是那一步的收尾——用户面真的只剩一套（6 个宏），「这条日志是谁打的」由进程名
  承担，logger 名退化为程序化句柄。D17/D17-rev1 的其它结论（枚举改名 `Kind`、Timestamp 硬性、
  默认级别 Trace、不提供 `RCLCPP_*` 同名宏）全部不变。
- 不做：不留具名变体的兼容别名/转发宏；不为 `{logger}` 留兼容占位符；不做运行时全局 context。
- 验收：`grep -n "#define ALOG" astra_logging/include/astra/logging/alog.hpp` → **6 行**；全树
  `.hpp/.cc/.md` 里旧宏名为 **0**（`astra_logging.macro_family`）；默认行形如
  `2026-12-07 12:34:56.789 [INFO] [astra_example_publisher] Publishing: '...'`；关掉 ProgressName 后形如
  `2026-12-07 12:34:56.789 [INFO] Publishing: '...'`；examples 两进程日志的进程名不同；全量 ctest 全绿、零警告。
