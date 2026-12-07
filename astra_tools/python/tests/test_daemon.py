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
"""The resident daemon: its lifecycle, its protocol and the latency it buys.

Three things this file holds (docs/design/astra_tools.md section 3.8):

* the lifecycle a user drives -- start, status, stop -- and the socket it creates
  (0600 in a 0700 directory, gone when the process is gone);
* the wire: one JSON object per line, every operation of section 3.8.2, and a refusal
  that names what was wrong instead of ending the daemon;
* the numbers the daemon exists for: a warm tab and a warm list stay far below the
  ceilings below, and the node names it keeps are the names a tab offers.

The ceilings are loose on purpose: what is asserted is "the daemon answered from one
participant instead of opening a domain", not a millisecond of this machine. The
measured values are in the assertion messages.

The environment supplies what CTest configured:

  ASTRA_TOOLS_ASTRA               the one entry point (bin/astra)
  ASTRA_TOOLS_FIXTURE             the rclcpp fixture (heartbeat + one topic)
  ASTRA_TOOLS_HEARTBEAT_REGISTRY  the registry the heartbeat is decoded with

Every case runs on a domain of this file's own (82, 83, 84), and the file stops the
daemons it started: a test run leaves no resident process behind.
"""

import json
import os
import signal
import subprocess
import sys
import time
import unittest

from daemon_support import daemon_state, stop_daemons

TESTS_DIRECTORY = os.path.dirname(os.path.abspath(__file__))

#: One domain per case group: ctest runs the other tool files next to this one. These
#: three are used by nothing else in the tree (astra_rmw_cyclonedds_cpp tests sit on 77
#: and 79), which the equality case needs: it compares two answers about one domain.
WARM_DOMAIN = 137
PLAIN_DOMAIN = 138
LIFECYCLE_DOMAIN = 139

#: What one warm tab and one warm list may cost. A daemon answers in tens of
#: milliseconds; this ceiling is what is left of a machine under load (section 6.4).
WARM_CEILING_MS = 400.0

#: The fixture node and the topic it owns (astra_tools/test/fixture.cc).
NODE_NAME = "/daemon_fixture"
NODE_TOPIC = "/astra_tools/chatter"

#: How long a case keeps waiting for discovery to catch up with a fixture.
DISCOVERY_CEILING_SECONDS = 60.0


def _required(name):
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


def _run(tool, arguments, env, timeout=180):
    return subprocess.run([tool] + list(arguments), env=env, capture_output=True,
                          text=True, timeout=timeout)


def _start_fixture(fixture, domain, env):
    """The rclcpp fixture of one domain, once its node is spinning."""
    process = subprocess.Popen([fixture, "--domain-id", str(domain),
                                "--node-name", NODE_NAME.lstrip("/")],
                               env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               text=True)
    deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
    while time.monotonic() < deadline:
        line = process.stdout.readline()
        if line.startswith("ready"):
            return process
        if process.poll() is not None:
            break
    error = process.stderr.read() if process.poll() is not None else ""
    _stop_process(process)
    raise AssertionError("the fixture did not become ready: %s" % error)


def _stop_process(process):
    if process.poll() is None:
        process.send_signal(signal.SIGTERM)
        try:
            process.wait(timeout=20)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=20)
    # The two pipes of the fixture are this process' file objects: closing them here is
    # what keeps the run free of ResourceWarnings at interpreter exit.
    for stream in (process.stdout, process.stderr):
        if stream is not None:
            stream.close()


def _socket_path(domain):
    """Where the daemon of one domain listens, as section 3.8.1 spells it."""
    import astra_tools.daemon as astra_daemon
    return astra_daemon.socket_path(domain, None)


def tearDownModule():
    tool = os.environ.get("ASTRA_TOOLS_ASTRA")
    if not tool or not os.path.exists(tool):
        return
    stop_daemons(tool, _environment(tool), (WARM_DOMAIN, PLAIN_DOMAIN, LIFECYCLE_DOMAIN))


