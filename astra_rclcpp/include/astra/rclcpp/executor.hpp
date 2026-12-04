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
#ifndef ASTRA_RCLCPP_EXECUTOR_HPP_
#define ASTRA_RCLCPP_EXECUTOR_HPP_

/// Executors: the loop that waits for work and runs callbacks
/// (`docs/design/astra_rclcpp.md` §4.4).

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "astra/rcl/guard_condition.hpp"
#include "astra/rcl/wait_set.hpp"
#include "astra/rclcpp/callback_group.hpp"
#include "astra/rclcpp/context.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/rclcpp/node.hpp"
#include "astra/rclcpp/subscription.hpp"
#include "astra/rclcpp/timer.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// The wait loop over a fixed set of nodes of one context.
        ///
        /// One iteration ("a round") does three things (§4.4): wait for something to be
        /// ready, collect every ready item, and hand the items to execute_work(), which
        /// blocks until they finished. Subclasses decide only how the items are
        /// executed; waiting, collecting, exception capture and the callback counters
        /// are shared.
        ///
        /// Thread safety: spin()/spin_once() must not be called concurrently on the same
        /// executor (they throw ASTRA_RCL_RET_INVALID_STATE); add_node(), remove_node(),
        /// cancel() and the accessors may be called from other threads while spinning.
        class Executor
        {
        public:
            using SharedPtr = std::shared_ptr<Executor>;

            /// Called for every exception thrown by a callback, and never propagated.
            ///
            /// Arguments: the exception, and a description of the entity that ran it
            /// ("subscription /vehicle/state", "timer /vehicle/state: 20ms"). The default
            /// handler logs at ERROR through astra_logging.
            using ExceptionHandler = std::function<void(const std::exception_ptr&, const std::string&)>;

            virtual ~Executor();

            Executor(const Executor&) = delete;
            Executor& operator=(const Executor&) = delete;

            /// Add every entity of @p node to this executor's wait set.
            ///
            /// Throws RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT) when the node belongs to
            /// another context: mixing two participants in one wait set is exactly what
            /// astra_rcl_wait_set_add_subscription() rejects, and rejecting it here names
            /// the node instead (§5.2).
            void add_node(const Node::SharedPtr& node);

            void remove_node(const Node::SharedPtr& node);

            /// Replace the handler called for a throwing callback; null restores the
            /// default (log at ERROR).
            void set_exception_handler(ExceptionHandler handler);

            /// Run callbacks until cancel(), shutdown() or a finished context.
            void spin();

            /// Run at most one round, waiting up to @p timeout for work.
            ///
            /// Returns the number of callbacks that ran (0 on a timeout). A negative
            /// timeout waits until something is ready.
            std::size_t spin_once(std::chrono::nanoseconds timeout);

            /// Ask spin() to return. Safe from any thread, including a callback.
            void cancel();

            bool is_spinning() const noexcept { return spinning_; }

            /// Callbacks executed so far (all rounds, all threads).
            std::uint64_t callback_count() const noexcept { return callbacks_.load(std::memory_order_relaxed); }

            /// Callbacks that threw so far.
            std::uint64_t exception_count() const noexcept { return exceptions_.load(std::memory_order_relaxed); }

            /// Nodes currently added to this executor.
            std::size_t node_count() const;

            const Context::SharedPtr& context() const noexcept { return context_; }

        protected:
            /// One callback to run, with the mutex that keeps its ordering.
            struct WorkItem
            {
                std::function<void()> run;
                /// Held (blocking) while the callback runs: the group mutex for a
                /// MutuallyExclusive group, the entity mutex for a Reentrant one.
                std::mutex* ordering{nullptr};
                std::string source;
            };

            explicit Executor(Context::SharedPtr context);

            /// Run @p items; must return after every one of them finished.
            virtual void execute_work(std::vector<WorkItem>& items) = 0;

            /// Hooks around one spin (a multi-threaded executor starts its workers here).
            virtual void start_workers() {}
            virtual void stop_workers() {}

            /// Run one item with its ordering mutex held; captures what it throws.
            void run_item(WorkItem& item);

            /// Report @p failure through the handler; never throws.
            void report_exception(const std::exception_ptr& failure, const std::string& source) noexcept;

            void count_callback() noexcept { callbacks_.fetch_add(1, std::memory_order_relaxed); }

        private:
            /// One round: wait, collect, execute. Returns the items executed.
            std::size_t run_round(std::int64_t timeout_ns);

            /// Re-read the entity list of every added node.
            void collect_entities();

            /// Bring the wait set in line with the collected subscriptions.
            void ensure_wait_set();

            /// Everything ready right now, as work items.
            std::vector<WorkItem> poll();

            /// Nanoseconds to wait: the nearest timer deadline, -1 for "no deadline".
            std::int64_t compute_timeout() const;

            Context::SharedPtr context_;
            /// Strong references: an executor keeps the nodes it serves alive, so dropping
            /// the user's Node handle does not silently stop the callbacks (§3.6).
            std::vector<Node::SharedPtr> nodes_;

            mutable std::mutex mutex_; // nodes_, subscriptions_, timers_, handler_
            std::vector<std::shared_ptr<SubscriptionBase>> subscriptions_;
            std::vector<std::shared_ptr<Timer>> timers_;
            ExceptionHandler handler_;

            astra_rcl_guard_condition_t guard_{};
            astra_rcl_wait_set_t wait_set_{};
            bool wait_set_initialized_{false};
            std::vector<astra_rcl_subscription_t*> registered_;

            std::atomic<bool> spinning_{false};
            std::atomic<bool> canceled_{false};
            std::atomic<std::uint64_t> callbacks_{0};
            std::atomic<std::uint64_t> exceptions_{0};
        };

        /// Run every callback of @p node on the calling thread until shutdown().
        void spin(const Node::SharedPtr& node);

        /// Run one round over @p node; returns the number of callbacks executed.
        std::size_t spin_once(const Node::SharedPtr& node, std::chrono::nanoseconds timeout);

        /// One thread: every callback runs on the thread that called spin().
        class SingleThreadedExecutor final : public Executor
        {
        public:
            explicit SingleThreadedExecutor(Context::SharedPtr context);

        protected:
            void execute_work(std::vector<WorkItem>& items) override;
        };

        /// A pool of worker threads behind one collector.
        ///
        /// The thread that called spin() waits on the wait set and turns ready entities
        /// into work items; the workers run them. MutuallyExclusive groups run one
        /// callback at a time (the group mutex blocks the other workers), Reentrant
        /// groups and different entities run in parallel. A round returns only after all
        /// of its items finished, which is what makes spin_once() deterministic.
        class MultiThreadedExecutor final : public Executor
        {
        public:
            /// @param thread_count workers; 0 means hardware_concurrency, at least 2.
            explicit MultiThreadedExecutor(Context::SharedPtr context, std::size_t thread_count = 0);

            ~MultiThreadedExecutor() override;

        protected:
            void execute_work(std::vector<WorkItem>& items) override;

            void start_workers() override;
            void stop_workers() override;

        private:
            void worker_loop();

            std::size_t thread_count_;
            std::vector<std::thread> workers_;
            std::mutex queue_mutex_;
            std::condition_variable work_available_;
            std::condition_variable work_done_;
            std::deque<WorkItem> queue_;
            std::size_t outstanding_{0};
            bool stopping_{false};
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_EXECUTOR_HPP_
