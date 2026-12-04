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
#include "astra/rclcpp/executor.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "astra/logging/alog.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rclcpp/detail/shutdown_state.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// Samples taken from one entity per round.
            ///
            /// Bounds the work a single round can queue (and therefore the executor's
            /// memory) without throttling: a subscription that still has samples left is
            /// ready again in the next wait, which returns immediately.
            constexpr int kTakeBurst = 16;

            /// A timer whose clock can jump (a simulation clock) is re-evaluated at least
            /// this often, so advancing the simulation is honoured within the slice instead
            /// of at the next deadline.
            constexpr std::int64_t kUnsteadyClockSliceNs = 20000000; // 20 ms

        } // namespace

        Executor::Executor(Context::SharedPtr context) : context_(std::move(context))
        {
            if (!context_)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "executor: the context is null");
            }
            const astra_rcl_ret_t guard_ready = astra_rcl_guard_condition_init(&guard_, nullptr, nullptr);
            if (guard_ready != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(guard_ready, "executor: creating the wake-up guard condition");
            }
            IntraProcessManager::instance().add_wakeup(&guard_);
            detail::register_executor(this);
        }

        Executor::~Executor()
        {
            detail::unregister_executor(this);
            IntraProcessManager::instance().remove_wakeup(&guard_);
            if (wait_set_initialized_)
            {
                static_cast<void>(astra_rcl_wait_set_fini(&wait_set_));
                wait_set_initialized_ = false;
            }
            static_cast<void>(astra_rcl_guard_condition_fini(&guard_));
        }

        void Executor::add_node(const Node::SharedPtr& node)
        {
            if (!node)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "add_node: the node is null");
            }
            if (node->context().get() != context_.get())
            {
                // Two participants in one wait set is exactly what astra_rcl rejects; naming
                // the node here is more useful than the rcl message it would produce.
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                               "add_node '" + node->name() +
                                   "': the node belongs to another context "
                                   "(domain " +
                                   std::to_string(node->context()->domain_id()) + ", this executor serves domain " +
                                   std::to_string(context_->domain_id()) + ")");
            }
            const std::lock_guard<std::mutex> lock(mutex_);
            for (const Node::SharedPtr& existing : nodes_)
            {
                if (existing == node)
                {
                    return;
                }
            }
            nodes_.push_back(node);
        }

        void Executor::remove_node(const Node::SharedPtr& node)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            for (auto entry = nodes_.begin(); entry != nodes_.end(); ++entry)
            {
                if (*entry == node)
                {
                    nodes_.erase(entry);
                    return;
                }
            }
        }

        void Executor::set_exception_handler(ExceptionHandler handler)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            handler_ = std::move(handler);
        }

        void Executor::cancel()
        {
            canceled_.store(true, std::memory_order_release);
            // A thread inside astra_rcl_wait() only returns when its wake source fires;
            // the guard condition is that source (docs/design/astra_rclcpp.md §4.4).
            static_cast<void>(astra_rcl_guard_condition_trigger(&guard_));
        }

        void Executor::spin()
        {
            if (spinning_.exchange(true))
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_STATE, "spin: this executor is already spinning");
            }
            canceled_.store(false, std::memory_order_release);
            start_workers();
            try
            {
                // shutdown() (and Context::shutdown()) interrupt a running spin by calling
                // cancel() on every registered executor, which triggers its guard condition;
                // the loop then ends here. No process-wide flag is consulted, so an executor
                // created after a shutdown works normally.
                while (!canceled_.load(std::memory_order_acquire) && context_->is_valid())
                {
                    run_round(-1);
                }
            }
            catch (...)
            {
                stop_workers();
                spinning_.store(false);
                throw;
            }
            stop_workers();
            spinning_.store(false);
        }

        std::size_t Executor::spin_once(std::chrono::nanoseconds timeout)
        {
            if (spinning_.exchange(true))
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_STATE, "spin_once: this executor is already spinning");
            }
            canceled_.store(false, std::memory_order_release);
            start_workers();
            std::size_t executed = 0;
            try
            {
                executed = run_round(timeout.count());
            }
            catch (...)
            {
                stop_workers();
                spinning_.store(false);
                throw;
            }
            stop_workers();
            spinning_.store(false);
            return executed;
        }

        std::size_t Executor::run_round(std::int64_t timeout_ns)
        {
            collect_entities();
            ensure_wait_set();
            if (!wait_set_initialized_)
            {
                return 0;
            }

            std::int64_t wait_ns = timeout_ns;
            const std::int64_t timer_ns = compute_timeout();
            if (timer_ns >= 0 && (wait_ns < 0 || timer_ns < wait_ns))
            {
                wait_ns = timer_ns;
            }

            std::size_t ready = 0;
            const astra_rcl_ret_t waited = astra_rcl_wait(&wait_set_, wait_ns, &ready);
            if (waited != ASTRA_RCL_RET_OK && waited != ASTRA_RCL_RET_TIMEOUT)
            {
                // A wait that fails (the context is gone, the wait set is invalid) cannot be
                // retried meaningfully: stop the loop instead of spinning on the failure.
                ALOGE << "astra_rclcpp: wait failed: " << astra_rcl_ret_to_string(waited) << " ("
                      << last_error_message() << ")";
                canceled_.store(true, std::memory_order_release);
                return 0;
            }

            std::vector<WorkItem> items = poll();
            if (items.empty())
            {
                return 0;
            }
            const std::size_t executed = items.size();
            execute_work(items);
            return executed;
        }

        void Executor::collect_entities()
        {
            std::vector<Node::SharedPtr> nodes;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                nodes = nodes_;
            }

            std::vector<std::shared_ptr<SubscriptionBase>> subscriptions;
            std::vector<std::shared_ptr<Timer>> timers;
            for (const Node::SharedPtr& node : nodes)
            {
                const std::shared_ptr<detail::NodeImpl>& impl = node->impl();
                for (std::shared_ptr<SubscriptionBase>& subscription : impl->subscriptions())
                {
                    subscriptions.push_back(std::move(subscription));
                }
                for (std::shared_ptr<Timer>& timer : impl->timers())
                {
                    timers.push_back(std::move(timer));
                }
            }

            const std::lock_guard<std::mutex> lock(mutex_);
            subscriptions_ = std::move(subscriptions);
            timers_ = std::move(timers);
        }

        void Executor::ensure_wait_set()
        {
            std::vector<astra_rcl_subscription_t*> handles;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                handles.reserve(subscriptions_.size());
                for (const std::shared_ptr<SubscriptionBase>& subscription : subscriptions_)
                {
                    // An in-process-only subscription has no DDS reader (§3.4): it must not
                    // take a wait set slot, its data comes from the IntraProcessManager.
                    if (subscription->has_transport())
                    {
                        handles.push_back(subscription->handle());
                    }
                }
            }
            if (wait_set_initialized_ && handles == registered_)
            {
                return;
            }
            if (wait_set_initialized_)
            {
                static_cast<void>(astra_rcl_wait_set_fini(&wait_set_));
                wait_set_initialized_ = false;
            }
            registered_.clear();

            const astra_rcl_ret_t initialized =
                astra_rcl_wait_set_init(&wait_set_, context_->handle(), handles.size(), 1);
            if (initialized != ASTRA_RCL_RET_OK)
            {
                ALOGE << "astra_rclcpp: wait set init failed: " << astra_rcl_ret_to_string(initialized) << " ("
                      << last_error_message() << ")";
                return;
            }
            wait_set_initialized_ = true;
            bool added = false;
            static_cast<void>(astra_rcl_wait_set_add_guard_condition(&wait_set_, &guard_, &added));
            for (astra_rcl_subscription_t* handle : handles)
            {
                const astra_rcl_ret_t result = astra_rcl_wait_set_add_subscription(&wait_set_, handle, &added);
                if (result == ASTRA_RCL_RET_OK && added)
                {
                    registered_.push_back(handle);
                    continue;
                }
                ALOGW << "astra_rclcpp: a subscription could not be watched: " << astra_rcl_ret_to_string(result)
                      << " (" << last_error_message() << ")";
            }
        }

        std::vector<Executor::WorkItem> Executor::poll()
        {
            std::vector<std::shared_ptr<SubscriptionBase>> subscriptions;
            std::vector<std::shared_ptr<Timer>> timers;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                subscriptions = subscriptions_;
                timers = timers_;
            }

            std::vector<WorkItem> items;
            for (const std::shared_ptr<SubscriptionBase>& subscription : subscriptions)
            {
                const std::shared_ptr<CallbackGroup>& group = subscription->callback_group();
                std::mutex* ordering =
                    group->is_reentrant() ? &subscription->execution_mutex() : &group->execution_mutex();
                const std::string source = "subscription " + subscription->topic_name();
                for (int burst = 0; burst < kTakeBurst; ++burst)
                {
                    std::shared_ptr<const void> message;
                    if (!subscription->take_transport_message(&message))
                    {
                        break;
                    }
                    WorkItem item;
                    item.run = [subscription, message]() { subscription->dispatch_message(message); };
                    item.ordering = ordering;
                    item.source = source;
                    items.push_back(std::move(item));
                }
                for (int burst = 0; burst < kTakeBurst; ++burst)
                {
                    std::shared_ptr<const void> message;
                    if (!subscription->take_intra_process_message(&message))
                    {
                        break;
                    }
                    WorkItem item;
                    item.run = [subscription, message]() { subscription->dispatch_message(message); };
                    item.ordering = ordering;
                    item.source = source;
                    items.push_back(std::move(item));
                }
            }

            for (const std::shared_ptr<Timer>& timer : timers)
            {
                if (!timer->claim_due())
                {
                    continue;
                }
                const std::shared_ptr<CallbackGroup>& group = timer->callback_group();
                WorkItem item;
                item.run = [timer]() { timer->execute(); };
                item.ordering = group->is_reentrant() ? &timer->execution_mutex() : &group->execution_mutex();
                item.source = timer->description();
                items.push_back(std::move(item));
            }
            return items;
        }

        std::int64_t Executor::compute_timeout() const
        {
            std::vector<std::shared_ptr<Timer>> timers;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                timers = timers_;
            }
            std::int64_t timeout = -1;
            for (const std::shared_ptr<Timer>& timer : timers)
            {
                const std::int64_t remaining = timer->time_until_next();
                if (remaining < 0)
                {
                    continue;
                }
                std::int64_t candidate = remaining;
                if (!timer->uses_steady_clock() && candidate > kUnsteadyClockSliceNs)
                {
                    candidate = kUnsteadyClockSliceNs;
                }
                if (timeout < 0 || candidate < timeout)
                {
                    timeout = candidate;
                }
            }
            return timeout;
        }

        void Executor::run_item(WorkItem& item)
        {
            try
            {
                const std::lock_guard<std::mutex> lock(*item.ordering);
                item.run();
            }
            catch (...)
            {
                exceptions_.fetch_add(1, std::memory_order_relaxed);
                report_exception(std::current_exception(), item.source);
                return;
            }
            callbacks_.fetch_add(1, std::memory_order_relaxed);
        }

        void Executor::report_exception(const std::exception_ptr& failure, const std::string& source) noexcept
        {
            try
            {
                ExceptionHandler handler;
                {
                    const std::lock_guard<std::mutex> lock(mutex_);
                    handler = handler_;
                }
                if (!handler)
                {
                    std::string text = "unknown exception";
                    try
                    {
                        if (failure)
                        {
                            std::rethrow_exception(failure);
                        }
                    }
                    catch (const std::exception& error)
                    {
                        text = error.what();
                    }
                    catch (...)
                    {
                        text = "a non-std exception";
                    }
                    ALOGE << "astra_rclcpp: the callback of " << source << " threw: " << text;
                    return;
                }
                handler(failure, source);
            }
            catch (...)
            {
                // A throwing exception handler must not take the executor down; there is
                // nowhere left to report it to.
            }
        }

        std::size_t Executor::node_count() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return nodes_.size();
        }

        SingleThreadedExecutor::SingleThreadedExecutor(Context::SharedPtr context) : Executor(std::move(context)) {}

        void SingleThreadedExecutor::execute_work(std::vector<WorkItem>& items)
        {
            for (WorkItem& item : items)
            {
                run_item(item);
            }
        }

        MultiThreadedExecutor::MultiThreadedExecutor(Context::SharedPtr context, std::size_t thread_count) :
            Executor(std::move(context)), thread_count_(thread_count)
        {
            if (thread_count_ == 0)
            {
                thread_count_ = std::thread::hardware_concurrency();
                if (thread_count_ < 2)
                {
                    thread_count_ = 2;
                }
            }
        }

        MultiThreadedExecutor::~MultiThreadedExecutor() { stop_workers(); }

        void MultiThreadedExecutor::start_workers()
        {
            {
                const std::lock_guard<std::mutex> lock(queue_mutex_);
                if (!workers_.empty())
                {
                    return;
                }
                stopping_ = false;
                outstanding_ = 0;
                queue_.clear();
                for (std::size_t index = 0; index < thread_count_; ++index)
                {
                    workers_.emplace_back([this]() { worker_loop(); });
                }
            }
        }

        void MultiThreadedExecutor::stop_workers()
        {
            std::vector<std::thread> workers;
            {
                const std::lock_guard<std::mutex> lock(queue_mutex_);
                stopping_ = true;
                workers.swap(workers_);
            }
            work_available_.notify_all();
            work_done_.notify_all();
            for (std::thread& worker : workers)
            {
                if (worker.joinable())
                {
                    worker.join();
                }
            }
            const std::lock_guard<std::mutex> lock(queue_mutex_);
            queue_.clear();
            outstanding_ = 0;
            stopping_ = false;
        }

        void MultiThreadedExecutor::execute_work(std::vector<WorkItem>& items)
        {
            {
                const std::lock_guard<std::mutex> lock(queue_mutex_);
                if (stopping_)
                {
                    return;
                }
                for (WorkItem& item : items)
                {
                    queue_.push_back(std::move(item));
                }
                outstanding_ = queue_.size();
            }
            work_available_.notify_all();

            std::unique_lock<std::mutex> lock(queue_mutex_);
            work_done_.wait(lock, [this]() { return outstanding_ == 0 || stopping_; });
        }

        void MultiThreadedExecutor::worker_loop()
        {
            for (;;)
            {
                WorkItem item;
                {
                    std::unique_lock<std::mutex> lock(queue_mutex_);
                    work_available_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
                    if (stopping_)
                    {
                        return;
                    }
                    item = std::move(queue_.front());
                    queue_.pop_front();
                }
                run_item(item);
                {
                    const std::lock_guard<std::mutex> lock(queue_mutex_);
                    if (outstanding_ > 0)
                    {
                        --outstanding_;
                    }
                }
                work_done_.notify_all();
            }
        }

        void spin(const Node::SharedPtr& node)
        {
            if (!node)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "spin: the node is null");
            }
            SingleThreadedExecutor executor(node->context());
            executor.add_node(node);
            executor.spin();
        }

        std::size_t spin_once(const Node::SharedPtr& node, std::chrono::nanoseconds timeout)
        {
            if (!node)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "spin_once: the node is null");
            }
            SingleThreadedExecutor executor(node->context());
            executor.add_node(node);
            return executor.spin_once(timeout);
        }

    } // namespace rclcpp
} // namespace astra
