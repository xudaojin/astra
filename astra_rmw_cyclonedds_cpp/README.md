# Cyclone DDS 后端
## 1. 定位
Cyclone DDS 的 Astra RMW 实现。 它是 astra_rmw 的具体实现。

主要职责：
- 初始化 Cyclone DDS。
- 创建和销毁 DomainParticipant。
- 创建和销毁 Publisher。
- 创建和销毁 Subscriber。
- 创建 DataWriter 和 DataReader。
- DDS QoS 映射。
- DDS Topic 管理。
- DDS Discovery。
- DDS Listener 和 WaitSet。
- 数据发送和接收。
- DDS 错误转换。
- Protobuf Envelope 与 DDS 数据类型映射。