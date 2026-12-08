# Astra 交付状态总览

> 这份文件回答三个问题：**现在有什么、它被验证到什么程度、还有什么没做**。
> 设计理由见 `docs/00-system-architecture.md` 与 `docs/03-decisions.md`；每个模块的契约见 `docs/design/<模块>.md`。

## 1. 一句话现状

一套**可构建、可测试、能在两个真实进程之间跨两种 DDS 实现收发的** Astra 中间件。
**默认中间件是 Fast DDS**（D20）；Cyclone DDS 同样完整可用、可随时切换。两个 DDS 栈都作为 vendored 子模块随树构建，不需要任何第三方前缀。
C ABI 运行时 + C++ 用户 API + 进程内零拷贝直投 + 参数系统 + 组件动态加载。
消息定义正在从 protobuf 迁往 **IDL**（D18）：IDL 生成器（C++/Python/注册表三方同源的 schema 表）与 schema 表驱动的 CDR 编解码已完成，
且与 Cyclone 的序列化**逐字节一致**；C++ 与 Python 客户端都能收发 IDL 类型，节点图心跳 `/astra/discovery_info` 也已是 IDL 类型（rclcpp 模块内再无 `.proto`）。剩余步骤是「examples 源码切换」与「protobuf 退场」（见 docs/07-idl-first-roadmap.md）。
17 个模块中 **17 个已实现并验证**（含 `astra_cyclonedds`、`astra_fastdds` 两个 vendored DDS 栈）；命令行工具 `astra_tools` 的数据源（DDS 图查询）已就绪，CLI 亦已交付：单一入口 `astra`（`astra topic …` / `astra node …`，Python，建在 astra_rclpy 上）。

规模：**142 个 CTest 用例**（双后端 + 图查询 + IDL 生成/编解码 + 124 个 common_interfaces 消息的 10 个包级套件），全量构建零警告，全量一轮全绿。

C++ 用户层已向 ROS 2 惯用法对齐（见 `docs/03-decisions.md` D17）：`class MyNode : public astra::Node`、
`Node::get_logger()`（程序化过滤句柄）、`ALOGI << ...`（六档流式宏，行里带进程名）、`create_publisher<T>("topic", 10)`、
`astra::spin(std::make_shared<MyNode>())`；这条路径有**可运行示例** `examples/src/publisher.cc` / `subscriber.cc` 与两进程 CTest 守着。

## 2. 一键复验

```bash
cd /home/waytous/workspace/astra
# 两个 DDS 栈随树构建（vendored），无需任何第三方前缀参数
./build.sh -j 16          # 只配置 + 构建（默认不跑测试）
./build.sh -t            # 加上全量 ctest（142 项）
./build.sh -p            # 再加打包：28 个 .deb 落到 build/distribution/（27 个模块/消息包 + 元包 astra）
./build.sh -t -p         # 测试通过后再出包
./build.sh -p --upload   # 出包并上传 apt 仓库（见 docs/05-packaging.md §4.1）

# 外部消费者视角（只用安装产物，不看源码）。安装前缀是 /opt/astra；
# 本机 /opt 不可写，所以装到一个同样布局的临时根：
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/tmp/astra-root/opt/astra   # 或直接用 deb 解包
cmake --install build
cmake -S examples/external_consumer -B /tmp/consumer -G Ninja \
      -DCMAKE_PREFIX_PATH=/tmp/astra-root/opt/astra
cmake --build /tmp/consumer
LD_LIBRARY_PATH=/tmp/astra-root/opt/astra/lib /tmp/consumer/listener & sleep 2
LD_LIBRARY_PATH=/tmp/astra-root/opt/astra/lib /tmp/consumer/talker
# 期望：talker: matched subscribers = 1 / listener: received 10 samples
```

## 3. 模块状态

