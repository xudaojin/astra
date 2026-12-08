/******************************************************************************
 * Copyright 2026 The Waytous Authors. All Rights Reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @author  xudaojin
 * @email   xudaojin@waytous.com
 * @date    2026-11-05
 *****************************************************************************/
// astra_rclcpp/README.md §4 的示例，逐字编译（CTest: examples.readme_snippet）。
// 改这里必须同步改 README 的同一段，反之亦然。

#include <astra/rclcpp/rclcpp.hpp>

#include <chrono>
#include <functional>
#include <memory>

#include "astra/msg/vehicle_state.hpp"

class VehicleNode : public astra::Node
{
public:
    VehicleNode() : Node("vehicle_node")
    {
        publisher_ = this->create_publisher<astra::msg::VehicleState>("/vehicle/state", astra::QoS(10));
        subscription_ = this->create_subscription<astra::msg::VehicleState>(
            "/vehicle/state", astra::QoS(10), std::bind(&VehicleNode::OnState, this, std::placeholders::_1));
    }

    /// publish(const T&) 在需要直投时复制一次；要零拷贝就传 shared_ptr（见 README §5）。
    void PublishOnce(double speed)
    {
        // IDL 生成的类型是公开成员结构体（docs/08 §3）：赋值即设置字段。
        astra::msg::VehicleState message;
        message.speed = speed;
        publisher_->publish(message);
    }

private:
    void OnState(std::shared_ptr<const astra::msg::VehicleState> message)
    {
        // 进程内直投时这就是发布者的那个对象（只读、共享）；走通路时是反序列化出来的副本。
        ALOGI << "speed=" << message->speed;
    }

    astra::Publisher<astra::msg::VehicleState>::SharedPtr publisher_;
    astra::Subscription<astra::msg::VehicleState>::SharedPtr subscription_;
};

int main(int argc, char** argv)
{
    astra::init(argc, argv);
    auto node = std::make_shared<VehicleNode>();
    node->PublishOnce(30.0);
    // 真程序里用 astra::spin(node) 一直转；这里只跑一轮事件循环，便于阅读与自动测试。
    astra::spin_once(node, std::chrono::milliseconds(500));
    astra::shutdown();
    return 0;
}
