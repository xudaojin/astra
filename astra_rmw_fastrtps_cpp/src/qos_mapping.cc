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
#include "astra/rmw_fastrtps/detail/qos_mapping.hpp"

#include <cstdint>
#include <limits>
#include <string>

#include <fastdds/dds/core/policy/QosPolicies.hpp>

#include "astra/rmw/qos.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                using eprosima::fastdds::dds::DataReaderQos;
                using eprosima::fastdds::dds::DataWriterQos;

                /// Keep the int32_t depth DDS expects without wrapping a huge uint32_t.
                std::int32_t DepthToDds(std::uint32_t depth)
                {
                    constexpr std::uint32_t kMax = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
                    return static_cast<std::int32_t>(depth > kMax ? kMax : depth);
                }

                eprosima::fastdds::dds::ReliabilityQosPolicyKind ReliabilityToDds(Reliability reliability)
                {
                    return reliability == Reliability::kBestEffort ? eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS
                                                                   : eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS;
                }

                eprosima::fastdds::dds::DurabilityQosPolicyKind DurabilityToDds(Durability durability)
                {
                    return durability == Durability::kTransientLocal
                        ? eprosima::fastdds::dds::TRANSIENT_LOCAL_DURABILITY_QOS
                        : eprosima::fastdds::dds::VOLATILE_DURABILITY_QOS;
                }

                eprosima::fastdds::dds::HistoryQosPolicyKind HistoryToDds(History history)
                {
                    return history == History::kKeepAll ? eprosima::fastdds::dds::KEEP_ALL_HISTORY_QOS
                                                        : eprosima::fastdds::dds::KEEP_LAST_HISTORY_QOS;
                }

                eprosima::fastdds::dds::LivelinessQosPolicyKind LivelinessToDds(Liveliness liveliness)
                {
                    return liveliness == Liveliness::kManualByTopic
                        ? eprosima::fastdds::dds::MANUAL_BY_TOPIC_LIVELINESS_QOS
                        : eprosima::fastdds::dds::AUTOMATIC_LIVELINESS_QOS;
                }

                /// Shared part of MapQos() and MapReaderQos(); every QoS policy that exists on
                /// both sides is written here exactly once.
                template <typename QosType>
                void ApplyCommon(const Qos& qos, QosType* out)
                {
                    out->reliability().kind = ReliabilityToDds(qos.reliability);
                    out->reliability().max_blocking_time = DurationFromNs(kMaxBlockingTimeNs);
                    out->durability().kind = DurabilityToDds(qos.durability);
                    out->history().kind = HistoryToDds(qos.history);
                    out->history().depth = DepthToDds(qos.depth);
                    if (qos.deadline_ns > 0)
                    {
                        out->deadline().period = DurationFromNs(qos.deadline_ns);
                    }
                    if (qos.lifespan_ns > 0)
                    {
                        out->lifespan().duration = DurationFromNs(qos.lifespan_ns);
                    }
                    out->liveliness().kind = LivelinessToDds(qos.liveliness);
                    if (qos.liveliness_lease_ns > 0)
                    {
                        out->liveliness().lease_duration = DurationFromNs(qos.liveliness_lease_ns);
                    }
                    // Data sharing is a Fast DDS only zero copy shortcut: it bypasses RTPS for
                    // readers of the same vendor, so it is incompatible with a Cyclone DDS peer
                    // (interop premise P5/P6) and it depends on a working shared-memory transport.
                    // The wire protocol is the contract, never a vendor specific fast path.
                    out->data_sharing().off();
                }

            } // namespace

            eprosima::fastrtps::Duration_t DurationFromNs(std::int64_t nanoseconds)
            {
                constexpr std::int64_t kNanosecondsPerSecond = 1000LL * 1000 * 1000;
                const std::int64_t seconds = nanoseconds / kNanosecondsPerSecond;
                const std::uint32_t nanosec = static_cast<std::uint32_t>(nanoseconds % kNanosecondsPerSecond);
                const std::int64_t clamped =
                    seconds > static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max())
                    ? static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max())
                    : seconds;
                return eprosima::fastrtps::Duration_t(static_cast<std::int32_t>(clamped), nanosec);
            }

            Result MapQos(const Qos& qos, DataWriterQos* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapQos", "the DataWriterQos output is null");
                }
                std::string reason;
                if (!IsValid(qos, &reason))
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapQos", "invalid Qos: " + reason);
                }
                ApplyCommon(qos, out);
                return Result::Ok();
            }

            Result MapReaderQos(const Qos& qos, std::size_t capacity, DataReaderQos* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapReaderQos",
                                        "the DataReaderQos output is null");
                }
                if (capacity == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapReaderQos",
                                        "the sample capacity must be at least 1");
                }
                std::string reason;
                if (!IsValid(qos, &reason))
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapReaderQos", "invalid Qos: " + reason);
                }
                ApplyCommon(qos, out);

                constexpr std::size_t kMaxSlots = static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());
                const std::size_t depth =
                    qos.history == History::kKeepLast ? static_cast<std::size_t>(qos.depth) : std::size_t{1};
                std::size_t slots = capacity > depth ? capacity : depth;
                if (slots > kMaxSlots)
                {
                    slots = kMaxSlots;
                }
                std::size_t per_instance = depth == 0 ? 1 : depth;
                if (per_instance > slots)
                {
                    per_instance = slots;
                }
                out->resource_limits().max_samples = static_cast<std::int32_t>(slots);
                out->resource_limits().max_instances = 1;
                out->resource_limits().max_samples_per_instance = static_cast<std::int32_t>(per_instance);
                out->resource_limits().allocated_samples = static_cast<std::int32_t>(slots);
                return Result::Ok();
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
