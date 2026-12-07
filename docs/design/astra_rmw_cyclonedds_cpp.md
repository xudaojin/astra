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
5. 插件自证：契约套件 13 例 + 单元测试 + 插件加载测试 + **跨进程 E2E**（样本往返与图查询各一个，§7）。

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
| 图查询（GetTopicNamesAndTypes / CountEndpoints / GetParticipants / GetEndpointInfo） | **DDS 真实图**：在 participant 上惰性建 DCPSTOPIC/DCPSPUBLICATION/DCPSSUBSCRIPTION/DCPSPARTICIPANT 四个 builtin reader，用 dds_read 读，按 200 ms TTL 缓存；跨 participant、**跨进程**（§3.5、§4.3(e)） | Cyclone 没有"枚举图的函数"，但 builtin topic 就是图的发现数据，rmw_cyclonedds 也是这么做的。实测：同进程两个 participant 互相可见；跨进程用 test/run_cross_process_graph.sh 两进程验收 |
| ~~图查询 = 本 participant 的登记表~~（**已撤销**） | ABI 1 的实现是进程内登记表，因此"看不到别的 participant"。ABI 2 起改为上面的 DDS 图 | 旧限制的实测根据是"无图枚举 API"，但那个结论漏了 builtin topic：dds.h:154 起就有 DDS_BUILTIN_TOPIC_DCPSPARTICIPANT/DCPSTOPIC/DCPSPUBLICATION/DCPSSUBSCRIPTION 与 dds_builtintopic_* 结构。旧用例 test/test_discovery_semantics.cc 曾断言"另一 participant 的 topic 不出现"，现在**断言已翻转**（用例改名为 ReportsTheGraphOfTheDomainAcrossParticipants） |
| 端点业务类型名（DDS 类型名）                     | DDS 侧的 topic/endpoint type_name 恒为 astra::dds::WireMessage；业务类型名与 schema hash 由本后端写进端点 **USER_DATA** QoS，图查询从那里读回（§3.5） | docs/02 §1/D1 的代价；USER_DATA 随发现传播，实测 DCPSPUBLICATION/DCPSSUBSCRIPTION 都能读到 "astra:type=…;schema=…" |
| 节点名 / 命名空间 / PID 的图视图               | 不提供                                                                                                                | 属于 rclcpp 的 discovery_info topic（ROS 2 的 rmw_node_info 同层），rmw 层只有 guid                                                                                                                                                                                                                          |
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
| cyclone_dds::cyclone_dds                 | 第三方（PRIVATE）     | DDS C API（dds_create_participant …）。公开头文件不暴露 DDS 类型，所以它不进导出集；实测安装后的 astraTargets.cmake 里 `astra::rmw_cyclonedds_cpp` 只依赖 `astra::rmw`（`grep -c CycloneDDS` = 0），使用者无需 find_package(CycloneDDS) |
| cyclone_dds::idlc                 | 构建期工具            | 从唯一 IDL 生成 wire_message.c/.h 到构建目录                                                                                                                                                             |
| Threads::Threads                 | 系统               | std::mutex / std::deque；Cyclone 自身也需要 pthread                                                                                                                                                  |
| GTest、astra_rmw_contract_testing | 仅测试              | 契约套件（ASTRA_BUILD_TESTS 时）                                                                                                                                                                      |
| astra::typesupport + astra_idl 生成器 | 仅测试（typed 用例的目标链接） | §3.7 那条闸门的**真实**有界解码器（`TypeSupport<T>::Deserialize()`）与它的 schema 表；只被 typed topic 的测试二进制链接，运行时后端不链接、不 include，导出集里查不到它（§2.3）                                                       |

### 2.2 依赖方向图

```text
astra_rmw_cyclonedds_cpp.so
        ├─> astra::rmw  ──> astra::rcutils
        └─> libddsc.so (cyclone_dds::cyclone_dds)
构建期：cyclone_dds::idlc 读 astra_rmw 的 wire_message.idl -> 构建目录/wire_message.{c,h}
```

### 2.3 不得依赖 / 不得被依赖

- 不得依赖 astra_logging、astra_rcl、astra_rclcpp、astra_typesupport、protobuf（docs/00 §3 矩阵）。
- **唯一例外是测试目标**：typed topic 的测试二进制链接 `astra::typesupport`，为的是拿到**真实**的有界解码器
  （§3.7）——放一个 accept-all 的桩等于把"坏字节被挡住"的用例连同闸门一起拆掉。这依赖不进任何会被安装的
  目标：插件 `.so` 与 `astra_rmw_cyclonedds_cpp_core` 既不含 astra_typesupport 的头，也不含 astra_idl 的
  生成头，`astraTargets.cmake` 里 `astra::rmw_cyclonedds_cpp` 仍然只依赖 `astra::rmw`。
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
| CreatePublisher(topic,type,hash,qos,&out) | dds_create_topic(p, &astra_dds_WireMessage_desc, dds_name, NULL, NULL)（按 user topic 缓存）+ dds_qset_userdata(端点身份) + dds_create_writer(p, topic, qos, NULL)                 | 信封类型固定；dds_name 见 §4.3；端点身份见 §3.5                  |
| CreateSubscription(...)                   | 同上 topic（复用缓存）+ dds_qset_userdata(端点身份) + dds_create_reader(p, topic, qos, NULL) + dds_create_readcondition(reader, ANY_SAMPLE_STATE\|ANY_VIEW_STATE\|ANY_INSTANCE_STATE) | readcondition 同时用于 waitset 触发与 dds_take |
| CreateWaitSet(&out)                       | dds_create_waitset(p) + dds_waitset_attach(ws, ws, 0)                                                                                           | 自附着给 Wake() 用（§4.3）                     |
| CreateGuardCondition(&out)                | dds_create_guardcondition(p)                                                                                                                    |                                         |
| GetTopicNamesAndTypes(&out)               | dds_read(四个 builtin reader) → 按端点聚合，DDS 名反解回用户 topic 名                                                                                        | 真实图；§4.3(e)、§3.5                      |
| CountEndpoints(topic,&counts)             | 同上快照里按 topic 取计数                                                                                                                                 | 不在图里 → 两个 0（不是 kNotFound）             |
| GetParticipants(&out)                     | dds_read(DCPSPARTICIPANT) → 16 字节 GUID 转 "xxxxxxxx.xxxxxxxx.xxxxxxxx.xxxxxxxx"                                                                | 含自己；§4.3(e)                          |
| GetEndpointInfo(topic,&out)               | dds_read(DCPSPUBLICATION/DCPSSUBSCRIPTION) → guid + 读写 + USER_DATA 解析出的业务类型/schema                                                             | 业务类型的唯一来源（§3.5）                       |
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
  Participant::Create* 与四个图查询（GetTopicNamesAndTypes / CountEndpoints / GetParticipants /
  GetEndpointInfo）可并发——工具线程查图与业务线程建实体互不排斥；每个 Publisher::Publish、
  Subscription::Take 单线程；WaitSet::Wait 同一对象最多一个线程，Wake 任意线程。
