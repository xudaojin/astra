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
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

// One translation unit that includes both headers on purpose.
//
// Before docs/03-decisions.md D23 this file could not exist: astra/typesupport/type_support.hpp
// declared astra::typesupport::TypeSupport (the type erased runtime interface) and
// astra/typesupport/idl_type_support.hpp declared astra::typesupport::TypeSupport<T> (the
// XCDR1 codec), so including both was a "conflicting declaration" wall that
// idl_type_support.hpp turned into an explicit #error. The two are now
// astra::typesupport::TypeSupportHandle and astra::typesupport::TypeSupport<T>, so the
// collision is gone (docs/design/astra_typesupport.md §9.1) and this test pins it: the
// assertions below fail to compile the moment a name is claimed by both declarations.
#include "astra/typesupport/idl_type_support.hpp"
#include "astra/typesupport/idl_type_support_bridge.hpp"
#include "astra/typesupport/type_support.hpp"

#include "astra/msg/v1/vehicle_state.hpp"

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::typesupport::IdlTypeSupportOps;
    using astra::typesupport::TypeSupport;
    using astra::typesupport::TypeSupportHandle;
    using astra::typesupport::TypeSupportPtr;

    // The erased runtime interface: a plain, abstract class.
    static_assert(std::is_class<TypeSupportHandle>::value,
                  "type_support.hpp must declare the erased interface in this translation unit");
    static_assert(std::is_abstract<TypeSupportHandle>::value,
                  "TypeSupportHandle is an interface: every virtual is pure");

    // The codec: a class template, instantiable in the very same translation unit.
    static_assert(std::is_class<TypeSupport<VehicleState>>::value,
                  "idl_type_support.hpp must declare the codec template in this translation unit");
    static_assert(std::is_same<TypeSupport<VehicleState>::message_type, VehicleState>::value,
                  "the codec of T carries T");

    // TypeSupportPtr is the shared handle to the erased interface (name kept, pointee renamed).
    static_assert(std::is_same<TypeSupportPtr, std::shared_ptr<const TypeSupportHandle>>::value,
                  "TypeSupportPtr is a shared_ptr to const TypeSupportHandle");

    TEST(TypeSupportHandleTranslationUnit, CodecAndHandleSerializeIdentically)
    {
        const IdlTypeSupportOps* ops = astra_idl_type_support_ops(static_cast<const VehicleState*>(nullptr));
        ASSERT_NE(nullptr, ops);
        const TypeSupportPtr handle = astra::typesupport::make_idl_type_support(*ops);
        ASSERT_NE(nullptr, handle);

        VehicleState sample;
        sample.vehicle_id = "tsh";
        sample.speed_mps = 1.5;

        // The codec template, instantiated in this translation unit.
        TypeSupport<VehicleState> codec;
        EXPECT_EQ(codec.Descriptor().schema_hash, std::string(handle->schema_hash()));

        std::vector<std::uint8_t> codec_bytes;
        ASSERT_TRUE(codec.Serialize(sample, &codec_bytes));

        // The erased handle, used next to it, over the same underlying type.
        std::vector<std::uint8_t> handle_bytes;
        ASSERT_TRUE(handle->serialize(&sample, handle_bytes));

        EXPECT_EQ(codec_bytes, handle_bytes);
    }

    TEST(TypeSupportHandleTranslationUnit, HandleDecodesWhatTheCodecEncoded)
    {
        const IdlTypeSupportOps* ops = astra_idl_type_support_ops(static_cast<const VehicleState*>(nullptr));
        ASSERT_NE(nullptr, ops);
        const TypeSupportPtr handle = astra::typesupport::make_idl_type_support(*ops);
        ASSERT_NE(nullptr, handle);

        VehicleState sample;
        sample.vehicle_id = "tsh";
        sample.speed_mps = 2.25;

        std::vector<std::uint8_t> buffer;
        ASSERT_TRUE(TypeSupport<VehicleState>().Serialize(sample, &buffer));

        std::unique_ptr<void, astra::typesupport::MessageDeleter> decoded = handle->create_message();
        ASSERT_NE(nullptr, decoded.get());
        ASSERT_TRUE(handle->deserialize(buffer, decoded.get()));

        const VehicleState* round_trip = static_cast<const VehicleState*>(decoded.get());
        EXPECT_EQ(sample.speed_mps, round_trip->speed_mps);
        EXPECT_EQ(sample.vehicle_id, round_trip->vehicle_id);
    }

} // namespace
