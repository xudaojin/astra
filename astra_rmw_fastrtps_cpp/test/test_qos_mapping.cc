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
#include <gtest/gtest.h>

#include <cstdint>

#include <fastdds/dds/core/policy/QosPolicies.hpp>
#include <fastdds/dds/core/status/StatusMask.hpp>
#include <fastdds/rtps/common/Time_t.h>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/qos_mapping.hpp"

namespace
{

    using astra::rmw::Durability;
    using astra::rmw::ErrorCode;
    using astra::rmw::History;
    using astra::rmw::Liveliness;
    using astra::rmw::Qos;
    using astra::rmw::Reliability;
    using astra::rmw::fastrtps::kMaxBlockingTimeNs;
    using astra::rmw::fastrtps::MapQos;
    using astra::rmw::fastrtps::MapReaderQos;
    namespace dds = eprosima::fastdds::dds;

    Qos FullQos()
    {
        Qos qos;
        qos.reliability = Reliability::kBestEffort;
        qos.durability = Durability::kTransientLocal;
        qos.history = History::kKeepLast;
        qos.depth = 7;
        qos.deadline_ns = 50000000;
        qos.lifespan_ns = 1000000000;
        qos.liveliness = Liveliness::kManualByTopic;
        qos.liveliness_lease_ns = 2000000000;
        return qos;
    }

} // namespace

// docs/02-wire-protocol.md §6: every one of the six dimensions reaches the vendor
// QoS, checked through the Fast DDS getters rather than through a side channel.
TEST(QosMapping, MapsEveryDimensionToTheWriterQos)
{
    const Qos requested = FullQos();
    dds::DataWriterQos writer_qos;
    ASSERT_TRUE(MapQos(requested, &writer_qos));

    EXPECT_EQ(dds::BEST_EFFORT_RELIABILITY_QOS, writer_qos.reliability().kind);
    EXPECT_EQ(dds::TRANSIENT_LOCAL_DURABILITY_QOS, writer_qos.durability().kind);
    EXPECT_EQ(dds::KEEP_LAST_HISTORY_QOS, writer_qos.history().kind);
    EXPECT_EQ(7, writer_qos.history().depth);
    EXPECT_EQ(0, writer_qos.deadline().period.seconds);
    EXPECT_EQ(50000000U, writer_qos.deadline().period.nanosec);
    EXPECT_EQ(1, writer_qos.lifespan().duration.seconds);
    EXPECT_EQ(0U, writer_qos.lifespan().duration.nanosec);
    EXPECT_EQ(dds::MANUAL_BY_TOPIC_LIVELINESS_QOS, writer_qos.liveliness().kind);
    EXPECT_EQ(2, writer_qos.liveliness().lease_duration.seconds);
    EXPECT_EQ(0U, writer_qos.liveliness().lease_duration.nanosec);

    // A bounded max_blocking_time keeps Publish() from hanging on a full history.
    EXPECT_EQ(0, writer_qos.reliability().max_blocking_time.seconds);
    EXPECT_EQ(static_cast<std::uint32_t>(kMaxBlockingTimeNs), writer_qos.reliability().max_blocking_time.nanosec);

    // Data sharing bypasses RTPS between same-vendor readers: a Cyclone peer would
    // never see those samples, so the backend must not use it (docs/design §6.3 P5).
    EXPECT_EQ(dds::OFF, writer_qos.data_sharing().kind());
}

TEST(QosMapping, MapsEveryDimensionToTheReaderQos)
{
    const Qos requested = FullQos();
    dds::DataReaderQos reader_qos;
    ASSERT_TRUE(MapReaderQos(requested, 8, &reader_qos));

    EXPECT_EQ(dds::BEST_EFFORT_RELIABILITY_QOS, reader_qos.reliability().kind);
    EXPECT_EQ(dds::TRANSIENT_LOCAL_DURABILITY_QOS, reader_qos.durability().kind);
    EXPECT_EQ(dds::KEEP_LAST_HISTORY_QOS, reader_qos.history().kind);
    EXPECT_EQ(7, reader_qos.history().depth);
    EXPECT_EQ(50000000U, reader_qos.deadline().period.nanosec);
    EXPECT_EQ(1, reader_qos.lifespan().duration.seconds);
    EXPECT_EQ(dds::MANUAL_BY_TOPIC_LIVELINESS_QOS, reader_qos.liveliness().kind);
    EXPECT_EQ(2, reader_qos.liveliness().lease_duration.seconds);
    EXPECT_EQ(dds::OFF, reader_qos.data_sharing().kind());
}