- 本模块用**一把** ParticipantState::mutex 保护：alive 标志、DDS 句柄的使用窗口、
  DDS topic 缓存、图查询的 builtin reader 与快照、订阅的待取队列、WaitSet 的注册表。
  **只有 dds_waitset_wait 的阻塞期不在锁内**（§4.3），因此不存在"持锁阻塞"和锁顺序问题。
- 图查询的读取发生在**调用方线程**上，读的是 builtin reader 的**本地缓存**（发现数据早就
  由 Cyclone 的接收线程入队了）：不发起网络请求、不阻塞、更不跑在 DDS 线程里，所以它可以
  在锁内完成，也不会因为并发调用而放大代价（§4.3(e) 的 200 ms 缓存）。
- LogSink::log **从不**在持有该锁时调用（锁内只决定"要不要报"，出锁后调 sink），
  满足 log_sink.hpp "不得在持锁时回调"的约束：端点身份被截断时的 warning 也是这样出锁后才报（§3.5）。

### 3.5 端点身份——业务类型如何进入 DDS 图

**问题**：线上只有一种 DDS 类型 `astra::dds::WireMessage`（`docs/02` §1/D1），所以
`DCPSPublication`/`DCPSSUBSCRIPTION`/`DCPSTOPIC` 里每个端点的 `type_name` 都是那个信封类型。
工具想问"这个 topic 到底跑什么业务类型（哪个 proto、哪个 schema）"，DDS 的发现数据答不上来。

**做法**：本后端在创建每个 writer/reader 时，往它的 **USER_DATA** QoS 里写一行文本
（标准 DDS QoS 策略，随发现传播，不改线格式、不加 topic、不动 `WireMessage`）：

```text
astra:type=<业务类型全限定名>;schema=<32 位小写 hex>
```

- 前缀 `astra:` 是命名空间：别人的 USER_DATA 不解析（`DecodeEndpointIdentity` 对前缀不符的
  直接返回 false），本模块的 USER_DATA 也不会被别的中间件误解成它的格式。
- 字段是 `key=value` 以 `;` 分隔；**未知字段忽略**（向后兼容：将来加字段不必升线协议）。
- `schema` 可省略（调用方没有 schema hash 时）；解析后 `EndpointInfo::schema_hash` 为空。
- 长度上限 **256 字节**（DDSI-RTPS 对 USER_DATA 参数的推荐上限）。超长时**先整段丢掉 schema**
  （半个 hash 指向一个不存在的 schema，比没有还坏），仍然超长才截断类型名；
  两种截断都会让 `CreatePublisher`/`CreateSubscription` 通过 LogSink 报**一条** warning
  （每个 participant 只报一次，出锁后报），绝不静默丢——用例 `EndpointIdentity.*` 覆盖。

**为什么信封仍然需要它**：信封路径的 DDS 类型不随业务类型变化（D1），所以 DDS 自己报不出业务
类型，业务类型只能靠端点自己报。**IDL 类型不需要这一套**：§3.6 的 typed topic 用真实 DDS 类型，
图查询直接读 DDS 的类型名；两条路并存，端点属于哪条路由它自己的类型决定。

**这是工具看到业务类型的唯一来源**（另一条路是偷看信封 payload，本模块不做：后端不解码
payload，`docs/02` §4）。具体后果：

| 谁写的端点                    | 图查询能看到的 type_name / schema_hash |
|--------------------------|--------------------------------|
| 本后端（含另一个进程里的本后端）         | `USER_DATA` 里的业务类型与 schema hash，**完整** |
| 本后端的旧版本（ABI 1，未写 USER_DATA） | `astra::dds::WireMessage` / 空（如实报告厂商类型名） |
| 别的中间件、手写 DDS writer      | 同上：`astra::dds::WireMessage` / 空       |

跨进程实测见 §7.2 `astra_rmw_cyclonedds_cpp.cross_process_graph`：observer 进程读到的是
**另一个进程**给它的 writer/reader 写的 `astra:type=astra.test.cyclonedds_cpp.v1.E2eGraphState;schema=fedcba…`。

### 3.6 typed topic——真实 DDS 类型（D18/D21 的"类型即开关"）

**问题**：§3.5 的信封让一个 topic 上只有一种 DDS 类型，业务类型只能靠端点自己写 USER_DATA
报出来。IDL 类型有 `dds_topic_descriptor_t`（idlc `-l c` 产物，含 XTypes 元数据），可以让 DDS 自己
知道"这个 topic 跑什么类型"——这正是 D18 的核心收益：图查询、发现、类型匹配都不再需要兜底。

**开关只有一个：类型支持对象是否提供 `DdsDescriptor()`**（`docs/03-decisions.md` D18/D21，
没有运行时 flag、没有 per-topic 配置项、没有第二个判定点）：

| 类型支持 | `DdsType::descriptor` | 走哪条路 | topic 的 DDS 类型 |
|---|---|---|---|
| `astra::typesupport::TypeSupport<T>`（IDL 类型，生成头里有 `astra_idl_dds_descriptor(const T*)`） | 指向 idlc 描述符 | typed：`dds_create_topic(participant, descriptor, name, …)` | 业务类型全限定名（如 `aos::status::msg::DeviceInfo`） |
| 旧 protobuf `TypeSupport`（没有该访问器） | `nullptr` | 信封：`dds_create_topic(participant, &astra_dds_WireMessage_desc, …)` | `astra::dds::WireMessage`，行为一行未变 |

