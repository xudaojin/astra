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
#include "astra/rcutils/process.hpp"

#include <unistd.h>

#if defined(__linux__)
#include <sys/syscall.h>
#endif

extern "C" {

int32_t astra_rcutils_get_pid(void) { return static_cast<int32_t>(::getpid()); }

int32_t astra_rcutils_get_tid(void)
{
#if defined(__linux__) && defined(SYS_gettid)
    const long thread_id = ::syscall(SYS_gettid);
    if (thread_id > 0)
    {
        return static_cast<int32_t>(thread_id);
    }
#endif
    return astra_rcutils_get_pid();
}

} // extern "C"
