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

"""The anti drift case: the Python codec against the C++ TypeSupport (docs/09 section 6).

One payload, two real implementations: the C++ fixture serializes an IDL
generated type with astra::typesupport::TypeSupport<T>::Serialize, deserializes
those bytes again with TypeSupport<T>::Deserialize and writes both the bytes and
the values it got back. This test decodes the same bytes with astra_rclpy's codec
and the type registry instead of the generated type -- the decoder every tool on
this tree uses -- and compares value by value, so a codec change that the C++
side does not make (or the other way round) fails here.
"""

import json
import os
import subprocess
import tempfile
import unittest

from astra_rclpy import codec
from astra_rclpy import registry

FIXTURE = os.environ.get("ASTRA_TOOLS_CODEC_FIXTURE")
REGISTRY_ROOT = os.environ.get("ASTRA_TOOLS_TEST_REGISTRY")

#: A float32 member is compared against the double the C++ side printed for it.
TOLERANCE = 1e-6


class CodecConsistencyCase(unittest.TestCase):
    def setUp(self):
        if not FIXTURE or not os.path.isfile(FIXTURE):
            self.skipTest("ASTRA_TOOLS_CODEC_FIXTURE is not set")
        if not REGISTRY_ROOT or not os.path.isdir(REGISTRY_ROOT):
            self.skipTest("ASTRA_TOOLS_TEST_REGISTRY is not set")

    def testThePythonDecoderMatchesTheCppTypeSupport(self):
        with tempfile.TemporaryDirectory(prefix="astra-codec-") as directory:
            completed = subprocess.run([FIXTURE, "--emit", directory], capture_output=True,
                                       text=True, timeout=120)
            self.assertEqual(
                completed.returncode, 0,
                "the C++ fixture failed: %s%s" % (completed.stdout, completed.stderr))
            with open(os.path.join(directory, "payload.bin"), "rb") as handle:
                payload = handle.read()
            with open(os.path.join(directory, "expected.json"), "r", encoding="utf-8") as handle:
                expected = json.load(handle)

        self.assertGreater(len(payload), 0)
        schemas = registry.Registry([REGISTRY_ROOT])
        decoded = codec.decode_payload(payload, expected["type_name"], schemas.resolve)
        self.assertEqual(list(decoded), list(expected["message"]),
                         "the two decoders disagree about the member order")
        self._assert_same(decoded, expected["message"], expected["type_name"])

    def _assert_same(self, decoded, expected, path):
        if isinstance(expected, dict):
            self.assertIsInstance(decoded, dict, path)
            self.assertEqual(sorted(decoded), sorted(expected), path)
            for key in expected:
                self._assert_same(decoded[key], expected[key], "%s.%s" % (path, key))
            return
        if isinstance(expected, list):
            self.assertIsInstance(decoded, list, path)
            self.assertEqual(len(decoded), len(expected), path)
            for index, item in enumerate(expected):
                self._assert_same(decoded[index], item, "%s.%d" % (path, index))
            return
        if isinstance(expected, bool) or expected is None:
            self.assertEqual(decoded, expected, path)
            return
        if isinstance(expected, (int, float)):
            self.assertAlmostEqual(decoded, expected, delta=TOLERANCE + abs(expected) * TOLERANCE,
                                   msg="%s: python %r, c++ %r" % (path, decoded, expected))
            return
        self.assertEqual(decoded, expected, path)


if __name__ == "__main__":
    unittest.main()
