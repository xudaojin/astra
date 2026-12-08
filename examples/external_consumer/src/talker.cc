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
#include <thread>

// IDL 生成的头：命名空间路径 + snake_case 文件名
// （astra::demo::v1::SensorSample -> astra/demo/v1/sensor_sample.hpp）。
#include "astra/demo/v1/sensor_sample.hpp"

int main(int argc, char** argv)
{
    if (!astra::init(argc, argv))
    {
        std::fprintf(stderr, "talker: init failed: %s\n", astra::rclcpp::last_error_message().c_str());
        return 1;
    }
    auto node = astra::Node::make_shared("sensor_talker");
    auto publisher = node->create_publisher<astra::demo::v1::SensorSample>("/sensor/value", astra::QoS(10));

    // A volatile publisher that starts before discovery finishes loses the
    // samples sent in between, so wait for the reader to match.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (publisher->matched_subscriptions() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("talker: matched subscribers = %zu\n", publisher->matched_subscriptions());

    for (uint32_t index = 0; index < 10; ++index)
    {
        // IDL 生成的类型是公开成员结构体（docs/08 §3）：赋值即设置字段。
        astra::demo::v1::SensorSample sample;
        sample.value = 100.0 + static_cast<double>(index);
        sample.sensor_id = "lidar-0";
        sample.sequence_number = index;
        publisher->publish(sample);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::printf("talker: published 10 samples on /sensor/value\n");
    std::fflush(stdout);
    astra::shutdown();
    return 0;
}
