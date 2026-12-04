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
#ifndef ASTRA_RCUTILS_PROCESS_HPP_
#define ASTRA_RCUTILS_PROCESS_HPP_

#include <cstdint>

extern "C" {

/// Return the calling process id. Never fails.
int32_t astra_rcutils_get_pid(void);

/// Return the calling thread id (Linux gettid). Falls back to the process id
/// when the platform cannot provide a kernel thread id. Never fails.
int32_t astra_rcutils_get_tid(void);

} // extern "C"

#endif // ASTRA_RCUTILS_PROCESS_HPP_