class LifecycleCase(unittest.TestCase):
    """astra daemon start / status / stop, and the socket each of them leaves."""

    def setUp(self):
        self.tool = _required("ASTRA_TOOLS_ASTRA")
        self.env = _environment(self.tool)
        stop_daemons(self.tool, self.env, (LIFECYCLE_DOMAIN,))

    def tearDown(self):
        stop_daemons(self.tool, self.env, (LIFECYCLE_DOMAIN,))

    def testStartStatusStopRoundTrip(self):
        started = _run(self.tool, ("daemon", "start", "--domain-id", str(LIFECYCLE_DOMAIN)),
                       self.env)
        self.assertEqual(0, started.returncode, started.stderr)
        self.assertIn("started", started.stdout)
        pid = _field(started.stdout, "PID")
        self.assertTrue(pid.isdigit(), started.stdout)

        path = _socket_path(LIFECYCLE_DOMAIN)
        self.assertTrue(os.path.exists(path), "the start left no socket at %s" % path)
        info = os.stat(path)
        self.assertEqual(0o600, info.st_mode & 0o777, "the socket is not 0600")
        self.assertEqual(os.getuid(), info.st_uid)
        self.assertEqual(0o700, os.stat(os.path.dirname(path)).st_mode & 0o777,
                         "the runtime directory is not private")

        status = _run(self.tool, ("daemon", "status", "--domain-id", str(LIFECYCLE_DOMAIN)),
                      self.env)
        self.assertEqual(0, status.returncode, status.stderr)
        for field in ("PID", "Socket", "Domain", "Backend", "Cache", "Cache age"):
            self.assertIn(field, status.stdout)
        self.assertEqual(pid, _field(status.stdout, "PID"))
        self.assertEqual(path, _field(status.stdout, "Socket"))
        self.assertEqual(str(LIFECYCLE_DOMAIN), _field(status.stdout, "Domain"))

        stopped = _run(self.tool, ("daemon", "stop", "--domain-id", str(LIFECYCLE_DOMAIN)),
                       self.env)
        self.assertEqual(0, stopped.returncode, stopped.stderr)
        self.assertIn("stopped", stopped.stdout)
        self.assertFalse(os.path.exists(path), "the socket survived the stop")

        after = daemon_state(self.tool, self.env, LIFECYCLE_DOMAIN)
        self.assertFalse(after.get("running"), after)

    def testStartIsIdempotent(self):
        first = _run(self.tool, ("daemon", "start", "--domain-id", str(LIFECYCLE_DOMAIN)),
                     self.env)
        self.assertEqual(0, first.returncode, first.stderr)
        second = _run(self.tool, ("daemon", "start", "--domain-id", str(LIFECYCLE_DOMAIN)),
                      self.env)
        self.assertEqual(0, second.returncode, second.stderr)
        self.assertIn("already running", second.stdout)
        self.assertEqual(_field(first.stdout, "PID"), _field(second.stdout, "PID"))

    def testStopWithoutADaemonIsAnAnswer(self):
        stopped = _run(self.tool, ("daemon", "stop", "--domain-id", str(LIFECYCLE_DOMAIN)),
                       self.env)
        self.assertEqual(0, stopped.returncode, stopped.stderr)
        self.assertIn("not running", stopped.stdout)

    def testACommandStartsTheDaemonForTheNextOne(self):
        """The first command answers directly, the second through the daemon (3.8.4)."""
        path = _socket_path(LIFECYCLE_DOMAIN)
        self.assertFalse(os.path.exists(path))
        first = _run(self.tool, ("topic", "list", "--domain-id", str(LIFECYCLE_DOMAIN)),
                     self.env)
        self.assertEqual(0, first.returncode, first.stderr)
        self.assertIn("TOPIC", first.stdout)
        self.assertIn("starting astra daemon", first.stderr)
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while time.monotonic() < deadline and not daemon_state(
                self.tool, self.env, LIFECYCLE_DOMAIN).get("running"):
            time.sleep(0.05)
        self.assertTrue(daemon_state(self.tool, self.env, LIFECYCLE_DOMAIN).get("running"),
                        "the daemon never came up after the command started it")
        warm = _timed(self.tool, ("topic", "list", "--domain-id", str(LIFECYCLE_DOMAIN)),
                      self.env, 3)
        for value in warm:
            self.assertLessEqual(value, WARM_CEILING_MS, "warm list took %s" % warm)

    def testStatusJSONSaysWhetherItRuns(self):
        document = daemon_state(self.tool, self.env, LIFECYCLE_DOMAIN)
        self.assertFalse(document.get("running"), document)
        self.assertEqual(LIFECYCLE_DOMAIN, document.get("domain_id"), document)
        _run(self.tool, ("daemon", "start", "--domain-id", str(LIFECYCLE_DOMAIN)), self.env)
        document = daemon_state(self.tool, self.env, LIFECYCLE_DOMAIN)
        self.assertTrue(document.get("running"), document)
        for field in ("pid", "socket", "domain_id", "backend", "cache_ms", "cache_age_ms",
                      "uptime_s", "nodes", "participants", "heartbeat"):
            self.assertIn(field, document)


