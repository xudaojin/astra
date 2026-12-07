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

"""The subscriber of the Python example pair (docs/design/astra_rclpy.md section 8).

The rclpy "listener": a generated Chatter class, a subscription with a callback, and an
executor that decodes each sample into an instance of that class.

Run it next to talker.py:

    python3 listener.py --domain-id 42 --count 3

Outside a build tree, generate the message module first and add it to PYTHONPATH (see
the docstring of talker.py).
"""

import argparse
import sys

import astra_rclpy as astra
from chatter import Chatter


def parse_arguments(argv):
    parser = argparse.ArgumentParser(description="Subscribe to Chatter messages.")
    parser.add_argument("--domain-id", type=int, default=42,
                        help="DDS domain id (default 42, the example pair's domain)")
    parser.add_argument("--topic", default="/chatter", help="topic name")
    parser.add_argument("--count", type=int, default=0,
                        help="stop after this many messages (0: run until interrupted)")
    parser.add_argument("--timeout", type=float, default=0.0,
                        help="give up after this many seconds without a message (0: never)")
    parser.add_argument("--backend", default=astra.rcl.DEFAULT_BACKEND_NAME,
                        help="rmw backend plugin name")
    return parser.parse_args(argv)


def main(argv=None):
    arguments = parse_arguments(sys.argv[1:] if argv is None else argv)
    context = astra.init(domain_id=arguments.domain_id, backend=arguments.backend)
    node = context.create_node("listener")

    received = [0]
    finished = [False]

    def on_message(message):
        """One decoded Chatter; the executor calls this with the message it took."""
        received[0] += 1
        print("I heard: '%s' (count=%d, stamp=%.6f)"
              % (message.content, message.count, message.stamp), flush=True)
        if arguments.count and received[0] >= arguments.count:
            finished[0] = True

    subscription = node.create_subscription(Chatter, arguments.topic, on_message, 10)
    executor = astra.SingleThreadedExecutor(context)
    executor.add_node(node)
    print("listener: waiting for messages on '%s'" % subscription.topic, flush=True)
    idle_since = 0.0
    try:
        while not finished[0] and astra.ok():
            code = executor.spin_once(0.5)
            if code == astra.ExitCode.TIMEOUT and arguments.timeout and not received[0]:
                idle_since += 0.5
                if idle_since >= arguments.timeout:
                    print("listener: no message within %.1f s" % arguments.timeout, flush=True)
                    executor.shutdown()
                    break
    except KeyboardInterrupt:
        print("listener: interrupted", flush=True)
    finally:
        executor.shutdown()
        node.destroy_subscription(subscription)
        node.destroy_node()
        context.shutdown()
    if arguments.count and received[0] < arguments.count:
        print("listener: received %d of %d message(s)" % (received[0], arguments.count),
              file=sys.stderr, flush=True)
        return 1
    print("listener: %d message(s) received" % received[0], flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
