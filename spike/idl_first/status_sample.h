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
 *****************************************************************************/
#ifndef SPIKE_IDL_FIRST_STATUS_SAMPLE_H_
#define SPIKE_IDL_FIRST_STATUS_SAMPLE_H_

#include "status.h" /* idlc -l c output, generated into the build tree */

/* Fills every field of one frame with values a receiver can check. */
void spike_fill_status_snapshot(aos_status_msg_StatusSnapshot *sample,
                                int64_t stamp_ns);

/* Compares a received frame field by field against the filled one.
 * Returns 0 when every field matches, otherwise the number of mismatches. */
int spike_check_status_snapshot(const aos_status_msg_StatusSnapshot *sample);

#endif /* SPIKE_IDL_FIRST_STATUS_SAMPLE_H_ */
