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
#ifndef ASTRA_PARAMETERS_SRC_PARAMETER_FILE_HPP_
#define ASTRA_PARAMETERS_SRC_PARAMETER_FILE_HPP_

/// The YAML-subset reader behind ParameterServer::load_from_file()
/// (`docs/design/astra_parameters.md` §3.8). Private to the module: it is not
/// installed and no public header includes it.

#include <string>
#include <vector>

#include "astra/parameters/parameter_server.hpp"

namespace astra
{
    namespace parameters
    {
        namespace detail
        {

            /// Parse @p path into name/value updates, in file order.
            ///
            /// Returns false and sets @p error to "path:line: message" for a syntax error or
            /// "path: message" for an I/O error. A valid file with no entries yields an
            /// empty list and true. Unsupported YAML constructs are errors; nothing is ever
            /// silently skipped.
            bool ParseParameterFile(const std::string& path, std::vector<ParameterUpdate>* updates, std::string* error);

        } // namespace detail
    } // namespace parameters
} // namespace astra

#endif // ASTRA_PARAMETERS_SRC_PARAMETER_FILE_HPP_
