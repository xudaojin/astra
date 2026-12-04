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
- GetTopicNamesAndTypes() 是本 participant 的进程内登记表，不是 DDS 图查询：Cyclone 11.0.1
  没有公开的图枚举 API（见设计文档 §1.4）。

## 构建与测试

    cd <repo root>
    cmake -S . -B build-cy -G Ninja -DASTRA_ONLY="astra_rcutils;astra_rmw;astra_rmw_cyclonedds_cpp"
    cmake --build build-cy
    ctest --test-dir build-cy --output-on-failure

测试包含：topic 命名、QoS 映射（dds_qget_* 回读）、信封编解码（空/1MB/非 ASCII/损坏样本）、
真实 DDS 往返、身份校验与一次性告警、discovery 语义边界、astra_rmw 的 11 个契约用例（通过
.so 的工厂构造）、LoadLibrary 插件加载，以及跨进程 E2E（默认 domain 73，可用
ASTRA_TEST_DOMAIN 覆盖）。
