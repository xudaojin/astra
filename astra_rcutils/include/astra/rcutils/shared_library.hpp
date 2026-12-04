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
#ifndef ASTRA_RCUTILS_SHARED_LIBRARY_HPP_
#define ASTRA_RCUTILS_SHARED_LIBRARY_HPP_

#include "astra/rcutils/types.hpp"

extern "C" {

/// An opaque handle to a dynamically loaded library.
///
/// @c impl is module-private: callers must never dereference it, and copying the
/// struct and finalizing both copies would double-free.
struct astra_rcutils_shared_library_t
{
    void* impl;
};

/// Return a zero-initialized (uninitialized) library handle.
astra_rcutils_shared_library_t astra_rcutils_get_zero_initialized_shared_library(void);

/// Allocate the internal handle, moving to the "initialized, not loaded" state.
astra_rcutils_ret_t astra_rcutils_shared_library_init(astra_rcutils_shared_library_t* library);

/// Unload (when loaded) and release the internal handle. Idempotent.
astra_rcutils_ret_t astra_rcutils_shared_library_fini(astra_rcutils_shared_library_t* library);

/// Load @p library_path with dlopen(RTLD_NOW | RTLD_LOCAL).
astra_rcutils_ret_t astra_rcutils_shared_library_load(astra_rcutils_shared_library_t* library,
                                                      const char* library_path);

/// Unload the library. A no-op that returns OK when nothing is loaded.
astra_rcutils_ret_t astra_rcutils_shared_library_unload(astra_rcutils_shared_library_t* library);

/// Resolve @p symbol_name in the loaded library and store it in @p symbol.
astra_rcutils_ret_t astra_rcutils_shared_library_get_symbol(astra_rcutils_shared_library_t* library,
                                                            const char* symbol_name, void** symbol);

} // extern "C"

#endif // ASTRA_RCUTILS_SHARED_LIBRARY_HPP_
