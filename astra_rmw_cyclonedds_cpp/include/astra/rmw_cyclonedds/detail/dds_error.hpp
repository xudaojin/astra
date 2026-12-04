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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_DDS_ERROR_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_DDS_ERROR_HPP_

#include <string>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// Textual name of @p code, for example "OUT_OF_RESOURCES".
            ///
            /// One implementation for the whole module: the names are part of the
            /// diagnostics contract (docs/00 §5 shows the exact shape of an error text), so
            /// they must not be spelled out at each call site.
            std::string DdsErrorName(dds_return_t code);

            /// The rmw failure class @p code belongs to.
            ErrorCode DdsErrorCategory(dds_return_t code);

            /// Result of a failed vendor call: "astra_rmw_cyclonedds: <where> failed: NAME".
            ///
            /// @param code  what the vendor returned.
            /// @param where the vendor API name, for example "dds_create_writer".
            Result DdsFailure(dds_return_t code, const std::string& where);

            /// Result of a failure this module detected itself:
            /// "astra_rmw_cyclonedds: <where>: <detail>".
            Result LocalFailure(ErrorCode code, const std::string& where, const std::string& detail);

            /// The module prefix plus @p detail, used where only text is available.
            std::string ErrorText(const std::string& detail);

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_DDS_ERROR_HPP_
