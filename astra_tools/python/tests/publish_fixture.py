# ==============================================================================
# Copyright 2026 The Waytous Authors. All Rights Reserved.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# @author  xudaojin
# @email   xudaojin@waytous.com
# @date    2026-12-07
# ==============================================================================

"""A fixture publisher for the CLI integration tests (docs/design/astra_tools.md section 6).

It publishes one fixed payload -- the XCDR1 bytes the C++ codec fixture emitted --
on one topic at a fixed rate, with the type identity of the registry fixture, and
stops cleanly on SIGTERM. With --silent it still creates the publisher (so the topic
is in the graph with its type identity) and publishes nothing, which is what the hz
case about a topic without data reads. It publishes through astra_rclpy's byte level publisher --
the layer the tools themselves are built on -- so the reader side of the test talks
to a real process of the domain that is not the tool itself.

--pause-after and --pause-for are one interruption of the stream: the writer keeps
its endpoint (so the reader stays matched to it) and stops publishing for that many
seconds, which is the shape of the "published for a while, went silent, came back"
case of `astra topic hz` (docs/design/astra_tools.md section 2.1.1).
"""

import argparse
import os
import signal
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from astra_rclpy import rcl  # noqa: E402  (the import has to follow the path bootstrap)


def main():
    parser = argparse.ArgumentParser(prog="publish_fixture")
    parser.add_argument("--topic", required=True)
    parser.add_argument("--type-name", required=True)
    parser.add_argument("--schema-hash", required=True)
    parser.add_argument("--payload", required=True, help="file holding the payload bytes")
    parser.add_argument("--domain-id", type=int, default=0)
    parser.add_argument("--backend", default=None)
    parser.add_argument("--rate-hz", type=int, default=20)
    parser.add_argument("--silent", action="store_true",
                        help="create the publisher and publish nothing (a topic that "
                             "carries no data)")
    parser.add_argument("--pause-after", type=float, default=None, metavar="SECONDS",
                        help="stop publishing this long after the first sample")
    parser.add_argument("--pause-for", type=float, default=0.0, metavar="SECONDS",
                        help="and stay silent for this long before publishing again")
    options = parser.parse_args()
    if options.rate_hz < 1:
        parser.error("--rate-hz needs a positive rate")
    if options.pause_after is not None and options.pause_for <= 0.0:
        parser.error("--pause-for needs a positive number of seconds with --pause-after")

    with open(options.payload, "rb") as handle:
        payload = handle.read()

    stopped = []
    signal.signal(signal.SIGTERM, lambda *_: stopped.append(True))
    signal.signal(signal.SIGINT, lambda *_: stopped.append(True))
    rcl.suppress_graph_discovery()

    context = rcl.Context(domain_id=options.domain_id, backend=options.backend)
    node = rcl.Node(context, "pytools_publisher")
    publisher = node.create_serialized_publisher(options.topic, options.type_name,
                                                 options.schema_hash, qos=rcl.Qos.keep_last(10))
    try:
        sys.stdout.write("ready pid=%d topic=%s type=%s bytes=%d\n"
                         % (os.getpid(), options.topic, options.type_name, len(payload)))
        sys.stdout.flush()
        period = 1.0 / options.rate_hz
        #: When the one interruption of this run starts, or None for a stream that never
        #: stops. The writer keeps its endpoint through it: only the samples stop.
        pause_at = (None if options.pause_after is None
                    else time.monotonic() + options.pause_after)
        while not stopped:
            if not options.silent:
                publisher.publish(payload)
            time.sleep(period)
            if pause_at is not None and time.monotonic() >= pause_at:
                pause_at = None
                deadline = time.monotonic() + options.pause_for
                while not stopped and time.monotonic() < deadline:
                    time.sleep(min(0.02, max(0.0, deadline - time.monotonic())))
    finally:
        publisher.fini()
        node.fini()
        context.shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