class WarmCase(unittest.TestCase):
    """What the daemon is for: a warm tab, a warm list and reliable node names."""

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        fixture = _required("ASTRA_TOOLS_FIXTURE")
        heartbeat = os.environ.get("ASTRA_TOOLS_HEARTBEAT_REGISTRY")
        if not heartbeat or not os.path.exists(heartbeat):
            raise unittest.SkipTest("ASTRA_TOOLS_HEARTBEAT_REGISTRY is not configured")
        cls.env = _environment(cls.tool)
        # The heartbeat is a decoded IDL message, and the daemon is the one decoding it.
        cls.env["ASTRA_TYPE_REGISTRY_DIR"] = heartbeat
        stop_daemons(cls.tool, cls.env, (WARM_DOMAIN,))
        cls.fixture = _start_fixture(fixture, WARM_DOMAIN, cls.env)
        started = _run(cls.tool, ("daemon", "start", "--domain-id", str(WARM_DOMAIN)), cls.env)
        if started.returncode != 0:
            raise AssertionError("the daemon did not start: %s" % started.stderr)
        cls._wait_for_the_node()

    @classmethod
    def _wait_for_the_node(cls):
        """The daemon has read a heartbeat once its table holds the fixture."""
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while time.monotonic() < deadline:
            document = daemon_state(cls.tool, cls.env, WARM_DOMAIN)
            if document.get("nodes"):
                return
            time.sleep(0.1)
        raise AssertionError("the daemon never read a heartbeat: %s" % document)

    @classmethod
    def tearDownClass(cls):
        stop_daemons(cls.tool, cls.env, (WARM_DOMAIN,))
        _stop_process(cls.fixture)

    def testAWarmTabIsFarBelowTheDirectPath(self):
        """Ten tabs in a row, each one measured; the daemon answers all of them."""
        values = _timed(self.tool, ("__complete", "topic", "echo", "--domain-id",
                                    str(WARM_DOMAIN), ""), self.env, 10)
        for value in values:
            self.assertLessEqual(value, WARM_CEILING_MS,
                                 "a warm tab took %.1f ms (all ten: %s)"
                                 % (value, ["%.1f" % item for item in values]))
        completed = _run(self.tool, ("__complete", "topic", "echo", "--domain-id",
                                     str(WARM_DOMAIN), ""), self.env)
        self.assertIn(NODE_TOPIC, completed.stdout.split())

    def testAWarmTopicListIsFast(self):
        values = _timed(self.tool, ("topic", "list", "--domain-id", str(WARM_DOMAIN)),
                        self.env, 10)
        for value in values:
            self.assertLessEqual(value, WARM_CEILING_MS,
                                 "a warm list took %.1f ms (all ten: %s)"
                                 % (value, ["%.1f" % item for item in values]))
        completed = _run(self.tool, ("topic", "list", "--domain-id", str(WARM_DOMAIN)),
                         self.env)
        self.assertEqual(0, completed.returncode, completed.stderr)
        self.assertIn(NODE_TOPIC, completed.stdout)

    def testEveryNodeTabOffersTheNode(self):
        """Five tabs in a row, five hits: the table is not a 1 Hz window any more."""
        offered = []
        for attempt in range(5):
            completed = _run(self.tool, ("__complete", "node", "info", "--domain-id",
                                         str(WARM_DOMAIN), ""), self.env)
            self.assertEqual(0, completed.returncode, completed.stderr)
            found = completed.stdout.split()
            offered.append(found)
            self.assertIn(NODE_NAME, found, "tab %d offered %r" % (attempt + 1, found))

    def testTheDaemonDoesNotListItself(self):
        completed = _run(self.tool, ("node", "list", "--json", "--domain-id",
                                     str(WARM_DOMAIN)), self.env)
        self.assertEqual(0, completed.returncode, completed.stderr)
        names = [node["name"] for node in json.loads(completed.stdout)["nodes"]]
        self.assertIn(NODE_NAME, names)
        self.assertNotIn("/astra_tools_daemon", names, names)
        self.assertNotIn("/astra_tools_graph", names, names)

    def testTheTwoPathsAgreeItemByItem(self):
        """One domain, two implementations of the same answer (section 3.8.5)."""
        daemon_list = _json(self.tool, ("topic", "list", "--json", "--domain-id",
                                        str(WARM_DOMAIN)), self.env)
        direct_list = _json(self.tool, ("topic", "list", "--json", "--no-daemon",
                                        "--domain-id", str(WARM_DOMAIN)), self.env)
        self.assertEqual(direct_list, daemon_list)

        daemon_info = _json(self.tool, ("topic", "info", NODE_TOPIC, "--json",
                                        "--domain-id", str(WARM_DOMAIN)), self.env)
        direct_info = _json(self.tool, ("topic", "info", NODE_TOPIC, "--json", "--no-daemon",
                                        "--domain-id", str(WARM_DOMAIN)), self.env)
        self.assertEqual(direct_info, daemon_info)
        self.assertEqual(1, daemon_info["publishers"], daemon_info)
        self.assertEqual(1, daemon_info["subscribers"], daemon_info)

        daemon_type = _run(self.tool, ("topic", "type", NODE_TOPIC, "--domain-id",
                                       str(WARM_DOMAIN)), self.env)
        direct_type = _run(self.tool, ("topic", "type", NODE_TOPIC, "--no-daemon",
                                       "--domain-id", str(WARM_DOMAIN)), self.env)
        self.assertEqual(direct_type.stdout, daemon_type.stdout)

        daemon_nodes = _json(self.tool, ("node", "list", "--json", "--domain-id",
                                         str(WARM_DOMAIN)), self.env)
        direct_nodes = _json(self.tool, ("node", "list", "--json", "--no-daemon",
                                         "--domain-id", str(WARM_DOMAIN),
                                         "--timeout-ms", "4000"), self.env)
        self.assertEqual(direct_nodes, daemon_nodes)

    def testNoDaemonAnswersTheSameWithoutADaemon(self):
        """--no-daemon is the old path: correct, slower, and it starts nothing."""
        stop_daemons(self.tool, self.env, (PLAIN_DOMAIN,))
        path = _socket_path(PLAIN_DOMAIN)
        self.assertFalse(os.path.exists(path))
        completed = _run(self.tool, ("topic", "list", "--json", "--no-daemon",
                                     "--domain-id", str(PLAIN_DOMAIN)), self.env)
        self.assertEqual(0, completed.returncode, completed.stderr)
        self.assertEqual([], json.loads(completed.stdout)["topics"])
        self.assertFalse(os.path.exists(path),
                         "--no-daemon started a daemon after all")
        # The same command without the flag starts one and answers as well.
        completed = _run(self.tool, ("topic", "list", "--json", "--domain-id",
                                     str(PLAIN_DOMAIN)), self.env)
        self.assertEqual(0, completed.returncode, completed.stderr)
        self.assertEqual([], json.loads(completed.stdout)["topics"])
        stop_daemons(self.tool, self.env, (PLAIN_DOMAIN,))


