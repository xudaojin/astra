#!/usr/bin/env python3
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
# @date    2026-12-08
# ==============================================================================

"""The publisher of the Python example pair (docs/design/astra_rclpy.md section 8).

The rclpy "talker", written against astra_rclpy: a timer publishes one Chatter message
per period, the message class comes from IDL (astra_idl_gen --python-out), and the bytes
go through astra_rcl_publish_serialized().

Run it next to listener.py:

    astra topic list ...  # or plain: python3 talker.py --domain-id 42 --count 3

The generated message module (chatter.py) has to be importable: this file is run from a
build tree through CTest, which puts it on PYTHONPATH (astra_rclpy/CMakeLists.txt).
Outside a build tree, generate it yourself and add the directory to PYTHONPATH:

    astra_idl_gen -o /tmp/chatter -I examples/python --python-out /tmp/chatter/py \
        --python-module chatter examples/python/chatter.idl
    PYTHONPATH=/tmp/chatter/py python3 examples/python/talker.py --count 3
"""

import argparse
import sys
import time

import astra_rclpy as astra
from chatter import Chatter


def parse_arguments(argv):
    parser = argparse.ArgumentParser(description="Publish Chatter messages on one topic.")
    parser.add_argument("--domain-id", type=int, default=42,
                        help="DDS domain id (default 42, the example pair's domain)")
    parser.add_argument("--topic", default="/chatter", help="topic name")
    parser.add_argument("--count", type=int, default=0,
                        help="stop after this many messages (0: run until interrupted)")
    parser.add_argument("--period", type=float, default=0.5,
                        help="seconds between two messages")
    parser.add_argument("--backend", default=astra.rcl.DEFAULT_BACKEND_NAME,
                        help="rmw backend plugin name")
    return parser.parse_args(argv)


def main(argv=None):
    arguments = parse_arguments(sys.argv[1:] if argv is None else argv)
    context = astra.init(domain_id=arguments.domain_id, backend=arguments.backend)
    node = context.create_node("talker")
    publisher = node.create_publisher(Chatter, arguments.topic, 10)

    sent = [0]
    finished = [False]

    def tick():
        """One timer period: publish one message (the timer callback takes no argument)."""
        sent[0] += 1
        message = Chatter(content="hello world %d" % sent[0], count=sent[0],
                          stamp=time.time())
        publisher.publish(message)
        payload = message.encode()
        print("Publishing: '%s' (count=%d, %d bytes on '%s')"
              % (message.content, message.count, len(payload), publisher.topic), flush=True)
        if arguments.count and sent[0] >= arguments.count:
            finished[0] = True

    timer = node.create_timer(arguments.period, tick)
    executor = astra.SingleThreadedExecutor(context)
    executor.add_node(node)
    print("talker: publishing on '%s' every %.3f s" % (publisher.topic, arguments.period),
          flush=True)
    try:
        while not finished[0] and astra.ok():
            executor.spin_once(None)
    except KeyboardInterrupt:
        print("talker: interrupted", flush=True)
    finally:
        executor.shutdown()
        node.destroy_timer(timer)
        node.destroy_node()
        context.shutdown()
    print("talker: %d message(s) published" % sent[0], flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
