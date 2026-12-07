# astra_rcl 模块详细设计（稳定性 C ABI 运行时）

> 状态：M4 交付稿。本文与 astra_rcl/include/astra/rcl/*.hpp、astra_rcl/src/*、astra_rcl/test/*
> 一一对应；文档与实现不一致时，先改本文再改代码（docs/01 的约定）。
> 依赖矩阵见 docs/00 §3，错误模型见 §5，线程模型见 §7，QoS 语义见 §8；
> 线协议（type_name / schema_hash / topic 命名）见 docs/02。本模块落地的是 ADR
> **D2**（rmw 不依赖 logging，由 rcl 注册 LogSink）、**D4**（头文件 .hpp，rcl 内部保持 C ABI）、
> **D5**（超级构建）。

## 1. 定位与边界

### 1.1 一句话定位

Astra 的**稳定 C ABI 运行时**：把 Context / Node / Publisher / Subscription / WaitSet /
GuardCondition / Timer / QoS / 类型支持绑定 / 后端选择收敛成一套 extern "C" 接口，
使未来的 Python / Rust 绑定只绑这一层，不必碰 C++ 模板、Protobuf 或 DDS。

对位 ROS 2 的分层意图：astra_rcl 之于 astra_rclcpp，等同于 rcl 之于 rclcpp。

### 1.2 做什么（5 条）

| # | 职责                                                                                                     | 落点                                                                      |
|---|--------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------|
| 1 | 进程内运行时对象树：context → node → publisher/subscription，含所有权与幂等 teardown                                     | src/context.cc、src/node.cc、src/publisher.cc、src/subscription.cc         |
| 2 | 后端选择与加载：显式路径 / ASTRA_RMW_LIBRARY_DIR / 裸文件名三级回退，失败给出含尝试路径的可定位错误                                        | src/backend_supply.cc                                                   |
| 3 | 类型擦除：用 C vtable（astra_rcl_message_type_support_t）承载「序列化 / 反序列化 / 创建 / 销毁」，运行期零 Protobuf 依赖             | include/astra/rcl/type_support.hpp、src/publisher.cc、src/subscription.cc |
| 4 | 等待与定时原语：WaitSet（订阅 + guard condition）、GuardCondition、Timer（含默认单调时钟）                                    | src/wait_set.cc、src/guard_condition.cc、src/timer.cc                     |
| 5 | 诊断落地（D2）：把 astra::rmw::LogSink 转发进 astra_logging；所有失败经 astra_rcutils error state 报出且以 "astra_rcl: " 开头 | src/state.cc、src/backend_supply.cc                                      |

### 1.3 不做什么（防职责膨胀）

1. **不做 Executor / 回调组 / spin**：那是 astra_rclcpp。本模块只提供 astra_rcl_wait() 与
   astra_rcl_timer_call() 这样的原语，谁在哪个线程里循环调用它们由上层决定。
2. **不做模板与消息类型**：头文件里没有任何 std:: 类型、没有 template、没有 google::protobuf；
   消息永远是不透明的 void*。消息类型的一切知识都在调用方填的 C vtable 里。
3. **不做节点图工具链**（astra_tools）：不导出 topic 列举、节点名列举、graph 事件。
4. **不做参数系统**（astra_parameters）、**不做 Service/Client**（本里程碑未冻结其契约）。
5. **不直接调 DDS API**：本模块不 include 任何 dds/*.h，只通过 astra_rmw 的抽象接口工作。

### 1.4 与相邻模块的接线

- 向下：只依赖 astra_rmw（Backend / Participant / Publisher / Subscription / WaitSet /
  GuardCondition / Qos / SerializedMessage / LogSink）、astra_rcutils（分配器、error state、墙钟）、
  astra_logging（LogSink 的转发目标）、astra_clock（Timer 的默认时间源）。
- 向上：astra_rclcpp（C++ 门面）、astra_parameters、astra_tools 通过本模块的 C ABI 依赖；
  它们**不得**跨过本模块直接调 astra_rmw。

## 2. 依赖

### 2.1 依赖清单

| 依赖             | 类型        | 用途                               | 备注                   |
|----------------|-----------|----------------------------------|----------------------|
| astra::rmw     | Astra（共享） | 实体接口、QoS、BackendRegistry、LogSink | 私有链接，符号不出 .so        |
| astra::rcutils | Astra（共享） | 默认分配器、线程局部 error state、墙钟时间戳     | 私有                   |
| astra::logging | Astra（共享） | LogSink 的转发目标（D2）                | 私有；**进程内唯一实例**是关键，见下 |
| astra::clock   | Astra（共享） | SteadyClock：Timer 未注入时钟时的默认时间源   | 私有                   |

**为什么依赖必须是共享库**（`docs/03` **D12**：`cmake/astra_module.cmake` 默认 `TYPE=SHARED`，
`ASTRA_BUILD_SHARED` 可关）：
astra_logging 的 sink 列表与级别、astra_rmw 的 `BackendRegistry`、astra_typesupport 的
`TypeRegistry` 都是**进程级注册表**。静态链接进每一个 .so 时每个 .so 各带一份，于是
「你在 A 模块注册的 sink 在 B 模块看不到」这类隐蔽故障就成了默认行为。D2 的 LogSink 桥（§4.5）
正依赖这一点：rcl 转发的记录必须落进**宿主进程**那份 astra_logging 注册表里的 sink，
否则桥等于对着空气说话。
| Threads、CMAKE_DL_LIBS | 系统 | 互斥量/条件变量；dlopen 由 rmw 的 registry 内部使用 | 私有 |
| Protobuf / DDS SDK / astra_typesupport | **禁止** | — | 见 §2.2 |

### 2.2 为什么是 C vtable，而不是依赖 astra_typesupport

astra_typesupport 是纯虚 C++ 类，绑这一层就等于把 C++ 的 vtable 布局、异常语义和 Protobuf 头文件
一起钉进 C ABI，Python/Rust 侧无法使用。所以本模块**不 include 任何 typesupport 头文件**，只用
include/astra/rcl/type_support.hpp 里的四个函数指针 + 两个字符串。代价与收益：

- 收益：libastra_rcl.so 的 DT_NEEDED 里没有 Protobuf（ldd 可验）；新增消息类型不需要重编 rcl。
- 代价：每次 publish/take 多一层函数指针间接，并且 payload 在 rcl 侧要落到
  astra::rmw::SerializedMessage 的 std::vector<uint8_t> 上（一次拷贝）。这一层拷贝是
  C ABI（调用方分配器）与 rmw（C++ 容器）的必然边界，不在热路径上。

测试侧由 test/idl_type_support.hpp 手写这个桥（astra_idl 生成的 IDL 类型 → 五个 C 函数），
这正是绑定层要做的事，也顺带证明桥足够用：类型来自 test/idl/rcl_test.idl，它的 XCDR1 码器
只通过 `IdlTypeSupportOps` 表到达测试翻译单元（S6 之前这里是 protoc 生成的 `rcl_test.pb.*`
与 `ProtobufTypeSupport`）。

### 2.3 为什么 Timer 依赖 astra_clock，边界在哪

**决策：依赖，且只依赖 Clock::now()。**

- 理由 1：rcl 需要一个权威的单调时间源。自己写 clock_gettime 会让进程里出现两套时间观 ——
  astra_clock 已经是 docs/00 §7 指定的时钟抽象，Timer 的 deadline 必须与它同源。
- 理由 2：仿真时间。astra_clock 的 SimulationClock 是唯一能推进「未来」的时钟；Timer 通过可注入的
  时钟源已经留好缝隙：把 astra_rcl_clock_t 填成仿真时钟即可，rcl 零改动。
- **边界**：rcl 只调用 now()。它**不** sleep_for/sleep_until、不创建 Timer 线程、不推进仿真时钟；
  「等多久再 call」是 executor（astra_rclcpp）的职责。正因如此，rcl 的 Timer 是纯状态机
  （is_ready / time_until_next / call / reset），可以在单线程里确定性测试。

C ABI 侧无法出现 astra::clock::Clock*（头文件必须 C 可见），因此 Timer 接收
const astra_rcl_clock_t*（一个 int64_t (*)(void*) 加一个 void*）—— 那是 Clock* 在 C 里的等价物，
绑定层用一行适配器从 Clock* 填出来。**传 NULL 时** rcl 使用内建的 astra::clock::SteadyClock
（单调，抗墙钟跳变）。默认不用系统时钟是刻意的：Timer 度量的是「周期」，墙钟跳变会让它提前
触发或永不触发。

### 2.4 依赖方向图

```text
astra_rclcpp / astra_tools / astra_parameters
        |  (C ABI: astra_rcl_*)
        v
    astra_rcl  ---> astra_rmw  ---> astra_rcutils
        |                  ^
        |                  | (插件 ABI)
        +------> astra_rmw_cyclonedds_cpp ---> Cyclone DDS
        +--> astra_logging ---> astra_rcutils
        +--> astra_clock  ---> astra_rcutils
        +--> astra_rcutils
```

**本模块不得依赖**：astra_typesupport、Protobuf、任何 DDS SDK、astra_rclcpp（方向也不允许）。
**不得被**：astra_rmw、astra_rmw_* 依赖（否则后端插件会被 C ABI 绑死）。

## 3. 对外接口契约

### 3.0 通用约定

- 头文件全部 .hpp，但内容**只用 C**：只 include stdbool.h / stddef.h / stdint.h，不 include 任何
  C++ 头。astra_rcutils 与 astra_rmw 的头是 C++ only，所以 astra_rcl_allocator_t 在 types.hpp 里
  自带一份声明，src/types.cc 用 static_assert 逐字段钉死它与 astra_rcutils_allocator_t 的布局一致。
  全部符号包在 extern "C" { } 里（C 编译时该块由 #ifdef __cplusplus 跳过）。
- **导出面**：库以 -fvisibility=hidden 加链接器版本脚本（global: astra_rcl_*; local: *;）构建，
  nm -D --defined-only libastra_rcl.so 只有 astra_rcl_*（43 个）。
- **不抛异常**：每个 extern "C" 函数都是两行包装（Guarded / GuardedBool / GuardedString /
  GuardedValue），把任何异常转成错误码 + error state。
- **错误模型**：失败返回非 ASTRA_RCL_RET_OK 且**必然**设置调用线程的 error state，文本形如
  "astra_rcl: <函数>: <原因>"（docs/00 §5）。唯一「非失败的失败码」是 ASTRA_RCL_RET_TIMEOUT：
  它把 error state 清空（超时不是错误）。
- **枚举/结构体布局是 ABI**：只允许在末尾追加。
- **句柄语义**：每个不透明句柄都是 struct { void* impl; }。impl == NULL 即「未初始化/已 fini」，
  因此「fini 之后再 fini」返回 OK、「fini 之后再使用」返回 ASTRA_RCL_RET_NOT_INITIALIZED，
  两者都定义良好。句柄是值类型，**不得拷贝**（拷贝会让两条路径 fini 同一个对象）。

### 3.1 头文件清单

| 头文件                                   | 内容                                                   | 自包含             |
|---------------------------------------|------------------------------------------------------|-----------------|
| include/astra/rcl/types.hpp           | 返回码、分配器、序列化消息、QoS、ASTRA_RCL_EXPORT                   | 是（C 与 C++ 均可编译） |
| include/astra/rcl/type_support.hpp    | C vtable 桥 + 合法性谓词                                   | 是               |
| include/astra/rcl/errors.hpp          | astra_rcl_ret_to_string / astra_rcl_get_error_string | 是               |
| include/astra/rcl/context.hpp         | astra_rcl_init_options_t、astra_rcl_context_t         | 是               |
| include/astra/rcl/node.hpp            | astra_rcl_node_t                                     | 是               |
| include/astra/rcl/publisher.hpp       | astra_rcl_publisher_t                                | 是               |
| include/astra/rcl/subscription.hpp    | astra_rcl_subscription_t                             | 是               |
| include/astra/rcl/guard_condition.hpp | astra_rcl_guard_condition_t                          | 是               |
| include/astra/rcl/wait_set.hpp        | astra_rcl_wait_set_t                                 | 是               |
| include/astra/rcl/timer.hpp           | astra_rcl_clock_t、astra_rcl_timer_t                  | 是               |

自包含由 astra_add_header_check(astra_rcl) 在编译期强制（include/ 下 10 个头各自成为一个 TU）；
纯 C 侧的强制在 test/c_consumer.c（C 编译器 + 只 include 这些头）。

### 3.2 types.hpp

- astra_rcl_ret_t：OK=0、ERROR、INVALID_ARGUMENT、INVALID_STATE、NOT_INITIALIZED、
  ALREADY_INITIALIZED、TIMEOUT、MESSAGE_TYPE_MISMATCH、QOS_INCOMPATIBLE、SERIALIZE_FAILED、
  DESERIALIZE_FAILED、BAD_ALLOC、NOT_FOUND、ALREADY_EXISTS、UNSUPPORTED、COUNT（哨兵）。
  OK=0 保证零初始化即成功。
- astra_rcl_allocator_t：与 astra_rcutils_allocator_t 同布局（state 加 4 个回调）。
  astra_rcl_allocator_is_valid() 要求 4 个回调全非空（state 可为空）。
- astra_rcl_serialized_message_t：buffer / size / capacity / allocator。
    - serialized_message_init(msg, allocator)：清零并抄入分配器（allocator 为 NULL ⇒ 进程默认）。
      错误：msg 为 NULL ⇒ INVALID_ARGUMENT。
    - serialized_message_fini(msg)：用**消息自带的**分配器释放 buffer 并清零；幂等
      （buffer 为 NULL ⇒ OK），msg 为 NULL ⇒ INVALID_ARGUMENT。分配器无效（4 回调有空）时只清零不释放
      —— 宁可泄漏也不误 free 别人的指针。
- astra_rcl_qos_t：6 维加 depth，与 astra::rmw::Qos 一一对应；astra_rcl_qos_default() 返回
  reliable / volatile / keep_last(10) / 无 deadline、lifespan、lease。
- **校验规则**（在 publisher_init / subscription_init 里执行，失败 INVALID_ARGUMENT）：
  history / reliability / durability / liveliness 必须是已知枚举值（C 枚举可以塞任意 int）；
  keep_last 且 depth == 0 非法；任一 duration 为负非法。其余交给 rmw::IsValid() 复核。

### 3.3 type_support.hpp（关键设计）

```c
typedef struct astra_rcl_message_type_support_t {
  const char* type_name;      /* 非空；如 astra.test.rcl.v1.VehicleState */
  const char* schema_hash;    /* 恰好 32 个小写十六进制字符（docs/02 §5） */
  bool (*serialize)(const void* message, astra_rcl_serialized_message_t* out,
                    const astra_rcl_allocator_t* allocator);
  bool (*deserialize)(const astra_rcl_serialized_message_t* in, void* message);
  void* (*create_message)(void);
  void (*destroy_message)(void* message);
  void* impl;                 /* 调用方私有，rcl 只搬运不解释 */
} astra_rcl_message_type_support_t;
```

- serialize：**所有权** —— 实现方用 allocator 申请内存写进 out（buffer / size / capacity）；
  rcl 一定传给它一个零化的空消息，并由 rcl 自己用 serialized_message_fini 释放。返回 false ⇒
  rcl 报 SERIALIZE_FAILED 且**不发送**。不得抛异常、不得 abort。
- deserialize：in 是**只读视图**（capacity 等于 size，allocator 字段无意义且为零），实现方不得释放
  in->buffer；返回 false ⇒ rcl 报 DESERIALIZE_FAILED 且 *taken 置 false。
- create_message / destroy_message：可选（rcl 自身从不调用，只搬运调用方的 void*）。
- astra_rcl_message_type_support_is_valid()：只要求 serialize / deserialize 非空、type_name 非空、
  schema_hash 是 32 位小写十六进制。
- 结构体在 publisher_init / subscription_init 里**按值拷贝**（两个字符串被拷成 std::string），
  所以调用方的字符串只需在 init 调用期间有效，之后改动它不影响已建实体。

### 3.4 context.hpp

astra_rcl_init_options_t：backend_name（NULL 或空 ⇒ "cyclonedds"）、backend_library_path
（NULL 或空 ⇒ 搜索回退）、domain_id（uint32_t，取值 [0, 2^31-1]）。
命名说明：任务契约里写的是 domain，实现取名为 domain_id（与 ROS 2 rcl_init_options_t::domain_id
同名），因为它是一个 DDS 域编号而**不是**字符串；astra::rmw::BackendOptions::domain 是字符串，
转换在 rcl 内一次完成。

| 函数                | 前置                            | 后置                                                                        | 错误码                                                                                                                                                      |
|-------------------|-------------------------------|---------------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------|
| init_options_init | —                             | 填默认值（cyclonedds / NULL / 0）                                               | INVALID_ARGUMENT（null）                                                                                                                                   |
| init_options_fini | —                             | 清零；字符串是借来的，不释放                                                            | INVALID_ARGUMENT（null）                                                                                                                                   |
| init_context      | ctx 零初始化；options 可为 NULL（全默认） | 后端已 Init（装了 LogSink）、一个 Participant 已建、ctx.impl 非空                        | ALREADY_INITIALIZED、NOT_FOUND（含尝试路径）、INVALID_STATE（同进程另一域已初始化）、INVALID_ARGUMENT（domain_id 越界或 ctx 为 NULL）、BAD_ALLOC、ERROR（后端拒绝 Init / CreateParticipant） |
| shutdown_context  | —                             | Participant 先释放、后端 hold 后释放（最后一个 hold 触发 Backend::Shutdown()）；ctx.impl 置空 | INVALID_ARGUMENT（null）、INVALID_STATE（仍有 node 存活；**句柄保持有效**，不释放任何东西）                                                                                      |
| context_is_valid  | —                             | 布尔                                                                        | 永不失败（null ⇒ false）                                                                                                                                       |

**幂等**：shutdown_context 对已 shutdown 或零初始化的句柄返回 OK。

### 3.5 node.hpp

| 函数                                     | 前置                                                                                                  | 后置                                                                                                       | 错误码                                                                                     |
|----------------------------------------|-----------------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------|
| node_init(node, name, namespace_, ctx) | node 零初始化；ctx 已初始化；name 非空、不超过 255 字节、不含 '/' 与空格；namespace_ 为 NULL 或空（⇒ "/"）或以 '/' 开头，尾部多余的 '/' 被去掉 | 节点在 context 里登记（live_nodes 加 1）                                                                          | INVALID_ARGUMENT、NOT_INITIALIZED（context 未初始化或已 shutdown）、ALREADY_INITIALIZED、BAD_ALLOC |
| node_fini                              | —                                                                                                   | **先 Close() 名下全部 pub/sub**（其实体被释放，之后的 publish/take 报 NOT_INITIALIZED），再摘掉自己；句柄内存仍由调用方自己的 `*_fini` 释放（幂等） | INVALID_ARGUMENT（null）；幂等 ⇒ OK                                                          |
| node_get_name                          | —                                                                                                   | const char*，节点存活期内稳定                                                                                     | null 句柄 ⇒ NULL                                                                          |
| node_get_namespace                     | —                                                                                                   | 规范化后的 namespace                                                                                          | null 句柄 ⇒ NULL                                                                          |

### 3.6 publisher.hpp

| 函数                                        | 前置                                                                              | 后置                                                                                                | 错误码                                                                                                  |
|-------------------------------------------|---------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------|
| publisher_init(pub, node, ts, topic, qos) | 句柄零初始化；node 存活；ts 合法；topic 非空、不超过 255 字节、不以 '/' 结尾（缺省补前导 '/'）；qos 可为 NULL（⇒ 默认） | 后端侧 writer 已建，type identity（type_name + schema_hash）已注册                                           | INVALID_ARGUMENT、NOT_INITIALIZED、ALREADY_INITIALIZED、QOS_INCOMPATIBLE、ALREADY_EXISTS、BAD_ALLOC、ERROR |
| publish(pub, message)                     | message 是该 publisher 类型对应的消息对象（任意 void*，由 ts->serialize 解释）                     | 字节交给传输层；无匹配订阅者时静默丢弃（不阻塞）；序列化缓冲在返回前释放                                                              | INVALID_ARGUMENT（句柄有效但 message 为 NULL）、NOT_INITIALIZED、SERIALIZE_FAILED、QOS_INCOMPATIBLE、ERROR       |
| publish_serialized(pub, bytes, size)      | bytes 非 NULL，或 size == 0（零字节是合法消息）；**其余同 publish**，只是不再调用 ts->serialize  | 同一份信封（type_name + schema_hash 取 publisher 自己的身份）、同一个序号计数器；字节原样交给传输层，rcl 不做任何布局校验（它不知道类型）           | INVALID_ARGUMENT（bytes 为 NULL 而 size > 0，见下）、NOT_INITIALIZED、BAD_ALLOC、QOS_INCOMPATIBLE、ERROR                     |
| publisher_fini                            | —                                                                               | 释放 writer；幂等（已被 node_fini 关掉也是 OK）                                                                | INVALID_ARGUMENT（null）                                                                               |
| publisher_get_topic_name                  | —                                                                               | 规范化后的 topic                                                                                       | 未初始化 ⇒ NULL                                                                                          |
| publisher_get_matched_subscriptions(pub)  | —                                                                               | 中间件当前报告的**已匹配对端订阅数**（直接转发 rmw 的 `Publisher::MatchedSubscriptions()`）；快照；**不含进程内直投订阅**（直投不创建中间件订阅） | 查询类接口：null 或未初始化 ⇒ 返回 **0** 并设置 error state，不返回错误码（与其它 getter 同形）                                    |

**检查顺序（契约）**：先看对象状态，再看参数。因此「未初始化句柄 + NULL message」返回
NOT_INITIALIZED，「已初始化句柄 + NULL message」返回 INVALID_ARGUMENT。

**为什么有两条 publish**：一条给「编译期有类型」的调用方（C++ / 生成代码），一条给
「运行期只有字节」的调用方（Python 客户端、诊断与回放工具）。两者**不是并列的两条语义**：
publish 就是「先 serialize 再 publish_serialized」，共用同一个信封、同一个序号、同一把锁，
所以两条路径写出的样本在对端看来完全一样（docs/design/astra_rclpy.md §3）。

**type guard 不被绕过**：publish_serialized 没有「type_name/schema_hash 参数」，字节只能以
**调用方自己 publisher 的身份**上线；订阅侧的 rcl 校验（§3.7）照旧。因此一个进程无法借这条
路径冒充别人的类型，能走到这里就说明它本来就持有那个类型的 publisher。
参数检查放在对象状态之后：
「已关闭句柄 + NULL bytes」返回 NOT_INITIALIZED，「存活句柄 + NULL bytes 且 size > 0」返回
INVALID_ARGUMENT（这种情况在 ABI 内就是越界读，必须拒绝），「存活句柄 + NULL bytes 且 size == 0」
是合法的空消息。

### 3.7 subscription.hpp

| 函数                                                     | 前置                          | 后置                                                                                                                                                                | 错误码                                                                                                     |
|--------------------------------------------------------|-----------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------|
| subscription_init(sub, node, ts, topic, qos, capacity) | 同 publisher，且 capacity >= 1 | 后端侧 reader 已建（reader QoS 就是传入值，不被后端默认值替代）                                                                                                                         | 同 publisher 加 INVALID_ARGUMENT（capacity 为 0）                                                            |
| take(sub, message, taken)                              | taken 非空                    | 有样本且 type identity 匹配：ts->deserialize 写入 message，*taken = true；队列空：OK 且 *taken = false；**identity 不匹配：丢弃并报 MESSAGE_TYPE_MISMATCH**，*taken = false，message 一个字节都不写 | INVALID_ARGUMENT（message 或 taken 为 NULL）、NOT_INITIALIZED、MESSAGE_TYPE_MISMATCH、DESERIALIZE_FAILED、ERROR |
| subscription_fini                                      | —                           | 释放 reader（它自己从所有 wait set 注销）；幂等                                                                                                                                  | INVALID_ARGUMENT（null）                                                                                  |
| subscription_get_topic_name                            | —                           | 规范化后的 topic                                                                                                                                                       | 未初始化 ⇒ NULL                                                                                             |

**type guard 的两道防线**（docs/02 §3）：后端按订阅侧的 type_name / schema_hash 丢弃不匹配样本
（只告警一次）；rcl 在 take 里**再校验一次** —— 「后端已经过滤」是后端的契约，不是 rcl 的前提，
一旦某个后端把样本递上来，rcl 自己的检查就是最后一道闸。

### 3.8 guard_condition.hpp

trigger_fn / user_data 的语义（本文档定义，实现见 §4.4）：**唤醒观察者**，不是触发源。
astra_rcl_guard_condition_trigger() 先置位并唤醒所有 watching 的 wait set，**之后**在触发线程上
同步调用 trigger_fn(user_data)；NULL 是常态。这样绑定层可以在自己那侧记账而不必让 rcl 依赖它，
同时保证唤醒不被宿主代码拖延。

| 函数                                              | 前置     | 后置                                     | 错误码                                                                |
|-------------------------------------------------|--------|----------------------------------------|--------------------------------------------------------------------|
| guard_condition_init(gc, trigger_fn, user_data) | 句柄零初始化 | 边沿标志 pending = false；**尚未绑定任何中间件实体**   | INVALID_ARGUMENT、ALREADY_INITIALIZED、BAD_ALLOC                     |
| guard_condition_trigger                         | —      | pending = true；若已绑定则同时唤醒；随后调用 hook；不阻塞 | INVALID_ARGUMENT、NOT_INITIALIZED、ERROR（后端拒绝，例如 context 已 shutdown） |
| guard_condition_fini                            | —      | 从所有 wait set 注销；幂等                     | INVALID_ARGUMENT（null）                                             |
| guard_condition_is_triggered                    | —      | pending 快照                             | null 或未初始化 ⇒ false                                                 |

### 3.9 wait_set.hpp

| 函数                                           | 前置                                              | 后置                                                                                                      | 错误码                                                                                                          |
|----------------------------------------------|-------------------------------------------------|---------------------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------|
| wait_set_init(ws, ctx, max_subs, max_guards) | 句柄零初始化；**ctx 非空且已初始化**；两个上限**不全为 0**            | 用 ctx 的 participant 立刻建好底层 wait set，因此**只有 guard condition 的 wait set 也可用**；上限是硬上限（add 超限即失败，不扩容）       | INVALID_ARGUMENT（null 或 caps 全 0）、NOT_INITIALIZED（ctx 未初始化或已 shutdown）、ALREADY_INITIALIZED、BAD_ALLOC、ERROR   |
| wait_set_clear                               | 无线程在 wait 中                                     | 忘掉全部实体（底层 wait set 丢弃后按需重建）；实体本身不受影响                                                                    | INVALID_ARGUMENT、NOT_INITIALIZED、INVALID_STATE（有线程在 wait）                                                    |
| wait_set_add_subscription(ws, sub, added)    | 同上；added 非空                                     | *added = true 表示已登记；重复、超上限、跨 context 一律失败且 *added = false                                               | INVALID_ARGUMENT、NOT_INITIALIZED、ALREADY_EXISTS、INVALID_STATE                                                |
| wait_set_add_guard_condition(ws, gc, added)  | 同上；**不要求先加订阅**                                  | 首次加入时把 guard 绑定到 wait set 的 context participant，并重放积压的触发；已被**另一个** context 绑定的 guard ⇒ INVALID_ARGUMENT | INVALID_ARGUMENT、NOT_INITIALIZED、ALREADY_EXISTS、INVALID_STATE                                                |
| wait(ws, timeout_ns, ready_count)            | ready_count 非空；同一 wait set 同时只有一个线程在里面          | OK：*ready_count 是就绪实体数；TIMEOUT：*ready_count = 0 且 error state 被清空；返回前消费掉已登记 guard 的 pending 边沿          | INVALID_ARGUMENT（ready_count 为 NULL，或空闲 wait set 上的无限等待）、NOT_INITIALIZED、INVALID_STATE（另一个线程已在 wait 中）、ERROR |
| wait_set_fini                                | 无其它线程在 wait 中（否则它会**阻塞**到该 wait 返回，`impl` 依旧安全） | 释放底层 wait set 与它持有的引用；**不动被观察的实体**                                                                      | INVALID_ARGUMENT（null）                                                                                       |

timeout_ns 语义：小于 0 表示直到有事件；0 表示只轮询一次。

### 3.10 timer.hpp

```c
typedef int64_t (*astra_rcl_clock_ns_fn)(void* user_data);
typedef struct astra_rcl_clock_t { astra_rcl_clock_ns_fn now_ns; void* user_data; } astra_rcl_clock_t;
typedef void (*astra_rcl_timer_callback_t)(void* user_data);

