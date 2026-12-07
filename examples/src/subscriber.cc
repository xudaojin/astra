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
// 订阅端示例：一个继承 astra::Node 的节点，订阅 chatter 并打印收到的字符串。
//
// 用法：  ./astra_example_subscriber [--domain-id N] [--count M]
//   --count M  收到 M 条后退出（默认一直收到 Ctrl+C），供脚本/测试使用。
//
// 与 ROS 2 教程的 MinimalSubscriber 一一对应，只是名字前缀不同：
//   rclcpp::Node -> astra::Node
//   RCLCPP_INFO(logger, "...") -> ALOGI << "..."（六档流式宏，写默认 logger；行里是进程名）
//   std_msgs::msg::String::ConstSharedPtr -> std::shared_ptr<const astra::demo::strings::StringData>

#include <astra/rclcpp/rclcpp.hpp>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include "astra/logging/alog.hpp"
#include "astra_demo_strings_StringData.hpp"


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
} // namespace

class SubscriberNode : public astra::Node
{
public:
    explicit SubscriberNode(std::size_t limit = 0) : Node("subscriber_node"), received_(0), limit_(limit)
    {
        // 队列长度 10
        subscription_ = this->create_subscription<astra::demo::strings::StringData>(
            "chatter", 10, std::bind(&SubscriberNode::TopicCallback, this, std::placeholders::_1));
        ALOGI << "Subscriber node started";
    }

private:
    void TopicCallback(const std::shared_ptr<const astra::demo::strings::StringData>& message)
    {
        // 公开成员结构体：成员就是字段本身，没有 data() 访问器。
        ALOGI << "Received: '" << message->data << "'";
        ++received_;
        if (limit_ > 0 && received_ >= limit_)
        {
            astra::shutdown();
        }
    }

    astra::Subscription<astra::demo::strings::StringData>::SharedPtr subscription_;
    std::size_t received_;
    std::size_t limit_;
};

int main(int argc, char** argv)
{
    const std::size_t limit = MessageLimit(argc, argv);
    astra::init(argc, argv);
    astra::spin(std::make_shared<SubscriberNode>(limit));
    astra::shutdown();
    return 0;
}
