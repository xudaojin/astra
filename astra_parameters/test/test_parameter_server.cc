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
// The parameter store without a node: declaration, typed reads, validation,
// atomic batches and removal (docs/design/astra_parameters.md §7.1). The event
// publisher is covered by test_parameter_events.cc.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "astra/parameters/parameter_server.hpp"

namespace
{

    using astra::parameters::ParameterAlreadyDeclaredError;
    using astra::parameters::ParameterDescriptor;
    using astra::parameters::ParameterError;
    using astra::parameters::ParameterNotDeclaredError;
    using astra::parameters::ParameterServer;
    using astra::parameters::ParameterType;
    using astra::parameters::ParameterTypeError;
    using astra::parameters::ParameterUpdate;
    using astra::parameters::ParameterValue;
    using astra::parameters::SetResult;

    /// A server declared in a fresh scope per case: no node, no DDS, no timing.
    TEST(ParameterServer, DeclareReturnsTheDefaultAndStoresEveryType)
    {
        ParameterServer server;

        EXPECT_TRUE(server.declare_parameter("flag", true));
        EXPECT_EQ(server.declare_parameter<std::int64_t>("count", 7), 7);
        EXPECT_DOUBLE_EQ(server.declare_parameter("speed", 30.5), 30.5);
        EXPECT_EQ(server.declare_parameter<std::string>("mode", std::string("auto drive")), "auto drive");
        EXPECT_EQ(server.declare_parameter<std::string>("literal", "a b"), "a b");

        const std::vector<bool> switches{true, false};
        EXPECT_EQ(server.declare_parameter("switches", switches), switches);

        const std::vector<std::int64_t> gears{1, 2, 3};
        EXPECT_EQ(server.declare_parameter("gears", gears), gears);
        const std::vector<double> rates{0.5, 1.5};
        EXPECT_EQ(server.declare_parameter("rates", rates), rates);
        const std::vector<std::string> names{"a b", "c,d"};
        EXPECT_EQ(server.declare_parameter("names", names), names);

        EXPECT_TRUE(server.get_parameter<bool>("flag"));
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 7);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 30.5);
        EXPECT_EQ(server.get_parameter<std::string>("mode"), "auto drive");
        EXPECT_EQ(server.get_parameter<std::vector<std::int64_t>>("gears"), gears);
        EXPECT_EQ(server.get_parameter<std::vector<std::string>>("names"), names);

        EXPECT_EQ(server.get_parameter_value("speed"), ParameterValue(30.5));
        EXPECT_EQ(server.get_parameter_value("mode"), ParameterValue(std::string("auto drive")));
    }

    TEST(ParameterServer, DuplicateDeclarationThrowsWithTheName)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 7);
        try
        {
            server.declare_parameter<std::int64_t>("count", 8);
            FAIL() << "a second declaration must be rejected";
        }
        catch (const ParameterAlreadyDeclaredError& failure)
        {
            EXPECT_NE(std::string(failure.what()).find("count"), std::string::npos);
            EXPECT_EQ(failure.parameter_name(), "count");
        }
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 7);
    }

    TEST(ParameterServer, EmptyNameIsRejected)
    {
        ParameterServer server;
        EXPECT_THROW((server.declare_parameter<std::int64_t>("", 1)), ParameterError);
    }

    TEST(ParameterServer, DescriptorIsStoredAndDescribed)
    {
        ParameterServer server;
        ParameterDescriptor descriptor;
        descriptor.name = "ignored-by-the-server";
        descriptor.type = ParameterType::kDouble;
        descriptor.read_only = true;
        descriptor.has_range = true;
        descriptor.double_min = 0.0;
        descriptor.double_max = 100.0;
        descriptor.description = "maximum speed in m/s";

        EXPECT_DOUBLE_EQ(server.declare_parameter("max_speed", 30.0, descriptor), 30.0);

        const std::vector<ParameterDescriptor> all = server.describe_parameters();
        ASSERT_EQ(all.size(), 1U);
        EXPECT_EQ(all.front().name, "max_speed");
        EXPECT_EQ(all.front().type, ParameterType::kDouble);
        EXPECT_TRUE(all.front().read_only);
        EXPECT_TRUE(all.front().has_range);
        EXPECT_DOUBLE_EQ(all.front().double_min, 0.0);
        EXPECT_DOUBLE_EQ(all.front().double_max, 100.0);
        EXPECT_EQ(all.front().description, "maximum speed in m/s");
    }

    TEST(ParameterServer, DescriptorTypeMismatchIsRejected)
    {
        ParameterServer server;
        ParameterDescriptor descriptor;
        descriptor.type = ParameterType::kInt64;
        try
        {
            server.declare_parameter("speed", 1.0, descriptor);
            FAIL() << "a descriptor typed int64 must reject a double default";
        }
        catch (const ParameterTypeError& failure)
        {
            EXPECT_NE(std::string(failure.what()).find("speed"), std::string::npos);
            EXPECT_NE(std::string(failure.what()).find("int64"), std::string::npos);
            EXPECT_NE(std::string(failure.what()).find("double"), std::string::npos);
        }
        // The rejected declaration stored nothing.
        EXPECT_THROW((void)server.get_parameter<double>("speed"), ParameterNotDeclaredError);
    }

    TEST(ParameterServer, RangeRequiresANumericTypeAndOrderedBounds)
    {
        ParameterServer server;

        ParameterDescriptor text;
        text.type = ParameterType::kString;
        text.has_range = true;
        EXPECT_THROW((server.declare_parameter("text", std::string("x"), text)), ParameterError);

        ParameterDescriptor inverted;
        inverted.type = ParameterType::kInt64;
        inverted.has_range = true;
        inverted.integer_min = 10;
        inverted.integer_max = 0;
        EXPECT_THROW((server.declare_parameter<std::int64_t>("count", 5, inverted)), ParameterError);
    }

    TEST(ParameterServer, DefaultOutsideTheRangeIsRejected)
    {
        ParameterServer server;
        ParameterDescriptor descriptor;
        descriptor.type = ParameterType::kInt64;
        descriptor.has_range = true;
        descriptor.integer_min = 0;
        descriptor.integer_max = 10;
        try
        {
            server.declare_parameter<std::int64_t>("count", 11, descriptor);
            FAIL() << "an out-of-range default must be rejected";
        }
        catch (const ParameterError& failure)
        {
            EXPECT_NE(std::string(failure.what()).find("outside the declared range"), std::string::npos);
        }
        EXPECT_THROW((server.get_parameter<std::int64_t>("count")), ParameterNotDeclaredError);
    }

    TEST(ParameterServer, GetOfAMissingParameterThrowsWithTheName)
    {
        ParameterServer server;
        try
        {
            (void)server.get_parameter<std::int64_t>("missing");
            FAIL() << "get_parameter must reject an undeclared name";
        }
        catch (const ParameterNotDeclaredError& failure)
        {
            EXPECT_NE(std::string(failure.what()).find("missing"), std::string::npos);
            EXPECT_EQ(failure.parameter_name(), "missing");
        }
        EXPECT_THROW((void)server.get_parameter_value("missing"), ParameterNotDeclaredError);
    }

    TEST(ParameterServer, GetWithTheWrongTypeThrowsWithBothTypesAndTheName)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 7);
        try
        {
            (void)server.get_parameter<double>("count");
            FAIL() << "get_parameter<double> must reject an int64 parameter";
        }
        catch (const ParameterTypeError& failure)
        {
            const std::string message = failure.what();
            EXPECT_NE(message.find("count"), std::string::npos);
            EXPECT_NE(message.find("int64"), std::string::npos);
            EXPECT_NE(message.find("double"), std::string::npos);
        }
    }

    TEST(ParameterServer, SetStoresAndReturnsSuccess)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);
        const SetResult result = server.set_parameter("count", ParameterValue(std::int64_t{9}));
        EXPECT_TRUE(result.successful);
        EXPECT_TRUE(result.reason.empty());
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 9);
    }

    TEST(ParameterServer, SetRejectionsLeaveTheValueAlone)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);

        const SetResult missing = server.set_parameter("missing", ParameterValue(std::int64_t{1}));
        EXPECT_FALSE(missing.successful);
        EXPECT_NE(missing.reason.find("not declared"), std::string::npos);
        EXPECT_NE(missing.reason.find("missing"), std::string::npos);

        const SetResult type = server.set_parameter("count", ParameterValue(2.5));
        EXPECT_FALSE(type.successful);
        EXPECT_NE(type.reason.find("int64"), std::string::npos);
        EXPECT_NE(type.reason.find("double"), std::string::npos);

        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 1);
    }

    TEST(ParameterServer, ReadOnlyParameterRejectsEverySet)
    {
        ParameterServer server;
        ParameterDescriptor descriptor;
        descriptor.type = ParameterType::kDouble;
        descriptor.read_only = true;
        server.declare_parameter("speed", 10.0, descriptor);

        const SetResult result = server.set_parameter("speed", ParameterValue(11.0));
        EXPECT_FALSE(result.successful);
        EXPECT_NE(result.reason.find("read-only"), std::string::npos);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 10.0);
    }

    TEST(ParameterServer, RangeViolationRejectsScalarsAndArrayElements)
    {
        ParameterServer server;

        ParameterDescriptor scalar;
        scalar.type = ParameterType::kInt64;
        scalar.has_range = true;
        scalar.integer_min = 0;
        scalar.integer_max = 10;
        server.declare_parameter<std::int64_t>("count", 5, scalar);

        const SetResult too_large = server.set_parameter("count", ParameterValue(std::int64_t{11}));
        EXPECT_FALSE(too_large.successful);
        EXPECT_NE(too_large.reason.find("11"), std::string::npos);
        EXPECT_NE(too_large.reason.find("[0, 10]"), std::string::npos);
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 5);

        ParameterDescriptor array;
        array.type = ParameterType::kInt64Array;
        array.has_range = true;
        array.integer_min = 0;
        array.integer_max = 10;
        server.declare_parameter("gears", std::vector<std::int64_t>{1, 2}, array);

        const SetResult element = server.set_parameter("gears", ParameterValue(std::vector<std::int64_t>{1, 99}));
        EXPECT_FALSE(element.successful);
        EXPECT_NE(element.reason.find("element 1"), std::string::npos);
        EXPECT_EQ(server.get_parameter<std::vector<std::int64_t>>("gears"), std::vector<std::int64_t>({1, 2}));
    }

    TEST(ParameterServer, DoubleRangeAcceptsInclusiveBoundsAndRejectsNaN)
    {
        ParameterServer server;
        ParameterDescriptor descriptor;
        descriptor.type = ParameterType::kDouble;
        descriptor.has_range = true;
        descriptor.double_min = -1.5;
        descriptor.double_max = 1.5;
        server.declare_parameter("ratio", 0.0, descriptor);

        EXPECT_TRUE(server.set_parameter("ratio", ParameterValue(1.5)).successful);
        EXPECT_TRUE(server.set_parameter("ratio", ParameterValue(-1.5)).successful);

        const SetResult nan = server.set_parameter("ratio", ParameterValue(std::nan("")));
        EXPECT_FALSE(nan.successful);
        EXPECT_NE(nan.reason.find("outside the declared range"), std::string::npos);
    }

    TEST(ParameterServer, DescribeIsOrderedAndPrefixed)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("b", 2);
        server.declare_parameter<std::int64_t>("a", 1);
        server.declare_parameter<std::int64_t>("ab", 3);
        server.declare_parameter<std::int64_t>("vehicle/speed", 4);

        const std::vector<ParameterDescriptor> all = server.describe_parameters();
        ASSERT_EQ(all.size(), 4U);
        EXPECT_EQ(all[0].name, "a");
        EXPECT_EQ(all[1].name, "ab");
        EXPECT_EQ(all[2].name, "b");
        EXPECT_EQ(all[3].name, "vehicle/speed");

        const std::vector<ParameterDescriptor> prefixed = server.describe_parameters("a");
        ASSERT_EQ(prefixed.size(), 2U);
        EXPECT_EQ(prefixed[0].name, "a");
        EXPECT_EQ(prefixed[1].name, "ab");

        const std::vector<ParameterDescriptor> vehicle = server.describe_parameters("vehicle");
        ASSERT_EQ(vehicle.size(), 1U);
        EXPECT_EQ(vehicle[0].name, "vehicle/speed");

        EXPECT_TRUE(server.describe_parameters("nobody").empty());
    }

    TEST(ParameterServer, BatchSetIsAtomic)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("a", 1);
        server.declare_parameter<std::int64_t>("b", 2);

        const std::vector<ParameterUpdate> rejected{
            {"a", ParameterValue(std::int64_t{10})},
            {"missing", ParameterValue(std::int64_t{20})},
        };
        const SetResult failure = server.set_parameters(rejected);
        EXPECT_FALSE(failure.successful);
        EXPECT_NE(failure.reason.find("missing"), std::string::npos);
        EXPECT_EQ(server.get_parameter<std::int64_t>("a"), 1);
        EXPECT_EQ(server.get_parameter<std::int64_t>("b"), 2);

        const std::vector<ParameterUpdate> duplicate{
            {"a", ParameterValue(std::int64_t{10})},
            {"a", ParameterValue(std::int64_t{11})},
        };
        EXPECT_FALSE(server.set_parameters(duplicate).successful);
        EXPECT_EQ(server.get_parameter<std::int64_t>("a"), 1);

        const std::vector<ParameterUpdate> accepted{
            {"a", ParameterValue(std::int64_t{10})},
            {"b", ParameterValue(std::int64_t{20})},
        };
        EXPECT_TRUE(server.set_parameters(accepted).successful);
        EXPECT_EQ(server.get_parameter<std::int64_t>("a"), 10);
        EXPECT_EQ(server.get_parameter<std::int64_t>("b"), 20);

        EXPECT_TRUE(server.set_parameters(std::vector<ParameterUpdate>()).successful);
    }

    TEST(ParameterServer, StringsAndArraysRoundTrip)
    {
        ParameterServer server;
        const std::string padded = "  auto drive  ";
        EXPECT_EQ(server.declare_parameter("mode", padded), padded);
        EXPECT_EQ(server.get_parameter<std::string>("mode"), padded);

        EXPECT_TRUE(server.set_parameter("mode", ParameterValue(std::string("manual mode"))).successful);
        EXPECT_EQ(server.get_parameter<std::string>("mode"), "manual mode");

        const std::vector<std::string> labels{"front left", "rear,right", "plain"};
        server.declare_parameter("labels", labels);
        EXPECT_EQ(server.get_parameter<std::vector<std::string>>("labels"), labels);
        EXPECT_EQ(server.get_parameter_value("labels"), ParameterValue(labels));

        const std::vector<bool> switches{true, false, true};
        server.declare_parameter("switches", switches);
        EXPECT_EQ(server.get_parameter<std::vector<bool>>("switches"), switches);
    }

    TEST(ParameterServer, SetWithTheSameValueIsANoOpSuccess)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 5);
        const SetResult result = server.set_parameter("count", ParameterValue(std::int64_t{5}));
        EXPECT_TRUE(result.successful);
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 5);
    }

    TEST(ParameterServer, UndeclareRemovesTheParameter)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 5);
        EXPECT_TRUE(server.undeclare_parameter("count"));
        EXPECT_FALSE(server.undeclare_parameter("count"));
        EXPECT_THROW((void)server.get_parameter<std::int64_t>("count"), ParameterNotDeclaredError);
        EXPECT_TRUE(server.describe_parameters().empty());
    }

    TEST(ParameterServer, EventsCannotBeEnabledWithoutANode)
    {
        ParameterServer server;
        EXPECT_FALSE(server.has_event_publisher());
        EXPECT_EQ(server.matched_event_subscriptions(), 0U);
        try
        {
            server.enable_parameter_events();
            FAIL() << "events must need a node";
        }
        catch (const ParameterError& failure)
        {
            EXPECT_NE(std::string(failure.what()).find("node"), std::string::npos);
        }
    }

} // namespace