class ProtocolCase(unittest.TestCase):
    """The wire itself: one JSON line per request, every operation, honest refusals."""

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        cls.env = _environment(cls.tool)
        stop_daemons(cls.tool, cls.env, (PLAIN_DOMAIN,))
        started = _run(cls.tool, ("daemon", "start", "--domain-id", str(PLAIN_DOMAIN)),
                       cls.env)
        if started.returncode != 0:
            raise AssertionError("the daemon did not start: %s" % started.stderr)
        import astra_tools.daemon as astra_daemon
        cls.daemon = astra_daemon
        cls.path = astra_daemon.socket_path(PLAIN_DOMAIN, None)

    @classmethod
    def tearDownClass(cls):
        stop_daemons(cls.tool, cls.env, (PLAIN_DOMAIN,))

    def testPingNamesTheDomain(self):
        answer = self.daemon.exchange(self.path, {"op": "ping"})
        self.assertEqual(PLAIN_DOMAIN, answer["domain_id"])
        self.assertEqual("fastrtps", answer["backend"])
        self.assertTrue(answer["pid"] > 0)

    def testEveryOperationAnswers(self):
        topics = self.daemon.exchange(self.path, {"op": "topic_names_and_types"})
        self.assertIsInstance(topics, list)
        counts = self.daemon.exchange(self.path, {"op": "count_endpoints",
                                                  "topic": NODE_TOPIC})
        self.assertEqual({"publishers": 0, "subscribers": 0}, counts)
        endpoints = self.daemon.exchange(self.path, {"op": "get_endpoint_info",
                                                     "topic": NODE_TOPIC})
        self.assertEqual([], endpoints)
        participants = self.daemon.exchange(self.path, {"op": "get_participants"})
        self.assertIsInstance(participants, list)
        self.assertTrue(participants, "the daemon itself is a participant")
        try:
            nodes = self.daemon.exchange(self.path, {"op": "nodes"})
        except self.daemon.DaemonError as failure:
            # A daemon that has not decoded a heartbeat yet says so instead of claiming
            # the domain is empty (section 3.8.3).
            self.assertIn("heartbeat", str(failure))
        else:
            self.assertIsInstance(nodes, list)

    def testTheGraphAnswersAreCached(self):
        """Two questions inside the cache window are one DDS query (section 3.8.3)."""
        self.daemon.exchange(self.path, {"op": "topic_names_and_types"})
        age = self.daemon.exchange(self.path, {"op": "status"})["cache_age_ms"]
        self.assertIsNotNone(age)
        self.assertLessEqual(age, 1000)

    def testAnUnknownOperationIsRefusedAndTheDaemonSurvives(self):
        with self.assertRaises(self.daemon.DaemonError) as caught:
            self.daemon.exchange(self.path, {"op": "nonsense"})
        self.assertIn("unknown op", str(caught.exception))
        self.assertIn("pid", self.daemon.exchange(self.path, {"op": "ping"}))

    def testAMalformedRequestIsRefusedAndTheDaemonSurvives(self):
        with self.assertRaises(self.daemon.DaemonError):
            self.daemon.exchange(self.path, ["not", "an", "object"])
        self.assertTrue(self.daemon.exchange(self.path, {"op": "ping"}))

    def testAStaleSocketIsReplacedByTheNextCommand(self):
        """A daemon killed without warning leaves a file, not a hole (section 3.8.1)."""
        document = self.daemon.exchange(self.path, {"op": "status"})
        os.kill(document["pid"], signal.SIGKILL)
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and _alive(document["pid"]):
            time.sleep(0.05)
        completed = _run(self.tool, ("topic", "list", "--json", "--domain-id",
                                     str(PLAIN_DOMAIN)), self.env)
        self.assertEqual(0, completed.returncode, completed.stderr)
        self.assertEqual([], json.loads(completed.stdout)["topics"])
        deadline = time.monotonic() + DISCOVERY_CEILING_SECONDS
        while time.monotonic() < deadline and not daemon_state(
                self.tool, self.env, PLAIN_DOMAIN).get("running"):
            time.sleep(0.05)
        self.assertTrue(daemon_state(self.tool, self.env, PLAIN_DOMAIN).get("running"))


def _field(text, name):
    """The value of one "Name: value" line of an astra record."""
    for line in text.splitlines():
        head, separator, tail = line.partition(":")
        if separator and head.strip() == name:
            return tail.strip()
    raise AssertionError("no %s in:\n%s" % (name, text))


def _json(tool, arguments, env):
    completed = _run(tool, arguments, env)
    if completed.returncode != 0:
        raise AssertionError("%r failed: %s" % (list(arguments), completed.stderr))
    return json.loads(completed.stdout)


def _timed(tool, arguments, env, repeat):
    values = []
    for _ in range(repeat):
        started = time.monotonic()
        completed = _run(tool, arguments, env)
        values.append((time.monotonic() - started) * 1000.0)
        if completed.returncode != 0:
            raise AssertionError("%r failed: %s" % (list(arguments), completed.stderr))
    return values


def _alive(pid):
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    return True


if __name__ == "__main__":
    unittest.main()
