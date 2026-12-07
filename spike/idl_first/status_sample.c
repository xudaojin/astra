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
#include "status_sample.h"

#include <stdio.h>
#include <string.h>

static void fill_disk(aos_status_msg_DiskInfo *disk, const char *device,
                      double read_rate)
{
  disk->device = dds_string_dup(device);
  disk->partlabel = dds_string_dup("root");
  disk->mount_point = dds_string_dup("/");
  disk->mounted = true;
  disk->total = 512.0 * 1024 * 1024 * 1024;
  disk->free = 256.0 * 1024 * 1024 * 1024;
  disk->used = 256.0 * 1024 * 1024 * 1024;
  disk->read_bytes = 1234567.0;
  disk->write_bytes = 7654321.0;
  disk->read_rate = read_rate;
  disk->write_rate = read_rate / 2;
}

static void fill_network(aos_status_msg_NetworkInfo *net, const char *ifname)
{
  net->name = dds_string_dup(ifname);
  net->up = true;
  net->speed_mbps = 1000.0;
  net->rx_bytes = 42.0;
  net->tx_bytes = 24.0;
  net->rx_rate = 4.2;
  net->tx_rate = 2.4;
  net->ip_addresses._buffer = dds_sequence_string_allocbuf(2);
  net->ip_addresses._maximum = 2;
  net->ip_addresses._length = 2;
  net->ip_addresses._release = true;
  net->ip_addresses._buffer[0] = dds_string_dup("192.168.10.7");
  net->ip_addresses._buffer[1] = dds_string_dup("fd00::7");
}

void spike_fill_status_snapshot(aos_status_msg_StatusSnapshot *s,
                                int64_t stamp_ns)
{
  uint32_t i;

  memset(s, 0, sizeof(*s));

  s->device.model = dds_string_dup("Jetson AGX Orin");
  s->device.cores = 12;
  s->device.usage_percent = 37.5f;
  s->device.core_usage_percent._buffer = dds_sequence_float_allocbuf(4);
  s->device.core_usage_percent._maximum = 4;
  s->device.core_usage_percent._length = 4;
  s->device.core_usage_percent._release = true;
  for (i = 0; i < 4; ++i) {
    s->device.core_usage_percent._buffer[i] = 10.0f * (float)(i + 1);
  }
  s->device.temperature_c = 48.5f;
  s->device.power_mode = dds_string_dup("MAXN");
  s->device.cpu_model = dds_string_dup("ARMv8 Processor rev 1");
  s->device.machine_id = dds_string_dup("WT-0001");

  s->memory.total = 32.0 * 1024 * 1024 * 1024;
  s->memory.free = 12.0 * 1024 * 1024 * 1024;
  s->memory.used = 20.0 * 1024 * 1024 * 1024;

  s->gpu.available = true;
  s->gpu.model = dds_string_dup("Orin GPU");
  s->gpu.usage_percent = 21.0f;
  s->gpu.frequency_mhz = 1300;
  s->gpu.max_frequency_mhz = 1300;
  s->gpu.temperature_c = 45.0f;

  s->disks.disks._buffer = dds_sequence_aos_status_msg_DiskInfo_allocbuf(2);
  s->disks.disks._maximum = 2;
  s->disks.disks._length = 2;
  s->disks.disks._release = true;
  fill_disk(&s->disks.disks._buffer[0], "/dev/nvme0n1p1", 1024.0);
  fill_disk(&s->disks.disks._buffer[1], "/dev/mmcblk0p1", 512.0);

  s->networks.networks._buffer =
    dds_sequence_aos_status_msg_NetworkInfo_allocbuf(2);
  s->networks.networks._maximum = 2;
  s->networks.networks._length = 2;
  s->networks.networks._release = true;
  fill_network(&s->networks.networks._buffer[0], "eth0");
  fill_network(&s->networks.networks._buffer[1], "enp1s0");

  s->load.load1 = 1.25;
  s->load.load5 = 1.5;
  s->load.load15 = 1.75;

  s->stamp_ns = stamp_ns;
}

#define CHECK_STR(what, value, expect)                                        \
  do {                                                                        \
    if ((value) == NULL || strcmp((value), (expect)) != 0) {                   \
      printf("  mismatch %s: got '%s', want '%s'\n", (what),                   \
             (value) != NULL ? (value) : "(null)", (expect));                  \
      ++mismatches;                                                           \
    }                                                                         \
  } while (0)

#define CHECK_NUM(what, got, want)                                            \
  do {                                                                        \
    if ((double)(got) != (double)(want)) {                                    \
      printf("  mismatch %s: got %f, want %f\n", (what), (double)(got),        \
             (double)(want));                                                 \
      ++mismatches;                                                           \
    }                                                                         \
  } while (0)

int spike_check_status_snapshot(const aos_status_msg_StatusSnapshot *s)
{
  int mismatches = 0;
  uint32_t i;

  CHECK_STR("device.model", s->device.model, "Jetson AGX Orin");
  CHECK_NUM("device.cores", s->device.cores, 12);
  CHECK_NUM("device.usage_percent", s->device.usage_percent, 37.5);
  CHECK_NUM("device.core_usage_percent._length",
            s->device.core_usage_percent._length, 4);
  for (i = 0; i < s->device.core_usage_percent._length && i < 4; ++i) {
    CHECK_NUM("device.core_usage_percent[i]",
              s->device.core_usage_percent._buffer[i],
              10.0 * (double)(i + 1));
  }
  CHECK_NUM("device.temperature_c", s->device.temperature_c, 48.5);
  CHECK_STR("device.power_mode", s->device.power_mode, "MAXN");
  CHECK_STR("device.machine_id", s->device.machine_id, "WT-0001");

  CHECK_NUM("memory.total", s->memory.total, 32.0 * 1024 * 1024 * 1024);
  CHECK_NUM("memory.used", s->memory.used, 20.0 * 1024 * 1024 * 1024);

  CHECK_NUM("gpu.available", s->gpu.available, 1);
  CHECK_STR("gpu.model", s->gpu.model, "Orin GPU");
  CHECK_NUM("gpu.frequency_mhz", s->gpu.frequency_mhz, 1300);

  CHECK_NUM("disks.disks._length", s->disks.disks._length, 2);
  if (s->disks.disks._length == 2) {
    CHECK_STR("disks.disks[0].device", s->disks.disks._buffer[0].device,
              "/dev/nvme0n1p1");
    CHECK_STR("disks.disks[1].device", s->disks.disks._buffer[1].device,
              "/dev/mmcblk0p1");
    CHECK_NUM("disks.disks[0].mounted", s->disks.disks._buffer[0].mounted, 1);
    CHECK_NUM("disks.disks[1].write_rate", s->disks.disks._buffer[1].write_rate,
              256.0);
  }

  CHECK_NUM("networks.networks._length", s->networks.networks._length, 2);
  if (s->networks.networks._length == 2) {
    CHECK_STR("networks.networks[0].name", s->networks.networks._buffer[0].name,
              "eth0");
    CHECK_STR("networks.networks[1].name", s->networks.networks._buffer[1].name,
              "enp1s0");
    CHECK_NUM("networks.networks[0].ip_addresses._length",
              s->networks.networks._buffer[0].ip_addresses._length, 2);
    if (s->networks.networks._buffer[1].ip_addresses._length == 2) {
      CHECK_STR("networks.networks[1].ip_addresses[1]",
                s->networks.networks._buffer[1].ip_addresses._buffer[1],
                "fd00::7");
    }
  }

  CHECK_NUM("load.load5", s->load.load5, 1.5);
  return mismatches;
}
