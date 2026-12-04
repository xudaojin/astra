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
// The parameter-event publisher over real DDS: nothing exists while events are
// disabled, and a matched subscriber sees the new / changed / deleted content
// (docs/design/astra_parameters.md §7.2).

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "astra/parameters/parameter_server.hpp"
#include "parameter_dds_support.hpp"
#include "parameter_events.pb.h"

namespace
{

    using astra::parameters::ParameterError;
    using astra::parameters::ParameterServer;
    using astra::parameters::ParameterType;
    using astra::parameters::ParameterUpdate;
    using astra::parameters::ParameterValue;
    using astra::parameters::v1::ChangedParameter;
    using astra::parameters::v1::DeletedParameter;
    using astra::parameters::v1::NewParameter;
    using astra::parameters::v1::ParameterEvent;
    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::SubscriptionOptions;

    constexpr std::uint32_t kDomain = 9;

    /// Two participants in one process: the server owns one, the listener the other,
    /// so every event really crosses the transport.
    class ParameterEventsTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite()
        {
            server_context_ = astra_parameters_test::MakeContext(kDomain);
            listener_context_ = astra_parameters_test::MakeContext(kDomain);
        }

        static void TearDownTestSuite()
        {
            if (listener_context_)
            {
                listener_context_->shutdown();
                listener_context_.reset();
            }
            if (server_context_)
            {
                server_context_->shutdown();
                server_context_.reset();
            }
        }

