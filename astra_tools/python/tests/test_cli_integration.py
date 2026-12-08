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

"""Process level tests of `astra topic` and `astra node` (docs/design/astra_tools.md section 6).

Every case forks the installed entry point, so what is asserted is the contract a
script sees: exit codes, stdout records, stderr diagnostics. The publishers the
readers talk to are separate processes of the domain, which is what proves the
tools observe somebody else instead of their own objects.

The environment supplies the paths CTest configured:

  ASTRA_TOOLS_ASTRA                          the one entry point (bin/astra)
  ASTRA_TOOLS_FIXTURE                        the rclcpp fixture (heartbeat + IDL Chatter)
  ASTRA_TOOLS_CODEC_FIXTURE                  the C++ codec fixture (payload + values)
  ASTRA_TOOLS_TEST_REGISTRY                  the registry fixture root to install
"""

import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

from daemon_support import stop_daemons, stop_stray_fixtures

TESTS_DIRECTORY = os.path.dirname(os.path.abspath(__file__))
TYPE_NAME = "astra::tools::test::Sample"
SCHEMA_HASH = "0123456789abcdef0123456789abcdef"

#: The discovery channel and its type (astra_rclcpp/idl/graph.idl,
#: docs/design/astra_rclcpp.md 3.10). The node cases assert endpoint type names
#: decoded out of it, so the names are spelled out here.
HEARTBEAT_TYPE_NAME = "astra::graph::msg::NodeState"
ENDPOINT_TYPE_NAME = "astra::graph::msg::Endpoint"
CHATTER_TYPE_NAME = "astra::fixture::Chatter"

#: One domain per fixture process: ctest may run the classes concurrently.
CODEC_DOMAIN = 131
NODE_DOMAIN = 132
KILL_DOMAIN = 133


def setUpModule():
    """Clear the domains of this file of the fixtures of an earlier, interrupted run.

    A fixture that was killed with its ctest process keeps publishing into its domain,
    and this run then sees two publishers where it started one. The three domains below
    are this file's own (docs/design/astra_tools.md, the domain table at its end).
    """
    stop_stray_fixtures((CODEC_DOMAIN, NODE_DOMAIN, KILL_DOMAIN))


def tearDownModule():
    """Stop the daemons these domains started: a test run leaves no resident process.

    Every dynamic command here answers through the daemon when it can, and a daemon
    stays up by design (docs/design/astra_tools.md 3.8), so the file that started them
    stops them.
    """
    tool = os.environ.get("ASTRA_TOOLS_ASTRA")
    if not tool or not os.path.exists(tool):
        return
    stop_daemons(tool, dict(os.environ), (CODEC_DOMAIN, NODE_DOMAIN, KILL_DOMAIN))


def _required(name):
    value = os.environ.get(name)
    if not value or not os.path.exists(value):
        raise unittest.SkipTest("%s is not configured" % name)
    return value


def _run(argv, env=None, timeout=120):
    return subprocess.run(argv, env=env, capture_output=True, text=True, timeout=timeout)


def _start(command, env):
    """Start a fixture process and wait for the line it prints once it publishes."""
    process = subprocess.Popen(command, env=env, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True)
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        line = process.stdout.readline()
        if line:
            if line.startswith("ready"):
                return process, line
            continue
        if process.poll() is not None:
            break
    error = process.stderr.read() if process.poll() is not None else ""
    _stop(process)
    raise AssertionError("the fixture did not become ready: %s" % error)


def _stop(process):
    if process.poll() is not None:
        return
    process.send_signal(signal.SIGTERM)
    try:
        process.wait(timeout=20)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=20)




#: How long a discovery dependent case keeps looking for the domain to converge.
#:
#: One window is not enough on a machine where Fast DDS cannot use shared memory (the
#: /dev/shm failure sends it to UDP and discovery gets slower than the 1 Hz heartbeat
#: suggests), so a case retries its command until this ceiling instead of trusting a
#: single two second look at the graph.
DISCOVERY_CEILING_SECONDS = 8.0

#: The pause between two attempts. Each attempt polls the graph for its own
#: --timeout-ms, so this only separates two of those polls.
RETRY_INTERVAL_SECONDS = 0.1


class Attempt(object):
    """The final run of a retried command, with what the retries cost.

    It answers returncode/stdout/stderr like a CompletedProcess, so a case reads the
    same either way, and describe() is the message a failed assertion prints: how many
    attempts there were, how long they took, and what the graph held when the ceiling
    passed.
    """

    __slots__ = ("completed", "attempts", "seconds", "diagnosis")

    def __init__(self, completed, attempts, seconds):
        self.completed = completed
        self.attempts = attempts
        self.seconds = seconds
        self.diagnosis = ""

    def __getattr__(self, name):
        return getattr(self.completed, name)

    def describe(self):
        return ("%d attempt(s) over %.1f s, last exit %s\nstdout:\n%s\nstderr:\n%s\n%s"
                % (self.attempts, self.seconds, self.completed.returncode,
                   self.completed.stdout, self.completed.stderr, self.diagnosis))


def _message(completed):
    """The assertion message of a command that had to succeed."""
    describe = getattr(completed, "describe", None)
    return describe() if describe else completed.stderr


