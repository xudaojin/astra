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
#ifndef ASTRA_RCUTILS_TIME_HPP_
#define ASTRA_RCUTILS_TIME_HPP_

#include <cstdint>

#include "astra/rcutils/types.hpp"

extern "C" {

/// Store the current CLOCK_REALTIME value (nanoseconds since the Unix epoch).
astra_rcutils_ret_t astra_rcutils_system_time_now(astra_rcutils_time_point_value_t* now);

/// Store the current CLOCK_MONOTONIC value in nanoseconds.
/// Successful calls are monotonically non-decreasing (kernel guarantee).
astra_rcutils_ret_t astra_rcutils_steady_time_now(astra_rcutils_time_point_value_t* now);

/// Split nanoseconds with floor semantics: seconds = floor(ns / 1e9) and
/// nanoseconds_part in [0, 1e9). Fails when seconds do not fit in int32.
astra_rcutils_ret_t astra_rcutils_nanoseconds_to_seconds(int64_t nanoseconds, int32_t* seconds,
                                                         uint32_t* nanoseconds_part);

/// Combine seconds and nanoseconds (< 1e9) into nanoseconds.
astra_rcutils_ret_t astra_rcutils_seconds_to_nanoseconds(int32_t seconds, uint32_t nanoseconds,
                                                         int64_t* nanoseconds_out);

} // extern "C"

#endif // ASTRA_RCUTILS_TIME_HPP_