| #  | 模块                         | 状态                                                                     | 验证证据                                                                                 | 设计文档                                      |
|----|----------------------------|------------------------------------------------------------------------|--------------------------------------------------------------------------------------|-------------------------------------------|
| 1  | `astra_rcutils`            | ✅ 完成                                                                   | 9 套件；ASAN+UBSAN 干净                                                                   | `docs/design/astra_rcutils.md`            |
| 2  | `astra_rcpputils`          | ✅ 完成                                                                   | 7 套件 / 43 用例                                                                         | `docs/design/astra_rcpputils.md`          |
| 3  | `astra_logging`            | ✅ 完成                                                                   | 8 套件 / 28 用例；ASAN+**TSan** 干净；10 次重复无 flake                                          | `docs/design/astra_logging.md`            |
| 4  | `astra_clock`              | ✅ 完成                                                                   | 5 套件 / 50 用例；ASAN+**TSan** 干净                                                        | `docs/design/astra_clock.md`              |
| 5  | `astra_idl`                | ✅ 完成                                                                   | 50 用例（含黄金文件、哈希确定性、ADL 钩子、安装包消费者）                                                     | `docs/design/astra_idl.md`                |
| 6  | `astra_typesupport`        | ✅ 完成                                                                   | 5 套件 / 39 用例                                                                         | `docs/design/astra_typesupport.md`        |
| 7  | `astra_rmw`                | ✅ 完成                                                                   | 6 套件（含图查询跨进程）；**后端契约套件 13 个参数化用例**（图查询 2 例；Fast DDS 端暂 skip）                                                            | `docs/design/astra_rmw.md`                |
| 8  | `astra_rmw_cyclonedds_cpp` | ✅ 完成                                                                   | 10 套件；契约套件 + **跨进程收发实测**                                                             | `docs/design/astra_rmw_cyclonedds_cpp.md` |
| 9  | `astra_rcl`                | ✅ 完成                                                                   | 9 套件 / 44 用例；**纯 C 消费者**；ABI 导出面自检                                                   | `docs/design/astra_rcl.md`                |
| 10 | `astra_rclcpp`             | ✅ 完成                                                                   | 72 个 CTest；零拷贝三条证据；两进程示例                                                             | `docs/design/astra_rclcpp.md`             |
| 11 | `astra_parameters`         | ✅ 完成                                                                   | 7 套件 / 52 用例；事件真实 DDS 断言；YAML 子集 24 正负例                                              | `docs/design/astra_parameters.md`         |
| 12 | `astra_components`         | ✅ 完成                                                                   | 2 套件 / 37 用例；5 个故障注入插件                                                               | `docs/design/astra_components.md`         |
| 13 | `astra_rmw_fastrtps_cpp`   | ✅ 完成（Fast DDS 由 `astra_fastdds` 随树提供） | 8 套件：契约套件 11 例 + **跨后端双向互通实测**（Cyclone→Fast、Fast→Cyclone，各 5 样本逐字段校验）+ **CDR 字节级对比** | `docs/design/astra_rmw_fastrtps_cpp.md`   |
| 14 | `astra_tools` | ✅ 完成（Python + astra_rclpy） | 5 个 CTest / 25 个 CLI 用例；含真进程 list/info/kill 与静态分层守卫 | 约束见 `docs/03-decisions.md` D11            |
| —  | `examples/`                | ✅ 完成                                                                   | talker/listener 两进程；`external_consumer` 安装包消费者                                       | `examples/README.md`                      |

## 4. 验证等级说明（重要，请按此判断可信度）

| 等级                   | 含义                          | 覆盖范围                                                               |
|----------------------|-----------------------------|--------------------------------------------------------------------|
| **A 独立复核**           | 我在干净构建目录重跑构建/测试，并额外做了它没做的检查 | 全量构建与 81 个用例、ASAN/UBSAN/TSan 抽查、安装包消费者、两进程实测、ABI 导出面、变异检查（LogSink） |
| **B 子代理自验 + 我抽查关键点** | 子代理跑通并给出日志，我复核了核心断言与边界      | 各模块内部实现细节、故障注入用例                                                   |
| **C 仅设计**            | 只有文档，无代码、无验证                | `astra_rmw_fastrtps_cpp`                                           |
| **D 未开始**            | 无文档、无代码                     | `astra_tools`                                                      |

变异检查指：故意破坏被测逻辑（例如把 rcl 的 LogSink 转发置空），确认相应用例**真的失败**，再恢复。
"测试通过"只有在它可能是假的时才需要这种检查。

## 5. 已知限制与未验证项

