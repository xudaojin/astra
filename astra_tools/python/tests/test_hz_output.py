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

"""The two output forms of `astra topic hz` (docs/design/astra_tools.md 2.1.1 and 4.1).

The shapes are a contract, not a layout: a human compares two runs by eye and a script
parses a column, so the cases below compare whole blocks -- spaces at the end of a row,
the number of "=" in the rule and the tab in front of a single topic's second line
included -- against the reference output of `rostopic hz`, and pin what the numbers mean:
arrival intervals in seconds, not the reciprocal of a period.

No domain is opened here: the renderers and the measurement of a window are pure, so the
numbers are fed to them directly and the expected text is a literal.
"""

import unittest

from astra_tools import topic_cli


class _Entry(object):
    """One topic of a block: what a renderer reads from a reader."""

    def __init__(self, name, reader=True):
        self.name = name
        self.reader = object() if reader else None


class _Options(object):
    """The two options a measurement reads."""

    def __init__(self, window=10000, interval_ms=1000):
        self.window = window
        self.interval_ms = interval_ms


def _record(topic, rate, min_interval_s, max_interval_s, std_dev_s, window):
    """One measured row: the five numbers a table row prints, and the rates beside them."""
    return {"topic": topic, "type_name": "astra::tools::test::Sample",
            "samples": window, "window": 10000, "interval_ms": 1000, "rate_hz": rate,
            "min_rate_hz": 1.0 / max_interval_s, "max_rate_hz": 1.0 / min_interval_s,
            "mean_interval_ms": 1e3 / rate, "min_interval_ms": min_interval_s * 1e3,
            "max_interval_ms": max_interval_s * 1e3, "std_dev_s": std_dev_s,
            "status": "ok"}


def _measured(intervals, window=10000):
    """The record of a window that holds @p intervals, in seconds."""
    entry = topic_cli._HzReader("/t", window, None, None)
    for interval in intervals:
        entry.arrived += 1
        entry._remember(interval)
    return entry


