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
#ifndef ASTRA_RCL_TEST_IDL_TYPE_SUPPORT_HPP_
#define ASTRA_RCL_TEST_IDL_TYPE_SUPPORT_HPP_

// A hand written bridge from an IDL generated type to the rcl C vtable
// (include/astra/rcl/type_support.hpp).
//
// This file is what a binding layer does in practice: it owns the concrete type and
// exposes five C functions. astra_rcl never includes astra_typesupport and never sees
// the codec, so this bridge living in the test tree is the proof that the vtable is
// enough to carry a real message end to end.
//
// The type itself comes from test/idl/rcl_test.idl through astra_generate_idl_types();
// its XCDR1 codec reaches this file only through the IdlTypeSupportOps table the
// generator emitted (vehicle_state_type_support.cc), which is why this file never needs
// the IDL codec template: the runtime handle (TypeSupportHandle) is enough.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "astra/idl/idl_type_support_ops.hpp"
#include "astra/rcl/type_support.hpp"

namespace astra_rcl_test
{

    // The three structs come from the C header and are used by their C names.

    /// The ops table astra_idl_gen emitted for @p Message (found by ADL).
    template <typename Message>
    const astra::typesupport::IdlTypeSupportOps& Ops()
    {
        return *astra_idl_type_support_ops(static_cast<const Message*>(nullptr));
    }

    /// Serialize @p message with the type's codec and hand the bytes to the C ABI.
    template <typename Message>
    bool Serialize(const void* message, astra_rcl_serialized_message_t* out, const astra_rcl_allocator_t* allocator)
    {
        if (message == nullptr || out == nullptr || allocator == nullptr)
        {
            return false;
        }
        std::vector<std::uint8_t> bytes;
        if (!Ops<Message>().serialize(message, &bytes))
        {
            return false;
        }
        out->buffer = nullptr;
        out->size = bytes.size();
        out->capacity = 0;
        if (bytes.empty())
        {
            return true;
        }
        void* storage = allocator->allocate(allocator->state, bytes.size());
        if (storage == nullptr)
        {
            out->size = 0;
            return false;
        }
        std::memcpy(storage, bytes.data(), bytes.size());
        out->buffer = static_cast<std::uint8_t*>(storage);
        out->capacity = bytes.size();
        return true;
    }

    /// Parse @p in back into @p message; a broken encoding reports false instead of
    /// leaving a half parsed message behind.
    template <typename Message>
    bool Deserialize(const astra_rcl_serialized_message_t* in, void* message)
    {
        if (in == nullptr || message == nullptr)
        {
            return false;
        }
        auto* typed = static_cast<Message*>(message);
        if (in->size == 0)
        {
            *typed = Message{};
            return true;
        }
        if (in->buffer == nullptr)
        {
            return false;
        }
        if (!Ops<Message>().deserialize(in->buffer, in->size, typed))
        {
            *typed = Message{};
            return false;
        }
        return true;
    }

    template <typename Message>
    void* Create()
    {
        return new Message();
    }

    template <typename Message>
    void Destroy(void* message)
    {
        delete static_cast<Message*>(message);
    }

    /// Build the vtable for @p Message. @p type_name and @p schema_hash must stay
    /// valid for the lifetime of every entity created from the result; they are the
    /// caller's, so a case can declare on the wire an identity other than the one its
    /// bytes carry (that is what the type guard tests).
    template <typename Message>
    astra_rcl_message_type_support_t Make(const char* type_name, const char* schema_hash)
    {
        astra_rcl_message_type_support_t description{};
        description.type_name = type_name;
        description.schema_hash = schema_hash;
        description.serialize = &Serialize<Message>;
        description.deserialize = &Deserialize<Message>;
        description.create_message = &Create<Message>;
        description.destroy_message = &Destroy<Message>;
        description.impl = nullptr;
        return description;
    }

    /// A type support that cannot serialize: the error path of astra_rcl_publish.
    inline bool FailingSerialize(const void*, astra_rcl_serialized_message_t*, const astra_rcl_allocator_t*)
    {
        return false;
    }

    /// A type support that cannot deserialize: the error path of astra_rcl_take.
    inline bool FailingDeserialize(const astra_rcl_serialized_message_t*, void*) { return false; }

} // namespace astra_rcl_test

#endif // ASTRA_RCL_TEST_IDL_TYPE_SUPPORT_HPP_
