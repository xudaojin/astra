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

#include <dds/dds.h>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/qos_mapping.hpp"

namespace
{

    using astra::rmw::Durability;
    using astra::rmw::ErrorCode;
    using astra::rmw::History;
    using astra::rmw::Liveliness;
    using astra::rmw::Qos;
    using astra::rmw::Reliability;
    using astra::rmw::cyclonedds::kMaxBlockingTimeNs;
    using astra::rmw::cyclonedds::MapQos;
    using astra::rmw::cyclonedds::MapReaderQos;

    /// Every case maps a Qos into a real dds_qos_t and reads it back with the
    /// dds_qget_* getter: the assertion is on what the DDS library stored, not on
    /// what this module believes it stored (docs/02-wire-protocol.md §6).
    class QosMappingTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            qos_ = dds_create_qos();
            ASSERT_NE(nullptr, qos_);
        }
        void TearDown() override
        {
            if (qos_ != nullptr)
            {
                dds_delete_qos(qos_);
            }
        }

        dds_qos_t* qos_{nullptr};
    };

} // namespace

TEST_F(QosMappingTest, MapsReliability)
{
    Qos best_effort;
    best_effort.reliability = Reliability::kBestEffort;
    ASSERT_TRUE(MapQos(best_effort, qos_));
    dds_reliability_kind_t kind = DDS_RELIABILITY_RELIABLE;
    dds_duration_t blocking = 0;
    ASSERT_TRUE(dds_qget_reliability(qos_, &kind, &blocking));
    EXPECT_EQ(DDS_RELIABILITY_BEST_EFFORT, kind);
    EXPECT_EQ(kMaxBlockingTimeNs, blocking);

    Qos reliable;
    reliable.reliability = Reliability::kReliable;
    ASSERT_TRUE(MapQos(reliable, qos_));
    ASSERT_TRUE(dds_qget_reliability(qos_, &kind, &blocking));
    EXPECT_EQ(DDS_RELIABILITY_RELIABLE, kind);
}

TEST_F(QosMappingTest, MapsDurability)
{
    Qos transient_local;
    transient_local.durability = Durability::kTransientLocal;
    ASSERT_TRUE(MapQos(transient_local, qos_));
    dds_durability_kind_t kind = DDS_DURABILITY_VOLATILE;
    ASSERT_TRUE(dds_qget_durability(qos_, &kind));
    EXPECT_EQ(DDS_DURABILITY_TRANSIENT_LOCAL, kind);

    Qos volatile_qos;
    ASSERT_TRUE(MapQos(volatile_qos, qos_));
    ASSERT_TRUE(dds_qget_durability(qos_, &kind));
    EXPECT_EQ(DDS_DURABILITY_VOLATILE, kind);
}

TEST_F(QosMappingTest, MapsHistoryKindAndDepth)
{
    Qos keep_last;
    keep_last.history = History::kKeepLast;
    keep_last.depth = 5;
    ASSERT_TRUE(MapQos(keep_last, qos_));
    dds_history_kind_t kind = DDS_HISTORY_KEEP_ALL;
    std::int32_t depth = 0;
    ASSERT_TRUE(dds_qget_history(qos_, &kind, &depth));
    EXPECT_EQ(DDS_HISTORY_KEEP_LAST, kind);
    EXPECT_EQ(5, depth);

    Qos keep_all;
    keep_all.history = History::kKeepAll;
    ASSERT_TRUE(MapQos(keep_all, qos_));
    ASSERT_TRUE(dds_qget_history(qos_, &kind, &depth));
    EXPECT_EQ(DDS_HISTORY_KEEP_ALL, kind);
}

TEST_F(QosMappingTest, MapsDeadline)
{
    Qos qos;
    qos.deadline_ns = 1000000000;
    ASSERT_TRUE(MapQos(qos, qos_));
    dds_duration_t deadline = 0;
    ASSERT_TRUE(dds_qget_deadline(qos_, &deadline));
    EXPECT_EQ(1000000000, deadline);
}

TEST_F(QosMappingTest, MapsLifespan)
{
    Qos qos;
    qos.lifespan_ns = 2000000000;
    ASSERT_TRUE(MapQos(qos, qos_));
    dds_duration_t lifespan = 0;
    ASSERT_TRUE(dds_qget_lifespan(qos_, &lifespan));
    EXPECT_EQ(2000000000, lifespan);
}

