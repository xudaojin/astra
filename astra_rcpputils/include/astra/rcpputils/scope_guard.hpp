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
#ifndef ASTRA_RCPPUTILS_SCOPE_GUARD_HPP_
#define ASTRA_RCPPUTILS_SCOPE_GUARD_HPP_

#include <type_traits>
#include <utility>

namespace astra::rcpputils
{

    /// Executes a callable exactly once when the guard leaves scope.
    ///
    /// The callable runs in the destructor unless dismiss() was called or the
    /// obligation was moved into another guard, so it must not throw: an exception
    /// escaping it during stack unwinding calls std::terminate().
    ///
    /// Not copyable; move construction transfers the obligation and leaves the
    /// moved-from guard dismissed. Move assignment is deleted, because assigning
    /// onto a live guard would need to decide between executing and dropping the
    /// pending action.
    template <typename Callable>
    class ScopeGuard
    {
    public:
        explicit ScopeGuard(Callable callable) : callable_(std::move(callable)), dismissed_(false) {}

        ScopeGuard(ScopeGuard&& other) noexcept(std::is_nothrow_move_constructible<Callable>::value) :
            callable_(std::move(other.callable_)), dismissed_(other.dismissed_)
        {
            other.dismissed_ = true;
        }

        ScopeGuard(const ScopeGuard&) = delete;
        ScopeGuard& operator=(const ScopeGuard&) = delete;
        ScopeGuard& operator=(ScopeGuard&&) = delete;

        ~ScopeGuard()
        {
            if (!dismissed_)
            {
                callable_();
            }
        }

        /// Drop the pending action; the callable is never invoked afterwards.
        void dismiss() noexcept { dismissed_ = true; }

    private:
        Callable callable_;
        bool dismissed_;
    };

    /// Wrap @p callable into a ScopeGuard whose type is deduced from the callable.
    ///
    /// @code
    /// auto guard = astra::rcpputils::make_scope_guard([]() { cleanup(); });
    /// @endcode
    template <typename Callable>
    ScopeGuard<std::decay_t<Callable>> make_scope_guard(Callable&& callable)
    {
        return ScopeGuard<std::decay_t<Callable>>(std::forward<Callable>(callable));
    }

} // namespace astra::rcpputils

#endif // ASTRA_RCPPUTILS_SCOPE_GUARD_HPP_
