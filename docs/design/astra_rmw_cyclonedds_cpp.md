# astra_rmw_cyclonedds_cpp 模块详细设计

> 状态：M3 交付件。本文与实现不一致时先改本文（docs/03 D6）；本文中标注"实测"的结论
> 都对应一条可重跑的命令或一个测试用例。

## 1. 定位与边界

### 1.1 一句话定位

astra_rmw 接口的 Cyclone DDS 实现：把"统一抽象"落到真实 DDS 上的**唯一一个**模块，
以插件 .so 形态交付，不要求任何调用方感知 DDS 的存在。

### 1.2 做什么（5 条）

1. 实现 astra::rmw 的六个接口：Backend / Participant / Publisher / Subscription /
   WaitSet / GuardCondition，逐符号对应（§3.3）。
2. 导出插件 ABI 的三个 extern "C" 符号，产出 libastra_rmw_cyclonedds_cpp.so（§3.2）。
3. 线协议落地：用 idlc 从 astra_rmw/include/astra/rmw/dds/wire_message.idl（**唯一副本**）
   在**构建目录**生成 wire_message.c/.h，并在 src/wire_codec.cc 做
   astra_dds_WireMessage ↔ rmw::SerializedMessage 的双向转换。
4. QoS 映射（src/qos_mapping.cc，8 个维度，逐项对齐 docs/02 §6）、topic 命名
   （src/topic_naming.cc，对齐 docs/02 §3）、信封身份校验（§4.3）。
5. 插件自证：契约套件 11 例 + 单元测试 + 插件加载测试 + **跨进程 E2E**（§7）。

### 1.3 不做什么（防职责膨胀）

1. **不改 astra_rmw 的接口**，也不复制它的类型：本模块只 #include 它的公开头文件。
   一旦发现"必须改接口才能实现"，正确动作是 status: hand_back，不是就地扩接口。
2. **不做类型序列化**：payload 是不透明字节（docs/02 §4），业务消息的解释在
   astra_typesupport；本模块不链接 protobuf。
3. **不依赖 astra_logging**：诊断只走 rmw::LogSink（docs/03 D2）；未安装 sink 时**静默**，
   绝不 printf/fprintf/std::cerr/std::cout。
4. **不做 executor / 回调调度**：不注册 DDS listener，不产生 DDS 回调线程上的用户代码；
   Take 是拉模式，WaitSet 只负责阻塞等待（docs/00 §7）。
5. **不依赖 rcl/rclcpp**，不实现 node/service/action，不实现进程内零拷贝（那是
   astra_rclcpp 的职责）。

### 1.4 未覆盖的能力与原因（**实测结论**）

| 能力                                     | 本后端的语义                                                                                                             | 原因 / 证据                                                                                                                                                                                                                                                                                          |
|----------------------------------------|--------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| GetTopicNamesAndTypes() 的 discovery 视图 | **本 participant 的进程内登记表**（CreatePublisher/CreateSubscription 注册的 topic -> (type_name, schema_hash)），**不是** DDS 图查询 | Cyclone 11.0.1 无图枚举 API：grep -n 'dds_get_topic_names' /usr/include/dds/dds.h 无输出；公开 API 只有 dds_find_topic(scope, participant, name, type_info, timeout)（需预先知道名字与 typeinfo，且会阻塞到 timeout）。docs/02 §7 已允许"缓存缺失时不阻塞调用"。语义由 test/test_discovery_semantics.cc 断言：另一 participant 创建的 topic **不出现**在列表里 |
| 跨进程 discovery 的程序化视图                   | 不提供                                                                                                                | 同上；跨进程的真实发现只影响 DDS 匹配（MatchedPublishers/MatchedSubscriptions 可见），不进入 GetTopicNamesAndTypes()                                                                                                                                                                                                     |
| 内容过滤（content filtering）                | 不支持                                                                                                                | 单信封协议下 DDS 只看到 WireMessage（docs/02 §1 已记录该代价）                                                                                                                                                                                                                                                    |
| DDS listener / 回调线程                    | 不使用                                                                                                                | docs/00 §7 要求后端线程只做"入队 + 唤醒"；本实现直接不注册 listener，样本由 Take 拉取                                                                                                                                                                                                                                       |
| 零拷贝 / loan API                         | 不使用                                                                                                                | 信封里有 char* 与 sequence<octet>，loan 依赖固定布局样本；且 docs/02 §4 要求后端不做字节解释，拷贝一次即可                                                                                                                                                                                                                        |
| 每业务类型一个 DDS topic 类型                   | 不支持                                                                                                                | docs/02 §1/D1：网络上只有 astra::dds::WireMessage 一种类型                                                                                                                                                                                                                                                 |
| 发送前校验 type/schema 与 publisher 身份一致     | **故意不做**                                                                                                           | 契约用例 d 要求 Publish() 接受与自身身份不同的信封；类型不匹配的防线在接收端（docs/02 §3）                                                                                                                                                                                                                                        |
| domain 的"存在性"校验                        | 不做                                                                                                                 | DDS domain 隐式创建/加入，不存在"找不到 domain"；非法/越界 domain id 按 kInvalidArgument 拒绝（§5）                                                                                                                                                                                                                     |

