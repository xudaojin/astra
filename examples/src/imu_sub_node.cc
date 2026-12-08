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
// 订阅端示例：接收 IMU 消息流并打印。
//
// 与 imu_pub_node.cc 配成一对，类型的跨包结构见那边的说明。这一侧演示三件事：
//   1. 收到的 header.stamp 是发布端的墙钟时间，可以直接用来算延迟；
//   2. 协方差是定长数组 double[9]，取值不会越界；
//   3. --count 收到 N 条就退出，脚本与测试可以用它做"跑到为止"。
//
// 用法：  ./astra_example_imu_subscriber [--domain-id N] [--count M]

#include <astra/clock/system_clock.hpp>
#include <astra/logging/alog.hpp>
#include <astra/rclcpp/rclcpp.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>

#include "sensor_msgs/msg/imu.hpp"

namespace
{
    /// 0 表示不限制（一直收到 Ctrl+C）。
    std::size_t MessageLimit(int argc, char** argv)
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

    /// 收到一帧的时刻（纳秒），用来算"从发布到接收"的延迟。
    int64_t NowNanoseconds()
    {
        return astra::clock::SystemClock().now().nanoseconds();
    }
} // namespace

class ImuSubscriberNode : public astra::Node
{
public:
    explicit ImuSubscriberNode(std::size_t limit) : Node("imu_subscriber_node"), received_(0), limit_(limit)
    {
        subscription_ = this->create_subscription<sensor_msgs::msg::Imu>(
            "imu/data_raw", 10, std::bind(&ImuSubscriberNode::TopicCallback, this, std::placeholders::_1));
        ALOGI << "IMU subscriber started: topic='imu/data_raw'";
    }

private:
    void TopicCallback(const std::shared_ptr<const sensor_msgs::msg::Imu>& message)
    {
        ++received_;

        // 发布端写的是 sec + nanosec，这里还原成纳秒便于作差。
        const int64_t stamp_nanoseconds =
            static_cast<int64_t>(message->header.stamp.sec) * 1000000000LL + message->header.stamp.nanosec;
        const double age_ms = static_cast<double>(NowNanoseconds() - stamp_nanoseconds) / 1e6;

        // 每 100 帧打一行，字段直接读公开成员（docs/08 §3）。
        if ((received_ % 100U) == 1U)
        {
            ALOGI << "frame " << received_ << ": frame_id='" << message->header.frame_id << "' age=" << age_ms
                  << "ms quat=(" << message->orientation.x << ", " << message->orientation.y << ", "
                  << message->orientation.z << ", " << message->orientation.w << ")"
                  << " gyro_x=" << message->angular_velocity.x << " accel_z=" << message->linear_acceleration.z
                  << " var_orientation=" << message->orientation_covariance[0];
        }

        if (limit_ > 0 && received_ >= limit_)
        {
            ALOGI << "received " << received_ << " IMU frames, stopping";
            astra::shutdown();
        }
    }

    astra::Subscription<sensor_msgs::msg::Imu>::SharedPtr subscription_;
    std::size_t received_;
    std::size_t limit_;
};

int main(int argc, char** argv)
{
    const std::size_t limit = MessageLimit(argc, argv);
    astra::init(argc, argv);
    astra::spin(std::make_shared<ImuSubscriberNode>(limit));
    astra::shutdown();
    return 0;
}
