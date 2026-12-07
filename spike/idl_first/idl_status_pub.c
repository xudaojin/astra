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
/* Question 2, part 2: the publishing process of the cross-process test. */

#include <stdio.h>

#include "dds/dds.h"
#include "dds/ddsrt/time.h"

#include "spike_util.h"
#include "status.h"
#include "status_sample.h"

#define SAMPLES 30
#define MATCH_TIMEOUT_MS 15000

int main(void)
{
  dds_entity_t participant;
  dds_entity_t topic;
  dds_entity_t writer;
  int waited_ms = 0;
  int matched = 0;
  int i;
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
  writer = dds_create_writer(participant, topic, NULL, NULL);
  if (writer < 0) {
    fprintf(stderr, "dds_create_writer: %s\n", dds_strretcode(writer));
    return 1;
  }

  /* Wait for the subscriber instead of guessing a sleep: the graph tells us
   * when the remote reader matched. */
  while (!matched && waited_ms <= MATCH_TIMEOUT_MS) {
    dds_return_t n = dds_get_matched_subscriptions(writer, NULL, 0);
    if (n > 0) {
      matched = (int)n;
      break;
    }
    dds_sleepfor(DDS_MSECS(50));
    waited_ms += 50;
  }
  if (!matched) {
    fprintf(stderr, "[pub] no matched subscription within %d ms\n",
            MATCH_TIMEOUT_MS);
    (void)dds_delete(participant);
    return 1;
  }
  printf("[pub] %d matched subscription(s) after %d ms\n", matched, waited_ms);
  fflush(stdout);

  for (i = 0; i < SAMPLES; ++i) {
    aos_status_msg_StatusSnapshot sample;
    spike_fill_status_snapshot(&sample, 1700000000000000000LL + i);
    if (dds_write(writer, &sample) < 0) {
      fprintf(stderr, "[pub] dds_write failed\n");
      break;
    }
    dds_sleepfor(DDS_MSECS(100));
  }
  printf("[pub] wrote %d samples on domain %d topic %s\n", SAMPLES,
         SPIKE_DOMAIN_ID, SPIKE_TOPIC_NAME);
  fflush(stdout);

  spike_print_topic_identity("pub", topic);
  if (spike_print_builtin_type_name("pub", participant, SPIKE_TOPIC_NAME,
                                    5000) != 0) {
    rc = 1;
  } else {
    rc = 0;
  }

  (void)dds_delete(participant);
  return rc;
}
