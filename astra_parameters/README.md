# 参数管理

## 1. 定位
节点参数管理系统。
参数声明、读取、更新、事件通知


## 2. 职责

| 功能    | 具体内容                               |
|-------|------------------------------------|
| 参数声明  | Declare Parameter                  |
| 参数读取  | Get Parameter                      |
| 参数设置  | Set Parameter                      |
| 参数更新  | Parameter Update                   |
| 参数类型  | Bool、Integer、Double、String、Array 等 |
| 参数约束  | 范围、只读、类型约束                         |
| 参数事件  | Parameter Event                    |
| 参数回调  | On Set Parameter Callback          |
| 参数持久化 | YAML 等配置文件                         |

建议支持：
```c++
node->declare_parameter<double>("max_speed", 30.0);

double max_speed =
    node->get_parameter<double>("max_speed");
```

需要考虑参数服务和参数事件如何与 astra_rcl 集成。

参数模块不应成为 astra_rcl 创建普通节点的硬依赖。