astra_rcl_ret_t astra_rcl_timer_init(astra_rcl_timer_t* timer,
                                     const astra_rcl_clock_t* clock,   /* 可空 */
                                     int64_t period_ns,
                                     astra_rcl_timer_callback_t callback,
                                     void* user_data);
```

语义（与 ROS 2 对位）：

- init：deadline = now + period；clock 为 NULL ⇒ 内建 SteadyClock。
- is_ready()：now >= deadline；从不阻塞；时钟读取失败返回 false（error state 说明原因）。
- time_until_next()：max(0, deadline - now)；未初始化返回 -1。
- call()：now < deadline ⇒ OK 的空操作（不改 deadline、不调回调）；now >= deadline ⇒ 调用回调，
  然后 deadline = now + period（**ROS 2 语义**：迟到的 call 不补跑，避免连环触发）。
  回调在**不持锁**的情况下执行，因此回调里可以再查询或重置同一个 timer。
- reset()：deadline = now + period，丢弃当前 deadline；不触发回调。
- fini()：幂等；之后 is_ready 为 false、call 与 reset 报 NOT_INITIALIZED。

| 函数                    | 错误码                                                                                                           |
|-----------------------|---------------------------------------------------------------------------------------------------------------|
| timer_init            | INVALID_ARGUMENT（句柄 NULL、callback 为 NULL、period_ns 小于等于 0、clock->now_ns 为 NULL）、ALREADY_INITIALIZED、BAD_ALLOC |
| timer_is_ready        | 永不失败（false）                                                                                                   |
| timer_time_until_next | 永不失败（-1）                                                                                                      |
| timer_call            | INVALID_ARGUMENT（句柄 NULL 或无回调）、NOT_INITIALIZED、ERROR（时钟失败）                                                    |
| timer_reset           | INVALID_ARGUMENT、NOT_INITIALIZED、ERROR                                                                        |
| timer_fini            | INVALID_ARGUMENT（null）                                                                                        |

### 3.11 errors.hpp

- astra_rcl_ret_to_string(ret)：稳定名字（"ASTRA_RCL_RET_TIMEOUT" 等），越界 ⇒
  "ASTRA_RCL_RET_UNKNOWN"，永不 NULL。这些字符串属于诊断契约，不得改名。
- astra_rcl_get_error_string()：调用线程当前 error state 的文本；无错误时是 ""（不是 NULL）。
  指针在下一次该线程失败前有效 —— 所以读出来要立刻拷贝。

### 3.12 不透明类型的归属关系

| 对象                                               | 创建者                  | 拥有者 | 谁必须 fini                       | 父对象关系                                  |
|--------------------------------------------------|----------------------|-----|--------------------------------|----------------------------------------|
| astra_rcl_context_t                              | 调用方声明 + init_context | 调用方 | shutdown_context               | 拥有唯一 Participant 与后端 hold              |
| astra_rcl_node_t                                 | 调用方 + node_init      | 调用方 | node_fini                      | 在 context 里登记；live_nodes 阻止 context 早退 |
| astra_rcl_publisher_t / astra_rcl_subscription_t | 调用方 + *_init         | 调用方 | 自己的 *_fini（**或** node_fini 代劳） | 属于创建它的 node；自身持有 node 引用               |
| astra_rcl_guard_condition_t                      | 调用方 + init           | 调用方 | guard_condition_fini           | 首次被 wait set 加入时绑定到该 context           |
| astra_rcl_wait_set_t                             | 调用方 + init           | 调用方 | wait_set_fini                  | 绑定到 init 时显式传入的 context（并持有它的引用）       |
| astra_rcl_timer_t                                | 调用方 + init           | 调用方 | timer_fini                     | 无父对象（只持有周期与 deadline）                  |

### 3.13 线程安全声明

| API                                | 多线程                                                                                                |
|------------------------------------|----------------------------------------------------------------------------------------------------|
| init_context / shutdown_context    | 可并发，但语义上应由一个线程管理生命周期                                                                               |
| publish（同一 publisher）              | 允许（内部有互斥），但 astra_rmw 只承诺「一次一个线程」，rcl 不放大这个承诺                                                      |
| take（同一 subscription）              | 同上                                                                                                 |
| wait（同一 wait set）                  | **不允许**并发：第二个线程立即得到 INVALID_STATE；add / clear 与并发 wait 同样返回 INVALID_STATE（不阻塞）；fini 会阻塞到在途 wait 返回 |
| guard_condition_trigger            | 任意线程、非阻塞（典型用法：信号或 IO 线程触发，executor 线程 wait）                                                        |
| is_ready / time_until_next / reset | 任意线程（内部互斥，快照语义）                                                                                    |
| *_fini                             | 与同一对象上的其它调用并发**不允许**（文档化的调用方责任）                                                                    |

### 3.14 图查询与字节级取样（graph.hpp / sample.hpp）

本版新增两个头文件，都是**纯追加**：既有函数签名、语义、结构体布局一律不变。

#### 3.14.1 为什么挂在 `astra_rcl_context_t` 上

图查询由"调用者所在 participant"回答，而 participant 自己就在图里。一个"专门用来看图"的
新 participant 会让 `get_participants()` 永远多 1、`count_endpoints()` 把工具自己的端点算进去。
所以四个查询的入参都是 `const astra_rcl_context_t*`：用谁的图就用谁的 participant，
"域里有多少 participant"因此可以原样回答。

#### 3.14.2 四个查询

```c
astra_rcl_ret_t astra_rcl_get_topic_names_and_types(const astra_rcl_context_t*, astra_rcl_topic_names_and_types_t*);
astra_rcl_ret_t astra_rcl_count_endpoints(const astra_rcl_context_t*, const char* topic, size_t* publishers, size_t* subscribers);
astra_rcl_ret_t astra_rcl_get_participants(const astra_rcl_context_t*, astra_rcl_string_array_t* guids);
astra_rcl_ret_t astra_rcl_get_endpoint_info(const astra_rcl_context_t*, const char* topic, astra_rcl_endpoint_info_array_t* endpoints);
```

语义与 `astra::rmw::Participant` 的四个方法**逐条对齐**（`astra_rmw/include/astra/rmw/participant.hpp`）：

| 情况 | 行为 |
| --- | --- |
| 域里什么都没有 | `ASTRA_RCL_RET_OK` + 空数组（"没有"是答案，不是 `NOT_FOUND`） |
| 后端没实现该查询（`rmw kUnsupported`） | `ASTRA_RCL_RET_UNSUPPORTED`，绝不假装知道域内容 |
| context 未初始化/已 shutdown | `ASTRA_RCL_RET_NOT_INITIALIZED` |
| 后端报错 | `FromRmwResult()` 映射（`kBackendFailure` → `ASTRA_RCL_RET_ERROR`），错误串带 `astra_rmw:` 细节 |
| 查询成功 | 出参**先清空**再填充：上一次调用的结果不会残留 |

#### 3.14.3 内存归属（调用方释放）

```c
struct astra_rcl_string_array_t { char** data; size_t size; size_t capacity; astra_rcl_allocator_t allocator; };
struct astra_rcl_topic_names_and_types_t { astra_rcl_string_array_t names, type_names, schema_hashes; };
struct astra_rcl_endpoint_info_t { char* guid; bool is_publisher; char* type_name; char* schema_hash; };
struct astra_rcl_endpoint_info_array_t { astra_rcl_endpoint_info_t* data; size_t size; astra_rcl_allocator_t allocator; };
```

规则与既有的 `astra_rcl_serialized_message_t` 完全一致：

1. 调用方先 `*_init(&out, allocator)`（`allocator` 为 null 表示进程默认分配器）；
2. rcl 用**这个** allocator 分配数组、字符串与记录，调用方不需要、也不能逐条 free；
3. 调用方最后 `*_fini(&out)` 一次性全部释放，`fini` 幂等（第二次调用、对全零结构体都返回 OK）；
4. `init` 一个仍然有内容的数组返回 `ASTRA_RCL_RET_INVALID_STATE`（避免静默泄漏）；
5. 结果**不与 context 同寿命**：读完之后 context 关了也不影响已拷贝出来的字符串。

`astra_rcl_topic_names_and_types_t` 的三个数组**等长且按下标对齐**（本栈一个 topic 只有一个业务类型）；
`schema_hashes[i]` 可能是空串（对端没写 USER_DATA），`type_names[i]` 此时是后端看到的 vendor 类型名。

#### 3.14.4 字节级取样（`astra_rcl_take_serialized`）

`astra_rcl_take()` 是"带类型的读者"：它把 bytes 反序列化进调用方的消息，因此**编译期**就得知道类型。
诊断工具往往只有运行期才知道类型（从图里查），于是 `sample.hpp` 提供另一半：

```c
struct astra_rcl_sample_t {
    char* type_name; char* schema_hash;          /* 信封里的业务身份，本结构体拥有 */
    int64_t sequence_number; int64_t stamp_sec; uint32_t stamp_nanosec;
    astra_rcl_serialized_message_t payload;      /* 本结构体拥有 */
};
astra_rcl_ret_t astra_rcl_take_serialized(astra_rcl_subscription_t*, astra_rcl_sample_t*, bool* taken);
```

- 订阅对象仍是 `astra_rcl_subscription_init()` 建的普通读者，只是**从不调用** `deserialize`；
  因此消息类型的 vtable 里 `create_message`/`deserialize` 可以为"拒绝"占位实现
  （`astra_rclcpp` 的 `SerializedSubscription` 就是这么做的）。
- `rcl` 的类型守卫照旧生效：`type_name`/`schema_hash` 与订阅不一致的样本被丢弃并报
  `ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH`（`*taken=false`），外来字节永不外泄。
- `sample` 在写入前先清空（释放上一次的字符串与 payload，保留 allocator），所以忘记 fini
  不会让旧数据"粘"到新样本上；`astra_rcl_sample_fini()` 幂等。
- 空队列 = `ASTRA_RCL_RET_OK` + `*taken == false`；分配失败 = `ASTRA_RCL_RET_BAD_ALLOC`。

#### 3.14.5 明确不做的事

- 不给远端端点 QoS（DDS builtin 视图里没有，编造比空着更糟）；
- 不给节点名 / pid / host（那是 `astra_rclcpp` 的 `/astra/discovery_info`，D19 的分工）；
- 不做"等到达标"的语义：超时策略属于调用方（工具用 `--timeout-ms` 轮询）。

## 4. 内部结构

### 4.1 文件划分

| 文件                                 | 职责                                                                                       |
|------------------------------------|------------------------------------------------------------------------------------------|
| include/astra/rcl/detail/state.hpp | 内部契约：RefCounted、Guarded* 异常闸门、SetError(f)、TypeSpec、BackendLease / BackendSupply、七个状态类的声明 |
| src/state.cc                       | 错误文本、返回码映射、QoS 校验与转换、分配器转换、类型支持捕获、topic 规范化、**LogSink 转发器**                              |
| src/backend_supply.cc              | 插件路径回退、BackendRegistry 交互、按引用计数的 Init / Shutdown、域冲突检测                                   |
| src/context.cc                     | ContextState 加载 5 个 context C 函数                                                         |
| src/node.cc                        | NodeState（子实体登记与级联关闭）加 4 个 node C 函数                                                     |
| src/publisher.cc                   | PublisherState::Publish（序列化 → SerializedMessage）加 4 个 C 函数                               |
| src/subscription.cc                | SubscriptionState::Take（type guard 加反序列化）加 4 个 C 函数                                      |
| src/guard_condition.cc             | GuardState（边沿与惰性绑定）加 4 个 C 函数                                                            |
| src/wait_set.cc                    | WaitSetState（上限、重复、惰性底层 wait set、边沿消费）加 6 个 C 函数                                         |
| src/timer.cc                       | TimerState 加内建 SteadyClock 适配，加 6 个 C 函数                                                 |
| src/types.cc                       | 分配器、QoS、序列化消息的 C 函数，以及分配器布局的 static_assert                                               |
| src/errors.cc                      | ret_to_string 与 get_error_string                                                         |

### 4.2 对象树与引用计数

```text
handle --1--> ContextState --1--> BackendLease(名字/域) --(进程级计数)--> rmw::Backend
                     --1--> rmw::Participant
