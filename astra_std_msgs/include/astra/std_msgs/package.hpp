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
 * @date    2026-12-07
 *****************************************************************************/
#ifndef ASTRA_STD_MSGS_PACKAGE_HPP_
#define ASTRA_STD_MSGS_PACKAGE_HPP_

namespace astra
{
    namespace std_msgs
    {

        /// Name of this message package.
        ///
        /// It is the directory the type registry of the package is installed into,
        /// <prefix>/share/astra/types/astra_std_msgs/index.json (docs/09-type-registry.md
        /// section 2): what a tool that has to decode a payload without linking this
        /// library looks the schema up in. The generated types themselves live in the IDL
        /// namespace astra_std_msgs::msg, because an IDL module maps to a C++ namespace
        /// verbatim (docs/design/astra_std_msgs.md section 3).
        const char* package_name() noexcept;

    } // namespace std_msgs
} // namespace astra

#endif // ASTRA_STD_MSGS_PACKAGE_HPP_
