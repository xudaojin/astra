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
#include "astra/rcl/type_support.hpp"
#include "astra/rcl/types.hpp"

#include <cstring>

#include "astra/rcutils/allocator.hpp"
#include "astra/rcl/detail/state.hpp"

namespace {

/// True when @p hash is exactly 32 lowercase hexadecimal characters
/// (docs/02-wire-protocol.md §5).
bool IsSchemaHash(const char* hash) {
  if (hash == nullptr) {
    return false;
  }
  for (std::size_t index = 0; index < 32; ++index) {
    const char value = hash[index];
    const bool lowercase = value >= 'a' && value <= 'f';
    const bool digit = value >= '0' && value <= '9';
    if (!lowercase && !digit) {
      return false;
    }
  }
  return hash[32] == '\0';
}

// The two allocator types must stay interchangeable: rcl converts between them
// field by field at every boundary, and a drift here would corrupt memory.
static_assert(sizeof(astra_rcl_allocator_t) == sizeof(astra_rcutils_allocator_t),
              "astra_rcl_allocator_t must keep the layout of astra_rcutils_allocator_t");
static_assert(offsetof(astra_rcl_allocator_t, state) ==
                  offsetof(astra_rcutils_allocator_t, state),
              "allocator field order");
static_assert(offsetof(astra_rcl_allocator_t, allocate) ==
                  offsetof(astra_rcutils_allocator_t, allocate),
              "allocator field order");
static_assert(offsetof(astra_rcl_allocator_t, deallocate) ==
                  offsetof(astra_rcutils_allocator_t, deallocate),
              "allocator field order");
static_assert(offsetof(astra_rcl_allocator_t, reallocate) ==
                  offsetof(astra_rcutils_allocator_t, reallocate),
              "allocator field order");
static_assert(offsetof(astra_rcl_allocator_t, zero_allocate) ==
                  offsetof(astra_rcutils_allocator_t, zero_allocate),
              "allocator field order");

}  // namespace

extern "C" {

astra_rcl_allocator_t astra_rcl_get_zero_initialized_allocator(void) {
  astra_rcl_allocator_t allocator;
  std::memset(&allocator, 0, sizeof(allocator));
  return allocator;
}

astra_rcl_allocator_t astra_rcl_get_default_allocator(void) {
  // Pure struct copy of the process default; astra_rcutils owns the storage.
  return astra::rcl::ToRclAllocator(astra_rcutils_get_default_allocator());
}

bool astra_rcl_allocator_is_valid(const astra_rcl_allocator_t* allocator) {
  if (allocator == nullptr) {
    return false;
  }
  return allocator->allocate != nullptr && allocator->deallocate != nullptr &&
         allocator->reallocate != nullptr && allocator->zero_allocate != nullptr;
}

astra_rcl_qos_t astra_rcl_qos_default(void) {
  astra_rcl_qos_t qos;
  qos.history = ASTRA_RCL_QOS_HISTORY_KEEP_LAST;
  qos.reliability = ASTRA_RCL_QOS_RELIABILITY_RELIABLE;
  qos.durability = ASTRA_RCL_QOS_DURABILITY_VOLATILE;
  qos.depth = 10;
  qos.deadline_ns = 0;
  qos.lifespan_ns = 0;
  qos.liveliness = ASTRA_RCL_QOS_LIVELINESS_AUTOMATIC;
  qos.liveliness_lease_ns = 0;
  return qos;
}

astra_rcl_ret_t astra_rcl_serialized_message_init(astra_rcl_serialized_message_t* message,
                                                 const astra_rcl_allocator_t* allocator) {
  return astra::rcl::Guarded("serialized_message_init", [&]() -> astra_rcl_ret_t {
    if (message == nullptr) {
      return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "serialized_message_init: message is null");
    }
    message->buffer = nullptr;
    message->size = 0;
    message->capacity = 0;
    message->allocator = allocator == nullptr ? astra_rcl_get_default_allocator() : *allocator;
    return ASTRA_RCL_RET_OK;
  });
}

astra_rcl_ret_t astra_rcl_serialized_message_fini(astra_rcl_serialized_message_t* message) {
  return astra::rcl::Guarded("serialized_message_fini", [&]() -> astra_rcl_ret_t {
    if (message == nullptr) {
      return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "serialized_message_fini: message is null");
    }
    if (message->buffer != nullptr) {
      const astra_rcutils_allocator_t allocator =
          astra::rcl::ToRcutilsAllocator(message->allocator);
      astra_rcutils_deallocate(message->buffer, &allocator);
    }
    message->buffer = nullptr;
    message->size = 0;
    message->capacity = 0;
    return ASTRA_RCL_RET_OK;
  });
}

bool astra_rcl_message_type_support_is_valid(
    const astra_rcl_message_type_support_t* description) {
  return astra::rcl::GuardedBool("message_type_support_is_valid", [&]() {
    if (description == nullptr) {
      return false;
    }
    if (description->serialize == nullptr || description->deserialize == nullptr) {
      return false;
    }
    if (description->type_name == nullptr || description->type_name[0] == '\0') {
      return false;
    }
    return IsSchemaHash(description->schema_hash);
  });
}

}  // extern "C"