class HzTableCase(unittest.TestCase):
    """The table of several topics: its columns, its digits and its repeated header."""

    #: Two blocks of the same two 10 Hz topics, character for character: the topic
    #: column is 26 wide, the rate carries 3 digits, min_delta and max_delta 4, std_dev 7
    #: and the window is an integer; every row ends with the padding of the window column,
    #: and one blank line separates the blocks. The one cell that differs from the
    #: reference paste is the interval that ended in a zero: 4 fixed digits print it as
    #: 0.1030, not as 0.103.
    TWO_BLOCKS = (
        "          topic               rate   min_delta   max_delta    std_dev    window\n"
        "===============================================================================\n"
        "/track_decision_to_planner   9.788   0.1014      0.1029      0.0004691   10    \n"
        "/track_decision_to_control   9.789   0.1013      0.1032      0.0005854   10    \n"
        "\n"
        "          topic               rate   min_delta   max_delta    std_dev    window\n"
        "===============================================================================\n"
        "/track_decision_to_planner   9.784   0.1014      0.1030      0.0004529   20    \n"
        "/track_decision_to_control   9.784   0.1013      0.1032      0.0005361   20    \n")

    def testTwoTopicsPrintTheReferenceTable(self):
        """Two topics, two blocks: every character of the reference output."""
        entries = [_Entry("/track_decision_to_planner"),
                   _Entry("/track_decision_to_control")]
        width = topic_cli._hz_topic_width(entries)
        first = [(_record("/track_decision_to_planner", 9.788, 0.1014, 0.1029,
                          0.0004691, 10), None),
                 (_record("/track_decision_to_control", 9.789, 0.1013, 0.1032,
                          0.0005854, 10), None)]
        second = [(_record("/track_decision_to_planner", 9.784, 0.1014, 0.1030,
                           0.0004529, 20), None),
                  (_record("/track_decision_to_control", 9.784, 0.1013, 0.1032,
                           0.0005361, 20), None)]
        text = topic_cli._hz_table_text(entries, first, width, separated=False)
        text += topic_cli._hz_table_text(entries, second, width, separated=True)
        self.assertEqual(text, self.TWO_BLOCKS)

    def testTheHeaderSitsOverTheColumnsOfTheRows(self):
        """A wider topic column shifts the numbers and the header's numeric cells with it."""
        entries = [_Entry("/astra/adapter/vehicle_state_of_the_whole_world"),
                   _Entry("/astra/adapter/vehicle_state_of_the_whole_world_too")]
        width = topic_cli._hz_topic_width(entries)
        self.assertEqual(width, max(len(entry.name) for entry in entries))
        self.assertGreater(width, topic_cli._HZ_TABLE_TOPIC_WIDTH)
        header = topic_cli._hz_table_header(width)
        row = topic_cli._hz_row_text(_record(entries[0].name, 9.788, 0.1014, 0.1029,
                                             0.0004691, 10), width)
        # The rule under the header covers the row exactly, and every numeric cell of the
        # header ends (rate) or starts (the three columns after it) where its column does:
        # the rate column is 3 behind the topic column's end, then three spaces, then the
        # 12 wide interval columns.
        self.assertEqual(len(header), len(row))
        self.assertEqual(header.index("rate") + len("rate"),
                         row.index("9.788") + len("9.788"))
        for cell, column in (("min_delta", width + 11), ("max_delta", width + 23),
                             ("window", width + 47)):
            self.assertEqual(header.index(cell), column)
        self.assertEqual(row.index("0.1014"), width + 11)
        self.assertEqual(row.index("0.1029"), width + 23)
        self.assertEqual(row.rindex("10"), width + 47)

    def testAQuietRowKeepsItsNumbersAndSaysSoAfterThem(self):
        """A topic that went quiet keeps its statistics; the marker goes after them."""
        entry = _measured([0.1, 0.2, 0.3])
        entry.reader = object()
        measured = topic_cli._measure(entry, _Options())[0]
        quiet = topic_cli._measure(entry, _Options())[0]
        self.assertEqual(quiet["status"], "no_new_message")
        self.assertEqual(quiet["samples"], measured["samples"])
        self.assertEqual(quiet["min_interval_ms"], measured["min_interval_ms"])
        text = topic_cli._hz_table_text([_Entry("/t")], [(quiet, None)], 26,
                                        separated=False)
        lines = text.splitlines()
        self.assertEqual(lines[0], topic_cli._HZ_TABLE_HEADER)
        self.assertEqual(lines[1], "=" * len(topic_cli._HZ_TABLE_HEADER))
        # The columns do not move for a row that has nothing new: the numbers are the
        # ones the window already held and the marker follows the padded window column.
        self.assertEqual(lines[2],
                         topic_cli._hz_row_text(measured, 26) + "  no new message")

    def testARowWithoutAReaderNamesTheTopicItWaitsFor(self):
        """Nothing readable on the name: the row says so and keeps its place in the table."""
        empty = [topic_cli._HzReader("/no/such/topic", 10000, None, None)]
        row = topic_cli._measure(empty[0], _Options())[0]
        text = topic_cli._hz_table_text([_Entry("/no/such/topic", reader=False)],
                                        [(row, None)], 26, separated=False)
        self.assertTrue(text.splitlines()[2].endswith(
            "  no new message (waiting for /no/such/topic to appear)"), text)
        self.assertTrue(text.splitlines()[2].startswith("/no/such/topic"), text)


