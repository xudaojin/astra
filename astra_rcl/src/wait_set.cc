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
#include <vector>

#include "astra/rcutils/error_handling.hpp"

namespace astra
{
    namespace rcl
    {

        WaitSetState::WaitSetState(ContextState* context, std::size_t max_subscriptions,
                                   std::size_t max_guard_conditions) :
            max_subscriptions_(max_subscriptions), max_guard_conditions_(max_guard_conditions), context_(context)
        {
            context_->Retain();
        }

        WaitSetState::~WaitSetState()
        {
            static_cast<void>(Close());
            context_->Release();
        }

        astra_rcl_ret_t WaitSetState::Open()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return EnsureWaitSet();
        }

        astra_rcl_ret_t WaitSetState::EnsureWaitSet()
        {
            if (wait_set_ != nullptr)
            {
                return ASTRA_RCL_RET_OK;
            }
            rmw::Participant* participant = context_->participant();
            if (participant == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                 "wait_set: the context this wait set belongs to is shut down");
            }
            std::unique_ptr<rmw::WaitSet> created_wait_set;
            const rmw::Result created = participant->CreateWaitSet(&created_wait_set);
            if (!created)
            {
                return FromRmwResult(created, "wait_set");
            }
            wait_set_ = std::move(created_wait_set);
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t WaitSetState::Close()
        {
            std::unique_ptr<rmw::WaitSet> wait_set;
            std::vector<SubscriptionState*> subscriptions;
            std::vector<GuardState*> guard_conditions;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return ASTRA_RCL_RET_OK;
                }
                alive_ = false;
                wait_set = std::move(wait_set_);
                subscriptions.swap(subscriptions_);
                guard_conditions.swap(guard_conditions_);
            }
            // The watched entities are not touched beyond the reference this set held: they
            // stay usable (docs/design/astra_rcl.md §5.2).
            wait_set.reset();
            for (SubscriptionState* subscription : subscriptions)
            {
                subscription->Release();
            }
            for (GuardState* guard_condition : guard_conditions)
            {
                guard_condition->Release();
            }
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t WaitSetState::Clear()
        {
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                 "wait_set_clear: another thread is inside astra_rcl_wait on this wait set");
            }
            if (!alive_)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "wait_set_clear: the wait set is finished");
            }
            std::vector<SubscriptionState*> subscriptions;
            std::vector<GuardState*> guard_conditions;
            std::unique_ptr<rmw::WaitSet> wait_set = std::move(wait_set_);
            subscriptions.swap(subscriptions_);
            guard_conditions.swap(guard_conditions_);
            // astra_rmw has no per-entity removal, so a clear drops the middleware wait set
            // and recreates it on the same participant right away: the context is known since
            // init, so a cleared wait set never becomes unusable.
            const astra_rcl_ret_t recreated = EnsureWaitSet();
            lock.unlock();
            wait_set.reset();
            for (SubscriptionState* subscription : subscriptions)
            {
                subscription->Release();
            }
            for (GuardState* guard_condition : guard_conditions)
            {
                guard_condition->Release();
            }
            return recreated;
        }

        astra_rcl_ret_t WaitSetState::AddSubscription(SubscriptionState* subscription, bool* added)
        {
            if (subscription == nullptr || added == nullptr)
            {
                if (added != nullptr)
                {
                    *added = false;
                }
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "wait_set_add_subscription: subscription and added must not be null");
            }
            *added = false;
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                 "wait_set_add_subscription: another thread is inside astra_rcl_wait on this "
                                 "wait set");
            }
            if (!alive_)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "wait_set_add_subscription: the wait set is finished");
            }
            for (const SubscriptionState* registered : subscriptions_)
            {
                if (registered == subscription)
                {
                    return SetErrorf(ASTRA_RCL_RET_ALREADY_EXISTS,
                                     "wait_set_add_subscription: the subscription is already registered");
                }
            }
            if (subscriptions_.size() >= max_subscriptions_)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "wait_set_add_subscription: the cap of %zu subscriptions (from wait_set_init) "
                                 "is reached",
                                 max_subscriptions_);
            }
            rmw::Subscription* rmw_subscription = subscription->rmw_subscription();
            if (rmw_subscription == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                 "wait_set_add_subscription: the subscription is finished");
            }
            if (subscription->participant() != context_->participant())
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "wait_set_add_subscription: the subscription belongs to another context than "
                                 "the one this wait set was created in");
            }
            const astra_rcl_ret_t status = EnsureWaitSet();
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            const rmw::Result registered = wait_set_->AddSubscription(rmw_subscription);
            if (!registered)
            {
                return FromRmwResult(registered, "wait_set_add_subscription");
            }
            subscriptions_.push_back(subscription);
            subscription->Retain();
            *added = true;
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t WaitSetState::AddGuardCondition(GuardState* guard_condition, bool* added)
        {
            if (guard_condition == nullptr || added == nullptr)
            {
                if (added != nullptr)
                {
                    *added = false;
                }
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "wait_set_add_guard_condition: guard_condition and added must not be null");
            }
            *added = false;
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                 "wait_set_add_guard_condition: another thread is inside astra_rcl_wait on "
                                 "this wait set");
            }
            if (!alive_)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                 "wait_set_add_guard_condition: the wait set is finished");
            }
            for (const GuardState* registered : guard_conditions_)
            {
                if (registered == guard_condition)
                {
                    return SetErrorf(ASTRA_RCL_RET_ALREADY_EXISTS,
                                     "wait_set_add_guard_condition: the guard condition is already registered");
                }
            }
            if (guard_conditions_.size() >= max_guard_conditions_)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "wait_set_add_guard_condition: the cap of %zu guard conditions (from "
                                 "wait_set_init) is reached",
                                 max_guard_conditions_);
            }
            rmw::Participant* participant = context_->participant();
            if (participant == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                 "wait_set_add_guard_condition: the context this wait set belongs to is shut "
                                 "down");
            }
            const astra_rcl_ret_t bound = guard_condition->Bind(participant);
            if (bound != ASTRA_RCL_RET_OK)
            {
                return bound;
            }
            const astra_rcl_ret_t status = EnsureWaitSet();
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            rmw::GuardCondition* rmw_guard_condition = guard_condition->rmw_guard();
            if (rmw_guard_condition == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                 "wait_set_add_guard_condition: the guard condition is finished");
            }
            const rmw::Result registered = wait_set_->AddGuardCondition(rmw_guard_condition);
            if (!registered)
            {
                return FromRmwResult(registered, "wait_set_add_guard_condition");
            }
            guard_conditions_.push_back(guard_condition);
            guard_condition->Retain();
            *added = true;
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t WaitSetState::Wait(std::int64_t timeout_ns, std::size_t* ready_count)
        {
            if (ready_count == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "wait: ready_count is null");
            }
            *ready_count = 0;
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (!lock.owns_lock())
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                 "wait: another thread is already inside astra_rcl_wait on this wait set");
            }
            if (!alive_)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "wait: the wait set is finished");
            }
            const astra_rcl_ret_t ready = EnsureWaitSet();
            if (ready != ASTRA_RCL_RET_OK)
            {
                return ready;
            }
            if (subscriptions_.empty() && guard_conditions_.empty() && timeout_ns < 0)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "wait: an infinite wait on a wait set without entities could never return");
            }

            std::size_t ready_entities = 0;
            const rmw::Result waited = wait_set_->Wait(timeout_ns, &ready_entities);
            // The pending edges of the registered guards are consumed here, so one trigger
            // wakes exactly one wait (docs/design/astra_rcl.md §4.4).
            for (GuardState* guard_condition : guard_conditions_)
            {
                guard_condition->ConsumePending();
            }
            if (waited.code == rmw::ErrorCode::kTimeout)
            {
                astra_rcutils_reset_error_state();
                return ASTRA_RCL_RET_TIMEOUT;
            }
            if (!waited)
            {
                return FromRmwResult(waited, "wait");
            }
            *ready_count = ready_entities;
            return ASTRA_RCL_RET_OK;
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_wait_set_init(astra_rcl_wait_set_t* wait_set, const astra_rcl_context_t* context,
                                        size_t max_subscriptions, size_t max_guard_conditions)
{
    return astra::rcl::Guarded(
        "wait_set_init",
        [&]() -> astra_rcl_ret_t
        {
            if (wait_set == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "wait_set_init: wait_set is null");
            }
            if (wait_set->impl != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                             "wait_set_init: the wait set is already initialized");
            }
            if (context == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "wait_set_init: context is null");
            }
            auto* context_state = astra::rcl::StateOf<astra::rcl::ContextState>(context->impl);
            if (context_state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "wait_set_init: the context is not initialized");
            }
            if (max_subscriptions == 0 && max_guard_conditions == 0)
            {
                return astra::rcl::SetErrorf(
                    ASTRA_RCL_RET_INVALID_ARGUMENT,
                    "wait_set_init: a wait set with neither a subscription nor a guard condition slot could "
                    "never be woken");
            }
            auto state =
                std::make_unique<astra::rcl::WaitSetState>(context_state, max_subscriptions, max_guard_conditions);
            const astra_rcl_ret_t opened = state->Open();
            if (opened != ASTRA_RCL_RET_OK)
            {
                return opened;
            }
            wait_set->impl = state.release();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_wait_set_clear(astra_rcl_wait_set_t* wait_set)
{
    return astra::rcl::Guarded(
        "wait_set_clear",
        [&]() -> astra_rcl_ret_t
        {
            if (wait_set == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "wait_set_clear: wait_set is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::WaitSetState>(wait_set->impl);
            if (state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "wait_set_clear: the wait set is not initialized or already "
                                             "finished");
            }
            return state->Clear();
        });
}

