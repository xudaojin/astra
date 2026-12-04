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
#ifndef ASTRA_RCLCPP_CALLBACK_GROUP_HPP_
#define ASTRA_RCLCPP_CALLBACK_GROUP_HPP_

/// The concurrency domain of a callback (`docs/design/astra_rclcpp.md` §3.5).

#include <memory>
#include <mutex>

namespace astra
{
    namespace rclcpp
    {

        /// The unit a multi-threaded executor schedules on.
        ///
        /// A MutuallyExclusive group never runs two of its callbacks at the same time,
        /// whatever the executor thread count is; the executor serializes them on the
        /// group's mutex. A Reentrant group puts no such constraint on the group: two
        /// callbacks of the group may run concurrently, and only the FIFO order of one
        /// entity is kept (each subscription and timer serializes its own callbacks).
        ///
        /// Every node owns one MutuallyExclusive default group, used by every entity of
        /// the node created without an explicit group, so "a node's callbacks never
        /// race each other" is what a user gets unless they ask otherwise.
        ///
        /// Thread safety: the object holds only immutable state plus the mutex the
        /// executor locks, so one instance may be shared by any number of threads and
        /// entities.
        class CallbackGroup
        {
        public:
            using SharedPtr = std::shared_ptr<CallbackGroup>;

            enum class Kind
            {
                /// Callbacks of this group run one at a time.
                kMutuallyExclusive,
                /// Callbacks of this group may run concurrently.
                kReentrant,
            };

            explicit CallbackGroup(Kind kind = Kind::kMutuallyExclusive) : kind_(kind) {}

            /// A group of @p kind, created on the heap.
            static SharedPtr make_shared(Kind kind = Kind::kMutuallyExclusive)
            {
                return std::make_shared<CallbackGroup>(kind);
            }

            Kind kind() const noexcept { return kind_; }

            bool is_reentrant() const noexcept { return kind_ == Kind::kReentrant; }

            /// The mutex the executor holds while a callback of this group runs.
            ///
            /// Internal to astra::rclcpp: it is public so that the executor
            /// implementations, which live in a different translation unit, can lock it.
            /// The group owns it and never locks it itself, so taking it from user code
            /// deadlocks the executor rather than protecting anything.
            std::mutex& execution_mutex() noexcept { return mutex_; }

        private:
            Kind kind_;
            std::mutex mutex_;
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_CALLBACK_GROUP_HPP_