`astra::rmw::Participant` 的接口按 ABI 规则冻结（`docs/design/astra_rmw.md` §2），typed 入口因此是
本后端的**扩展接口**而不是接口模块的改动（`include/astra/rmw_cyclonedds/detail/typed_topic.hpp`）：

    struct DdsType {
      std::string type_name;
      const dds_topic_descriptor_t* descriptor{nullptr};
      PayloadValidator validate;   // 该类型的有界解码器（§3.7）；订阅端可以为空
    };

    template <typename TypeSupport> DdsType MakeDdsType(const TypeSupport&);   // 类型即开关
    class TypedParticipant {   // CycloneParticipant 实现；dynamic_cast 到它即可
      Result CreateTypedPublisher(topic, type, qos, out);
      Result CreateTypedSubscription(topic, type, qos, capacity, out);
    };

**描述符从哪来**：`astra_generate_idl_types()` 除了 C++ 类型与 schema 表，还用同一个 `.idl` 跑
`idlc -l c` 并把 C 代码编进目标；生成头里给出访问器
`inline const struct dds_topic_descriptor* astra_idl_dds_descriptor(const X*)`，拍平的 C 符号名
（`aos_status_msg_DeviceInfo_desc`）由**生成器**算出来，使用方从不手写（`docs/design/astra_idl.md`
§9.4/§9.6）。`TypeSupport<T>::DdsDescriptor()` 就是它的 ADL 转发。

**与信封的关系**（两者在同一进程、同一 participant 内并存，互不影响）：

| 方面 | 信封 | typed |
|---|---|---|
| 线上字节 | `WireMessage.payload` = 业务字节 | 该 DDS 类型的样本，由 Cyclone 按协商出的表示编码 |
| `SerializedMessage::payload` 的含义 | protobuf 二进制 | 用户类型的 **XCDR1** 字节（`TypeSupport<T>::Serialize()` 的产物） |
| `schema_hash` | 必填，参与丢包判定与 topic 名截断 | 无（IDL 类型没有 schema hash；类型匹配交给 DDS/XTypes，S4 全局替换 schema hash） |
| topic 名 | `EncodeTopicName(topic, schema_hash, …)` | `EncodeTopicName(topic, type_name, …)`：命名规则不变（工具照旧解码），截断时用类型名做区分后缀 |
| 端点 USER_DATA | 写业务身份（§3.5） | **不写**：DDS 类型名本身就是业务身份 |
| 图查询的 `type_name` | USER_DATA → 缺失时回落 `astra::dds::WireMessage` | DDS 类型名（`DCPSPublication`/`DCPSSUBSCRIPTION` 的 `type_name` 字段），无需 USER_DATA 兜底；`GetEndpointInfo` 同样回填 |
| 一个名字两种类型 | `kAlreadyExists` | `kAlreadyExists`（同一 topic 名不允许两种 DDS 类型，D18 §4"禁止混用"） |

**写/读路径**（`src/typed_codec.cc`）：`dds_write()` 和 `dds_take()` 作用在 idlc 生成的 C 结构体上，
而 rmw 层携带的是 XCDR1 字节，两者之间用 Cyclone 自己的 CDR 流编解码桥接，**编码版本固定为 1**——
正是 `astra_typesupport` 与 Cyclone 逐字节对比过的那一版（`docs/design/astra_typesupport.md` §9.4）：

    Publish(bytes)  : dds_stream_read_sample(XCDR1=1, desc) ──► C 样本 ──► dds_write()
    Take()          : dds_take() ──► C 样本 ──► dds_stream_write_sample(XCDR1=1) ──► bytes

桥接是**表示无关**的：C 样本与编码版本无关，线上用 XCDR1 还是 XCDR2 由 Cyclone 按类型的扩展性自己
协商，与本模块无关。桥接不按成员名做任何事，没有 per-type 生成代码。

**桥接的自校验**：写入前把字节读进 C 样本、再序列化回来，要求**逐字节等于输入**（尾部多余字节按
`docs/02` §8 接受）。不相等就返回 `kSerializeFailed`，不把"少了成员"的样本发出去。

**限制（实测于 vendored Cyclone DDS 11.0.1）**：

| 类型形状 | typed 发布 | typed 订阅 |
|---|---|---|
| 标量 / `string` / `sequence<T>` / 定长标量数组 / `@optional` | 可（`@optional` 排在嵌套结构体**之前**，见下一行） | 可 |
| 嵌套结构体 | 可（作为最后一个成员最稳） | 可 |
| 嵌套结构体**之后**还有 PL（`@optional`）成员 | 桥接拒绝（XCDR1 读侧错位，样本里的 optional 变空） | 可（`dds_take` 走 Cyclone 自己的解码路径，实测全对） |
| 结构体定长数组（`Inner a[2]`） | 桥接拒绝（XCDR1 读侧不回落该成员） | 可 |
| `@mutable` / `map` / `union` / `wchar` 等 | 不支持（S1 已拒绝生成，`docs/design/astra_idl.md` §9.7） | — |

拒绝是**安全行为**而不是缺陷：XCDR1 读侧的这些空缺会静默丢成员，桥接宁可报错也不发半条样本
（用例 `TypedTopicTest.ATypeTheByteBridgeCannotReproduceIsRefused`）。订阅侧不受影响，因为它只依赖
`dds_take`。**修法**是把桥接换成"按 schema 表把 C 样本 ↔ 字节"的自实现（S6 的自产 cdr ops），
不属于 S3 的范围。

**在接口模块之外使用**：`TypedParticipant` 与 `DdsType` 在 `detail/` 里、插件 ABI 只导出三个入口
函数，所以 typed 入口目前只在模块内（及其测试）可用；S4 把上层接过来时需要给插件 ABI 加一个
typed 入口（那是 `docs/design/astra_rmw.md` 的接口变更，不在本模块里单方面决定）。

