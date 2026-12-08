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
#include <astra/rclcpp/rclcpp.hpp>

#include <chrono>
#include <cstdio>
#include <memory>

#include "astra/demo/v1/sensor_sample.hpp"

int main(int argc, char** argv)
{
    if (!astra::init(argc, argv))
    {
        std::fprintf(stderr, "listener: init failed: %s\n", astra::rclcpp::last_error_message().c_str());
        return 1;
    }
    auto node = astra::Node::make_shared("sensor_listener");

    int received = 0;
    double last_value = 0.0;
    auto subscription = node->create_subscription<astra::demo::v1::SensorSample>(
        "/sensor/value", astra::QoS(10),
        [&received, &last_value](std::shared_ptr<const astra::demo::v1::SensorSample> message)
        {
            ++received;
            last_value = message->value;
        });

    std::printf("listener: ready\n");
    std::fflush(stdout);

    astra::SingleThreadedExecutor executor(node->context());
    executor.add_node(node);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (received < 10 && std::chrono::steady_clock::now() < deadline)
    {
        executor.spin_once(std::chrono::milliseconds(50));
    }
    std::printf("listener: received %d samples, last value %.1f\n", received, last_value);
    std::fflush(stdout);
    astra::shutdown();
    return received == 10 ? 0 : 2;
}