handle --1--> NodeState --1--> ContextState            (子对象持有父引用)
                 --raw--> RefCounted* 子实体（publisher/subscription，不强引用）
handle --1--> PublisherState --1--> NodeState          (子对象持有父引用)
handle --1--> SubscriptionState --1--> NodeState
handle --1--> GuardState        (无父；绑定后持有 rmw::GuardCondition)
handle --1--> WaitSetState      (持有加入实体的引用，加 rmw::WaitSet)
handle --1--> TimerState        (无父)
```

规则（RefCounted：Retain() / Release() / Close()）：

1. **每个句柄恰好一份引用**：init 时 refs = 1，fini 时先 Close() 再 Release() 并把 impl 置 NULL。
   因此「fini 后使用」是 NULL 检查而不是悬垂指针。
2. **子 → 父持有强引用**（publisher → node → context），父不会在子脚下消失。
3. **父 → 子是裸指针**（node 的 children_；wait set 对加入实体另计一份引用），且由**双方**在
   Close() 里撤销：node_fini 遍历子实体调用 Close()，publisher_fini 也会从 node 摘下自己。
   这条「单向引用」是整棵对象图**无环**的原因（否则 node 与 publisher 互相持有就会泄漏）。
4. Close() 幂等且不抛异常；Release() 在计数归零时 delete this。
5. 父对象 Close() 时**先放掉自己的锁**再挨个关子实体（子实体的 Close 会去拿父的锁做摘除），
   这就是锁序「子 → 父」单向的原因。

### 4.3 WaitSet 在 init 时就绑定 context

astra_rmw 的 WaitSet 只能由某个 Participant 创建，所以 context 是 wait set 的**构造参数**：

    astra_rcl_wait_set_init(ws, context, max_subscriptions, max_guard_conditions);

init 时立刻用 `context->participant()` 建好底层 wait set，并持有 context 的引用。由此：

- **只有 guard condition 的 wait set 是一等公民**：guard 绑定到 context 的 participant 即可，不需要先加
  一个订阅。早期草案用「第一次 add 时惰性绑定」，代价是调用方必须知道「先加订阅」这条隐含顺序 ——
  那是接口缺陷（调用方要猜），已修正为显式参数。
- **实体归属静态可查**：来自另一个 context 的订阅或 guard ⇒ INVALID_ARGUMENT，而不是「加入成功但永远
  不会被唤醒」。
- clear 之后**立刻**用同一个 participant 重建底层 wait set（astra_rmw 没有逐实体移除），因此 clear 之后
  wait set 依旧可用。
- context 先被 shutdown ⇒ 底层 wait set 还在（rmw 允许它活得比 participant 久），之后任何 add/wait
  都返回 NOT_INITIALIZED，不会崩。
- 没有任何实体时：有限超时 ⇒ 立即 TIMEOUT；无限超时 ⇒ INVALID_ARGUMENT（一条永远回不来的等待是 bug）。

### 4.4 GuardCondition 的边沿语义

两处状态：rcl 层的 pending_（原子）与中间件层的 guard（首次绑定时创建）。

- trigger()：先 pending_ = true，再（若已绑定）调用 rmw guard 的 Trigger()，最后调用 hook。
- bind()（在 wait_set_add_guard_condition 里）：创建 rmw::GuardCondition 后检查 pending_，
  为真就补一次 Trigger() ⇒ **绑定前触发的唤醒不丢**。
- wait() 返回后对已登记的每个 guard 执行 ConsumePending()（pending_ = false 加 TakeTrigger()）⇒
  触发是**边沿**，一次唤醒只唤醒一次 wait。rmw 的 Wait 只回报「就绪实体数」而不知道是哪个 guard，
  所以统一消费（消费不存在的触发是无害的）。
- 多等待者：同一 guard 若被两个 wait set 观察，一次触发可能让两者都返回（边沿语义允许）。

### 4.5 LogSink 桥（D2 的落地路径）

```text
后端(插件) --LogSink.log(user_data = backend 名)--> astra_rcl::ForwardBackendLog
   --> astra::logging 的 logger "astra.rcl.rmw.<backend>"
   --> Sink 列表（默认 ConsoleSink(stderr)）
