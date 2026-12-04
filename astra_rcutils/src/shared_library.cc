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
#include "astra/rcutils/shared_library.hpp"

#include <dlfcn.h>

#include <cstdio>
#include <new>

#include "astra/rcutils/error_handling.hpp"

namespace
{

    struct SharedLibraryImpl
    {
        void* handle; // nullptr means "initialized but not loaded"
    };

    constexpr size_t kDlErrorTextCapacity = 512;

    /// Copy the current dlerror() text into @p buffer, which is always null-terminated.
    void capture_dl_error(char* buffer, size_t capacity)
    {
        const char* error = ::dlerror();
        if (error == nullptr)
        {
            std::snprintf(buffer, capacity, "unknown dynamic loader error");
            return;
        }
        std::snprintf(buffer, capacity, "%s", error);
    }

    SharedLibraryImpl* get_impl(astra_rcutils_shared_library_t* library)
    {
        return static_cast<SharedLibraryImpl*>(library->impl);
    }

} // namespace

extern "C" {

astra_rcutils_shared_library_t astra_rcutils_get_zero_initialized_shared_library(void)
{
    astra_rcutils_shared_library_t library = {nullptr};
    return library;
}

astra_rcutils_ret_t astra_rcutils_shared_library_init(astra_rcutils_shared_library_t* library)
{
    if (library == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_shared_library_init: 'library' must not be null");
    }
    if (library->impl != nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_shared_library_init: library is already initialized");
    }
    SharedLibraryImpl* impl = new (std::nothrow) SharedLibraryImpl{nullptr};
    if (impl == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_shared_library_init: failed to allocate the library handle");
    }
    library->impl = impl;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_shared_library_load(astra_rcutils_shared_library_t* library, const char* library_path)
{
    if (library == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_shared_library_load: 'library' must not be null");
    }
    if (library->impl == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_shared_library_load: library is not initialized");
    }
    if (library_path == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_shared_library_load: 'library_path' must not be null");
    }
    if (library_path[0] == '\0')
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_shared_library_load: 'library_path' must not be empty");
    }
    SharedLibraryImpl* impl = get_impl(library);
    if (impl->handle != nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_shared_library_load: library is already loaded");
    }
    (void)::dlerror();
    void* handle = ::dlopen(library_path, RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr)
    {
        char dl_error[kDlErrorTextCapacity];
        capture_dl_error(dl_error, sizeof(dl_error));
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                           "astra_rcutils_shared_library_load: dlopen('%s') failed: %s", library_path,
                                           dl_error);
    }
    impl->handle = handle;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_shared_library_unload(astra_rcutils_shared_library_t* library)
{
    if (library == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_shared_library_unload: 'library' must not be null");
    }
    if (library->impl == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_shared_library_unload: library is not initialized");
    }
    SharedLibraryImpl* impl = get_impl(library);
    if (impl->handle == nullptr)
    {
        return ASTRA_RCUTILS_RET_OK;
    }
    (void)::dlerror();
    if (::dlclose(impl->handle) != 0)
    {
        char dl_error[kDlErrorTextCapacity];
        capture_dl_error(dl_error, sizeof(dl_error));
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                           "astra_rcutils_shared_library_unload: dlclose failed: %s", dl_error);
    }
    impl->handle = nullptr;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_shared_library_get_symbol(astra_rcutils_shared_library_t* library,
                                                            const char* symbol_name, void** symbol)
{
    if (symbol != nullptr)
    {
        *symbol = nullptr;
    }
    if (library == nullptr || symbol_name == nullptr || symbol == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_shared_library_get_symbol: 'library', 'symbol_name' and "
                                           "'symbol' must not be null");
    }
    if (symbol_name[0] == '\0')
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_shared_library_get_symbol: 'symbol_name' must not be empty");
    }
    if (library->impl == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_shared_library_get_symbol: library is not initialized");
    }
    SharedLibraryImpl* impl = get_impl(library);
    if (impl->handle == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_shared_library_get_symbol: library is not loaded");
    }
    (void)::dlerror();
    void* address = ::dlsym(impl->handle, symbol_name);
    if (address == nullptr)
    {
        const char* error = ::dlerror();
        if (error != nullptr)
        {
            char dl_error[kDlErrorTextCapacity];
            std::snprintf(dl_error, sizeof(dl_error), "%s", error);
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NOT_FOUND,
                                               "astra_rcutils_shared_library_get_symbol: dlsym('%s') failed: %s",
                                               symbol_name, dl_error);
        }
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NOT_FOUND,
                                           "astra_rcutils_shared_library_get_symbol: dlsym('%s') returned a null "
                                           "address",
                                           symbol_name);
    }
    *symbol = address;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_shared_library_fini(astra_rcutils_shared_library_t* library)
{
    if (library == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_shared_library_fini: 'library' must not be null");
    }
    if (library->impl == nullptr)
    {
        return ASTRA_RCUTILS_RET_OK;
    }
    const astra_rcutils_ret_t unload_ret = astra_rcutils_shared_library_unload(library);
    if (unload_ret != ASTRA_RCUTILS_RET_OK)
    {
        return unload_ret;
    }
    delete get_impl(library);
    library->impl = nullptr;
    return ASTRA_RCUTILS_RET_OK;
}

} // extern "C"
