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
#ifndef ASTRA_RCPPUTILS_SHARED_LIBRARY_HPP_
#define ASTRA_RCPPUTILS_SHARED_LIBRARY_HPP_

#include <string>

#include "astra/rcpputils/exceptions.hpp"
#include "astra/rcutils/shared_library.hpp"
#include "astra/rcutils/types.hpp"

namespace astra::rcpputils
{

    /// RAII owner of a dynamically loaded library.
    ///
    /// The constructor loads the library (dlopen with RTLD_NOW | RTLD_LOCAL) and
    /// throws when that fails, so a successfully constructed object is always usable
    /// for symbol lookup. The destructor unloads it. Instances are not copyable;
    /// move construction and move assignment transfer ownership and leave the source
    /// object empty (an empty object cannot resolve symbols).
    ///
    /// Thread safety: a lookup and a destruction of the same instance must not run
    /// concurrently; different instances are independent.
    class SharedLibrary
    {
    public:
        /// Load @p library_path.
        ///
        /// @throws std::runtime_error when the library cannot be loaded. The message
        ///   is the astra_rcutils error state text, for example
        ///   "ASTRA_RCUTILS_RET_ERROR: shared_library.cc:87:
        ///   astra_rcutils_shared_library_load: dlopen('/x/libnope.so') failed:
        ///   /x/libnope.so: cannot open shared object file: No such file or
        ///   directory", so it always contains the loader's own text.
        explicit SharedLibrary(const std::string& library_path);

        SharedLibrary(SharedLibrary&& other) noexcept;
        SharedLibrary& operator=(SharedLibrary&& other) noexcept;

        /// Unload the library. A dlclose() failure cannot be reported from a
        /// destructor, so it is dropped (the handle then stays loaded).
        ~SharedLibrary();

        SharedLibrary(const SharedLibrary&) = delete;
        SharedLibrary& operator=(const SharedLibrary&) = delete;

        /// Resolve @p symbol_name and reinterpret it as @p T.
        ///
        /// @p T is normally a function pointer such as int (*)(int, int). The address
        /// is returned as-is: it must match the symbol's real signature, which the
        /// dynamic loader cannot check.
        ///
        /// @throws std::runtime_error when the symbol is missing (the message contains
        ///   "ASTRA_RCUTILS_RET_NOT_FOUND", dlsym()'s own text and the symbol name) or
        ///   when the object is empty, e.g. moved-from (the message contains
        ///   "ASTRA_RCUTILS_RET_INVALID_STATE" and "library is not initialized").
        template <typename T>
        T get_symbol(const std::string& symbol_name)
        {
            void* symbol = nullptr;
            const astra_rcutils_ret_t ret =
                astra_rcutils_shared_library_get_symbol(&library_, symbol_name.c_str(), &symbol);
            if (ret != ASTRA_RCUTILS_RET_OK)
            {
                throw_from_rcutils_ret(ret);
            }
            return reinterpret_cast<T>(symbol);
        }

    private:
        astra_rcutils_shared_library_t library_;
    };

} // namespace astra::rcpputils

#endif // ASTRA_RCPPUTILS_SHARED_LIBRARY_HPP_
