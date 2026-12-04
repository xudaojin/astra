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
#include "test/handwritten_generated_sample.hpp"

#include <memory>

#include "astra/typesupport/protobuf_type_support.hpp"
#include "astra/typesupport/type_registry.hpp"
#include "vehicle_state.pb.h"

// Handwritten stand-in for the "vehicle_state.astra.cc" that astra_idl will
// generate. Registration happens in a static initializer, which is why
// TypeRegistry::instance() must be usable before main() and must not depend on
// any other static object.

using ::astra::typesupport::ProtobufTypeSupport;
using ::astra::typesupport::TypeSupportPtr;

namespace
{

    TypeSupportPtr make()
    {
        return std::make_shared<ProtobufTypeSupport<::astra::msg::v1::VehicleState>>(
            ::astra_generated::astra_msg_v1_VehicleState_type_name,
            ::astra_generated::astra_msg_v1_VehicleState_schema_hash);
    }

} // namespace

const char astra_generated::astra_msg_v1_VehicleState_type_name[] = "astra.msg.v1.VehicleState";

// hex(SHA-256(FileDescriptorSet(vehicle_state.proto)))[0:32]
// (docs/02-wire-protocol.md §5), derived with:
//   protoc --descriptor_set_out=vehicle_state.desc --include_imports
//          --proto_path=astra_typesupport/test/proto vehicle_state.proto
const char astra_generated::astra_msg_v1_VehicleState_schema_hash[] = "92ef11c1b9d65819860bd1e3d64d4bc1";

TypeSupportPtr astra_generated::astra_msg_v1_VehicleState_type_support()
{
    static TypeSupportPtr ts = make();
    return ts;
}

[[maybe_unused]] const bool astra_msg_v1_VehicleState_registered =
    ::astra::typesupport::register_type_support(astra_generated::astra_msg_v1_VehicleState_type_support());
