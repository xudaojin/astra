# 调试和诊断

## 1. 定位

Astra 命令行工具和系统诊断工具集合。
命令行工具、Topic 查询、Node 查询、诊断

## 2. 主要职责

| 工具              | 职责               |
|-----------------|------------------|
| astra_node      | 查询节点、节点信息        |
| astra_topic     | 查询 Topic、发布和订阅信息 |
| astra_service   | 查询服务、调用服务        |
| astra_component | 查询和管理组件          |
| astra_param     | 参数查询和设置          |
| astra_doctor    | 系统诊断             |
| astra_daemon    | 后台发现和缓存服务（如确有需要） |

例如

```shell
astra node list

astra node info /vehicle_node

astra topic list

astra topic info /vehicle/state

astra topic echo /vehicle/state

```

**工具应该通过 Astra 提供的公开 API 或管理接口访问运行时信息，不应直接依赖 DDS 厂商 API。**