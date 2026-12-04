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
#include "astra/rclcpp/intra_process_manager.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>

#include "astra/rclcpp/qos.hpp"

#ifndef ASTRA_RCLCPP_ENABLE_INTRAPROCESS
#define ASTRA_RCLCPP_ENABLE_INTRAPROCESS 1
#endif

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// Bound of a keep-all in-process mailbox. The transport bounds a keep-all
            /// reader by the vendor resource limits; in-process there is no vendor, so the
            /// module picks a number and documents it (docs/design/astra_rclcpp.md §3.3).
            constexpr std::size_t kKeepAllCapacity = 1024;

        } // namespace

        std::size_t IntraProcessKeyHash::operator()(const IntraProcessKey& key) const noexcept
        {
            std::size_t seed = std::hash<const void*>{}(key.context);
            const auto mix = [&seed](const std::string& text)
            {
                const std::size_t value = std::hash<std::string>{}(text);
                seed ^= value + 0x9e3779b9U + (seed << 6U) + (seed >> 2U);
            };
            mix(key.topic);
            mix(key.type_name);
            mix(key.schema_hash);
            return seed;
        }

        IntraProcessSubscriber::IntraProcessSubscriber(IntraProcessKey key, astra_rcl_qos_t qos, std::size_t depth,
                                                       bool keep_all) :
            key_(std::move(key)), qos_(qos), capacity_(keep_all ? kKeepAllCapacity : std::max<std::size_t>(1, depth))
        {
        }

        void IntraProcessSubscriber::push(std::shared_ptr<const void> message)
        {
            if (!message)
            {
                return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (queue_.size() >= capacity_)
            {
                queue_.pop_front();
                ++dropped_;
            }
            queue_.push_back(std::move(message));
        }

        bool IntraProcessSubscriber::take(std::shared_ptr<const void>* message)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (queue_.empty())
            {
                return false;
            }
            *message = std::move(queue_.front());
            queue_.pop_front();
            return true;
        }

        std::size_t IntraProcessSubscriber::queued() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return queue_.size();
        }

        std::uint64_t IntraProcessSubscriber::dropped() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return dropped_;
        }

        IntraProcessManager& IntraProcessManager::instance()
        {
            static IntraProcessManager manager;
            return manager;
        }

        IntraProcessManager::~IntraProcessManager() = default;

        bool IntraProcessManager::enabled() noexcept { return ASTRA_RCLCPP_ENABLE_INTRAPROCESS != 0; }

        void IntraProcessManager::add_subscriber(const std::shared_ptr<IntraProcessSubscriber>& subscriber)
        {
            if (!subscriber || !enabled())
            {
                return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            std::vector<std::weak_ptr<IntraProcessSubscriber>>& entries = subscribers_[subscriber->key()];
            for (const std::weak_ptr<IntraProcessSubscriber>& entry : entries)
            {
                if (entry.lock() == subscriber)
                {
                    return;
                }
            }
            entries.push_back(subscriber);
        }

        void IntraProcessManager::remove_subscriber(IntraProcessSubscriber* subscriber)
        {
            if (subscriber == nullptr)
            {
                return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            auto found = subscribers_.find(subscriber->key());
            if (found == subscribers_.end())
            {
                return;
            }
            std::vector<std::weak_ptr<IntraProcessSubscriber>>& entries = found->second;
            for (auto entry = entries.begin(); entry != entries.end();)
            {
                std::shared_ptr<IntraProcessSubscriber> live = entry->lock();
                if (!live || live.get() == subscriber)
                {
                    entry = entries.erase(entry);
                }
                else
                {
                    ++entry;
                }
            }
            if (entries.empty())
            {
                subscribers_.erase(found);
            }
        }

        std::size_t IntraProcessManager::matching_subscribers(const IntraProcessKey& key,
                                                              const astra_rcl_qos_t& qos) const
        {
            if (!enabled())
            {
                return 0;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = subscribers_.find(key);
            if (found == subscribers_.end())
            {
                return 0;
            }
            std::size_t matching = 0;
            for (const std::weak_ptr<IntraProcessSubscriber>& entry : found->second)
            {
                const std::shared_ptr<IntraProcessSubscriber> subscriber = entry.lock();
                if (subscriber && QosOfferedMatchesRequested(qos, subscriber->qos()))
                {
                    ++matching;
                }
            }
            return matching;
        }

        std::size_t IntraProcessManager::deliver(const IntraProcessKey& key, const astra_rcl_qos_t& qos,
                                                 std::shared_ptr<const void> message)
        {
            if (!message || !enabled())
            {
                return 0;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = subscribers_.find(key);
            if (found == subscribers_.end())
            {
                return 0;
            }
            std::vector<std::weak_ptr<IntraProcessSubscriber>>& entries = found->second;
            std::size_t delivered = 0;
            for (auto entry = entries.begin(); entry != entries.end();)
            {
                const std::shared_ptr<IntraProcessSubscriber> subscriber = entry->lock();
                if (!subscriber)
                {
                    entry = entries.erase(entry);
                    continue;
                }
                ++entry;
                if (!QosOfferedMatchesRequested(qos, subscriber->qos()))
                {
                    continue;
                }
                subscriber->push(message);
                ++delivered;
            }
            if (entries.empty())
            {
                subscribers_.erase(found);
            }
            if (delivered > 0)
            {
                TriggerWakeupsLocked();
            }
            return delivered;
        }

        void IntraProcessManager::add_wakeup(astra_rcl_guard_condition_t* guard)
        {
            if (guard == nullptr)
            {
                return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            for (astra_rcl_guard_condition_t* registered : wakeups_)
            {
                if (registered == guard)
                {
                    return;
                }
            }
            wakeups_.push_back(guard);
        }

        void IntraProcessManager::remove_wakeup(astra_rcl_guard_condition_t* guard)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto it = wakeups_.begin(); it != wakeups_.end(); ++it)
            {
                if (*it == guard)
                {
                    wakeups_.erase(it);
                    return;
                }
            }
        }

        std::size_t IntraProcessManager::subscriber_count() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::size_t live = 0;
            for (const auto& entry : subscribers_)
            {
                for (const std::weak_ptr<IntraProcessSubscriber>& subscriber : entry.second)
                {
                    if (!subscriber.expired())
                    {
                        ++live;
                    }
                }
            }
            return live;
        }

        void IntraProcessManager::TriggerWakeupsLocked() noexcept
        {
            for (astra_rcl_guard_condition_t* guard : wakeups_)
            {
                static_cast<void>(astra_rcl_guard_condition_trigger(guard));
            }
        }

    } // namespace rclcpp
} // namespace astra
