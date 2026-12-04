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
#include "astra/rmw_fastrtps/detail/wait_set.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <fastdds/dds/core/condition/Condition.hpp>
#include <fastdds/dds/core/condition/GuardCondition.hpp>
#include <fastdds/dds/core/condition/WaitSet.hpp>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"
#include "astra/rmw_fastrtps/detail/guard_condition.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/subscription.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                using eprosima::fastdds::dds::ConditionSeq;

                /// One wait/poll iteration. A finite wait is sliced so that a participant
                /// destroyed by another thread is observed within this budget even while the
                /// caller asked for "forever" (wait_set.hpp: kNotInitialized also when the
                /// destruction happens while the call is blocked).
                constexpr std::int64_t kWaitSliceNs = 100LL * 1000 * 1000;
                constexpr std::int64_t kNanosecondsPerSecond = 1000LL * 1000 * 1000;

                Result TimeoutResult()
                {
                    return Result::Error(ErrorCode::kTimeout, ErrorText("WaitSet::Wait: timed out"));
                }

                eprosima::fastrtps::Duration_t SliceDuration(std::int64_t nanoseconds)
                {
                    return eprosima::fastrtps::Duration_t(
                        static_cast<std::int32_t>(nanoseconds / kNanosecondsPerSecond),
                        static_cast<std::uint32_t>(nanoseconds % kNanosecondsPerSecond));
                }

            } // namespace

            FastddsWaitSet::FastddsWaitSet(std::shared_ptr<ParticipantState> state,
                                           std::unique_ptr<eprosima::fastdds::dds::WaitSet> waitset,
                                           std::unique_ptr<eprosima::fastdds::dds::GuardCondition> wake_condition) :
                state_(std::move(state)), waitset_(std::move(waitset)), wake_condition_(std::move(wake_condition))
            {
            }

            FastddsWaitSet::~FastddsWaitSet()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                // Unregister first: this object may be destroyed before the entities it
                // watches (docs/design/astra_rmw.md §5.2 case 3).
                for (WatchedEntity* entity : registrations_)
                {
                    entity->ForgetWaitSet(this);
                }
                registrations_.clear();
            }

            Result FastddsWaitSet::Initialize()
            {
                // The caller (FastddsParticipant::CreateWaitSet) holds ParticipantState::mutex:
                // taking it again here would deadlock a non recursive mutex.
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "WaitSet::Initialize", "the participant is gone");
                }
                // Wake() needs a trigger of its own; it is never counted as ready.
                const DdsReturnCode attached = waitset_->attach_condition(*wake_condition_);
                if (attached != DdsReturnCode::RETCODE_OK)
                {
                    return ReturnCodeFailure(attached, "attach_condition");
                }
                return Result::Ok();
            }

            Result FastddsWaitSet::AttachLocked(WatchedEntity* entity, const char* where)
            {
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, where, "the participant is gone");
                }
                if (std::find(registrations_.begin(), registrations_.end(), entity) != registrations_.end())
                {
                    return LocalFailure(ErrorCode::kAlreadyExists, where,
                                        "the entity is already watched by this wait set");
                }
                const DdsReturnCode attached = waitset_->attach_condition(entity->WaitCondition());
                if (attached == DdsReturnCode::RETCODE_PRECONDITION_NOT_MET)
                {
                    // Fast DDS allows one condition set per condition; a second wait set on the
                    // same entity is a configuration error, not a duplicate of this one.
                    return LocalFailure(ErrorCode::kBackendFailure, where,
                                        "the condition is already attached to another wait set");
                }
                if (attached != DdsReturnCode::RETCODE_OK)
                {
                    return ReturnCodeFailure(attached, "attach_condition");
                }
                static_cast<void>(entity->RegisterWaitSet(this));
                registrations_.push_back(entity);
                return Result::Ok();
            }

            Result FastddsWaitSet::AddSubscription(Subscription* subscription)
            {
                if (subscription == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddSubscription",
                                        "the subscription is null");
                }
                auto* watched = dynamic_cast<FastddsSubscription*>(subscription);
                if (watched == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddSubscription",
                                        "the subscription was not created by this backend");
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                return AttachLocked(watched, "WaitSet::AddSubscription");
            }

            Result FastddsWaitSet::AddGuardCondition(GuardCondition* guard_condition)
            {
                if (guard_condition == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddGuardCondition",
                                        "the guard condition is null");
                }
                auto* watched = dynamic_cast<FastddsGuardCondition*>(guard_condition);
                if (watched == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddGuardCondition",
                                        "the guard condition was not created by this backend");
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                return AttachLocked(watched, "WaitSet::AddGuardCondition");
            }

            std::size_t FastddsWaitSet::ReadyCountLocked() const
            {
                std::size_t ready = 0;
                for (WatchedEntity* entity : registrations_)
                {
                    if (entity->IsReadyLocked())
                    {
                        ++ready;
                    }
                }
                return ready;
            }

            Result FastddsWaitSet::Wait(std::int64_t timeout_ns, std::size_t* ready_count)
            {
                if (ready_count == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::Wait", "ready_count is null");
                }
                *ready_count = 0;

                const bool infinite = timeout_ns < 0;
                const auto deadline =
                    std::chrono::steady_clock::now() + std::chrono::nanoseconds(infinite ? 0 : timeout_ns);
                std::int64_t remaining = timeout_ns;

                for (;;)
                {
                    {
                        std::lock_guard<std::mutex> lock(state_->mutex);
                        if (!state_->IsAliveLocked())
                        {
                            return LocalFailure(ErrorCode::kNotInitialized, "WaitSet::Wait", "the participant is gone");
                        }
                        if (wake_pending_)
                        {
                            // A Wake() that arrived before Wait() is not lost (wait_set.hpp).
                            wake_pending_ = false;
                            static_cast<void>(wake_condition_->set_trigger_value(false));
                            *ready_count = ReadyCountLocked();
                            return Result::Ok();
                        }
                    }

                    std::int64_t slice_ns = 0;
                    if (timeout_ns != 0)
                    {
                        slice_ns = infinite ? kWaitSliceNs : std::min(remaining, kWaitSliceNs);
                        if (slice_ns <= 0)
                        {
                            slice_ns = 1;
                        }
                    }

                    // Blocking happens outside the lock: entity creation, Take and destruction
                    // must not wait for a waiter, and a waiter must not hold the mutex while the
                    // participant is being torn down.
                    ConditionSeq active;
                    const DdsReturnCode triggered = waitset_->wait(active, SliceDuration(slice_ns));

                    std::lock_guard<std::mutex> lock(state_->mutex);
                    if (!state_->IsAliveLocked())
                    {
                        return LocalFailure(ErrorCode::kNotInitialized, "WaitSet::Wait",
                                            "the participant was destroyed while waiting");
                    }
                    if (wake_pending_)
                    {
                        wake_pending_ = false;
                        static_cast<void>(wake_condition_->set_trigger_value(false));
                        *ready_count = ReadyCountLocked();
                        return Result::Ok();
                    }
                    if (triggered == DdsReturnCode::RETCODE_OK)
                    {
                        const std::size_t ready = ReadyCountLocked();
                        if (ready > 0)
                        {
                            *ready_count = ready;
                            return Result::Ok();
                        }
                        // Woken by a status that is not semantic readiness; poll once more within
                        // the caller's deadline instead of reporting a spurious wake-up.
                        if (timeout_ns == 0)
                        {
                            return TimeoutResult();
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    else if (triggered != DdsReturnCode::RETCODE_TIMEOUT)
                    {
                        return ReturnCodeFailure(triggered, "wait");
                    }

                    if (timeout_ns == 0)
                    {
                        return TimeoutResult();
                    }
                    if (!infinite)
                    {
                        const auto now = std::chrono::steady_clock::now();
                        if (now >= deadline)
                        {
                            return TimeoutResult();
                        }
                        remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count();
                    }
                }
            }

            Result FastddsWaitSet::Wake()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                // wait_set.hpp: "A no-op after the participant was destroyed", so this stays a
                // success instead of reporting kNotInitialized.
                if (!state_->IsAliveLocked())
                {
                    return Result::Ok();
                }
                wake_pending_ = true;
                const DdsReturnCode triggered = wake_condition_->set_trigger_value(true);
                if (triggered != DdsReturnCode::RETCODE_OK)
                {
                    return ReturnCodeFailure(triggered, "set_trigger_value");
                }
                return Result::Ok();
            }

            void FastddsWaitSet::ForgetObserver(WatchedEntity* entity)
            {
                registrations_.erase(std::remove(registrations_.begin(), registrations_.end(), entity),
                                     registrations_.end());
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
