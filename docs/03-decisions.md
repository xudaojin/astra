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
  默认 shell 里 `find_package(fastrtps)` 得 0，加 `-DCMAKE_PREFIX_PATH=/opt/ros/jazzy` 得 1。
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
- 验收：ROS 2 示例把 `rclcpp::`→`astra::`、`RCLCPP_INFO`→`ALOGI`、消息类型换成 Astra 生成的类型后，**其余代码原样编译并两进程运行**。

## 待确认假设（用户尚未答复，已按推荐值执行）

1. 交付形态：先文档后代码，按 M0→M6 里程碑推进（当前 M0 完成、M1 进行中）。
2. DDS 后端顺序：先 Cyclone，Fast DDS 留设计+开关（见 D3）。
3. 线协议：单信封（见 D1）。
4. 头文件后缀：全部 .hpp（见 D4）。
5. 构建：顶层 CMake 超级构建（见 D5）。
6. 语言标准：C++17（系统默认 gcc 9.5 可用；不依赖 gcc 13/20 特性）。
7. 进程内通信：在 `astra_rclcpp` 层实现零拷贝直投，`astra_rcl` 只提供 executor/wait 支撑。
