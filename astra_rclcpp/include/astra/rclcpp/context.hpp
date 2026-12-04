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
#ifndef ASTRA_RCLCPP_CONTEXT_HPP_
#define ASTRA_RCLCPP_CONTEXT_HPP_

/// The process-wide runtime context and the init/shutdown entry points
/// (`docs/design/astra_rclcpp.md` §3.2).

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "astra/rcl/context.hpp"

namespace astra
{
    namespace rclcpp
    {

        namespace detail
        {
            class NodeImpl;
        } // namespace detail

        /// How the runtime context is brought up: which backend, and in which domain.
        ///
        /// The defaults are the astra_rcl defaults: the backend named "cyclonedds",
        /// found through $ASTRA_RMW_LIBRARY_DIR (or the loader search path), and DDS
        /// domain 0.
        struct ContextOptions
        {
            std::string backend_name = ASTRA_RCL_DEFAULT_BACKEND_NAME;
            /// Explicit plugin library path. Empty means "let astra_rcl resolve it".
            std::string backend_library_path;
            /// DDS domain id in [0, 2147483647].
            std::uint32_t domain_id = 0;
        };

        /// One runtime context: the backend, one DDS participant and the nodes created
        /// from it.
        ///
        /// Ownership: a Context is heap allocated and shared (Node and Executor hold a
        /// SharedPtr), so the participant never outlives the objects that use it.
        /// Creation throws RCLError (ASTRA_RCL_RET_NOT_FOUND for a backend that could
        /// not be loaded, ASTRA_RCL_RET_INVALID_STATE when this process already
        /// initialized that backend in another domain, ...).
        ///
        /// Lifetime rules (§3.6):
        ///  - shutdown() finishes every node of the context first, so it always
        ///    succeeds; it is idempotent.
        ///  - After shutdown() the Context object stays alive for its owners but
        ///    is_valid() is false and every operation on its nodes throws.
        ///  - Two contexts of one process are supported as long as they use the same
        ///    domain (astra_rcl keeps one backend instance per process); objects of
        ///    different contexts are rejected by the executor instead of silently
        ///    mixing participants.
        class Context : public std::enable_shared_from_this<Context>
        {
        public:
            using SharedPtr = std::shared_ptr<Context>;

            /// Create and initialize a context; throws RCLError on failure.
            static SharedPtr make_shared(const ContextOptions& options = ContextOptions());

            ~Context();

            Context(const Context&) = delete;
            Context& operator=(const Context&) = delete;

            const ContextOptions& options() const noexcept { return options_; }
            std::uint32_t domain_id() const noexcept { return options_.domain_id; }

            /// True while the astra_rcl context is initialized.
            bool is_valid() const noexcept;

            /// True once shutdown() started. A spinning executor returns on this.
            bool is_shutting_down() const noexcept;

            /// Finish every node of this context, then release the astra_rcl context.
            ///
            /// Idempotent. Also cancels every executor created for this context, so a
            /// thread blocked in Executor::spin() returns instead of waiting for a
            /// participant that no longer exists.
            void shutdown();

            /// The astra_rcl handle. Internal to astra::rclcpp.
            const astra_rcl_context_t* handle() const noexcept { return &handle_; }

            /// Register/unregister a node so that shutdown() can finish it. Internal.
            void register_node(const std::shared_ptr<detail::NodeImpl>& node);
            void unregister_node(detail::NodeImpl* node);

        private:
            Context() = default;

            mutable std::mutex mutex_;
            ContextOptions options_;
            astra_rcl_context_t handle_{};
            bool valid_{false};
            std::atomic<bool> shutting_down_{false};
            std::vector<std::weak_ptr<detail::NodeImpl>> nodes_;
        };

        /// The context init() created, or null when the process is not initialized.
        Context::SharedPtr get_default_context();

        /// Bring up the default context from a command line.
        ///
        /// Recognized options (everything else is ignored, so a user program can pass
        /// its own arguments through):
        ///   --domain-id <id> / -d <id>   DDS domain id
        ///   --backend <name>             backend plugin name
        ///   --backend-lib <path>         explicit backend plugin library
        /// Environment fallback: ASTRA_RMW_LIBRARY_DIR names the directory of the
        /// backend plugin (astra_rcl's documented mechanism).
        ///
        /// Returns false and sets the calling thread's rcl error state when the
        /// context could not be created; a second call while initialized is also false
        /// (ASTRA_RCL_RET_ALREADY_INITIALIZED).
        bool init(int argc, char** argv);

        /// True while init() succeeded and shutdown() was not called.
        bool ok();

        /// Tear the process down: stop every executor, finish every node of the default
        /// context and release it.
        ///
        /// Idempotent; returns false only when a node refuses to finish (which the
        /// implementation prevents by finishing them itself).
        bool shutdown();

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_CONTEXT_HPP_
