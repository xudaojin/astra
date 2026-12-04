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
#include "astra/rcl/detail/state.hpp"

#include <memory>
#include <utility>

namespace astra
{
    namespace rcl
    {

        GuardState::GuardState(astra_rcl_guard_trigger_fn trigger_fn, void* user_data) :
            trigger_fn_(trigger_fn), user_data_(user_data)
        {
        }

        GuardState::~GuardState() { static_cast<void>(Close()); }

        bool GuardState::closed() const noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return !alive_;
        }

        rmw::GuardCondition* GuardState::rmw_guard() const noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return guard_.get();
        }

        astra_rcl_ret_t GuardState::Bind(rmw::Participant* participant)
        {
            astra_rcl_ret_t status = ASTRA_RCL_RET_OK;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                     "wait_set_add_guard_condition: the guard condition is finished");
                }
                if (guard_ != nullptr)
                {
                    if (participant_ != participant)
                    {
                        return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                         "wait_set_add_guard_condition: the guard condition belongs to another "
                                         "context");
                    }
                    return ASTRA_RCL_RET_OK;
                }
                std::unique_ptr<rmw::GuardCondition> created_guard;
                const rmw::Result created = participant->CreateGuardCondition(&created_guard);
                if (!created)
                {
                    return FromRmwResult(created, "wait_set_add_guard_condition");
                }
                guard_ = std::move(created_guard);
                participant_ = participant;
                // A trigger raised before the binding is replayed here, so it is never lost
                // (docs/design/astra_rcl.md §4.4).
                if (pending_.load(std::memory_order_acquire))
                {
                    const rmw::Result triggered = guard_->Trigger();
                    if (!triggered)
                    {
                        status = FromRmwResult(triggered, "wait_set_add_guard_condition");
                    }
                }
            }
            return status;
        }

        astra_rcl_ret_t GuardState::Trigger()
        {
            pending_.store(true, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                     "guard_condition_trigger: the guard condition is finished");
                }
                if (guard_ != nullptr)
                {
                    const rmw::Result triggered = guard_->Trigger();
                    if (!triggered)
                    {
                        return FromRmwResult(triggered, "guard_condition_trigger");
                    }
                }
            }
            // The hook runs after the wake was issued: a slow host callback may not delay
            // the thread that is waiting for it.
            if (trigger_fn_ != nullptr)
            {
                trigger_fn_(user_data_);
            }
            return ASTRA_RCL_RET_OK;
        }

        void GuardState::ConsumePending() noexcept
        {
            pending_.store(false, std::memory_order_release);
            std::lock_guard<std::mutex> lock(mutex_);
            if (guard_ != nullptr)
            {
                static_cast<void>(guard_->TakeTrigger());
            }
        }

        astra_rcl_ret_t GuardState::Close()
        {
            std::unique_ptr<rmw::GuardCondition> guard;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return ASTRA_RCL_RET_OK;
                }
                alive_ = false;
                guard = std::move(guard_);
            }
            // Destroying the middleware guard unregisters it from every wait set that holds
            // it, which is why a wait set can outlive a guard condition (astra_rmw
            // wait_set.hpp).
            guard.reset();
            return ASTRA_RCL_RET_OK;
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_guard_condition_init(astra_rcl_guard_condition_t* guard_condition,
                                               astra_rcl_guard_trigger_fn trigger_fn, void* user_data)
{
    return astra::rcl::Guarded("guard_condition_init",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (guard_condition == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "guard_condition_init: guard_condition is null");
                                   }
                                   if (guard_condition->impl != nullptr)
                                   {
                                       return astra::rcl::SetErrorf(
                                           ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                           "guard_condition_init: the guard condition is already "
                                           "initialized");
                                   }
                                   auto state = std::make_unique<astra::rcl::GuardState>(trigger_fn, user_data);
                                   guard_condition->impl = state.release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

astra_rcl_ret_t astra_rcl_guard_condition_trigger(astra_rcl_guard_condition_t* guard_condition)
{
    return astra::rcl::Guarded("guard_condition_trigger",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (guard_condition == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "guard_condition_trigger: guard_condition is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::GuardState>(guard_condition->impl);
                                   if (state == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(
                                           ASTRA_RCL_RET_NOT_INITIALIZED,
                                           "guard_condition_trigger: the guard condition is not "
                                           "initialized or already finished");
                                   }
                                   return state->Trigger();
                               });
}

astra_rcl_ret_t astra_rcl_guard_condition_fini(astra_rcl_guard_condition_t* guard_condition)
{
    return astra::rcl::Guarded("guard_condition_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (guard_condition == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "guard_condition_fini: guard_condition is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::GuardState>(guard_condition->impl);
                                   if (state == nullptr)
                                   {
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   guard_condition->impl = nullptr;
                                   static_cast<void>(state->Close());
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

bool astra_rcl_guard_condition_is_triggered(const astra_rcl_guard_condition_t* guard_condition)
{
    return astra::rcl::GuardedBool("guard_condition_is_triggered",
                                   [&]()
                                   {
                                       auto* state = guard_condition == nullptr
                                           ? nullptr
                                           : astra::rcl::StateOf<astra::rcl::GuardState>(guard_condition->impl);
                                       return state != nullptr && state->pending();
                                   });
}

} // extern "C"