**测试**：§7.1 `typed_topic`、§7.2a `cross_process_typed`。两个用例的 fixture
（`examples/idl/status.idl` 的 `DeviceInfo` 与 `test/idl/typed_topic.idl`）在构建期走**同一套**两个工具：
`astra_idl_gen`（C++ 类型 + schema 表，即 §3.7 的解码器）与 `idlc -l c`（C 结构体 +
`dds_topic_descriptor_t`）。断言 `dds_get_type_name()` 与图查询给出的都是业务类型名。

**测试期依赖**：这些测试二进制链接 `astra::typesupport`（仅测试），解码器用真实现；订阅端的半个进程
（`cross_process_typed_subscriber`）故意只填 `type_name` + `descriptor`、不填 `validate`，证明订阅
不需要解码器（§3.7）。运行时后端仍然只 `include` schema ABI 头、不链接 `astra_typesupport`。

### 3.7 外部字节的信任边界（typed 写路径）

`Publish(SerializedMessage)` 的 `payload` 是**调用方给的任意字节**：正常情况下来自
`TypeSupport<T>::Serialize()`，但也可能来自一个有 bug 的调用方、一段手工拼出来的缓冲区，或者一个
"反序列化后再编码"的中间层。写路径上有两处会把这些字节当结构化数据解释，而它们的信任级别完全不同：

| 层 | 代码 | 对字节做了什么 | 喂坏字节时 |
|---|---|---|---|
| ① 有界校验 | `DdsType::validate`（即 `TypeSupport<T>::Deserialize()`），`src/typed_codec.cc` 的 `ReadSample()` 在**接触 Cyclone 的读取器之前**先调它 | 按 schema 表逐成员做**界限算术**：剩余字节是否容得下声明的 `string` 长度、`sequence` 元素个数 × 元素尺寸、`@optional` 成员的参数长度、对齐后的偏移；任何一处超出即 false | false → `kSerializeFailed`，读者根本看不到这些字节 |
| ② Cyclone 的 CDR 读取器 | `dds_stream_read_sample()` | 从流里读出 `string`/`sequence` 的长度，然后**原样取走那么多字节**（`dds_stream_reuse_string` 的 `memcpy`） | 越界读（ASAN: heap-buffer-overflow）。**它不能直接吃外部字节** |

**① 从哪里来**：`MakeDdsType()` 用 SFINAE 探测类型支持是否同时提供 `message_type` 与
`Deserialize(const uint8_t*, size_t, T*)`（`detail/typed_topic.hpp` 的 `detail::HasBoundedDecoder`）：
有就把它包成 `DdsType::validate`，没有就留空。这样"能解"与"合法"不可能漂移——**这些字节本来就是同一个
类型支持的 `Serialize()` 写出来的**，而校验它们的又是它的 `Deserialize()`。探针是模板，所以模块只读
类型、不链接 `astra_typesupport`（§2.3）。

**fail-closed**：`CreateTypedPublisher()` 在 `type.validate` 为空时返回 `kInvalidArgument`（message
提示改用 `astra::typesupport::TypeSupport<T>` 建类型），而不是先收下、等第一次 `Publish()` 再说。写路径
是整条链路上唯一"外部字节直接进入读侧"的入口，一个没有解码器的类型在这里就是没有闸门。用例
`TypedTopicTest.ATypedPublisherWithoutABoundedDecoderIsRefused` 是这条 fail-closed 的钉子。

**订阅端为什么不需要**：`Take()` 走 `dds_take()`，Cyclone 在把样本交给读侧之前自己已经
`dds_stream_normalize()` 过（`dds_serdata_default.c:396`），所以 `CreateTypedSubscription()` 不要求
解码器、也不拒绝空的 `validate`——跨进程用例的订阅端故意不填它。

**② 为什么不能自己防**：Cyclone 的读侧不是"可容错的解析器"，它假设上游已经校验过；本模块的 typed 写路径
是唯一绕过那道上游校验的入口，所以闸门必须放在这里（①）。信任边界落在 `ReadSample()` 的那一行上，而不是
落在"调用方守规矩"上。

**为什么不是 `dds_stream_normalize()`**：它确实是接收侧用的有界校验器（`dds_serdata_default.c:396`），
但实测（vendored Cyclone DDS 11.0.1）它拒绝**自己 writer** 写出的合法样本：凡是带 `@optional` 成员的
类型，正当的 XCDR1 参数列表编码在它那里就判失败（参数列表校验与 writer 的输出不一致，具体机制
to verify）。用它做闸门等于把合法样本一起拒了，因此这一版把它从写路径删除，闸门改成类型支持自己的有界
解码器。

**失败语义**：坏字节 → `Result{code = kSerializeFailed, message = "astra_rmw_cyclonedds: Publisher::Publish:
the payload is not XCDR1 of '<类型>': …"}`。选 `kSerializeFailed` 而不是 `kInvalidArgument`：参数本身
（`type_name`、指针）没有问题，坏的是**字节内容**，与 `docs/02-wire-protocol.md` 里"编码失败"同类。
创建期的 fail-closed 相反，是 `kInvalidArgument`：出错的是**参数**（类型），不是字节。

**三层防御**（按强度从"判据"到"兜底"）：

1. `DdsType::validate`（`TypeSupport<T>::Deserialize()`）——有界校验，坏字节的**正常**出路：截断的
   `string` 长度、超大长度字段、空字节流、只有头部的样本、`sequence` 元素个数造假，全部在这一层拒绝。
   用例 `ATypedWriterRejectsABrokenPayload` 与 `RejectsASequenceLengthBeyondThePayload` 逐条先断言解码器
   本身拒绝该 payload，再断言 `Publish()` 返回 `kSerializeFailed`，且随后一条合法样本仍能发出。
2. 零填充的私有读缓冲——读者运行在一份 `payload + 64 + sizeof(C 样本)` 的副本上，且校验通过后
   `[actual_size, end)` 填零；即使 Cyclone 11.0.1 的读侧在某个类型形状上与 cdr ops 不一致（§3.6 限制），
   它也读不到分配之外的内存。这一层是内存安全的兜底，不是正确性判据。
