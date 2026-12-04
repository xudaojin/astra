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
        }

        Node::SharedPtr Node::make_shared(const std::string& name, const std::string& namespace_,
                                          Context::SharedPtr context)
        {
            return Node::SharedPtr(new Node(name, namespace_, std::move(context)));
        }

        Node::~Node() = default;

        bool Node::is_valid() const
        {
            const std::shared_lock<std::shared_mutex> lock = impl_->lock_shared();
            return impl_->is_valid_locked();
        }

        void Node::shutdown() { impl_->shutdown(); }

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
