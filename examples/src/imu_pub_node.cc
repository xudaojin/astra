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
 * @date    2026-12-08
 *****************************************************************************/
// 发布端示例：一个真实的 IMU 消息流。
//
// 类型是 sensor_msgs::msg::Imu（astra_common_interfaces，见
// docs/design/astra_common_interfaces.md）。它是本树第一个**跨三个包**的示例：
// sensor_msgs::msg::Imu 里嵌 std_msgs::msg::Header，Header 里再嵌
// builtin_interfaces::msg::Time，角度/加速度用 geometry_msgs::msg::{Quaternion,Vector3}。
//
// 用法：  ./astra_example_imu_publisher [--domain-id N] [--count M] [--rate-hz N]
//   --count M     发满 M 条后退出（默认一直发到 Ctrl+C），供脚本/测试使用
//   --rate-hz N   发布频率，默认 100（IMU 的常见频率）
//
// 与 ROS 2 教程的 IMU 示例一一对应，只是名字前缀不同：
//   rclcpp::Node                  -> astra::Node
//   std_msgs::msg::Header.stamp   -> astra::clock::SystemClock 的 now()
//   create_publisher<T>(topic, 10) 同名同参

#include <astra/clock/system_clock.hpp>
#include <astra/logging/alog.hpp>
#include <astra/rclcpp/rclcpp.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>

// 一个类型一个头：命名空间路径 + rosidl 的 snake_case 文件名（docs/08-type-model.md §3.2）。
#include "builtin_interfaces/msg/time.hpp"
#include "sensor_msgs/msg/imu.hpp"

namespace
{
    /// 0 表示不限制（一直发到 Ctrl+C）。
    std::size_t SampleLimit(int argc, char** argv)
    {
        for (int index = 1; index + 1 < argc; ++index)
        {
            if (std::strcmp(argv[index], "--count") == 0)
            {
                const long long value = std::strtoll(argv[index + 1], nullptr, 10);
                return (value > 0) ? static_cast<std::size_t>(value) : 0;
            }
        }
        return 0;
    }

    /// 默认 100 Hz，与真实的 IMU 一致。
    double RateHz(int argc, char** argv)
    {
        for (int index = 1; index + 1 < argc; ++index)
        {
            if (std::strcmp(argv[index], "--rate-hz") == 0)
            {
                const double value = std::strtod(argv[index + 1], nullptr);
                if (value > 0.0)
                {
                    return value;
                }
            }
        }
        return 100.0;
    }

    /// 墙钟时间写进 builtin_interfaces::msg::Time（sec + nanosec，见 docs/08 §5）。
    void StampNow(builtin_interfaces::msg::Time& stamp)
    {
        const astra::clock::SystemClock clock;
        const int64_t nanoseconds = clock.now().nanoseconds();
        stamp.sec = static_cast<int32_t>(nanoseconds / 1000000000LL);
        stamp.nanosec = static_cast<uint32_t>(nanoseconds % 1000000000LL);
    }
} // namespace

class ImuPublisherNode : public astra::Node
{
public:
    ImuPublisherNode(double rate_hz, std::size_t limit)
        : Node("imu_publisher_node"), rate_hz_(rate_hz), count_(0), limit_(limit), started_(astra::clock::SystemClock().now())
    {
        publisher_ = this->create_publisher<sensor_msgs::msg::Imu>("imu/data_raw", 10);

        const auto period = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::duration<double>(1.0 / rate_hz_));
        timer_ = this->create_wall_timer(period, std::bind(&ImuPublisherNode::TimerCallback, this));

        ALOGI << "IMU publisher started: topic='imu/data_raw' rate_hz=" << rate_hz_;
    }

private:
    void TimerCallback()
    {
        // 公开成员结构体：成员就是字段本身（docs/08 §3）。
        sensor_msgs::msg::Imu message{};
        message.header.frame_id = "imu_link";
        StampNow(message.header.stamp);

        // 绕 x 轴以 0.5 rad/s 匀速转动，重力 9.81 m/s^2 落在 z 轴。
        const double elapsed = astra::clock::SystemClock().now().seconds() - started_.seconds();
        const double angle = 0.5 * elapsed;
        message.orientation.x = std::sin(angle * 0.5);
        message.orientation.y = 0.0;
        message.orientation.z = 0.0;
        message.orientation.w = std::cos(angle * 0.5);

        message.angular_velocity.x = 0.5;
        message.angular_velocity.y = 0.0;
        message.angular_velocity.z = 0.0;

        message.linear_acceleration.x = 0.0;
        message.linear_acceleration.y = 0.0;
        message.linear_acceleration.z = 9.81;

        // 协方差是定长数组 double[9]：全部置零表示"未知"，这是 ROS 2 的约定。
        // 这里显式只把对角线第一项标成已知，演示数组可以被逐个元素写。
        message.orientation_covariance[0] = 0.01;
        message.angular_velocity_covariance[0] = 0.0004;
        message.linear_acceleration_covariance[0] = 0.04;

        publisher_->publish(message);
        ++count_;

        // 每 100 帧打一行，避免 100 Hz 把终端刷满。
        if ((count_ % 100U) == 0U)
        {
            ALOGI << "published " << count_ << " IMU frames, angle=" << angle << " rad";
        }

        if (limit_ > 0 && count_ >= limit_)
        {
            timer_->cancel();
            astra::shutdown();
        }
    }

    astra::Publisher<sensor_msgs::msg::Imu>::SharedPtr publisher_;
    astra::Timer::SharedPtr timer_;
    double rate_hz_;
    std::size_t count_;
    std::size_t limit_;
    astra::clock::Time started_;
};

int main(int argc, char** argv)
{
    const std::size_t limit = SampleLimit(argc, argv);
    const double rate_hz = RateHz(argc, argv);
    astra::init(argc, argv);
    astra::spin(std::make_shared<ImuPublisherNode>(rate_hz, limit));
    astra::shutdown();
    return 0;
}
