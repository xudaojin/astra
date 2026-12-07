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
#include "spike_util.h"

#include <stdio.h>
#include <string.h>

#include "dds/ddsrt/time.h"

void spike_print_topic_identity(const char *label, dds_entity_t topic)
{
  char name[256] = { 0 };
  char type_name[256] = { 0 };
  (void)dds_get_name(topic, name, sizeof(name));
  (void)dds_get_type_name(topic, type_name, sizeof(type_name));
  printf("[%s] dds_get_name(topic)=%s\n", label, name);
  printf("[%s] dds_get_type_name(topic)=%s\n", label, type_name);
  fflush(stdout);
}

int spike_print_builtin_type_name(const char *label, dds_entity_t participant,
                                  const char *topic_name, int timeout_ms)
{
  dds_entity_t reader;
  int waited_ms = 0;
  int found = 0;

  reader = dds_create_reader(participant, DDS_BUILTIN_TOPIC_DCPSTOPIC, NULL, NULL);
  if (reader < 0) {
    fprintf(stderr, "[%s] builtin DCPSTopic reader failed: %s\n", label,
            dds_strretcode(reader));
    return -1;
  }

  while (!found && waited_ms <= timeout_ms) {
    void *samples[16] = { 0 };
    dds_sample_info_t si[16];
    dds_return_t n;
    dds_return_t i;

    /* Builtin samples are LOANS: read them and hand the loan back with
     * dds_return_loan. Freeing them with dds_builtintopic_free_topic (which is
     * meant for copies) double frees when the reader is deleted. */
    n = dds_read(reader, samples, si, 16, 16);
    if (n < 0) {
      fprintf(stderr, "[%s] dds_read(DCPSTopic) failed: %s\n", label,
              dds_strretcode(n));
      break;
    }
    for (i = 0; i < n; ++i) {
      dds_builtintopic_topic_t *info = (dds_builtintopic_topic_t *)samples[i];
      if (si[i].valid_data && info != NULL && info->topic_name != NULL &&
          strcmp(info->topic_name, topic_name) == 0) {
        printf("[%s] builtin DCPSTopic[%s].type_name=%s\n", label, topic_name,
               info->type_name != NULL ? info->type_name : "(null)");
        fflush(stdout);
        found = 1;
      }
    }
    if (n > 0) {
      (void)dds_return_loan(reader, samples, n);
    }
    if (!found) {
      dds_sleepfor(DDS_MSECS(50));
      waited_ms += 50;
    }
  }

  if (!found) {
    fprintf(stderr, "[%s] builtin DCPSTopic never reported topic '%s'\n", label,
            topic_name);
  }
  (void)dds_delete(reader);
  return found ? 0 : -1;
}