3. 读回自校验（§3.6"桥接的自校验"）——读出来再写回去必须逐字节等于输入前缀，防止"静默丢成员"的样本上线。

**S6 之后这条限制怎么消失**：S6 把桥接换成**自产 cdr ops**（按 schema 表在 C 样本与字节之间双向转换，
`docs/design/astra_typesupport.md` 的 schema 表是唯一权威），那时三层并成一层——解码器本身就是有界的
（S2b 已有截断拒绝与用例），Cyclone 的 CDR 读取器不再出现在这条路径上，①处这一行随之删除。

**不受影响的两侧**：订阅侧走 `dds_take()`，Cyclone 在读之前已经 `normalize` 过（`dds_serdata_default.c`），
本节只修写路径。Fast DDS 侧同样不需要修：它的 typed 写路径只把 `payload` 拷进 Fast DDS 的
`SerializedPayload_t`（`astra_rmw_fastrtps_cpp/src/schema_topic_data_type.cc` 的 `serialize()`，边界判据是
`needed > payload->max_size`），全程不做 CDR 解码，坏字节到不了任何"长度驱动"的 `memcpy`。

## 4. 内部结构

### 4.1 文件划分

| 文件                                                            | 职责                                                          |
|---------------------------------------------------------------|-------------------------------------------------------------|
| include/astra/rmw_cyclonedds/detail/dds_error.hpp/.cc         | dds_return_t → 文本 + Result；唯一的错误文本拼装点（kErrorPrefix）         |
| include/astra/rmw_cyclonedds/detail/topic_naming.hpp/.cc      | user topic ↔ DDS topic（/a/b 变 a__b，及反解；>200 字节规则）        |
| include/astra/rmw_cyclonedds/detail/endpoint_identity.hpp/.cc | 业务类型身份 ↔ USER_DATA 文本（编码/解码/截断，§3.5）                    |
| include/astra/rmw_cyclonedds/detail/graph_query.hpp/.cc       | 四个 builtin reader、dds_read 读取、GUID 格式化、200 ms 快照（§4.3(e)）     |
| include/astra/rmw_cyclonedds/detail/qos_mapping.hpp/.cc       | Qos → dds_qos_t*（8 维度）+ reader 的 resource_limits            |
| include/astra/rmw_cyclonedds/detail/wire_codec.hpp/.cc        | SerializedMessage ↔ astra_dds_WireMessage（分配/释放/校验集中在这里）    |
| include/astra/rmw_cyclonedds/detail/participant_state.hpp/.cc | 跨实体共享状态：alive、mutex、DDS topic 缓存、图查询快照、LogSink、"只报一次"集合    |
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

图查询的 builtin reader 是 participant 的**子实体**，因此它们的删除必须发生在
`dds_delete(participant)` **之前**：`CycloneParticipant::~CycloneParticipant()` 与
`CycloneBackend::Shutdown()` 都先调 `GraphQuery::ReleaseLocked()`（幂等），再删 participant。
只由 `GraphQuery` 的析构去删句柄是不行的——那时 participant 可能已经没了。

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

反解（图查询要把 DDS 名报成用户 topic 名）：去掉 `astra__` 前缀，把每个 `__` 换回 `/`，
补一个前导 `/`。两条边界写进 `topic_naming.hpp`、由 `TopicNaming.Decodes*` 用例断言：

- 结果总是**规范形式**：`vehicle/state` 与 `/vehicle/state` 编码到同一个 DDS 名，都反解成 `/vehicle/state`；
- 段里本来就有 `__` 的名字、以及编码时被截断的超长名字，反解出来是**稳定唯一但与原文不同**的字符串
  （编码本身是有损的，这一点在 `docs/02` §3 的规则里就已确定，不是图查询引入的）。

图查询里，`CountEndpoints`/`GetEndpointInfo` 的入参 topic 先做一次"编码再反解"归一化，
所以调用方写 `vehicle/state` 或 `/vehicle/state` 都能命中同一条图记录。**例外**：超过 200 字节的
topic 名在编码时会被截断，而截断结果依赖 schema hash（图记录用的是端点创建的 hash），因此
按这种超长名字查图得到的是"不在图里"（0 计数 / 空 vector）——同一个限制在
`DecodeTopicName` 的头注释里已写明，属于 `docs/02` §3 的命名规则，而不是图查询的取舍。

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

**(e) 图查询：builtin topic + 200 ms 快照（graph_query.cc）**

```text
RefreshLocked(participant):                       // 调用方线程，state->mutex 内
  if (refreshed && now - refreshed_at < 200ms) return Ok      // 缓存命中：一次 CLI 调用只读一次
  EnsureReadersLocked():                           // 惰性，第一次查询时建
      for t in {DCPSTOPIC, DCPSPUBLICATION, DCPSSUBSCRIPTION, DCPSPARTICIPANT}:
          r = dds_create_reader(participant, t, NULL, NULL)   // 默认 QoS：Cyclone 禁止给 builtin reader 设 limits
          失败 -> 删掉已建的 -> kBackendFailure "astra_rmw_cyclonedds: dds_create_reader: the builtin reader
                  for <NAME> could not be created (<RETCODE>)"
  for reader in {PUBLICATION, SUBSCRIPTION}:       // 端点：is_publisher 由来源 reader 决定
      loop: buf[16]={NULL}; n = dds_read(reader, buf, si, 16, 16)
            n < 0 -> kBackendFailure（指名 builtin topic）
            for 每个样本:
               !(valid_data && instance_state == ALIVE) -> 跳过      // 见下"处置"
               topic_name 反解失败（不是 astra__ 命名空间）-> 跳过     // builtin topic 自己、别人的 peer
               guid = FormatGuid(endpoint->key); type/schema = 解码 endpoint->qos 的 USER_DATA
            dds_return_loan(reader, buf, n)          // dds_read 给的是 loan（buf[0]==NULL 时）-> 必须归还
  DCPSTOPIC / DCPSPARTICIPANT 同理（topic 类型名用作类型名兜底；participant 只取 guid）
  BuildTopics(): 按用户 topic 名聚合端点 -> counts、type_name（端点身份 > 端点 DDS 类型名 > DCPSTOPIC 类型名）
  refreshed_at = now
```

