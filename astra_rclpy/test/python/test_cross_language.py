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

"""The anti drift case: one value, two codecs, both directions
(docs/design/astra_rclpy.md section 8, docs/08-type-model.md section 5).

  1. C++ -> Python: astra::typesupport::TypeSupport<T>::Serialize writes payload.bin and
     the values it holds into cxx.json; the Python codec has to decode those bytes into
     the same fields.
  2. Python -> C++: the Python codec writes the same value; the C++ codec deserializes
     it and writes what it read back.

On top of that the two implementations must produce the *same bytes* for the same
value, which is asserted directly: a layout difference that both sides happen to
round-trip would still show up there.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

FIXTURE = os.environ.get("ASTRA_RCLPY_CODEC_FIXTURE")


def _add_messages_to_path():
    directory = os.environ.get("ASTRA_RCLPY_MESSAGES")
    if directory and directory not in sys.path:
        sys.path.insert(0, directory)


_add_messages_to_path()

try:
    import rclpy_codec
except ImportError:  # pragma: no cover - only without a build tree
    rclpy_codec = None


def _close_enough(left, right, path=""):
    """Compare two decoded values; floats through a float32 tolerant tolerance."""
    if isinstance(left, dict) and isinstance(right, dict):
        if set(left) != set(right):
            return "%s: members differ: %s vs %s" % (path or "<root>", sorted(left),
                                                     sorted(right))
        for name in sorted(left):
            problem = _close_enough(left[name], right[name], "%s/%s" % (path, name))
            if problem:
                return problem
        return None
    if isinstance(left, list) and isinstance(right, list):
        if len(left) != len(right):
            return "%s: %d elements vs %d" % (path or "<root>", len(left), len(right))
        for index, (one, other) in enumerate(zip(left, right)):
            problem = _close_enough(one, other, "%s[%d]" % (path, index))
            if problem:
                return problem
        return None
    if isinstance(left, float) or isinstance(right, float):
        if left is None or right is None:
            return None if left == right else "%s: %r vs %r" % (path, left, right)
        if abs(float(left) - float(right)) > 1e-6:
            return "%s: %r vs %r" % (path, left, right)
        return None
    if left != right:
        return "%s: %r vs %r" % (path, left, right)
    return None


@unittest.skipIf(rclpy_codec is None, "the generated rclpy_codec module is not on the path")
@unittest.skipIf(not FIXTURE or not os.path.isfile(FIXTURE),
                 "ASTRA_RCLPY_CODEC_FIXTURE is not a built fixture")
class CrossLanguageCodecTest(unittest.TestCase):

    def setUp(self):
        self.directory = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.directory, True)

    def run_fixture(self, *arguments):
        completed = subprocess.run([FIXTURE] + list(arguments), capture_output=True, text=True,
                                   timeout=120)
        self.assertEqual(0, completed.returncode,
                         "the C++ fixture failed: %s%s" % (completed.stdout, completed.stderr))
        return completed

    def read_json(self, name):
        with open(os.path.join(self.directory, name), "r", encoding="utf-8") as handle:
            return json.load(handle)

    def read_bytes(self, name):
        with open(os.path.join(self.directory, name), "rb") as handle:
            return handle.read()

    def build_sample(self):
        """The value the C++ fixture builds, expressed with the generated classes."""
        module = rclpy_codec
        return module.Sample(
            text="frame-7", count=42, ratio=0.5, flag=True, tag=200, big=1234567890123,
            values=[1.5, -2.25, 3.75],
            devices=[module.Device(model="sda", cores=8, usage=0.75),
                     module.Device(model="nvme0n1", cores=4, usage=0.5)],
            primary=module.Device(model="cpu", cores=16, usage=0.125),
            color=module.Color.GREEN, grid=[0.5, 1.25], note="unit-test", codes=[7, 8, 9])

    def test_cpp_bytes_decode_into_the_same_fields(self):
        self.run_fixture("--mode", "emit", "--out", self.directory)
        payload = self.read_bytes("payload.bin")
        expected = self.read_json("cxx.json")
        self.assertEqual("astra::rclpy::test::Sample", expected["type_name"])

        decoded = rclpy_codec.Sample.decode(payload)
        problem = _close_enough(expected["message"], decoded.to_dict())
        self.assertIsNone(problem, "the Python codec read different values: %s" % problem)

    def test_python_bytes_decode_into_the_same_fields(self):
        sample = self.build_sample()
        path = os.path.join(self.directory, "python.bin")
        with open(path, "wb") as handle:
            handle.write(sample.encode())
        self.run_fixture("--mode", "decode", "--in", path, "--out", self.directory)

        reported = self.read_json("cxx.json")
        problem = _close_enough(reported["message"], sample.to_dict())
        self.assertIsNone(problem, "the C++ codec read different values: %s" % problem)

    def test_both_implementations_produce_the_same_bytes(self):
        self.run_fixture("--mode", "emit", "--out", self.directory)
        cpp_payload = self.read_bytes("payload.bin")
        python_payload = self.build_sample().encode()
        self.assertEqual(len(cpp_payload), len(python_payload),
                         "the two codecs wrote a different number of bytes")
        self.assertEqual(cpp_payload, python_payload,
                         "the two codecs disagree about the bytes of one value")


if __name__ == "__main__":
    unittest.main()