```

- 后端 level 映射：0 → DEBUG、1 → INFO、2 → WARN、3 及以上 → ERROR；用 `LogStream`（流式接口的
  程序化构造，带后端名走具名 logger）**标准行格式**（时间戳、Level、进程名、消息，可选 File Context /
  Function Name），而不是手搓结构体；kind 与 logger 名都是运行时值，六个用户宏只覆盖默认 logger 的固定档位（D24）。
- **无悬挂风险**：LogSink::user_data 指向 BackendSupply::Entry::name（进程生命周期稳定的
  std::string），而不是 ContextState。因此即使第一个 context 先 shutdown、第二个 context 还在用
  同一个后端，后端也不会回调到已释放的对象。
- 转发器是 noexcept 的（catch (...) 兜底）：日志失败绝不能变成后端崩溃。
- 安装点：BackendSupply::Acquire() 在第一次 Backend::Init(options) 时塞入 BackendOptions::log_sink；
  后端已初始化时 Init 是幂等的空操作，而转发器本身无状态，所以「谁装的」不影响语义。
- 测试见 §7（astra_rcl.log_sink）。

### 4.6 后端加载生命周期

**解析顺序**（BackendSupply::Acquire）：

1. 本进程已经 hold 了同名后端 ⇒ 复用（并检查域一致）；
2. BackendRegistry::Find(name) 命中（别处已注册或已加载）⇒ 复用；
3. backend_library_path 非空 ⇒ **只试这一条**；
4. 否则按"进程自身位置"推导候选目录（**默认无需任何环境变量**）：
    - `$ASTRA_RMW_LIBRARY_DIR/libastra_rmw_<name>_cpp.so`（设置了才用）；
    - 可执行文件所在目录：`<dir>/<file>`、`<dir>/astra_rmw_<name>_cpp/<file>`、`<dir>/../astra_rmw_<name>_cpp/<file>`、
      `<dir>/../lib/<file>`；
    - 本共享库（libastra_rcl.so）所在目录：同样的四种相对位置（构建树里后端 .so 在 `<build>/astra_rmw_<name>_cpp/`）；
    - 最后才是裸文件名 `libastra_rmw_<name>_cpp.so`（交给动态加载器的默认搜索路径）；
      去重后逐条尝试。**构建树里直接运行示例/工具不需要设置任何环境变量**——这是回归用例
      （CTest 全部不再注入 `ASTRA_RMW_LIBRARY_DIR`，从而任何定位退化都会立刻暴露）。
5. 逐条调用 BackendRegistry::LoadLibrary()，把每次失败的 "code_name: message" 累积进错误文本。

因为 astra_rmw 是共享库，**本模块与后端插件看到的是同一个 `BackendRegistry`**：rcl 加载、
Find、按引用计数 Init/Shutdown 的，就是插件宿主进程里那份注册表（静态链接时代各 .so 各一份，
这也是模块默认改共享库的另一个动因）。

**失败文本**（可定位）示例：

    astra_rcl: init_context: no backend named 'no_such_backend' is registered in this process
    and no library could be loaded; ASTRA_RMW_LIBRARY_DIR is not set; tried:
    libastra_rmw_no_such_backend_cpp.so -> kNotFound: astra_rmw: BackendRegistry::LoadLibrary:
    dlopen(...) failed: libastra_rmw_no_such_backend_cpp.so: cannot open shared object file ...

另一个分支：库加载成功但注册成了别的名字 ⇒
"library '<path>' loaded but no backend named 'x' registered (known backends: 'fake')"。

**Init / Shutdown 的引用计数**：每个 context 一份 hold；第一个 hold 触发 Init(options)
（带 LogSink 与新域），最后一个 hold 释放时 Shutdown()。这样「一个进程多次 init/fini context」总能
拿到一个配置正确的后端，而不是复用上一次的 LogSink 或域。

**域约束**：astra_rmw 的后端是进程单例，一个进程只能有一个域。第二个 context 若要求另一个域 ⇒
ASTRA_RCL_RET_INVALID_STATE 并说明「一个进程一个域」（不做静默忽略）。

**退出路径**：BackendSupply 析构时 Shutdown 剩余后端并把 g_supply_destroyed 置真，之后的
BackendLease 析构不再触碰注册表（避免静态析构顺序问题）。

### 4.7 一次 publish 与一次 take

```text
publish(pub, msg):
  lock(pub.mutex); if (!writer) NOT_INITIALIZED
  serialized = {}; serialized.allocator = 默认分配器
  ts->serialize(msg, &serialized, &serialized.allocator)  --false--> SERIALIZE_FAILED（不发送）
  --> Deliver(bytes, size)                     （下面第 3 行起到末尾，两条路径共用）

