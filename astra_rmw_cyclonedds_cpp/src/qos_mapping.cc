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
#include "astra/rmw_cyclonedds/detail/qos_mapping.hpp"

#include <cstdint>
#include <limits>
#include <string>

#include "astra/rmw/qos.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                /// Keep the int32_t depth DDS expects without wrapping a huge uint32_t.
                std::int32_t DepthToDds(std::uint32_t depth)
                {
                    constexpr std::uint32_t kMax = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
                    return static_cast<std::int32_t>(depth > kMax ? kMax : depth);
                }

                dds_reliability_kind_t ReliabilityToDds(Reliability reliability)
                {
                    return reliability == Reliability::kBestEffort ? DDS_RELIABILITY_BEST_EFFORT
                                                                   : DDS_RELIABILITY_RELIABLE;
                }

                dds_durability_kind_t DurabilityToDds(Durability durability)
                {
                    return durability == Durability::kTransientLocal ? DDS_DURABILITY_TRANSIENT_LOCAL
                                                                     : DDS_DURABILITY_VOLATILE;
                }

                dds_history_kind_t HistoryToDds(History history)
                {
                    return history == History::kKeepAll ? DDS_HISTORY_KEEP_ALL : DDS_HISTORY_KEEP_LAST;
                }

                dds_liveliness_kind_t LivelinessToDds(Liveliness liveliness)
                {
                    return liveliness == Liveliness::kManualByTopic ? DDS_LIVELINESS_MANUAL_BY_TOPIC
                                                                    : DDS_LIVELINESS_AUTOMATIC;
                }

            } // namespace

            Result MapQos(const Qos& qos, dds_qos_t* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapQos", "the dds_qos_t output is null");
                }
                std::string reason;
                if (!IsValid(qos, &reason))
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapQos", "invalid Qos: " + reason);
                }

                dds_qset_reliability(out, ReliabilityToDds(qos.reliability), kMaxBlockingTimeNs);
                dds_qset_durability(out, DurabilityToDds(qos.durability));
                dds_qset_history(out, HistoryToDds(qos.history), DepthToDds(qos.depth));
                if (qos.deadline_ns > 0)
                {
                    dds_qset_deadline(out, qos.deadline_ns);
                }
                if (qos.lifespan_ns > 0)
                {
                    dds_qset_lifespan(out, qos.lifespan_ns);
                }
                dds_qset_liveliness(out, LivelinessToDds(qos.liveliness),
                                    qos.liveliness_lease_ns > 0 ? qos.liveliness_lease_ns : DDS_INFINITY);
                return Result::Ok();
            }

            Result MapReaderQos(const Qos& qos, std::size_t capacity, dds_qos_t* out)
            {
                if (capacity == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "MapReaderQos",
                                        "the sample capacity must be at least 1");
                }
                const Result mapped = MapQos(qos, out);
                if (!mapped)
                {
                    return mapped;
                }

                const std::size_t depth = qos.history == History::kKeepLast ? static_cast<std::size_t>(qos.depth) : 1U;
                std::size_t slots = capacity > depth ? capacity : depth;
                constexpr std::size_t kMaxSlots = static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());
                if (slots > kMaxSlots)
                {
                    slots = kMaxSlots;
                }
                dds_qset_resource_limits(out, static_cast<std::int32_t>(slots), 1, static_cast<std::int32_t>(slots));
                return Result::Ok();
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
