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
/* Question 2, part 2: the subscribing process of the cross-process test. */

#include <stdio.h>

#include "dds/dds.h"
#include "dds/ddsrt/time.h"

#include "spike_util.h"
#include "status.h"
#include "status_sample.h"

#define RECEIVE_TIMEOUT_MS 25000

int main(void)
{
  dds_entity_t participant;
  dds_entity_t topic;
  dds_entity_t reader;
  int waited_ms = 0;
  int rc = 1;

  participant = dds_create_participant(SPIKE_DOMAIN_ID, NULL, NULL);
  if (participant < 0) {
    fprintf(stderr, "dds_create_participant: %s\n",
            dds_strretcode(participant));
    return 1;
  }
  topic = dds_create_topic(participant, &aos_status_msg_StatusSnapshot_desc,
                           SPIKE_TOPIC_NAME, NULL, NULL);
  if (topic < 0) {
    fprintf(stderr, "dds_create_topic: %s\n", dds_strretcode(topic));
    return 1;
  }
  reader = dds_create_reader(participant, topic, NULL, NULL);
  if (reader < 0) {
    fprintf(stderr, "dds_create_reader: %s\n", dds_strretcode(reader));
    return 1;
  }
  /* Announce readiness (and the graph view) before the publisher looks for a
   * match. */
  spike_print_builtin_type_name("sub-early", participant, SPIKE_TOPIC_NAME,
                                5000);
  printf("[sub] reading topic %s on domain %d\n", SPIKE_TOPIC_NAME,
         SPIKE_DOMAIN_ID);
  fflush(stdout);

  while (waited_ms <= RECEIVE_TIMEOUT_MS) {
    void *samples[1] = { 0 };
    dds_sample_info_t si[1];
    dds_return_t n = dds_take(reader, samples, si, 1, 1);

    if (n < 0) {
      fprintf(stderr, "[sub] dds_take: %s\n", dds_strretcode(n));
      break;
    }
    if (n > 0 && si[0].valid_data) {
      const aos_status_msg_StatusSnapshot *received =
        (const aos_status_msg_StatusSnapshot *)samples[0];
      int mismatches = spike_check_status_snapshot(received);
      if (mismatches == 0) {
        printf("[cross-process] received StatusSnapshot stamp_ns=%lld, "
               "every field matches\n", (long long)received->stamp_ns);
        rc = 0;
      } else {
        printf("[cross-process] %d field(s) did not match\n", mismatches);
      }
      (void)dds_return_loan(reader, samples, n);
      break;
    }
    if (n > 0) {
      (void)dds_return_loan(reader, samples, n);
    }
    dds_sleepfor(DDS_MSECS(50));
    waited_ms += 50;
  }
  if (rc != 0) {
    printf("[cross-process] no usable sample received within %d ms\n",
           RECEIVE_TIMEOUT_MS);
  }

  spike_print_topic_identity("sub", topic);
  if (spike_print_builtin_type_name("sub", participant, SPIKE_TOPIC_NAME,
                                    5000) != 0) {
    rc = 1;
  }

  (void)dds_delete(participant);
  printf("[cross-process] %s\n", rc == 0 ? "PASS" : "FAIL");
  return rc;
}
