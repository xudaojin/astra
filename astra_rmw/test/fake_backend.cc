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
#include "test/fake_backend.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/log_sink.hpp"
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
        namespace fake
        {
            namespace
            {

                const char* const kPrefix = "astra_rmw: fake_backend: ";
                constexpr int kLevelWarning = 2;

                /// A process unique guid for a participant or an endpoint. The reference
                /// backend has one domain per process, so a counter is enough to satisfy
                /// "domain unique" (ParticipantInfo::guid).
                std::string NextGuid(const char* kind)
                {
                    static std::atomic<std::uint64_t> counter{0};
                    return std::string(kind) + std::to_string(++counter);
                }

                Result MakeError(ErrorCode code, const std::string& message) { return Result::Error(code, message); }

                Result InvalidArgument(const std::string& where, const std::string& detail)
                {
                    return MakeError(ErrorCode::kInvalidArgument, std::string(kPrefix) + where + ": " + detail);
                }

                Result NotInitialized(const std::string& where, const std::string& detail)
                {
                    return MakeError(ErrorCode::kNotInitialized, std::string(kPrefix) + where + ": " + detail);
                }

                /// One participant's liveness, shared with every entity it created.
                ///
                /// Destroying the participant flips it and wakes every wait set; a surviving
                /// entity then reports kNotInitialized instead of touching freed memory.
                struct LifeToken
                {
                    std::atomic<bool> alive{true};
                };

                class FakePublisher;
                class FakeSubscription;
                class FakeWaitSet;

                /// State shared by one FakeBackend and everything created from it.
                ///
                /// One mutex guards all of it, including the condition variables of the wait
                /// sets: a publisher (holding the mutex) can wake a waiter without taking a
                /// second lock, so there is no lock ordering to get wrong.
                struct Hub
                {
                    mutable std::mutex mutex;
                    std::string domain{"0"};
                    LogSink log_sink{};
                    bool initialized{false};
                    /// Guids of the participants that are alive right now.
                    std::set<std::string> participants;
                    std::vector<FakeSubscription*> subscriptions;
                    std::vector<FakePublisher*> publishers;
                    std::vector<FakeWaitSet*> wait_sets;
                    /// Topics whose schema mismatch was already reported (once, never spam:
                    /// docs/02-wire-protocol.md §3).
                    std::set<std::string> warned_topics;
                    std::size_t dropped_samples{0};
                };

                /// Refuse a topic/type identity a backend cannot act on.
                Result CheckIdentity(const std::string& where, const std::string& topic, const std::string& type_name,
                                     const std::string& schema_hash)
                {
                    if (topic.empty())
                    {
                        return InvalidArgument(where, "'topic' must not be empty");
                    }
                    if (type_name.empty())
                    {
                        return InvalidArgument(where, "'type_name' must not be empty");
                    }
                    if (schema_hash.empty())
                    {
                        return InvalidArgument(where, "'schema_hash' must not be empty");
                    }
                    return Result::Ok();
                }

                Result CheckQos(const std::string& where, const Qos& qos)
                {
                    std::string error;
                    if (!IsValid(qos, &error))
                    {
                        return InvalidArgument(where, "invalid QoS: " + error);
                    }
                    return Result::Ok();
                }

                class FakeSubscription final : public Subscription
                {
                public:
                    FakeSubscription(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life, std::string topic,
                                     std::string type_name, std::string schema_hash, Qos qos, std::size_t capacity);
                    ~FakeSubscription() override;

                    Result Take(SerializedMessage* message, bool* taken, bool* has_more) override;
                    std::size_t MatchedPublishers() const override;
                    const std::string& TopicName() const override { return topic_; }
                    const std::string& ExpectedTypeName() const override { return type_name_; }
                    const std::string& ExpectedSchemaHash() const override { return schema_hash_; }
                    const Qos& GetQos() const override { return qos_; }

                    // Accessors and mutators below require hub_->mutex to be held by the caller.
                    bool EmptyLocked() const { return queue_.empty(); }
                    void PushLocked(const SerializedMessage& message);
                    const std::string& TopicLocked() const { return topic_; }
                    const std::string& TypeNameLocked() const { return type_name_; }
                    const std::string& SchemaHashLocked() const { return schema_hash_; }
                    const std::string& GuidLocked() const { return guid_; }

                private:
                    std::shared_ptr<Hub> hub_;
                    std::shared_ptr<LifeToken> life_;
                    std::string topic_;
                    std::string type_name_;
                    std::string schema_hash_;
                    std::string guid_;
                    Qos qos_;
                    std::size_t capacity_;
                    std::deque<SerializedMessage> queue_;
                };

                class FakeGuardCondition final : public GuardCondition
                {
                public:
                    FakeGuardCondition(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life);
                    ~FakeGuardCondition() override;

                    Result Trigger() override;
                    bool TakeTrigger() override;

                    /// Requires hub_->mutex.
                    bool TriggeredLocked() const { return triggered_; }

                private:
                    std::shared_ptr<Hub> hub_;
                    std::shared_ptr<LifeToken> life_;
                    bool triggered_{false};
                };

                class FakeWaitSet final : public WaitSet
                {
                public:
                    FakeWaitSet(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life);
                    ~FakeWaitSet() override;

                    Result AddSubscription(Subscription* subscription) override;
                    Result AddGuardCondition(GuardCondition* guard_condition) override;
                    Result Wait(std::int64_t timeout_ns, std::size_t* ready_count) override;
                    Result Wake() override;

                    /// Requires hub_->mutex.
                    void NotifyLocked() { condition_.notify_all(); }
                    /// Requires hub_->mutex; called from the destructor of the watched entity.
                    void ForgetSubscriptionLocked(const Subscription* subscription);
                    void ForgetGuardConditionLocked(const GuardCondition* guard_condition);

                private:
                    bool ReadyLocked() const;
                    std::size_t CountReadyLocked() const;

                    std::shared_ptr<Hub> hub_;
                    std::shared_ptr<LifeToken> life_;
                    std::condition_variable condition_;
                    bool wake_requested_{false};
                    std::vector<Subscription*> subscriptions_;
                    std::vector<GuardCondition*> guard_conditions_;
                };

                class FakePublisher final : public Publisher
                {
                public:
                    FakePublisher(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life, std::string topic,
                                  std::string type_name, std::string schema_hash, Qos qos);
                    ~FakePublisher() override;

                    Result Publish(const SerializedMessage& message) override;
                    std::size_t MatchedSubscriptions() const override;
                    const std::string& TopicName() const override { return topic_; }
                    const Qos& GetQos() const override { return qos_; }

                    /// Requires hub_->mutex.
                    const std::string& TypeNameLocked() const { return type_name_; }
                    const std::string& SchemaHashLocked() const { return schema_hash_; }
                    const std::string& GuidLocked() const { return guid_; }

                private:
                    std::shared_ptr<Hub> hub_;
                    std::shared_ptr<LifeToken> life_;
                    std::string topic_;
                    std::string type_name_;
                    std::string schema_hash_;
                    std::string guid_;
                    Qos qos_;
                };

                class FakeParticipant final : public Participant
                {
                public:
                    FakeParticipant(std::shared_ptr<Hub> hub, std::string domain);
                    ~FakeParticipant() override;

                    Result CreatePublisher(const std::string& topic, const std::string& type_name,
                                           const std::string& schema_hash, const Qos& qos,
                                           std::unique_ptr<Publisher>* out) override;
                    Result CreateSubscription(const std::string& topic, const std::string& type_name,
                                              const std::string& schema_hash, const Qos& qos, std::size_t capacity,
                                              std::unique_ptr<Subscription>* out) override;
                    Result CreateWaitSet(std::unique_ptr<WaitSet>* out) override;
                    Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) override;
                    Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const override;
                    const std::string& Domain() const override { return domain_; }
                    Result CountEndpoints(const std::string& topic, EndpointCounts* counts) const override;
                    Result GetParticipants(std::vector<ParticipantInfo>* out) const override;
                    Result GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const override;

                    /// The same guid this participant registered in the hub.
                    const std::string& Guid() const { return guid_; }

                private:
                    /// Requires hub_->mutex.
                    Result CheckUsable(const std::string& where) const;

                    std::shared_ptr<Hub> hub_;
                    std::shared_ptr<LifeToken> life_;
                    std::string domain_;
                    std::string guid_;
                };

                // --- FakeSubscription -------------------------------------------------------

                FakeSubscription::FakeSubscription(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life,
                                                   std::string topic, std::string type_name, std::string schema_hash,
                                                   Qos qos, std::size_t capacity) :
                    hub_(std::move(hub)), life_(std::move(life)), topic_(std::move(topic)),
                    type_name_(std::move(type_name)), schema_hash_(std::move(schema_hash)),
                    guid_(NextGuid("fake-reader-")), qos_(qos), capacity_(capacity)
                {
                }

                FakeSubscription::~FakeSubscription()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    for (auto it = hub_->subscriptions.begin(); it != hub_->subscriptions.end(); ++it)
                    {
                        if (*it == this)
                        {
                            hub_->subscriptions.erase(it);
                            break;
                        }
                    }
                    for (FakeWaitSet* wait_set : hub_->wait_sets)
                    {
                        wait_set->ForgetSubscriptionLocked(this);
                    }
                }

                void FakeSubscription::PushLocked(const SerializedMessage& message)
                {
                    if (queue_.size() >= capacity_)
                    {
                        queue_.pop_front();
                    }
                    queue_.push_back(message);
                }

                Result FakeSubscription::Take(SerializedMessage* message, bool* taken, bool* has_more)
                {
                    if (taken != nullptr)
                    {
                        *taken = false;
                    }
                    if (has_more != nullptr)
                    {
                        *has_more = false;
                    }
                    if (message == nullptr || taken == nullptr || has_more == nullptr)
                    {
                        return InvalidArgument("Subscription::Take",
                                               "'message', 'taken' and 'has_more' must not be null");
                    }

                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return NotInitialized("Subscription::Take", "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("Subscription::Take", "the backend was shut down");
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

                std::size_t FakeSubscription::MatchedPublishers() const
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    std::size_t count = 0;
                    for (const FakePublisher* publisher : hub_->publishers)
                    {
                        if (publisher->TopicName() == topic_ && publisher->TypeNameLocked() == type_name_ &&
                            publisher->SchemaHashLocked() == schema_hash_)
                        {
                            ++count;
                        }
                    }
                    return count;
                }

                // --- FakeGuardCondition -----------------------------------------------------

                FakeGuardCondition::FakeGuardCondition(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life) :
                    hub_(std::move(hub)), life_(std::move(life))
                {
                }

                FakeGuardCondition::~FakeGuardCondition()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    for (FakeWaitSet* wait_set : hub_->wait_sets)
                    {
                        wait_set->ForgetGuardConditionLocked(this);
                    }
                }

                Result FakeGuardCondition::Trigger()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return NotInitialized("GuardCondition::Trigger", "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("GuardCondition::Trigger", "the backend was shut down");
                    }
                    triggered_ = true;
                    for (FakeWaitSet* wait_set : hub_->wait_sets)
                    {
                        wait_set->NotifyLocked();
                    }
                    return Result::Ok();
                }

                bool FakeGuardCondition::TakeTrigger()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return false;
                    }
                    const bool was_triggered = triggered_;
                    triggered_ = false;
                    return was_triggered;
                }

                // --- FakeWaitSet ------------------------------------------------------------

                FakeWaitSet::FakeWaitSet(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life) :
                    hub_(std::move(hub)), life_(std::move(life))
                {
                }

                FakeWaitSet::~FakeWaitSet()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    for (auto it = hub_->wait_sets.begin(); it != hub_->wait_sets.end(); ++it)
                    {
                        if (*it == this)
                        {
                            hub_->wait_sets.erase(it);
                            break;
                        }
                    }
                }

                void FakeWaitSet::ForgetSubscriptionLocked(const Subscription* subscription)
                {
                    for (auto it = subscriptions_.begin(); it != subscriptions_.end(); ++it)
                    {
                        if (*it == subscription)
                        {
                            subscriptions_.erase(it);
                            return;
                        }
                    }
                }

                void FakeWaitSet::ForgetGuardConditionLocked(const GuardCondition* guard_condition)
                {
                    for (auto it = guard_conditions_.begin(); it != guard_conditions_.end(); ++it)
                    {
                        if (*it == guard_condition)
                        {
                            guard_conditions_.erase(it);
                            return;
                        }
                    }
                }

                Result FakeWaitSet::AddSubscription(Subscription* subscription)
                {
                    if (subscription == nullptr)
                    {
                        return InvalidArgument("WaitSet::AddSubscription", "'subscription' must not be null");
                    }
                    if (dynamic_cast<FakeSubscription*>(subscription) == nullptr)
                    {
                        return InvalidArgument("WaitSet::AddSubscription",
                                               "the subscription was not created by this backend");
                    }

                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return NotInitialized("WaitSet::AddSubscription", "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("WaitSet::AddSubscription", "the backend was shut down");
                    }
                    for (const Subscription* registered : subscriptions_)
                    {
                        if (registered == subscription)
                        {
                            return MakeError(ErrorCode::kAlreadyExists,
                                             std::string(kPrefix) +
                                                 "WaitSet::AddSubscription: the subscription is "
                                                 "already registered");
                        }
                    }
                    subscriptions_.push_back(subscription);
                    return Result::Ok();
                }

                Result FakeWaitSet::AddGuardCondition(GuardCondition* guard_condition)
                {
                    if (guard_condition == nullptr)
                    {
                        return InvalidArgument("WaitSet::AddGuardCondition", "'guard_condition' must not be null");
                    }
                    if (dynamic_cast<FakeGuardCondition*>(guard_condition) == nullptr)
                    {
                        return InvalidArgument("WaitSet::AddGuardCondition",
                                               "the guard condition was not created by this backend");
                    }

                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return NotInitialized("WaitSet::AddGuardCondition", "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("WaitSet::AddGuardCondition", "the backend was shut down");
                    }
                    for (const GuardCondition* registered : guard_conditions_)
                    {
                        if (registered == guard_condition)
                        {
                            return MakeError(ErrorCode::kAlreadyExists,
                                             std::string(kPrefix) +
                                                 "WaitSet::AddGuardCondition: the guard condition is "
                                                 "already registered");
                        }
                    }
                    guard_conditions_.push_back(guard_condition);
                    return Result::Ok();
                }

                bool FakeWaitSet::ReadyLocked() const
                {
                    return wake_requested_ || !life_->alive || !hub_->initialized || CountReadyLocked() > 0;
                }

                std::size_t FakeWaitSet::CountReadyLocked() const
                {
                    std::size_t count = 0;
                    for (const Subscription* subscription : subscriptions_)
                    {
                        // Registration only accepts FakeSubscription (see AddSubscription).
                        const auto* fake = static_cast<const FakeSubscription*>(subscription);
                        if (!fake->EmptyLocked())
                        {
                            ++count;
                        }
                    }
                    for (const GuardCondition* guard_condition : guard_conditions_)
                    {
                        const auto* fake = static_cast<const FakeGuardCondition*>(guard_condition);
                        if (fake->TriggeredLocked())
                        {
                            ++count;
                        }
                    }
                    return count;
                }

                Result FakeWaitSet::Wait(std::int64_t timeout_ns, std::size_t* ready_count)
                {
                    if (ready_count == nullptr)
                    {
                        return InvalidArgument("WaitSet::Wait", "'ready_count' must not be null");
                    }
                    *ready_count = 0;

                    std::unique_lock<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return NotInitialized("WaitSet::Wait", "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("WaitSet::Wait", "the backend was shut down");
                    }

                    const auto is_ready = [this]() { return ReadyLocked(); };
                    if (timeout_ns < 0)
                    {
                        condition_.wait(lock, is_ready);
                    }
                    else if (!ReadyLocked())
                    {
                        const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout_ns);
                        if (!condition_.wait_until(lock, deadline, is_ready))
                        {
                            return MakeError(ErrorCode::kTimeout,
                                             std::string(kPrefix) + "WaitSet::Wait: nothing became ready within " +
                                                 std::to_string(timeout_ns) + " ns");
                        }
                    }

                    if (!life_->alive)
                    {
                        return NotInitialized("WaitSet::Wait", "the participant was destroyed while waiting");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("WaitSet::Wait", "the backend was shut down while waiting");
                    }
                    wake_requested_ = false;
                    *ready_count = CountReadyLocked();
                    return Result::Ok();
                }

                Result FakeWaitSet::Wake()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    if (!life_->alive)
                    {
                        return NotInitialized("WaitSet::Wake", "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized("WaitSet::Wake", "the backend was shut down");
                    }
                    wake_requested_ = true;
                    condition_.notify_all();
                    return Result::Ok();
                }

                // --- FakePublisher ----------------------------------------------------------

                FakePublisher::FakePublisher(std::shared_ptr<Hub> hub, std::shared_ptr<LifeToken> life,
                                             std::string topic, std::string type_name, std::string schema_hash,
                                             Qos qos) :
                    hub_(std::move(hub)), life_(std::move(life)), topic_(std::move(topic)),
                    type_name_(std::move(type_name)), schema_hash_(std::move(schema_hash)),
                    guid_(NextGuid("fake-writer-")), qos_(qos)
                {
                }

                FakePublisher::~FakePublisher()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    for (auto it = hub_->publishers.begin(); it != hub_->publishers.end(); ++it)
                    {
                        if (*it == this)
                        {
                            hub_->publishers.erase(it);
                            break;
                        }
                    }
                }

                Result FakePublisher::Publish(const SerializedMessage& message)
                {
                    LogSink sink{};
                    std::string diagnostic;

                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        if (!life_->alive)
                        {
                            return NotInitialized("Publisher::Publish", "the participant was destroyed");
                        }
                        if (!hub_->initialized)
                        {
                            return NotInitialized("Publisher::Publish", "the backend was shut down");
                        }
                        const Result identity =
                            CheckIdentity("Publisher::Publish", topic_, message.type_name, message.schema_hash);
                        if (!identity)
                        {
                            return identity;
                        }

                        for (FakeSubscription* subscription : hub_->subscriptions)
                        {
                            if (subscription->TopicLocked() != topic_)
                            {
                                continue;
                            }
                            if (subscription->TypeNameLocked() != message.type_name ||
                                subscription->SchemaHashLocked() != message.schema_hash)
                            {
                                // docs/02-wire-protocol.md §3: drop, count, warn once per topic.
                                ++hub_->dropped_samples;
                                if (hub_->log_sink.log != nullptr && hub_->warned_topics.insert(topic_).second)
                                {
                                    sink = hub_->log_sink;
                                    diagnostic = std::string(kPrefix) + "dropped a sample on topic '" + topic_ +
                                        "': schema_hash '" + message.schema_hash +
                                        "' does not match the subscription expectation '" +
                                        subscription->SchemaHashLocked() + "'";
                                }
                                continue;
                            }
                            subscription->PushLocked(message);
                        }

                        for (FakeWaitSet* wait_set : hub_->wait_sets)
                        {
                            wait_set->NotifyLocked();
                        }
                    }

                    // The sink is user code: it runs after the lock is released and on the
                    // publishing thread, never on a backend thread (docs/00-system-architecture.md §7).
                    if (sink.log != nullptr && !diagnostic.empty())
                    {
                        sink.log(sink.user_data, kLevelWarning, diagnostic.c_str());
                    }
                    return Result::Ok();
                }

                std::size_t FakePublisher::MatchedSubscriptions() const
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    std::size_t count = 0;
                    for (const FakeSubscription* subscription : hub_->subscriptions)
                    {
                        if (subscription->TopicLocked() == topic_ && subscription->TypeNameLocked() == type_name_ &&
                            subscription->SchemaHashLocked() == schema_hash_)
                        {
                            ++count;
                        }
                    }
                    return count;
                }

                // --- FakeParticipant --------------------------------------------------------

                // The guid is registered by FakeBackend::CreateParticipant(), which already holds
                // hub_->mutex: the hub has one non-recursive mutex and no participant constructor
                // may take it again.
                FakeParticipant::FakeParticipant(std::shared_ptr<Hub> hub, std::string domain) :
                    hub_(std::move(hub)), life_(std::make_shared<LifeToken>()), domain_(std::move(domain)),
                    guid_(NextGuid("fake-participant-"))
                {
                }

                FakeParticipant::~FakeParticipant()
                {
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    life_->alive.store(false);
                    hub_->participants.erase(guid_);
                    for (FakeWaitSet* wait_set : hub_->wait_sets)
                    {
                        wait_set->NotifyLocked();
                    }
                }

                Result FakeParticipant::CheckUsable(const std::string& where) const
                {
                    if (!life_->alive)
                    {
                        return NotInitialized(where, "the participant was destroyed");
                    }
                    if (!hub_->initialized)
                    {
                        return NotInitialized(where, "the backend was shut down");
                    }
                    return Result::Ok();
                }

                Result FakeParticipant::CreatePublisher(const std::string& topic, const std::string& type_name,
                                                        const std::string& schema_hash, const Qos& qos,
                                                        std::unique_ptr<Publisher>* out)
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::CreatePublisher", "'out' must not be null");
                    }
                    *out = nullptr;
                    const Result identity =
                        CheckIdentity("Participant::CreatePublisher", topic, type_name, schema_hash);
                    if (!identity)
                    {
                        return identity;
                    }
                    const Result valid_qos = CheckQos("Participant::CreatePublisher", qos);
                    if (!valid_qos)
                    {
                        return valid_qos;
                    }

                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::CreatePublisher");
                    if (!usable)
                    {
                        return usable;
                    }
                    auto publisher = std::make_unique<FakePublisher>(hub_, life_, topic, type_name, schema_hash, qos);
                    hub_->publishers.push_back(publisher.get());
                    *out = std::move(publisher);
                    return Result::Ok();
                }

                Result FakeParticipant::CreateSubscription(const std::string& topic, const std::string& type_name,
                                                           const std::string& schema_hash, const Qos& qos,
                                                           std::size_t capacity, std::unique_ptr<Subscription>* out)
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::CreateSubscription", "'out' must not be null");
                    }
                    *out = nullptr;
                    const Result identity =
                        CheckIdentity("Participant::CreateSubscription", topic, type_name, schema_hash);
                    if (!identity)
                    {
                        return identity;
                    }
                    const Result valid_qos = CheckQos("Participant::CreateSubscription", qos);
                    if (!valid_qos)
                    {
                        return valid_qos;
                    }
                    if (capacity == 0)
                    {
                        return InvalidArgument("Participant::CreateSubscription", "'capacity' must be at least 1");
                    }

                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::CreateSubscription");
                    if (!usable)
                    {
                        return usable;
                    }
                    auto subscription =
                        std::make_unique<FakeSubscription>(hub_, life_, topic, type_name, schema_hash, qos, capacity);
                    hub_->subscriptions.push_back(subscription.get());
                    *out = std::move(subscription);
                    return Result::Ok();
                }

                Result FakeParticipant::CreateWaitSet(std::unique_ptr<WaitSet>* out)
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::CreateWaitSet", "'out' must not be null");
                    }
                    *out = nullptr;
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::CreateWaitSet");
                    if (!usable)
                    {
                        return usable;
                    }
                    auto wait_set = std::make_unique<FakeWaitSet>(hub_, life_);
                    hub_->wait_sets.push_back(wait_set.get());
                    *out = std::move(wait_set);
                    return Result::Ok();
                }

                Result FakeParticipant::CreateGuardCondition(std::unique_ptr<GuardCondition>* out)
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::CreateGuardCondition", "'out' must not be null");
                    }
                    *out = nullptr;
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::CreateGuardCondition");
                    if (!usable)
                    {
                        return usable;
                    }
                    *out = std::make_unique<FakeGuardCondition>(hub_, life_);
                    return Result::Ok();
                }

                Result FakeParticipant::GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::GetTopicNamesAndTypes", "'out' must not be null");
                    }
                    out->clear();
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::GetTopicNamesAndTypes");
                    if (!usable)
                    {
                        return usable;
                    }
                    // The view is the live graph, not the history: a topic is in it while at least
                    // one endpoint carries it, so destroying the last endpoint removes it
                    // (docs/design/astra_rmw.md §3.11). Topic identity comes from the endpoints
                    // themselves, which is what a real backend has to do as well.
                    std::map<std::string, TopicNameAndType> graph;
                    for (const FakePublisher* publisher : hub_->publishers)
                    {
                        graph.emplace(publisher->TopicName(), TopicNameAndType{publisher->TopicName(),
                                                                               publisher->TypeNameLocked(),
                                                                               publisher->SchemaHashLocked()});
                    }
                    for (const FakeSubscription* subscription : hub_->subscriptions)
                    {
                        graph.emplace(subscription->TopicName(),
                                      TopicNameAndType{subscription->TopicName(), subscription->TypeNameLocked(),
                                                       subscription->SchemaHashLocked()});
                    }
                    out->reserve(graph.size());
                    for (const auto& item : graph)
                    {
                        out->push_back(item.second);
                    }
                    return Result::Ok();
                }

                Result FakeParticipant::CountEndpoints(const std::string& topic, EndpointCounts* counts) const
                {
                    if (counts == nullptr)
                    {
                        return InvalidArgument("Participant::CountEndpoints", "'counts' must not be null");
                    }
                    *counts = EndpointCounts{};
                    if (topic.empty())
                    {
                        return InvalidArgument("Participant::CountEndpoints", "'topic' must not be empty");
                    }
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::CountEndpoints");
                    if (!usable)
                    {
                        return usable;
                    }
                    for (const FakePublisher* publisher : hub_->publishers)
                    {
                        if (publisher->TopicName() == topic)
                        {
                            ++counts->publishers;
                        }
                    }
                    for (const FakeSubscription* subscription : hub_->subscriptions)
                    {
                        if (subscription->TopicName() == topic)
                        {
                            ++counts->subscribers;
                        }
                    }
                    return Result::Ok();
                }

                Result FakeParticipant::GetParticipants(std::vector<ParticipantInfo>* out) const
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::GetParticipants", "'out' must not be null");
                    }
                    out->clear();
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::GetParticipants");
                    if (!usable)
                    {
                        return usable;
                    }
                    out->reserve(hub_->participants.size());
                    for (const std::string& guid : hub_->participants)
                    {
                        out->push_back(ParticipantInfo{guid});
                    }
                    return Result::Ok();
                }

                Result FakeParticipant::GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const
                {
                    if (out == nullptr)
                    {
                        return InvalidArgument("Participant::GetEndpointInfo", "'out' must not be null");
                    }
                    out->clear();
                    if (topic.empty())
                    {
                        return InvalidArgument("Participant::GetEndpointInfo", "'topic' must not be empty");
                    }
                    std::lock_guard<std::mutex> lock(hub_->mutex);
                    const Result usable = CheckUsable("Participant::GetEndpointInfo");
                    if (!usable)
                    {
                        return usable;
                    }
                    for (const FakePublisher* publisher : hub_->publishers)
                    {
                        if (publisher->TopicName() == topic)
                        {
                            out->push_back(EndpointInfo{publisher->GuidLocked(), true, publisher->TypeNameLocked(),
                                                        publisher->SchemaHashLocked()});
                        }
                    }
                    for (const FakeSubscription* subscription : hub_->subscriptions)
                    {
                        if (subscription->TopicName() == topic)
                        {
                            out->push_back(EndpointInfo{subscription->GuidLocked(), false,
                                                        subscription->TypeNameLocked(),
                                                        subscription->SchemaHashLocked()});
                        }
                    }
                    return Result::Ok();
                }

                // --- FakeBackend ------------------------------------------------------------

                class FakeBackend final : public Backend
                {
                public:
                    FakeBackend() : hub_(std::make_shared<Hub>()) {}

                    const char* Name() const override { return "fake"; }

                    Result Init(const BackendOptions& options) override
                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        hub_->domain = options.domain.empty() ? "0" : options.domain;
                        hub_->log_sink = options.log_sink;
                        hub_->initialized = true;
                        return Result::Ok();
                    }

                    Result Shutdown() override
                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        hub_->initialized = false;
                        for (FakeWaitSet* wait_set : hub_->wait_sets)
                        {
                            wait_set->NotifyLocked();
                        }
                        return Result::Ok();
                    }

                    Result CreateParticipant(std::unique_ptr<Participant>* out) override
                    {
                        if (out == nullptr)
                        {
                            return InvalidArgument("Backend::CreateParticipant", "'out' must not be null");
                        }
                        *out = nullptr;
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        if (!hub_->initialized)
                        {
                            return NotInitialized("Backend::CreateParticipant", "the backend is not initialized");
                        }
                        auto participant = std::make_unique<FakeParticipant>(hub_, hub_->domain);
                        hub_->participants.insert(participant->Guid());
                        *out = std::move(participant);
                        return Result::Ok();
                    }

                    bool IsInitialized() const override
                    {
                        std::lock_guard<std::mutex> lock(hub_->mutex);
                        return hub_->initialized;
                    }

                private:
                    std::shared_ptr<Hub> hub_;
                };

            } // namespace

            std::unique_ptr<Backend> MakeFakeBackend() { return std::make_unique<FakeBackend>(); }

        } // namespace fake
    } // namespace rmw
} // namespace astra