## 2. 依赖

### 2.1 依赖清单

| 依赖                               | 类型               | 用途                                                                                                                                                                                             |
|----------------------------------|------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| astra::rmw                       | Astra 模块（PUBLIC） | 六个接口、Result/ErrorCode、SerializedMessage、Qos、LogSink、wire_message.idl                                                                                                                           |
| CycloneDDS::ddsc                 | 第三方（PRIVATE）     | DDS C API（dds_create_participant …）。公开头文件不暴露 DDS 类型，所以它不进导出集；实测安装后的 astraTargets.cmake 里 `astra::rmw_cyclonedds_cpp` 只依赖 `astra::rmw`（`grep -c CycloneDDS` = 0），使用者无需 find_package(CycloneDDS) |
| CycloneDDS::idlc                 | 构建期工具            | 从唯一 IDL 生成 wire_message.c/.h 到构建目录                                                                                                                                                             |
| Threads::Threads                 | 系统               | std::mutex / std::deque；Cyclone 自身也需要 pthread                                                                                                                                                  |
| GTest、astra_rmw_contract_testing | 仅测试              | 契约套件（ASTRA_BUILD_TESTS 时）                                                                                                                                                                      |

### 2.2 依赖方向图

```text
astra_rmw_cyclonedds_cpp.so
        ├─> astra::rmw  ──> astra::rcutils
        └─> libddsc.so (CycloneDDS::ddsc)
构建期：CycloneDDS::idlc 读 astra_rmw 的 wire_message.idl -> 构建目录/wire_message.{c,h}
```

### 2.3 不得依赖 / 不得被依赖

- 不得依赖 astra_logging、astra_rcl、astra_rclcpp、astra_typesupport、protobuf（docs/00 §3 矩阵）。
- 不得被 astra_rmw 或任何上层模块 link：只在进程启动时由 rmw::BackendRegistry::LoadLibrary()
  动态加载；上层只认 astra::rmw 接口。
- 测试目标可以链接本模块的 .so，生产目标不可以反向依赖。

## 3. 对外接口契约

### 3.1 头文件清单

| 路径                                       | 内容                                         | 自包含                          |
|------------------------------------------|--------------------------------------------|------------------------------|
| include/astra/rmw_cyclonedds/backend.hpp | kBackendName、kErrorPrefix、插件三符号的说明与 ABI 约束 | 是（astra_add_header_check 强制） |