TEST_F(QosMappingTest, MapsLivelinessKindAndLease)
{
    Qos qos;
    qos.liveliness = Liveliness::kManualByTopic;
    qos.liveliness_lease_ns = 3000000000;
    ASSERT_TRUE(MapQos(qos, qos_));
    dds_liveliness_kind_t kind = DDS_LIVELINESS_AUTOMATIC;
    dds_duration_t lease = 0;
    ASSERT_TRUE(dds_qget_liveliness(qos_, &kind, &lease));
    EXPECT_EQ(DDS_LIVELINESS_MANUAL_BY_TOPIC, kind);
    EXPECT_EQ(3000000000, lease);

    Qos automatic;
    ASSERT_TRUE(MapQos(automatic, qos_));
    ASSERT_TRUE(dds_qget_liveliness(qos_, &kind, &lease));
    EXPECT_EQ(DDS_LIVELINESS_AUTOMATIC, kind);
    // 0 means "vendor default" in the Astra model, which is an infinite lease.
    EXPECT_EQ(DDS_INFINITY, lease);
}

// A duration of 0 means "not set" in the Astra model. Setting the DDS policy to 0
// would mean "expire immediately", which is the opposite of what the caller asked
// for, so the policy stays unset (docs/design/astra_rmw_cyclonedds_cpp.md §5.2).
TEST_F(QosMappingTest, LeavesUnsetDurationsAtTheirDefault)
{
    Qos qos;
    qos.deadline_ns = 0;
    qos.lifespan_ns = 0;
    ASSERT_TRUE(MapQos(qos, qos_));
    dds_duration_t duration = 0;
    EXPECT_FALSE(dds_qget_deadline(qos_, &duration));
    EXPECT_FALSE(dds_qget_lifespan(qos_, &duration));
}

TEST_F(QosMappingTest, MapsTheDefaultQos)
{
    ASSERT_TRUE(MapQos(Qos{}, qos_));

    dds_reliability_kind_t reliability = DDS_RELIABILITY_BEST_EFFORT;
    dds_duration_t blocking = 0;
    ASSERT_TRUE(dds_qget_reliability(qos_, &reliability, &blocking));
    EXPECT_EQ(DDS_RELIABILITY_RELIABLE, reliability);

    dds_durability_kind_t durability = DDS_DURABILITY_TRANSIENT_LOCAL;
    ASSERT_TRUE(dds_qget_durability(qos_, &durability));
    EXPECT_EQ(DDS_DURABILITY_VOLATILE, durability);

    dds_history_kind_t history = DDS_HISTORY_KEEP_ALL;
    std::int32_t depth = 0;
    ASSERT_TRUE(dds_qget_history(qos_, &history, &depth));
    EXPECT_EQ(DDS_HISTORY_KEEP_LAST, history);
    EXPECT_EQ(10, depth);
}

// capacity is a subscription parameter, not one of the six Astra QoS dimensions;
// it lands on the reader resource limits and must still leave the history depth
// satisfiable (DDS rejects max_samples_per_instance < depth).
TEST_F(QosMappingTest, ReaderCapacityBecomesResourceLimits)
{
    Qos qos;
    qos.history = History::kKeepLast;
    qos.depth = 10;
    ASSERT_TRUE(MapReaderQos(qos, 8, qos_));
    std::int32_t max_samples = 0;
    std::int32_t max_instances = 0;
    std::int32_t max_per_instance = 0;
    ASSERT_TRUE(dds_qget_resource_limits(qos_, &max_samples, &max_instances, &max_per_instance));
    EXPECT_EQ(10, max_samples) << "the limits are rounded up to the history depth";
    EXPECT_EQ(1, max_instances);
    EXPECT_EQ(10, max_per_instance);

    ASSERT_TRUE(MapReaderQos(qos, 32, qos_));
    ASSERT_TRUE(dds_qget_resource_limits(qos_, &max_samples, &max_instances, &max_per_instance));
    EXPECT_EQ(32, max_samples);
    EXPECT_EQ(32, max_per_instance);
}

TEST_F(QosMappingTest, RejectsInvalidArguments)
{
    Qos zero_depth;
    zero_depth.history = History::kKeepLast;
    zero_depth.depth = 0;
    const astra::rmw::Result zero_depth_result = MapQos(zero_depth, qos_);
    EXPECT_EQ(ErrorCode::kInvalidArgument, zero_depth_result.code);
    EXPECT_FALSE(zero_depth_result.message.empty());

    Qos negative_deadline;
    negative_deadline.deadline_ns = -1;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapQos(negative_deadline, qos_).code);

    Qos negative_lease;
    negative_lease.liveliness = Liveliness::kManualByTopic;
    negative_lease.liveliness_lease_ns = -1;
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapQos(negative_lease, qos_).code);

    EXPECT_EQ(ErrorCode::kInvalidArgument, MapQos(Qos{}, nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, MapReaderQos(Qos{}, 0, qos_).code);
}