astra_rcl_ret_t astra_rcl_wait_set_add_subscription(astra_rcl_wait_set_t* wait_set,
                                                    const astra_rcl_subscription_t* subscription, bool* added)
{
    return astra::rcl::Guarded("wait_set_add_subscription",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (wait_set == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "wait_set_add_subscription: wait_set is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::WaitSetState>(wait_set->impl);
                                   if (state == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(
                                           ASTRA_RCL_RET_NOT_INITIALIZED,
                                           "wait_set_add_subscription: the wait set is not initialized or "
                                           "already finished");
                                   }
                                   auto* subscription_state = subscription == nullptr
                                       ? nullptr
                                       : astra::rcl::StateOf<astra::rcl::SubscriptionState>(subscription->impl);
                                   return state->AddSubscription(subscription_state, added);
                               });
}

astra_rcl_ret_t astra_rcl_wait_set_add_guard_condition(astra_rcl_wait_set_t* wait_set,
                                                       const astra_rcl_guard_condition_t* guard_condition, bool* added)
{
    return astra::rcl::Guarded("wait_set_add_guard_condition",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (wait_set == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "wait_set_add_guard_condition: wait_set is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::WaitSetState>(wait_set->impl);
                                   if (state == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(
                                           ASTRA_RCL_RET_NOT_INITIALIZED,
                                           "wait_set_add_guard_condition: the wait set is not initialized "
                                           "or already finished");
                                   }
                                   auto* guard_state = guard_condition == nullptr
                                       ? nullptr
                                       : astra::rcl::StateOf<astra::rcl::GuardState>(guard_condition->impl);
                                   return state->AddGuardCondition(guard_state, added);
                               });
}

astra_rcl_ret_t astra_rcl_wait(astra_rcl_wait_set_t* wait_set, int64_t timeout_ns, size_t* ready_count)
{
    return astra::rcl::Guarded(
        "wait",
        [&]() -> astra_rcl_ret_t
        {
            if (wait_set == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "wait: wait_set is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::WaitSetState>(wait_set->impl);
            if (state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "wait: the wait set is not initialized or already finished");
            }
            return state->Wait(timeout_ns, ready_count);
        });
}

astra_rcl_ret_t astra_rcl_wait_set_fini(astra_rcl_wait_set_t* wait_set)
{
    return astra::rcl::Guarded("wait_set_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (wait_set == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "wait_set_fini: wait_set is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::WaitSetState>(wait_set->impl);
                                   if (state == nullptr)
                                   {
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   wait_set->impl = nullptr;
                                   static_cast<void>(state->Close());
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

} // extern "C"