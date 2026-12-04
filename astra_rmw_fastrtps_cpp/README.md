# Fast DDS 后端

## 1. 定位
Fast DDS 的 Astra RMW 实现。功能与 Cyclone DDS Backend 基本对应，但内部使用 Fast DDS API。

## 2. 主要职责
- Fast DDS 初始化。
- Participant 管理。
- Publisher / Subscriber 管理。
- DataWriter / DataReader 管理。
- QoS 转换。
- Discovery。
- Listener / WaitSet。
- 数据收发。
- 错误处理。
- 统一消息格式适配。  

两个后端应当遵循同一份 Astra Wire Protocol 和统一 QoS 语义。例如：
```text
                   astra_rmw
                       |
          +------------+------------+
          |                         |
          v                         v
   Cyclone DDS Backend        Fast DDS Backend
          |                         |
          v                         v
      Cyclone DDS                Fast DDS
          |                         |
          +------------+------------+
                       |
                 DDS Network
```
这里还有一个非常重要的设计要求：

两个 Backend 必须能够互相通信，而不只是分别能够与自己通信。

因此应该建立专门的跨后端互通测试。