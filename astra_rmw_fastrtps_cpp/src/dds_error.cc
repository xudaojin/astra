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
#include "astra/rmw_fastrtps/detail/dds_error.hpp"

#include <cstdint>
#include <string>

#include "astra/rmw_fastrtps/backend.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                /// Node of the (code, name) table; kept as data so the mapping is one place.
                struct CodeName
                {
                    std::uint32_t code;
                    const char* name;
                };

                constexpr CodeName kCodeNames[] = {
                    {DdsReturnCode::RETCODE_OK, "RETCODE_OK"},
                    {DdsReturnCode::RETCODE_ERROR, "RETCODE_ERROR"},
                    {DdsReturnCode::RETCODE_UNSUPPORTED, "RETCODE_UNSUPPORTED"},
                    {DdsReturnCode::RETCODE_BAD_PARAMETER, "RETCODE_BAD_PARAMETER"},
                    {DdsReturnCode::RETCODE_PRECONDITION_NOT_MET, "RETCODE_PRECONDITION_NOT_MET"},
                    {DdsReturnCode::RETCODE_OUT_OF_RESOURCES, "RETCODE_OUT_OF_RESOURCES"},
                    {DdsReturnCode::RETCODE_NOT_ENABLED, "RETCODE_NOT_ENABLED"},
                    {DdsReturnCode::RETCODE_IMMUTABLE_POLICY, "RETCODE_IMMUTABLE_POLICY"},
                    {DdsReturnCode::RETCODE_INCONSISTENT_POLICY, "RETCODE_INCONSISTENT_POLICY"},
                    {DdsReturnCode::RETCODE_ALREADY_DELETED, "RETCODE_ALREADY_DELETED"},
                    {DdsReturnCode::RETCODE_TIMEOUT, "RETCODE_TIMEOUT"},
                    {DdsReturnCode::RETCODE_NO_DATA, "RETCODE_NO_DATA"},
                    {DdsReturnCode::RETCODE_ILLEGAL_OPERATION, "RETCODE_ILLEGAL_OPERATION"},
                    {DdsReturnCode::RETCODE_NOT_ALLOWED_BY_SECURITY, "RETCODE_NOT_ALLOWED_BY_SECURITY"},
                };

            } // namespace

            std::string ReturnCodeName(std::uint32_t code)
            {
                for (const CodeName& entry : kCodeNames)
                {
                    if (entry.code == code)
                    {
                        return entry.name;
                    }
                }
                // Not a well known code: keep the raw value so the report can still be
                // resolved instead of printing a generic "unknown".
                return "UNKNOWN(" + std::to_string(code) + ")";
            }

            ErrorCode ReturnCodeCategory(std::uint32_t code)
            {
                switch (code)
                {
                case DdsReturnCode::RETCODE_OK:
                    return ErrorCode::kOk;
                case DdsReturnCode::RETCODE_UNSUPPORTED:
                    return ErrorCode::kUnsupported;
                case DdsReturnCode::RETCODE_BAD_PARAMETER:
                    return ErrorCode::kInvalidArgument;
                case DdsReturnCode::RETCODE_IMMUTABLE_POLICY:
                case DdsReturnCode::RETCODE_INCONSISTENT_POLICY:
                    return ErrorCode::kQosIncompatible;
                case DdsReturnCode::RETCODE_NOT_ENABLED:
                case DdsReturnCode::RETCODE_ALREADY_DELETED:
                    return ErrorCode::kNotInitialized;
                case DdsReturnCode::RETCODE_TIMEOUT:
                    return ErrorCode::kTimeout;
                default:
                    return ErrorCode::kBackendFailure;
                }
            }

            Result ReturnCodeFailure(const DdsReturnCode& code, const std::string& where)
            {
                return Result::Error(ReturnCodeCategory(code()), where + " failed: " + ReturnCodeName(code()));
            }

            Result LocalFailure(ErrorCode code, const std::string& where, const std::string& detail)
            {
                return Result::Error(code, ErrorText(where + ": " + detail));
            }

            std::string ErrorText(const std::string& detail) { return std::string(kErrorPrefix) + ": " + detail; }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
