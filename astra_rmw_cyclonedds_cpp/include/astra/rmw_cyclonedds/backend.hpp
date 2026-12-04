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
#ifndef ASTRA_RMW_CYCLONEDDS_BACKEND_HPP_
#define ASTRA_RMW_CYCLONEDDS_BACKEND_HPP_

#include <cstdint>

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// Registry key of this backend (Backend::Name(), BackendRegistry::Find()).
            inline constexpr const char* kBackendName = "cyclonedds";

            /// Prefix of every Result::message this module produces; the module name used by
            /// docs/00 §5 when a failure must be locatable from the text alone.
            inline constexpr const char* kErrorPrefix = "astra_rmw_cyclonedds";

            /// Wire protocol version this backend writes into astra::dds::WireMessage
            /// (docs/02-wire-protocol.md §2 and §8). A received sample with another major
            /// version is dropped; a higher minor version is still understood, because CDR
            /// allows trailing members.
            inline constexpr std::uint8_t kWireVersionMajor = 1;
            inline constexpr std::uint8_t kWireVersionMinor = 0;

            /// Bit 0 of WireMessage::flags: the payload holds Protobuf binary encoding.
            /// Every other bit is reserved and must stay 0 (docs/02-wire-protocol.md §2).
            inline constexpr std::uint8_t kWireFlagProtobufPayload = 0x01;

            // This header is the only public header of the module: it carries the identity
            // constants above and nothing that needs the Cyclone DDS headers, so a consumer
            // can name the backend without linking the DDS SDK.
            //
            // The plugin itself is described by astra/rmw/backend_registry.hpp: a library
            // that exports astra_rmw_backend_create(), astra_rmw_backend_destroy() and
            // astra_rmw_backend_abi_version(), and links only astra::rmw plus its vendor
            // SDK. This module's .so is one such library.

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_BACKEND_HPP_
