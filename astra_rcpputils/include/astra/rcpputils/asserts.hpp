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
#ifndef ASTRA_RCPPUTILS_ASSERTS_HPP_
#define ASTRA_RCPPUTILS_ASSERTS_HPP_

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/types.hpp"

namespace astra::rcpputils
{
    namespace detail
    {

        /// The calling thread's astra_rcutils error state text, or a placeholder.
        inline std::string error_state_text()
        {
            const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
            if (state == nullptr || state->message == nullptr)
            {
                return std::string("<no error state set>");
            }
            return std::string(state->message);
        }

        /// Stream sink behind ASTRA_CHECK / ASTRA_CHECK_OK.
        ///
        /// The macro builds this object, streams the diagnostic into it, and the end of
        /// the full expression destroys it; the destructor writes
        /// "<file>:<line>: ASTRA_CHECK failed: <condition>: <message>" to stderr and
        /// calls std::abort(). Using a destructor keeps the site's source location while
        /// letting the message be an arbitrary stream expression.
        class CheckFailure
        {
        public:
            CheckFailure(const char* file, int line, const char* condition) :
                file_(file), line_(line), condition_(condition)
            {
            }

            CheckFailure(const CheckFailure&) = delete;
            CheckFailure& operator=(const CheckFailure&) = delete;

            ~CheckFailure()
            {
                const std::string message = stream_.str();
                std::fprintf(stderr, "%s:%d: ASTRA_CHECK failed: %s%s%s\n", file_, line_, condition_,
                             message.empty() ? "" : ": ", message.c_str());
                std::fflush(stderr);
                std::abort();
            }

            template <typename Value>
            CheckFailure& operator<<(const Value& value)
            {
                stream_ << value;
                return *this;
            }

        private:
            const char* file_;
            int line_;
            const char* condition_;
            std::ostringstream stream_;
        };

    } // namespace detail
} // namespace astra::rcpputils

/// Abort the process with a message unless @p condition holds.
///
/// For unrecoverable programming errors only: a violated invariant, a null
/// pointer that the API never returns, an enum value outside its range.
/// Recoverable failures belong in a return code or an exception.
///
/// @p message is a stream expression, so both
/// ASTRA_CHECK(size > 0, "size must be positive") and
/// ASTRA_CHECK(size > 0, "size=" << size) work. The failure writes
/// "<file>:<line>: ASTRA_CHECK failed: <condition>: <message>" to stderr and
/// calls std::abort(), which raises SIGABRT and never unwinds the stack. The
/// check is unconditional: release builds keep it, because a violated assertion
/// here is a bug, not a diagnostic.
#define ASTRA_CHECK(condition, message)                                                                                \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ::astra::rcpputils::detail::CheckFailure(__FILE__, __LINE__, #condition) << message;                       \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

/// Abort the process unless @p ret is ASTRA_RCUTILS_RET_OK.
///
/// Same contract as ASTRA_CHECK, and the diagnostic additionally contains the
/// return code name and the calling thread's error state text, so the failing C
/// call is named in the message.
#define ASTRA_CHECK_OK(ret)                                                                                            \
    do                                                                                                                 \
    {                                                                                                                  \
        const astra_rcutils_ret_t astra_rcpputils_check_ret_value = (ret);                                             \
        if (astra_rcpputils_check_ret_value != ASTRA_RCUTILS_RET_OK)                                                   \
        {                                                                                                              \
            ::astra::rcpputils::detail::CheckFailure(__FILE__, __LINE__, #ret)                                         \
                << ::astra_rcutils_ret_to_string(astra_rcpputils_check_ret_value) << ": "                              \
                << ::astra::rcpputils::detail::error_state_text();                                                     \
        }                                                                                                              \
    }                                                                                                                  \
    while (0)

#endif // ASTRA_RCPPUTILS_ASSERTS_HPP_
