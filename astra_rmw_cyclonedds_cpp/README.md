# Cyclone DDS 后端（astra_rmw_cyclonedds_cpp）

astra::rmw 的 Cyclone DDS 实现，以插件 .so 交付：进程启动时由
rmw::BackendRegistry::LoadLibrary() 加载，上层只认 astra_rmw 的接口。

设计文档（含接口映射表、生命周期、失败边界、测试策略与验收命令）：
docs/design/astra_rmw_cyclonedds_cpp.md

## 做什么

- 实现 Backend / Participant / Publisher / Subscription / WaitSet / GuardCondition 六个接口。
- 导出插件 ABI 的三个符号：astra_rmw_backend_create / astra_rmw_backend_destroy /
  astra_rmw_backend_abi_version。
- 线协议：用 idlc 从 astra_rmw/include/astra/rmw/dds/wire_message.idl（唯一副本）
  在构建目录生成 wire_message.c/.h，src/wire_codec.cc 负责与 rmw::SerializedMessage 的双向转换。
- QoS 映射集中在 src/qos_mapping.cc（8 个维度，docs/02 §6），topic 命名在 src/topic_naming.cc
  （docs/02 §3：/vehicle/state -> astra__vehicle__state）。
- 身份校验：schema_hash / type_name / version_major 不匹配的样本丢弃 + 计数 + 每 topic 一次
  告警，Take 仍返回 Ok 且 taken=false（docs/02 §3/§8）。

## 不做什么

- 不改 astra_rmw 的接口；不做类型序列化（payload 是不透明字节）；不依赖 astra_logging
  （诊断只走 rmw::LogSink）；不注册 DDS listener（Take 是拉模式）；不依赖 rcl/rclcpp。
- 图查询走 DDS builtin topic（DCPSTOPIC/DCPSPUBLICATION/DCPSSUBSCRIPTION/DCPSPARTICIPANT 的
  惰性 reader + 200 ms 快照）：GetTopicNamesAndTypes() 是**域内真实图**，跨 participant、跨进程；
  CountEndpoints()/GetParticipants()/GetEndpointInfo() 是同一张快照的另外三个切面。
  （ABI 1 时它只是本 participant 的登记表，那个限制已撤销，见设计文档 §1.4。）
- 业务类型名不在 DDS 类型里（线上只有信封类型）：本后端把它写进端点的 USER_DATA QoS，
  图查询从那里读回（设计文档 §3.5）。

## 构建与测试

    cd <repo root>
    cmake -S . -B build-cy -G Ninja \
      -DASTRA_ONLY="astra_cyclonedds;astra_rcutils;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp"
    cmake --build build-cy
    ctest --test-dir build-cy --output-on-failure

`astra_idl` 与 `astra_typesupport` 在上面这条命令里是**测试期**依赖：typed topic 的用例要用
`astra_idl_gen` 从 fixture `.idl` 生成 C++ 类型与 schema 表，并从 `astra_typesupport` 取真实的有界解码器
（放一个 accept-all 的桩等于把闸门拆掉）。插件 `.so` 与 `astra_rmw_cyclonedds_cpp_core` 不链接它们，
导出集里 `astra::rmw_cyclonedds_cpp` 仍然只依赖 `astra::rmw`（设计文档 §2.3、§3.7）。

测试包含：topic 命名、QoS 映射（dds_qget_* 回读）、信封编解码（空/1MB/非 ASCII/损坏样本）、
真实 DDS 往返、身份校验与一次性告警、DDS 图查询（builtin topic + USER_DATA 端点身份）、astra_rmw 的 11 个契约用例（通过
.so 的工厂构造）、LoadLibrary 插件加载、typed topic（真实 DDS 类型 + 坏 payload 的信任边界 + 无解码器类型
的 fail-closed），以及三组跨进程 E2E（信封 / typed / 图查询，默认 domain 73/73/97，可用
ASTRA_TEST_DOMAIN 覆盖）。
