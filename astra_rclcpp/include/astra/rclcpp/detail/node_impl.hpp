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
#ifndef ASTRA_RCLCPP_DETAIL_NODE_IMPL_HPP_
#define ASTRA_RCLCPP_DETAIL_NODE_IMPL_HPP_

/// The shared state behind an astra::rclcpp::Node (`docs/design/astra_rclcpp.md`
/// §4.1): the astra_rcl node, its context and the entities created from it.

#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>

#include "astra/rcl/node.hpp"
#include "astra/rclcpp/callback_group.hpp"
#include "astra/rclcpp/context.hpp"

namespace astra
{
    namespace rclcpp
    {

        class PublisherBase;
        class SubscriptionBase;
        class Timer;

        namespace detail
        {

            class GraphHeartbeat;

            /// One astra_rcl node plus the entity registry an executor reads.
            ///
            /// Ownership: a Node, its publishers, subscriptions and timers all share one
            /// NodeImpl, so the rcl node handle outlives the Node object itself and is
            /// finished when the last of them goes away (§3.6). The registry holds weak
            /// references back to the entities, so it never keeps one alive.
            ///
            /// Locking: one shared_mutex, taken shared by everything that calls into rcl
            /// with the node's entity handles (publish, take) and exclusively by everything
            /// that adds or finishes an entity (create, destroy, shutdown). That is what
            /// makes "publish while the node is being torn down" well defined: the teardown
            /// waits for the calls in flight, then finishes the entity, and a creator that
            /// arrives afterwards sees a finished node and throws.
            class NodeImpl
            {
            public:
                NodeImpl(std::shared_ptr<Context> context, std::string name, std::string namespace_);
                ~NodeImpl();

                NodeImpl(const NodeImpl&) = delete;
                NodeImpl& operator=(const NodeImpl&) = delete;

                const std::string& name() const noexcept { return name_; }
                const std::string& namespace_() const noexcept { return ns_; }
                const std::shared_ptr<Context>& context() const noexcept { return context_; }

                /// The node handle. Only valid inside a shared or exclusive lock (below).
                astra_rcl_node_t* handle() noexcept { return &handle_; }

                /// Shared: this thread is using an entity handle of the node.
                std::shared_lock<std::shared_mutex> lock_shared() const
                {
                    return std::shared_lock<std::shared_mutex>(mutex_);
                }
                /// Exclusive: this thread is adding, finishing or shutting down an entity.
                std::unique_lock<std::shared_mutex> lock_exclusive() const
                {
                    return std::unique_lock<std::shared_mutex>(mutex_);
                }

                /// True while the rcl node is initialized. Read it under a lock.
                bool is_valid_locked() const noexcept { return alive_; }

                /// Finish the rcl node (idempotent). Called by ~NodeImpl, Node::shutdown()
                /// and Context::shutdown().
                void shutdown();

                /// The group every entity of this node uses when none was given.
                const CallbackGroup::SharedPtr& default_callback_group() const noexcept { return default_group_; }

                /// Register an entity so that an executor can find it.
                void add_publisher(const std::shared_ptr<PublisherBase>& publisher);
                void add_subscription(const std::shared_ptr<SubscriptionBase>& subscription);
                void add_timer(const std::shared_ptr<Timer>& timer);

                /// The live entities, newest last; expired registrations are dropped.
                std::vector<std::shared_ptr<PublisherBase>> publishers();
                std::vector<std::shared_ptr<SubscriptionBase>> subscriptions();
                std::vector<std::shared_ptr<Timer>> timers();

                /// Attach the node's discovery heartbeat (§3.10).
                ///
                /// Weak on purpose: the Node handle owns the heartbeat, so the node state must
                /// not keep it alive. shutdown() stops it through this pointer, which is how the
                /// bye reaches a node finished by Context::shutdown().
                void set_graph_heartbeat(const std::shared_ptr<GraphHeartbeat>& heartbeat);

                /// Publish an immediate heartbeat when the endpoint set changed.
                void notify_endpoints_changed();

            private:
                std::shared_ptr<Context> context_;
                std::string name_;
                std::string ns_;
                astra_rcl_node_t handle_{};
                bool alive_{false};
                mutable std::shared_mutex mutex_;
                CallbackGroup::SharedPtr default_group_;

                /// The heartbeat, or nothing when the node has none (§3.10). Guarded by
                /// entities_mutex_ like the entity registry; the shared_ptr is taken out before
                /// it is used, so a concurrent teardown cannot invalidate the object.
                std::shared_ptr<GraphHeartbeat> graph_heartbeat();

                std::mutex entities_mutex_;
                std::vector<std::weak_ptr<PublisherBase>> publishers_;
                std::vector<std::weak_ptr<SubscriptionBase>> subscriptions_;
                std::vector<std::weak_ptr<Timer>> timers_;
                std::weak_ptr<GraphHeartbeat> heartbeat_;
            };

        } // namespace detail
    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_DETAIL_NODE_IMPL_HPP_