**为什么成员资格来自端点而不是 DCPSTOPIC（实测，Cyclone 11.0.1）**：topic 实例被处置后，
DCPSTOPIC 的 reader 里同时留着一个 `valid_data=1, instance_state=NOT_ALIVE_DISPOSED` 的样本和
一个 `valid_data=0` 的样本——只看 `valid_data` 会让一个早已删掉的 topic 永远留在图里。端点实例
同样成对出现，但**实例状态**会同时更新，所以过滤条件是
`valid_data && instance_state == DDS_ALIVE_INSTANCE_STATE`；`GraphQuery.Forgets…` 与
`DiscoverySemantics.ForgetsTopicsOfADestroyedParticipant` 断言了 2 s 内的消失。

**三个容易踩的坑（都已在代码里注释）**：

1. `dds_read` 在现代 Cyclone 里返回的是**loan**（`buf[0]==NULL` 时）：样本是这个 reader 的
   loan pool 的，不是调用方的 `malloc`。归还是 `dds_return_loan(reader, buf, n)`；
   `dds_builtintopic_free_*(…)` 只适用于 `dds_get_matched_*_data` 那种"新分配的单个样本"，
   用它去放 read 出来的样本会 `free(): invalid pointer`（实测直接 abort）；
   `dds_sample_free` 需要 CDR 类型描述符，对 builtin 样本同样不适用。
2. 读之前 `buf` 必须全 NULL：非 NULL 的首项会让 `dds_read` 把它当"要归还的 loan"处理。
3. 读循环要读满一批再判断是否读完（`n == 16` 继续），否则节点多了只看到前 16 个。

**线程与阻塞**：读取是本地缓存读（发现数据由 Cyclone 接收线程入队），不发起网络请求、不注册
listener，因此**没有 DDS 回调线程上的用户代码**（§3.4）。工具线程与应用线程可以并发查图。

**(f) QoS 映射（docs/02 §6，集中在 qos_mapping.cc）**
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
dds_write / dds_take / dds_waitset_wait / dds_read / dds_return_loan / dds_qset_userdata），便于 grep 定位。

图查询与端点身份特有的错误文本（全部经 `LocalFailure`，"astra_rmw_cyclonedds: <where>: <detail>"）：

