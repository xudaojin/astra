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
#include "astra/rclcpp/node.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "astra/clock/steady_clock.hpp"
#include "astra/logging/alog.hpp"
#include "astra/logging/logging.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rclcpp/detail/graph_heartbeat.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            NodeImpl::NodeImpl(std::shared_ptr<Context> context, std::string name, std::string namespace_) :
                context_(std::move(context)), name_(std::move(name)), ns_(std::move(namespace_)),
                default_group_(CallbackGroup::make_shared(CallbackGroup::Kind::kMutuallyExclusive))
            {
                const astra_rcl_ret_t initialized = astra_rcl_node_init(
                    &handle_, name_.c_str(), ns_.empty() ? nullptr : ns_.c_str(), context_->handle());
                if (initialized != ASTRA_RCL_RET_OK)
                {
                    throw_rcl_error(initialized, "create_node '" + name_ + "'");
                }
                alive_ = true;
            }

            NodeImpl::~NodeImpl()
            {
                shutdown();
                context_->unregister_node(this);
            }

            void NodeImpl::shutdown()
            {
                // First, and outside the exclusive lock below: the discovery heartbeat publishes
                // its bye, and a publish takes the shared lock. Wait until then and the node
                // could no longer send it (§3.10).
                if (const std::shared_ptr<GraphHeartbeat> heartbeat = graph_heartbeat())
                {
                    heartbeat->Stop();
                }
                const std::unique_lock<std::shared_mutex> lock = lock_exclusive();
                if (!alive_)
                {
                    return;
                }
                // Mark the node dead first: every thread that then tries to use an entity sees
                // the finished state instead of a handle that is about to disappear.
                alive_ = false;
                const astra_rcl_ret_t finished = astra_rcl_node_fini(&handle_);
                if (finished != ASTRA_RCL_RET_OK)
                {
                    ALOGW << "astra_rclcpp: node '" << name_
                          << "' did not finish cleanly: " << astra_rcl_ret_to_string(finished) << " ("
                          << last_error_message() << ")";
                }
            }

            void NodeImpl::add_publisher(const std::shared_ptr<PublisherBase>& publisher)
            {
                std::lock_guard<std::mutex> lock(entities_mutex_);
                publishers_.push_back(publisher);
            }

            void NodeImpl::add_subscription(const std::shared_ptr<SubscriptionBase>& subscription)
            {
                std::lock_guard<std::mutex> lock(entities_mutex_);
                subscriptions_.push_back(subscription);
            }

            void NodeImpl::add_timer(const std::shared_ptr<Timer>& timer)
            {
                std::lock_guard<std::mutex> lock(entities_mutex_);
                timers_.push_back(timer);
            }

            std::vector<std::shared_ptr<PublisherBase>> NodeImpl::publishers()
            {
                std::vector<std::shared_ptr<PublisherBase>> live;
                std::lock_guard<std::mutex> lock(entities_mutex_);
                for (auto entry = publishers_.begin(); entry != publishers_.end();)
                {
                    std::shared_ptr<PublisherBase> publisher = entry->lock();
                    if (!publisher)
                    {
                        entry = publishers_.erase(entry);
                        continue;
                    }
                    live.push_back(std::move(publisher));
                    ++entry;
                }
                return live;
            }

            std::vector<std::shared_ptr<SubscriptionBase>> NodeImpl::subscriptions()
            {
                std::vector<std::shared_ptr<SubscriptionBase>> live;
                std::lock_guard<std::mutex> lock(entities_mutex_);
                for (auto entry = subscriptions_.begin(); entry != subscriptions_.end();)
                {
                    std::shared_ptr<SubscriptionBase> subscription = entry->lock();
                    if (!subscription)
                    {
                        entry = subscriptions_.erase(entry);
                        continue;
                    }
                    live.push_back(std::move(subscription));
                    ++entry;
                }
                return live;
            }

            std::vector<std::shared_ptr<Timer>> NodeImpl::timers()
            {
                std::vector<std::shared_ptr<Timer>> live;
                std::lock_guard<std::mutex> lock(entities_mutex_);
                for (auto entry = timers_.begin(); entry != timers_.end();)
                {
                    std::shared_ptr<Timer> timer = entry->lock();
                    if (!timer)
                    {
                        entry = timers_.erase(entry);
                        continue;
                    }
                    live.push_back(std::move(timer));
                    ++entry;
                }
                return live;
            }

            void NodeImpl::set_graph_heartbeat(const std::shared_ptr<GraphHeartbeat>& heartbeat)
            {
                std::lock_guard<std::mutex> lock(entities_mutex_);
                heartbeat_ = heartbeat;
            }

            std::shared_ptr<GraphHeartbeat> NodeImpl::graph_heartbeat()
            {
                std::lock_guard<std::mutex> lock(entities_mutex_);
                return heartbeat_.lock();
            }

            void NodeImpl::notify_endpoints_changed()
            {
                // Deliberately without entities_mutex_: the heartbeat reads the entity registry
                // while it publishes, and nesting the two locks here would invert the order a
                // create_*() call takes them in (§3.10).
                if (const std::shared_ptr<GraphHeartbeat> heartbeat = graph_heartbeat())
                {
                    heartbeat->PublishIfEndpointsChanged();
                }
            }

        } // namespace detail

        Node::Node(const std::string& name, const std::string& namespace_, Context::SharedPtr context)
        {
            if (!context)
            {
                context = get_default_context();
                if (!context)
                {
                    throw RCLError(ASTRA_RCL_RET_NOT_INITIALIZED,
                                   "create_node '" + name +
                                       "': astra::init() was not called and no context "
                                       "was passed to the Node constructor");
                }
            }
            impl_ = std::make_shared<detail::NodeImpl>(context, name, namespace_);
            context->register_node(impl_);
            logger_ = &astra::logging::get_logger(impl_->name());
            StartGraphHeartbeat();
        }

        void Node::StartGraphHeartbeat()
        {
            if (!detail::GraphHeartbeat::DiscoveryEnabled())
            {
                return;
            }
            detail::GraphHeartbeat::SharedPtr heartbeat;
            try
            {
                heartbeat = detail::GraphHeartbeat::Create(impl_);
                // Attached before the timer exists, so a shutdown on another thread already
                // finds the heartbeat and can send the bye.
                impl_->set_graph_heartbeat(heartbeat);
                // The timer belongs to the node (impl_->add_timer through create_wall_timer),
                // so the executor that runs the node runs the cadence. The callback only holds
                // a weak reference: a tick that starts after the handle is gone does nothing.
                const std::weak_ptr<detail::GraphHeartbeat> weak = heartbeat;
                heartbeat->AttachTimer(create_wall_timer(detail::GraphHeartbeat::kPeriod,
                                                         [weak]
                                                         {
                                                             if (const auto alive = weak.lock())
                                                             {
                                                                 alive->PublishPeriodic();
                                                             }
                                                         }));
            }
            catch (const std::exception& error)
            {
                // Discovery is a convenience, never a precondition: a node whose channel cannot
                // be created keeps working, it is simply invisible to the tools.
                ALOGW << "astra_rclcpp: node '" << impl_->name()
                      << "': the discovery heartbeat could not be started: " << error.what();
                impl_->set_graph_heartbeat(nullptr);
                return;
            }
            graph_heartbeat_ = heartbeat;
            // One sample right away: a consumer that is already listening sees this node
            // before the first period elapses.
            heartbeat->PublishPeriodic();
        }

        Node::SharedPtr Node::make_shared(const std::string& name, const std::string& namespace_,
                                          Context::SharedPtr context)
        {
            return Node::SharedPtr(new Node(name, namespace_, std::move(context)));
        }

        Node::~Node()
        {
            // The handle is what owns the heartbeat, so dropping it is also what ends the
            // cadence: one is_alive=false sample (best effort) and the entities are released
            // while the node state below is still complete (§3.10).
            if (graph_heartbeat_)
            {
                graph_heartbeat_->Stop();
            }
        }

        bool Node::is_valid() const
        {
            const std::shared_lock<std::shared_mutex> lock = impl_->lock_shared();
            return impl_->is_valid_locked();
        }

        void Node::shutdown() { impl_->shutdown(); }

        SerializedSubscription::SharedPtr Node::create_serialized_subscription(const std::string& topic,
                                                                              const std::string& type_name,
                                                                              const std::string& schema_hash,
                                                                              const QoS& qos, std::size_t capacity)
        {
            // The constructor is private: Node is the only factory, so no reader is created
            // outside a node and none can outlive the node's own registry of entities.
            return SerializedSubscription::SharedPtr(
                new SerializedSubscription(impl_, topic, type_name, schema_hash, qos, capacity));
        }

        Timer::SharedPtr Node::create_timer(std::chrono::nanoseconds period, Timer::Callback callback,
                                            std::shared_ptr<clock::Clock> clock, CallbackGroup::SharedPtr group)
        {
            if (!clock)
            {
                clock = std::make_shared<clock::SteadyClock>();
            }
            if (!group)
            {
                group = impl_->default_callback_group();
            }
            // The constructor is private: Node is the only factory, which is what keeps
            // every timer reachable from an executor.
            const Timer::SharedPtr timer(
                new Timer(impl_, std::move(clock), period, std::move(callback), std::move(group)));
            impl_->add_timer(timer);
            return timer;
        }

        Timer::SharedPtr Node::create_wall_timer(std::chrono::nanoseconds period, Timer::Callback callback,
                                                 CallbackGroup::SharedPtr group)
        {
            return create_timer(period, std::move(callback), std::make_shared<clock::SteadyClock>(), std::move(group));
        }

    } // namespace rclcpp
} // namespace astra
