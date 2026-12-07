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
#ifndef SPIKE_IDL_FIRST_SPIKE_UTIL_H_
#define SPIKE_IDL_FIRST_SPIKE_UTIL_H_

#include "dds/dds.h"

/* Every process in this spike joins the same domain, so both sides of the
 * cross-process test agree without extra plumbing. */
#define SPIKE_DOMAIN_ID 71

#define SPIKE_TOPIC_NAME "spike_status"

/* Prints dds_get_name() and dds_get_type_name() for a topic entity. */
void spike_print_topic_identity(const char *label, dds_entity_t topic);

/* Waits for topic_name to show up in the builtin DCPSTopic and prints the
 * type_name the DDS graph reports for it.
 * Returns 0 on success, -1 if the topic never appeared within timeout_ms. */
int spike_print_builtin_type_name(const char *label, dds_entity_t participant,
                                  const char *topic_name, int timeout_ms);

#endif /* SPIKE_IDL_FIRST_SPIKE_UTIL_H_ */
