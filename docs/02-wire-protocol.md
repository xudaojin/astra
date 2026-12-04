# Astra 线协议规范（Wire Protocol v1）

本文是两个 DDS 后端必须共同遵守的**唯一跨实现契约**。改动本文等同改动 ABI，需要 ADR 记录。

## 1. 设计取舍

**单信封类型（type-erased envelope）**：DDS 网络上只存在一种 topic 数据类型 `astra::dds::WireMessage`，
业务消息以 Protobuf 字节序列放在 `payload` 中，业务类型名放在 `type_name`。

理由与代价：

| 好处                          | 代价                                     |
|-----------------------------|----------------------------------------|
| 两个后端无需为每个业务消息生成 DDS 类型，天然互通 | 失去 DDS 按业务类型的内容过滤（content filtering）能力 |
| 新增消息类型零后端改动                 | DDS 层无法表达业务字段级别的 QoS 语义                |
| 后端完全与业务解耦，插件可独立发版           | 单条消息增加几十字节信封开销                         |

自动驾驶场景里过滤与字段级订阅需求由用户层做（回调内判断），因此该代价可接受。

## 2. 信封类型（IDL）

```idl
module astra { module dds {
  @final                       // 必须显式声明：见下方"扩展性"说明
  struct WireMessage {
    octet          version_major;   // 线协议主版本，当前 1
    octet          version_minor;   // 线协议次版本，当前 0
    string         type_name;       // Protobuf 全限定名，如 "astra.msg.v1.VehicleState"
    string         schema_hash;     // 类型 schema 的 SHA-256，十六进制前 32 字符
    octet          flags;           // bit0: payload 为 Protobuf 二进制；其余保留 0
    int64          sequence_number; // 发布者内单调递增
    int64          stamp_sec;       // 发布时刻（发布者时钟），秒
    uint32         stamp_nanosec;   // 纳秒部分，[0, 1e9)
    sequence<octet> payload;        // Protobuf 序列化结果
  };
};};
```

**唯一副本**：`astra_rmw/include/astra/rmw/dds/wire_message.idl`。两个后端各自用本厂商工具从该文件生成代码，
不得手写或拷贝变体。生成物只存在于各自构建目录，不安装、不提交。

**扩展性必须显式写成 `@final`**：Cyclone `idlc` 在不声明时会打印"默认 final，但未来可能改为 appendable"的告警；
一旦某厂商/某版本把默认值改为 appendable，CDR 布局（尤其是是否带 DHEADER）就会变化，两个后端会在**编译都通过**的情况下悄悄不互通。
因此把 `@final` 写死在 IDL 里，并由契约测试比对两端生成的字节长度。

CDR 布局（两个后端生成物必须一致）：
`version_major(1 byte, 对齐1)`、`version_minor(1)`、`type_name(uint32 len + utf8 + NUL, 对齐4)`、
`schema_hash(uint32 len + hex + NUL)`、`flags(1)`、`sequence_number(int64, 8 对齐)`、`stamp_sec(int64)`、
`stamp_nanosec(uint32)`、`payload(uint32 len + bytes)`。字段顺序即声明顺序，不做版本演进删改（只能追加到末尾并升 minor）。

## 3. Topic 命名

- 用户 topic：`/vehicle/state`。
- DDS topic 名：`astra__vehicle__state`（去掉前导 `/`，`/` 替换为 `__`）。
- 超长（> 200 字节）：截断为前 160 字节 + `__` + `schema_hash` 前 16 字符，保证唯一性。
- 服务：`<service>_request` / `<service>_reply` 两套 topic，沿用同一命名规则。

**不兼容性防线**：同一 topic 上 `schema_hash` 不一致的样本，接收端丢弃并置错误事件
`rmw::ErrorCode::kSchemaMismatch`，同时只打印一次告警（不刷屏）。**不允许**因为类型不匹配崩溃。

## 4. 序列化

- `payload` = Protobuf 二进制（proto3）。禁止外部封装（不再包 CdrHeader），封装由 DDS 完成。
- 序列化在 `astra_typesupport` 中完成，后端不做任何字节解释。
- 反序列化失败（字段越界/损坏）→ 丢弃样本并计数，返回 `kDeserializeFailed`。
- 序列化失败 → `publish` 返回失败，消息不发送。

## 5. Schema Hash

算法（唯一权威定义，`astra_idl` 实现，其他实现必须能逐条复现）：

