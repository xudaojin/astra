# 调试和诊断

> 已交付：`astra-topic`、`astra-node`（设计、契约与测试见 `docs/design/astra_tools.md`）。
> 下表中其余工具仍为规划项。
>
> 两个已交付的命令是 **Python**（`python/astra_tools/`），**建立在 `astra_rclpy` 之上**：
> Context、Node、图查询、类型注册表与编解码器都来自那个包，工具自己不绑定 C ABI；
> 入口是 `bin/` 下的两个 shim；`echo` 默认按安装的类型注册表（`docs/09-type-registry.md`）
> 解 XCDR1 并打印 YAML，`--raw` 才是字节。`astra-node` 读的心跳（`/astra/discovery_info`）
> 也是一个 IDL 类型，走同一条注册表 + codec 的路，工具里没有 protobuf 解析器。
> C++ 侧只保留共享库与测试夹具，作为参考实现。

## 1. 定位

Astra 命令行工具和系统诊断工具集合。
命令行工具、Topic 查询、Node 查询、诊断



## 2. 主要职责

### 1. 节点工具
- 获取 astra 节点列表
```shell
astra node list 
```

- 获取 astra 节点信息
```shell
astra node info <node>
```


### 2. 话题工具
- 获取话题列表
```shell
astra topic list
```

- 打印话题数据
```shell
astra topic echo <topic_name>
```

- 打印话题平均频率
```shell
astra topic hz <topic_name1> <topic_name2>...
```

- 打印话题类型
```shell
astra topic type <topic_name>
```

- 打印话题信息
```shell
astra topic info <topic_name>
```

### 3. 参数相关
- 参数查询和设置
```shell
astra param
```

### 4. 系统诊断
```shell
astra doctor
```

### 5. 组件
- 组件查询和管理
```shell
astra component
```

### 6. 服务查询和调用
```shell
astra service
```


**工具应该通过 Astra 提供的公开 API 或管理接口访问运行时信息，不应直接依赖 DDS 厂商 API。**