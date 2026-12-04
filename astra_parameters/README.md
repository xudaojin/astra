# astra_parameters：节点参数系统

> 设计文档：`docs/design/astra_parameters.md`（8 节：API 契约、线程安全、内部结构、失败与边界、
> YAML 子集、扩展点、测试策略、验收命令）。本文只讲怎么用。

## 1. 定位

给一个 `astra::rclcpp::Node` 提供类型安全的参数声明 / 读取 / 设置 / 校验 / 变更通知 / 文件加载。

**组合，不是继承**：`ParameterServer` 持有一个 `Node::SharedPtr`，`Node` 完全不认识本模块。
本模块也**不是** `astra_rcl` / `astra_rclcpp` 创建普通节点的依赖：不构造 `ParameterServer`
的节点照常收发（`test_parameter_optional.cc` 用真实 DDS 断言了这一点）。

**不做**：参数服务（远程 get/set）、全量 YAML、参数文件写回、跨进程参数一致性。

## 2. 四行 API

```cpp
#include <astra/parameters/parameter_server.hpp>
#include <astra/rclcpp/rclcpp.hpp>

auto node = astra::rclcpp::Node::make_shared("vehicle_node");
astra::parameters::ParameterServer parameters(node);

astra::parameters::ParameterDescriptor descriptor;
descriptor.type = astra::parameters::ParameterType::kDouble;
descriptor.has_range = true;
descriptor.double_min = 0.0;
descriptor.double_max = 120.0;
descriptor.description = "maximum speed in m/s";

parameters.declare_parameter("max_speed", 30.0, descriptor);   // 返回 30.0
const double max_speed = parameters.get_parameter<double>("max_speed");
const auto result = parameters.set_parameter(
    "max_speed", astra::parameters::ParameterValue(42.0));      // {true, ""}
```

没有 node 也能用（事件除外），纯逻辑代码与单测因此不需要 DDS：

```cpp
astra::parameters::ParameterServer parameters;   // node == nullptr
parameters.declare_parameter<std::int64_t>("count", 1);
```

## 3. 回调与原子性

```cpp
parameters.add_on_set_parameters_callback(
    [](const std::vector<astra::parameters::ParameterValue>& values) {
      for (const auto& value : values) {
        if (value.type() == astra::parameters::ParameterType::kDouble &&
            value.as_double() > 120.0) {
          return astra::parameters::SetResult{false, "speed above 120 m/s"};
        }
      }
      return astra::parameters::SetResult{true, std::string()};
    });
```

- 回调收到的是本批**将要改变**的值，按请求顺序；值没变就不调用回调。
- 任一回调否决（或抛异常）⇒ **整批一个值也不改**；`set_parameter` 等价于单元素批量。
- 回调内可以 `get_parameter` / `describe_parameters`；不要再调用 `set/declare/undeclare`（会自锁）。
- 只读、越界、类型不符、未声明都返回 `SetResult{false, reason}`，不抛异常。

## 4. 参数事件（默认关闭）

```cpp
parameters.enable_parameter_events();   // 默认 topic "/parameter_events"
```

只有这一句会创建 publisher；之前之后所有 declare/set/undeclare 都只改内存。
事件消息是 `astra.parameters.v1.ParameterEvent`，含 `new_parameters` / `changed_parameters` /
`deleted_parameters` 三组，用真实 `astra::rclcpp` publisher 发布（reliable、volatile、keep-last 100）。
volatile 意味着晚加入的订阅者收不到历史事件。

## 5. 配置文件（严格 YAML 子集）

```yaml
# parameters.yaml —— 只支持顶层 key: value + 标量 + 注释 + 空行
max_speed: 42.5
enabled: true
retries: 3
mode: auto drive
```

```cpp
std::string error;
if (!parameters.load_from_file("parameters.yaml", &error)) {
  // error 形如 "parameters.yaml:3: ..." 或 "parameters.yaml: parameters are not declared: x"
}
```

- 类型自动识别：`true/false` → bool，`[+-]?[0-9]+` → int64，小数/科学计数 → double，其余 → string；
  **无隐式转换**（`30` 是 int64，`30.0` 才是 double，`"30"` 是 string）。
- 只更新**已声明**参数；未声明的名字一次性全部列出，整文件不应用。
- 支持：空行、整行/行尾注释、单/双引号字符串（含 `\\` `"` `\n` `\t` `\r`）、CRLF、BOM、空文件。
- 不支持（都是带行号的错误，不静默忽略）：嵌套、列表、流式集合 `[] {}`、锚点/别名、标签、
  块标量 `| >`、多文档 `---`、重复 key、引号 key、内联映射。
- 整个文件是一个原子批：任何一条失败，一个参数也不改。

## 6. 目录结构

```text
astra_parameters/
├── CMakeLists.txt
├── include/astra/parameters/   4 个公开头（value / descriptor / server / errors）
├── proto/parameter_events.proto   事件消息 astra.parameters.v1
├── src/                        值实现、server、YAML 子集解析器（私有头）
└── test/                       7 个 gtest 可执行文件 + 模块私有测试消息
```

## 7. 构建与测试

```bash
cmake -S . -B build-params -G Ninja -DASTRA_BUILD_EXAMPLES=OFF \
  -DASTRA_ONLY="astra_rcutils;astra_rcpputils;astra_logging;astra_clock;astra_idl;astra_typesupport;astra_rmw;astra_rmw_cyclonedds_cpp;astra_rcl;astra_rclcpp;astra_parameters"
cmake --build build-params -j 8
cd build-params && ctest -R '^astra_parameters\.' --output-on-failure
```

验收记录（零警告、77/77 全模块测试、ASAN+UBSAN 全绿、安装包可用）见设计文档 §8。
