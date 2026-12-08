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
 * @date    2026-12-05
 *****************************************************************************/
#ifndef ASTRA_RCLCPP_DETAIL_GRAPH_HEARTBEAT_HPP_
#define ASTRA_RCLCPP_DETAIL_GRAPH_HEARTBEAT_HPP_

/// The producer side of the discovery channel (§3.10): one publisher and one timer per
/// node, both owned by the Node handle.

#include <chrono>
#include <memory>
#include <mutex>
#include <string>

#include "astra/graph/msg/node_state.hpp"

#include "astra/rclcpp/detail/node_impl.hpp"
#include "astra/rclcpp/publisher.hpp"
#include "astra/rclcpp/timer.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            /// One node's heartbeat: the sample a node publishes about itself.
            ///
            /// Ownership is what keeps the object graph acyclic: the Node handle owns the
            /// heartbeat, the heartbeat owns the publisher, and the publisher owns the
            /// NodeImpl. NodeImpl only looks back at the heartbeat through a weak_ptr, so a
            /// node can still send its bye while it is being finished, and the heartbeat is
            /// gone exactly when the Node handle is.
            ///
            /// Threading: every entry point takes mutex_ and is safe to call from the
            /// executor thread (the 1 Hz tick) and from the thread that creates entities or
            /// finishes the node. The publish happens with mutex_ held, which is what makes
            /// "the bye leaves before the publisher dies" one ordered step.
            class GraphHeartbeat final
            {
            public:
                using SharedPtr = std::shared_ptr<GraphHeartbeat>;

                /// The cadence: one sample per node per second.
                static constexpr std::chrono::seconds kPeriod{1};

                /// False when the environment switches discovery off
                /// (ASTRA_GRAPH_DISCOVERY=0).
                static bool DiscoveryEnabled();

                /// Create the publisher on the discovery topic; throws RCLError when the node
                /// or the type support refuses it (the caller keeps the node working).
                static SharedPtr Create(const std::shared_ptr<NodeImpl>& node);

                ~GraphHeartbeat();

                GraphHeartbeat(const GraphHeartbeat&) = delete;
                GraphHeartbeat& operator=(const GraphHeartbeat&) = delete;

                /// Bind the node's own timer: it is created through Node::create_wall_timer so
                /// an executor finds it, and owned here so it can be stopped.
                void AttachTimer(const Timer::SharedPtr& timer);

                /// The 1 Hz tick: one sample, always.
                void PublishPeriodic();

                /// One sample, only when the endpoint set changed since the last one.
                void PublishIfEndpointsChanged();

                /// The bye: is_alive=false while the node can still publish, then release the
                /// publisher and cancel the timer. Idempotent, never throws.
                void Stop();

            private:
                explicit GraphHeartbeat(std::shared_ptr<NodeImpl> node);

                /// Fill @p message from the node and return the fingerprint of its endpoint
                /// set. Called with mutex_ held.
                std::string FillLocked(astra::graph::msg::NodeState* message, bool is_alive);

                /// Publish @p message; false when the node can no longer publish. Called with
                /// mutex_ held.
                bool PublishLocked(const astra::graph::msg::NodeState& message);

                std::shared_ptr<NodeImpl> node_;
                Publisher<astra::graph::msg::NodeState>::SharedPtr publisher_;
                Timer::SharedPtr timer_;
                std::string host_;
                std::string endpoints_fingerprint_;
                mutable std::mutex mutex_;
                bool running_{true};
            };

        } // namespace detail
    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_DETAIL_GRAPH_HEARTBEAT_HPP_
