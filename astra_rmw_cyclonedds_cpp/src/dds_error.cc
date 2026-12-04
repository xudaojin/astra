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
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"

#include <cstdint>
#include <string>

#include <dds/dds.h>

#include "astra/rmw_cyclonedds/backend.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                /// Node of the (code, name) table; kept as data so the mapping is one place.
                struct CodeName
                {
                    dds_return_t code;
                    const char* name;
                };

                constexpr CodeName kCodeNames[] = {
                    {DDS_RETCODE_OK, "OK"},
                    {DDS_RETCODE_ERROR, "ERROR"},
                    {DDS_RETCODE_UNSUPPORTED, "UNSUPPORTED"},
                    {DDS_RETCODE_BAD_PARAMETER, "BAD_PARAMETER"},
                    {DDS_RETCODE_PRECONDITION_NOT_MET, "PRECONDITION_NOT_MET"},
                    {DDS_RETCODE_OUT_OF_RESOURCES, "OUT_OF_RESOURCES"},
                    {DDS_RETCODE_NOT_ENABLED, "NOT_ENABLED"},
                    {DDS_RETCODE_IMMUTABLE_POLICY, "IMMUTABLE_POLICY"},
                    {DDS_RETCODE_INCONSISTENT_POLICY, "INCONSISTENT_POLICY"},
                    {DDS_RETCODE_ALREADY_DELETED, "ALREADY_DELETED"},
                    {DDS_RETCODE_TIMEOUT, "TIMEOUT"},
                    {DDS_RETCODE_NO_DATA, "NO_DATA"},
                    {DDS_RETCODE_ILLEGAL_OPERATION, "ILLEGAL_OPERATION"},
                };

            } // namespace

            std::string DdsErrorName(dds_return_t code)
            {
                for (const CodeName& entry : kCodeNames)
                {
                    if (entry.code == code)
                    {
                        return entry.name;
                    }
                }
                // Not a well known code (a library newer than this module may add one): keep the
                // raw value so the report can still be resolved. dds_err_str() is deprecated and
                // would make the zero warning contract of the module impossible.
                return "UNKNOWN(" + std::to_string(code) + ")";
            }

            ErrorCode DdsErrorCategory(dds_return_t code)
            {
                switch (code)
                {
                case DDS_RETCODE_UNSUPPORTED:
                case DDS_RETCODE_NOT_ENABLED:
                    return ErrorCode::kUnsupported;
                case DDS_RETCODE_BAD_PARAMETER:
                    return ErrorCode::kInvalidArgument;
                case DDS_RETCODE_INCONSISTENT_POLICY:
                case DDS_RETCODE_IMMUTABLE_POLICY:
                    return ErrorCode::kQosIncompatible;
                case DDS_RETCODE_ALREADY_DELETED:
                    return ErrorCode::kNotInitialized;
                case DDS_RETCODE_TIMEOUT:
                    return ErrorCode::kTimeout;
                default:
                    return ErrorCode::kBackendFailure;
                }
            }

            Result DdsFailure(dds_return_t code, const std::string& where)
            {
                return Result::Error(DdsErrorCategory(code), where + " failed: " + DdsErrorName(code));
            }

            Result LocalFailure(ErrorCode code, const std::string& where, const std::string& detail)
            {
                return Result::Error(code, ErrorText(where + ": " + detail));
            }

            std::string ErrorText(const std::string& detail) { return std::string(kErrorPrefix) + ": " + detail; }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
