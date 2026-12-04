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
#include "astra/rclcpp/detail/shutdown_state.hpp"

#include <mutex>
#include <vector>

#include "astra/rclcpp/executor.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {
            namespace
            {

                struct Registry
                {
                    std::mutex mutex;
                    std::vector<Executor*> executors;
                };

                Registry& GetRegistry()
                {
                    static Registry registry;
                    return registry;
                }

                std::atomic<bool>& GetFlag()
                {
                    static std::atomic<bool> requested{false};
                    return requested;
                }

            } // namespace

            void register_executor(Executor* executor)
            {
                Registry& registry = GetRegistry();
                std::lock_guard<std::mutex> lock(registry.mutex);
                for (Executor* registered : registry.executors)
                {
                    if (registered == executor)
                    {
                        return;
                    }
                }
                registry.executors.push_back(executor);
            }

            void unregister_executor(Executor* executor)
            {
                Registry& registry = GetRegistry();
                std::lock_guard<std::mutex> lock(registry.mutex);
                for (auto it = registry.executors.begin(); it != registry.executors.end(); ++it)
                {
                    if (*it == executor)
                    {
                        registry.executors.erase(it);
                        return;
                    }
                }
            }

            void request_stop_all()
            {
                std::vector<Executor*> executors;
                {
                    Registry& registry = GetRegistry();
                    std::lock_guard<std::mutex> lock(registry.mutex);
                    executors = registry.executors;
                }
                // cancel() is called without the registry lock: it triggers a guard condition,
                // which must never run under a lock a destructor needs.
                for (Executor* executor : executors)
                {
                    executor->cancel();
                }
            }

            void request_stop_for(const Context* context)
            {
                std::vector<Executor*> executors;
                {
                    Registry& registry = GetRegistry();
                    std::lock_guard<std::mutex> lock(registry.mutex);
                    for (Executor* executor : registry.executors)
                    {
                        if (executor->context().get() == context)
                        {
                            executors.push_back(executor);
                        }
                    }
                }
                for (Executor* executor : executors)
                {
                    executor->cancel();
                }
            }

            bool shutdown_requested() noexcept { return GetFlag().load(std::memory_order_acquire); }

            void set_shutdown_requested() noexcept { GetFlag().store(true, std::memory_order_release); }

            void reset_shutdown_requested() noexcept { GetFlag().store(false, std::memory_order_release); }

        } // namespace detail
    } // namespace rclcpp
} // namespace astra