def _run_until(argv, env, probe=None, accepts=None):
    """Run @a argv until it is accepted or DISCOVERY_CEILING_SECONDS passes.

    @a accepts decides what "accepted" means (exit code 0 by default), so a case that
    expects a specific failure still retries: a domain that has not converged produces a
    different failure than the one the case is about.
    """
    ok = accepts if accepts is not None else (lambda completed: completed.returncode == 0)
    started = time.monotonic()
    attempts = 0
    while True:
        attempts += 1
        completed = _run(argv, env=env)
        elapsed = time.monotonic() - started
        if ok(completed) or elapsed >= DISCOVERY_CEILING_SECONDS:
            attempt = Attempt(completed, attempts, elapsed)
            if not ok(completed) and probe is not None:
                attempt.diagnosis = "graph at that moment: %s" % probe()
            return attempt
        time.sleep(RETRY_INTERVAL_SECONDS)


#: The one tab indented line of a single topic block: the arrival intervals of the
#: window, in seconds, and how many of them the window holds.
_HZ_DELTA_LINE = re.compile(r"^min: (?P<min>[0-9.]+)s max: (?P<max>[0-9.]+)s "
                            r"std dev: (?P<std_dev>[0-9.]+)s window: (?P<window>[0-9]+)$")


def _hz_table_rows(text):
    """The topic rows of the table form: header, rule and the gap between blocks are not."""
    return [line for line in text.splitlines()
            if line.strip() and not line.strip().startswith("topic")
            and set(line.strip()) != {"="}]


def _hz_rate(row):
    """The rate column of one table row."""
    return float(row.split()[1])


def _hz_window(row):
    """The window column of one table row: the arrival intervals the window holds."""
    return int(row.split()[5])


def _hz_blocks(text):
    """The blocks of the single topic form, one dict per block.

    A block is the two lines of a measurement -- "average rate: N" and the tab indented
    min/max/std dev/window line -- or the single line of a topic without a new sample.
    The banner and the note of a measurement (the gap a resume spans, the warming up
    marker) belong to no block of their own, which is what lets a case count blocks.
    """
    blocks = []
    current = None
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("subscribed to ["):
            continue
        if stripped.startswith("average rate: "):
            current = {"rate": float(stripped[len("average rate: "):]), "min": None,
                       "max": None, "std_dev": None, "window": None, "notes": []}
            blocks.append(current)
        elif stripped.startswith("min: "):
            fields = _HZ_DELTA_LINE.match(stripped)
            current["min"] = float(fields.group("min"))
            current["max"] = float(fields.group("max"))
            current["std_dev"] = float(fields.group("std_dev"))
            current["window"] = int(fields.group("window"))
        elif stripped.startswith("no new message"):
            current = {"rate": None, "min": None, "max": None, "std_dev": None,
                       "window": None, "notes": [stripped]}
            blocks.append(current)
        else:
            current["notes"].append(stripped)
    return blocks


def _hz_rates_in_range(text, blocks, low=17.0, high=23.0):
    """True when @p blocks blocks were printed and every one of them measured a rate."""
    printed = _hz_blocks(text)
    if len(printed) != blocks:
        return False
    for block in printed:
        if block["rate"] is None:
            return False
        if not low <= block["rate"] <= high:
            return False
    return True


def _hz_json_objects(text):
    """The NDJSON objects of one hz run; an empty list when a line is not JSON."""
    objects = []
    for line in text.splitlines():
        if not line.strip():
            continue
        try:
            objects.append(json.loads(line))
        except ValueError:
            return []
    return objects


class RegistryPrefix(object):
    """A temporary install prefix carrying the registry fixture.

    Nothing depends on what the machine has installed: the tests install their own
    registry the way the generator does, one directory per message package.
    """

    def __init__(self, root):
        self._root = root

    def install(self):
        types_root = os.path.join(self._root, "share", "astra", "types")
        source = os.environ.get("ASTRA_TOOLS_TEST_REGISTRY")
        if not source or not os.path.isdir(source):
            raise unittest.SkipTest("ASTRA_TOOLS_TEST_REGISTRY is not configured")
        for package in sorted(os.listdir(source)):
            package_dir = os.path.join(source, package)
            if os.path.isdir(package_dir):
                shutil.copytree(package_dir, os.path.join(types_root, package))
        return types_root


def registry_roots(prefix_root):
    """ASTRA_TYPE_REGISTRY_DIR for one case: the fixture registry plus the heartbeat one.

    The heartbeat is an IDL type of astra_rclcpp, so a node case needs the registry that
    module installs next to the fixture registry; the reader merges every root it is
    given (docs/09-type-registry.md section 2), which is what makes the two packages
    coexist instead of one replacing the other.
    """
    roots = [prefix_root]
    heartbeat = os.environ.get("ASTRA_TOOLS_HEARTBEAT_REGISTRY")
    if not heartbeat:
        raise unittest.SkipTest("ASTRA_TOOLS_HEARTBEAT_REGISTRY is not configured")
    roots.append(heartbeat)
    return os.pathsep.join(roots)


