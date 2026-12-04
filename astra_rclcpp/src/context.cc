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
#include "astra/rclcpp/context.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "astra/logging/alog.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rclcpp/detail/node_impl.hpp"
#include "astra/rclcpp/detail/shutdown_state.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/rcutils/error_handling.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// The default context of init(), and the mutex that makes creating it and
            /// tearing it down atomic with respect to a second init().
            struct DefaultContextSlot
            {
                std::mutex mutex;
                Context::SharedPtr context;
            };

            DefaultContextSlot& Slot()
            {
                static DefaultContextSlot slot;
                return slot;
            }

            std::uint32_t ParseDomainId(const char* text, bool* ok)
            {
                if (text == nullptr || text[0] == '\0')
                {
                    *ok = false;
                    return 0;
                }
                char* end = nullptr;
                const unsigned long value = std::strtoul(text, &end, 10);
                if (end == nullptr || *end != '\0' || value > 2147483647UL)
                {
                    *ok = false;
                    return 0;
                }
                *ok = true;
                return static_cast<std::uint32_t>(value);
            }

        } // namespace

        Context::SharedPtr Context::make_shared(const ContextOptions& options)
        {
            Context::SharedPtr context(new Context());
            context->options_ = options;

            astra_rcl_init_options_t init_options;
            const astra_rcl_ret_t prepared = astra_rcl_init_options_init(&init_options);
            if (prepared != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(prepared, "init_options_init");
            }
            // init copies every field, so pointing at the members of options_ is safe.
            init_options.backend_name =
                context->options_.backend_name.empty() ? nullptr : context->options_.backend_name.c_str();
            init_options.backend_library_path = context->options_.backend_library_path.empty()
                ? nullptr
                : context->options_.backend_library_path.c_str();
            init_options.domain_id = context->options_.domain_id;

            const astra_rcl_ret_t initialized = astra_rcl_init_context(&context->handle_, &init_options);
            if (initialized != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(initialized, "init_context (domain " + std::to_string(options.domain_id) + ")");
            }
            context->valid_ = true;
            return context;
        }

        Context::~Context()
        {
            if (is_valid())
            {
                shutdown();
            }
        }

        bool Context::is_valid() const noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return valid_;
        }

        bool Context::is_shutting_down() const noexcept { return shutting_down_.load(std::memory_order_acquire); }

        void Context::shutdown()
        {
            if (shutting_down_.exchange(true, std::memory_order_acq_rel))
            {
                return;
            }
            // Wake every executor of this context first: a thread blocked in astra_rcl_wait
            // must return before the participant it waits on disappears.
            detail::request_stop_for(this);

            std::vector<std::shared_ptr<detail::NodeImpl>> nodes;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (const std::weak_ptr<detail::NodeImpl>& weak : nodes_)
                {
                    if (std::shared_ptr<detail::NodeImpl> node = weak.lock())
                    {
                        nodes.push_back(std::move(node));
                    }
                }
                nodes_.clear();
            }
            // Outside the lock: finishing a node emits backend diagnostics, which come back
            // through the LogSink.
            for (const std::shared_ptr<detail::NodeImpl>& node : nodes)
            {
                node->shutdown();
            }

            std::lock_guard<std::mutex> lock(mutex_);
            if (!valid_)
            {
                return;
            }
            const astra_rcl_ret_t shutdown_result = astra_rcl_shutdown_context(&handle_);
            if (shutdown_result == ASTRA_RCL_RET_OK)
            {
                valid_ = false;
                return;
            }
            // A node created outside this context's registry (impossible through the public
            // API) would land here. Keep the handle usable so a later call can retry.
            ALOGW << "astra_rclcpp: context shutdown failed: " << astra_rcl_ret_to_string(shutdown_result) << " ("
                  << last_error_message() << ")";
        }

        void Context::register_node(const std::shared_ptr<detail::NodeImpl>& node)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            nodes_.push_back(node);
        }

        void Context::unregister_node(detail::NodeImpl* node)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto it = nodes_.begin(); it != nodes_.end(); ++it)
            {
                std::shared_ptr<detail::NodeImpl> registered = it->lock();
                if (!registered || registered.get() == node)
                {
                    nodes_.erase(it);
                    return;
                }
            }
        }

        Context::SharedPtr get_default_context()
        {
            DefaultContextSlot& slot = Slot();
            std::lock_guard<std::mutex> lock(slot.mutex);
            return slot.context;
        }

        bool init(int argc, char** argv)
        {
            DefaultContextSlot& slot = Slot();
            std::lock_guard<std::mutex> lock(slot.mutex);
            if (slot.context)
            {
                astra_rcutils_set_error_state("astra_rclcpp: init: the process is already initialized");
                return false;
            }

            ContextOptions options;
            for (int index = 1; index < argc; ++index)
            {
                const char* argument = argv[index];
                if (argument == nullptr)
                {
                    continue;
                }
                const bool has_value = (index + 1) < argc;
                if ((std::strcmp(argument, "--domain-id") == 0 || std::strcmp(argument, "-d") == 0) && has_value)
                {
                    bool parsed = false;
                    options.domain_id = ParseDomainId(argv[++index], &parsed);
                    if (!parsed)
                    {
                        astra_rcutils_set_error_state("astra_rclcpp: init: --domain-id expects an integer in "
                                                      "[0, 2147483647]");
                        return false;
                    }
                }
                else if (std::strcmp(argument, "--backend") == 0 && has_value)
                {
                    options.backend_name = argv[++index];
                }
                else if (std::strcmp(argument, "--backend-lib") == 0 && has_value)
                {
                    options.backend_library_path = argv[++index];
                }
            }

            try
            {
                slot.context = Context::make_shared(options);
            }
            catch (const std::exception& failure)
            {
                astra_rcutils_set_error_state("astra_rclcpp: init: %s", failure.what());
                return false;
            }
            detail::reset_shutdown_requested();
            return true;
        }

        bool ok()
        {
            if (detail::shutdown_requested())
            {
                return false;
            }
            return get_default_context() != nullptr;
        }

        bool shutdown()
        {
            Context::SharedPtr context;
            {
                DefaultContextSlot& slot = Slot();
                std::lock_guard<std::mutex> lock(slot.mutex);
                context = slot.context;
                slot.context.reset();
            }
            detail::set_shutdown_requested();
            detail::request_stop_all();
            if (context)
            {
                context->shutdown();
            }
            return true;
        }

    } // namespace rclcpp
} // namespace astra
