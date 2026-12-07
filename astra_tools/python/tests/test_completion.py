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
"""The completion of astra: the CLI half, the bundled script, argcomplete.

Three consumers of one answer (docs/06-install-layout.md section 5):

* `astra __complete` -- the candidates, one per line, which is the only thing the
  bundled share/astra/completion/astra.bash knows about;
* the bundled script itself, driven the way bash drives it: COMP_WORDS and
  COMP_CWORD in, COMPREPLY out;
* argcomplete, when it is installed, which drives the same completer functions
  through its action.completer hook (`register-python-argcomplete astra`).

The static half is the parser tree of the command line and needs no domain at all,
so those cases run in every configuration. The names come from a publisher fixture
on a domain of this file's own: a case that passes says the tab answer is what the
domain holds right now, not a list written down somewhere.

The environment supplies what CTest configured:

  ASTRA_TOOLS_ASTRA             the one entry point (bin/astra)
  ASTRA_TOOLS_CODEC_FIXTURE     the C++ codec fixture (the payload the publisher sends)
"""

import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

from daemon_support import stop_daemons, stop_stray_fixtures

TESTS_DIRECTORY = os.path.dirname(os.path.abspath(__file__))
ASTRA_TOOLS_DIRECTORY = os.path.dirname(os.path.dirname(TESTS_DIRECTORY))
COMPLETION_SCRIPT = os.path.join(ASTRA_TOOLS_DIRECTORY, "completion", "astra.bash")

TYPE_NAME = "astra::tools::test::Sample"
SCHEMA_HASH = "0123456789abcdef0123456789abcdef"

#: One domain for the fixture publisher and one that stays empty for the timing case:
#: ctest runs this file next to the other domains (71, 72, 73).
COMPLETION_DOMAIN = 134
EMPTY_DOMAIN = 135

#: How long a case that needs discovery keeps trying.
DISCOVERY_CEILING_SECONDS = 10.0

#: What one tab may cost in a domain that holds nothing (section 5: a tab that waits
#: is worse than a tab that offers nothing). The ceiling is loose because the first tab
#: of a burst opens the domain itself -- measured 0.40~0.45 s here, of which the query
#: is milliseconds -- and a ceiling has to hold on a loaded machine; what it still
#: catches is the failure it exists for, an unusable ASTRA_COMPLETE_BUDGET_MS being
#: believed (99999 ms would make that tab take a minute and a half).
EMPTY_DOMAIN_CEILING_SECONDS = 1.0


def setUpModule():
    """Clear the domains of this file of the fixtures of an earlier, interrupted run.

    The publisher fixture of a run ctest killed keeps publishing into its domain, and
    this run then counts its topics twice. The domains below are this file's own
    (docs/design/astra_tools.md, the domain table at its end).
    """
    stop_stray_fixtures((COMPLETION_DOMAIN, EMPTY_DOMAIN, BudgetCase.NODE_DOMAIN))


def tearDownModule():
    """Stop the daemons these domains started: a test run leaves no resident process.

    Every dynamic case here answers through the daemon when it can, and a daemon that
    was started by a tab stays up by design (docs/design/astra_tools.md 3.8).
    """
    tool = os.environ.get("ASTRA_TOOLS_ASTRA")
    if not tool or not os.path.exists(tool):
        return
    stop_daemons(tool, _environment(tool),
                 (COMPLETION_DOMAIN, EMPTY_DOMAIN, BudgetCase.NODE_DOMAIN))


def _required(name):
    """The path CTest configured, or a skip when it configured none."""
    value = os.environ.get(name)
    if not value or not os.path.exists(value):
        raise unittest.SkipTest("%s is not configured" % name)
    return value


def _environment(tool):
    """The environment of a shell that has the tool on PATH and nothing new."""
    env = dict(os.environ)
    env.pop("_ARGCOMPLETE", None)
    env["PATH"] = os.path.dirname(tool) + os.pathsep + env.get("PATH", "")
    return env


def _complete(tool, words, env):
    """One astra __complete call; the words are the line, the last one a prefix."""
    return subprocess.run([tool, "__complete"] + list(words), env=env,
                          capture_output=True, text=True, timeout=120)


def _candidates(completed):
    return [line for line in completed.stdout.splitlines() if line]


