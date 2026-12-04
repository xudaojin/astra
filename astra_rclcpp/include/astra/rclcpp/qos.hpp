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
#ifndef ASTRA_RCLCPP_QOS_HPP_
#define ASTRA_RCLCPP_QOS_HPP_

/// The six QoS dimensions of the user model, with the fluent builder the public
/// API accepts (`docs/design/astra_rclcpp.md` §3.1).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "astra/rcl/types.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// A QoS profile: six dimensions, defaults reliable / volatile / keep-last 10.
        ///
        /// The object is a value type and is copied into every publisher and
        /// subscription at creation, so later changes never affect a live entity.
        /// Validity is decided once, by astra_rcl, when the entity is created: an
        /// unusable profile (keep-last with depth 0, a negative duration) throws
        /// RCLError with ASTRA_RCL_RET_INVALID_ARGUMENT and no entity is created.
        ///
        /// Thread safety: an instance is only mutated through the setters, which return
        /// the same object, so a profile is normally built where it is used. Sharing one
        /// instance between threads while building is not supported; sharing a finished
        /// instance for reading is (§3.6).
        class QoS
        {
        public:
            /// Reliable, volatile, keep-last with @p depth.
            explicit QoS(std::size_t depth = 10)
            {
                qos_.history = ASTRA_RCL_QOS_HISTORY_KEEP_LAST;
                qos_.reliability = ASTRA_RCL_QOS_RELIABILITY_RELIABLE;
                qos_.durability = ASTRA_RCL_QOS_DURABILITY_VOLATILE;
                qos_.depth = ClampDepth(depth);
                qos_.deadline_ns = 0;
                qos_.lifespan_ns = 0;
                qos_.liveliness = ASTRA_RCL_QOS_LIVELINESS_AUTOMATIC;
                qos_.liveliness_lease_ns = 0;
            }

            /// Keep the newest @p depth samples.
            QoS& keep_last(std::size_t depth)
            {
                qos_.history = ASTRA_RCL_QOS_HISTORY_KEEP_LAST;
                qos_.depth = ClampDepth(depth);
                return *this;
            }

            /// Keep every sample, bounded by the backend resource limits.
            QoS& keep_all()
            {
                qos_.history = ASTRA_RCL_QOS_HISTORY_KEEP_ALL;
                return *this;
            }

            QoS& reliable()
            {
                qos_.reliability = ASTRA_RCL_QOS_RELIABILITY_RELIABLE;
                return *this;
            }

            QoS& best_effort()
            {
                qos_.reliability = ASTRA_RCL_QOS_RELIABILITY_BEST_EFFORT;
                return *this;
            }

            QoS& durability_transient_local()
            {
                qos_.durability = ASTRA_RCL_QOS_DURABILITY_TRANSIENT_LOCAL;
                return *this;
            }

            QoS& durability_volatile()
            {
                qos_.durability = ASTRA_RCL_QOS_DURABILITY_VOLATILE;
                return *this;
            }

            /// Detect a publisher that stops sending for longer than @p period (0 = off).
            QoS& deadline(std::chrono::nanoseconds period)
            {
                qos_.deadline_ns = period.count();
                return *this;
            }

            /// How long a sample stays valid after publication (0 = unlimited).
            QoS& lifespan(std::chrono::nanoseconds duration)
            {
                qos_.lifespan_ns = duration.count();
                return *this;
            }

            QoS& liveliness_automatic()
            {
                qos_.liveliness = ASTRA_RCL_QOS_LIVELINESS_AUTOMATIC;
                return *this;
            }

            QoS& liveliness_manual_by_topic(std::chrono::nanoseconds lease)
            {
                qos_.liveliness = ASTRA_RCL_QOS_LIVELINESS_MANUAL_BY_TOPIC;
                qos_.liveliness_lease_ns = lease.count();
                return *this;
            }

            /// The queue depth requested for keep-last history.
            std::size_t depth() const noexcept { return static_cast<std::size_t>(qos_.depth); }

            bool keep_all_history() const noexcept { return qos_.history == ASTRA_RCL_QOS_HISTORY_KEEP_ALL; }

            bool reliable_delivery() const noexcept { return qos_.reliability == ASTRA_RCL_QOS_RELIABILITY_RELIABLE; }

            /// The value handed to astra_rcl at entity creation.
            astra_rcl_qos_t to_rcl() const noexcept { return qos_; }

            bool operator==(const QoS& other) const noexcept;
            bool operator!=(const QoS& other) const noexcept { return !(*this == other); }

        private:
            static std::uint32_t ClampDepth(std::size_t depth) noexcept
            {
                constexpr std::size_t kMax = std::numeric_limits<std::uint32_t>::max();
                return static_cast<std::uint32_t>(depth > kMax ? kMax : depth);
            }

            astra_rcl_qos_t qos_{};
        };

        /// True when a publisher offering @p offered can feed a reader requesting
        /// @p requested, applied to the intra-process fast path
        /// (`docs/design/astra_rclcpp.md` §5.4).
        ///
        /// Only the two dimensions that decide matching are applied: reliability and
        /// durability follow the "offered must be at least what is requested" rule the
        /// DDS QoS model uses. Depth, deadline, lifespan and liveliness are ignored:
        /// in-process there is no transport to time out, no sample to drop on a
        /// deadline and no lease to assert (§3.3).
        bool QosOfferedMatchesRequested(const astra_rcl_qos_t& offered, const astra_rcl_qos_t& requested);

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_QOS_HPP_
