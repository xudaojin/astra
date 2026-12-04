# 一个用于自动驾驶软件系统的进程内、进程间通讯中间件

参考ros2 的设计实现和软件架构方案方案, 用户层采用protobuf 作为消息定义格式, 后端通讯采用DDS

## 1. 模块定位

| 模块                       | 定位             | 设计建议           |
|--------------------------|----------------|----------------|
| astra_rcutils            | C 基础工具层        | 保持独立           |
| astra_rcpputils          | C++ 基础工具层      | 保持独立           |
| astra_logging            | 日志基础设施         | 保持独立           |
| astra_clock              | 时间抽象           | 保持独立           |
| astra_idl                | 消息接口定义与代码生成    | 明确 Protobuf 定位 |
| astra_typesupport        | 类型支持与序列化       | 与 IDL 分离       |
| astra_rmw                | 通信中间件抽象        | 核心接口层          |
| astra_rmw_cyclonedds_cpp | Cyclone DDS 实现 | 独立插件           |
| astra_rmw_fastrtps_cpp   | Fast DDS 实现    | 独立插件           |
| astra_rcl                | C Runtime API  | 核心运行时          |
| astra_rclcpp             | C++ Client API | C++ 封装         |
| astra_parameters         | 参数系统           | Runtime 扩展     |
| astra_components         | 组件系统           | Runtime 扩展     |
| astra_tools              | 命令行和诊断工具       | 独立工具集          |

## 2. 各模块的依赖关系

| 模块                       | 允许依赖                             | 禁止依赖                 |
|--------------------------|----------------------------------|----------------------|
| astra_rcutils            | 标准 C/C++ 库                       | 所有 Astra 上层模块        |
| astra_rcpputils          | astra_rcutils                    | RCL、RMW、DDS Backend  |
| astra_logging            | astra_rcutils                    | RCL、RMW、DDS Backend  |
| astra_clock              | astra_rcutils                    | RCL、RMW、DDS Backend  |
| astra_idl                | Protobuf、代码生成工具                  | RCL、RMW、DDS Backend  |
| astra_typesupport        | astra_rcutils、Protobuf           | 具体 DDS Backend       |
| astra_rmw                | astra_rcutils、必要的类型支持抽象          | Cyclone DDS、Fast DDS |
| astra_rmw_cyclonedds_cpp | astra_rmw、Cyclone DDS            | astra_rclcpp         |
| astra_rmw_fastrtps_cpp   | astra_rmw、Fast DDS               | astra_rclcpp         |
| astra_rcl                | astra_rmw、基础设施模块                 | 具体 DDS API           |
| astra_rclcpp             | astra_rcl、astra_rcpputils、类型支持接口 | 具体 DDS API           |
| astra_parameters         | astra_rcl、基础设施模块                 | 具体 DDS API           |
| astra_components         | astra_rclcpp、astra_rcpputils     | 具体 DDS API           |
| astra_tools              | 公开客户端 API、管理接口                   | 具体 DDS API           |

需要补充一个设计细节：表格中的允许依赖是架构方向，不意味着所有模块必须直接链接。例如，astra_rclcpp 可以通过模板适配层使用
Protobuf 生成类型，但不一定需要直接依赖 astra_typesupport 的全部实现。

## 3. 开发优先级

### 第一阶段：基础设施

astra_rcutils、astra_rcpputils、astra_logging、astra_clock

建立基础类型、错误处理、日志和时间抽象。

### 第二阶段：消息系统

astra_idl、astra_typesupport

实现 Protobuf 消息定义、代码生成、类型注册和序列化。

### 第三阶段：通信抽象

astra_rmw、astra_rmw_cyclonedds_cpp

实现 Participant、Publisher、Subscriber、QoS 和数据收发。

### 第四阶段：客户端运行时

astra_rcl、astra_rclcpp

实现 Context、Node、发布订阅、Executor。

### 第五阶段：多 DDS 后端

astra_rmw_fastrtps_cpp

验证 Cyclone DDS 与 Fast DDS 之间的跨实现通信。

### 第六阶段：运行时扩展

astra_parameters、astra_components、astra_tools

## 4. 基本开发要求

- 代码风格使用google c++风格
- 头文件扩展名格式 hpp
- 源文件扩展名格式 cc
- 文件命名格式 snak_case

- 命名空间格式

```c++
astra::rcl
astra::rclcpp
astra::rmw
astra::logging
astra::clock
astra::typesupport
```