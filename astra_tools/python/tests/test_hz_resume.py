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

"""`astra topic hz` across an interruption of the stream (docs/design/astra_tools.md 2.1.1).

The case the tool got wrong: a topic that publishes, goes silent and comes back. The
window holds arrival intervals, so the interval that spans the silence is not a period
-- it is the length of the outage -- and a window with a handful of one second intervals
averages it into a rate of 0.1~0.6 Hz for as long as the window needs to flush it.

Three runs of one publisher prove the reset changes the answer: 1 Hz with the reset (the
default, adaptive threshold), 1 Hz with --gap-reset-ms 0 (the same interruption, kept in
the window), and 1 Hz in the human readable table, where the row that resumes the stream
names the gap. A 20 Hz publisher proves the threshold is not over-sensitive: a 200 ms
stall is one slow interval, not an outage.

Every case is a real process on a real domain: the publisher is the fixture process of
the CLI cases, which keeps its writer through the silence, so the reader stays matched to
one endpoint and the gap really is one arrival interval.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

from daemon_support import stop_daemons, stop_stray_fixtures
from test_cli_integration import (SCHEMA_HASH, TESTS_DIRECTORY, TYPE_NAME, RegistryPrefix,
                                  _hz_blocks, _hz_json_objects, _required, _run, _start,
                                  _stop, registry_roots)

#: This file's domain (the domain table at the end of docs/design/astra_tools.md).
INTERRUPTION_DOMAIN = 141

#: The interrupted stream: one sample a second, five seconds of it, then a silence, then
#: the same rate again. Four seconds of silence is more than the adaptive threshold of a
#: 1 Hz stream (3 x max(1 s, its 1 s period)) and still short enough to keep the case quick.
STREAM_RATE_HZ = 1
PUBLISH_SECONDS = 5
SILENCE_SECONDS = 4

#: The rows of one scenario, and how much of each second they cover.
ROWS = 26
ROW_MS = 500

#: The rate of a healthy 1 Hz topic, and the rate the gap leaves when nothing resets the
#: window: what the two runs of the same interruption have to disagree about.
GOOD_LOW_HZ, GOOD_HIGH_HZ = 0.9, 1.1
SPOILED_HIGH_HZ = 0.8


def setUpModule():
    """Clear this file's domain of the fixtures of an earlier, interrupted run."""
    stop_stray_fixtures((INTERRUPTION_DOMAIN,))


def tearDownModule():
    """Stop the daemons of this domain: a test run leaves no resident process."""
    tool = os.environ.get("ASTRA_TOOLS_ASTRA")
    if not tool or not os.path.exists(tool):
        return
    stop_daemons(tool, dict(os.environ), (INTERRUPTION_DOMAIN,))


