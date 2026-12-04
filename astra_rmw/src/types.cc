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
#include "astra/rmw/types.hpp"

#include <cstddef>
#include <utility>

namespace astra
{
    namespace rmw
    {

        namespace
        {

            /// One name per ErrorCode, in declaration order. The static_assert below keeps
            /// the table and the enum from drifting apart: forgetting a new code fails the
            /// build instead of returning "kUnknown" for a real failure.
            constexpr const char* kErrorCodeNames[] = {
                "kOk",
                "kInvalidArgument",
                "kNotInitialized",
                "kAlreadyExists",
                "kNotFound",
                "kQosIncompatible",
                "kSchemaMismatch",
                "kProtocolVersionMismatch",
                "kSerializeFailed",
                "kDeserializeFailed",
                "kBackendFailure",
                "kUnsupported",
                "kTimeout",
            };

            static_assert(sizeof(kErrorCodeNames) / sizeof(kErrorCodeNames[0]) ==
                              static_cast<std::size_t>(ErrorCode::kTimeout) + 1,
                          "ErrorCode and kErrorCodeNames have drifted apart");

        } // namespace

        Result Result::Ok() { return Result{}; }

        Result Result::Error(ErrorCode code, std::string message)
        {
            Result result;
            result.code = code;
            result.message = std::move(message);
            return result;
        }

        const char* Result::code_name() const
        {
            const auto index = static_cast<std::size_t>(code);
            if (index >= sizeof(kErrorCodeNames) / sizeof(kErrorCodeNames[0]))
            {
                return "kUnknown";
            }
            return kErrorCodeNames[index];
        }

    } // namespace rmw
} // namespace astra
