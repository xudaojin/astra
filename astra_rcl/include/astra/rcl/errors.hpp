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
#ifndef ASTRA_RCL_ERRORS_HPP_
#define ASTRA_RCL_ERRORS_HPP_

/// Error reporting of the C ABI (docs/design/astra_rcl.md §3.3).

#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// Stable name of @p ret, for example "ASTRA_RCL_RET_TIMEOUT".
///
/// Never null: a value outside the enumeration maps to "ASTRA_RCL_RET_UNKNOWN".
/// The strings are part of the diagnostics contract and must not be renamed.
ASTRA_RCL_EXPORT const char* astra_rcl_ret_to_string(astra_rcl_ret_t ret);

/// The calling thread's error message, or "" when no error is set.
///
/// Never null. The pointer is valid until the next failing call on this thread,
/// which is why callers copy it before doing anything else.
ASTRA_RCL_EXPORT const char* astra_rcl_get_error_string(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_ERRORS_HPP_ */
