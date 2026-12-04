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
#include "astra/rmw_cyclonedds/detail/wait_set.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"
#include "astra/rmw_cyclonedds/detail/guard_condition.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/subscription.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                /// One wait/poll iteration needs one attach slot; the return value of
                /// dds_waitset_wait() carries the real trigger count.
                constexpr std::size_t kAttachSlots = 1;

                Result TimeoutResult(const char* where)
                {
                    return Result::Error(ErrorCode::kTimeout, ErrorText(std::string(where) + ": timed out"));
                }

            } // namespace

            CycloneWaitSet::CycloneWaitSet(std::shared_ptr<ParticipantState> state, dds_entity_t waitset) :
                state_(std::move(state)), waitset_(waitset)
            {
            }

            CycloneWaitSet::~CycloneWaitSet()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                // Unregister first: this object may be destroyed before the entities it
                // watches (docs/design/astra_rmw.md §5.2 case 3).
                for (WatchedEntity* entity : registrations_)
                {
                    entity->ForgetWaitSet(this);
                }
                registrations_.clear();
                if (state_->alive && waitset_ != DDS_ENTITY_NIL)
                {
                    static_cast<void>(dds_delete(waitset_));
                }
                waitset_ = DDS_ENTITY_NIL;
            }

            Result CycloneWaitSet::AttachLocked(WatchedEntity* entity, const char* where)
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
                const dds_return_t attached = dds_waitset_attach(waitset_, entity->WaitsetTrigger(), 0);
                if (attached < 0)
                {
                    return DdsFailure(attached, "dds_waitset_attach");
                }
                static_cast<void>(entity->RegisterWaitSet(this));
                registrations_.push_back(entity);
                return Result::Ok();
            }

            Result CycloneWaitSet::AddSubscription(Subscription* subscription)
            {
                if (subscription == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddSubscription",
                                        "the subscription is null");
                }
                auto* watched = dynamic_cast<CycloneSubscription*>(subscription);
                if (watched == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddSubscription",
                                        "the subscription was not created by this backend");
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                return AttachLocked(watched, "WaitSet::AddSubscription");
            }

            Result CycloneWaitSet::AddGuardCondition(GuardCondition* guard_condition)
            {
                if (guard_condition == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddGuardCondition",
                                        "the guard condition is null");
                }
                auto* watched = dynamic_cast<CycloneGuardCondition*>(guard_condition);
                if (watched == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::AddGuardCondition",
                                        "the guard condition was not created by this backend");
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                return AttachLocked(watched, "WaitSet::AddGuardCondition");
            }

            std::size_t CycloneWaitSet::ReadyCountLocked() const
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

            Result CycloneWaitSet::Wait(std::int64_t timeout_ns, std::size_t* ready_count)
            {
                if (ready_count == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "WaitSet::Wait", "ready_count is null");
                }
                *ready_count = 0;

                const bool infinite = timeout_ns < 0;
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout_ns);
                std::int64_t remaining = timeout_ns;

                for (;;)
                {
                    dds_entity_t waitset = DDS_ENTITY_NIL;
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
                            static_cast<void>(dds_waitset_set_trigger(waitset_, false));
                            *ready_count = ReadyCountLocked();
                            return Result::Ok();
                        }
                        waitset = waitset_;
                    }

                    // Blocking happens outside the lock: entity creation, Take and destruction
                    // must not wait for a waiter, and a waiter must not hold the mutex while the
                    // participant is being torn down.
                    dds_attach_t triggers[kAttachSlots] = {0};
                    const dds_return_t triggered =
                        dds_waitset_wait(waitset, triggers, kAttachSlots, infinite ? DDS_INFINITY : remaining);

                    std::lock_guard<std::mutex> lock(state_->mutex);
                    if (!state_->IsAliveLocked())
                    {
                        return LocalFailure(ErrorCode::kNotInitialized, "WaitSet::Wait",
                                            "the participant was destroyed while waiting");
                    }
                    if (triggered < 0)
                    {
                        return DdsFailure(triggered, "dds_waitset_wait");
                    }
                    const std::size_t ready = ReadyCountLocked();
                    if (wake_pending_)
                    {
                        wake_pending_ = false;
                        static_cast<void>(dds_waitset_set_trigger(waitset_, false));
                        *ready_count = ready;
                        return Result::Ok();
                    }
                    if (triggered == 0)
                    {
                        // A real timeout: nothing was triggered at all.
                        *ready_count = 0;
                        return TimeoutResult("WaitSet::Wait");
                    }
                    if (ready > 0)
                    {
                        *ready_count = ready;
                        return Result::Ok();
                    }
                    // woken by a status change that is not semantic readiness (for example a
                    // matched counter); poll once more within the caller's deadline.
                    if (timeout_ns == 0)
                    {
                        *ready_count = 0;
                        return TimeoutResult("WaitSet::Wait");
                    }
                    if (!infinite)
                    {
                        const auto now = std::chrono::steady_clock::now();
                        if (now >= deadline)
                        {
                            *ready_count = 0;
                            return TimeoutResult("WaitSet::Wait");
                        }
                        remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count();
                    }
                }
            }

            Result CycloneWaitSet::Wake()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                // wait_set.hpp: "A no-op after the participant was destroyed", so this stays a
                // success instead of reporting kNotInitialized.
                if (!state_->IsAliveLocked())
                {
                    return Result::Ok();
                }
                wake_pending_ = true;
                const dds_return_t triggered = dds_waitset_set_trigger(waitset_, true);
                if (triggered < 0)
                {
                    return DdsFailure(triggered, "dds_waitset_set_trigger");
                }
                return Result::Ok();
            }

            void CycloneWaitSet::ForgetObserver(WatchedEntity* entity)
            {
                registrations_.erase(std::remove(registrations_.begin(), registrations_.end(), entity),
                                     registrations_.end());
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