class HzSingleTopicCase(unittest.TestCase):
    """The single topic form: the banner once, then the two lines of each measurement."""

    #: One topic, two blocks, character for character: the banner is printed once for the
    #: run, the rate carries 3 digits, the intervals 3 with a unit ("0.101s") and the
    #: deviation 5 with one, and the window is an integer.
    TWO_BLOCKS = (
        "subscribed to [/track_decision_to_planner]\n"
        "average rate: 9.784\n"
        "\tmin: 0.101s max: 0.104s std dev: 0.00078s window: 10\n"
        "average rate: 9.775\n"
        "\tmin: 0.101s max: 0.104s std dev: 0.00071s window: 19\n")

    def testOneTopicPrintsTheReferenceBlocks(self):
        """One topic, two blocks: every character of the reference output."""
        entry = _Entry("/track_decision_to_planner")
        text = topic_cli._HZ_SUBSCRIBED % entry.name + "\n"
        for rate, std_dev, window in ((9.784, 0.00078, 10), (9.775, 0.00071, 19)):
            text += topic_cli._hz_single_text(entry, (
                _record(entry.name, rate, 0.101, 0.104, std_dev, window), None))
        self.assertEqual(text, self.TWO_BLOCKS)

    def testABlockWithoutASampleIsOneLine(self):
        """No new sample prints the reason alone; the numbers of the last block stand."""
        entry = _measured([])
        entry.reader = object()
        measure = topic_cli._measure(entry, _Options())
        self.assertEqual(topic_cli._hz_single_text(entry, measure), "no new message\n")
        waiting = _measured([])
        measure = topic_cli._measure(waiting, _Options())
        self.assertEqual(topic_cli._hz_single_text(waiting, measure),
                         "no new message (waiting for /t to appear)\n")

    def testANoteFollowsTheNumbersOnItsOwnLine(self):
        """The gap of a resume, and the warming up marker, are lines under the numbers."""
        resumed = _measured([0.1, 0.2])
        resumed.reader = object()
        resumed.restarted_after = 4.0
        text = topic_cli._hz_single_text(resumed, topic_cli._measure(resumed, _Options()))
        self.assertTrue(text.endswith("\n\tstream resumed after 4.0 s\n"), text)
        warming = _measured([0.5])
        warming.reader = object()
        warming.warming = True
        measure = topic_cli._measure(warming, _Options())
        self.assertEqual(measure[0]["status"], "warming_up")
        text = topic_cli._hz_single_text(warming, measure)
        self.assertTrue(text.endswith("\n\twarming up\n"), text)
        self.assertIn("average rate: 2.000\n", text)


class HzMeasurementCase(unittest.TestCase):
    """What the numbers of a block are: arrival intervals in seconds, not rates."""

    def testTheBlockReportsIntervalsNotRates(self):
        """The table prints the intervals themselves; the rates ride along in the record."""
        row = topic_cli._measure(_measured([0.1, 0.2, 0.3]), _Options())[0]
        self.assertEqual(row["samples"], 3)
        self.assertAlmostEqual(row["rate_hz"], 5.0)
        self.assertAlmostEqual(row["min_interval_ms"], 100.0)
        self.assertAlmostEqual(row["max_interval_ms"], 300.0)
        self.assertAlmostEqual(row["mean_interval_ms"], 200.0)
        # ... and the rates are the reciprocals of those intervals, not the printed ones.
        self.assertAlmostEqual(row["min_rate_hz"], 1.0 / 0.3)
        self.assertAlmostEqual(row["max_rate_hz"], 10.0)
        # The deviation is around the mean interval: the population's, divided by n.
        self.assertAlmostEqual(row["std_dev_s"], 0.08164965809277261)

    def testTheRowPrintsTheFiveNumbersWithTheirDigits(self):
        """3 digits for the rate, 4 for the intervals, 7 for the deviation, then the count."""
        row = topic_cli._measure(_measured([0.1, 0.2, 0.3]), _Options())[0]
        text = topic_cli._hz_row_text(row, 26)
        self.assertEqual(text.split(),
                         ["/t", "5.000", "0.1000", "0.3000", "0.0816497", "3"])
        self.assertEqual(len(text), 26 + 53)

    def testTheWindowIsTheNumberOfIntervalsTheWindowHolds(self):
        """--window caps the intervals behind the numbers; the count is those intervals."""
        self.assertEqual(topic_cli._measure(_measured([0.1] * 10), _Options())[0]["samples"],
                         10)
        capped = topic_cli._measure(_measured([0.1] * 10, window=4), _Options())[0]
        self.assertEqual(capped["samples"], 4)


if __name__ == "__main__":
    unittest.main()
