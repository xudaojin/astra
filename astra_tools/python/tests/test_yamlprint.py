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

"""Unit tests of the YAML rendering (docs/09-type-registry.md section 5)."""

import unittest

from astra_tools import yamlprint


class YamlCase(unittest.TestCase):
    def testNestedMappingAndSequence(self):
        text = yamlprint.dump({"model": "orin", "cores": 8,
                               "usage": {"now": 0.5, "peak": 1.0},
                               "disks": [{"device": "sda", "size": 100},
                                         {"device": "sdb", "size": 200}]})
        self.assertEqual(text,
                         "model: orin\n"
                         "cores: 8\n"
                         "usage:\n"
                         "  now: 0.5\n"
                         "  peak: 1.0\n"
                         "disks:\n"
                         "- device: sda\n"
                         "  size: 100\n"
                         "- device: sdb\n"
                         "  size: 200\n")

    def testScalarsKeepTheirYamlSpelling(self):
        text = yamlprint.dump({"flag": True, "other": False, "missing": None,
                               "count": -3, "ratio": 1.5})
        self.assertEqual(text,
                         "flag: true\nother: false\nmissing: null\ncount: -3\nratio: 1.5\n")

    def testAStringThatWouldBeReadAsSomethingElseIsQuoted(self):
        text = yamlprint.dump({"a": "true", "b": "12", "c": "a: b", "d": "", "e": "plain text"})
        self.assertEqual(text,
                         'a: "true"\nb: "12"\nc: "a: b"\nd: ""\ne: plain text\n')

    def testEmptyContainersStayOnOneLine(self):
        self.assertEqual(yamlprint.dump({"codes": [], "nested": {}}),
                         "codes: []\nnested: {}\n")

    def testASequenceOfScalarsUnderItsKey(self):
        self.assertEqual(yamlprint.dump({"values": [1.5, -2.25]}),
                         "values:\n- 1.5\n- -2.25\n")

    def testABareSequenceIsADocumentToo(self):
        self.assertEqual(yamlprint.dump([1, 2]), "- 1\n- 2\n")


if __name__ == "__main__":
    unittest.main()
