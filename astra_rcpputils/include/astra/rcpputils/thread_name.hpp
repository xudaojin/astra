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
#ifndef ASTRA_RCPPUTILS_THREAD_NAME_HPP_
#define ASTRA_RCPPUTILS_THREAD_NAME_HPP_

#include <string>

namespace astra::rcpputils
{

    /// Name the calling thread, truncating @p name to the first 15 bytes.
    ///
    /// Linux limits a thread name to 16 bytes including the terminating NUL, so the
    /// name is cut at a byte boundary and a multi-byte UTF-8 sequence may be split.
    ///
    /// @throws std::invalid_argument when @p name is empty.
    /// @throws std::runtime_error when pthread_setname_np fails; the message
    ///   contains the truncated name and the platform error text.
    void set_thread_name(const std::string& name);

    /// Return the name of the calling thread (at most 15 bytes).
    ///
    /// Provided for diagnostics and tests; the name is whatever the platform stored,
    /// including the name of a thread that was never renamed by this module.
    ///
    /// @throws std::runtime_error when pthread_getname_np fails; the message
    ///   contains the platform error text.
    std::string get_thread_name();

} // namespace astra::rcpputils

#endif // ASTRA_RCPPUTILS_THREAD_NAME_HPP_
