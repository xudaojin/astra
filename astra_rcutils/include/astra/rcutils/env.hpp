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
#ifndef ASTRA_RCUTILS_ENV_HPP_
#define ASTRA_RCUTILS_ENV_HPP_

#include "astra/rcutils/allocator.hpp"

extern "C" {

/// Read environment variable @p name into a newly allocated string.
///
/// A missing variable is not an error: ASTRA_RCUTILS_RET_OK is returned and
/// @p *value is set to null. An existing but empty variable yields "".
astra_rcutils_ret_t astra_rcutils_get_env(const char* name, const astra_rcutils_allocator_t* allocator, char** value);

} // extern "C"

#endif // ASTRA_RCUTILS_ENV_HPP_