publish_serialized(pub, bytes, size):
  if (bytes == NULL && size > 0) INVALID_ARGUMENT
  lock(pub.mutex); if (!writer) NOT_INITIALIZED
  --> Deliver(bytes, size)

Deliver(bytes, size):
  out.type_name / out.schema_hash = ts 的副本（publisher 自己的身份，调用方给不了）
  out.payload = copy(serialized.buffer, serialized.size)   （size 为 0 时不 assign）
  out.sequence_number = ++seq；out.stamp = rcutils 墙钟
  fini(serialized)                                          （RAII 守卫，异常路径同样释放）
  writer->Publish(out) -----------------------------失败---> 映射 rmw 错误码

take(sub, msg, taken):
  *taken = false
  lock(sub.mutex); if (!reader) NOT_INITIALIZED
  reader->Take(&incoming, taken, &has_more) --------失败---> 映射 rmw 错误码（*taken = false）
  if (!*taken) return OK
  if (incoming.type_name != ts.type_name || incoming.schema_hash != ts.schema_hash)
        return MESSAGE_TYPE_MISMATCH        （*taken = false，msg 不动）
  view = { incoming.payload.data(), size, capacity = size, allocator = {} }
  ts->deserialize(&view, msg) ----------------------false---> DESERIALIZE_FAILED（*taken = false）
  return OK