内部头文件（src/*.hpp）不进 include/、不安装：它们暴露 dds_entity_t 与生成的
astra_dds_WireMessage，属于实现细节。测试通过"链接 core 静态库 + src 包含路径"使用它们。
生成的 wire_message.h 只在构建目录，**不安装**、**不提交**。

### 3.2 插件 ABI

```cpp
extern "C" astra::rmw::Backend* astra_rmw_backend_create();          // new CycloneBackend()
extern "C" void                 astra_rmw_backend_destroy(Backend*); // delete
extern "C" std::uint_least32_t  astra_rmw_backend_abi_version();     // rmw::kBackendAbiVersion
```

- Backend::Name() 返回 "cyclonedds"（BackendRegistry 的键）。
- ABI 版本由 astra_rmw 定义；本模块**不复制**该常量，直接返回 kBackendAbiVersion，
  因此 astra_rmw 升版时本模块只需重编（这正是插件 ABI 的意义）。
- 错误文本前缀固定为 "astra_rmw_cyclonedds: "（docs/00 §5、docs/design/astra_rmw.md §3.0）。
- 可见性：模块自身以 `CXX_VISIBILITY_PRESET hidden` 编译，只有上面三个符号带 default 可见性
  （`nm -D --defined-only` 里此外还能看到 `astra::rmw::*` 的接口符号，它们来自被静态链入的
  astra_rmw——隐藏它们需要改 astra_rmw 的构建方式，不在本模块边界内）。

### 3.3 rmw 接口 → Cyclone API 映射表

**Backend**

| 接口                      | Cyclone 调用                                    | 说明                                                                                      |
|-------------------------|-----------------------------------------------|-----------------------------------------------------------------------------------------|
| Name()                  | —                                             | "cyclonedds"                                                                            |
| Init(options)           | —                                             | Cyclone 无需显式 dds_init：participant 自行初始化域；这里只校验 options.domain、保存 LogSink、翻转 initialized |
| Shutdown()              | dds_delete(participant) × 每个存活 participant    | 先标记 alive=false 再删，实体对象仍安全                                                              |
| IsInitialized()         | —                                             | 锁内布尔量                                                                                   |
| CreateParticipant(&out) | dds_create_participant(domain_id, NULL, NULL) | domain_id 由 options.domain 解析（§5）                                                       |

**Participant**

| 接口                                        | Cyclone 调用                                                                                                                                      | 说明                                      |
|-------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------|
| CreatePublisher(topic,type,hash,qos,&out) | dds_create_topic(p, &astra_dds_WireMessage_desc, dds_name, NULL, NULL)（按 user topic 缓存）+ dds_create_writer(p, topic, qos, NULL)                 | 信封类型固定；dds_name 见 §4.3                  |
| CreateSubscription(...)                   | 同上 topic（复用缓存）+ dds_create_reader(p, topic, qos, NULL) + dds_create_readcondition(reader, ANY_SAMPLE_STATE\|ANY_VIEW_STATE\|ANY_INSTANCE_STATE) | readcondition 同时用于 waitset 触发与 dds_take |
| CreateWaitSet(&out)                       | dds_create_waitset(p) + dds_waitset_attach(ws, ws, 0)                                                                                           | 自附着给 Wake() 用（§4.3）                     |
| CreateGuardCondition(&out)                | dds_create_guardcondition(p)                                                                                                                    |                                         |
| GetTopicNamesAndTypes(&out)               | —                                                                                                                                               | 进程内登记表（§1.4）                            |
| Domain()                                  | —                                                                                                                                               | 创建时保存的字符串（原样返回，例如 "42"）                 |

**Publisher**

| 接口                     | Cyclone 调用                                                                                                                                                                 | 说明                                                           |
|------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------------|
| Publish(msg)           | astra_dds_WireMessage__alloc() + dds_write(writer, sample) + astra_dds_WireMessage_free(sample, DDS_FREE_ALL)；liveliness=manual_by_topic 时再加 dds_assert_liveliness(writer) | 样本在堆上（§4.3），dds_write 返回后立即释放；阻塞上限由 max_blocking_time 定死（§5） |
| MatchedSubscriptions() | dds_get_publication_matched_status(writer, &st) 的 st.current_count                                                                                                         | 快照语义                                                         |
| TopicName() / GetQos() | —                                                                                                                                                                          | 创建时保存的副本                                                     |

**Subscription**

| 接口                                                                 | Cyclone 调用                                                                                                          | 说明               |
|--------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------|------------------|
| Take(&m,&taken,&has_more)                                          | dds_take(readcondition, buf, &si, 1, 1)（buf[0] 为**调用方分配**的零初始化样本）+ astra_dds_WireMessage_free(sample, DDS_FREE_ALL) | 拉模式，非阻塞；校验见 §4.3 |
| MatchedPublishers()                                                | dds_get_subscription_matched_status(reader, &st) 的 st.current_count                                                 |                  |
| TopicName() / ExpectedTypeName() / ExpectedSchemaHash() / GetQos() | —                                                                                                                   | 创建时保存            |

**WaitSet**

| 接口                    | Cyclone 调用                                                           | 说明                           |
|-----------------------|----------------------------------------------------------------------|------------------------------|
| AddSubscription(sub)  | dds_waitset_attach(ws, sub 的 readcondition, 0)                       | 双重注销（§4.2）                   |
| AddGuardCondition(gc) | dds_waitset_attach(ws, gc 的 handle, 0)                               |                              |
| Wait(timeout,&n)      | dds_waitset_wait(ws, xs, 1, timeout_ns)，timeout_ns<0 时传 DDS_INFINITY | *n 由本模块按"注册实体是否真的就绪"计算（§4.3） |
| Wake()                | dds_waitset_set_trigger(ws, true)                                    | 配合自附着，唤醒不丢（§4.3）             |

**GuardCondition**

| 接口            | Cyclone 调用                              | 说明                       |
|---------------|-----------------------------------------|--------------------------|
| Trigger()     | dds_set_guardcondition(gc, true)        | 边沿语义由 DDS 保证             |
| TakeTrigger() | dds_take_guardcondition(gc, &triggered) | 读并复位；实测返回码 0、第二参数给出复位前的值 |

### 3.4 线程安全声明

- 与 astra_rmw 头文件一致：Init/Shutdown/IsInitialized/CreateParticipant 可并发；
  Participant::Create* 与 GetTopicNamesAndTypes() 可并发；每个 Publisher::Publish、
  Subscription::Take 单线程；WaitSet::Wait 同一对象最多一个线程，Wake 任意线程。
- 本模块用**一把** ParticipantState::mutex 保护：alive 标志、登记表、DDS 句柄的使用窗口、
  订阅的待取队列、WaitSet 的注册表。**只有 dds_waitset_wait 的阻塞期不在锁内**（§4.3），
  因此不存在"持锁阻塞"和锁顺序问题。
- LogSink::log **从不**在持有该锁时调用（锁内只决定"要不要报"，出锁后调 sink），
  满足 log_sink.hpp "不得在持锁时回调"的约束。

## 4. 内部结构

### 4.1 文件划分

| 文件                                                            | 职责                                                          |
|---------------------------------------------------------------|-------------------------------------------------------------|
| include/astra/rmw_cyclonedds/detail/dds_error.hpp/.cc         | dds_return_t → 文本 + Result；唯一的错误文本拼装点（kErrorPrefix）         |
| include/astra/rmw_cyclonedds/detail/topic_naming.hpp/.cc      | user topic → DDS topic（/a/b 变 a__b；>200 字节规则）               |
| include/astra/rmw_cyclonedds/detail/qos_mapping.hpp/.cc       | Qos → dds_qos_t*（8 维度）+ reader 的 resource_limits            |
| include/astra/rmw_cyclonedds/detail/wire_codec.hpp/.cc        | SerializedMessage ↔ astra_dds_WireMessage（分配/释放/校验集中在这里）    |
| include/astra/rmw_cyclonedds/detail/participant_state.hpp/.cc | 跨实体共享状态：alive、mutex、topic 登记表、DDS topic 缓存、LogSink、"只报一次"集合 |
| include/astra/rmw_cyclonedds/detail/backend.hpp/.cc           | CycloneBackend：epoch 式 Init/Shutdown，participant 登记表        |
| include/astra/rmw_cyclonedds/detail/participant.hpp/.cc       | CycloneParticipant                                          |
| include/astra/rmw_cyclonedds/detail/publisher.hpp/.cc         | CyclonePublisher                                            |
| include/astra/rmw_cyclonedds/detail/subscription.hpp/.cc      | CycloneSubscription（待取队列、丢弃计数）                              |
| include/astra/rmw_cyclonedds/detail/wait_set.hpp/.cc          | CycloneWaitSet（注册表、ready 计算、Wake 自触发）                       |
| include/astra/rmw_cyclonedds/detail/guard_condition.hpp/.cc   | CycloneGuardCondition                                       |
| src/backend_plugin.cc                                         | 三个 extern "C" 符号                                            |

### 4.2 实体生命周期与创建/销毁顺序

```text
CycloneBackend（进程单例）
 └─ mutex_：initialized_、log_sink_、vector<weak_ptr<ParticipantState>>
      │  Init()：initialized_=true（幂等）
      │  Shutdown()：对每个未过期 state：alive=false; dds_delete(state->participant)
      └─ CreateParticipant()：new ParticipantState(domain, log_sink) + dds_create_participant()
            │  weak_ptr 登记；participant 对象不反向持 backend 指针 => 无悬垂
            ├─ CycloneParticipant   持 shared_ptr<ParticipantState> + domain 副本
            │    dtor：alive=false; dds_delete(participant)（Shutdown 已删则跳过）
            ├─ CyclonePublisher     持 shared_ptr<ParticipantState> + writer + topic/qos 副本
            ├─ CycloneSubscription  同上 + reader/readcondition + queue<SerializedMessage>
            ├─ CycloneWaitSet       waitset 句柄 + registrations_（裸指针 + 双向注销）
            └─ CycloneGuardCondition  guardcondition 句柄
```

DDS 实体创建/销毁顺序（Cyclone 递归删除子实体）：

1. **创建**：participant → topic（每 user topic 一次，participant 内缓存）→ writer/reader →
   readcondition（reader 的子实体）→ waitset/guardcondition。
2. **销毁（实体先死）**：writer/reader/waitset/gc 各自 dds_delete；topic 由 participant 统一回收
   （不单独删，避免同名 topic 缓存失效）。
3. **销毁（participant 先死）**：dds_delete(participant) 递归回收全部子实体；所有实体对象
   alive=false，可失败方法返回 kNotInitialized，析构时不再碰 DDS 句柄（契约用例 h）。
4. **双重注销**：~CycloneWaitSet 在 ParticipantState::mutex 内把自己从每个注册实体的
   watches_ 里摘掉；~CyclonePublisher/Subscription/GuardCondition 反向把自己从每个
   registrations_ 里摘掉。两者的锁是同一把，因此顺序无关、无死锁（契约用例 h 的逆序销毁）。
5. ParticipantState 由 shared_ptr 持有：participant 对象先死，实体仍能安全读到 alive=false。

### 4.3 关键算法

**(a) topic 名（docs/02 §3）**

```text
segments = user_topic 去掉一个前导 '/'，然后把每个 '/' 换成 "__"      // 段部分为空 -> kInvalidArgument
candidate = "astra__" + segments                                        // 协议命名空间，避开 DDS 内建 topic
if len(candidate) <= 200: dds_name = candidate
else:                     dds_name = candidate[0..160) + "__" + schema_hash[0..16)
```

超长时长度 ≤178，尾部带 schema 前 16 字符，保证不同 schema 不撞名。
user topic 归一化后为空（例如 "/"）→ CreatePublisher/CreateSubscription 返回 kInvalidArgument。

**(b) Publish：堆样本，写后立即释放**

```text
encode: astra_dds_WireMessage* s = __alloc(); memset(0)
        s->type_name   = dds_alloc(...)   // string 是 NUL 结尾字节；非 ASCII 原样透传
        s->schema_hash = dds_alloc(...)
        s->payload._buffer = dds_alloc(n); _length = _maximum = n; _release = true
write:  dds_write(writer, s)              // Cyclone 在返回前完成序列化
free:   astra_dds_WireMessage_free(s, DDS_FREE_ALL)   // _release 让 sequence 缓冲区也被释放
```

_release = true 不是可选细节：Cyclone 的 dds_stream_free_sample_seq 只在 seq->_release 为真时
释放 _buffer（源码 src/core/cdr/src/dds_cdrstream.c:4984），否则 1MB payload 会泄漏
（实测 ASAN 直接报 1048576 字节泄漏）。

**(c) Take：拉模式 + 身份校验（先校验，后入队）**

```text
lock(state->mutex); if (!alive) -> kNotInitialized
while (drained < capacity && queue.size() < capacity):
    s = __alloc(); memset(0); buf[0] = s; si = {}
    n = dds_take(readcondition, buf, &si, 1, 1)
    if n < 0            -> free; kBackendFailure（< 0 就是错误，不静默）
    if n == 0           -> free; break
    if !si.valid_data   -> free; ++disposed; continue          // dispose/unregister 通知
    if decode fails     -> free; ++dropped[kDeserializeFailed];     warn-once; continue
    if version_major != 1  -> free; ++dropped[kProtocolVersionMismatch]; warn-once; continue
    if type_name != expected  -> free; ++dropped[kSchemaMismatch];       warn-once; continue
    if schema_hash != expected-> free; ++dropped[kSchemaMismatch];       warn-once; continue
    free(sample); queue.push_back(decoded)                     // SerializedMessage 深拷贝
if queue.empty() -> Ok(), taken=false, has_more=false
else: *message = queue.front(); pop; taken=true; has_more=!queue.empty(); Ok()
```

- 校验顺序即"便宜的在前"：结构 → 版本 → type_name → schema_hash；**不依赖反序列化失败**
  发现类型不匹配（docs/02 §5）。
- "每 topic 只报一次"：ParticipantState::warned 集合的键是 "<user topic>|<reason>"，加锁判定，
  真正调用 sink 在**出锁之后**。计数是原子量，测试可直接断言（§7）。
  一次 Take 可能连续丢弃多条同类样本，因此**一条 drain 里只保留第一条告警文本**——否则后一条
  的"已报告过"空串会把前一条覆盖掉，日志就完全消失了（实现时踩到过，见 test_schema_guard）。
- has_more 指"队列里还有**通过校验**的样本"，不是"DDS 里还有数据"。

**(d) WaitSet：就绪计数与 Wake**

```text
Wake(): lock; if (!alive) return Ok(); wake_pending = true; dds_waitset_set_trigger(ws, true)
Wait(t):
  lock; if (!alive) -> kNotInitialized
  if (wake_pending) { wake_pending = false; reset trigger; return Ok(ComputeReady()) }
  unlock
  loop:
     n = dds_waitset_wait(ws, xs, 1, t<0 ? DDS_INFINITY : 剩余时间)     // 不持锁阻塞
     if n < 0: lock -> alive ? kBackendFailure : kNotInitialized
     lock
     ready = ComputeReady()   // 只看注册实体：订阅(queue 非空 || dds_triggered(readcondition))、
                              // 守护条件(dds_read_guardcondition 非破坏性读)
                              // 自附着的 waitset 本身**不计入** => Wake 后 ready==0（契约用例 g）
     if wake_pending { wake_pending = false; reset trigger; return Ok(ready) }
     if n == 0 -> return kTimeout(ready=0)          // 真超时
     if ready  -> return Ok(ready)
     if t == 0 -> return kTimeout(0)                // 轮询：只给一次机会
     unlock; 继续（本次是状态变化类伪唤醒，例如 matched 计数变化）
```

- Wake() 在 Wait() 之前到达不会丢：wake_pending 是粘性单比特，DDS 侧自触发保持 true 直到被消费
  （实测：set_trigger(ws,true) 后 dds_waitset_wait 立即返回，set_trigger(false) 后重新阻塞）。
- DDS_INFINITY 用于 timeout_ns < 0；timeout_ns == 0 是轮询。

**(e) QoS 映射（docs/02 §6，集中在 qos_mapping.cc）**
| Qos 维度 | Cyclone 设置 | 单测断言 |
|---|---|---|
| reliability | dds_qset_reliability(kind, 100ms) | dds_qget_reliability |
| durability | dds_qset_durability(kind) | dds_qget_durability |
| history | dds_qset_history(kind, depth) | dds_qget_history |
| depth | 同上（第二参数） | dds_qget_history 的 depth |
| deadline | dds_qset_deadline(ns) | dds_qget_deadline |
| lifespan | dds_qset_lifespan(ns) | dds_qget_lifespan |
| liveliness | dds_qset_liveliness(kind, lease_ns) | dds_qget_liveliness |
| liveliness_lease | 同上（第二参数） | dds_qget_liveliness 的 lease |
reader 额外（不属于 8 维度，是 capacity 的落地）：dds_qset_resource_limits(slots,1,slots)，
slots = max(capacity, keep_last ? depth : 1)（Cyclone 要求 max_samples_per_instance >= depth，
否则 reader 创建失败）；GetQos() 仍原样返回请求值。

## 5. 失败与边界

### 5.1 错误文本（一律 Result，不打印）

格式：astra_rmw_cyclonedds: <where> failed: <dds 错误名或原因>，例如
astra_rmw_cyclonedds: dds_create_writer failed: OUT_OF_RESOURCES。
<dds 错误名> 由 dds_err_str() 与枚举名生成（dds_error.hpp 唯一实现），<where> 用真实 API 名
（dds_create_participant / dds_create_topic / dds_create_writer / dds_create_reader /
dds_write / dds_take / dds_waitset_wait），便于 grep 定位。

### 5.2 边界矩阵

| 场景                  | 行为                                                                                                                                                                                                          |
|---------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Wait(0, &n)         | 轮询一次；无就绪 → kTimeout、n=0，立即返回                                                                                                                                                                                |
| Wait(-1, &n)        | 永久阻塞；就绪 / Wake / participant 销毁三者之一才返回                                                                                                                                                                      |
| 超时期间样本到达            | readcondition 触发 → Ok，n>=1                                                                                                                                                                                  |
| 队列里只有被丢弃的样本         | Take 返回 Ok、taken=false（丢弃是内部事件，不进队列）                                                                                                                                                                        |
| 实体销毁中收到样本           | 采样线程与销毁线程在同一把 ParticipantState::mutex 上互斥：alive=false 之后不再调用 dds_take；in-flight 调用由 Cyclone 返回 ALREADY_DELETED → kNotInitialized，不崩溃                                                                        |
| Shutdown 与未销毁端点并发   | Shutdown 先在 backend 锁内取 participant 列表，再逐 participant 在 ParticipantState::mutex 内标记 dead + dds_delete；端点方法要么在删除前完成，要么看到 alive=false → kNotInitialized。阻塞中的 Wait 由"删除 waitset 唤醒 wait"返回错误 → kNotInitialized |
| 已销毁 participant 的实体 | 可失败方法 → kNotInitialized；const 访问器返回创建时的副本；析构安全（契约用例 h）                                                                                                                                                      |
| domain 不存在          | DDS 域隐式存在，不报错。domain 字符串非法（非十进制、负、> INT32_MAX）→ Init 返回 kInvalidArgument；dds_create_participant 失败（越界/资源）→ kBackendFailure                                                                                  |
| 1MB payload         | 正常收发（实测：dds_write 分片、dds_take 重组；ASAN 无泄漏）                                                                                                                                                                  |
| 空 payload           | 合法：_length=0、_buffer=NULL、_release=true；往返后仍为 0 字节                                                                                                                                                          |
| 非 ASCII type_name   | char* 原样透传（UTF-8 字节序列），不截断、不转码                                                                                                                                                                              |
| 版本不匹配               | version_major != 1 → 丢弃 + 计数 + 每 topic 一次告警；version_minor 更高 → 按已知字段解析并接收（docs/02 §8）                                                                                                                       |
| 写入时 history 满       | max_blocking_time = 100ms；dds_write 返回 DDS_RETCODE_TIMEOUT → kTimeout（不是 kBackendFailure），调用方可见                                                                                                             |
| capacity 极大         | 夹到 max(depth, min(capacity, INT32_MAX))，不溢出                                                                                                                                                                 |
| 分配失败                | kSerializeFailed / kBackendFailure + message；Create* 失败不留 topic/writer                                                                                                                                      |
| 未安装 LogSink         | 完全静默；Result 仍可定位                                                                                                                                                                                            |

### 5.3 幂等性

Init×2 / Shutdown×2 → Ok；Shutdown 先于 participant 析构 → 析构只清自身；
Wake×N 不累积多份"伪就绪"（wake_pending 是单比特，Wait 消费一次）；
TakeTrigger 消费一次后返回 false。

## 6. 扩展点

### 6.1 新增一个 QoS 维度

改三处，不动其它文件：astra_rmw/include/astra/rmw/qos.hpp（字段 + IsValid；属接口模块，
按 ABI 规则升 kBackendAbiVersion）→ src/qos_mapping.cc 增加一行 dds_qset_* →
test/test_qos_mapping.cc 增加一条 dds_qget_* 断言。**不变量**：其它后端与 astra_rmw 的
契约套件不需要改。

### 6.2 新增一种消息格式（信封演进）

只改 astra_rmw/include/astra/rmw/dds/wire_message.idl（**唯一副本**），在末尾追加字段并升
version_minor；本模块**重新构建即自动生效**（idlc 在构建期重生成），需要人改的只有
src/wire_codec.cc（新字段拷贝）与 test/test_wire_codec.cc（新字段往返）。
**不变量**：src/ 不出现第二份 IDL、不出现手写 CDR 布局。

### 6.3 新增一个 DDS 后端

不改本模块任何文件（见 docs/design/astra_rmw.md §6.1）；本模块的 CMake 结构就是模板：
SHARED 插件 + core 静态库（单测复用）+ 契约套件实例化 + 插件加载测试 + 跨进程用例。

## 7. 测试策略

### 7.1 单元测试清单

| 可执行文件               | 用例                                                                                                                    | 断言的不变量                                                                                                                                         |
|---------------------|-----------------------------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------|
| topic_naming        | MapsSlashesToDoubleUnderscore                                                                                         | /vehicle/state 与 vehicle/state 都得到 astra__vehicle__state；/a/b/c 得到 astra__a__b__c                                                              |
|                     | RejectsNamesThatNormaliseToEmpty                                                                                      | "" 与 "/" → kInvalidArgument，且不触碰输出                                                                                                             |
|                     | RejectsNullOutput                                                                                                     | nullptr → kInvalidArgument                                                                                                                     |
|                     | TruncatesOverlongNamesWithTheSchemaHash                                                                               | 超长 → 前 160 + "__" + hash 前 16；两个不同 hash 结果不同；总长 ≤200                                                                                           |
|                     | KeepsANameAtTheLimitAndTruncatesOneByteOver                                                                           | 恰好 200 字节不截断；201 字节截断                                                                                                                          |
|                     | IsDeterministicAndToleratesAnEmptySchemaHash                                                                          | 同输入同输出；每个名字都带 astra__ 前缀；空 schema_hash 不崩                                                                                                      |
| qos_mapping         | MapsReliability / MapsDurability / MapsHistoryKindAndDepth / MapsDeadline / MapsLifespan / MapsLivelinessKindAndLease | 8 个维度逐项用 dds_qget_* 读回并与请求相等                                                                                                                   |
|                     | LeavesUnsetDurationsAtTheirDefault / MapsTheDefaultQos                                                                | 0 时长保持 DDS 默认（策略未设置）；默认 Qos 映射到 reliable/volatile/keep_last(10)                                                                                |
|                     | ReaderCapacityBecomesResourceLimits                                                                                   | capacity 与 depth 落成 resource_limits（向上取 max）                                                                                                   |
|                     | RejectsInvalidArguments                                                                                               | 非法 Qos 与 null 输出 → kInvalidArgument                                                                                                            |
| wire_codec          | RoundTripsAllFields                                                                                                   | type_name/schema_hash/payload/seq/stamp 全保真，version=1.0，flags=bit0，_release=true                                                               |
|                     | RoundTripsEmptyPayload / RoundTripsOneMegabytePayload                                                                 | 0 字节（不分配 buffer）与 1MB 无损                                                                                                                       |
|                     | RoundTripsNonAsciiTypeName                                                                                            | UTF-8 type_name 字节完全一致                                                                                                                         |
|                     | PreservesWireVersionFields                                                                                            | 手工把 version 改成 7.3，Decode 原样报出（结构层不做兼容判断）                                                                                                      |
|                     | RejectsMalformedWireMessage                                                                                           | type_name/schema_hash 为 NULL、_length>0 且 _buffer==NULL、_length>_maximum → kDeserializeFailed 且不填 out                                           |
|                     | RejectsNullOutputs / FreesEverythingItAllocated                                                                       | null 输出 → kInvalidArgument；0/1/4096/1MB 四种尺寸全部释放（ASAN 证据）                                                                                      |
| dds_round_trip      | WritesAndTakesAnEmptyPayload / WritesAndTakesOneMegabyte                                                              | 真实 DDS 通路（dds_write → dds_take）字节一致，含空 payload 与 1MB                                                                                           |
|                     | KeepsTheEnvelopeIdentityAcrossTheWire                                                                                 | flags/type_name/schema_hash 过线后不变                                                                                                              |
| schema_guard        | DropsForeignSchemaHashAndReportsOnce                                                                                  | 3 条错误 schema 样本：Take 全 Ok 且 taken=false、计数==3、LogSink 只收到 1 条 warning（severity 2）                                                              |
|                     | DropsForeignTypeName / DropsForeignVersionMajor                                                                       | 各自的计数与一次性告警（版本用例由原始 DDS writer 写入 version 7 的样本）                                                                                               |
|                     | HasNoWarningsForAHealthySubscription                                                                                  | 正常样本不产生任何告警与计数                                                                                                                                 |
|                     | RejectsNullTakeArguments                                                                                              | Take 的三个输出指针为 null → kInvalidArgument                                                                                                          |
| discovery_semantics | ReportsOnlyTopicsThisParticipantCreated                                                                               | 本 participant 的 topic 在列表且带回 type_name/schema_hash；输出先清空；另一 participant 的 topic **不在**（§1.4 语义边界）；nullptr → kInvalidArgument；逆序销毁后 Shutdown 幂等 |
| lifecycle           | DestroyingTheParticipantWakesABlockedWait                                                                             | 另一线程阻塞在 Wait(-1)，销毁 participant → 返回 kNotInitialized（locatable message）、ready 0，不挂死不崩溃                                                         |
|                     | ShutdownDuringTrafficStaysSafe                                                                                        | Shutdown 与 Publish/Take 并发：只允许出现 kNotInitialized，不得出现别的错误类别或崩溃                                                                                 |
|                     | ReinitialisationStartsANewEpoch                                                                                       | Shutdown 后旧实体一律 kNotInitialized；再次 Init 后新 participant 能正常收发                                                                                   |
| backend_contract    | BackendContractTest 的 11 个 TEST_P（INSTANTIATE_TEST_SUITE_P(Cyclone, ...)）                                             | docs/design/astra_rmw.md §7.2 的 11 条；**套件一字节未改**                                                                                               |
| plugin_load         | LoadsOwnSharedObjectAndRunsIt                                                                                         | BackendRegistry::LoadLibrary(<本模块 .so 绝对路径>) 成功，Find("cyclonedds") 可 Init/CreateParticipant，UnloadAll 后可再次加载（句柄确实关了）                           |
|                     | DirectFactoryLinkingWorks                                                                                             | 直接链接 .so 调 astra_rmw_backend_create() 构造；ABI 版本、Init/Shutdown 幂等                                                                               |
|                     | RejectsAnUnusableDomainThroughThePlugin                                                                               | 非法 domain → kInvalidArgument，message 以 astra_rmw_cyclonedds: 开头                                                                                |

### 7.2 跨进程 E2E（astra_rmw_cyclonedds_cpp.cross_process）

- 两个可执行文件：cross_process_subscriber、cross_process_publisher。
- test/run_cross_process.sh：先起订阅端（后台），再起发布端；订阅端必须收满 N=5 条且
  **payload 逐字节校验**通过（byte[i] = (seq*31 + i*7) & 0xFF，并断言 type_name/schema_hash/
  sequence_number/stamp_*），才 exit 0。总超时 30s（脚本内 timeout 25，CTest TIMEOUT 30）；
  失败时脚本打印两端完整输出。
- 独立 domain：默认 73，ASTRA_TEST_DOMAIN 覆盖，避免与其它测试串扰。
- **发布端先等匹配**：MatchedSubscriptions() > 0（有界 10s）后才发第 1 条。原因（实测）：
  DDS 的 VOLATILE 语义不保证"匹配前写入的样本"投递给迟到读者 —— 跨进程实测丢过第 1 条；
  等匹配是跨进程用例的正确定性写法，而不是把测试改成跳过。
- 订阅端用 WaitSet::Wait(100ms) + Take 拉取，不用固定 sleep。

### 7.3 依赖与 mock

- 契约与单元测试都打**真实的 Cyclone DDS**（无 mock）：这是"唯一一个落到真实 DDS 的模块"，
  mock 掉 DDS 会让本模块失去意义。对真实 DDS 的隔离手段是独立 domain（73）+ 有界截止时间。
- 插件加载测试依赖 .so 的构建后路径（$<TARGET_FILE:...> 编进测试）。

### 7.4 Sanitizer

-fsanitize=address,undefined -fno-omit-frame-pointer 下本模块全部 10 个 CTest 全绿（detect_leaks=1），
重点覆盖：1MB payload 的 _release 释放路径、LoadLibrary 到 UnloadAll 的 .so 生命周期、
跨进程两个进程各自的 ASAN 报告。

## 8. 验收标准

### 8.1 硬性判据

| # | 判据                                                                                                 |
|---|----------------------------------------------------------------------------------------------------|
| 1 | cmake -S . -B build-cy -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp" 成功 |
| 2 | 构建零警告（-Wall -Wextra -Wpedantic，grep -c 'warning:' == 0；生成的 C 代码按第三方处理）                             |
| 3 | ctest --test-dir build-cy --output-on-failure 全绿（本模块 10 个测试：9 个单测/契约 + 1 个跨进程，含 11 个契约用例）          |
| 4 | ASAN+UBSAN 同一批测试全绿                                                                                 |
| 5 | nm -D libastra_rmw_cyclonedds_cpp.so 三个符号齐全                                                        |
| 6 | grep -rnE 'printf\|fprintf\|std::cerr\|std::cout' src/ 为空                                          |
| 7 | 本文件 8 节齐全，§3.3 与实现符号逐一对应                                                                           |

### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 配置 + 构建 + 零警告
cmake -S . -B build-cy -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp"
cmake --build build-cy 2>&1 | tee /tmp/cy_build.log | tail -3
grep -c 'warning:' /tmp/cy_build.log                 # 期望 0

# 2) 全套测试（单元 + 契约 11 例 + 插件加载 + 跨进程）
ctest --test-dir build-cy --output-on-failure

# 3) 契约用例数（期望 11）
./build-cy/astra_rmw_cyclonedds_cpp/astra_rmw_cyclonedds_cpp_backend_contract_test \
  --gtest_list_tests | grep -cE '^  '

# 4) 插件符号（期望 3 行）
nm -D --defined-only build-cy/astra_rmw_cyclonedds_cpp/libastra_rmw_cyclonedds_cpp.so \
  | grep astra_rmw_backend

# 5) 不打印（期望空）
grep -rnE 'printf|fprintf|std::cerr|std::cout' astra_rmw_cyclonedds_cpp/src

# 6) 源码树里没有第二份 IDL / 生成物（期望空）
find astra_rmw_cyclonedds_cpp -name '*.idl' -o -name 'wire_message.*'

# 7) ASAN + UBSAN
cmake -S . -B build-cy-asan -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g' \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g'
cmake --build build-cy-asan
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  ctest --test-dir build-cy-asan --output-on-failure

# 8) 跨进程用例单独跑（打印两端输出）
ctest --test-dir build-cy -R cross_process -V

# 9) 环境变量覆盖 domain
ASTRA_TEST_DOMAIN=91 ctest --test-dir build-cy -R cross_process -V

# 10) 清掉私有构建目录
rm -rf build-cy build-cy-asan
```