| 场景                     | 文本要点                                                                              |
|------------------------|-----------------------------------------------------------------------------------|
| builtin reader 建不出来     | `dds_create_reader: the builtin reader for DCPSTOPIC could not be created (UNSUPPORTED)`（指名哪个 builtin topic） |
| 读 builtin 数据失败         | `dds_read: reading DCPSPUBLICATION failed (…)`                                      |
| 归还 loan 失败             | `dds_return_loan failed: …`                                                        |
| topic 名不可用（空/无段）       | `Participant::CountEndpoints: the topic name must not be empty` / `… names no topic of this wire protocol`（只一个模块前缀，不嵌套） |
| 端点身份超长被截断              | 一条 LogSink warning（每个 participant 一次）：`the endpoint identity of '<type>' exceeds 256 bytes of DDS USER_DATA and was truncated; …` |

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
| 空 payload           | 信封路径：合法（_length=0、_buffer=NULL、_release=true，往返后仍为 0 字节）。typed 路径：不是该类型的样本 → `kSerializeFailed`（§3.7）                                                                                     |
| typed 的坏 payload    | 截断的 string 长度前缀、超大长度字段、空字节流、只有头部 → 有界校验拒绝 → `kSerializeFailed`，进程不崩（§3.7；用例 `ATypedWriterRejectsABrokenPayload`）                                                                               |
| typed 的 sequence 长度造假 | 元素个数 × 元素尺寸 超出剩余字节即拒绝 → `kSerializeFailed`，既不分配也不读（用例 `RejectsASequenceLengthBeyondThePayload`）                                                                                                  |
| 非 ASCII type_name   | char* 原样透传（UTF-8 字节序列），不截断、不转码                                                                                                                                                                              |
| 版本不匹配               | version_major != 1 → 丢弃 + 计数 + 每 topic 一次告警；version_minor 更高 → 按已知字段解析并接收（docs/02 §8）                                                                                                                       |
| 写入时 history 满       | max_blocking_time = 100ms；dds_write 返回 DDS_RETCODE_TIMEOUT → kTimeout（不是 kBackendFailure），调用方可见                                                                                                             |
| capacity 极大         | 夹到 max(depth, min(capacity, INT32_MAX))，不溢出                                                                                                                                                                 |
| 分配失败                | kSerializeFailed / kBackendFailure + message；Create* 失败不留 topic/writer                                                                                                                                      |
| 未安装 LogSink         | 完全静默；Result 仍可定位                                                                                                                                                                                            |
| 图查询：participant 已销毁   | 四个查询全部 → kNotInitialized（锁内先看 alive，再碰 builtin reader）                                                                                                                                                          |
| 图查询：后端没跑过任何查询     | builtin reader 在第一次查询时创建；在此之前 participant 上没有任何额外 DDS 实体                                                                                                                                                     |
| 图查询：topic 不在图里       | CountEndpoints → 0/0；GetEndpointInfo → 空 vector；都不是 kNotFound                                                                                                                                                    |
| 图查询：另一个进程的端点      | 与同进程完全一致（builtin topic 本来就是这么工作的）；跨进程验收见 §7.2                                                                                                                                                 |
| 图查询：peer 没有端点身份     | type_name = astra::dds::WireMessage（DDS 侧类型名）、schema 空；EndpointInfo.type_name 空                                                                                                                                 |
| 图查询：缓存窗口内          | 快照 ≤200 ms；用例 `GraphQuery.ReusesTheSnapshotWithinTheCacheTtl` 断言"TTL 内新增的端点不出现、TTL 后出现"                                                              |
| 端点身份超长            | 先丢 schema，再截类型名；一条 warning；图里如实显示截断后的类型名                                                                                                                                                                  |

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
| typed_topic         | TheDescriptorNamesTheBusinessType                                                         | idlc 描述符建 topic 后 `dds_get_type_name()` 等于 `astra::rmw_test::typed::Report`（不是 `astra::dds::WireMessage`），且等于描述符的 `m_typename` |
|                     | TheTypeSupportDecidesTheWirePath / ATypeTheByteBridgeCannotReproduceIsRefused              | `MakeDdsType()`：有 `DdsDescriptor()` 得到描述符（有 `Deserialize()` 时同时填上 `validate`），没有的得到 `nullptr`；`nullptr` 描述符调 typed 入口 → `kInvalidArgument`；桥接回放不了的类型被拒绝而不是丢成员（该 payload 先被断言能被解码器接受，所以拒绝来自桥接自身） |
|                     | ATypedPublisherWithoutABoundedDecoderIsRefused                                            | 有 `DdsDescriptor()` 但没有 `Deserialize()` 的类型：`MakeDdsType()` 的 `validate` 为空 → `CreateTypedPublisher` 返回 `kInvalidArgument`（fail-closed，§3.7）；同一类型仍可建订阅（`Take()` 不经过 CDR 读取器） |
|                     | RoundTripsEveryFieldOfARealDdsType / AnAbsentOptionalMemberStaysAbsent                    | typed 同进程收发：`sequence<float>`、嵌套结构体、`@optional`（存在/缺失）逐字段相等，且收到的字节与发出的 XCDR1 字节完全相同 |
|                     | TheGraphNamesTheBusinessTypeWithoutAnEndpointIdentity / TypedAndEnvelopeTopicsCoexist     | typed topic 的图查询 `type_name` = 业务类型名、schema 为空（端点无 USER_DATA）；同一 participant 上信封 topic 仍报业务身份 + schema hash |
|                     | OneTopicNameCannotCarryTwoTypes / ATypedWriterRefusesAnotherTypeName / ATypedWriterRejectsABrokenPayload / RejectsASequenceLengthBeyondThePayload | 同名不同 DDS 类型 → `kAlreadyExists`；typed 发布只认自己的类型名；坏字节（截断长度前缀、2 GiB 长度字段、空流、只有头部、`sequence<float>` 元素个数造假）每例先断言类型的有界解码器本身拒绝它、再断言 `Publish()` 返回 `kSerializeFailed`，且随后一条合法样本仍能发出（进程与 writer 都没被破坏，§3.7） |
|                     | KeepsTheEnvelopeIdentityAcrossTheWire                                                                                 | flags/type_name/schema_hash 过线后不变                                                                                                              |
| schema_guard        | DropsForeignSchemaHashAndReportsOnce                                                                                  | 3 条错误 schema 样本：Take 全 Ok 且 taken=false、计数==3、LogSink 只收到 1 条 warning（level 2）                                                              |
|                     | DropsForeignTypeName / DropsForeignVersionMajor                                                                       | 各自的计数与一次性告警（版本用例由原始 DDS writer 写入 version 7 的样本）                                                                                               |
|                     | HasNoWarningsForAHealthySubscription                                                                                  | 正常样本不产生任何告警与计数                                                                                                                                 |
|                     | RejectsNullTakeArguments                                                                                              | Take 的三个输出指针为 null → kInvalidArgument                                                                                                          |
| discovery_semantics | ReportsOnlyTopicsThisParticipantCreated                                                                               | 本 participant 的 topic 在列表且带回 type_name/schema_hash；输出先清空；另一 participant 的 topic **不在**（§1.4 语义边界）；nullptr → kInvalidArgument；逆序销毁后 Shutdown 幂等 |
| endpoint_identity   | EncodesTheDocumentedShape / OmitsASchemaHashItDoesNotHave / DecodesWhatItEncoded / RejectsForeignUserData              |
|                     | ToleratesFieldsItDoesNotKnow / DropsTheSchemaBeforeCuttingTheTypeName / CutsTheTypeNameWhenEvenThatDoesNotFit            |
|                     | WritesAndReadsTheUserDataOfAQos / RejectsAnInvalidQosOrTypeName                                                        |
| graph_query         | FormatsADdsGuidAsFourHexGroups / ReportsTopicsEndpointsAndParticipantsOfTheDomain                                       |
|                     | ForgetsDestroyedEndpointsAndParticipants / FallsBackToTheEnvelopeTypeForAPeerWithoutIdentity                           |
|                     | ReusesTheSnapshotWithinTheCacheTtl / SurvivesConcurrentQueries                                                          |
|                     | RejectsInvalidArgumentsAndReportsDestroyedParticipants                                                                  |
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

### 7.2a 跨进程 typed topic（astra_rmw_cyclonedds_cpp.cross_process_typed）
两个进程、一个专用 DDS domain、一条 `examples/idl/status.idl` 的真实 DDS 类型
`aos::status::msg::DeviceInfo`：subscriber 进程先起（typed reader），publisher 进程等
`MatchedSubscriptions() > 0` 再发 5 条 XCDR1 字节；subscriber 逐字段校验（`sequence<float>` 的 3 个
元素、4 个字符串、8 个标量）并按 `temperature_c` 辨认每一条，缺一条或任一处不符即非 0 退出。两侧都
打印收到的业务类型名与字节数，是「跨进程 typed 收发成立」的直接证据。

两侧的 `DdsType` 故意不一样：publisher 用 `MakeDdsType(astra::typesupport::TypeSupport<DeviceInfo>())`
——带 §3.7 的真实有界解码器，它写的每一条字节都要先过这道闸门；subscriber 只填 `type_name` +
`descriptor`（来自 idlc 描述符），`validate` 为空，因为 `Take()` 不经过 CDR 读取器。这既是依赖方向的
证据（`astra_typesupport` 只被测试的写侧链接），也是"订阅不需要解码器"的证据。

### 7.2b 跨进程图查询（astra_rmw_cyclonedds_cpp.cross_process_graph）
host 进程建一个 writer 与一个 reader，observer 进程只有 participant；observer 从 DDS 发现里读到
topic、端点计数与端点身份（§3.5、§4.3 (e)），证明图查询是跨进程成立的，而不是只在同进程里自洽。
脚本 `test/run_cross_process_graph.sh`。

