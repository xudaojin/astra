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
#ifndef ASTRA_RMW_FASTRTPS_SRC_QOS_MAPPING_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_QOS_MAPPING_HPP_

#include <cstddef>
#include <cstdint>

#include <fastdds/dds/publisher/qos/DataWriterQos.hpp>
#include <fastdds/dds/subscriber/qos/DataReaderQos.hpp>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// max_blocking_time handed to the reliability policy: the upper bound of one
            /// write when the history is full. A blocked-for-forever publish would break the
            /// "Publish does not block" contract, so the wait is bounded and a full history
            /// surfaces as kBackendFailure/kTimeout instead of a hang
            /// (docs/design/astra_rmw_fastrtps_cpp.md §5.6).
            inline constexpr std::int64_t kMaxBlockingTimeNs = 100LL * 1000 * 1000;

            /// Map the six Astra QoS dimensions onto @p out (docs/02-wire-protocol.md §6).
            ///
            /// A duration of 0 means "not set" in the Astra model, so the corresponding DDS
            /// policy is left at its default (infinite) instead of being set to zero, which
            /// in DDS means "expire immediately".
            ///
            /// Preconditions: @p out is a default constructed DataWriterQos;
            /// @p qos satisfies IsValid().
            /// Errors: kInvalidArgument for a null @p out or an invalid @p qos.
            Result MapQos(const Qos& qos, eprosima::fastdds::dds::DataWriterQos* out);

            /// MapQos() plus the reader side resource limits derived from @p capacity.
            ///
            /// @p capacity is the number of samples the subscription may buffer; the
            /// resource limits are rounded up to at least the keep-last depth, because DDS
            /// rejects a reader whose max_samples_per_instance is below its history depth.
            /// capacity 0 is kInvalidArgument (the interface rejects it before this call,
            /// this is the second line of defence).
            Result MapReaderQos(const Qos& qos, std::size_t capacity, eprosima::fastdds::dds::DataReaderQos* out);

            /// Nanoseconds to a Fast DDS duration; values a 32 bit seconds field cannot hold
            /// are clamped instead of wrapping into the past.
            eprosima::fastrtps::Duration_t DurationFromNs(std::int64_t nanoseconds);

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_QOS_MAPPING_HPP_
