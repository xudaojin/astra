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
/* Question 2, part 1: writer and reader for a real IDL type inside one
 * process (one participant, one topic).
 *
 * Note on sample ownership: in Cyclone 11 dds_take() hands out middleware
 * owned loans, so a received sample is released with dds_return_loan() - not
 * with the generated <Type>_free() macro, which frees memory you allocated
 * yourself. Mixing the two crashes at reader teardown. */

#include <stdio.h>

#include "dds/dds.h"
#include "dds/ddsrt/time.h"

#include "spike_util.h"
#include "status.h"
#include "status_sample.h"

/* Takes at most one sample. Returns the number of samples taken (1), 0 on
 * timeout, or a negative dds_return_t. The caller owns the loan. */
static dds_return_t take_one(dds_entity_t reader, int timeout_ms,
                             void **samples, dds_sample_info_t *si)
{
  int waited_ms = 0;

  while (waited_ms <= timeout_ms) {
    dds_return_t n = dds_take(reader, samples, si, 1, 1);

    if (n < 0) {
      return n;
    }
    if (n > 0 && si[0].valid_data) {
      return n;
    }
    if (n > 0) {
      (void)dds_return_loan(reader, samples, n);
    }
    dds_sleepfor(DDS_MSECS(50));
    waited_ms += 50;
  }
  return 0;
}

int main(void)
{
  dds_entity_t participant;
  dds_entity_t topic;
  dds_entity_t writer;
  dds_entity_t reader;
  aos_status_msg_StatusSnapshot sample;
  void *samples[1] = { 0 };
  dds_sample_info_t si[1];
  dds_return_t n;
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
  reader = dds_create_reader(participant, topic, NULL, NULL);
  if (reader < 0) {
    fprintf(stderr, "dds_create_reader: %s\n", dds_strretcode(reader));
    return 1;
  }

  spike_fill_status_snapshot(&sample, 1234567890123LL);
  n = dds_write(writer, &sample);
  if (n < 0) {
    fprintf(stderr, "dds_write: %s\n", dds_strretcode(n));
    return 1;
  }

  n = take_one(reader, 5000, samples, si);
  if (n > 0) {
    int mismatches = spike_check_status_snapshot(
      (const aos_status_msg_StatusSnapshot *)samples[0]);
    if (mismatches == 0) {
      printf("[same-process] received StatusSnapshot, every field matches\n");
      rc = 0;
    } else {
      printf("[same-process] %d field(s) did not match\n", mismatches);
    }
    (void)dds_return_loan(reader, samples, n);
  } else if (n == 0) {
    printf("[same-process] no sample received within 5 s\n");
  } else {
    fprintf(stderr, "[same-process] dds_take: %s\n", dds_strretcode(n));
  }

  spike_print_topic_identity("same-process", topic);
  if (spike_print_builtin_type_name("same-process", participant,
                                    SPIKE_TOPIC_NAME, 5000) != 0) {
    rc = 1;
  }

  (void)dds_delete(participant);
  printf("[same-process] %s\n", rc == 0 ? "PASS" : "FAIL");
  return rc;
}