### 7.3 依赖与 mock

- 契约与单元测试都打**真实的 Cyclone DDS**（无 mock）：这是"唯一一个落到真实 DDS 的模块"，
  mock 掉 DDS 会让本模块失去意义。对真实 DDS 的隔离手段是独立 domain（73）+ 有界截止时间。
- 插件加载测试依赖 .so 的构建后路径（$<TARGET_FILE:...> 编进测试）。

### 7.4 Sanitizer

-fsanitize=address,undefined -fno-omit-frame-pointer 下本模块全部 15 个 CTest 全绿（detect_leaks=1），
重点覆盖：1MB payload 的 _release 释放路径、LoadLibrary 到 UnloadAll 的 .so 生命周期、
跨进程两个进程各自的 ASAN 报告。

**外部字节的信任边界（§3.7）**：`TypedTopicTest.ATypedWriterRejectsABrokenPayload`、
`TypedTopicTest.RejectsASequenceLengthBeyondThePayload` 与
`TypedTopicTest.ATypedPublisherWithoutABoundedDecoderIsRefused` 是这条边界唯一的机器判据——在加有界校验
之前，单是 `{0x7f, 0x00, 0x00}` 就足以让 ASAN 在 `dds_stream_reuse_string` 里报 heap-buffer-overflow
（`dds_stream_read_sample` ← `TypedCodec::ReadSample` ← `CyclonePublisher::Publish`）。这几个用例必须在
ASAN+UBSAN 下全绿，而不是"能跑"：它们断言的是"返回错误码且进程不崩"，ASAN 报告本身就是失败。

## 8. 验收标准

### 8.1 硬性判据

| # | 判据                                                                                                 |
|---|----------------------------------------------------------------------------------------------------|
| 1 | cmake -S . -B build-cy -G Ninja -DASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp" 成功 |
| 2 | 构建零警告（-Wall -Wextra -Wpedantic，grep -c 'warning:' == 0；idlc 生成的 C 代码按第三方处理）                             |
| 3 | ctest --test-dir build-cy --output-on-failure 全绿（本模块 15 个 CTest：11 个进程内单测/契约 + `typed_topic` + 3 个跨进程，含 11 个契约用例）          |
| 4 | ASAN+UBSAN 同一批测试全绿，零 ASAN 报告（重点是 §3.7 的 `typed_topic` 与 `cross_process_typed`）                       |
| 5 | nm -D libastra_rmw_cyclonedds_cpp.so 三个符号齐全                                                        |
| 6 | grep -rnE 'printf\|fprintf\|std::cerr\|std::cout' src/ 为空                                          |
| 7 | 本文件 8 节齐全，§3.3 与实现符号逐一对应                                                                           |


- **typed topic**：`dds_get_type_name()` 是 IDL 全限定名；同进程与跨进程逐字段一致；typed topic 的
  图查询 `type_name` 就是业务类型名（端点无 USER_DATA）；信封路径的 11 个契约用例与图查询用例不变。
- **信任边界（§3.7）**：五个坏 payload（截断 `string` 长度、超大长度字段、空字节流、只有头部、
  `sequence<float>` 元素个数造假）逐例被类型的有界解码器拒绝；没有解码器的类型在建 writer 时就被拒
  （fail-closed）；以上全部在 ASAN+UBSAN 下零报告。
### 8.2 Reviewer 可直接执行的命令

```bash
cd /home/waytous/workspace/astra

# 1) 配置 + 构建 + 零警告
#    astra_idl 与 astra_typesupport 在这里是必需项：typed topic 的测试要用 astra_idl_gen 生成 C++ 类型与
#    schema 表，并从 astra_typesupport 取真实的有界解码器（仅测试期链接；插件与 core 不链接它）
cmake -S . -B build-cy -G Ninja \
  -DASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp"
cmake --build build-cy 2>&1 | tee /tmp/cy_build.log | tail -3
grep -c 'warning:' /tmp/cy_build.log                 # 期望 0

# 2) 全套测试（单元 + 契约 11 例 + 插件加载 + typed + 跨进程）
ctest --test-dir build-cy --output-on-failure

# 3) 契约用例数（期望 11）
./build-cy/astra_rmw_cyclonedds_cpp/astra_rmw_cyclonedds_cpp_backend_contract_test \
  --gtest_list_tests | grep -cE '^  '

# 4) 插件符号（期望 3 行）
nm -D --defined-only build-cy/astra_rmw_cyclonedds_cpp/libastra_rmw_cyclonedds_cpp.so \
  | grep astra_rmw_backend

# 5) 不打印（期望空）
grep -rnE 'printf|fprintf|std::cerr|std::cout' astra_rmw_cyclonedds_cpp/src

# 6) 源码树里没有第二份 wire IDL / 生成物（期望空；test/idl 是 typed 用例的输入，不是第二份 wire IDL）
find astra_rmw_cyclonedds_cpp/src astra_rmw_cyclonedds_cpp/include -name '*.idl' -o -name 'wire_message.*'

# 7) ASAN + UBSAN
#    RelWithDebInfo：vendored Cyclone 的 Debug 构建开着 assert()，best-effort + transient-local 的
#    契约用例会撞上它的 ddsi_add_heartbeat 断言（库自身的问题，与本模块无关），ASAN 构建不背这个噪声。
cmake -S . -B build-cy-asan -G Ninja \
  -DASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g' \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined' \
  -DCMAKE_SHARED_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-cy-asan
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  ctest --test-dir build-cy-asan --output-on-failure

# 7b) 信任边界（§3.7）单独跑：两个 typed 用例必须全绿且零 ASAN 报告
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  ctest --test-dir build-cy-asan -R 'typed_topic|cross_process_typed' -V

# 8) 跨进程用例单独跑（打印两端输出）
ctest --test-dir build-cy -R cross_process -V

# 9) 环境变量覆盖 domain
ASTRA_TEST_DOMAIN=91 ctest --test-dir build-cy -R cross_process -V

# 10) 清掉私有构建目录
rm -rf build-cy build-cy-asan
```