```

## 5. 失败与边界

### 5.1 astra::rmw::ErrorCode → astra_rcl_ret_t

| rmw                                      | rcl                   |
|------------------------------------------|-----------------------|
| kOk                                      | OK                    |
| kInvalidArgument                         | INVALID_ARGUMENT      |
| kNotInitialized                          | NOT_INITIALIZED       |
| kAlreadyExists                           | ALREADY_EXISTS        |
| kNotFound                                | NOT_FOUND             |
| kQosIncompatible                         | QOS_INCOMPATIBLE      |
| kSchemaMismatch                          | MESSAGE_TYPE_MISMATCH |
| kSerializeFailed                         | SERIALIZE_FAILED      |
| kDeserializeFailed                       | DESERIALIZE_FAILED    |
| kUnsupported                             | UNSUPPORTED           |
| kTimeout                                 | TIMEOUT               |
| kProtocolVersionMismatch、kBackendFailure | ERROR                 |

错误文本保留两段信息："astra_rcl: <rcl 函数>: <rmw code_name>: <rmw message>"。

### 5.2 fini 顺序矩阵（除最后一列外全部允许）

| 操作顺序                                 | 结果                                                    |
|--------------------------------------|-------------------------------------------------------|
| pub_fini → node_fini                 | OK：pub 已从 node 摘下，node 只关剩下的                          |
| node_fini → pub_fini                 | OK：node 已替 pub 关掉实体；pub 的 fini 只需释放句柄状态（Close 幂等）     |
| sub_fini → wait_set_fini             | OK：sub 已从 wait set 注销；wait set 仍可观察其它实体               |
| wait_set_fini → sub_fini             | OK：wait set 不拥有实体                                     |
| guard_condition_fini → wait_set_fini | OK：guard 析构时从 wait set 注销                             |
| node_fini → shutdown_context         | OK（唯一合法顺序）                                            |
| shutdown_context → node_fini         | **拒绝**：shutdown_context 返回 INVALID_STATE，context 保持有效 |
| 未 shutdown 就丢弃 context 句柄            | 内存泄漏（ContextState 未被释放）—— 文档化的调用方责任                   |

### 5.3 幂等性

所有 *_fini、shutdown_context、wait_set_clear、serialized_message_fini、init_options_fini 都幂等
（重复调用返回 OK）。init **不**幂等（重复 ⇒ ALREADY_INITIALIZED），因为静默忽略第二次 init
会掩盖「一个参数被丢弃」的事实。

### 5.4 边界输入速查

| 输入                                           | 结果                            |
|----------------------------------------------|-------------------------------|
| 任意 T* 为 NULL                                 | INVALID_ARGUMENT              |
| 句柄 impl 为 NULL（含 fini 之后）                    | NOT_INITIALIZED（fini 本身例外：OK） |
| node_init 名字为空、含 '/'、含空格                     | INVALID_ARGUMENT              |
| node_init namespace 缺前导 '/'                  | INVALID_ARGUMENT              |
| namespace 为 NULL 或 ""                        | 规范化为 "/"                      |
| topic 为 "" 或 "/"、以 '/' 结尾、超过 255 字节          | INVALID_ARGUMENT              |
| topic 无前导 '/'                                | 补成 "/x"（get_topic_name 返回补好的） |
| schema_hash 不是 32 位小写十六进制（含大写）               | INVALID_ARGUMENT              |
| subscription_init(capacity = 0)              | INVALID_ARGUMENT              |
| qos.depth == 0 且 history 是 keep_last         | INVALID_ARGUMENT              |
| qos 任一 duration 为负                           | INVALID_ARGUMENT              |
| wait_set_init(0, 0)                          | INVALID_ARGUMENT              |
| wait(ws, -1) 且无实体                            | INVALID_ARGUMENT              |
| wait(ws, t >= 0) 且无实体                        | TIMEOUT（不阻塞）                  |
| timer_init(period_ns <= 0) 或 callback 为 NULL | INVALID_ARGUMENT              |
| domain_id 大于 INT32_MAX                       | INVALID_ARGUMENT              |

### 5.5 并发与锁序

锁序严格单向、无环：TimerState.mutex、GuardState.mutex、BackendSupply.mutex_ 是叶子；
PublisherState / SubscriptionState 的 Close 先放自己的锁、再取 NodeState.mutex_；
NodeState::Close 先放自己的锁、再挨个关子实体；ContextState::Close 先放锁、再析构 participant
与 lease。BackendSupply.mutex_ 在 Init / Shutdown 期间持有（context 初始化因此串行化；后端不会
回调进 rcl 的锁）。WaitSetState.mutex_ 用 try_lock：与 wait 冲突时立刻返回 INVALID_STATE 而不是
阻塞，避免「add 阻塞在一个等它来唤醒的 wait 后面」这种死锁。

### 5.6 已知边界（诚实清单）

1. **一个进程一个 DDS 域**：来自「后端是进程单例」。第二个域得到明确的 INVALID_STATE。
2. **一个 wait set 只服务一个 context**：跨 context 的实体被明确拒绝（§4.3）。
3. **wait set 的上限是硬上限**：不扩容，换来可预测的存储上界。
4. **publish 有一次拷贝**：C 缓冲 → std::vector（§2.2），不在热路径上。
5. **不保证 publish 的跨线程顺序**：同一 publisher 由调用方串行化（astra_rmw 的契约）。
6. **消息对象所有权留在调用方**：rcl 从不调用 create_message（它留给绑定层）。
7. **wait 会消费 guard 的边沿**：因此两个 wait set 共用一个 guard 时，一次触发可能唤醒两者。
8. **wait set 的 fini 会阻塞在途 wait**：不允许「销毁一个正在等待的 wait set」（§3.13）。

## 6. 扩展点

### 6.1 新增一个消息类型（**不改本模块任何代码**）

调用方（未来的 astra_idl 生成代码、rclcpp、Python 绑定）填一个 astra_rcl_message_type_support_t：
两个字符串加四个函数指针。不变量与守住方式：

- astra_rcl/** 零改动，不需要重新编译 libastra_rcl.so；
- rcl 不 include 具体类型的头文件，也不链接 Protobuf —— 由「本模块的 ldd 里没有 protobuf」和
  「grep typesupport/protobuf 在 astra_rcl/src 与 include 下无命中」两条静态检查守住；
- 护栏：test/idl_type_support.hpp 用**真生成的 IDL 类型**手写这个桥（S6 起不再有 protoc 产物）；
  一旦 vtable 的语义不够用，这个文件会先编译不过。

### 6.2 新增一个后端（**不改本模块任何代码**）

写一个 astra_rmw 后端 .so（三个 astra_rmw_backend_* 导出符号），改配置即可：
options.backend_name = "<name>" 加 options.backend_library_path，或者把库放到 ASTRA_RMW_LIBRARY_DIR。
不变量与护栏：

- astra_rcl/** 零改动 —— 这一点由 astra_rcl.context、take_mismatch、wait_set 共同证明：它们跑在
  一个**完全独立于 DDS** 的第二个后端（test/plugins/fake_backend.cc）上，而加载它的路径就是产品
  后端的同一段代码（backend_library_path），没有任何测试后门；
- 插件 ABI 版本不对、符号缺失、注册名不匹配，都落到可定位错误（docs/design/astra_rmw.md §3.7）。

### 6.3 未来语言绑定

- 只绑 C ABI：不需要 C++ 模板、Protobuf 或 DDS。
- 唯一额外工作：为目标语言的消息类型写一个 C vtable（impl 字段留给绑定层自己用，rcl 只搬不解释）。
- 不变量：新增绑定**不修改** astra_rcl。

### 6.4 接口演进规则（何时必须升 ABI）

- 允许（不升 ABI）：在枚举末尾追加返回码；在结构体末尾追加字段（旧调用方看到零值）；新增函数。
- 必须升 ABI：改动任一结构体字段顺序或类型、改动已有函数签名、改动 ASTRA_RCL_EXPORT 的可见性约定。
- QoS 维度追加 = 改 astra_rcl_qos_t 的末尾字段，并同步 docs/02 §6 的映射表。

## 7. 测试策略

### 7.1 用例清单（9 个 CTest：44 个 gtest 用例 + 1 个纯 C 用例 + 1 个符号用例）

| CTest                   | 文件                           | 用例数      | 断言的不变量                                                                                                                                                                                                                                                                                                         |
|-------------------------|------------------------------|----------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| astra_rcl.context       | test/test_context.cc         | 11       | init_options 默认值与清零；重复 init；**活跃 node 时 shutdown 被拒且 context 仍可用**；node 名字与 namespace 的校验和规范化；node_fini 代管 pub/sub（之后 publish/take 报 NOT_INITIALIZED，pub 自己的 fini 变空操作）；publisher 参数校验（NULL、坏 hash、空 topic、坏 QoS、重复 init）；capacity = 0；未初始化就 publish/take 的「先状态后参数」；未知后端列出全部尝试路径；插件注册名不匹配的报错                   |
| astra_rcl.take_mismatch | test/test_take_mismatch.cc   | 5        | **不同 schema_hash 的样本 ⇒ MESSAGE_TYPE_MISMATCH，taken = false，message 未被写入**；之后同 identity 的样本仍能收到；deserialize 失败 ⇒ DESERIALIZE_FAILED；serialize 失败 ⇒ SERIALIZE_FAILED 且队列仍为空；ret_to_string 的全码表                                                                                                                   |
| astra_rcl.wait_set      | test/test_wait_set.cc        | 12       | 上限、重复、(0,0)、null context 的拒绝；**超时返回 TIMEOUT 且 error state 为空**；有数据唤醒；**绑定前触发不丢**；**另一个线程触发能释放阻塞的 wait**；一次触发只唤醒一次 wait；并发 wait ⇒ INVALID_STATE；clear 之后超时、可重新加入；guard 占用上限；空 wait set 的无限等待被拒；**只有 guard condition 的 wait set：先超时、再被另一个线程 trigger 唤醒、唤醒后边沿被消费**；**另一个 context 的实体被拒**；fini 幂等且不影响实体            |
| astra_rcl.publisher     | test/test_publisher.cc       | 2        | **已匹配订阅数**：null 与未初始化句柄 ⇒ 0 且 error state 有内容；同 topic 的对端订阅 ⇒ 1（另一 topic 的订阅不计）；对端 fini 后回落到 0；publisher fini 后 ⇒ 0 + error state                                                                                                                                                                              |
| astra_rcl.timer         | test/test_timer.cc           | 8        | 参数校验（NULL callback、非正周期、坏 clock）；到期前后的 is_ready；call 只触发一次并重置 deadline；早调是空操作；reset 从 now 重新计时且不回调；time_until_next；默认时钟（SteadyClock）已上弦且单调；重复 init、幂等 fini、fini 之后的行为                                                                                                                                          |
| astra_rcl.e2e           | test/test_e2e.cc             | 4        | **真实 Cyclone 后端加真 IDL 消息的逐字段往返**（string / double / int64 / repeated / bytes，含 NUL 字节）；**QoS 真的到了后端**（best-effort writer 配 reliable reader 永不匹配，同一个 writer 的 best-effort reader 正常收到）；history depth 与 lifespan 被接受且实体可用；**真实后端上 `publisher_get_matched_subscriptions` 从 0 经发现变为 ≥1（2 s 预算），对端 fini 后回落 0** |
| astra_rcl.log_sink      | test/test_log_sink.cc        | 2        | **后端诊断经 LogSink 进入本进程注册的 `OstreamSink`**（该用例用 `set_formatter` 把 level 与 logger 名放进行里——`{logger}` 占位符已随 D24 删除，默认行只有 Timestamp/Level/ProgressName/Message——然后断言记录行里的 [WARN]、[astra.rcl.rmw.<backend>] 与 schema 不匹配文本），同一记录也出现在第二个 sink（ConsoleSink/stderr）上，且 `statistics().written` 增长；失败的 init 不留下半配置的桥 |
| astra_rcl.c_consumer    | test/c_consumer.c            | 1（进程退出码） | **C 编译器**编出来的程序走完 context → node → publisher → publish → wait_set(init/add/wait) → subscription → take → fini → shutdown，消息是纯 C 的 struct                                                                                                                                                                       |
| astra_rcl.abi_exports   | test/check_abi_exports.cmake | 1        | nm -D --defined-only 的全部符号以 astra_rcl_ 开头，且数量不少于 40                                                                                                                                                                                                                                                            |

### 7.2 纯 C 消费者（test/c_consumer.c）

- 由 **C 编译器**编译（C_STANDARD 11，gcc 生成 .o），只 include include/astra/rcl/ 下的头；
  链接目标只有 astra::rcl（libastra_rcl.so）。因此：
    - 头文件里只要出现一个 C++ 类型，这个目标就编译不过；
    - .so 里缺一个 C++ 运行时符号就链接或运行不过（ldd 能看到 libstdc++）。
- 消息类型是纯 C 的 struct ping_message_t 加手写 vtable（memcpy 序列化），证明 vtable 桥在
  **没有 C++、没有 Protobuf** 的情况下也够用。
- 走的是**真实 Cyclone 后端**（域 90），所以它同时证明「C ABI 能驱动真实 DDS」。

### 7.3 第二个后端作为测试夹具（test/plugins/fake_backend.cc）

- 一个 583 行的 astra_rmw 后端 .so（Name() 返回 "fake"），由测试**通过 rcl 自己的
  backend_library_path 加载** —— 没有为它加任何后门。
- 它故意**不做 type identity 过滤**：这是唯一能让「identity 不匹配的样本」抵达 astra_rcl_take 的
  办法，因为真实后端在递送前就丢掉了。于是 rcl 侧的守卫（MESSAGE_TYPE_MISMATCH）有了真正的用例，
  而不是只存在于代码里。
- 它也让 WaitSet 与 GuardCondition 的用例摆脱 DDS 发现时序，所有「超时、唤醒、消费」断言都是确定的。

### 7.4 需要 mock 的外部依赖，以及被刻意避开的坑

- **时间**：Timer 用注入的假时钟（test/test_timer.cc），没有任何 sleep，用例在 0 ms 内完成。
- **不 mock 的部分**：DDS 收发必须真跑（astra_rcl.e2e），否则 QoS 与 type identity 的断言没有意义。
- **日志断言的两条证据，以及为什么现在能直接断言 sink 对象**：astra_logging 是共享库
  （§2.1），sink 列表与级别是**进程唯一**的注册表，所以测试可以 `set_sinks({OstreamSink, ConsoleSink})`
  然后**直接**断言那条后端记录出现在自己 new 的 `OstreamSink` 里 —— 这是 D2 的正面证明
  （rcl 转发的去向就是这个 sink）。第二条证据是同一个 registry 里的 `ConsoleSink(stderr)`：
  测试另行捕获 stderr，断言同一条记录也在那儿，证明默认输出路径同样通畅。
  （历史备注：模块还是静态库时，每个 .so 各带一份 astra_logging 注册表，测试只能间接读 stderr；
  这正是把模块改成共享库的直接动机之一。）
- **这条断言是"活"的**：交付时做过一次变异检查 —— 把 `options.log_sink.log = nullptr` 后
  用例立刻失败并且失败信息就是 "no backend diagnostic reached the configured sink"，
  改回来即通过。说明它断言的确实是"桥把记录送进了 sink"，而不是别的东西恰好命中字符串。

### 7.5 Sanitizer

ASAN + UBSAN（-fsanitize=address,undefined -fno-omit-frame-pointer）下 8 个测试全绿，且
ASAN_OPTIONS=detect_leaks=1（插件 dlopen 与卸载、句柄生命周期、序列化缓冲都在泄漏检测范围内）。

## 8. 验收标准

### 8.1 硬性判据

1. 配置 + 构建成功，**零警告**（-Wall -Wextra -Wpedantic）。
2. ctest 全绿（含纯 C 消费者与真实 DDS 往返）。
3. ASAN + UBSAN 全绿。
4. nm -D libastra_rcl.so 导出的 43 个符号全部以 astra_rcl_ 开头，无 C++ mangled 名字。
5. 本文 8 节齐全；每个公开函数都有前置、后置与错误码。

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 配置（模块默认共享库；只构建依赖链，其它模块目录可能正在并行开发）
cmake -S . -B build-rcl2 -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl"

# 2) 构建 + 零警告（第一条 grep 必须无输出）
cmake --build build-rcl2 2>&1 | grep -E "warning:|error:"

# 3) 本模块测试，以及整个构建的测试
ctest --test-dir build-rcl2 --output-on-failure -R '^astra_rcl\.'
ctest --test-dir build-rcl2 --output-on-failure

# 4) 用例数（期望 context 11 / take_mismatch 5 / wait_set 12 / timer 8 / publisher 2 / e2e 4 / log_sink 2）
for t in context take_mismatch wait_set timer publisher e2e log_sink; do
  printf '%-14s ' "$t"
  ./build-rcl2/astra_rcl/astra_rcl_${t}_test --gtest_list_tests | grep -c '^  '
done

# 5) 纯 C 消费者（C 编译 + 只链 .so；含 wait_set_init(ws, ctx, ...))
./build-rcl2/astra_rcl/astra_rcl_c_consumer_test

# 6) 动态符号表就是 C ABI（无输出即通过），并数一下导出面（期望 43）
nm -D --defined-only build-rcl2/astra_rcl/libastra_rcl.so | awk '{print $3}' | grep -v '^astra_rcl_'
nm -D --defined-only build-rcl2/astra_rcl/libastra_rcl.so | grep -c ' T astra_rcl_'

# 7) 不依赖 Protobuf / DDS / astra_typesupport，且依赖链是共享库（进程级注册表唯一）
ldd build-rcl2/astra_rcl/libastra_rcl.so | grep -Ei 'astra|protobuf|dds'
grep -rn '#include.*\(typesupport\|dds/dds.h\|google/protobuf\)' astra_rcl/src astra_rcl/include
# log_sink 用例与 libastra_rcl.so 必须指向同一个 libastra_logging.so
ldd build-rcl2/astra_rcl/astra_rcl_log_sink_test | grep -Ei 'astra'

# 8) ASAN + UBSAN
cmake -S . -B build-rcl2-asan -G Ninja \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" \
  -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-rcl2-asan
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build-rcl2-asan --output-on-failure -R '^astra_rcl\.'

# 9) 交付后清掉私有构建目录
rm -rf build-rcl2 build-rcl2-asan
```

