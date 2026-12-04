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
#ifndef ASTRA_RMW_FASTRTPS_SRC_DDS_ERROR_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_DDS_ERROR_HPP_

#include <cstdint>
#include <string>

#include <fastrtps/types/TypesBase.h>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            using DdsReturnCode = eprosima::fastrtps::types::ReturnCode_t;

            /// Textual name of @p code, for example "RETCODE_OUT_OF_RESOURCES".
            ///
            /// One table for the whole module: the names are part of the diagnostics
            /// contract (docs/00 §5 shows the exact shape of an error text), so they must
            /// not be spelled out at each call site.
            std::string ReturnCodeName(std::uint32_t code);

            /// The rmw failure class a vendor return code belongs to.
            ///
            /// RETCODE_PRECONDITION_NOT_MET deliberately maps to kBackendFailure: the
            /// meaning depends on the call site (a duplicate attach is kAlreadyExists, a
            /// deleted entity is kNotInitialized), so the callers that know the context
            /// override it instead of inheriting a guess (docs/design §5.1).
            ErrorCode ReturnCodeCategory(std::uint32_t code);

            /// Result of a failed vendor call: "astra_rmw_fastrtps: <where> failed: NAME".
            ///
            /// @param code  what the vendor returned.
            /// @param where the vendor API name, for example "create_datawriter".
            Result ReturnCodeFailure(const DdsReturnCode& code, const std::string& where);

            /// Result of a failure this module detected itself:
            /// "astra_rmw_fastrtps: <where>: <detail>".
            Result LocalFailure(ErrorCode code, const std::string& where, const std::string& detail);

            /// The module prefix plus @p detail, used where only text is available.
            std::string ErrorText(const std::string& detail);

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_DDS_ERROR_HPP_
