# 客户端运行时

## 1. 定位
Astra Client Library 的底层 C API 和运行时核心。
中间件客户端运行时，管理 Context、Node、Publisher、Subscriber 等, 它相当于整个 Astra 的运行时管理中心。

## 2. 主要职责

| 功能               | 具体内容        |
|------------------|-------------|
| Context          | 中间件上下文管理    |
| Node             | 节点创建和销毁     |
| Publisher        | 发布者生命周期管理   |
| Subscriber       | 订阅者生命周期管理   |
| Service          | 服务端管理       |
| Client           | 客户端管理       |
| Timer            | 定时器管理       |
| Executor Support | 执行器底层支持     |
| WaitSet          | 等待和事件通知     |
| QoS              | 对外统一 QoS 接口 |
| RMW Binding      | 调用 RMW 抽象接口 |
| Error Handling   | 运行时错误管理     |

## 3. 建议定义的核心对象

```text
astra_rcl/
├── include/astra/rcl/
│   ├── context.h
│   ├── node.h
│   ├── publisher.h
│   ├── subscription.h
│   ├── service.h
│   ├── client.h
│   ├── timer.h
│   ├── guard_condition.h
│   ├── wait.h
│   └── types.h
└── src/
```

这里建议参考 ROS 2 的设计：astra_rcl 采用 C API 作为稳定运行时接口。

这样未来即使要增加 Python、Rust 或其他语言绑定，也不需要直接绑定 C++ 模板接口。