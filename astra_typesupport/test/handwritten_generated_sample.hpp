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
#ifndef ASTRA_TYPESUPPORT_TEST_HANDWRITTEN_GENERATED_SAMPLE_HPP_
#define ASTRA_TYPESUPPORT_TEST_HANDWRITTEN_GENERATED_SAMPLE_HPP_

// Handwritten stand-in for the "vehicle_state.astra.hpp" that astra_idl will
// generate; the shape is the frozen contract of
// docs/design/astra_typesupport.md §3.4 and must stay byte for byte compatible
// with what the generator emits. The message is the test-only
// test/proto/vehicle_state.proto (namespace astra::msg::v1).

#include "astra/typesupport/type_support.hpp"

namespace astra_generated
{

    extern const char astra_msg_v1_VehicleState_type_name[];
    extern const char astra_msg_v1_VehicleState_schema_hash[];
    ::astra::typesupport::TypeSupportPtr astra_msg_v1_VehicleState_type_support();

} // namespace astra_generated

#endif // ASTRA_TYPESUPPORT_TEST_HANDWRITTEN_GENERATED_SAMPLE_HPP_
