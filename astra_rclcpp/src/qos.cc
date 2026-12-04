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
#include "astra/rclcpp/qos.hpp"

namespace astra
{
    namespace rclcpp
    {

        bool QoS::operator==(const QoS& other) const noexcept
        {
            return qos_.history == other.qos_.history && qos_.reliability == other.qos_.reliability &&
                qos_.durability == other.qos_.durability && qos_.depth == other.qos_.depth &&
                qos_.deadline_ns == other.qos_.deadline_ns && qos_.lifespan_ns == other.qos_.lifespan_ns &&
                qos_.liveliness == other.qos_.liveliness && qos_.liveliness_lease_ns == other.qos_.liveliness_lease_ns;
        }

        bool QosOfferedMatchesRequested(const astra_rcl_qos_t& offered, const astra_rcl_qos_t& requested)
        {
            // Reliability and durability follow the DDS rule "what is offered must be at
            // least what is requested": reliable covers best-effort, transient-local
            // covers volatile.
            const bool reliability_ok = !(requested.reliability == ASTRA_RCL_QOS_RELIABILITY_RELIABLE &&
                                          offered.reliability == ASTRA_RCL_QOS_RELIABILITY_BEST_EFFORT);
            const bool durability_ok = !(requested.durability == ASTRA_RCL_QOS_DURABILITY_TRANSIENT_LOCAL &&
                                         offered.durability == ASTRA_RCL_QOS_DURABILITY_VOLATILE);
            return reliability_ok && durability_ok;
        }

    } // namespace rclcpp
} // namespace astra