def _start(directory, topic):
    """The publisher fixture of the completion domain, once it publishes."""
    return _start_process(
        [sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
         "--topic", topic, "--type-name", TYPE_NAME, "--schema-hash", SCHEMA_HASH,
         "--payload", os.path.join(directory, "payload.bin"),
         "--domain-id", str(COMPLETION_DOMAIN), "--rate-hz", "20"],
        dict(os.environ))


def _start_process(command, env):
    """Start a fixture process and wait for the line it prints once it is up."""
    process = subprocess.Popen(command, env=env, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True)
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        line = process.stdout.readline()
        if line.startswith("ready"):
            return process
        if process.poll() is not None:
            break
    error = process.stderr.read() if process.poll() is not None else ""
    _stop(process)
    raise AssertionError("the fixture process did not become ready: %s" % error)


def _stop(process):
    if process.poll() is not None:
        return
    process.send_signal(signal.SIGTERM)
    try:
        process.wait(timeout=20)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=20)


def _argcomplete_installed():
    try:
        import argcomplete  # noqa: F401  (the import is the question)
    except ImportError:
        return False
    return True


class StaticCase(unittest.TestCase):
    """The parser tree, read back: groups, commands and option strings."""

    def setUp(self):
        self.tool = _required("ASTRA_TOOLS_ASTRA")
        self.env = dict(os.environ)

    def _names(self, *words):
        completed = _complete(self.tool, words, self.env)
        self.assertEqual(0, completed.returncode, completed.stderr)
        return _candidates(completed)

    def testTheGroupsOfTheCommandLine(self):
        self.assertEqual(["topic", "node", "daemon", "param", "doctor", "component",
                          "service"], self._names(""))

    def testTheCommandsOfAGroup(self):
        self.assertEqual(["list", "info", "type", "echo", "hz"], self._names("topic", ""))
        self.assertEqual(["list", "info", "kill"], self._names("node", ""))

    def testAPartialWordNarrowsTheAnswer(self):
        self.assertEqual(["echo"], self._names("topic", "ec"))
        self.assertEqual(["--json"], self._names("topic", "list", "--j"))

    def testAnOptionPrefixOffersTheOptionsOfThatPosition(self):
        found = self._names("topic", "echo", "-")
        for option in ("-h", "--help", "--domain-id", "--backend", "--timeout-ms",
                       "--json", "--count", "--raw", "--field", "--yaml", "--no-arrived"):
            self.assertIn(option, found)
        self.assertNotIn("--verbose", found)   # that one belongs to topic list
        self.assertNotIn("--yes", found)       # and that one to node kill

    def testAnOptionValueIsNotCompleted(self):
        self.assertEqual([], self._names("topic", "echo", "--domain-id", ""))

    def testNothingFollowsTheLastPositional(self):
        self.assertEqual([], self._names("topic", "list", "nonsense", ""))

    def testTheHiddenCommandIsNotOffered(self):
        self.assertEqual([], self._names("__"))
        self.assertEqual([], self._names("help"))

    def testTheAnswerIsTheHelpOfTheCommandLine(self):
        help_text = subprocess.run([self.tool, "--help"], env=self.env,
                                   capture_output=True, text=True, timeout=120).stdout
        for group in self._names(""):
            self.assertIn(group, help_text)


class _DomainCase(unittest.TestCase):
    """One publisher of this file's domain, for the cases that need a name in it."""

    topic = "/astra_tools/completion"

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        codec = _required("ASTRA_TOOLS_CODEC_FIXTURE")
        cls.env = _environment(cls.tool)
        cls.directory = tempfile.mkdtemp(prefix="astra-tools-completion-")
        emitted = subprocess.run([codec, "--emit", cls.directory],
                                 capture_output=True, text=True, timeout=120)
        if emitted.returncode != 0:
            raise unittest.SkipTest("the codec fixture failed: %s" % emitted.stderr)
        cls.publisher = _start(cls.directory, cls.topic)

    @classmethod
    def tearDownClass(cls):
        _stop(cls.publisher)
        shutil.rmtree(cls.directory, ignore_errors=True)

    def _names(self, *words):
        """The candidates, once discovery has caught up with the publisher."""
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while True:
            completed = _complete(self.tool, words, self.env)
            self.assertEqual(0, completed.returncode, completed.stderr)
            found = _candidates(completed)
            if self.topic in found or time.monotonic() >= deadline:
                return found
            time.sleep(0.2)


