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

"""The generated message classes (docs/design/astra_rclpy.md section 5).

The shape a rosidl generated message offers -- __slots__, get_fields_and_field_types(),
__eq__, __repr__, a keyword only constructor with one default per member -- and the
identity a publisher needs. The reflection data is generated while the base class can
derive the same mapping from the schema; the first case asserts the two agree, so the
two renderings cannot drift apart without a failing test.
"""

import os
import re
import sys
import unittest

import astra_rclpy as astra
from astra_rclpy.message import Message, MessageTypeNotFound, field_type_of


def _add_messages_to_path():
    directory = os.environ.get("ASTRA_RCLPY_MESSAGES")
    if directory and directory not in sys.path:
        sys.path.insert(0, directory)


_add_messages_to_path()

try:
    import rclpy_codec
except ImportError:  # pragma: no cover - only without a build tree
    rclpy_codec = None


@unittest.skipIf(rclpy_codec is None, "the generated rclpy_codec module is not on the path")
class GeneratedClassShapeTest(unittest.TestCase):

    def test_the_class_carries_its_type_identity(self):
        self.assertEqual("astra::rclpy::test::Sample", rclpy_codec.Sample.__astra_type_name__)
        self.assertEqual("astra::rclpy::test::Sample",
                         rclpy_codec.Sample.astra_type_name())
        self.assertRegex(rclpy_codec.Sample.__astra_schema_hash__, re.compile("^[0-9a-f]{32}$"))
        self.assertIsInstance(rclpy_codec.Sample.__astra_schema__, dict)

    def test_the_slots_are_exactly_the_members(self):
        sample = rclpy_codec.Sample()
        for name in ("text", "count", "ratio", "flag", "tag", "big", "values", "devices",
                     "primary", "color", "grid", "note", "codes", "missing"):
            self.assertTrue(hasattr(sample, name), name)
        self.assertFalse(hasattr(sample, "__dict__"),
                         "a generated message declares __slots__, so a typo raises")
        with self.assertRaises(AttributeError):
            sample.counr = 1

    def test_the_generated_reflection_agrees_with_the_schema(self):
        generated = rclpy_codec.Sample().get_fields_and_field_types()
        derived = {field["name"]: field_type_of(field)
                   for field in rclpy_codec.Sample.__astra_schema__["fields"]}
        self.assertEqual(derived, generated,
                         "the literal mapping and the schema must describe one model")
        self.assertEqual("sequence<float>", generated["values"])
        self.assertEqual("float[2]", generated["grid"])
        self.assertEqual("astra/rclpy/test/Device", generated["primary"])
        self.assertEqual("double", generated["ratio"])

    def test_the_defaults_are_typed(self):
        sample = rclpy_codec.Sample()
        self.assertEqual("", sample.text)
        self.assertEqual(0, sample.count)
        self.assertEqual(0.0, sample.ratio)
        self.assertIs(False, sample.flag)
        self.assertEqual([], sample.values)
        self.assertEqual([0.0, 0.0], sample.grid)
        self.assertIsInstance(sample.primary, rclpy_codec.Device,
                              "a nested member defaults to an instance of its class")
        self.assertIsNone(sample.note, "an @optional member defaults to None")

    def test_a_fresh_default_per_message(self):
        first = rclpy_codec.Sample()
        second = rclpy_codec.Sample()
        first.values.append(1.0)
        self.assertEqual([], second.values, "two messages must not share one list")
        self.assertIsNot(first.primary, second.primary)

    def test_equality_is_structural_and_per_class(self):
        left = rclpy_codec.Sample(text="a", count=1)
        right = rclpy_codec.Sample(text="a", count=1)
        self.assertEqual(left, right)
        right.count = 2
        self.assertNotEqual(left, right)
        self.assertNotEqual(left, rclpy_codec.Device(model="a"))

    def test_repr_names_the_class_and_every_member(self):
        text = repr(rclpy_codec.Sample(text="a", count=1))
        self.assertTrue(text.startswith("Sample("), text)
        self.assertIn("text='a'", text)
        self.assertIn("count=1", text)

    def test_an_enumeration_is_a_namespace_of_int_constants(self):
        self.assertEqual(0, rclpy_codec.Color.RED)
        self.assertEqual(1, rclpy_codec.Color.GREEN)
        self.assertEqual("astra::rclpy::test::Color", rclpy_codec.Color.__astra_type_name__)
        self.assertEqual({}, rclpy_codec.Color().get_fields_and_field_types())


@unittest.skipIf(rclpy_codec is None, "the generated rclpy_codec module is not on the path")
class GeneratedValueConversionTest(unittest.TestCase):

    def build(self):
        return rclpy_codec.Sample(
            text="frame", count=3, values=[1.0, 2.0],
            devices=[rclpy_codec.Device(model="sda", cores=8, usage=0.5)],
            color=rclpy_codec.Color.BLUE, note="hello")

    def test_to_dict_is_plain_python(self):
        values = self.build().to_dict()
        self.assertEqual("frame", values["text"])
        self.assertEqual([{"model": "sda", "cores": 8, "usage": 0.5}], values["devices"])
        self.assertEqual(2, values["color"], "an enumeration is encoded as its int value")
        self.assertIsNone(values["missing"])

    def test_from_dict_restores_the_classes(self):
        values = self.build().to_dict()
        restored = rclpy_codec.Sample.from_dict(values)
        self.assertEqual(self.build(), restored)
        self.assertIsInstance(restored.devices[0], rclpy_codec.Device)

    def test_encode_and_decode_come_from_the_class(self):
        message = self.build()
        self.assertEqual(message, rclpy_codec.Sample.decode(message.encode()))
        self.assertEqual(message.encode(), astra.message.encode(message))
        self.assertEqual(message, astra.message.decode(message.encode(), rclpy_codec.Sample))

    def test_a_class_without_a_schema_is_refused(self):
        class Handmade(Message):
            pass

        with self.assertRaises(MessageTypeNotFound):
            Handmade().to_dict()


if __name__ == "__main__":
    unittest.main()
