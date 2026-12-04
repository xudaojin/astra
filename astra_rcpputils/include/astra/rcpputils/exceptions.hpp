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
#ifndef ASTRA_RCPPUTILS_EXCEPTIONS_HPP_
#define ASTRA_RCPPUTILS_EXCEPTIONS_HPP_

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/types.hpp"

namespace astra::rcpputils
{

    /// Throw std::runtime_error describing a failed astra_rcutils return code.
    ///
    /// The message is "<return code name>: <calling thread error state text>", for
    /// example
    /// "ASTRA_RCUTILS_RET_NULL_ARGUMENT: string.cc:37: astra_rcutils_strdup: 'string'
    /// must not be null". The error state is not reset, so a caller that catches
    /// the exception can still log it.
    ///
    /// @p ret == ASTRA_RCUTILS_RET_OK is a programming error: it still throws, with
    /// the message "ASTRA_RCUTILS_RET_OK: <error state text>".
    [[noreturn]] void throw_from_rcutils_ret(astra_rcutils_ret_t ret);

    /// Throw through throw_from_rcutils_ret unless @p ret is ASTRA_RCUTILS_RET_OK.
    void ensure_ok(astra_rcutils_ret_t ret);

} // namespace astra::rcpputils

#endif // ASTRA_RCPPUTILS_EXCEPTIONS_HPP_