1. 取目标 `.proto` 及其**传递依赖**中文件名不以 `google/` 开头的文件；
2. 按拓扑序排列：依赖在前，同层按文件名字典序；
3. 每个 `FileDescriptorProto` **清除 `source_code_info`**，使哈希与 protoc 小版本、注释、源码位置信息无关；
4. 把有序的 `FileDescriptorProto` 依次加入一个 `google::protobuf::FileDescriptorSet`，整体序列化一次（保留 protobuf 的字段与长度
   framing）；
5. `schema_hash = hex_lower(SHA-256(bytes))[0:32]`。

为什么不是"把各 descriptor 的序列化字节直接拼接"：裸拼接没有长度前缀，protobuf 解析会把连续消息视为一条合并消息，理论上不同组合可能产生相同字节，不满足单射性。
为什么不是"哈希 protoc 输出的整个 descriptor 文件"：那取决于 protoc 的发射顺序与 framing 细节，多依赖时不可控。

- 哈希在 `astra_idl` 生成期计算，作为编译期常量写进生成代码（`<符号名>_schema_hash[]`）；
- `astra_typesupport` 只承载该常量，运行期不重算；
- 运行时比对用于类型兼容性判定：不一致即丢弃样本（见 §3），**不得**退化为"反序列化失败才发现"
  ——protobuf 会把外部类型的合法字节当作未知字段解析成功，所以 schema_hash 是唯一的类型不匹配防线。

## 6. QoS 映射表

| Astra QoS 维度                 | Cyclone DDS                                   | Fast DDS                         |
|------------------------------|-----------------------------------------------|----------------------------------|
| reliability=kReliable        | `DDS_RELIABILITY_RELIABLE`                    | `RELIABLE_RELIABILITY_QOS`       |
| reliability=kBestEffort      | `DDS_RELIABILITY_BEST_EFFORT`                 | `BEST_EFFORT_RELIABILITY_QOS`    |
| durability=kVolatile         | `DDS_DURABILITY_VOLATILE`                     | `VOLATILE_DURABILITY_QOS`        |
| durability=kTransientLocal   | `DDS_DURABILITY_TRANSIENT_LOCAL`              | `TRANSIENT_LOCAL_DURABILITY_QOS` |
| history=kKeepLast(depth)     | `DDS_HISTORY_KEEP_LAST` + `depth`             | `KEEP_LAST_HISTORY_QOS` + depth  |
| history=kKeepAll             | `DDS_HISTORY_KEEP_ALL`                        | `KEEP_ALL_HISTORY_QOS`           |
| deadline=d                   | `DDS_DEADLINE(d.sec, d.nsec)`                 | `DeadlineQosPolicy`              |
| lifespan=d                   | `DDS_LIFESPAN(d.sec, d.nsec)`                 | `LifespanQosPolicy`              |
| liveliness=kAutomatic(lease) | `DDS_LIVELINESS_AUTOMATIC` + `lease_duration` | `AUTOMATIC_LIVELINESS_QOS`       |
| liveliness=kManualByTopic    | `DDS_LIVELINESS_MANUAL_BY_TOPIC`              | `MANUAL_BY_TOPIC_LIVELINESS_QOS` |

映射实现必须集中在后端的一个文件（`qos_mapping.cc`），并由契约测试逐行校验映射结果。

## 7. 发现与图信息

`rmw` 对外提供 `get_topic_names_and_types()` / `get_node_names()` 抽象。
Cyclone 用 `dds_get_topic_names`；Fast DDS 用 `get_builtin` 接口。两者返回的 `type_name` 都是
`WireMessage`，因此**业务类型名必须从信封里取**：后端额外维护 `topic -> (type_name, schema_hash)`
缓存，来源是收到的样本或发布侧注册，缓存缺失时不阻塞调用，返回空类型列表并置 `kTypeUnknown`。

## 8. 版本演进

- 信封字段只允许在末尾追加，且必须升 `version_minor`。
- 接收端遇到 `version_major` 不等：丢弃 + `kProtocolVersionMismatch`，不尝试兼容。
- 遇到更高 `version_minor`：按已知字段解析（CDR 允许尾部多余数据），正常接收。

## 9. 互通测试判据

1. Cyclone 发布 → Cyclone 订阅（同后端）。
2. Cyclone 发布 → Fast DDS 订阅（跨后端），断言 `type_name`/`schema_hash`/payload 字节一致。
3. 反向跨后端。
4. 版本不匹配丢弃、schema 不匹配丢弃、payload 损坏丢弃三条负向用例。

Fast DDS 未安装时，第 2、3 项以 CTest `SKIP` 呈现，且构建日志必须显式说明原因。
