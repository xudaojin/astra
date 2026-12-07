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
 * @date    2026-12-05
 *****************************************************************************/
#include "astra/rcl/sample.hpp"

#include "astra/rcl/detail/state.hpp"
#include "astra/rcutils/allocator.hpp"

extern "C" {

astra_rcl_ret_t astra_rcl_sample_init(astra_rcl_sample_t* sample, const astra_rcl_allocator_t* allocator)
{
    return astra::rcl::Guarded(
        "sample_init",
        [&]() -> astra_rcl_ret_t
        {
            if (sample == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "sample_init: sample is null");
            }
            if (sample->type_name != nullptr || sample->schema_hash != nullptr || sample->payload.buffer != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                             "sample_init: the sample already holds a message; fini it first");
            }
            sample->type_name = nullptr;
            sample->schema_hash = nullptr;
            sample->sequence_number = 0;
            sample->stamp_sec = 0;
            sample->stamp_nanosec = 0;
            sample->payload.buffer = nullptr;
            sample->payload.size = 0;
            sample->payload.capacity = 0;
            sample->payload.allocator = (allocator == nullptr) ? astra_rcl_get_default_allocator() : *allocator;
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_sample_fini(astra_rcl_sample_t* sample)
{
    return astra::rcl::Guarded(
        "sample_fini",
        [&]() -> astra_rcl_ret_t
        {
            if (sample == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "sample_fini: sample is null");
            }
            astra_rcutils_allocator_t allocator = astra::rcl::ToRcutilsAllocator(sample->payload.allocator);
            if (!astra_rcl_allocator_is_valid(&sample->payload.allocator))
            {
                allocator = astra_rcutils_get_default_allocator();
            }
            astra_rcutils_deallocate(sample->type_name, &allocator);
            astra_rcutils_deallocate(sample->schema_hash, &allocator);
            astra_rcutils_deallocate(sample->payload.buffer, &allocator);
            sample->type_name = nullptr;
            sample->schema_hash = nullptr;
            sample->sequence_number = 0;
            sample->stamp_sec = 0;
            sample->stamp_nanosec = 0;
            sample->payload.buffer = nullptr;
            sample->payload.size = 0;
            sample->payload.capacity = 0;
            sample->payload.allocator = astra_rcl_get_zero_initialized_allocator();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_take_serialized(astra_rcl_subscription_t* subscription, astra_rcl_sample_t* sample,
                                          bool* taken)
{
    return astra::rcl::Guarded(
        "take_serialized",
        [&]() -> astra_rcl_ret_t
        {
            if (subscription == nullptr)
            {
                if (taken != nullptr)
                {
                    *taken = false;
                }
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "take_serialized: subscription is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::SubscriptionState>(subscription->impl);
            if (state == nullptr)
            {
                if (taken != nullptr)
                {
                    *taken = false;
                }
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "take_serialized: the subscription is not initialized or already "
                                             "finished");
            }
            return state->TakeSerialized(sample, taken);
        });
}

} // extern "C"
