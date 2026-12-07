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
// 发布端示例：一个继承 astra::Node 的节点，用 10 Hz 墙钟定时器发布 std_string。
//
// 用法：  ./astra_example_publisher [--domain-id N] [--count M]
//   --count M  发满 M 条后退出（默认一直发到 Ctrl+C），供脚本/测试使用。
//
// 与 ROS 2 教程的 MinimalPublisher 一一对应，只是名字前缀不同：
//   rclcpp::Node        -> astra::Node            rclcpp::init/spin -> astra::init/spin
//   RCLCPP_INFO(logger, "...") -> ALOGI << "..."（六档流式宏，写默认 logger；行里是进程名）
//   create_publisher<T>(topic, 10) 同名同参

#include <astra/rclcpp/rclcpp.hpp>

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

// IDL 生成的类型头：一个类型一个头，文件名是全限定名的 :: 换成 _ 后的结果。
#include "astra_demo_strings_StringData.hpp"
#include "astra/logging/logging.hpp"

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
} // namespace

class PublisherNode : public astra::Node
{
public:
    explicit PublisherNode(std::size_t limit = 0) : Node("publisher_node"), count_(0), limit_(limit)
    {
        // 队列长度 10
        publisher_ = this->create_publisher<astra::demo::strings::StringData>("chatter", 10);

        // 每 100 ms 发布一次（10 Hz）
        timer_ = this->create_wall_timer(std::chrono::milliseconds(100), std::bind(&PublisherNode::TimerCallback, this));

        ALOGI << "Publisher node started";
    }

private:
    void TimerCallback()
    {
        // IDL 生成的类型是公开成员结构体（docs/08 §3）：直接赋值，没有 set_data()。
        auto message = astra::demo::strings::StringData();
        message.data = "Hello, ASTRA! message #" + std::to_string(count_++);
        ALOGI << "Publishing: '" << message.data << "'";
        publisher_->publish(message);

        if (limit_ > 0 && count_ >= limit_)
        {
            // 定时器在回调返回后会被重新装备，先取消再关闭 context。
            timer_->cancel();
            astra::shutdown();
        }
    }

    astra::Publisher<astra::demo::strings::StringData>::SharedPtr publisher_;
    astra::Timer::SharedPtr timer_;
    std::size_t count_;
    std::size_t limit_;
};

int main(int argc, char** argv)
{
    const std::size_t limit = SampleLimit(argc, argv);
    astra::init(argc, argv);
    astra::spin(std::make_shared<PublisherNode>(limit));
    astra::shutdown();
    return 0;
}