class TopicCommandCase(unittest.TestCase):
    """`astra topic` against publishers of the codec fixture's payload."""

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        codec = _required("ASTRA_TOOLS_CODEC_FIXTURE")
        cls.directory = tempfile.mkdtemp(prefix="astra-tools-topic-")
        completed = _run([codec, "--emit", cls.directory])
        if completed.returncode != 0:
            raise unittest.SkipTest("the codec fixture failed: %s" % completed.stderr)
        cls.env = dict(os.environ,
                       ASTRA_TYPE_REGISTRY_DIR=registry_roots(RegistryPrefix(cls.directory).install()))
        cls.topic = "/astra_tools/codec"
        cls.publisher, cls.ready = _start(
            [sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
             "--topic", cls.topic, "--type-name", TYPE_NAME, "--schema-hash", SCHEMA_HASH,
             "--payload", os.path.join(cls.directory, "payload.bin"),
             "--domain-id", str(CODEC_DOMAIN), "--rate-hz", "20"], cls.env)
        # A second topic of the same domain: "hz a b" and "type a b" answer per topic, and
        # two publishers are what proves each name is resolved instead of repeated.
        cls.second_topic = "/astra_tools/codec2"
        cls.second_publisher, _ = _start(
            [sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
             "--topic", cls.second_topic, "--type-name", TYPE_NAME, "--schema-hash", SCHEMA_HASH,
             "--payload", os.path.join(cls.directory, "payload.bin"),
             "--domain-id", str(CODEC_DOMAIN), "--rate-hz", "20"], cls.env)
        # A writer that never publishes: the topic is in the graph with its type identity
        # and carries no sample, which is what the "no new message" row answers.
        cls.silent_topic = "/astra_tools/silent"
        cls.silent_publisher, _ = _start(
            [sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
             "--topic", cls.silent_topic, "--type-name", TYPE_NAME,
             "--schema-hash", SCHEMA_HASH,
             "--payload", os.path.join(cls.directory, "payload.bin"),
             "--domain-id", str(CODEC_DOMAIN), "--silent"], cls.env)

    @classmethod
    def tearDownClass(cls):
        _stop(cls.silent_publisher)
        _stop(cls.second_publisher)
        _stop(cls.publisher)
        shutil.rmtree(cls.directory, ignore_errors=True)

    def _graph(self):
        """What the graph holds right now; the first question a failure asks."""
        completed = _run([self.tool, "topic", "list", "--json",
                          "--domain-id", str(CODEC_DOMAIN), "--timeout-ms", "1500"],
                         env=self.env)
        return completed.stdout.strip() or completed.stderr.strip() or "(no output)"

    def _topic(self, *arguments, **options):
        """One topic command; @a once opts out of the retries (for the negative cases)."""
        argv = [self.tool, "topic"] + list(arguments) + ["--domain-id", str(CODEC_DOMAIN)]
        if options.get("once"):
            return _run(argv, env=self.env)
        return _run_until(argv, self.env, self._graph, options.get("accepts"))


    def testListReportsTheTopicAndItsEndpointCount(self):
        completed = self._topic("list", "--timeout-ms", "2000")
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("TOPIC", completed.stdout)
        self.assertIn(self.topic, completed.stdout)
        self.assertIn(TYPE_NAME, completed.stdout)
        self.assertRegex(completed.stdout, r"\n%s\s+%s\s+1\s+0" % (self.topic, TYPE_NAME))

    def testListVerbosePrintsTheSchemaHash(self):
        completed = self._topic("list", "--verbose", "--timeout-ms", "2000")
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("SCHEMA", completed.stdout)
        self.assertIn(SCHEMA_HASH, completed.stdout)

    def testListJsonIsOneDocument(self):
        completed = self._topic("list", "--json", "--timeout-ms", "2000")
        self.assertEqual(completed.returncode, 0, _message(completed))
        document = json.loads(completed.stdout)
        entry = [topic for topic in document["topics"] if topic["name"] == self.topic][0]
        self.assertEqual(entry["type_name"], TYPE_NAME)
        self.assertEqual(entry["schema"], SCHEMA_HASH)
        self.assertEqual(entry["publishers"], 1)
        self.assertEqual(entry["subscribers"], 0)

    def testInfoReportsTypeSchemaAndCounts(self):
        completed = self._topic("info", self.topic)
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("Type", completed.stdout)
        self.assertIn(TYPE_NAME, completed.stdout)
        self.assertIn("Schema", completed.stdout)
        self.assertIn(SCHEMA_HASH, completed.stdout)
        self.assertIn("Publisher count", completed.stdout)
        self.assertIn("pub  ", completed.stdout)

    def testEchoPrintsDecodedYamlByDefault(self):
        completed = self._topic("echo", self.topic, "--count", "2", "--timeout-ms", "5000")
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertEqual(completed.stdout.count("text: frame-7"), 2)
        self.assertIn("count: 42", completed.stdout)
        self.assertIn("- model: sda", completed.stdout)
        self.assertIn("note: unit-test", completed.stdout)
        self.assertIn("missing: null", completed.stdout)
        self.assertNotIn("hex", completed.stdout)
        self.assertNotIn("bytes", completed.stdout)

    def testEchoFieldSelectsOneNestedValue(self):
        completed = self._topic("echo", self.topic, "--count", "1", "--field", "devices.0.model")
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertEqual(completed.stdout.strip(), "sda")

    def testEchoJsonCarriesTheDecodedMessage(self):
        completed = self._topic("echo", self.topic, "--count", "1", "--json", "--no-arrived")
        self.assertEqual(completed.returncode, 0, _message(completed))
        document = json.loads(completed.stdout.splitlines()[0])
        self.assertEqual(document["type_name"], TYPE_NAME)
        self.assertEqual(document["message"]["text"], "frame-7")
        self.assertEqual(document["message"]["devices"][1]["model"], "nvme0n1")
        self.assertNotIn("arrived", document)

    def testEchoRawPrintsTheEnvelopeAndTheBytes(self):
        completed = self._topic("echo", self.topic, "--count", "1", "--raw")
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("bytes", completed.stdout)
        self.assertIn("hex", completed.stdout)
        self.assertIn(TYPE_NAME, completed.stdout)
        self.assertNotIn("text: frame-7", completed.stdout)

    def testEchoWithoutTheTypeInTheRegistryFailsAndSuggestsRaw(self):
        empty = tempfile.mkdtemp(prefix="astra-tools-empty-")
        try:
            env = dict(self.env, ASTRA_TYPE_REGISTRY_DIR=empty)
            # The registry answer is the expected one; a domain that has not converged yet
            # answers "not in the domain graph" instead, so the case retries until the
            # failure it is about shows up.
            completed = _run_until(
                [self.tool, "topic", "echo", self.topic, "--count", "1",
                 "--domain-id", str(CODEC_DOMAIN)], env,
                self._graph, lambda failed: "--raw" in failed.stderr)
        finally:
            shutil.rmtree(empty, ignore_errors=True)
        self.assertEqual(completed.returncode, 1, _message(completed))
        self.assertIn("--raw", completed.stderr)
        self.assertEqual(completed.stdout, "")

    def testHzReportsARate(self):
        completed = _run_until(
            [self.tool, "topic", "hz", self.topic, "--count", "1", "--interval-ms", "500",
             "--window", "100", "--json", "--domain-id", str(CODEC_DOMAIN)],
            self.env, self._graph,
            lambda done: done.returncode == 0 and any(
                entry["samples"] > 1 for entry in _hz_json_objects(done.stdout)))
        self.assertEqual(completed.returncode, 0, _message(completed))
        entries = _hz_json_objects(completed.stdout)
        self.assertEqual(len(entries), 1, completed.stdout)
        entry = entries[0]
        self.assertEqual(entry["topic"], self.topic)
        self.assertGreater(entry["samples"], 1)
        self.assertGreater(entry["rate_hz"], 0.0)
        self.assertEqual(entry["status"], "ok")

    def testHzCountIsTheNumberOfBlocks(self):
        """--count limits printed blocks; the window fills behind them and stops at N."""
        completed = _run_until(
            [self.tool, "topic", "hz", self.topic, "--count", "3", "--interval-ms", "500",
             "--window", "50", "--domain-id", str(CODEC_DOMAIN)], self.env, self._graph,
            lambda done: done.returncode == 0 and _hz_rates_in_range(
                done.stdout, 3, low=19.0, high=21.0))
        self.assertEqual(completed.returncode, 0, _message(completed))
        blocks = _hz_blocks(completed.stdout)
        # The banner is printed once for the run; --count counts blocks, not its lines.
        self.assertEqual(len(blocks), 3, completed.stdout)
        self.assertEqual(completed.stdout.count("subscribed to [%s]" % self.topic), 1,
                         completed.stdout)
        for block in blocks:
            self.assertGreaterEqual(block["rate"], 19.0, completed.stdout)
            self.assertLessEqual(block["rate"], 21.0, completed.stdout)
            # The single topic form prints the intervals themselves, in seconds: a 20 Hz
            # topic is one arrival every 50 ms, whatever a rate column would say.
            self.assertGreaterEqual(block["min"], 0.045, completed.stdout)
            self.assertLessEqual(block["max"], 0.055, completed.stdout)
            self.assertGreaterEqual(block["std_dev"], 0.0, completed.stdout)
        # The window keeps the newest 50 arrival intervals: it grows, never past 50.
        counts = [block["window"] for block in blocks]
        self.assertTrue(all(0 < count <= 50 for count in counts), counts)
        self.assertGreater(counts[-1], counts[0], counts)

    def testHzJsonIsOneObjectPerRow(self):
        completed = _run_until(
            [self.tool, "topic", "hz", self.topic, "--count", "3", "--interval-ms", "300",
             "--window", "300", "--json", "--domain-id", str(CODEC_DOMAIN)],
            self.env, self._graph,
            lambda done: done.returncode == 0 and len(_hz_json_objects(done.stdout)) == 3
            and all(entry["samples"] > 0 for entry in _hz_json_objects(done.stdout)))
        self.assertEqual(completed.returncode, 0, _message(completed))
        entries = _hz_json_objects(completed.stdout)
        self.assertEqual(len(entries), 3, completed.stdout)
        for entry in entries:
            self.assertEqual(set(entry), {
                "topic", "type_name", "samples", "window", "interval_ms", "rate_hz",
                "min_rate_hz", "max_rate_hz", "mean_interval_ms", "min_interval_ms",
                "max_interval_ms", "std_dev_s", "status"})
            self.assertEqual(entry["topic"], self.topic)
            self.assertEqual(entry["window"], 300)
            self.assertEqual(entry["interval_ms"], 300)
            self.assertEqual(entry["status"], "ok")
            self.assertGreater(entry["samples"], 0)
            self.assertLessEqual(entry["samples"], 300)
            # The deviation is an interval in seconds, like the two beside it. A block
            # whose window holds a single interval has no deviation to report yet and says
            # 0.0 rather than refusing to answer (4.1), which a busy machine reaches in the
            # first block of a 300 ms cadence.
            self.assertGreaterEqual(entry["std_dev_s"], 0.0)
            self.assertLess(entry["std_dev_s"], 1.0)
            if entry["samples"] > 1:
                self.assertGreater(entry["std_dev_s"], 0.0)

    def testHzOfTwoTopicsPrintsOneRowForEach(self):
        completed = self._topic("hz", self.topic, self.second_topic, "--count", "1",
                                "--interval-ms", "300")
        self.assertEqual(completed.returncode, 0, _message(completed))
        rows = _hz_table_rows(completed.stdout)
        self.assertEqual(len(rows), 2, completed.stdout)
        self.assertIn(self.topic, rows[0])
        self.assertIn(self.second_topic, rows[1])
        # The table, its columns and the rule under the header, exactly once: this run
        # printed one block and the header belongs to the block, not to the run.
        self.assertEqual(completed.stdout.count("min_delta"), 1, completed.stdout)
        # The rule is as long as a padded row -- the topic column is the longest name plus a
        # gap, and these two names do not reach the 26 character floor -- and the header
        # above it is one character longer, its last cell reaching one past the rule. A row
        # carrying a note after its window column is longer than the rule, so the check is a
        # floor: the geometry itself is pinned by the hz_output cases.
        rules = [line for line in completed.stdout.splitlines() if set(line) == {"="}]
        self.assertEqual(len(rules), 1, completed.stdout)
        self.assertTrue(all(len(row) >= len(rules[0]) for row in rows), completed.stdout)
        header = completed.stdout.splitlines()[0]
        self.assertEqual(len(header), len(rules[0]) + 1, completed.stdout)

    def testHzJsonCarriesOneObjectPerTopicPerRow(self):
        completed = self._topic("hz", self.topic, self.second_topic, "--count", "2",
                                "--interval-ms", "300", "--json")
        self.assertEqual(completed.returncode, 0, _message(completed))
        entries = _hz_json_objects(completed.stdout)
        self.assertEqual(len(entries), 4, completed.stdout)
        self.assertEqual([entry["topic"] for entry in entries],
                         [self.topic, self.second_topic] * 2)

    def testHzOfATopicWithoutDataKeepsPrintingNoNewMessage(self):
        """A topic in the graph with nothing on the wire is a row, not a failure."""
        completed = self._topic("hz", self.silent_topic, "--count", "3",
                                "--interval-ms", "300", "--timeout-ms", "20000")
        self.assertEqual(completed.returncode, 0, _message(completed))
        blocks = _hz_blocks(completed.stdout)
        self.assertEqual(len(blocks), 3, completed.stdout)
        for block in blocks:
            # No numbers to keep: in the single topic form the line is the whole block.
            self.assertIsNone(block["rate"], completed.stdout)
            self.assertEqual(block["notes"], ["no new message"], completed.stdout)
        self.assertEqual(completed.stdout.count("subscribed to [%s]" % self.silent_topic),
                         1, completed.stdout)

    def testHzOfAnAbsentTopicWaitsInsteadOfFailing(self):
        """Nothing at all on the name: two waiting rows and exit code 0 (2.1.1)."""
        completed = self._topic("hz", "/no/such/topic", "--count", "2",
                                "--interval-ms", "300", "--timeout-ms", "20000", once=True)
        self.assertEqual(completed.returncode, 0, _message(completed))
        blocks = _hz_blocks(completed.stdout)
        self.assertEqual(len(blocks), 2, completed.stdout)
        for block in blocks:
            self.assertEqual(
                block["notes"],
                ["no new message (waiting for /no/such/topic to appear)"], completed.stdout)

    def testHzStartsMeasuringWhenThePublisherAppears(self):
        """A name the graph does not know yet is watched, not rejected (2.1.1)."""
        topic = "/astra_tools/late"
        completed, stderr = self._run_while_publishing(topic, "--count", "14",
                                                       "--interval-ms", "400")
        blocks = _hz_blocks(completed)
        self.assertEqual(len(blocks), 14, completed)
        # The first block is the waiting one: the name is not in the graph until the
        # publisher starts a second into the run.
        self.assertEqual(len(blocks[0]["notes"]), 1, completed)
        self.assertIn("no new message", blocks[0]["notes"][0], completed)
        measured = [block for block in blocks if block["rate"] is not None]
        self.assertTrue(measured, "no window reported a rate: %s" % completed)
        self.assertGreaterEqual(measured[-1]["rate"], 17.0, completed)
        self.assertLessEqual(measured[-1]["rate"], 23.0, completed)

    def testHzOfAQuietTopicKeepsItsLastMeasurement(self):
        """A row without a sample keeps the statistics the window already holds."""
        topic = "/astra_tools/stops"
        completed, _ = self._run_while_publishing(
            topic, "--count", "20", "--interval-ms", "300", "--json", stop_after=2.0)
        entries = _hz_json_objects(completed)
        self.assertEqual(len(entries), 20, completed)
        quiet = [entry for entry in entries if entry["status"] == "no_new_message"]
        self.assertTrue(quiet, "no quiet row in %s" % completed)
        measured = [entry for entry in entries if entry["status"] == "ok"]
        self.assertTrue(measured, "no measured row in %s" % completed)
        # Nothing is cleared: the window, and the numbers it gives, stay where they were.
        self.assertEqual(quiet[-1]["samples"], measured[-1]["samples"], completed)
        self.assertGreaterEqual(quiet[-1]["rate_hz"], 17.0, completed)

    def _run_while_publishing(self, topic, *arguments, **options):
        """Run hz on @p topic and start its publisher a second into the run.

        @a options["stop_after"] stops the publisher that many seconds after it became
        ready, so a case can also watch a topic go quiet; @a options["rate_hz"] is the
        rate of the publisher (20 Hz unless a case needs a slow one).
        """
        process = subprocess.Popen(
            [self.tool, "topic", "hz", topic] + list(arguments)
            + ["--domain-id", str(CODEC_DOMAIN)], env=self.env,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        publisher = None
        try:
            time.sleep(1.0)
            publisher, _ = _start(
                [sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
                 "--topic", topic, "--type-name", TYPE_NAME, "--schema-hash", SCHEMA_HASH,
                 "--payload", os.path.join(self.directory, "payload.bin"),
                 "--domain-id", str(CODEC_DOMAIN),
                 "--rate-hz", str(options.get("rate_hz", 20))], self.env)
            if options.get("stop_after") is not None:
                time.sleep(options["stop_after"])
                _stop(publisher)
            stdout, stderr = process.communicate(timeout=180)
        finally:
            if publisher is not None:
                _stop(publisher)
                for stream in (publisher.stdout, publisher.stderr):
                    stream.close()
            _stop(process)
        self.assertEqual(process.returncode, 0, stderr)
        return stdout, stderr

    def testHzKeepsWaitingWithoutATimeout(self):
        """No --timeout-ms: the command waits for a sample forever, Ctrl-C ends it."""
        process = subprocess.Popen(
            [self.tool, "topic", "hz", self.silent_topic, "--interval-ms", "500",
             "--domain-id", str(CODEC_DOMAIN)], env=self.env,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            time.sleep(3.0)
            process.send_signal(signal.SIGINT)
            stdout, stderr = process.communicate(timeout=60)
        finally:
            _stop(process)
        self.assertEqual(process.returncode, 0, stderr)
        self.assertNotIn("Traceback", stderr)
        blocks = _hz_blocks(stdout)
        self.assertGreaterEqual(len(blocks), 2, stdout)
        self.assertEqual(blocks[-1]["notes"], ["no new message"], stdout)

    def testHzPrintsTheLastBlockWhenInterrupted(self):
        """Ctrl-C prints the block that was being measured, and the run still exits 0.

        The signal only raises a flag, so the loop leaves through its own exit: the block
        the interrupt cut short is printed before the command returns 0 (section 3.4).
        The interval is longer than the whole run, so the one block that comes out can
        only be the interrupt's -- the loop never reached its first one.
        """
        topic = "/astra_tools/interrupted-mid-block"
        process = subprocess.Popen(
            [self.tool, "topic", "hz", topic, "--interval-ms", "5000",
             "--domain-id", str(CODEC_DOMAIN)], env=self.env,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        publisher = None
        try:
            publisher, _ = _start(
                [sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
                 "--topic", topic, "--type-name", TYPE_NAME, "--schema-hash", SCHEMA_HASH,
                 "--payload", os.path.join(self.directory, "payload.bin"),
                 "--domain-id", str(CODEC_DOMAIN), "--rate-hz", "20"], self.env)
            # Long enough for discovery to match the reader, far short of the 5 s
            # interval: the loop has not printed a block of its own yet.
            time.sleep(2.0)
            process.send_signal(signal.SIGINT)
            stdout, stderr = process.communicate(timeout=60)
        finally:
            if publisher is not None:
                _stop(publisher)
                for stream in (publisher.stdout, publisher.stderr):
                    stream.close()
            _stop(process)
        self.assertEqual(process.returncode, 0, stderr)
        self.assertNotIn("Traceback", stderr)
        blocks = _hz_blocks(stdout)
        self.assertEqual(len(blocks), 1, stdout)
        # A whole measurement -- both lines, the interval line included.
        last = blocks[0]
        for key in ("rate", "min", "max", "std_dev", "window"):
            self.assertIsNotNone(last[key], stdout)
        self.assertGreaterEqual(last["rate"], 17.0, stdout)
        self.assertLessEqual(last["rate"], 23.0, stdout)
        self.assertGreater(last["window"], 0, stdout)

    def testHzGivesUpWhenAnExplicitTimeoutPasses(self):
        completed = self._topic("hz", self.silent_topic, "--count", "5",
                                "--interval-ms", "300", "--timeout-ms", "500", once=True)
        self.assertEqual(completed.returncode, 1, _message(completed))
        self.assertIn("500 ms", completed.stderr)
        self.assertIn(self.silent_topic, completed.stderr)

    def testHzWindowIsTheNewestIntervals(self):
        """--window caps the intervals the rates average over; it is not a duration."""
        completed = self._topic("hz", self.topic, "--count", "3", "--interval-ms", "400",
                                "--window", "5")
        self.assertEqual(completed.returncode, 0, _message(completed))
        blocks = _hz_blocks(completed.stdout)
        self.assertEqual(len(blocks), 3, completed.stdout)
        for block in blocks:
            self.assertLessEqual(block["window"], 5, completed.stdout)
        self.assertEqual(blocks[-1]["window"], 5, completed.stdout)

    def testHzOfASlowTopicAveragesRealIntervals(self):
        """A 2 Hz topic proves the rates come from a window of intervals, not one sample.

        One interval per row (a time window that catches a single sample) would make
        min/max a guess of one spacing; here the window keeps the newest intervals, so
        once it holds a few of them min and max land on the publisher's own period.
        """
        topic = "/astra_tools/slow"
        completed, _ = self._run_while_publishing(
            topic, "--count", "4", "--interval-ms", "1000", "--window", "50",
            "--json", rate_hz=2)
        entries = _hz_json_objects(completed)
        measured = [entry for entry in entries if entry["status"] == "ok"]
        self.assertTrue(measured, "no row measured the slow topic: %s" % completed)
        last = measured[-1]
        # The window had time to collect several real intervals before this row.
        self.assertGreaterEqual(last["samples"], 3, completed)
        self.assertLessEqual(last["samples"], 50, completed)
        for key in ("rate_hz", "min_rate_hz", "max_rate_hz"):
            self.assertGreaterEqual(last[key], 1.7, "%s of %s" % (key, completed))
            self.assertLessEqual(last[key], 2.3, "%s of %s" % (key, completed))
        # The same window as arrival intervals: half a second each, tightly spread.
        self.assertGreaterEqual(last["min_interval_ms"], 400.0, completed)
        self.assertLessEqual(last["max_interval_ms"], 600.0, completed)
        self.assertLessEqual(last["std_dev_s"], 0.1, completed)

    def testTypePrintsTheTypeNameOfOneTopic(self):
        completed = self._topic("type", self.topic)
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertEqual(completed.stdout, TYPE_NAME + "\n")

    def testTypePrintsOneLinePerTopic(self):
        completed = self._topic("type", self.topic, self.second_topic)
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertEqual(completed.stdout.splitlines(), [TYPE_NAME, TYPE_NAME])

    def testTypeJsonCarriesOneEntryPerTopic(self):
        completed = self._topic("type", self.topic, self.second_topic, "--json")
        self.assertEqual(completed.returncode, 0, _message(completed))
        document = json.loads(completed.stdout)
        self.assertEqual([entry["name"] for entry in document["topics"]],
                         [self.topic, self.second_topic])
        self.assertEqual([entry["type_name"] for entry in document["topics"]],
                         [TYPE_NAME, TYPE_NAME])

    def testTypeOfAnUnknownTopicFails(self):
        completed = self._topic("type", "/topic_absent", once=True)
        self.assertEqual(completed.returncode, 1)
        self.assertIn("not in the domain graph", completed.stderr)

    def testInfoOfAnUnknownTopicFails(self):
        completed = self._topic("info", "/topic_absent", once=True)
        self.assertEqual(completed.returncode, 1)
        self.assertIn("not in the domain graph", completed.stderr)

    def testEchoOfAnUnknownTopicFails(self):
        completed = self._topic("echo", "/topic_absent", "--count", "1", once=True)
        self.assertEqual(completed.returncode, 1)
        self.assertIn("not in the domain graph", completed.stderr)

    def testUsageErrorsExitWithTwo(self):
        for arguments in (["echo"], ["info"], ["type"], ["hz"],
                          ["echo", "--yaml", "--json", self.topic],
                          ["echo", self.topic, "--count", "0"],
                          ["hz", self.topic, "--count", "0"]):
            completed = _run([self.tool, "topic"] + arguments, env=self.env)
            self.assertEqual(completed.returncode, 2, arguments)
        completed = _run([self.tool, "topic", "list", "--domain-id", "not-a-number"],
                         env=self.env)
        self.assertEqual(completed.returncode, 2)

    def testAnUnknownOptionIsAUsageError(self):
        completed = _run([self.tool, "topic", "list", "--nonsense"], env=self.env)
        self.assertEqual(completed.returncode, 2)
        self.assertEqual(completed.stdout, "")


class NodeCommandCase(unittest.TestCase):
    """`astra node` against a real rclcpp node of the domain."""

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        fixture = _required("ASTRA_TOOLS_FIXTURE")
        cls.directory = tempfile.mkdtemp(prefix="astra-tools-node-")
        cls.env = dict(os.environ,
                       ASTRA_TYPE_REGISTRY_DIR=registry_roots(RegistryPrefix(cls.directory).install()))
        # A node is created with a bare name; the heartbeat composes "/" + name.
        cls.node_name = "/pytools_fixture"
        cls.fixture, ready = _start(
            [fixture, "--domain-id", str(NODE_DOMAIN), "--node-name", "pytools_fixture",
             "--topic", "/astra_tools/chatter"], cls.env)
        cls.pid = int([token for token in ready.split()
                       if token.startswith("pid=")][0].split("=")[1])

    @classmethod
    def tearDownClass(cls):
        _stop(cls.fixture)
        shutil.rmtree(cls.directory, ignore_errors=True)

    def _nodes(self):
        """What the heartbeat says right now; the first question a failure asks."""
        completed = _run([self.tool, "node", "list", "--json",
                          "--domain-id", str(NODE_DOMAIN), "--timeout-ms", "2000"],
                         env=self.env)
        return completed.stdout.strip() or completed.stderr.strip() or "(no output)"

    def _node(self, *arguments, **options):
        """One node command; @a once opts out of the retries (for the negative cases)."""
        # A heartbeat is published once a second, so a generous budget keeps the case
        # about the command's contract instead of about discovery latency.
        argv = ([self.tool, "node"] + list(arguments)
                + ["--domain-id", str(NODE_DOMAIN), "--timeout-ms", "4000"])
        if options.get("once"):
            return _run(argv, env=self.env)
        return _run_until(argv, self.env, self._nodes, options.get("accepts"))


    def testListShowsTheNodePidAndEndpointCount(self):
        completed = self._node("list")
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("NODE", completed.stdout)
        self.assertIn(self.node_name, completed.stdout)
        self.assertIn(str(self.pid), completed.stdout)
        self.assertRegex(completed.stdout, r"%s\s+%d\s+\S+\s+2" % (self.node_name, self.pid))

    def testListJsonCarriesBackendAndDomain(self):
        completed = self._node("list", "--json")
        self.assertEqual(completed.returncode, 0, _message(completed))
        document = json.loads(completed.stdout)
        entry = [node for node in document["nodes"] if node["name"] == self.node_name][0]
        self.assertEqual(entry["pid"], self.pid)
        self.assertEqual(entry["endpoints"], 2)
        self.assertTrue(entry["backend"])
        self.assertEqual(entry["domain"], str(NODE_DOMAIN))

    def testInfoReportsBothEndpointKinds(self):
        completed = self._node("info", self.node_name)
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("Endpoints", completed.stdout)
        self.assertIn("pub  ", completed.stdout)
        self.assertIn("sub  ", completed.stdout)
        self.assertIn("/astra_tools/chatter", completed.stdout)

    def testInfoReportsEndpointTypeNamesDecodedFromTheHeartbeat(self):
        """Both endpoint type names are the ones inside the IDL heartbeat (section 3.2)."""
        completed = self._node("info", self.node_name, "--json")
        self.assertEqual(completed.returncode, 0, _message(completed))
        document = json.loads(completed.stdout)
        reported = {(endpoint["topic"], endpoint["is_publisher"]): endpoint["type_name"]
                    for endpoint in document["endpoints"]}
        self.assertEqual(reported, {("/astra_tools/chatter", True): CHATTER_TYPE_NAME,
                                    ("/astra_tools/chatter", False): CHATTER_TYPE_NAME})

    def testTheHeartbeatTypeIsAnInstalledIdlDocument(self):
        """The channel is decoded through the registry, so the registry describes it.

        What the node half reads is the document idl_msgs_gen wrote for
        astra_rclcpp/idl/graph.idl: the member names below are the assertion that the
        tool took them from the installed type and not from a reader of its own.
        """
        heartbeat = os.environ.get("ASTRA_TOOLS_HEARTBEAT_REGISTRY")
        if not heartbeat:
            self.skipTest("ASTRA_TOOLS_HEARTBEAT_REGISTRY is not configured")
        from astra_rclpy import registry as astra_registry
        schema = astra_registry.Registry(directories=[heartbeat]).resolve(HEARTBEAT_TYPE_NAME)
        self.assertEqual([field["name"] for field in schema["fields"]],
                         ["name", "namespace_", "host", "pid", "stamp_ns", "endpoints",
                          "is_alive", "rmw_implementation", "domain"])
        endpoints = [field for field in schema["fields"] if field["name"] == "endpoints"][0]
        self.assertEqual(endpoints["kind"], "sequence")
        self.assertEqual(endpoints["type"], ENDPOINT_TYPE_NAME)
        self.assertEqual(schema["extensibility"], "appendable")

    def testInfoOfAnUnknownNodeFails(self):
        completed = self._node("info", "/node_absent", once=True)
        self.assertEqual(completed.returncode, 1)
        self.assertIn("no node '/node_absent'", completed.stderr)
        self.assertIn(self.node_name, completed.stderr)

    def testKillWithoutYesIsAUsageError(self):
        completed = self._node("kill", self.node_name, once=True)
        self.assertEqual(completed.returncode, 2, completed.stderr)
        self.assertIn("--yes", completed.stderr)
        self.assertIsNone(self.fixture.poll(), "the fixture must still be running")

    def testEchoOfATypeTheRegistryDoesNotDescribeFails(self):
        tool = _required("ASTRA_TOOLS_ASTRA")
        completed = _run_until(
            [tool, "topic", "echo", "/astra_tools/chatter", "--count", "1",
             "--domain-id", str(NODE_DOMAIN)], self.env,
            self._nodes, lambda failed: "--raw" in failed.stderr)
        self.assertEqual(completed.returncode, 1, _message(completed))
        self.assertIn("--raw", completed.stderr)

    def testEchoRawOfThePayloadStillWorks(self):
        tool = _required("ASTRA_TOOLS_ASTRA")
        completed = _run_until(
            [tool, "topic", "echo", "/astra_tools/chatter", "--count", "1", "--raw",
             "--domain-id", str(NODE_DOMAIN)], self.env, self._nodes)
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertIn("hex", completed.stdout)
        self.assertIn("astra::fixture::Chatter", completed.stdout)


class KillCommandCase(unittest.TestCase):
    """`astra node kill` on a fixture of its own, because the signal ends it."""

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        fixture = _required("ASTRA_TOOLS_FIXTURE")
        cls.directory = tempfile.mkdtemp(prefix="astra-tools-kill-")
        cls.env = dict(os.environ,
                       ASTRA_TYPE_REGISTRY_DIR=registry_roots(RegistryPrefix(cls.directory).install()))
        cls.node_name = "/pytools_kill_target"
        cls.fixture, ready = _start(
            [fixture, "--domain-id", str(KILL_DOMAIN), "--node-name", "pytools_kill_target"],
            cls.env)
        cls.pid = int([token for token in ready.split()
                       if token.startswith("pid=")][0].split("=")[1])

    @classmethod
    def tearDownClass(cls):
        _stop(cls.fixture)
        shutil.rmtree(cls.directory, ignore_errors=True)

    def testKillOfAnUnknownNodeFails(self):
        completed = _run([self.tool, "node", "kill", "/node_absent", "--yes",
                          "--domain-id", str(KILL_DOMAIN), "--timeout-ms", "4000"],
                         env=self.env)
        self.assertEqual(completed.returncode, 1)
        self.assertIn("no node '/node_absent'", completed.stderr)

    def testKillYesTerminatesTheNode(self):
        completed = _run_until([self.tool, "node", "kill", self.node_name, "--yes",
                                "--domain-id", str(KILL_DOMAIN), "--timeout-ms", "4000"],
                               self.env)
        self.assertEqual(completed.returncode, 0, _message(completed))
        self.assertNotIn("no node", completed.stderr)
        self.assertIn("sent SIGTERM to %s (pid %d" % (self.node_name, self.pid), completed.stdout)
        self.assertEqual(self.fixture.wait(timeout=30), 0,
                         "the fixture has to shut down cleanly on SIGTERM")


if __name__ == "__main__":
    unittest.main()