class HzInterruptionCase(unittest.TestCase):
    """hz on a stream that stops and starts again, with and without the reset."""

    @classmethod
    def setUpClass(cls):
        cls.tool = _required("ASTRA_TOOLS_ASTRA")
        codec = _required("ASTRA_TOOLS_CODEC_FIXTURE")
        cls.directory = tempfile.mkdtemp(prefix="astra-tools-hz-resume-")
        completed = _run([codec, "--emit", cls.directory])
        if completed.returncode != 0:
            raise unittest.SkipTest("the codec fixture failed: %s" % completed.stderr)
        cls.payload = os.path.join(cls.directory, "payload.bin")
        cls.env = dict(os.environ,
                       ASTRA_TYPE_REGISTRY_DIR=registry_roots(
                           RegistryPrefix(cls.directory).install()))
        #: One run answers several cases (an interruption costs ten seconds): the key is
        #: the topic plus its command line, so a case re-reads the run it already has.
        cls.runs = {}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.directory, ignore_errors=True)

    def _scenario(self, topic, arguments, rate_hz=STREAM_RATE_HZ,
                  pause_after=PUBLISH_SECONDS, pause_for=SILENCE_SECONDS):
        """The stdout of one hz run over a stream that is interrupted, cached.

        hz starts first and the publisher joins a second later, so the rows hold the
        healthy stream, the quiet rows of the silence and the rows of the epoch the
        resume starts. @a pause_after of None runs a publisher that never stops.
        """
        key = (topic, tuple(arguments), rate_hz, pause_after, pause_for)
        if key in self.runs:
            return self.runs[key]
        command = [self.tool, "topic", "hz", topic] + list(arguments)
        command += ["--domain-id", str(INTERRUPTION_DOMAIN)]
        process = subprocess.Popen(command, env=self.env, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True)
        publisher = None
        stdout, stderr = "", ""
        try:
            time.sleep(1.0)
            publisher_command = [
                sys.executable, os.path.join(TESTS_DIRECTORY, "publish_fixture.py"),
                "--topic", topic, "--type-name", TYPE_NAME, "--schema-hash", SCHEMA_HASH,
                "--payload", self.payload, "--domain-id", str(INTERRUPTION_DOMAIN),
                "--rate-hz", str(rate_hz)]
            if pause_after is not None:
                publisher_command += ["--pause-after", str(pause_after),
                                      "--pause-for", str(pause_for)]
            publisher, _ = _start(publisher_command, self.env)
            stdout, stderr = process.communicate(timeout=180)
        finally:
            if publisher is not None:
                _stop(publisher)
                for stream in (publisher.stdout, publisher.stderr):
                    stream.close()
            _stop(process)
        self.assertEqual(process.returncode, 0, stderr)
        self.runs[key] = stdout
        return stdout

    def testAnInterruptionStartsANewEpoch(self):
        """The default threshold drops the gap and the rows after it read the real rate."""
        topic = "/astra_tools/interrupted"
        stdout = self._scenario(topic, ["--count", str(ROWS), "--interval-ms", str(ROW_MS),
                                        "--window", "50", "--json"])
        entries = _hz_json_objects(stdout)
        self.assertEqual(len(entries), ROWS, stdout)
        # hz keeps printing through the silence (the user's requirement): the window keeps
        # its numbers and the row says why they did not move.
        quiet = [entry for entry in entries if entry["status"] == "no_new_message"]
        self.assertGreaterEqual(len(quiet), 2, stdout)
        self.assertGreater(quiet[-1]["samples"], 0, stdout)
        restarted = [entry for entry in entries if entry["status"] == "restarted"]
        self.assertEqual(len(restarted), 1, stdout)
        index = entries.index(restarted[0])
        # A healthy 1 Hz stream never restarts itself: the epoch the resume starts is the
        # only one, and one second is both its period and the floor of the threshold.
        for entry in entries[:index]:
            if entry["samples"] > 0:
                self.assertGreaterEqual(entry["rate_hz"], GOOD_LOW_HZ, stdout)
                self.assertLessEqual(entry["rate_hz"], GOOD_HIGH_HZ, stdout)
        # The row that reports the gap keeps the numbers of the epoch that ended instead of
        # falling back to 0.00, and the epoch after it measures the resumed stream at once.
        self.assertGreater(restarted[0]["samples"], 0, stdout)
        measured = [entry for entry in entries[index:] if entry["samples"] > 0]
        self.assertTrue(measured, stdout)
        for entry in measured:
            self.assertGreaterEqual(entry["rate_hz"], GOOD_LOW_HZ, stdout)
            self.assertLessEqual(entry["rate_hz"], GOOD_HIGH_HZ, stdout)
        statuses = [entry["status"] for entry in entries[index:]]
        self.assertIn("warming_up", statuses, stdout)

    def testTheSameInterruptionSpoilsTheRateWithoutTheReset(self):
        """--gap-reset-ms 0 keeps the gap in the window: the rate is visibly wrong."""
        topic = "/astra_tools/interrupted-off"
        arguments = ["--count", str(ROWS), "--interval-ms", str(ROW_MS), "--window", "50",
                     "--json"]
        stdout = self._scenario(topic, arguments + ["--gap-reset-ms", "0"])
        entries = _hz_json_objects(stdout)
        self.assertEqual(len(entries), ROWS, stdout)
        self.assertEqual([entry for entry in entries
                          if entry["status"] in ("restarted", "warming_up")], [], stdout)
        # The gap is one interval among a handful: exactly the thirty second pause of the
        # bug report, scaled down. It is the interval that makes the rate wrong.
        spoiled = [entry for entry in entries
                   if entry["samples"] > 0 and entry["rate_hz"] < SPOILED_HIGH_HZ]
        self.assertTrue(spoiled, "the gap left no visible trace in %s" % stdout)
        # The other half of the comparison: the same interruption, the default threshold.
        default = _hz_json_objects(self._scenario("/astra_tools/interrupted", arguments))
        reset = [entry for entry in default if entry["status"] == "restarted"]
        self.assertEqual(len(reset), 1, default)
        self.assertGreaterEqual(reset[0]["rate_hz"], GOOD_LOW_HZ,
                                "with the reset: %s" % stdout)
        self.assertGreater(reset[0]["rate_hz"] - spoiled[0]["rate_hz"], 0.2,
                           "reset %s Hz against %s Hz without it"
                           % (reset[0]["rate_hz"], spoiled[0]["rate_hz"]))

    def testTheResumedBlockNamesTheGap(self):
        """The block says "stream resumed after N s" under the numbers it reports."""
        topic = "/astra_tools/interrupted-text"
        stdout = self._scenario(topic, ["--count", str(ROWS), "--interval-ms", str(ROW_MS),
                                        "--window", "50"])
        blocks = _hz_blocks(stdout)
        self.assertEqual(len(blocks), ROWS, stdout)
        resumed = [block for block in blocks
                   if any("stream resumed after" in note for note in block["notes"])]
        self.assertEqual(len(resumed), 1, stdout)
        self.assertRegex(resumed[0]["notes"][0], r"stream resumed after \d+\.\d s$")
        # The quiet blocks are the reason this reset exists at all: a monitor that printed
        # nothing while the stream was silent would not need one, this one prints a block
        # every interval and would show the gap as a rate for as long as it stays.
        self.assertGreaterEqual(len([block for block in blocks if block["rate"] is None]),
                                2, stdout)
        # A window that holds a single interval is a measurement, not a zero.
        warming = [block for block in blocks if "warming up" in block["notes"]]
        self.assertEqual(len(warming), 1, stdout)
        self.assertGreaterEqual(warming[0]["rate"], GOOD_LOW_HZ, stdout)
        self.assertLessEqual(warming[0]["rate"], GOOD_HIGH_HZ, stdout)
        self.assertGreater(warming[0]["window"], 0, stdout)

    def testAnExplicitThresholdOverridesTheAdaptiveOne(self):
        """--gap-reset-ms decides alone: 2 s of silence is an outage at 1500, not at 3000."""
        arguments = ["--count", "22", "--interval-ms", "400", "--window", "50", "--json"]
        publisher = {"rate_hz": 2, "pause_after": 4.0, "pause_for": 2.0}
        # The adaptive threshold of a 2 Hz topic is 3 x max(1 s, 0.5 s) = 3 s, and the
        # silence is shorter than that: the gap is one slow interval, not an epoch.
        adaptive = _hz_json_objects(self._scenario("/astra_tools/threshold-adaptive",
                                                   arguments, **publisher))
        self.assertEqual([entry for entry in adaptive
                          if entry["status"] in ("restarted", "warming_up")], [], adaptive)
        # The same interruption against an explicit 1500 ms threshold is one.
        explicit = _hz_json_objects(self._scenario("/astra_tools/threshold-1500",
                                                   arguments + ["--gap-reset-ms", "1500"],
                                                   **publisher))
        restarted = [entry for entry in explicit if entry["status"] == "restarted"]
        self.assertEqual(len(restarted), 1, explicit)
        index = explicit.index(restarted[0])
        measured = [entry for entry in explicit[index:] if entry["samples"] > 0]
        self.assertTrue(measured, explicit)
        for entry in measured:
            self.assertGreaterEqual(entry["rate_hz"], 1.7, explicit)
            self.assertLessEqual(entry["rate_hz"], 2.3, explicit)

    def testAHighRateTopicIgnoresABriefStall(self):
        """A 200 ms stall is one slow interval, not an interruption (20 Hz stays 19~21)."""
        topic = "/astra_tools/stall"
        stdout = self._scenario(topic, ["--count", "25", "--interval-ms", "400", "--json"],
                                rate_hz=20, pause_after=6.0, pause_for=0.2)
        entries = _hz_json_objects(stdout)
        self.assertEqual([entry for entry in entries
                          if entry["status"] in ("restarted", "warming_up")], [], stdout)
        measured = [entry for entry in entries if entry["samples"] > 0]
        self.assertTrue(measured, stdout)
        for entry in measured:
            self.assertGreaterEqual(entry["rate_hz"], 19.0, stdout)
            self.assertLessEqual(entry["rate_hz"], 21.0, stdout)

    def testASmallWindowStillMeasuresAHighRate(self):
        """A healthy 20 Hz topic with --window 50 still measures 19~21 Hz."""
        topic = "/astra_tools/fast"
        stdout = self._scenario(topic, ["--count", "3", "--interval-ms", "500",
                                        "--window", "50", "--json"],
                                rate_hz=20, pause_after=None)
        entries = _hz_json_objects(stdout)
        measured = [entry for entry in entries if entry["samples"] > 0]
        self.assertTrue(measured, stdout)
        for entry in measured:
            self.assertGreaterEqual(entry["rate_hz"], 19.0, stdout)
            self.assertLessEqual(entry["rate_hz"], 21.0, stdout)
            self.assertLessEqual(entry["samples"], 50, stdout)


if __name__ == "__main__":
    unittest.main()
