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
#ifndef ASTRA_RCUTILS_FILESYSTEM_HPP_
#define ASTRA_RCUTILS_FILESYSTEM_HPP_

#include <cstddef>

#include "astra/rcutils/allocator.hpp"

extern "C" {

/// Set @p exists to whether @p path exists. A missing path is not an error.
astra_rcutils_ret_t astra_rcutils_exists(const char* path, bool* exists);

/// Set @p is_directory to whether @p path exists and is a directory.
astra_rcutils_ret_t astra_rcutils_is_directory(const char* path, bool* is_directory);

/// Set @p is_file to whether @p path exists and is a regular file.
astra_rcutils_ret_t astra_rcutils_is_file(const char* path, bool* is_file);

/// Join @p left and @p right with exactly one path separator at the boundary.
///
/// Empty operands are returned as-is (unless both are empty, yielding ""); when
/// only one side carries a separator it is reused, when both do the right-hand
/// leading slashes are dropped. Paths are otherwise not normalized.
astra_rcutils_ret_t astra_rcutils_join_path(const char* left, const char* right,
                                            const astra_rcutils_allocator_t* allocator, char** out);

} // extern "C"

#endif // ASTRA_RCUTILS_FILESYSTEM_HPP_