        static Context::SharedPtr server_context_;
        static Context::SharedPtr listener_context_;
    };

    Context::SharedPtr ParameterEventsTest::server_context_;
    Context::SharedPtr ParameterEventsTest::listener_context_;

    SubscriptionOptions DdsSubscription()
    {
        SubscriptionOptions options;
        options.use_intra_process = false;
        return options;
    }

    class EventCollector
    {
    public:
        void Add(const ParameterEvent& event)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            events_.push_back(event);
        }

        std::vector<ParameterEvent> Snapshot() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return events_;
        }

        void Clear()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            events_.clear();
        }

    private:
        mutable std::mutex mutex_;
        std::vector<ParameterEvent> events_;
    };

    const NewParameter* FindNew(const std::vector<ParameterEvent>& events, const std::string& name)
    {
        for (const ParameterEvent& event : events)
        {
            for (int index = 0; index < event.new_parameters_size(); ++index)
            {
                if (event.new_parameters(index).name() == name)
                {
                    return &event.new_parameters(index);
                }
            }
        }
        return nullptr;
    }

    const ChangedParameter* FindChanged(const std::vector<ParameterEvent>& events, const std::string& name)
    {
        for (const ParameterEvent& event : events)
        {
            for (int index = 0; index < event.changed_parameters_size(); ++index)
            {
                if (event.changed_parameters(index).name() == name)
                {
                    return &event.changed_parameters(index);
                }
            }
        }
        return nullptr;
    }

    const ParameterEvent* FindEventWithChangedCount(const std::vector<ParameterEvent>& events, int count)
    {
        for (const ParameterEvent& event : events)
        {
            if (event.changed_parameters_size() == count)
            {
                return &event;
            }
        }
        return nullptr;
    }

    const ParameterEvent* FindDeleted(const std::vector<ParameterEvent>& events, const std::string& name)
    {
        for (const ParameterEvent& event : events)
        {
            for (int index = 0; index < event.deleted_parameters_size(); ++index)
            {
                if (event.deleted_parameters(index).name() == name)
                {
                    return &event;
                }
            }
        }
        return nullptr;
    }

    struct Declared
    {
        std::string name;
        ParameterValue value;
    };

    ParameterValue ExpectedValue(const std::vector<Declared>& declared, const std::string& name)
    {
        for (const Declared& item : declared)
        {
            if (item.name == name)
            {
                return item.value;
            }
        }
        ADD_FAILURE() << "the event names an unexpected parameter: " << name;
        return ParameterValue();
    }

    void ExpectProtoValue(const astra::parameters::v1::ParameterValue& proto, const ParameterValue& expected)
    {
        switch (expected.type())
        {
        case ParameterType::kBool:
            EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_BOOL);
            ASSERT_EQ(proto.bool_values_size(), 1);
            EXPECT_EQ(proto.bool_values(0), expected.as_bool());
            return;
        case ParameterType::kInt64:
            EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_INT64);
            ASSERT_EQ(proto.int64_values_size(), 1);
            EXPECT_EQ(proto.int64_values(0), expected.as_int64());
            return;
        case ParameterType::kDouble:
            EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_DOUBLE);
            ASSERT_EQ(proto.double_values_size(), 1);
            EXPECT_DOUBLE_EQ(proto.double_values(0), expected.as_double());
            return;
        case ParameterType::kString:
            EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_STRING);
            ASSERT_EQ(proto.string_values_size(), 1);
            EXPECT_EQ(proto.string_values(0), expected.as_string());
            return;
        case ParameterType::kBoolArray:
            {
                EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_BOOL_ARRAY);
                const std::vector<bool> values = expected.as_bool_array();
                ASSERT_EQ(proto.bool_values_size(), static_cast<int>(values.size()));
                for (std::size_t index = 0; index < values.size(); ++index)
                {
                    EXPECT_EQ(proto.bool_values(static_cast<int>(index)), values[index]);
                }
                return;
            }
        case ParameterType::kInt64Array:
            {
                EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_INT64_ARRAY);
                const std::vector<std::int64_t> values = expected.as_int64_array();
                ASSERT_EQ(proto.int64_values_size(), static_cast<int>(values.size()));
                for (std::size_t index = 0; index < values.size(); ++index)
                {
                    EXPECT_EQ(proto.int64_values(static_cast<int>(index)), values[index]);
                }
                return;
            }
        case ParameterType::kDoubleArray:
            {
                EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_DOUBLE_ARRAY);
                const std::vector<double> values = expected.as_double_array();
                ASSERT_EQ(proto.double_values_size(), static_cast<int>(values.size()));
                for (std::size_t index = 0; index < values.size(); ++index)
                {
                    EXPECT_DOUBLE_EQ(proto.double_values(static_cast<int>(index)), values[index]);
                }
                return;
            }
        case ParameterType::kStringArray:
            {
                EXPECT_EQ(proto.type(), astra::parameters::v1::PARAMETER_TYPE_STRING_ARRAY);
                const std::vector<std::string> values = expected.as_string_array();
                ASSERT_EQ(proto.string_values_size(), static_cast<int>(values.size()));
                for (std::size_t index = 0; index < values.size(); ++index)
                {
                    EXPECT_EQ(proto.string_values(static_cast<int>(index)), values[index]);
                }
                return;
            }
        }
    }

    TEST_F(ParameterEventsTest, DisabledCreatesNoPublisherAndEmitsNothing)
    {
        auto server_node = Node::make_shared("disabled_server", "/parameters", server_context_);
        auto listener_node = Node::make_shared("disabled_listener", "/parameters", listener_context_);
        ParameterServer server(server_node);

        // The structural assertion: no publisher object exists before the opt-in.
        EXPECT_FALSE(server.has_event_publisher());
        EXPECT_EQ(server.matched_event_subscriptions(), 0U);

        EventCollector collector;
        auto subscription = listener_node->create_subscription<ParameterEvent>(
            "/parameter_events", QoS(100),
            [&collector](std::shared_ptr<const ParameterEvent> event) { collector.Add(*event); }, DdsSubscription());
        (void)subscription;
        SingleThreadedExecutor executor(listener_context_);
        executor.add_node(listener_node);

        server.declare_parameter<std::int64_t>("disabled_count", 1);
        EXPECT_TRUE(server.set_parameter("disabled_count", ParameterValue(std::int64_t{2})).successful);
        EXPECT_TRUE(server.undeclare_parameter("disabled_count"));
        EXPECT_FALSE(server.has_event_publisher());

        astra_parameters_test::SpinFor(executor, std::chrono::milliseconds(500));
        EXPECT_EQ(collector.Snapshot().size(), 0U) << "a server whose events were never enabled published something";

        // Positive control: the very same subscription receives an event once the
        // publisher exists, so the zero above measured the publisher, not the listener.
        server.enable_parameter_events();
        EXPECT_TRUE(server.has_event_publisher());
        ASSERT_TRUE(
            astra_parameters_test::SpinUntil(executor, [&server] { return server.matched_event_subscriptions() > 0; }))
            << "the event subscription never matched the publisher";
        server.declare_parameter<std::int64_t>("live_count", 1);
        EXPECT_TRUE(astra_parameters_test::SpinUntil(executor, [&collector] { return !collector.Snapshot().empty(); }));
    }

    TEST_F(ParameterEventsTest, EnabledPublishesNewChangedAndDeletedEntries)
    {
        auto server_node = Node::make_shared("event_server", "/parameters", server_context_);
        auto listener_node = Node::make_shared("event_listener", "/parameters", listener_context_);
        ParameterServer server(server_node);

        EventCollector collector;
        auto subscription = listener_node->create_subscription<ParameterEvent>(
            "/parameter_events", QoS(100),
            [&collector](std::shared_ptr<const ParameterEvent> event) { collector.Add(*event); }, DdsSubscription());
        (void)subscription;
        SingleThreadedExecutor executor(listener_context_);
        executor.add_node(listener_node);

        server.enable_parameter_events();
        ASSERT_TRUE(server.has_event_publisher());
        ASSERT_TRUE(
            astra_parameters_test::SpinUntil(executor, [&server] { return server.matched_event_subscriptions() > 0; }))
            << "the event subscription never matched the publisher";

        const std::vector<Declared> declared{
            {"flag", ParameterValue(true)},
            {"count", ParameterValue(std::int64_t{7})},
            {"speed", ParameterValue(3.5)},
            {"mode", ParameterValue(std::string("auto drive"))},
            {"flags", ParameterValue(std::vector<bool>{true, false})},
            {"counts", ParameterValue(std::vector<std::int64_t>{1, -2, 3})},
            {"speeds", ParameterValue(std::vector<double>{0.5, 1.5})},
            {"modes", ParameterValue(std::vector<std::string>{"a b", "c,d"})},
        };
        for (const Declared& item : declared)
        {
            server.declare_parameter(item.name, item.value);
        }

        ASSERT_TRUE(astra_parameters_test::SpinUntil(executor,
                                                     [&collector, &declared]
                                                     {
                                                         const std::vector<ParameterEvent> events =
                                                             collector.Snapshot();
                                                         for (const Declared& item : declared)
                                                         {
                                                             if (FindNew(events, item.name) == nullptr)
                                                             {
                                                                 return false;
                                                             }
                                                         }
                                                         return true;
                                                     }))
            << "some declaration events never arrived";

        const std::vector<ParameterEvent> declared_events = collector.Snapshot();
        for (const ParameterEvent& event : declared_events)
        {
            if (event.new_parameters_size() == 0)
            {
                continue;
            }
            EXPECT_EQ(event.changed_parameters_size(), 0);
            EXPECT_EQ(event.deleted_parameters_size(), 0);
            for (int index = 0; index < event.new_parameters_size(); ++index)
            {
                const NewParameter& entry = event.new_parameters(index);
                ExpectProtoValue(entry.value(), ExpectedValue(declared, entry.name()));
            }
        }

        // One batch, one event, all eight changed entries.
        collector.Clear();
        const std::vector<ParameterUpdate> updates{
            {"flag", ParameterValue(false)},
            {"count", ParameterValue(std::int64_t{8})},
            {"speed", ParameterValue(4.25)},
            {"mode", ParameterValue(std::string("manual mode"))},
            {"flags", ParameterValue(std::vector<bool>{false, true})},
            {"counts", ParameterValue(std::vector<std::int64_t>{4, 5})},
            {"speeds", ParameterValue(std::vector<double>{2.5})},
            {"modes", ParameterValue(std::vector<std::string>{"x y"})},
        };
        EXPECT_TRUE(server.set_parameters(updates).successful);
        ASSERT_TRUE(astra_parameters_test::SpinUntil(
            executor, [&collector] { return FindEventWithChangedCount(collector.Snapshot(), 8) != nullptr; }))
            << "the batch change event never arrived";

        const std::vector<ParameterEvent> changed_events = collector.Snapshot();
        const ParameterEvent* batch = FindEventWithChangedCount(changed_events, 8);
        ASSERT_NE(batch, nullptr);
        EXPECT_EQ(batch->new_parameters_size(), 0);
        EXPECT_EQ(batch->deleted_parameters_size(), 0);
        ASSERT_EQ(batch->changed_parameters_size(), static_cast<int>(updates.size()));
        for (int index = 0; index < batch->changed_parameters_size(); ++index)
        {
            const ChangedParameter& entry = batch->changed_parameters(index);
            EXPECT_EQ(entry.name(), updates[static_cast<std::size_t>(index)].name);
            ExpectProtoValue(entry.value(), updates[static_cast<std::size_t>(index)].value);
            EXPECT_NE(FindChanged(changed_events, entry.name()), nullptr);
        }

        // Removal is its own group.
        collector.Clear();
        EXPECT_TRUE(server.undeclare_parameter("mode"));
        ASSERT_TRUE(astra_parameters_test::SpinUntil(executor, [&collector]
                                                     { return FindDeleted(collector.Snapshot(), "mode") != nullptr; }))
            << "the deletion event never arrived";
        const std::vector<ParameterEvent> deleted_events = collector.Snapshot();
        const ParameterEvent* removal = FindDeleted(deleted_events, "mode");
        ASSERT_NE(removal, nullptr);
        EXPECT_EQ(removal->new_parameters_size(), 0);
        EXPECT_EQ(removal->changed_parameters_size(), 0);
        ASSERT_EQ(removal->deleted_parameters_size(), 1);
        EXPECT_EQ(removal->deleted_parameters(0).name(), "mode");

        // Enabling twice on the same topic is idempotent; another topic is refused.
        server.enable_parameter_events();
        EXPECT_THROW(server.enable_parameter_events("/other_parameter_events"), ParameterError);
    }

} // namespace
