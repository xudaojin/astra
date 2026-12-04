# 通信抽象

## 1. 定位
Astra Middleware Interface，统一通信中间件抽象接口。
定义中间件抽象接口，屏蔽 DDS 实现差异
它定义 Astra 与底层通信实现之间的边界。
astra_rmw 不关心底层究竟使用 Cyclone DDS、Fast DDS，还是未来其他通信实现。

## 2. 主要职责

| 功能             | 具体内容        |
|----------------|-------------|
| Backend 管理     | 后端初始化、销毁和查询 |
| Participant    | 通信参与者管理     |
| Publisher      | 发布端管理       |
| Subscriber     | 订阅端管理       |
| Service        | 服务端管理       |
| Client         | 服务客户端管理     |
| QoS            | 统一 QoS 定义   |
| Discovery      | 节点和端点发现     |
| Data Transfer  | 消息发送和接收     |
| Event          | 通信事件管理      |
| WaitSet        | 数据可用事件等待    |
| Error Handling | 统一错误处理      |

## 3. 建议定义的接口
```text
astra_rmw/
├── include/astra/rmw/
│   ├── types.hpp
│   ├── backend.hpp
│   ├── backend_factory.hpp
│   ├── participant.hpp
│   ├── publisher.hpp
│   ├── subscriber.hpp
│   ├── service.hpp
│   ├── client.hpp
│   ├── qos.hpp
│   ├── event.hpp
│   ├── wait_set.hpp
│   └── discovery.hpp
└── src/
```
需要注意，astra_rmw 应该定义统一接口，而不是把 DDS API 原封不动包装一遍。  
例如，统一的 Publisher 接口不应该暴露：
`DDS::DataWriter*`  
或者：
`eprosima::fastdds::dds::DataWriter*`  
这些只能存在于 DDS Backend 内部。