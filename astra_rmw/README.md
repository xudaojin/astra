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
需要注意，astra_rmw 应该定义统一接口，而不是把 DDS API 原封不动包装一遍。  
例如，统一的 Publisher 接口不应该暴露：
`DDS::DataWriter*`  
或者：
`eprosima::fastdds::dds::DataWriter*`  
这些只能存在于 DDS Backend 内部。

## 4. 当前实现（ABI v2，已冻结）

上面 §3 是模块设计初稿的提议；**实际交付的接口见 `docs/design/astra_rmw.md` §3**，
文件名与服务/client 的范围以那份文档为准。与 §3 初稿的差异：

| §3 初稿                                                        | 实际（v1）                                                                                                          | 原因                                                                                                                  |
|--------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------|
| `subscriber.hpp`                                             | `subscription.hpp`                                                                                              | 与 `rmw`/`rcl` 的既有术语一致；类型名 `Subscription`                                                                            |
| `backend_factory.hpp`                                        | `backend_registry.hpp`                                                                                          | 后端是**插件**：注册表 + dlopen + ABI 校验，而不只是一个工厂函数                                                                          |
| `service.hpp` / `client.hpp` / `event.hpp` / `discovery.hpp` | 未提供                                                                                                             | v1 只冻结 pub/sub；图查询由 `Participant` 的四个查询承担（`GetTopicNamesAndTypes`/`CountEndpoints`/`GetParticipants`/`GetEndpointInfo`，ABI 2），service/client 留给下一个 ABI 版本（`docs/02` §3 已预留 topic 命名） |
| `src/`                                                       | `src/` + `test/` + `include/astra/rmw/dds/wire_message.idl` + `testing/backend_contract.hpp`（在 include/ 之外，不安装） | 线协议信封的唯一副本，以及"所有后端都必须通过"的契约套件                                                                                       |

新增一个 DDS 后端**不需要修改本模块任何代码**：实现 `astra::rmw::Backend` 及其实体、导出三个插件符号、
在自己的测试目标里实例化 `astra::rmw::testing::BackendContractTest` 即可（`docs/design/astra_rmw.md` §6）。
