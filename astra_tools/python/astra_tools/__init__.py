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

"""The astra command line tools as a Python package (docs/design/astra_tools.md).

The layers, bottom up:

* astra_rclpy   the Python client of the stack (its own package): Context, Node, the
                graph queries, the type registry and the XCDR1 codec, all on top of
                the astra_rcl C ABI -- the tools bind no C ABI of their own;
* yamlprint.py  YAML rendering of a decoded message;
* toolkit.py    what only the tools need: waiting, formatting, stamps, the shared
                type identity check, and the /astra/discovery_info heartbeat, which
                the node half decodes through the registry like a topic payload;
* topic_cli.py, node_cli.py   the two commands;
* completers.py, complete.py  the shell completion: the candidates of a position
                (topic names from the graph, node names from the heartbeat) and the
                hidden `__complete` command the bundled bash script calls.

Only the modules from topic_cli.py down are tool specific: everything below the
formatting is astra_rclpy, which is also what a program that wants the same answers
imports.
"""

__all__ = ["yamlprint", "toolkit"]

__version__ = "1.0.0"
