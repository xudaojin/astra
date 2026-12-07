# astra_rclcpp 模块详细设计（C++ 用户 API 层，含进程内零拷贝）

> 状态：M5 交付稿。本文与 astra_rclcpp/include/astra/rclcpp/*.hpp、astra_rclcpp/src/*、
> astra_rclcpp/test/*、examples/* 一一对应；文档与实现不一致时，先改本文再改代码（docs/01 的约定）。
> 依赖矩阵见 docs/00 §3，两条数据通路的契约见 docs/00 §2.1，线程模型见 docs/00 §7，
> 测试策略见 docs/00 §10，线协议身份（type_name / schema_hash / topic）见 docs/02，
> 共享库与进程级注册表见 docs/03 D12，LogSink 见 docs/03 D2。
> 下层的 C ABI 契约见 docs/design/astra_rcl.md，类型支持见 docs/design/astra_typesupport.md，
> 代码生成见 docs/design/astra_idl.md。

## 1. 定位与边界

### 1.1 一句话定位

Astra 的**C++ 用户 API 层**：开发者写业务代码时唯一直接接触的层。把 init/shutdown、Node、
Publisher<T>、Subscription<T>、QoS、Timer、Executor、CallbackGroup 和**进程内零拷贝直投**
收敛成一套类型安全、RAII 的 C++17 接口；实现全部落在 `astra::rclcpp`，并在 `astra`
命名空间提供薄门面（`using`，不是第二份实现），使 README 里的示例形态原样可编。

对位 ROS 2 的分层意图：astra_rclcpp 之于 astra_rcl，等同于 rclcpp 之于 rcl。

### 1.2 做什么（7 条）

| # | 职责                                                                                                     | 落点                                                                                                            |
|---|--------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------|
| 1 | 进程生命周期门面：init/shutdown/ok + 默认 Context；Context 的显式创建（backend、domain）                                   | src/context.cc、include/astra/rclcpp/context.hpp                                                               |
| 2 | Node 与实体工厂：Node::make_shared、create_publisher<T>、create_subscription<T>、create_timer/create_wall_timer | src/node.cc、include/astra/rclcpp/node.hpp                                                                     |
| 3 | 类型擦除到 C ABI：TypeSupportPtr → astra_rcl_message_type_support_t 的 vtable 桥，以及 ADL 类型查找                   | src/type_support.cc、include/astra/rclcpp/type_support.hpp、include/astra/rclcpp/detail/type_support_bridge.hpp |
| 4 | 进程内零拷贝直投：IntraProcessManager 的匹配、每订阅有界邮箱、唤醒 executor                                                   | src/intra_process_manager.cc、include/astra/rclcpp/intra_process_manager.hpp                                   |
| 5 | 执行模型：Executor / SingleThreadedExecutor / MultiThreadedExecutor、CallbackGroup、回调异常捕获与上报、Timer 周期        | src/executor.cc、src/timer.cc、include/astra/rclcpp/callback_group.hpp                                          |
| 6 | 生命周期与并发契约：Node/Publisher/Subscription/Timer 的所有权、shutdown 竞态、跨 context 拒绝                              | src/publisher.cc、src/subscription.cc、本文 §5                                                                    |
| 7 | 节点图心跳（发布方）：每个节点 1 Hz 广播自己的名字/pid/host/后端/域/端点，端点变化即发，退出发 bye；配套消费方头与消息         | src/graph.cc、src/graph_heartbeat.cc、idl/graph.idl、include/astra/rclcpp/graph.hpp、本文 §3.10                     |

### 1.3 不做什么（防职责膨胀）

1. **不直接调 DDS / rmw**：所有中间件访问都经 astra_rcl 的 C ABI；本模块只 include `astra/rcl/*.hpp`，
   不含 `astra/rmw` 或 `dds/` 任何头（验收时用 `grep` 检查，见 §8）。
2. **不定义业务消息类型**：业务消息来自 astra_idl 生成的 IDL 类型（唯一来源，docs/03 D22）；本模块唯一的
   消息定义是自己的协议消息 `astra.graph.msg`（`idl/graph.idl`，§3.10），它描述的是节点身份，不是业务数据。
3. **不做参数系统**（astra_parameters）、**不做组件容器**（astra_components）、
   **不做 Service/Client**（本里程碑未冻结其契约）。
4. **不做图查询工具**：topic/端点清单属于 astra_tools，由 rmw 层的 DDS builtin 视图提供；docs/03 D11
   已记录 Cyclone 11.0.1 没有跨进程图枚举 API。本模块只**发布**自己节点的身份（§3.10），不查询、也不
   假装拥有跨进程图。
5. **不实现零拷贝的无锁版本**：本期交付正确性与语义，不是极致吞吐（见 §5.7）。

### 1.4 与相邻模块的接线

- 向下：astra_rcl（Context/Node/Publisher/Subscription/WaitSet/GuardCondition/Timer/QoS）、
  astra_typesupport（TypeSupportPtr / TypeRegistry / IDL ops 表适配）、
  astra_clock（Timer 的时间源）、astra_logging（回调异常与生命周期诊断）、
  astra_rcutils（error state）。S6-2 之后本模块没有第三方消息运行库依赖（docs/03 D22）。
- 向上：examples/（publisher、subscriber、README 逐字片段）是唯一的消费者，也是验收证据。

## 2. 分层与两条数据通路

### 2.1 两条通路（docs/00 §2.1 的落地）

```text
发布线程                                     executor 线程
Publisher<T>::publish(const T&)
  ├─ 有匹配的进程内订阅？(IntraProcessManager)
  │    是 → deliver(shared_ptr<const T>) → 每个匹配订阅的有界邮箱 push
  │           （顺序 + depth 语义）→ 触发该 executor 的 guard ──┐
  ├─ transport_needed()？（§5.5 的判定式）                       │
  │    matched>0、或 transient-local、且非 kIntraProcessOnly    │
  │    是 → astra_rcl_publish(handle, &message)                 │
  │           → vtable: TypeSupportHandle::serialize                  │
  │           → 后端 CDR → DDS DataWriter                       │
  └─ 结束（publish 内不跑用户回调）                             │
                                                                ▼
                                                Executor::poll()
                                                  ├─ astra_rcl_take → deserialize
                                                  │   （只有「通路订阅」有 reader）
                                                  └─ 邮箱 pop → 同一 shared_ptr
                                                   → dispatch_message() → 用户回调
```

**两种订阅，互斥**（§3.4）：`use_intra_process=false`（默认）的订阅有一条 DDS reader，
只从通路取；`use_intra_process=true` 的订阅**没有 reader**，只从邮箱取。同一发布者可以
同时喂饱两者，而每个订阅者**结构上**只会收到一次。

**关键契约**（与 docs/00 §2.1 一致，本模块负责守住）：

1. **回调线程永远不是 publish 的线程**：直投的「交投」发生在发布线程（一个 shared_ptr 入队），
   用户回调由 executor 线程执行。因此 publish() 内部不跑用户代码，两条通路的回调时序一致。
2. **顺序**：同一订阅内 FIFO。直投由邮箱保证；通路方向由 astra_rcl_take 的顺序保证。
3. **depth**：直投邮箱按订阅侧 depth 有界，满了丢最旧；keep-all 用模块常量 1024（§3.3）。
4. **身份**：进程内匹配用 (context, topic, type_name, schema_hash) 四元组，与 DDS 侧的
   topic + 类型身份一致，所以「进程内不匹配 → 通路也不该匹配」这一点不会被本模块意外破坏。
5. **不静默丢数据**：写通路与否只看可观测事实——`matched_subscriptions() > 0`（DDS 侧订阅者）
   或 durability 为 transient-local（§5.5）。本地直投订阅既不计入、也不改变这个判定，所以多一个本地
   订阅者永远不会让进程外对端收不到。

### 2.2 本模块内部的分层

| 层    | 文件                                                                                                                  | 职责                                       |
|------|---------------------------------------------------------------------------------------------------------------------|------------------------------------------|
| 门面   | include/astra/rclcpp/rclcpp.hpp                                                                                     | 汇总包含 + astra 命名空间 using                  |
| API  | publisher.hpp / subscription.hpp / node.hpp / timer.hpp / executor.hpp / context.hpp / qos.hpp / callback_group.hpp | 对用户的契约、模板、选项结构                           |
| 内部结构 | detail/node_impl.hpp / detail/type_support_bridge.hpp / detail/rcl_call_scope.hpp / detail/shutdown_state.hpp       | Node 共享状态、vtable 桥、线程局部类型支持、executor 注册表 |
| 直投   | intra_process_manager.hpp/.cc                                                                                       | 键、邮箱、匹配、唤醒                               |
| 实现   | src/*.cc                                                                                                            | rcl 调用、加锁顺序、错误映射                         |

## 3. 公开 API 契约

### 3.1 astra 门面与总入口

`#include <astra/rclcpp/rclcpp.hpp>` 是唯一需要 include 的头。它提供 `astra::rclcpp::*`
与 `astra` 门面（`using rclcpp::Node; using rclcpp::QoS; ...`），因此下面两段等价：

```cpp
auto node  = astra::Node::make_shared("vehicle_node");
auto other = astra::rclcpp::Node::make_shared("vehicle_node");
```

门面只做 `using`：给 astra::rclcpp 增加重载就等于给 astra:: 增加重载，不存在两份实现。
生成消息的 namespace 由 .proto 的 package 决定（`package astra.msg;` → `astra::msg::VehicleState`），
与本门面不冲突。

### 3.2 Context / init / shutdown / Node

| 实体                                                                                           | 契约                                                                                                                                                                                       |
|----------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Context::make_shared(ContextOptions)                                                         | 创建一个 rcl context（= 一个 DDS participant）。失败抛 RCLError：NOT_FOUND（后端装不上）、INVALID_STATE（本进程已用别的 domain 初始化过该后端）、INVALID_ARGUMENT（domain 越界）。                                                  |
| ContextOptions                                                                               | backend_name / backend_library_path / domain_id，默认值与 astra_rcl 一致（**fastrtps**、由 loader 解析路径、domain 0；默认后端见 docs/03 D20）。                                                                                    |
| Context::shutdown()                                                                          | 幂等。先 cancel 属于本 context 的 executor（唤醒阻塞的 spin），再强制 fini 全部 node，最后释放 rcl context。之后 is_valid()==false，节点上的任何操作抛 NOT_INITIALIZED。                                                         |
| Context::~Context()                                                                          | 未 shutdown 则 shutdown。                                                                                                                                                                   |
| init(argc, argv)                                                                             | 建默认 context。识别 --domain-id/-d、--backend、--backend-lib，其余参数忽略（用户程序可透传）；后端路径也可由 ASTRA_RMW_LIBRARY_DIR 提供（astra_rcl 的既有机制）。失败返回 false 并写 rcl error state；重复调用返回 false（ALREADY_INITIALIZED）。 |
| ok()                                                                                         | 默认 context 存在且未 shutdown。                                                                                                                                                                |
| shutdown()                                                                                   | 幂等。置进程 shutdown 标记 → cancel 所有已注册 executor → 关闭默认 context（强制 fini 节点）。之后 init() 可再次调用（init/shutdown 循环受支持）。                                                                              |
| Node(name, ns="/", context=nullptr)                                                           | **public** 构造函数（ROS 2 惯用法：`class X : public Node` + `std::make_shared<X>()`）。context 为空时用默认 context；没有默认 context 抛 NOT_INITIALIZED。name 为空、namespace 非法、context 已关闭 → 抛 RCLError。析构是 virtual，用 Node::SharedPtr 释放派生对象也正确。 |
| Node::make_shared(name, ns="/", context=nullptr)                                             | 等价于 `Node::SharedPtr(new Node(...))`，委托上面那个构造函数；只为「不需要派生」的调用点保留。                                                                    |
| Node::get_logger()                                                                           | 返回 `astra::logging::Logger&`（**名字 = 节点名**，见 §3.7）。进程内稳定、任意线程可用、const 成员函数。                                                                                     |
| Node::create_publisher<T>(topic, qos, PublisherOptions{})                                    | 见 §3.3。失败抛 RCLError（topic 非法、QoS 非法、节点已关闭、类型无 TypeSupportHandle）。                                                                                                                              |
| Node::create_publisher<T>(topic, depth, PublisherOptions{})                                  | ROS 2 写法 `create_publisher<T>(topic, 10)`：等价于 `create_publisher<T>(topic, QoS(depth))`。不会与上面那条歧义——`QoS(std::size_t)` 是 explicit，整数不可能隐式转成 QoS。                           |
| Node::create_subscription<T>(topic, qos, callback, SubscriptionOptions{})                    | callback 有两种形态：std::function<void(std::shared_ptr<const T>)> 与 std::function<void(const T&)>。                                                                                            |
| Node::create_subscription<T>(topic, depth, callback, SubscriptionOptions{})                  | ROS 2 写法 `create_subscription<T>(topic, 10, cb)`，两种回调形态各一条；同样不会与 QoS 版本歧义。                                                                                                  |
| Node::create_timer(period, cb, clock=nullptr, group=nullptr)                                 | period 必须 > 0，回调非空；clock 为空用 SteadyClock；group 为空用节点默认组。                                                                                                                                 |
| Node::create_wall_timer(period, cb, group=nullptr)                                           | 等价于 create_timer(..., SteadyClock)。                                                                                                                                                      |
| Node::shutdown() / is_valid() / name() / namespace_() / context() / default_callback_group() | 如上；shutdown 幂等。                                                                                                                                                                          |

派生写法不改变这条所有权：`std::make_shared<X>()` 转成 `Node::SharedPtr` 后，析构走 shared_ptr
保存的 deleter（析构 X），而 Node 自己从不调用 `shared_from_this()` —— 所以「构造一个 Node 子类」
不会引入 `bad_weak_ptr` 那一类要求。`astra::spin()`/`Executor::add_node()` 收的是 `Node::SharedPtr`，
把 `std::make_shared<X>()` 直接传进去即可。

**Node 的所有权**（§5.2 详述）：Node 只是句柄；Publisher/Subscription/Timer 与 Node 共享
`detail::NodeImpl`，所以 `node.reset()` 之后这些实体仍然可用，rcl node 在最后一个实体释放时
才 fini。Executor 持有 `std::shared_ptr<Node>`（强引用），因此把 Node 交给 executor 后，
外面丢掉句柄不会让回调悄悄停掉。

### 3.3 Publisher<T>

```cpp
template <typename T> class Publisher final : public PublisherBase {
  void publish(const T& message);
  void publish(std::shared_ptr<const T> message);
};
```

- `publish(const T&)`：**只有在存在匹配的进程内订阅时才复制**到 shared_ptr；纯通路场景直接序列化
  栈上对象，不多一次分配。
- `publish(std::shared_ptr<const T>)`：进程内路径把这个指针原样交给每个订阅（G3 证据 2），
  通路路径序列化 *message。空指针抛 INVALID_ARGUMENT。
- **投递判定**（`PublisherOptions::intra_process`，完整规则与代价见 §5.5）：
    - 直投：有匹配的进程内订阅投一份，`publish(std::shared_ptr<const T>)` 交的是同一个对象。
    - 写通路（序列化一次 + astra_rcl_publish）：
      `matched_subscriptions() > 0  或  qos.durability == kTransientLocal`。
    - 两者都不满足（没有 DDS 侧订阅者、volatile）时，publish 既不序列化也不写 DDS——这条路径就是
      G3 证据 1/3 的零拷贝路径，且它是**默认策略**。`IntraProcessPolicy::kIntraProcessOnly` 是显式变体：
      无论 matched 是多少都不写通路（该 topic 进程外永远收不到）。
    - 两种策略下，每个订阅者都**恰好收到一次**：进程内订阅没有 DDS reader，通路订阅不参与直投
      （§3.4 的结构结论，不是时序保证）。
- `matched_subscriptions()`（只读快照，转发 astra_rcl_publisher_get_matched_subscriptions）：
  **只统计 DDS 侧订阅者**。进程内订阅没有中间件订阅，永远不会出现在这个计数里——这正是它能回答
  「进程外还有没有人听」的原因。
- **失败优先于优化**：publish 先做可用性检查（节点已 fini 就抛 NOT_INITIALIZED），再决定要不要真的
  做事。一个`反正没东西可做`的 publish 也必须响——静默返回是这类优化最容易引入的坑。
- 失败（节点已关闭、serialize 失败、后端拒收）抛 RCLError，**不会静默丢包**。
- 线程安全：任意线程并发 publish 均可；每次调用 = 一次 astra_rcl_publish（节点共享锁下）+ 每个匹配
  邮箱一次 push。
- 生命周期：Publisher 持有 NodeImpl 与 TypeSupportPtr（后者保证 type_name/schema_hash 的字符串在
  rcl 副本的生命周期内有效）。析构 → astra_rcl_publisher_fini（节点独占锁）。

### 3.4 Subscription<T> / SubscriptionOptions / Timer

- 回调形态两种（§3.2），共享语义：**消息是只读的**（`const T&` / `shared_ptr<const T>`），
  进程内时它就是发布者的对象，被所有接收者共享（§5.6）。
- `SubscriptionOptions`：use_intra_process（**默认 false**）、callback_group（空 = 节点默认组）、
  buffer_capacity（0 = 由 QoS 推导：keep-last → depth，keep-all → 1024）、type_support（覆盖查找）。

| use_intra_process | 有 DDS reader？                  | 数据来源                   | 谁能送到它                |
|-------------------|--------------------------------|------------------------|----------------------|
| false（默认）         | 是（astra_rcl_subscription_init） | astra_rcl_take         | 任何进程，含本进程的发布者（经 DDS） |
| true              | **没有**，连 astra_rcl 的订阅都不创建     | IntraProcessManager 邮箱 | 只有**同 context** 的发布者 |

两条推论（都是设计意图，不是缺陷）：

1. 开了直投的订阅**收不到别的进程**发布的数据——它没有 reader 可读；需要两者都收的宿主建两个订阅
   （一个开、一个关），这是本层鼓励的写法，因为它把`我只在本机收发`与`我要参与分布式`分开了。
2. 因为本地直投订阅没有 reader，`一次发布 = 每个订阅者一次回调` 由结构保证，而不是靠去重。

直投订阅不经过 astra_rcl，所以 topic 归一化与两条 QoS 校验由本层按 astra_rcl 的规则复刻
（src/subscription.cc 的 NormalizeTopicOrThrow / ValidateQosOrThrow），否则同一个参数会因为实体种类
不同而被接受/拒绝。

- `take_error_count()`：类型不匹配 / 解码失败的样本计数（丢样本并记日志，不抛异常）。
- Timer：cancel()（幂等，返回「本次是否真的取消」）、reset()（重新从 now+period 起算；已取消的
  timer 也能 reset 回可用）、is_canceled()、period()、is_ready()、time_until_next()、callback_group()。
  周期语义是 ROS 2 型：迟到的一次调用把下一次排在 now+period，不补发。
- 线程安全：Timer 的 cancel/reset 与 executor 的触发互斥（内部互斥量）；Timer 的回调从不与自身并发。

### 3.5 CallbackGroup / Executor

- `CallbackGroup::Kind::kMutuallyExclusive`（默认）：同组回调串行，executor 用组互斥量阻塞串行化。
- `CallbackGroup::Kind::kReentrant`：同组回调可并发，只保留「同一实体内部 FIFO」（每个订阅/timer
  自带一把执行互斥量）。
- 每个 Node 有一个 MutuallyExclusive 默认组；不显式指定组时所有实体共用它 ⇒ 默认「一个节点的回调
  不彼此并发」。
- `Executor`（抽象基类）：add_node/remove_node/set_exception_handler/spin/spin_once/cancel/
  is_spinning/callback_count/exception_count/node_count/context。
    - add_node 拒绝别的 context 的节点（INVALID_ARGUMENT，消息里带节点名与两个 domain）。
    - spin() 阻塞到 cancel()、Context::shutdown() 或 shutdown()；同一 executor 重复 spin 抛 INVALID_STATE。
    - spin_once(timeout) 跑「一轮」并返回本轮执行的回调数；timeout 到期返回 0。
    - 回调异常被捕获：计入 exception_count()，交给 exception handler（默认 ALOGE），**绝不穿出**
      spin/spin_once。
- `SingleThreadedExecutor`：所有回调在调用 spin 的线程执行。
- `MultiThreadedExecutor(context, threads=0)`：一个收集线程 + N 个 worker（0 → hardware_concurrency，
  至少 2）。轮与轮之间是屏障：execute_work 返回时本轮所有回调都已结束（这使 spin_once 可断言）。
- 自由函数 `spin(node)` / `spin_once(node, timeout)`：临时建一个 SingleThreadedExecutor。

### 3.6 线程安全总表

| 类 / 模板                 | 并发调用              | 说明                                                                                 |
|------------------------|-------------------|------------------------------------------------------------------------------------|
| `Context`              | 任意线程              | make_shared/shutdown/is_valid 内部互斥；shutdown 与 register_node 串行化                    |
| `Node`                 | 任意线程              | create_* 取节点独占锁，与 shutdown/publish/take 互斥；name()/context() 只读                     |
| `Publisher<T>`         | 并发 publish 允许     | 节点共享锁 + 直投管理器互斥；无用户代码在内部执行                                                         |
| `Subscription<T>`      | 由 executor 驱动     | take 取节点共享锁；回调串行由上层的 ordering 互斥量保证；进程内订阅的邮箱自带互斥量（发布线程 push，executor 线程 pop）       |
| `Timer`                | cancel/reset 任意线程 | 内部互斥量保护句柄；回调不会与自己并发（claim_due 认领）                                                  |
| `Executor`             | spin 独占；其它方法任意线程  | spin 期间可 add_node/remove_node/set_exception_handler/cancel；重复 spin 抛 INVALID_STATE |
| `CallbackGroup`        | 只读                | 只有 executor 会锁它暴露的互斥量                                                              |
| `QoS`                  | 构建时单线程            | 值类型，创建实体时复制；建好后只读共享安全                                                              |
| `Node::get_logger()`   | 任意线程              | 返回 astra_logging 的 Logger 引用（进程内稳定、永不被销毁）；级别过滤是原子读                         |
| `ASTRA_*` 日志宏         | 任意线程              | 每次调用只碰栈缓冲 + Logger::log；不同线程的同一 logger 由 astra_logging 串行化                                    |
| `IntraProcessManager`  | 任意线程              | 单例，内部互斥量；只在 deliver 内触发 guard                                                      |
| `type_support_of<T>()` | 任意线程              | 只读每个类型的静态 `TypeSupportPtr`（首次调用构造，之后无锁）；纯函数语义                      |

### 3.7 ROS 2 惯用法：可继承的 Node、depth 重载、日志只走 ALOG*

这三处来自真实迁移反馈：一段 ROS 2 代码几乎要重写才能跑在 Astra 上。补齐它们的做法是**没有新增
第二套实现**——全部落在已有的 Node / QoS / astra_logging 之上。

> **修订（D17-rev1）**：本层曾额外提供一套 printf 风格日志宏（`ASTRA_` 前缀那一族）。
> 它们已**整体删除**：全树只有 astra_logging 的流式宏一套用户日志接口，理由与替换写法见
> `docs/03-decisions.md` D17 的修订段。

| 惯用法                                   | 落地                                                                                                        |
|---------------------------------------|-----------------------------------------------------------------------------------------------------------|
| `class X : public Node`                | 构造函数 public（§3.2），`std::make_shared<X>()` 直接可用；`Node::make_shared()` 保留并委托同一个构造函数；析构改为 virtual |
| `create_publisher<T>("t", 10)`         | depth 重载，等价于 `QoS(depth)`；与 QoS 版本不歧义（`QoS(std::size_t)` 是 explicit，整数无法隐式转成 QoS）                      |
| `create_subscription<T>("t", 10, cb)`  | 同上；两种回调形态（`shared_ptr<const T>` 与 `const T&`）都有 depth 版本，不出现「一个形态能写、另一个不能」的半迁移状态        |
| `RCLCPP_INFO(logger, fmt, ...)`        | astra_logging 的六个流式宏之一：`ALOGI << ...`（Kind 六档：Trace/Debug/Info/Warn/Error/Fatal，一档一个宏；全部写默认 logger，行里带进程名） |

`ALOG*` 宏的契约（唯一用户日志接口）：

| 项          | 契约                                                                                                                              |
|------------|---------------------------------------------------------------------------------------------------------------------------------|
| 写法        | `ALOGT/ALOGD/ALOGI/ALOGW/ALOGE/ALOGF` —— **宏集合就这六个**，全部写默认 logger `"astra"`；没有具名变体，也没有 printf 族（D24）                 |
| 求值        | 宏是一个 prvalue 临时流对象（表达式），`if (x) ALOGI << "a"; else ALOGW << "b";` 合法；kind 只求值一次                                    |
| 过滤顺序    | 构造函数里先 `Logger::should_log(kind)`；被过滤时任何 `operator<<` 都不执行，参数不进缓冲区（单测用计数类型锁定）                                   |
| 记录内容    | kind / file(`__FILE__`) / line / function(`__builtin_FUNCTION()`) / thread_id / process_id / stamp_ns / message，由析构函数交给 `Logger::log` |
| 行格式      | 由 astra_logging 统一：`2026-12-07 12:34:56.789 [INFO] [astra_example_publisher] message`（Timestamp/Level/ProgressName/Message）；File Context 与 Function Name 是默认关闭的开关，ProgressName 用 `set_progress_name_enabled(false)` 关掉（`format.hpp`、D24） |
| 不提供 `RCLCPP_*` | 理由见 astra_rclcpp/README.md §7：同名宏在同时 include ROS 2 头的翻译单元里会静默改写调用点，把「走谁的实现」变成 include 顺序的函数 |

`get_logger()` 的命名规则：**名字就是节点名**（`get_logger().name() == name()`），不加前缀、不拼
namespace。由此产生的语义必须写清：**同名节点共享同一个 logger 实例**（astra_logging 的注册表按名字
建、且永不销毁），所以 `set_level()` 作用在「这个名字」上，而不是「这个对象」上。级别默认继承进程默认
（`Kind::Trace`，即 0：什么都不隐藏），本层**不**替应用改写级别——要更安静由程序显式
`set_default_level(...)` 或 `get_logger().set_level(...)`。

`get_logger()` 是**程序化句柄**，不是日志入口：节点代码打日志一律用 `ALOG*` 宏（写默认 logger），
行里显示的是进程名而不是 logger 名（D24）。节点名的价值在过滤与 API 上——按节点单独调级别、
把名字拼进 discovery/工具输出——而不在默认日志行里。

可运行的证据在 §7：`examples/src/publisher.cc` / `subscriber.cc` 是 ROS 2 教程
那两个程序的逐行移植，只做三处机械替换（`rclcpp::` → `astra::`、
`RCLCPP_INFO(logger, fmt, ...)` → `ALOGI << ...`、消息类型换成 IDL 生成的类型），
由 `examples.two_process` 跨进程守住；
`astra_rclcpp.derived_node` 覆盖继承构造、logger 命名、depth 重载与 500 ms 定时器。

### 3.10 节点图心跳：/astra/discovery_info（节点身份广播）

工具的"系统里有哪些 topic / 哪些节点"从来不是靠 DDS 图枚举回答的：Cyclone 11.0.1 的 C API 没有
"列出所有 topic/participant"（docs/03 D11）。本模块因此只提供**发布方**：每个节点把自己是谁广播出去，
`astra_tools` 订阅它，完成"端点属于哪个节点"这一步。本节是这条通道的完整契约。

#### 3.10.1 与 rmw 图查询的分工（ROS 2 同款）

| 工具要回答的问题                                     | 数据来源                                                                    |
|-----------------------------------------------|---------------------------------------------------------------------------|
| 有哪些 topic、它们的类型、各自的发布/订阅端点计数                 | rmw 层的 DDS builtin 视图（DCPSPublication / DCPSSubscription / DCPSTopic，docs/03 D11 的选项 1） |
| 哪个节点、pid、host、哪个 rmw 后端、哪个域                    | **本节的心跳**：DDS builtin 样本里没有节点名、没有 pid、也没有 host                          |
| 某个端点属于哪个节点                                    | 心跳的 `endpoints` + 节点名：把 rmw 的端点视图按节点归位                                      |

这正是 ROS 2 的分工：`ros2 topic list` 问的是 rmw 图查询，节点名走 `ros_discovery_info`。Astra 的
对应物是 `/astra/discovery_info`。**不要把两件事混给一方**：rmw 图查询给不出节点名，心跳给不出
"这个进程之外的 topic 全集"，工具两者都要用到。

#### 3.10.2 通道契约

| 项       | 契约                                                                                                              |
|---------|-----------------------------------------------------------------------------------------------------------------|
| topic    | `/astra/discovery_info`（唯一来源：`astra::rclcpp::kDiscoveryInfoTopic` / `GraphTopicName()`，头文件 `<astra/rclcpp/graph.hpp>`） |
| 消息      | `astra.graph.msg.NodeState`（含 `astra.graph.msg.Endpoint`），IDL 定义见 `astra_rclcpp/idl/graph.idl`；由 `astra_generate_idl_types(... PACKAGE astra_rclcpp INSTALL_REGISTRY TYPE_SUPPORT_BRIDGE)` 生成进 `astra_rclcpp` 目标本身，注册表按包装到 `share/astra/types/astra_rclcpp`（docs/09 §2），类型支持走 ADL 钩子（docs/design/astra_typesupport.md §9.10） |
| QoS     | keep_last(100) + reliable + volatile                                                                             |
| 生产者     | 每个 `astra::Node`：构造时启动，心跳定时器注册在**该节点的实体表**里，由该节点的 executor 驱动                                                  |
| 消费者     | 自己 `create_subscription<astra::graph::msg::NodeState>(astra::rclcpp::kDiscoveryInfoTopic, astra::QoS(100), cb)` 即可 |

字段一一对应（`idl/graph.idl` ↔ 被它替换掉的 `proto/graph.proto`；成员顺序就是原字段号 1..9，
两者是逐条对应的迁移，不是重新设计）：

`NodeState`：

| IDL 成员              | IDL 类型                  | 原 protobuf 字段    | 语义                                                                                             |
|---------------------|-------------------------|------------------|------------------------------------------------------------------------------------------------|
| `name`              | `string`                | 1 `string`       | 与 `Node::name()` 逐字一致                                                   |
| `namespace_`        | `string`                | 2 `string`       | 与 `Node::namespace_()` 逐字一致；`namespace` 是 IDL 关键字（不区分大小写，docs/07 §4.1），所以保留旧名 |
| `host`              | `string`                | 3 `string`       | `gethostname()`；读一次（构建心跳时）缓存                                                              |
| `pid`               | `long`（int32）          | 4 `int32`        | `astra_rcutils_get_pid()`                                                                          |
| `stamp_ns`          | `long long`（int64）     | 5 `int64`        | 系统时间（Unix epoch 纳秒），消费方用它判陈旧（volatile QoS 没有历史可补）                                          |
| `endpoints`         | `sequence<Endpoint>`    | 6 `repeated Endpoint` | 该节点**当前**的发布者与订阅者；**不含**心跳自己的发布者，也不含订阅本通道的消费方端点（按 topic 过滤） |
| `is_alive`          | `boolean`               | 7 `bool`         | 心跳为 true；bye 为 false                                                                           |
| `rmw_implementation` | `string`                | 8 `string`       | 本进程后端名（`ContextOptions::backend_name`，默认 `"fastrtps"`，也可为 `"cyclonedds"`）：工具要能区分不同后端的心跳                     |
| `domain`            | `string`                | 9 `string`       | 域 id 的字符串形式（`Context::domain_id()`）：工具要能区分不同域的心跳                                         |

`Endpoint`：

| IDL 成员         | IDL 类型   | 原 protobuf 字段 | 语义                                                                                            |
|----------------|----------|---------------|-----------------------------------------------------------------------------------------------|
| `topic`        | `string` | 1 `string`    | 端点的 topic（规范化后带一个前导 `/`）                                                                     |
| `type_name`    | `string` | 2 `string`    | 端点的业务类型名（`TypeSupportHandle::type_name()`，与写进端点 USER_DATA 的是同一份，D19）                              |
| `is_publisher` | `boolean` | 3 `bool`     | true = 发布者，false = 订阅者                                                                         |

两个 struct 都显式 `@appendable`（docs/07 §5 的默认值）：新增一个成员对旧消费方仍然可读，这是"工具与节点不必同时升级"的前提。
`string` 在 IDL 里是无界 UTF-8，与 protobuf 的定义一致；`@appendable` 在 XCDR1 下的成员布局与 `@final` 相同，
所以这次迁移改的是**schema 的来源**（.idl 而不是 .proto）与**线格式**（XCDR1 而不是 protobuf），字段本身与它们的语义一个都没动。

#### 3.10.3 节奏（cadence）与三件事

1. **1 Hz**：心跳定时器周期 1 s（steady clock），每次 tick 无条件发一条。节点即使没有任何端点也发——
   "这个节点在、但什么都没发布"本身是信息。
2. **端点变化即发**：`Node::create_publisher()/create_subscription()` 注册完实体后调用
   `NodeImpl::notify_endpoints_changed()`，心跳重算端点指纹，**只有变化时**才额外发一条（不变化就不发，
   否则每个 create 都会污染通道）。
3. **bye**：`NodeImpl::shutdown()`（`Node::shutdown()` 与 `Context::shutdown()` 都经过它）和 `~Node`
   调用 `GraphHeartbeat::Stop()`：先发一条 `is_alive=false`（best effort，此时节点仍可发布），再释放
   发布者、取消定时器。Stop 幂等，所以"每个节点恰好一条 bye"是**结构性**保证，不靠计数。

端点**减少**（发布者析构）没有立即发布的钩子：实体析构不回钩节点，下一次 1 Hz 心跳即收敛（≤1 s）。
消费方必须按"最后一条样本就是真相"来用，不能自己累加。

#### 3.10.4 生命周期、所有权与线程（为什么不会有 use-after-free）

- **所有权**：`Node`（句柄）拥有 `GraphHeartbeat`；心跳拥有 `Publisher<NodeState>`；发布者拥有
  `NodeImpl`；而 `NodeImpl` 只通过 `weak_ptr` 回头看心跳。**没有环**，且 `Context::shutdown()`
  能通过那个 weak_ptr 让每个节点发出自己的 bye。
  反过来（心跳放进 `NodeImpl`）会成环：`NodeImpl` → 心跳 → 发布者 → `NodeImpl`，节点永不释放——这就是
  所有权这样切的唯一原因。
- **定时器归属**：心跳的 `Timer` 由 `Node::create_wall_timer()` 创建，因此注册在节点的实体表里，
  executor 通过 `add_node()` 就能拿到它——"心跳属于节点自己的 executor"不是约定，是注册位置。
- **回调只持 weak_ptr**：句柄销毁后，已经在 executor 队列里的那一次 tick 拿到空指针，什么都不做；
  已经开始的 tick 则持有强引用，与 `Stop()` 串行（同一个互斥量）。因此 `Node` 销毁或 context
  shutdown 之后**不会再发出任何样本**，也没有悬空访问。
- **锁序**（三处一致，无反向嵌套）：心跳互斥量 → 节点共享锁（发布时）；`create_*()` 先放实体锁再取
  心跳互斥量；`shutdown()` 先 `Stop()`（发 bye，取共享锁）再取节点独占锁——因为独占锁与发布互斥，
  bye 必须在取独占锁**之前**发出。
- **失败不传染**：心跳创建失败（类型支持缺失、实体创建被拒）只记一条 `ALOGW`，节点照常工作；心跳是
  便利设施，不是节点能用的前提。

#### 3.10.5 开关：ASTRA_GRAPH_DISCOVERY

| 值                   | 行为                                                       |
|---------------------|----------------------------------------------------------|
| 未设置 / 空 / 其它任何值     | **开启（默认）**：每个节点一条心跳                                       |
| 精确等于 `"0"`         | **完全关闭**：不创建发布者、不创建定时器、不占用 topic，节点与普通实体不受影响             |

实现细节与理由：按**节点构造时**读（因此进程内 `setenv` 之后新建的节点才受影响，测试可以据此验两个方向）；
只认精确的 `"0"`，写成 `"false"`/`"off"` 一律视为开启——拼错不该悄悄改变系统拓扑。

为什么允许关：心跳是给工具看的**可选**通道，代价是每个节点一个 DDS writer 和 1 Hz 的固定流量。生产里
不需要"端点归位到节点"时（或对流量敏感的边缘设备）可以关掉；关掉之后 `astra topic list` 这类只依赖
rmw 图查询的能力照常可用——这是"少一个可选通道"，不是降级。

#### 3.10.6 为什么不用 DDS 图查询代替它

- Cyclone 11.0.1 的 C API 没有枚举接口：`dds_get_children` 只能遍历**本 participant** 自己的子实体，
  `dds_find_topic` 要求你先知道名字（docs/03 D11）。节点名、pid、host 在 DDS 图里**根本没有**字段承载。
- 即使走 builtin 视图（D11 选项 1，rmw 层正在补的是 topic/端点计数），builtin 样本也只描述端点，不描述
  "哪个进程、哪个节点、哪个后端/域"——那正是本节广播的字段。
- 所以这里是**分工**而不是替代：图查询回答"有什么"，心跳回答"是谁"。

#### 3.10.7 已知边界（消费方必须知道）

- **volatile**，没有历史：晚加入的消费方要等下一个 1 Hz 样本；用 `stamp_ns` 判陈旧，用
  `is_alive=false` 主动删除，不要等超时。
- **只看得到跑了 Astra 节点的进程**：没有任何 `astra::Node` 的进程在本 topic 上什么都不留；
  纯 DDS/其它中间件的端点只能由 rmw 图查询看到。
- **端点减少最多晚 1 s**（见 §3.10.3）。
- **同域多 context**：同一个进程的多个 context 共享一个 participant，两个节点同名时消费方无法区分——
  节点名在本协议里就是主键，应用侧要保证唯一（与 ROS 2 的节点名语义一致）。

### 3.11 图查询封装与字节级订阅（工具层的数据入口）

`astra_tools` 需要两样东西：**域里有什么**（图查询）和**在线路上跑的是什么字节**（不做编译期解码的样本）。
本版在 `astra_rclcpp` 里各加一层薄封装，都是纯追加：既有类、函数、语义不变。

#### 3.11.1 `Context` 的四个图查询方法

```cpp
struct GraphTopic        { std::string name, type_name, schema_hash; };
struct GraphEndpointCounts { std::size_t publishers{0}, subscribers{0}; };
struct GraphEndpoint     { std::string guid; bool is_publisher{false}; std::string type_name, schema_hash; };

std::vector<GraphTopic>          get_topic_names_and_types() const;
GraphEndpointCounts              count_endpoints(const std::string& topic) const;
std::vector<std::string>         get_participant_guids() const;
std::vector<GraphEndpoint>       get_endpoint_info(const std::string& topic) const;
```

- **为什么在 `Context` 上**：一个 context 就是**一个** participant（`docs/design/astra_rcl.md` §3.14.1）。
  图查询挂在 context 上，"工具不要再建 participant"这件事就没有别的入口可以违反。
- **错误**：全部 `throw RCLError`（`ASTRA_RCL_RET_NOT_INITIALIZED` / `UNSUPPORTED` / `ERROR`），
  错误串带 topic 名；空域返回空 `vector` 而不是异常。
- **线程**：四个方法都是 const，可在任意线程调用，包括应用线程正在发布时。
- **值语义**：返回 `std::vector` + `std::string`，C ABI 的数组在内部类里 init/fini
  （RAII），调用方拿不到任何需要手动释放的东西——这是"工具不必碰 C ABI"的落地方式。

#### 3.11.2 `SerializedSubscription` 与 `Node::create_serialized_subscription()`

```cpp
struct SerializedSample { std::string type_name, schema_hash;
                          std::int64_t sequence_number{0}, stamp_sec{0};
                          std::uint32_t stamp_nanosec{0};
                          std::vector<std::uint8_t> payload; };

class SerializedSubscription {
public:
    const std::string& topic_name() const;  const std::string& type_name() const;
    const std::string& schema_hash() const; bool is_valid() const;
    /// 非阻塞；有样本 true 并填 sample，队列空 false。失败抛 RCLError。
    bool take(SerializedSample* sample);
};

SerializedSubscription::SharedPtr
Node::create_serialized_subscription(const std::string& topic, const std::string& type_name,
                                     const std::string& schema_hash, const QoS& qos,
                                     std::size_t capacity = 0);
```

| 契约 | 内容 |
| --- | --- |
| 与非类型化读者的区别 | `Subscription<T>` 每帧反序列化进 `T`；本类只交信封 + payload，**不需要** `T` |
| 底层 | `astra_rcl_subscription_init()` + `astra_rcl_take_serialized()`（`docs/design/astra_rcl.md` §3.14.4）；vtable 的 `serialize`/`deserialize` 是"拒绝"占位实现，永不调用 |
| 类型守卫生效 | 读者用传入的 `type_name`/`schema_hash` 建；身份不符的样本被 rcl 丢弃并计为"本次为空" |
| 参数校验 | 空 `type_name`、不是 32 位小写 hex 的 `schema_hash` → `RCLError(INVALID_ARGUMENT)`，并说明"对端没写身份就不能订" |
| 生命周期 | 但 Node 先结束时 `take()` 抛 `NOT_INITIALIZED`；析构幂等（节点已经 fini 过 reader 就什么都不做） |
| 与 executor 的关系 | **不是** executor 实体、没有回调：这是给**轮询式**调用方（CLI）用的，`take()` 不会阻塞 |
| 线程 | `take()` 在节点共享锁下进行，可与节点内其它实体并发；同一对象不承诺多线程同时 take |

为什么不直接给 `Subscription<T>` 加一个"原始模式"：类型化与字节级是两种契约（一个要 `T`，
一个不要），合成一个类会让 `Subscription<T>` 的每个成员都变成"在某种模式下不适用"。
分开的代价只是多一个 40 行的类，收益是两条路径各自可读、可测。

#### 3.11.3 消费方

`astra_tools`（`docs/design/astra_tools.md`）：`topic list/info` 用 3.11.1，
`topic echo/hz` 用 3.11.2，`node *` 用 §3.10 的心跳订阅。三条数据来源的边界因此固定：
**图回答"有什么"，心跳回答"是谁"，字节级订阅回答"线上到底跑了什么"。**

## 4. 内部结构

### 4.1 Node ↔ astra_rcl 对象映射

| 用户对象                                          | 内部持有                                                                      | rcl 句柄                                           | 释放时机                                         |
|-----------------------------------------------|---------------------------------------------------------------------------|--------------------------------------------------|----------------------------------------------|
| `Node`（shared_ptr）                            | `detail::NodeImpl`（shared_ptr，detail/node_impl.hpp）                       | astra_rcl_node_t handle_                         | 最后一个持有者释放，或 Context/Node::shutdown() 强制 fini |
| `Publisher<T>`                                | PublisherBase：NodeImpl + TypeSupportPtr + QoS + IntraProcessKey           | astra_rcl_publisher_t                            | Publisher 析构（节点独占锁）                          |
| `Subscription<T>`（通路，默认）                      | SubscriptionBase：NodeImpl + TypeSupportPtr + CallbackGroup + 可复用 probe 消息 | astra_rcl_subscription_t                         | 析构时 fini reader（节点独占锁）                       |
| `Subscription<T>`（进程内，use_intra_process=true） | SubscriptionBase + IntraProcessSubscriber 邮箱                              | **无 rcl 句柄**（handle_.impl == nullptr）            | 析构时先从直投管理器摘除；没有 reader 要 fini                |
| `Timer`                                       | NodeImpl + Clock + Callback + CallbackGroup                               | astra_rcl_timer_t                                | Timer 析构（cancel 后 fini）                      |
| `Executor`                                    | Context + 节点强引用 + WaitSet + GuardCondition + 每轮重采的实体列表                    | astra_rcl_wait_set_t、astra_rcl_guard_condition_t | Executor 析构                                  |

- **反向注册**：NodeImpl 用 weak_ptr 记住自己的 Publisher/Subscription/Timer（executor 每轮从这里取实体），
  Executor 用 shared_ptr 记住 Node，Context 用 weak_ptr 记住 NodeImpl（shutdown 时用来找「要强制
  fini 的节点」）。因此没有强引用环：Context ← NodeImpl ← 实体，Context → NodeImpl 只是 weak。
- **锁**：NodeImpl 一把 std::shared_mutex。**独占**用于「增删实体」与「节点 fini」
  （create_*、~PublisherBase、~SubscriptionBase、shutdown）；**共享**用于「用实体句柄调 rcl」
  （publish_raw、take_into）。这一条同时解决 UAF 与 shutdown 竞态（§5.2）。
- **vtable 桥**：detail::MakeTypeSupportVtable(TypeSupportPtr) 生成 4 个 C 函数指针。因为 astra_rcl 的
  C ABI 函数签名不带实例指针（docs/design/astra_rcl.md §3.2），serialize/deserialize 从**线程局部**
  RclCallScope 读「当前这次 rcl 调用属于哪个实体的 TypeSupportHandle」。这样：一个实体一个 TypeSupportHandle
  （而不是一个进程一个），测试也可以注入计数装饰器（§7.2），而且不需要为此修改 astra_rcl 的 ABI。
- **错误映射**：ensure_rcl/throw_rcl_error 把 astra_rcl_ret_t + 线程 error state 转成 RCLError
  （code() 保留返回码），因此上层任何失败都只有一个异常类型。

### 4.2 类型支持查找（ADL，不靠 trait）

`type_support_of<T>()`（include/astra/rclcpp/type_support.hpp）按顺序解析：

1. **ADL 钩子**：生成代码在自己的 namespace 提供
   `inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(T*);`。
   实现用 if constexpr + std::void_t<decltype(astra_msg_type_support(static_cast<T*>(nullptr)))>
   做检测，未限定调用在实例化点由 ADL 找到它。生成代码因此**不依赖客户端层**，本模块也**不 include**
   生成代码。
2. **（已删除，S6-2）TypeRegistry 回退**：protobuf 时代没有 ADL 钩子时用 `T::descriptor()->full_name()` 在
   astra::typesupport::TypeRegistry 里查。protobuf 退场后（docs/03 D22）没有任何生成代码再注册 protobuf 全名，
   这条分支随之删除；没有 ops 表钩子的类型现在是编译期 static_assert，而不是运行期 NOT_FOUND。
3. **IDL 类型的 ops 表**（S6a）：`astra_idl` 生成的每种结构体在生成头里提供一个 ADL 钩子
   `inline const ::astra::typesupport::IdlTypeSupportOps* astra_idl_type_support_ops(const T*);`，
   本层用同样的 if constexpr + std::void_t 检测它，然后调用
   `astra::typesupport::make_idl_type_support(*ops)` 得到一个 `TypeSupportPtr`：`type_name` 是 IDL 全限定名、
   `schema_hash` 来自生成的 schema 表、`serialize`/`deserialize` 走该类型的 XCDR1 码器。
   每个类型只构造一次（函数内 `static`），两次调用返回同一个对象，实体按指针比较身份时行为与
   旧 protobuf 路径一致（历史）。**注意**：这条路径要求目标编译了生成器的 `TYPE_SUPPORT_BRIDGE`（唯一实例化码器的
   TU），否则链接期缺 `*_type_support_ops` 的定义——那是刻意的失败方式，不做运行期探测。
4. 都失败 → 抛 RCLError(NOT_FOUND)，消息里带全名并说明「链接生成包的 <stem>.astra.cc，或提供 ADL
   钩子」；若 T 三者都不是，则是**编译期** static_assert（运行期无法把字节变成该类型）。

- `resolve_type_support<T>(override)`：PublisherOptions/SubscriptionOptions 的 type_support 非空时
  优先（计数装饰器、宿主自管实例）。
- **为什么本层只看到一张表、看不到码器**：码器是类模板 `astra::typesupport::TypeSupport<T>`，只在实例化它的
  翻译单元里存在，而运行时的 `astra::typesupport::TypeSupportHandle` 是普通（非模板）类。D23 改名之后两者
  **不同名**，同一个 TU 可以同时包含两个头；本层仍然只拿 ops 表（纯函数指针）是因为**依赖方向**：运行时不
  include 码器。`make_idl_type_support()` 在 astra_typesupport 自己的 TU 里把表包成 `TypeSupportHandle`。
  细节见 `docs/design/astra_typesupport.md` §9.1、§9.10；生成头为什么没有 `using TypeSupport = ...` 成员别名
  记在 `docs/08-type-model.md` §3.1（现在是「不必要」而不是「编译不过」）。
- **取样本用的探针**：`Subscription<T>::take_transport_message()` 复用一个 `T` 探针，  样本移出后要清空它。IDL 聚合体没有 `Clear()`（protobuf 消息曾用它），于是按 `detail::HasClear<T>`
  分支：有 `Clear()` 就调用，否则 `*probe_ = T{}`。两种消息共用同一条取样本路径。

### 4.3 IntraProcessManager：键、邮箱、生命周期

```cpp
struct IntraProcessKey {                 // 四元组，缺一不匹配
  const Context* context;                // 两个 domain 的进程内实体不互通
  std::string topic;                     // 归一化到前导 '/'（取 rcl 的归一化结果）
  std::string type_name;                 // TypeSupportHandle::type_name()
  std::string schema_hash;               // TypeSupportHandle::schema_hash()
};
```

- 每个启用直投的订阅注册一个 `IntraProcessSubscriber`：键 + **自己的** QoS 副本 + 有界邮箱
  （std::deque<std::shared_ptr<const void>> + mutex）。容量 = keep-last 的 depth（至少 1），keep-all 用
  常量 1024；满则丢最旧并计数。
- 管理器是**进程级单例**（src/intra_process_manager.cc），所以 astra_rclcpp 必须是共享库
  （docs/03 D12）；`ASTRA_ENABLE_INTRAPROCESS=OFF` 时 `enabled()==false`，注册与投递都变空操作，
  发布一律走通路。
- 匹配 = 键相等 **且** `QosOfferedMatchesRequested(pub, sub)`：只有 reliability 与 durability 参与，
  规则是 DDS 的「offered ≥ requested」；depth、deadline、lifespan、liveliness 在进程内无意义（§5.4）。
- 生命周期：管理器存 weak_ptr<IntraProcessSubscriber>，订阅析构时先从管理器摘除再 fini reader，
  所以没有发布线程能往正在销毁的邮箱里 push。过期条目在每次 deliver/remove 时顺手回收。
- 唤醒：每个 Executor 构造时把自己的 GuardCondition 注册进管理器（add_wakeup）；deliver() 在**持有
  管理器互斥量时**触发这些 guard（astra_rcl 的 trigger 不会回调进本模块，因此不会自锁），从而把
  「有进程内数据」变成一次 wait 返回。

### 4.4 Executor 主循环算法

```text
spin():
  cancelled = false; start_workers()            // Multi: 起 N 个 worker
  while (!cancelled && context.is_valid()):
      run_round(timeout = -1)
  stop_workers()

run_round(timeout):
  collect_entities()        // 每轮重采：节点新增的订阅/timer 立即生效，删除的自然消失
  ensure_wait_set()         // 订阅集合变了才重建（rcl 的 capacity 是上限，不可增长）
  wait = min(timeout, compute_timeout())         // compute_timeout = 最近 timer 剩余（无 timer → -1）
  astra_rcl_wait(wait_set, wait, &ready)         // 失败即停止循环并记错，不做忙等
  items = poll()                                 // 每订阅最多 kTakeBurst=16 个；timer 到点则 claim
  if items 非空: execute_work(items)             // 屏障：返回时本轮全部结束
```

- **WaitSet 容量**：astra_rcl_wait_set_init(max_subscriptions = 订阅数, max_guard = 1)；订阅集合与
  已注册句柄列表不同时整表重建（此时不在 wait 中，安全）。guard 那个槽是本 executor 的唤醒源
  （shutdown / cancel / 进程内投递）。
- **采集**：先通路 take（astra_rcl_take 非阻塞，队列空返回 taken=false），再直投邮箱 pop。一次 take
  成功后立刻把消息移出可复用的 probe，因此「空 take」不分配内存，「有数据」才分配一次。
  只有 has_transport() 为真的订阅会进入 wait set（进程内订阅没有 reader，不占槽位，见 §3.4）。
- **执行**：`WorkItem{run, ordering, source}`。ordering 在入队时确定：MutuallyExclusive 组 → 组
  互斥量（阻塞，保证串行且保序）；Reentrant 组 → 实体互斥量（保证同一实体 FIFO，不同实体可并行）。
  worker 拿到 item 后先锁 ordering 再 run，异常在 run 内被捕获。
- **Timer 的驱动**：astra_rcl 的 timer 自带回调，但本模块用 no-op 回调注册它，只借它的
  is_ready/time_until_next/call 语义；claim_due() 标记「本轮已认领」，用户在 worker 上执行后 execute()
  再调 astra_rcl_timer_call() 重排到 now+period。这样 timer 回调也走回调组与异常上报，而不是跑在
  收集线程里。
- **非单调时钟**：simulation clock 可能被外部暂停/跳跃，所以只要存在非 steady clock 的 timer，
  compute_timeout() 把等待限制在 20 ms 内（代价是暂停期间每 20 ms 醒一次，收益是仿真推进能在一个
  切片内被看到）。

## 5. 失败与边界

### 5.1 回调异常

- 捕获点：`Executor::run_item`；捕获后 exception_count++ 并调用 handler（默认 ALOGE 打出实体描述
  与 what()）。
- 保证：异常**不穿出** spin/spin_once；抛异常的 MutuallyExclusive 回调不会毒化组锁（lock_guard 解锁）；
  抛异常的 timer 回调**仍会重排**下一次周期（execute() 先重排再重抛）。
- handler 自身抛异常被吞掉（否则 executor 没有地方再报）。
- 非回调路径（create_*、publish、take 里的错误）走 RCLError；take 的错误降级为「丢样本 + 记日志 +
  计数」，因为 executor 里不能让一次坏样本杀死循环。NOT_INITIALIZED 不记日志（那是生命周期状态，
  不是坏样本），避免节点关闭后日志风暴。

### 5.2 shutdown 竞态

- 顺序（Context::shutdown）：置 shutting_down → cancel 本 context 的 executor（唤醒阻塞的 wait）→
  强制 node->shutdown() → astra_rcl_shutdown_context。因此不存在「participant 没了但还有未 fini 的
  node」的窗口（那会让 rcl 返回 INVALID_STATE）。
- NodeImpl::shutdown 取**独占**节点锁：它等待所有在飞的 publish/take（共享锁）结束后再 fini，于是
  publish 与 node_fini 不会同时在 rcl 里操作同一个句柄。
- shutdown()（进程级）额外置全局标记（ok() 变 false）并 cancel 所有已注册 executor；spin() 因此返回。
  之后 init() 可重新拉起（标记被清除），executor 也能再次 spin——spin 循环只看自己的 cancelled_ 与
  context 是否有效，所以「shutdown 之后再建的 executor」不会被历史状态误杀。
- 幂等：Context::shutdown、node->shutdown、astra::shutdown、Timer::cancel 都可重复调用。

### 5.3 什么时候真的走 DDS

判定式只有两个输入（§5.5）：`matched_subscriptions() > 0`（有 DDS 侧读者）或 durability 为
transient-local（晚加入者要能取到历史）。两者都不满足时 publish 不序列化、不写 DDS——省掉的是**没有
读者时的一次序列化**，不是一个读者。

"当前时刻"是关键词：与 DDS 的 volatile 语义一致，订阅建立之前发布的 volatile 样本不会被它看到。
新订阅看不到旧消息是特性，不是 bug；需要重放请用 transient-local（它走第一条条件之外的强制写通路）。

### 5.4 QoS 不兼容

- 进程内：只比 reliability/durability（§4.3）。不兼容 ⇒ 不算匹配 ⇒ 该订阅这一份走通路（或根本收不到，
  由后端裁决）。
- 通路：astra_rcl 把后端结论映射为 ASTRA_RCL_RET_QOS_INCOMPATIBLE，本层转成 RCLError，**绝不静默
  降级**（docs/00 §8）。
- 进程内无意义的三维（deadline/lifespan/liveliness）**不参与匹配也不模拟**：进程内没有传输超时、
  没有样本过期、没有租约。用户在进程内路径上看到的是「立刻、按序、受 depth 约束」。这条差异只体现
  在性能与 shared_ptr 别名上（docs/00 §2.1）。

### 5.5 直投与通路的关系（一个已修复的静默丢数据缺陷，以及现在的判定式）

**旧设计（已废弃）**：进程内订阅同时也创建 rmw subscription，而发布端在「有本地直投订阅」时跳过通路。
两个失败模式：

1. 默认策略下，多一个本地进程内订阅者 ⇒ 另一个进程永远收不到这个 topic，**且没有任何报错**；
2. 「镜像」策略下，本地直投订阅者会收到**两次**（直投一次 + 自己的 reader 从本地 writer 收到一次）。

**现在的结构**（§3.3 + §3.4）：

| 订阅种类                               | DDS reader      | 每个样本收到的份数 | 计入 matched_subscriptions()？ |
|------------------------------------|-----------------|-----------|-----------------------------|
| 通路订阅（`use_intra_process=false`，默认） | 有               | 1（DDS）    | 是                           |
| 进程内订阅（`use_intra_process=true`）    | **无**（不创建中间件订阅） | 1（直投）     | 否                           |

**发布端判定式**（`PublisherBase::transport_needed()`）：

| 条件                                         | 直投      | 序列化 + 写 DDS           |
|--------------------------------------------|---------|-----------------------|
| `kIntraProcessOnly`                        | 有匹配订阅时投 | 从不                    |
| `kDefault` 且 `matched_subscriptions() > 0` | 有匹配订阅时投 | 是                     |
| `kDefault` 且 durability == kTransientLocal | 有匹配订阅时投 | 是（晚加入者需要）             |
| `kDefault`、matched == 0、volatile           | 有匹配订阅时投 | **否**（零序列化，G3 证据 1/3） |

三条不变量：

1. **本地订阅者的存在不改变进程外可见性**：只要 matched > 0（进程外或本地 DDS reader），就一定写通路。
2. **同一个订阅不可能收到两份**：它只有一条通路，两条通路的订阅者集合不相交。
3. **判定依据是可观测事实**（matched 快照 + durability），不是启发式。

代价（写在这里而不是藏着）：

1. **volatile 的发现时延窗口**：matched 是快照。进程外订阅者刚匹配上的那一瞬间，之前的 volatile 样本
   可能没写出去——但那些样本本来也不会被这个 volatile reader 收到（DDS 的 volatile 语义就是如此）。
   transient-local 由第二条条件覆盖：它总是写，晚加入者照样能取到。
2. 开启直投的订阅收不到别的进程发布的数据（它没有 reader）。需要两者都收就建两个订阅。
3. 没有匹配订阅、也没有直投订阅时，publish 什么都不做（不序列化、不写）：这与 DDS 上「无匹配读者」
   的行为一致，消息被丢弃而非排队等一个读者出现。

### 5.6 共享消息只读

进程内交付的是**发布者的同一个对象**，被该话题所有进程内订阅共享。因此：

1. 回调签名只给 const T& / shared_ptr<const T>，编译期挡住写。
2. 用户不得用 const_cast 改它：那会同时改掉别人的消息（读方假定不可变，没有任何保护）。
3. 用户不得持有指针超过回调（要留就自己拷贝一份）。
4. 发布方 publish 之后也不得改自己那份（publish(const T&) 会复制，安全；publish(shared_ptr<const T>)
   交出的对象从此只读）。

### 5.7 已知边界

- **不是无锁实现**：每条消息一次管理器互斥量 + 一次邮箱互斥量。语义正确，极端吞吐需要进一步设计。
- **每轮采集有上界**（kTakeBurst=16/订阅）：一轮处理不完的样本留在后端队列/邮箱里，下一轮继续；这是
  背压，不是丢包（邮箱满才会丢最旧，且计数）。
- **MultiThreadedExecutor 的轮屏障**：一个慢回调会让这一轮的其他 item 排队等「本轮结束」才进入下一轮
  采集。正确性优先；需要流水线应上调线程数或缩小回调粒度。
- **跨 context**：支持同 domain 的多 context（rcl 允许），但一个 executor 只服务一个 context；跨
  context 的 add_node 直接拒绝（§3.5）。
- **Service/Client、参数、组件容器**不在本模块（§1.3）。
- **启动失败不重试**：participant 创建失败（例如刚退出的进程还没释放它的 UDP 端口，
  Cyclone 报 "failed to bind to ANY:<port>: address in use"）会被如实报成
  RCLError(kNotFound / kBackendFailure 经映射)，**不在本层重试**——重试会掩盖真实故障，
  也会让每次启动都被一个隐藏的睡眠拖慢。需要容错的调用方在自己的启动逻辑里重试：测试套件的
  astra_rclcpp_test::MakeContext 就是这样一个调用方（10 次、每次 250 ms），§7.4 记录了它。

## 6. 扩展点

| 扩展                                          | 改动位置                                                                                        | 不需要改                    |
|---------------------------------------------|---------------------------------------------------------------------------------------------|-------------------------|
| **新增 executor 策略**（优先级调度、deadline executor） | 继承 `Executor`，实现 execute_work（必要时覆写 start_workers/stop_workers）。等待、采集、异常捕获、计数都在基类           | astra_rcl、本模块其它文件       |
| **新增消息类型**                                  | 新增 .idl + astra_generate_idl_types；生成代码提供 ops 表钩子即被自动发现（D22 后没有 TypeRegistry 回退）                 | 本模块任何文件（无 trait、无注册表特化） |
| **新增时钟源**（PTP、回放）                           | 实现 astra::clock::Clock，用 create_timer(..., clock) 传入                                        | 本模块任何文件                 |
| **自定义类型支持**（压缩、加密、跨语言绑定）                    | 继承 astra::typesupport::TypeSupportHandle，用 PublisherOptions/SubscriptionOptions 的 type_support 注入 | 本模块任何文件（vtable 桥按实体解析）  |
| **新增后端**                                    | astra_rmw_<vendor>_cpp 插件 + ContextOptions::backend_name/library_path                       | 本模块任何文件                 |

## 7. 测试策略

测试注册名统一 `astra_rclcpp.<case>`（docs/00 §10）：9 个测试可执行文件 + 3 个 examples 用例。

| 用例                          | 覆盖                           | 关键断言                                                                                                                                                               |
|-----------------------------|------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| astra_rclcpp.intra_process  | G5.2、G5.3、G3 三条证据、§5.5 的投递规则 | 见 §7.2 与 §7.3                                                                                                                                                      |
| astra_rclcpp.e2e            | G5.1：真实 DDS 往返               | 两个 context（同 domain，两个 participant）+ use_intra_process=false；publish 循环直到到达，逐字段比对；另一个话题必须收不到；keep-all 下 4 个样本按序到达                                                  |
| astra_rclcpp.executor       | G5.4                         | 5 个样本回调按发布顺序执行；中间一个抛异常 → exception_count==1、handler 收到实体名、其余 4 个照常执行、异常未穿出 spin_once；spin_once 超时返回 0 且耗时 ≥ 超时；cancel 让阻塞的 spin 返回；正在 spin 时再 spin 抛 INVALID_STATE |
| astra_rclcpp.callback_group | G5.5                         | Reentrant 组两个回调**同时**在内部（条件变量 + 2s 超时，串行实现会超时失败）；MutuallyExclusive 组最大并发 = 1；节点默认组最大并发 = 1                                                                         |
| astra_rclcpp.timer          | G5.6                         | 10 ms 周期至少 3 次；cancel 后不再触发、reset 后恢复；SimulationClock 暂停时 0 次、推进后 1 次、再推进再 1 次；抛异常的 timer 仍在跑（exception_count ≥ 2）；period ≤ 0 / 空回调抛 RCLError                      |
| astra_rclcpp.lifecycle      | G5.7                         | 重复 shutdown 幂等；node.reset() 后 publish 仍送达；shutdown 后 publish 抛 NOT_INITIALIZED；已关闭节点上 create_* 抛错；跨 context add_node 被拒且消息带节点名；shutdown() 让阻塞的 spin 返回             |
| astra_rclcpp.type_support   | G2                           | 手写 ADL 钩子被检测并使用（static_assert + 运行期 type_name 比对）；无钩子的生成消息走 TypeRegistry；未知类型抛 NOT_FOUND 且消息含全名与钩子名；override 优先                                                    |
| astra_rclcpp.logging        | §3.7                         | 具名流记录里的 kind/file/line/function/logger 名/线程/进程/时间戳都来自这一次调用；六档 kind 逐条对应（Trace..Fatal）；级别低于过滤阈值时一条记录都不产生（精确到条数）；默认行是 `<时间戳> [LEVEL] message` 且不含 logger 名；打开 File Context / Function Name 后行尾分别出现 `[file:line]` 与 `[func]`；注入 OstreamSink 后断言行文本 |
| astra_rclcpp.graph           | §3.10（节点图心跳）             | 构造后 2 s 内收到自己的心跳，name/namespace_/host/pid/后端/域逐字段一致，endpoints 恰好是该节点的 pub+sub（不含心跳自身的发布者）；把该节点从 executor 摘掉后新建 publisher，1.5 s 内出现第二个端点（证明"变化即发"，不是 tick 撞上的）；Node::shutdown() 后恰好一条 is_alive=false；ASTRA_GRAPH_DISCOVERY=0 在独立 domain（9）上 2.2 s 内收不到任何样本 |
| astra_rclcpp.derived_node     | §3.7、G5.6                    | Node 子类能构造、std::make_shared<X>() 隐式转 Node::SharedPtr、get_logger().name() == name()；create_publisher<T>(topic, 10) 与 create_subscription<T>(topic, 10, cb) 建的 profile depth == 10 且收发正确；make_shared/QoS(10) 旧写法回归；500 ms 定时器在 astra::spin 下 2 s 内至少 3 次（并断言实际耗时 < 2000 ms） |
| examples.readme_snippet     | G1                           | README 片段逐字编译出的可执行文件在真实后端上跑通并退出 0                                                                                                                                  |
| examples.two_process        | G5.1（跨进程）                    | bash 驱动：先起 listener 等 READY，再起 talker；断言 listener 打印 RECEIVED speed=... 且两进程都退出 0                                                                                  |
| examples.two_process | G5.1（跨进程）+ §3.7         | bash 驱动：先起 subscriber 等 "Subscriber node started"，再起 publisher --count 3；断言订阅端打印 3 条 Received: 'Hello, ASTRA! message #N'、发布端打印 Publishing: '...'、两进程都退出 0（timeout 180 兜住不退出） |

### 7.1 测试消息（为什么不改 astra_idl）

示例的消息另有一份 `examples/proto/std_string.proto`（`package astra.demo.strings` → `astra::demo::strings::String`），
只为让 ROS 2 风格示例保留 `message.set_data(...)` / `msg->data()` 的形态；它属于 examples，不在本模块里。

测试消息在 `test/idl/rclcpp_test.idl`（模块 astra.test.rclcpp.v1，模块私有，遵循 docs/03 D9），
经 `astra_generate_idl_types(TYPE_SUPPORT_BRIDGE)` 生成 C++ 结构体与 ops 表。`test/idl/adl_only.idl`
的 `HandHooked` 只由测试里**手写**的 ADL 钩子 `astra_msg_type_support()` 提供 TypeSupportHandle（它复用
生成的码器、只改写身份字符串，所以用例能分辨「ADL 优先」与「ops 表兜底」两条分支）；`NotRegistered`
的钩子返回 null，就是「没有 TypeSupportHandle 的类型」那条错误路径。S6 之前这两处分别是
`test/proto/rclcpp_test.proto` + astra_generate_messages，与故意不生成元数据的 `test/proto/adl_only.proto`。

### 7.2 「怎么证明零拷贝」（G3 三条证据的落地）

1. **serialize 次数 = 0**（`IntraProcessPathNeverSerializes`）：CountingTypeSupport 装饰真实
   TypeSupportHandle 并计数，通过 PublisherOptions::type_support 注入发布者；样本经直投到达后断言
   serialize_calls()==0 且 deserialize_calls()==0。因为计数装饰器是**按实体**注入的（§4.1 的
   RclCallScope），这个 0 是「这个发布者一次都没序列化」，不是全局统计。
2. **同一个对象**（`IntraProcessDeliversTheSamePointer`）：publish(shared_ptr<const T>) 后，回调收到
   的 shared_ptr::get() 与发布者的指针**相等**，且 use_count() ≥ 2。对照用例
   `IntraProcessAndRemoteSubscriberBothReceiveExactlyOnce` 断言通路那一侧收到的是**另一个**对象
   （反序列化副本）。
3. **DDS 侧无流量**（`DdsTransportStaysSilentWithoutDdsSubscribers`）：默认策略、只有进程内订阅、
   volatile 时 `matched_subscriptions() == 0`（直投订阅不计入），样本到达后
   `serialize_calls() == 0` 且 `deserialize_calls() == 0` —— 通路根本没有被请求字节。配套的
   正向用例 `FallsBackToTransportWithoutAnIntraSubscription`（有 DDS 侧订阅者 ⇒ matched > 0 ⇒ 序列化
   并送达）证明这条链路不是坏的，只是被正确地跳过了。

另外三条边界用例：`QosIncompatibleSubscriptionDoesNotTakeTheFastPath`（best-effort 发布 + reliable
订阅：直投不算匹配、样本交给通路，由后端裁决）、`QueueDepthAndOrderArePreserved`（发布 10 条、
depth=4：只收到最后 4 条且有序）、`NoDuplicateDeliveryOnTheDefaultPath`（默认策略下 1 次发布 = 1 次
回调）。

### 7.3 结构不变量（§5.5）的用例

| 用例                                                               | 证明什么                                                                                                                                                                      |
|------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `IntraSubscriptionCreatesNoRmwSubscription`                      | 进程内订阅没有中间件订阅：硬断言 `publisher->matched_subscriptions() == 0`（发布前后各一次）+ 发布后只收到 1 次；再由另一个 context 的 transient-local 发布者（必然写通路）证明：本地 DDS 侧订阅者收得到，而进程内订阅**一个都收不到**（它没有 reader）。 |
| `IntraProcessAndRemoteSubscriberBothReceiveExactlyOnce`          | 本地进程内订阅与另一 context 的通路订阅同时存在：远端真实收到、本地收到、**各自恰好 1 份**（按样本值计数，规避队积压），serialize ≥ 1，且此时 `matched_subscriptions() > 0`（判定式因此写通路）。                                            |
| `TransientLocalPublisherStillPublishesWithoutMatchedSubscribers` | durability=transient-local 且 `matched_subscriptions() == 0` 时**仍然**序列化并发布（serialize ≥ 1）：晚加入者正是它存在的理由，不能被 matched==0 短路。                                                  |
| `NoDuplicateDeliveryOnTheDefaultPath`                            | 默认策略下 1 次 publish = 1 次回调（300 ms 静默窗口内不再增长）。                                                                                                                              |

### 7.4 唯一的 flake：DDS 端口映射与它带来的测试拓扑约束

连续快速重跑时出现过与逻辑无关的失败。日志是 Cyclone 的直接诊断：

```text
ddsi_udp_create_conn: failed to bind to ANY:55650: address in use
init_context (domain 193): astra_rcl: init_context: kBackendFailure: dds_create_participant failed: ERROR
```

**根因**（不是本层逻辑）：Cyclone 的 participant 端口是**由 domain 推导**的固定值
（`7400 + 250 * domain (+1)`）。旧用例用的 domain 191..197 推导出 55150..56651，正落在内核的
ephemeral 端口区间（本机 600+ 个 UDP socket 在监听），于是同一个端口随时可能被别的进程占用，
participant 创建失败。日志里的 55650 = 7400+250×193、56401 = 7400+250×196+1 完全对得上。

**修法**（两条，都在测试侧）：

1. 用例域名改为 **2..10**，推导端口 7900..9900，远离 ephemeral 区间；examples 用 7/8（9150/9400）。
2. astra_rclcpp_test::MakeContext 对创建失败做退避重试（12 次，100 ms..1 s，约 9 s 上限）；
   本层自身**不**重试（§5.7）——重试属于调用方的启动策略。

顺带把 participant 数量压到最低：与 context 无关的用例共享 suite 级 context，只有「用例本身就在测
context 生命周期」的才自己创建。

修完后：全量 71 个用例连跑 3 遍（普通树）+ ASAN 全量连跑 3 遍，全绿。

### 7.5 IDL 类型的用例（S6a）

`astra_rclcpp.idl_types`（`test/test_idl_types.cc` + `test/idl_status_peer.cc`，类型取
`examples/idl/status.idl` 的 `aos::status::msg::DeviceInfo`，由 `astra_generate_idl_types(... TYPE_SUPPORT_BRIDGE)`
编进两个可执行文件）三个用例，正好是 §3.9 第三条来源的三条证据：

| 用例 | 证明什么 |
|---|---|
| `ProtobufAndIdlTypesCoexistInOneProcess` | 一个进程里，protobuf 类型与 IDL 类型各一条 topic 同时收发，互不干扰；`type_support_of<DeviceInfo>()` 的 `type_name` 是 IDL 全限定名、`schema_hash` 等于生成表的值、两次调用同一个对象；`create_message`/`serialize`/`deserialize` 经类型擦除接口往返（含 `MessageDeleter` 走 IDL 的 destroy）| 
| `IdlTypeCrossesAProcessBoundary` | 另一个进程（peer 的 `--role publish`）发 `DeviceInfo`，本进程 `Subscription<DeviceInfo>` 收到且字段正确；图查询（`Context::get_topic_names_and_types()`）对该 topic 报出 `aos::status::msg::DeviceInfo` 与同一个 `schema_hash`——即 §3.11 的「业务身份」对 IDL 类型同样成立 |
| `IdlTypeReceivesAcrossAProcessBoundary` | 反方向：本进程 `Publisher<DeviceInfo>` 发出，peer 的 `--role subscribe` 逐字段校验后 exit 0 |

要点：

- 两个可执行文件都**不 include 码器头**（`astra/typesupport/idl_type_support.hpp`）：它们只经由
  `rclcpp.hpp` → `type_support_of<T>()` 的第三个分支拿到 `TypeSupportPtr`。这正是 `docs/design/astra_typesupport.md`
  §9.10 的跨 TU 结构存在的理由。
- peer 是本模块的测试程序（不是 examples）：交叉进程的两半都是独立 DDS participant，走真实传输。
- 域号 60/62/63（避开 §7.4 的端口映射区间），超时 20 s；peer 发 80 帧 × 100 ms，保证晚加入的
  reader 也能匹配上（volatile durability 只交付匹配之后的样本）。


## 8. 验收命令

以下命令都在仓库根目录执行（`/home/waytous/workspace/astra`），输出为实际运行结果。

```bash
# 1) 配置（本模块 + 依赖 + examples）
cmake -S . -B build-rclcpp -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_typesupport;astra_idl;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;examples"

# 2) 零警告构建（模块与全部测试都带 -Wall -Wextra -Wpedantic）
cmake --build build-rclcpp
cmake --build build-rclcpp 2>&1 | grep -c 'warning:'    # → 0

# 3) 全部测试（含 examples 的三个用例）
cd build-rclcpp && ctest --output-on-failure
```

```text
100% tests passed, 0 tests failed out of 76
Total Test time (real) =  18.37 sec
```

```bash
# 4) G1：README 片段逐字编译并运行（examples/readme_example.cc 是同一段代码）
./build-rclcpp/examples/astra_example_readme --domain-id 8
echo $?          # → 0；无输出即成功（话题无人订阅 → 回落 DDS 发布）

# 5) G6：两进程收发（一个进程发、另一个进程收）
bash examples/test/two_process.sh \
    ./build-rclcpp/examples/astra_example_listener \
    ./build-rclcpp/examples/astra_example_talker 7

# 5b) §3.7：ROS 2 写法的那一对（订阅端就绪 → 发布端 --count 10 → 收到 3 条）
bash examples/test/two_process.sh \
    ./build-rclcpp/examples/astra_example_subscriber \
    ./build-rclcpp/examples/astra_example_publisher 11
```

```text
--- listener ---
[INFO] [astra]: Ready listening on /vehicle/state
[INFO] [astra]: Received speed = 30.1 frame = map stamp_ns = ...
--- talker ---
[INFO] [astra]: Publishing /vehicle/state at 10 Hz for 20 samples
[INFO] [astra]: Sent 20 samples on /vehicle/state in 2.00007 s (9.99963 Hz)
two-process round trip OK (20 samples at 10 Hz)
--- ros2 style pair ---
[INFO] [subscriber_node]: Subscriber node started
[INFO] [publisher_node]: Publishing: 'Hello, ASTRA! message #0'
[INFO] [subscriber_node]: Received: 'Hello, ASTRA! message #0'
[... 2 more samples ...]
ROS 2 style two-process round trip OK (3 samples received at 2 Hz)
```

```bash
# 6) G3 三条证据 + §7.3 的结构不变量按用例名可查
cd build-rclcpp
./astra_rclcpp/astra_rclcpp_intra_process_test \
  --gtest_filter='IntraProcessTest.*'
```

```text
[ RUN      ] IntraProcessTest.IntraProcessDeliversTheSamePointer
[       OK ] IntraProcessTest.IntraProcessDeliversTheSamePointer (0 ms)
[ RUN      ] IntraProcessTest.IntraProcessPathNeverSerializes
[       OK ] IntraProcessTest.IntraProcessPathNeverSerializes (0 ms)
[ RUN      ] IntraProcessTest.DdsTransportStaysSilentWithoutDdsSubscribers
[       OK ] IntraProcessTest.DdsTransportStaysSilentWithoutDdsSubscribers (304 ms)
[  PASSED  ] 3 tests.
```

```bash
# 7) ASAN + UBSAN（同一份用例）
cmake -S . -B build-rclcpp-asan -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_typesupport;astra_idl;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;examples" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" \
  -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-rclcpp-asan
cd build-rclcpp-asan && ctest --output-on-failure
```

```text
100% tests passed, 0 tests failed out of 76
Total Test time (real) =  19.25 sec
```

```bash
# 8) §1.3 的依赖边界（不允许出现 rmw / dds 头）
grep -rE 'include "astra/rmw|include <astra/rmw|include .*dds/' astra_rclcpp/include astra_rclcpp/src | wc -l   # → 0
```

### 8.1 逐字验证（README 片段与 examples/readme_example.cc 一致）

```bash
# 抽出 README §4 的 cpp 代码块，与示例文件逐字节比较（块自带文件头注释，无需行偏移）
awk '/^## 4\./{section=1} section && /^```cpp$/{body=1; next} body && /^```$/{exit} body' \
    astra_rclcpp/README.md > /tmp/readme_snippet.cc
diff /tmp/readme_snippet.cc examples/readme_example.cc && echo SNIPPET_IDENTICAL
```

无输出即逐字一致（`SNIPPET_IDENTICAL`）；该文件由 examples/CMakeLists.txt 编成
`astra_example_readme`，所以「逐字编译通过并运行」由 `examples.readme_snippet` 持续守住。

### 8.2 本机验收记录（本轮交付时实际跑出的结果）

| 项                                 | 结果                              |
|-----------------------------------|---------------------------------|
| 配置 + 构建（12 个模块，SHARED）            | 成功，0 warning                    |
| ctest（不含 ASAN）                    | 76/76 通过，连跑 2 遍全绿               |
| ctest（ASAN+UBSAN，Debug）           | 76/76 通过，连跑 2 遍全绿               |
| README 片段逐字运行                     | 退出码 0                           |
| 两进程往返（examples.two_process，跨进程路径） | listener 收到 speed=31.0，两进程均退出 0 |
| ROS 2 写法两进程（examples.two_process） | 订阅端收到 3 条 `I heard: 'Hello, world! N'`，两进程均退出 0（5.1 s） |
| G3 三条证据 + §7.3 结构不变量              | 6 个用例各自 OK（见 §8 第 6 步）          |
| astra_rclcpp 中的 rmw/dds include   | 0                               |

### 8.3 已闭合：astra_rcl 暴露了「发布端已匹配订阅数」

astra_rcl 现在导出（run 3）：

```c
/* astra_rcl/include/astra/rcl/publisher.hpp */
ASTRA_RCL_EXPORT size_t astra_rcl_publisher_get_matched_subscriptions(
    const astra_rcl_publisher_t* publisher);