class DynamicCase(_DomainCase):
    """The names the domain holds right now, through astra __complete."""

    def testTheTopicOfTheDomainIsOffered(self):
        found = self._names("topic", "echo", "--domain-id", str(COMPLETION_DOMAIN), "")
        self.assertIn(self.topic, found)

    def testThePrefixNarrowsTheTopics(self):
        found = self._names("topic", "info", "--domain-id", str(COMPLETION_DOMAIN),
                            self.topic[:20])
        self.assertEqual([self.topic], found)

    def testAnEmptyDomainAnswersNothingWithoutWaiting(self):
        started = time.monotonic()
        completed = _complete(self.tool, ("topic", "echo", "--domain-id",
                                          str(EMPTY_DOMAIN), ""), self.env)
        elapsed = time.monotonic() - started
        self.assertEqual(0, completed.returncode, completed.stderr)
        self.assertEqual([], _candidates(completed))
        self.assertLessEqual(elapsed, EMPTY_DOMAIN_CEILING_SECONDS,
                             "a tab in an empty domain took %.3f s" % elapsed)


class BashCase(_DomainCase):
    """The bundled script in a real bash: COMP_WORDS and COMP_CWORD in, COMPREPLY out."""

    @classmethod
    def setUpClass(cls):
        super(BashCase, cls).setUpClass()
        cls.bash = shutil.which("bash")
        if cls.bash is None:
            raise unittest.SkipTest("bash is not installed")
        if not os.path.exists(COMPLETION_SCRIPT):
            raise AssertionError("%s is missing" % COMPLETION_SCRIPT)

    def _bash(self, script):
        return subprocess.run([self.bash, "--norc", "-i"], input=script, env=self.env,
                              capture_output=True, text=True, timeout=120)

    def testTheScriptTurnsTheAnswerIntoCompreply(self):
        script = (
            'source "' + COMPLETION_SCRIPT + '"\n'
            'COMP_WORDS=(astra topic echo --domain-id ' + str(COMPLETION_DOMAIN) + ' "")\n'
            'COMP_CWORD=5\n'
            '_astra_completion\n'
            'printf "CANDIDATE:%s\\n" "${COMPREPLY[@]}"\n'
            'complete -p astra\n'
        )
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while True:
            completed = self._bash(script)
            self.assertEqual(0, completed.returncode, completed.stderr)
            if ("CANDIDATE:" + self.topic) in completed.stdout:
                break
            self.assertLess(time.monotonic(), deadline,
                            "the script never offered %s; it printed:\n%s"
                            % (self.topic, completed.stdout))
            time.sleep(0.2)
        self.assertIn("complete -F _astra_completion astra", completed.stdout)

    def testAPrefixInTheLineNarrowsTheSameWay(self):
        script = (
            'source "' + COMPLETION_SCRIPT + '"\n'
            'COMP_WORDS=(astra topic info --domain-id ' + str(COMPLETION_DOMAIN)
            + ' ' + self.topic[:20] + ')\n'
            'COMP_CWORD=5\n'
            '_astra_completion\n'
            'printf "CANDIDATE:%s\\n" "${COMPREPLY[@]}"\n'
        )
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while True:
            completed = self._bash(script)
            self.assertEqual(0, completed.returncode, completed.stderr)
            found = [line for line in completed.stdout.splitlines()
                     if line.startswith("CANDIDATE:")]
            # No candidate at all is what a graph that has not caught up answers (the
            # direct path has a 250 ms budget), so the wait is for the prefix to narrow
            # to the topic -- not for any line, which an empty answer also prints.
            if found == ["CANDIDATE:" + self.topic]:
                break
            self.assertLess(time.monotonic(), deadline,
                            "the script never narrowed %r to %s; it printed:\n%s"
                            % (self.topic[:20], self.topic, completed.stdout))
            time.sleep(0.2)
        self.assertEqual(["CANDIDATE:" + self.topic], found)


