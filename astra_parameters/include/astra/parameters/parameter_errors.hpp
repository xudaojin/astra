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
#ifndef ASTRA_PARAMETERS_PARAMETER_ERRORS_HPP_
#define ASTRA_PARAMETERS_PARAMETER_ERRORS_HPP_

/// The exceptions of the parameter library
/// (`docs/design/astra_parameters.md` §3.6).
///
/// Every message names the parameter and the operation that failed, e.g.
/// "parameter 'max_speed' is not declared", so a log line is enough to locate
/// the fault.

#include <stdexcept>
#include <string>

namespace astra
{
    namespace parameters
    {

        /// Base class of every exception this library raises.
        class ParameterError : public std::runtime_error
        {
        public:
            explicit ParameterError(const std::string& message) : std::runtime_error(message) {}
        };

        /// A value was accessed as a type it does not have, or a declared type does not
        /// match the value that was supplied for it.
        class ParameterTypeError : public ParameterError
        {
        public:
            explicit ParameterTypeError(const std::string& message) : ParameterError(message) {}
        };

        /// An operation named a parameter that was never declared.
        class ParameterNotDeclaredError : public ParameterError
        {
        public:
            explicit ParameterNotDeclaredError(const std::string& name) :
                ParameterError("parameter '" + name + "' is not declared"), name_(name)
            {
            }

            /// The name the caller asked for.
            const std::string& parameter_name() const noexcept { return name_; }

        private:
            std::string name_;
        };

        /// declare_parameter() was called for a name that is already declared.
        class ParameterAlreadyDeclaredError : public ParameterError
        {
        public:
            explicit ParameterAlreadyDeclaredError(const std::string& name) :
                ParameterError("parameter '" + name + "' is already declared"), name_(name)
            {
            }

            /// The name that was already in use.
            const std::string& parameter_name() const noexcept { return name_; }

        private:
            std::string name_;
        };

    } // namespace parameters
} // namespace astra

#endif // ASTRA_PARAMETERS_PARAMETER_ERRORS_HPP_
