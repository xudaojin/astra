# C++ 客户端API 

## 1. 定位
面向 C++ 开发者的高级客户端 API。
面向 C++ 开发者的高级 API
这是开发者实际使用 Astra 时最常接触的模块。

## 2. 主要职责
- C++ RAII 生命周期管理。
- Node 类。
- Publisher 模板类。
- Subscription 模板类。
- Service 和 Client。
- QoS API。
- Timer。
- Callback。
- Executor。
- MultiThreadedExecutor。
- CallbackGroup。
- WaitSet C++ 封装。
- C++ 类型安全消息接口。

例如
```c++
#include <astra/rclcpp/rclcpp.hpp>
#include "vehicle_state.pb.h"

int main(int argc, char** argv)
{
    astra::init(argc, argv);

    auto node = astra::Node::make_shared("vehicle_node");

    auto publisher =
        node->create_publisher<astra::msg::VehicleState>(
            "/vehicle/state",
            astra::QoS(10));

    astra::msg::VehicleState message;
    message.set_speed(30.0);

    publisher->publish(message);

    astra::shutdown();
    return 0;
}
```

上面是 API 设计示意，具体接口可以后续确定。

重要原则：astra_rclcpp 不应该直接调用 DDS API。