class ArgcompleteCase(_DomainCase):
    """The optional ROS 2 shaped path: register-python-argcomplete, then _python_argcomplete."""

    @classmethod
    def setUpClass(cls):
        super(ArgcompleteCase, cls).setUpClass()
        if shutil.which("register-python-argcomplete") is None:
            raise unittest.SkipTest("register-python-argcomplete is not installed")
        if not _argcomplete_installed():
            raise unittest.SkipTest("argcomplete is not installed")
        cls.bash = shutil.which("bash")
        if cls.bash is None:
            raise unittest.SkipTest("bash is not installed")

    def testTheRegisteredFunctionOffersTheDomainNames(self):
        script = (
            'eval "$(register-python-argcomplete astra)"\n'
            'COMP_LINE="astra topic echo --domain-id ' + str(COMPLETION_DOMAIN) + ' "\n'
            'COMP_POINT=${#COMP_LINE}\n'
            'COMPREPLY=()\n'
            '_python_argcomplete astra 2> /dev/null\n'
            'printf "CANDIDATE:%s\\n" "${COMPREPLY[@]}"\n'
        )
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while True:
            completed = subprocess.run([self.bash, "--norc", "-c", script], env=self.env,
                                       capture_output=True, text=True, timeout=120)
            self.assertEqual(0, completed.returncode, completed.stderr)
            if ("CANDIDATE:" + self.topic) in completed.stdout:
                return
            self.assertLess(time.monotonic(), deadline,
                            "argcomplete never offered %s; it printed:\n%s"
                            % (self.topic, completed.stdout))
            time.sleep(0.2)


class BudgetCase(unittest.TestCase):
    """The budget knob: the default stays fast, a longer window makes node names reliable.

    Node names come from a 1 Hz heartbeat (docs/design/astra_tools.md section 2.5), so
    the default window usually misses them; ASTRA_COMPLETE_BUDGET_MS is how a user asks
    for a window that covers a heartbeat. An unusable value is ignored, never reported:
    a typo in an environment variable must not turn a tab into a diagnostic.
    """

    NODE_DOMAIN = 136
    NODE_NAME = "/completion_budget"

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        fixture = _required("ASTRA_TOOLS_FIXTURE")
        heartbeat = os.environ.get("ASTRA_TOOLS_HEARTBEAT_REGISTRY")
        if not heartbeat or not os.path.exists(heartbeat):
            raise unittest.SkipTest("ASTRA_TOOLS_HEARTBEAT_REGISTRY is not configured")
        cls.env = _environment(cls.tool)
        # The heartbeat is a decoded IDL message: without its registry a node name
        # cannot be read out of it (design section 3.2).
        cls.env["ASTRA_TYPE_REGISTRY_DIR"] = heartbeat
        cls.fixture = _start_process(
            [fixture, "--domain-id", str(cls.NODE_DOMAIN),
             "--node-name", cls.NODE_NAME.lstrip("/")], cls.env)
        cls._wait_for_the_node()

    @classmethod
    def _wait_for_the_node(cls):
        """The heartbeat is 1 Hz and the first sample may come late: poll the command."""
        deadline = time.monotonic() + 60
        while True:
            completed = subprocess.run(
                [cls.tool, "node", "list", "--json", "--domain-id", str(cls.NODE_DOMAIN),
                 "--timeout-ms", "2000"], env=cls.env, capture_output=True, text=True,
                timeout=120)
            if cls.NODE_NAME in completed.stdout:
                return
            if time.monotonic() >= deadline:
                raise AssertionError("the fixture node never reached the heartbeat: %s"
                                     % (completed.stdout or completed.stderr))
            time.sleep(0.2)

    @classmethod
    def tearDownClass(cls):
        _stop(cls.fixture)

    def testABudgetOfOneHeartbeatPeriodOffersTheNodeEveryTime(self):
        env = dict(self.env, ASTRA_COMPLETE_BUDGET_MS="1500")
        for attempt in range(5):
            completed = _complete(self.tool, ("node", "info", "--domain-id",
                                              str(self.NODE_DOMAIN), ""), env)
            self.assertEqual(0, completed.returncode, completed.stderr)
            self.assertIn(self.NODE_NAME, _candidates(completed),
                          "tab %d offered %r" % (attempt + 1, _candidates(completed)))

    def testAnUnusableBudgetFallsBackToTheDefaultSilently(self):
        for value in ("abc", "0", "-5", "99999"):
            env = dict(self.env, ASTRA_COMPLETE_BUDGET_MS=value)
            started = time.monotonic()
            completed = _complete(self.tool, ("topic", "echo", "--domain-id",
                                              str(EMPTY_DOMAIN), ""), env)
            elapsed = time.monotonic() - started
            self.assertEqual(0, completed.returncode, completed.stderr)
            self.assertEqual([], _candidates(completed))
            self.assertNotIn("Traceback", completed.stderr)
            self.assertLessEqual(
                elapsed, EMPTY_DOMAIN_CEILING_SECONDS,
                "ASTRA_COMPLETE_BUDGET_MS=%s took %.3f s, so the default did not apply"
                % (value, elapsed))


if __name__ == "__main__":
    unittest.main()