实测结果（共享库版本，gcc 9.5、Cyclone DDS 11.0.1、protobuf 3.21.12）：

    build                                         -> 0 warnings
    ctest -R '^astra_rcl\.'                       -> 9/9 passed (0.37 s)
    ctest（整个构建）                              -> 58/58 passed (6.60 s)
    nm -D --defined-only | grep -v '^astra_rcl_'  -> 无输出
    grep -c ' T astra_rcl_'                       -> 43
    ASAN + UBSAN ctest -R '^astra_rcl\.'          -> 8/8 passed
    log_sink 变异检查（log_sink.log = nullptr）    -> 用例失败并报 "no backend diagnostic reached the configured sink"

### 8.3 完成定义（DoD）

- [x] 10 个公开头文件全部自包含（astra_add_header_check），且可被 C 编译（c_consumer）。
- [x] 43 个 C 符号、extern "C"、无异常逃逸、错误文本一律以 "astra_rcl: " 开头。
- [x] 不依赖 astra_typesupport、Protobuf、DDS SDK（ldd 与 grep 可验）。
- [x] LogSink 桥已实现，并由**进程内 sink** 的断言证明（D2 落地，§4.5 与 §7.4），
  另有一条主 sink 变异检查证明断言是活的。
- [x] 只有 guard condition 的 wait set 可用（wait_set_init 显式接收 context，§4.3），有超时与唤醒用例。
- [x] fini 幂等；context 在还有 node 存活时拒绝 shutdown；node 代管其下实体。
- [x] 8 个 CTest 全绿；ASAN + UBSAN 全绿。

### 8.4 未做 / 需要别的模块配合的事项（不留隐雷）

1. **Service / Client**：契约未冻结，本模块不提供（见 astra_rcl/README.md 里的设想列表）。
2. **节点图与统计**：属于 astra_tools。
3. **一个进程多个域**：受 astra_rmw 的后端单例限制；需要 rmw 侧支持多域 participant 才有可能。
   当前以明确错误代替静默的错误行为。
4. **进程内 sink 的断言依赖"模块是共享库"**：若有人用 -DASTRA_BUILD_SHARED=OFF 构建，测试进程与
   libastra_rcl.so 会各带一份 astra_logging 注册表，astra_rcl.log_sink 的**主断言**将失败
   （那正是静态链接下的真实故障，不是测试瑕疵）。结论：本模块的测试要求默认的共享库构建。

