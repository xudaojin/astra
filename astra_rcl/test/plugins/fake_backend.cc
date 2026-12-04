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
// A second astra_rmw backend, built only for the astra_rcl tests.
//
// It exists for two reasons (docs/design/astra_rcl.md §6, §7):
//  1. it proves that adding a backend changes nothing inside astra_rcl, since it is
//     loaded through the very same astra_rcl_init_options_t path as Cyclone DDS;
//  2. it delivers samples WITHOUT the type-identity filter, which is the only way
//     to reach the rcl level type guard of astra_rcl_take with a real sample.
//
// No DDS, no threads of its own, no serialization: a topic keyed queue plus one
// condition variable. Diagnostics go through BackendOptions::log_sink only.

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fake_rcl
        {

            class FakeSubscription;
            class FakeGuardCondition;

            Result Fail(ErrorCode code, const char* where, const std::string& detail)
            {
                return Result::Error(code, std::string("fake_rcl: ") + where + ": " + detail);
            }

            /// Everything one initialized backend owns.
            struct Hub
            {
                std::mutex mutex;
                std::condition_variable cv;
                bool initialized{false};
                std::string domain{"0"};
                LogSink sink{};
                std::uint64_t generation{0};
                bool wake_pending{false};
                std::map<std::string, std::vector<FakeSubscription*>> subscribers;
                std::vector<FakeGuardCondition*> guards;

                void NotifyLocked()
                {
                    ++generation;
                    cv.notify_all();
                }

                void Log(int severity, const std::string& message) const
                {
                    if (sink.log != nullptr)
                    {
                        sink.log(sink.user_data, severity, message.c_str());
                    }
                }
            };

            class FakeSubscription final : public Subscription
            {
            public:
                FakeSubscription(std::shared_ptr<Hub> hub, std::string topic, std::string type_name,
                                 std::string schema_hash, Qos qos, std::size_t capacity) :
                    hub_(std::move(hub)), topic_(std::move(topic)), type_name_(std::move(type_name)),
                    schema_hash_(std::move(schema_hash)), qos_(qos), capacity_(capacity)
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    hub_->subscribers[topic_].push_back(this);
                }

                ~FakeSubscription() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    auto entry = hub_->subscribers.find(topic_);
                    if (entry == hub_->subscribers.end())
                    {
                        return;
                    }
                    auto& registered = entry->second;
                    registered.erase(std::remove(registered.begin(), registered.end(), this), registered.end());
                    if (registered.empty())
                    {
                        hub_->subscribers.erase(entry);
                    }
                }

                /// Enqueue without any filtering: the type guard of astra_rcl_take is what the
                /// mismatch test exercises.
                void PushLocked(const SerializedMessage& message)
                {
                    if (queue_.size() >= capacity_)
                    {
                        queue_.pop_front();
                    }
                    queue_.push_back(message);
                }

                bool HasDataLocked() const { return !queue_.empty(); }

                Result Take(SerializedMessage* message, bool* taken, bool* has_more) override
                {
                    if (message == nullptr || taken == nullptr || has_more == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Subscription::Take",
                                    "message, taken and has_more must not be null");
                    }
                    *taken = false;
                    *has_more = false;
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "Subscription::Take", "the backend was shut down");
                    }
                    if (queue_.empty())
                    {
                        return Result::Ok();
                    }
                    *message = std::move(queue_.front());
                    queue_.pop_front();
                    *taken = true;
                    *has_more = !queue_.empty();
                    return Result::Ok();
                }

                std::size_t MatchedPublishers() const override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    std::size_t matched = 0;
                    for (const auto& published : publishers)
                    {
                        if (published.first == topic_)
                        {
                            matched += published.second;
                        }
                    }
                    return matched;
                }

                const std::string& TopicName() const override { return topic_; }
                const std::string& ExpectedTypeName() const override { return type_name_; }
                const std::string& ExpectedSchemaHash() const override { return schema_hash_; }
                const Qos& GetQos() const override { return qos_; }

                /// topic -> number of live publishers, process wide (see FakePublisher).
                static std::map<std::string, std::size_t> publishers;

            private:
                std::shared_ptr<Hub> hub_;
                std::string topic_;
                std::string type_name_;
                std::string schema_hash_;
                Qos qos_;
                std::size_t capacity_;
                std::deque<SerializedMessage> queue_;
            };

            std::map<std::string, std::size_t> FakeSubscription::publishers;

            class FakePublisher final : public Publisher
            {
            public:
                FakePublisher(std::shared_ptr<Hub> hub, std::string topic, std::string type_name,
                              std::string schema_hash, Qos qos) :
                    hub_(std::move(hub)), topic_(std::move(topic)), type_name_(std::move(type_name)),
                    schema_hash_(std::move(schema_hash)), qos_(qos)
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    ++FakeSubscription::publishers[topic_];
                }

                ~FakePublisher() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    auto entry = FakeSubscription::publishers.find(topic_);
                    if (entry != FakeSubscription::publishers.end() && entry->second > 0)
                    {
                        --entry->second;
                        if (entry->second == 0)
                        {
                            FakeSubscription::publishers.erase(entry);
                        }
                    }
                }

                Result Publish(const SerializedMessage& message) override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "Publisher::Publish", "the backend was shut down");
                    }
                    auto entry = hub_->subscribers.find(topic_);
                    if (entry != hub_->subscribers.end())
                    {
                        for (FakeSubscription* subscription : entry->second)
                        {
                            subscription->PushLocked(message);
                        }
                    }
                    hub_->NotifyLocked();
                    return Result::Ok();
                }

                std::size_t MatchedSubscriptions() const override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    auto entry = hub_->subscribers.find(topic_);
                    return entry == hub_->subscribers.end() ? 0 : entry->second.size();
                }

                const std::string& TopicName() const override { return topic_; }
                const Qos& GetQos() const override { return qos_; }

            private:
                std::shared_ptr<Hub> hub_;
                std::string topic_;
                std::string type_name_;
                std::string schema_hash_;
                Qos qos_;
            };

            class FakeGuardCondition final : public GuardCondition
            {
            public:
                explicit FakeGuardCondition(std::shared_ptr<Hub> hub) : hub_(std::move(hub))
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    hub_->guards.push_back(this);
                }

                ~FakeGuardCondition() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    auto& registered = hub_->guards;
                    registered.erase(std::remove(registered.begin(), registered.end(), this), registered.end());
                }

                Result Trigger() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "GuardCondition::Trigger", "the backend was shut down");
                    }
                    triggered_ = true;
                    hub_->NotifyLocked();
                    return Result::Ok();
                }

                bool TakeTrigger() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const bool was_triggered = triggered_;
                    triggered_ = false;
                    return was_triggered;
                }

                bool TriggeredLocked() const { return triggered_; }

            private:
                std::shared_ptr<Hub> hub_;
                bool triggered_{false};
            };

            class FakeWaitSet final : public WaitSet
            {
            public:
                explicit FakeWaitSet(std::shared_ptr<Hub> hub) : hub_(std::move(hub)) {}

                Result AddSubscription(Subscription* subscription) override
                {
                    if (subscription == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "WaitSet::AddSubscription", "the entity is null");
                    }
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "WaitSet::AddSubscription",
                                    "the backend was shut down");
                    }
                    for (const Subscription* registered : subscriptions_)
                    {
                        if (registered == subscription)
                        {
                            return Fail(ErrorCode::kAlreadyExists, "WaitSet::AddSubscription",
                                        "the entity is already registered");
                        }
                    }
                    subscriptions_.push_back(subscription);
                    return Result::Ok();
                }

                Result AddGuardCondition(GuardCondition* guard_condition) override
                {
                    if (guard_condition == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "WaitSet::AddGuardCondition", "the entity is null");
                    }
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "WaitSet::AddGuardCondition",
                                    "the backend was shut down");
                    }
                    for (const GuardCondition* registered : guard_conditions_)
                    {
                        if (registered == guard_condition)
                        {
                            return Fail(ErrorCode::kAlreadyExists, "WaitSet::AddGuardCondition",
                                        "the entity is already registered");
                        }
                    }
                    guard_conditions_.push_back(guard_condition);
                    return Result::Ok();
                }

                Result Wait(std::int64_t timeout_ns, std::size_t* ready_count) override
                {
                    if (ready_count == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "WaitSet::Wait", "ready_count is null");
                    }
                    *ready_count = 0;
                    std::unique_lock<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "WaitSet::Wait", "the backend was shut down");
                    }
                    if (hub_->wake_pending)
                    {
                        hub_->wake_pending = false;
                        return Result::Ok();
                    }
                    if (timeout_ns == 0)
                    {
                        return CollectLocked(ready_count);
                    }
                    if (timeout_ns < 0)
                    {
                        while (true)
                        {
                            const Result ready = CollectLocked(ready_count);
                            if (ready || ready.code != ErrorCode::kTimeout)
                            {
                                return ready;
                            }
                            hub_->cv.wait(lock);
                            if (!hub_->initialized)
                            {
                                return Fail(ErrorCode::kNotInitialized, "WaitSet::Wait", "the backend was shut down");
                            }
                            if (hub_->wake_pending)
                            {
                                hub_->wake_pending = false;
                                return Result::Ok();
                            }
                        }
                    }
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout_ns);
                    while (true)
                    {
                        const Result ready = CollectLocked(ready_count);
                        if (ready || ready.code != ErrorCode::kTimeout)
                        {
                            return ready;
                        }
                        if (hub_->cv.wait_until(lock, deadline) == std::cv_status::timeout)
                        {
                            return CollectLocked(ready_count);
                        }
                        if (!hub_->initialized)
                        {
                            return Fail(ErrorCode::kNotInitialized, "WaitSet::Wait", "the backend was shut down");
                        }
                        if (hub_->wake_pending)
                        {
                            hub_->wake_pending = false;
                            return Result::Ok();
                        }
                    }
                }

                Result Wake() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    hub_->wake_pending = true;
                    hub_->NotifyLocked();
                    return Result::Ok();
                }

            private:
                /// Caller holds hub_->mutex.
                Result CollectLocked(std::size_t* ready_count) const
                {
                    std::size_t ready = 0;
                    for (const Subscription* subscription : subscriptions_)
                    {
                        const auto* typed = dynamic_cast<const FakeSubscription*>(subscription);
                        if (typed != nullptr && typed->HasDataLocked())
                        {
                            ++ready;
                        }
                    }
                    for (const GuardCondition* guard_condition : guard_conditions_)
                    {
                        const auto* typed = dynamic_cast<const FakeGuardCondition*>(guard_condition);
                        if (typed != nullptr && typed->TriggeredLocked())
                        {
                            ++ready;
                        }
                    }
                    if (ready == 0)
                    {
                        return Fail(ErrorCode::kTimeout, "WaitSet::Wait", "the deadline expired with nothing ready");
                    }
                    *ready_count = ready;
                    return Result::Ok();
                }

                std::shared_ptr<Hub> hub_;
                std::vector<Subscription*> subscriptions_;
                std::vector<GuardCondition*> guard_conditions_;
            };

            class FakeParticipant final : public Participant
            {
            public:
                FakeParticipant(std::shared_ptr<Hub> hub, std::string domain) :
                    hub_(std::move(hub)), domain_(std::move(domain))
                {
                }

                Result CreatePublisher(const std::string& topic, const std::string& type_name,
                                       const std::string& schema_hash, const Qos& qos,
                                       std::unique_ptr<Publisher>* out) override
                {
                    if (out == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Participant::CreatePublisher", "out is null");
                    }
                    out->reset();
                    const Result checked = Validate(topic, type_name, schema_hash, qos, "CreatePublisher");
                    if (!checked)
                    {
                        return checked;
                    }
                    {
                        // The entity constructor registers itself and takes the hub lock, so the
                        // initialization check lives in its own scope.
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        if (!hub_->initialized)
                        {
                            return Fail(ErrorCode::kNotInitialized, "Participant::CreatePublisher",
                                        "the backend was shut down");
                        }
                    }
                    *out = std::make_unique<FakePublisher>(hub_, topic, type_name, schema_hash, qos);
                    return Result::Ok();
                }

                Result CreateSubscription(const std::string& topic, const std::string& type_name,
                                          const std::string& schema_hash, const Qos& qos, std::size_t capacity,
                                          std::unique_ptr<Subscription>* out) override
                {
                    if (out == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Participant::CreateSubscription", "out is null");
                    }
                    out->reset();
                    const Result checked = Validate(topic, type_name, schema_hash, qos, "CreateSubscription");
                    if (!checked)
                    {
                        return checked;
                    }
                    if (capacity == 0)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Participant::CreateSubscription",
                                    "capacity must be at least 1");
                    }
                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        if (!hub_->initialized)
                        {
                            return Fail(ErrorCode::kNotInitialized, "Participant::CreateSubscription",
                                        "the backend was shut down");
                        }
                    }
                    *out = std::make_unique<FakeSubscription>(hub_, topic, type_name, schema_hash, qos, capacity);
                    return Result::Ok();
                }

                Result CreateWaitSet(std::unique_ptr<WaitSet>* out) override
                {
                    if (out == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Participant::CreateWaitSet", "out is null");
                    }
                    out->reset();
                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        if (!hub_->initialized)
                        {
                            return Fail(ErrorCode::kNotInitialized, "Participant::CreateWaitSet",
                                        "the backend was shut down");
                        }
                    }
                    *out = std::make_unique<FakeWaitSet>(hub_);
                    return Result::Ok();
                }

                Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) override
                {
                    if (out == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Participant::CreateGuardCondition", "out is null");
                    }
                    out->reset();
                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        if (!hub_->initialized)
                        {
                            return Fail(ErrorCode::kNotInitialized, "Participant::CreateGuardCondition",
                                        "the backend was shut down");
                        }
                    }
                    *out = std::make_unique<FakeGuardCondition>(hub_);
                    return Result::Ok();
                }

                Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const override
                {
                    if (out == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Participant::GetTopicNamesAndTypes", "out is null");
                    }
                    out->clear();
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    for (const auto& entry : hub_->subscribers)
                    {
                        TopicNameAndType topic;
                        topic.name = entry.first;
                        out->push_back(std::move(topic));
                    }
                    return Result::Ok();
                }

                const std::string& Domain() const override { return domain_; }

            private:
                Result Validate(const std::string& topic, const std::string& type_name, const std::string& schema_hash,
                                const Qos& qos, const char* where) const
                {
                    if (topic.empty())
                    {
                        return Fail(ErrorCode::kInvalidArgument, where, "the topic is empty");
                    }
                    if (type_name.empty() || schema_hash.empty())
                    {
                        return Fail(ErrorCode::kInvalidArgument, where, "the type identity is empty");
                    }
                    std::string reason;
                    if (!IsValid(qos, &reason))
                    {
                        return Fail(ErrorCode::kInvalidArgument, where, "invalid qos: " + reason);
                    }
                    return Result::Ok();
                }

                std::shared_ptr<Hub> hub_;
                std::string domain_;
            };

            class FakeBackend final : public Backend
            {
            public:
                const char* Name() const override { return "fake"; }

                Result Init(const BackendOptions& options) override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (hub_->initialized)
                    {
                        return Result::Ok();
                    }
                    if (options.domain.empty())
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Backend::Init", "the domain is empty");
                    }
                    hub_->domain = options.domain;
                    hub_->sink = options.log_sink;
                    hub_->initialized = true;
                    return Result::Ok();
                }

                Result Shutdown() override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Result::Ok();
                    }
                    hub_->initialized = false;
                    // Release every blocked wait: a shut down backend may not keep a waiter.
                    hub_->NotifyLocked();
                    hub_->subscribers.clear();
                    hub_->guards.clear();
                    return Result::Ok();
                }

                Result CreateParticipant(std::unique_ptr<Participant>* out) override
                {
                    if (out == nullptr)
                    {
                        return Fail(ErrorCode::kInvalidArgument, "Backend::CreateParticipant", "out is null");
                    }
                    out->reset();
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!hub_->initialized)
                    {
                        return Fail(ErrorCode::kNotInitialized, "Backend::CreateParticipant",
                                    "the backend is not initialized");
                    }
                    *out = std::make_unique<FakeParticipant>(hub_, hub_->domain);
                    return Result::Ok();
                }

                bool IsInitialized() const override
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    return hub_->initialized;
                }

            private:
                std::shared_ptr<Hub> hub_{std::make_shared<Hub>()};
            };

        } // namespace fake_rcl
    } // namespace rmw
} // namespace astra

extern "C" {

#if defined(__GNUC__) || defined(__clang__)
#define ASTRA_RCL_TEST_PLUGIN_EXPORT __attribute__((visibility("default")))
#else
#define ASTRA_RCL_TEST_PLUGIN_EXPORT
#endif

ASTRA_RCL_TEST_PLUGIN_EXPORT astra::rmw::Backend* astra_rmw_backend_create(void)
{
    return new astra::rmw::fake_rcl::FakeBackend();
}

ASTRA_RCL_TEST_PLUGIN_EXPORT void astra_rmw_backend_destroy(astra::rmw::Backend* backend) { delete backend; }

ASTRA_RCL_TEST_PLUGIN_EXPORT std::uint32_t astra_rmw_backend_abi_version(void)
{
    return astra::rmw::kBackendAbiVersion;
}

#undef ASTRA_RCL_TEST_PLUGIN_EXPORT

} // extern "C"