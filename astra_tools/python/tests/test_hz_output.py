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

    #: The reference table of a 31 character topic, character for character: the topic
    #: column is the longest name plus three (34), the rate carries 3 digits, min_delta
    #: and max_delta 5, std_dev 7 and the window is an integer. Every number is rounded
    #: and then printed as short as it goes, so the longest interval of the first row keeps
    #: its fifth digit ("0.03531") while the second row's prints as "0.105" and not as
    #: "0.10500"; every row ends with the padding of the window column. The rule is as long
    #: as a row (84) and the header one character longer (85), which is what the reference
    #: paste measures: its last cell reaches one past the rule.
    SAMPLE_B = (
        "              topic                 rate   min_delta   max_delta    std_dev    window\n"
        "====================================================================================\n"
        "/track_ctrl                       30.0    0.0318      0.03531     0.0004216   90    \n"
        "/track_decision_to_compute_path   9.738   0.1013      0.105       0.0008932   90    \n")

    #: The reference table of two 26 character topics (W = 29), rows and rule only: the
    #: same columns one column narrower. It is the paste this repository already carried
    #: (a measured run of two 10 Hz topics) rather than a fresh quotation of the reference
    #: session, so it pins the shape and not the provenance. Its header is the fixed one
    #: the table carried before the column followed the names -- 79 characters against the
    #: 80 this width gets, "topic" one column further right and the five numeric cells one
    #: further left -- so comparing it byte for byte would pin the old paste instead of the
    #: rule. The header of this width is pinned by the offsets of
    #: testTheHeaderSitsOverTheColumnsOfTheRows and, byte for byte, by SAMPLE_B's.
    SAMPLE_A = (
        "===============================================================================\n"
        "/track_decision_to_planner   9.987   0.0984      0.1018      0.0010139   8     \n"
        "/track_decision_to_control   9.986   0.0993      0.1009      0.0005095   7     \n")

    def testTheReferenceTableOfTheWideTopicsIsByteForByte(self):
        """Two topics of 31 and 11 characters: every character of the reference output."""
        entries = [_Entry("/track_ctrl"), _Entry("/track_decision_to_compute_path")]
        width = topic_cli._hz_topic_width(entries)
        self.assertEqual(width, 34)
        # The window's longest interval is 0.03531 s: the column keeps all 5 digits, while
        # 0.105 (a whole value) keeps its 3 characters -- the digits are a ceiling.
        measured = [(_record("/track_ctrl", 30.0, 0.0318, 0.03531, 0.0004216, 90), None),
                    (_record("/track_decision_to_compute_path", 9.738, 0.1013, 0.105,
                             0.0008932, 90), None)]
        self.assertEqual(topic_cli._hz_table_text(entries, measured, width, separated=False),
                         self.SAMPLE_B)

    def testTheReferenceTableOfTheNarrowTopicsIsByteForByte(self):
        """Two topics of 26 characters: the same columns, W = 29, one short of the wide."""
        entries = [_Entry("/track_decision_to_planner"),
                   _Entry("/track_decision_to_control")]
        width = topic_cli._hz_topic_width(entries)
        self.assertEqual(width, 29)
        measured = [(_record("/track_decision_to_planner", 9.987, 0.0984, 0.1018,
                             0.0010139, 8), None),
                    (_record("/track_decision_to_control", 9.986, 0.0993, 0.1009,
                             0.0005095, 7), None)]
        text = topic_cli._hz_table_text(entries, measured, width, separated=False)
        self.assertEqual("\n".join(text.splitlines()[1:]) + "\n", self.SAMPLE_A)

    def testTheTopicColumnFollowsTheNamesAndHasAFloor(self):
        """W is the longest name plus three, and 26 for names shorter than the floor."""
        for name in ("/a", "/nine_chars"):
            self.assertEqual(topic_cli._hz_topic_width([_Entry(name)]),
                             topic_cli._HZ_TABLE_TOPIC_WIDTH)
        short = topic_cli._hz_topic_width([_Entry("/short"), _Entry("/longer_name")])
        self.assertEqual(short, topic_cli._HZ_TABLE_TOPIC_WIDTH)
        # One character past the floor: the gaps are what the names get, not the floor.
        name = "/" + "x" * (topic_cli._HZ_TABLE_TOPIC_WIDTH - 1)
        self.assertEqual(topic_cli._hz_topic_width([_Entry(name)]),
                         len(name) + topic_cli._HZ_TABLE_TOPIC_GAP)
        row = topic_cli._hz_row_text(_record(name, 1.0, 1.0, 1.0, 0.0, 1), len(name) + 3)
        self.assertEqual(row.index("1.0"), len(name) + topic_cli._HZ_TABLE_TOPIC_GAP)

    def testTheHeaderSitsOverTheColumnsOfTheRows(self):
        """A wider topic column shifts the numbers and the header's cells with it."""
        entries = [_Entry("/astra/adapter/vehicle_state_of_the_whole_world"),
                   _Entry("/astra/adapter/vehicle_state_of_the_whole_world_too")]
        width = topic_cli._hz_topic_width(entries)
        self.assertEqual(width, len(entries[1].name) + topic_cli._HZ_TABLE_TOPIC_GAP)
        header = topic_cli._hz_table_header(width)
        row = topic_cli._hz_row_text(_record(entries[0].name, 9.788, 0.1014, 0.1029,
                                             0.0004691, 10), width)
        # The header is one character longer than a row and than the rule under it, and
        # its cells start where the reference table puts them: "topic" 20 characters
        # before the end of the topic column, then the six cells over their columns.
        self.assertEqual(len(row), width + topic_cli._HZ_ROW_TAIL)
        self.assertEqual(len(header), len(row) + 1)
        for cell, offset in (("topic", -20), ("rate", 2), ("min_delta", 9),
                             ("max_delta", 21), ("std_dev", 34), ("window", 45)):
            self.assertEqual(header.index(cell), width + offset, cell)
        self.assertEqual(row.index("9.788"), width)
        self.assertEqual(row.index("0.1014"), width + 8)
        self.assertEqual(row.index("0.1029"), width + 20)
        self.assertEqual(row.index("0.0004691"), width + 32)
        self.assertEqual(row.rindex("10"), width + 44)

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
        self.assertEqual(lines[0], topic_cli._hz_table_header(26))
        self.assertEqual(lines[1], "=" * (26 + topic_cli._HZ_ROW_TAIL))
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

    def testTheRowPrintsTheFiveNumbersRoundedAndTrimmed(self):
        """3 digits for the rate, 5 for the intervals, 7 for the deviation, then the count."""
        row = topic_cli._measure(_measured([0.1, 0.2, 0.3]), _Options())[0]
        text = topic_cli._hz_row_text(row, 26)
        # A tenth of a second is "0.1", not "0.1000": the digits are a ceiling, and a
        # column does not claim a digit the value does not have.
        self.assertEqual(text.split(), ["/t", "5.0", "0.1", "0.3", "0.0816497", "3"])
        self.assertEqual(len(text), 26 + topic_cli._HZ_ROW_TAIL)

    def testANumberIsRoundedToItsColumnAndPrintedAsShortAsItGoes(self):
        """The digits of a column are what round it; the zeros after them are dropped."""
        self.assertEqual((topic_cli._HZ_RATE_DIGITS, topic_cli._HZ_DELTA_DIGITS,
                          topic_cli._HZ_STD_DEV_DIGITS), (3, 5, 7))
        for value, digits, expected in ((30.0, topic_cli._HZ_RATE_DIGITS, "30.0"),
                                        (9.7384, topic_cli._HZ_RATE_DIGITS, "9.738"),
                                        (0.0318, topic_cli._HZ_DELTA_DIGITS, "0.0318"),
                                        (0.105, topic_cli._HZ_DELTA_DIGITS, "0.105"),
                                        (0.0004216, topic_cli._HZ_DELTA_DIGITS, "0.00042"),
                                        (0.0004216, topic_cli._HZ_STD_DEV_DIGITS,
                                         "0.0004216"),
                                        (0.0, topic_cli._HZ_DELTA_DIGITS, "0.0")):
            self.assertEqual(topic_cli._hz_number(value, digits), expected, value)

    def testTheWindowIsTheNumberOfIntervalsTheWindowHolds(self):
        """--window caps the intervals behind the numbers; the count is those intervals."""
        self.assertEqual(topic_cli._measure(_measured([0.1] * 10), _Options())[0]["samples"],
                         10)
        capped = topic_cli._measure(_measured([0.1] * 10, window=4), _Options())[0]
        self.assertEqual(capped["samples"], 4)


if __name__ == "__main__":
    unittest.main()