| 项               | 现状                                                                                       | 影响                                                           |
|-----------------|------------------------------------------------------------------------------------------|--------------------------------------------------------------|
| **图查询（发现）**     | ✅ **已解决**（D19）：Cyclone 后端用 DDS builtin topic（DCPSPublication/Subscription/Topic/Participant）实现真实跨进程图查询；`GetTopicNamesAndTypes` 的旧"只有本 participant"语义已翻转作废 | 业务类型/schema 在过渡期由端点 USER_DATA 携带；D18 落地后由真实 DDS 类型提供 |
| **Fast DDS teardown 竞态** | Fast DDS 2.14.7 的 participant 销毁与域共享接收线程存在竞态：偶发 SIGSEGV，或（若沿用无界 set_listener 默认值）teardown 无限等待 | 后端已收敛为「删 participant 前 1 s 有界摘 listener + 保留 discovery 缓存 + 用例 100 ms 稳定窗口」，105 项连续多轮全绿；根治需 patch vendored Fast DDS，未做（见 docs/design/astra_rmw_fastrtps_cpp.md §8.7） |
| **Debug 构建的 Cyclone 断言** | 契约套件 `SubscriptionQosIsHonoured` 请求 `best_effort + manual_by_topic liveliness`，Cyclone 11.0.1 在 `ddsi_hbcontrol.c:374` 断言 `wr->reliable`，**Debug 构建直接 abort**；RelWithDebInfo/Release（NDEBUG）不受影响 | vendored Cyclone 对合法 DDS 组合的内部假设；候选修法是 patch vendored Cyclone（非可靠 writer 跳过 liveliness 心跳）。**Release 下同样有隐患**：该组合可能不发 liveliness 心跳，订阅端会误判写者失联 |
| **Fast DDS 互通** | ✅ **已达成并实测**：两个方向跨进程互通各 5 样本逐字段一致；CDR 字节级对比相等（DDS 类型为手写 `TopicDataType`） | 无需开关：`astra_fastdds` 随树构建 |
| **参数服务**        | 只做本地参数 + 事件；无远程 get/set                                                                  | 分布式参数配置需自行扩展                                                 |
| **YAML**        | 只支持顶层 `key: value` 子集，嵌套/列表/锚点都会报错（明确报错，不静默忽略）                                           | 复杂配置文件需要转换                                                   |
| **安全性**         | 未实现 DDS Security                                                                         | 上车需另行评估                                                      |
| **跨进程测试**       | 依赖本机 DDS 发现（UDP/回环）；禁组播环境下会**失败**而不是跳过                                                   | 换环境需先验证发现可用                                                  |
| **组件卸载**        | 卸载组件时销毁实例并删注册，但 `dlopen` 句柄保留到容器析构（否则会跳进已解映射代码，实测 SIGSEGV）                               | 反复加载/卸载大量插件会累积映射                                             |
| **进程内直投**       | 默认关闭（`use_intra_process=false`），显式开启后该订阅**只听本进程**（D14）                                   | 需要跨进程的 topic 不要开直投                                           |

## 6. 建议的后续顺序

1. **Fast DDS 后端实现 + 跨后端互通测试**（唯一阻碍"两个后端互通"这条硬要求的项；环境已确认可用）。
2. `astra_tools`：先做 `topic echo`（自订阅即可，不受 D11 影响）、`doctor`（自检）；`topic list` 要么补 DDS 图查询，要么显式标注"
   进程内视图"。
3. 参数服务（远程 get/set）与参数持久化回写。
4. DDS Security / 组播受限环境下的部署验证。
5. `astra_tools` 的 `component` / `param` 子命令。

## 7. 文档导航

| 文档                                  | 内容                                                       |
|-------------------------------------|----------------------------------------------------------|
| `docs/00-system-architecture.md`    | 分层、依赖矩阵、错误模型、线程模型、QoS 语义、测试策略、扩展点                        |
| `docs/02-wire-protocol.md`          | 线协议：单信封 IDL、topic 命名、schema hash 算法、QoS→DDS 映射、版本演进、互通判据 |
| `docs/03-decisions.md`              | 16 条 ADR（含被推翻的旧结论与推翻理由）+ 待确认假设                           |
| `docs/01-module-design-template.md` | 模块设计文档的 8 节模板                                            |
| `docs/design/*.md`                  | 每个模块的详细设计（接口契约 / 内部结构 / 失败边界 / 扩展点 / 测试策略 / 验收命令）        |
| `README.md`（各模块）                    | 定位与职责；与设计文档不重复                                           |

## 8. 关于"这些文档可信吗"

- 每个模块的 **§3 对外接口契约**与代码里的公开符号一一对应（部分模块用脚本双向核对过）。
- 每个模块的 **§8 验收命令**都是可以直接粘贴执行的，不是示意。
- 被推翻过的结论都保留了原文与推翻理由（例如 D3 关于 Fast DDS 是否安装的判断、D16 的打包缺口），
  因为"我们曾经怎么想错的"比"我们现在的结论"更能帮助后来者。