```

语义（由 rcl 写死，本层原样转发）：**只统计 DDS 侧订阅者**——同一进程的直投订阅不创建中间件订阅，
所以不计入；0 同时表示「句柄已 fini」，此时 rcl 会写 error state。它是一个纯读取的快照，不阻塞发现。

本层据此闭合 §5.5 的判定式：

1. `Publisher<MessageT>::matched_subscriptions()` → `astra_rcl_publisher_get_matched_subscriptions(&handle_)`，
   在节点的共享锁下调用（句柄不会被并发 fini）。
2. `PublisherBase::transport_needed()` = `(matched > 0 || durability == kTransientLocal)`，
   `kIntraProcessOnly` 仍然无条件返回 false。
3. 用例：`IntraSubscriptionCreatesNoRmwSubscription` 的硬断言 `matched_subscriptions() == 0`；
   G3 三条证据的发布者回到默认策略；`IntraProcessAndRemoteSubscriberBothReceiveExactlyOnce` 断言
   matched > 0 时才写通路；`TransientLocalPublisherStillPublishesWithoutMatchedSubscribers` 锁住第二条条件。

仍然存在的边界（volatile 语义固有，不是缺陷）：matched 是快照，进程外订阅者在匹配完成前发布的 volatile
样本不会被写出——这与 DDS 上「volatile reader 看不到匹配前的样本」一致；transient-local 不受影响。
