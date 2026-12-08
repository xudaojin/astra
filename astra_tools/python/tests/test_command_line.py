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
"""The command line of `astra` (docs/design/astra_tools.md sections 2 and 2.4).

One entry point with a group per subject, the shape astra_tools/README.md writes:
the dispatcher, the two group parsers, the groups the README still lists as planned
and every usage error. Nothing here needs a domain, so these cases run in every
configuration; what needs a wire is in test_cli_integration.py.

The environment supplies ASTRA_TOOLS_ASTRA, the entry point CTest configured.
"""

import os
import subprocess
import unittest


def _tool():
    """The entry point, or a skip when CTest did not configure it."""
    path = os.environ.get("ASTRA_TOOLS_ASTRA")
    if not path or not os.path.exists(path):
        raise unittest.SkipTest("ASTRA_TOOLS_ASTRA is not configured")
    return path


def _run(*arguments):
    return subprocess.run([_tool()] + list(arguments), capture_output=True, text=True,
                          timeout=120)


def _sections(text):
    """The section headings of a help text, in the order argparse prints them."""
    return [line for line in text.splitlines()
            if line and not line[0].isspace() and line.endswith(":")]


class HelpCase(unittest.TestCase):
    """`astra --help` is two sections: Commands and Options (section 2.0).

    The text is the parser's own output, so the tables of the command line, the
    completion and these cases cannot drift apart: a group or an option that is
    printed is one that is parsed and completed.
    """

    def testTheTopLevelHelpIsCommandsAndOptions(self):
        completed = _run("--help")
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertIn("usage: astra <group> <command>", completed.stdout)
        self.assertEqual(["Commands:", "Options:"], _sections(completed.stdout))
        for group in ("topic", "node", "daemon", "param", "doctor", "component", "service"):
            self.assertIn(group, completed.stdout)
        self.assertIn("(planned)", completed.stdout)
        self.assertIn("-h, --help", completed.stdout)
        self.assertEqual(completed.stdout, _run("help").stdout)

    def testTheHelpOfAGroupIsItsCommandsAndItsOptions(self):
        common = ("-h, --help", "--domain-id", "--backend", "--json")
        for group, commands, options in (
                ("topic", ("list", "info", "type", "echo", "hz"), common + ("--timeout-ms",)),
                ("node", ("list", "info", "kill"), common + ("--timeout-ms",)),
                ("daemon", ("start", "stop", "status"), common + ("--cache-ms",))):
            completed = _run(group, "--help")
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertIn("usage: astra " + group, completed.stdout)
            self.assertEqual(["Commands:", "Options:"], _sections(completed.stdout))
            for command in commands:
                self.assertIn(command, completed.stdout)
            for option in options:
                self.assertIn(option, completed.stdout)

    def testTheTopLevelHelpCarriesNoPerCommandDetail(self):
        completed = _run("--help")
        for gone in ("topic commands:", "node commands:",
                     "The options of a group are the ones"):
            self.assertNotIn(gone, completed.stdout)


class UsageCase(unittest.TestCase):
    """A usage error is exit code 2, nothing on stdout, one line on stderr."""

    def testWithoutAGroupItIsAUsageError(self):
        completed = _run()
        self.assertEqual(completed.returncode, 2)
        self.assertEqual(completed.stdout, "")
        self.assertIn("usage: astra", completed.stderr)

    def testAnUnknownGroupIsAUsageError(self):
        completed = _run("nonsense")
        self.assertEqual(completed.returncode, 2)
        self.assertEqual(completed.stdout, "")
        self.assertIn("unknown group 'nonsense'", completed.stderr)

    def testAnUnknownCommandOfAGroupIsAUsageError(self):
        completed = _run("topic", "nonsense")
        self.assertEqual(completed.returncode, 2)
        self.assertIn("invalid choice", completed.stderr)

    def testTheOptionsOfAGroupComeAfterTheGroup(self):
        completed = _run("--json")
        self.assertEqual(completed.returncode, 2)
        self.assertIn("after", completed.stderr)

    def testAPlannedGroupSaysSoInsteadOfUnknown(self):
        for group in ("param", "doctor", "component", "service"):  # daemon is delivered
            completed = _run(group)
            self.assertEqual(completed.returncode, 2, group)
            self.assertEqual(completed.stdout, "", group)
            self.assertIn("'%s' is planned" % group, completed.stderr)
            self.assertIn("not implemented yet", completed.stderr)

    def testANonPositiveWindowOfHzIsAUsageError(self):
        """--window counts arrival intervals: 0, a negative number, a word are errors."""
        for value in ("0", "-5", "abc"):
            completed = _run("topic", "hz", "/x", "--window", value)
            self.assertEqual(completed.returncode, 2, value)
            self.assertEqual(completed.stdout, "", value)
            self.assertIn("window must be a positive integer", completed.stderr, value)

    def testANonPositiveIntervalOfHzIsAUsageError(self):
        for value in ("0", "-1", "abc"):
            completed = _run("topic", "hz", "/x", "--interval-ms", value)
            self.assertEqual(completed.returncode, 2, value)
            self.assertEqual(completed.stdout, "", value)
            self.assertIn("interval must be a positive integer", completed.stderr, value)

    def testAWordAsTheGapOfHzIsAUsageError(self):
        """--gap-reset-ms is milliseconds; 0 and negative values are legal (reset off)."""
        for value in ("abc", "1.5", ""):
            completed = _run("topic", "hz", "/x", "--gap-reset-ms", value)
            self.assertEqual(completed.returncode, 2, value)
            self.assertEqual(completed.stdout, "", value)
            self.assertIn("is not a gap in milliseconds", completed.stderr, value)

    def testACommandWithoutItsPositionalIsAUsageError(self):
        for arguments in (("topic",), ("topic", "info"), ("topic", "type"),
                          ("topic", "echo"), ("topic", "hz"), ("node",),
                          ("node", "info"), ("node", "kill"), ("daemon",)):
            completed = _run(*arguments)
            self.assertEqual(completed.returncode, 2, arguments)


if __name__ == "__main__":
    unittest.main()
