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
#ifndef ASTRA_PARAMETERS_PARAMETER_DESCRIPTOR_HPP_
#define ASTRA_PARAMETERS_PARAMETER_DESCRIPTOR_HPP_

/// Everything a declaration says about one parameter besides its value
/// (`docs/design/astra_parameters.md` §3.3).

#include <cstdint>
#include <string>

#include "astra/parameters/parameter_value.hpp"

namespace astra
{
    namespace parameters
    {

        /// The static description of a parameter.
        ///
        /// Fields:
        /// - name: filled by the server with the name the caller declared; a value in
        ///   this field is replaced (the name argument is authoritative).
        /// - type: the declared type; declare_parameter<T>() rejects a descriptor whose
        ///   type differs from T, so the declared and the stored type can never diverge.
        /// - read_only: every set is rejected with a reason; the initial value is the
        ///   one passed to declare_parameter().
        /// - has_range: enable the bounds below. Allowed for the four numeric types only;
        ///   for an array the bounds apply to every element. When false the four bound
        ///   fields are ignored.
        /// - integer_min/integer_max: inclusive bounds for kInt64/kInt64Array. They are
        ///   ignored for kDouble/kDoubleArray (a double declaration uses the double
        ///   fields even when it has an integral value).
        /// - double_min/double_max: inclusive bounds for kDouble/kDoubleArray.
        /// - description: free text for diagnostics and tooling; the server never reads it.
        struct ParameterDescriptor
        {
            std::string name;
            ParameterType type = ParameterType::kBool;
            bool read_only = false;
            bool has_range = false;
            std::int64_t integer_min = 0;
            std::int64_t integer_max = 0;
            double double_min = 0.0;
            double double_max = 0.0;
            std::string description;
        };

    } // namespace parameters
} // namespace astra

#endif // ASTRA_PARAMETERS_PARAMETER_DESCRIPTOR_HPP_
