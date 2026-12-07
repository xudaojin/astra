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

"""The layering case: the tools reach the C ABI through astra_rclpy (section 4.4).

Two things the design promises and this file holds: a command is built on an
astra_rclpy Context, and the package carries no binding of the C ABI of its own.

Both run without a middleware. The context is replaced by a recorder, and that is
exactly what proves the command goes through astra_rclpy's Context instead of around
it: a command that bound the C ABI itself would open a real domain here.

The static twin of the second case is the CTest astra_tools.static_no_c_abi_binding, which
greps the whole module for a direct reference to a shared library.
"""

import contextlib
import importlib
import io
import unittest

import astra_rclpy

from astra_tools import node_cli
from astra_tools import toolkit
from astra_tools import topic_cli


class _RecordingNode(object):
    """The stand in for astra_rclpy.Node: a graph with nothing in it."""

    def __init__(self, name):
        self.name = name
        self.destroyed = False

    def get_topic_names_and_types(self):
        return []

    def count_publishers(self, topic):
        return 0

    def count_subscribers(self, topic):
        return 0

    def get_publishers_info_by_topic(self, topic):
        return []

    def get_subscriptions_info_by_topic(self, topic):
        return []

    def destroy_node(self):
        self.destroyed = True


class _RecordingContext(object):
    """The stand in for astra_rclpy.Context: it records the call, opens no domain."""

    instances = []

    def __init__(self, domain_id=0, backend=None, backend_library_path=None):
        self.domain_id = domain_id
        self.backend = backend
        self.backend_library_path = backend_library_path
        self.nodes = []
        self.closed = False
        _RecordingContext.instances.append(self)

    def create_node(self, name, namespace="/"):
        del namespace  # astra_rclpy's business, and the recorder answers from the name
        node = _RecordingNode(name)
        self.nodes.append(node)
        return node

    def shutdown(self):
        self.closed = True


class LayeringCase(unittest.TestCase):
    def setUp(self):
        _RecordingContext.instances = []
        original_context = astra_rclpy.Context
        original_adopt = toolkit.adopt_reporting_stdout
        astra_rclpy.Context = _RecordingContext
        # main() redirects fd 1 for the rest of the process; this case is about what the
        # command builds, not about that redirection.
        toolkit.adopt_reporting_stdout = lambda: None
        self.addCleanup(setattr, astra_rclpy, "Context", original_context)
        self.addCleanup(setattr, toolkit, "adopt_reporting_stdout", original_adopt)

    def test_the_commands_are_built_on_astra_rclpy(self):
        self.assertIs(astra_rclpy, topic_cli.astra)
        self.assertIs(astra_rclpy, node_cli.astra)

        recorded = io.StringIO()
        with contextlib.redirect_stdout(recorded):
            code = topic_cli.main(["list", "--timeout-ms", "0", "--domain-id", "7"])
        self.assertEqual(0, code)
        self.assertEqual(1, len(_RecordingContext.instances))
        self.assertEqual(7, _RecordingContext.instances[0].domain_id)
        self.assertTrue(_RecordingContext.instances[0].closed,
                        "the command left its context open")
        self.assertIn("TOPIC", recorded.getvalue())

    def test_a_node_command_is_built_on_astra_rclpy_too(self):
        recorded = io.StringIO()
        with contextlib.redirect_stdout(recorded):
            code = node_cli.main(["list", "--timeout-ms", "0", "--domain-id", "8"])
        self.assertEqual(0, code)
        self.assertEqual(1, len(_RecordingContext.instances))
        self.assertEqual(8, _RecordingContext.instances[0].domain_id)
        self.assertEqual(1, len(_RecordingContext.instances[0].nodes),
                         "the node half reads the heartbeat through a node of the context")
        self.assertTrue(_RecordingContext.instances[0].nodes[0].destroyed)
        self.assertIn("NODE", recorded.getvalue())

    def test_the_package_carries_no_binding_of_its_own(self):
        import astra_tools

        self.assertEqual(["toolkit", "yamlprint"], sorted(astra_tools.__all__))
        for name in ("rcl", "registry", "decoder"):
            with self.assertRaises(ImportError):
                importlib.import_module("astra_tools." + name)


if __name__ == "__main__":
    unittest.main()