TEST(QosMapping, DefaultsLeaveUnsetDurationsInfinite)
{
    const Qos requested;
    dds::DataWriterQos writer_qos;
    ASSERT_TRUE(MapQos(requested, &writer_qos));
    EXPECT_EQ(dds::RELIABLE_RELIABILITY_QOS, writer_qos.reliability().kind);
    EXPECT_EQ(dds::VOLATILE_DURABILITY_QOS, writer_qos.durability().kind);
    EXPECT_EQ(dds::KEEP_LAST_HISTORY_QOS, writer_qos.history().kind);
    EXPECT_EQ(10, writer_qos.history().depth);
    EXPECT_EQ(dds::AUTOMATIC_LIVELINESS_QOS, writer_qos.liveliness().kind);
    // 0 means "not set" in the Astra model, i.e. the vendor default (infinite),
    // never the DDS value 0 ("expire immediately").
    EXPECT_EQ(eprosima::fastrtps::c_TimeInfinite, writer_qos.deadline().period);
    EXPECT_EQ(eprosima::fastrtps::c_TimeInfinite, writer_qos.lifespan().duration);
    EXPECT_EQ(eprosima::fastrtps::c_TimeInfinite, writer_qos.liveliness().lease_duration);
}

TEST(QosMapping, KeepAllIgnoresTheDepthButKeepsTheResourceLimitValid)
{
    Qos requested;
    requested.history = History::kKeepAll;
    requested.depth = 0;
    dds::DataWriterQos writer_qos;
    ASSERT_TRUE(MapQos(requested, &writer_qos));
    EXPECT_EQ(dds::KEEP_ALL_HISTORY_QOS, writer_qos.history().kind);

    dds::DataReaderQos reader_qos;
    ASSERT_TRUE(MapReaderQos(requested, 4, &reader_qos));
    EXPECT_EQ(4, reader_qos.resource_limits().max_samples);
    EXPECT_EQ(1, reader_qos.resource_limits().max_samples_per_instance);
    EXPECT_EQ(4, reader_qos.resource_limits().allocated_samples);
}

TEST(QosMapping, CapacityRoundsTheReaderResourceLimitsUpToTheDepth)
{
    Qos requested;
    requested.history = History::kKeepLast;
    requested.depth = 10;

    dds::DataReaderQos small;
    ASSERT_TRUE(MapReaderQos(requested, 2, &small));
    EXPECT_EQ(10, small.resource_limits().max_samples);
    EXPECT_EQ(10, small.resource_limits().max_samples_per_instance);
    EXPECT_EQ(10, small.resource_limits().allocated_samples);

    dds::DataReaderQos large;
    ASSERT_TRUE(MapReaderQos(requested, 16, &large));
    EXPECT_EQ(16, large.resource_limits().max_samples);
    EXPECT_EQ(10, large.resource_limits().max_samples_per_instance);
    EXPECT_EQ(16, large.resource_limits().allocated_samples);
}

TEST(QosMapping, RejectsInvalidInput)
{
    dds::DataWriterQos writer_qos;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapQos(Qos{}, nullptr).code);

    Qos zero_depth;
    zero_depth.history = History::kKeepLast;
    zero_depth.depth = 0;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapQos(zero_depth, &writer_qos).code);
    EXPECT_FALSE(MapQos(zero_depth, &writer_qos).message.empty());

    Qos negative_deadline;
    negative_deadline.deadline_ns = -1;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapQos(negative_deadline, &writer_qos).code);

    dds::DataReaderQos reader_qos;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapReaderQos(Qos{}, 0, &reader_qos).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapReaderQos(Qos{}, 8, nullptr).code);
    Qos negative_lifespan;
    negative_lifespan.lifespan_ns = -1;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapReaderQos(negative_lifespan, 8, &reader_qos).code);
}