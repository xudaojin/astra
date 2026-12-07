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

"""The XCDR1 codec of astra_rclpy (docs/design/astra_rclpy.md section 8).

Covers the three things a codec can get wrong: the round trip of its own bytes, the
layout of a payload written by someone else (fixed byte arrays, checked field by
field) and the constructs it refuses -- which must be refused loudly, never guessed at.
The cross language half (the same bytes read by the C++ codec) is
test_cross_language.py.
"""

import os
import struct
import sys
import unittest

import astra_rclpy as astra
from astra_rclpy import codec


def _add_messages_to_path():
    """The generated message modules of the build tree, when ctest provides them."""
    directory = os.environ.get("ASTRA_RCLPY_MESSAGES")
    if directory and directory not in sys.path:
        sys.path.insert(0, directory)


_add_messages_to_path()


def _resolver(*schemas):
    table = {schema["type_name"]: schema for schema in schemas}
    return table.__getitem__


SMALL = {
    "schema_version": 1,
    "type_name": "test::Small",
    "idl_file": "small.idl",
    "extensibility": "final",
    "fields": [
        {"name": "count", "id": 0, "kind": "int32"},
        {"name": "name", "id": 1, "kind": "string"},
    ],
}

PADDED = {
    "schema_version": 1,
    "type_name": "test::Padded",
    "idl_file": "padded.idl",
    "extensibility": "appendable",
    "fields": [
        {"name": "flag", "id": 0, "kind": "bool"},
        {"name": "big", "id": 1, "kind": "int64"},
    ],
}

OPTIONAL_ONLY = {
    "schema_version": 1,
    "type_name": "test::Optional",
    "idl_file": "optional.idl",
    "extensibility": "final",
    "fields": [
        {"name": "note", "id": 3, "kind": "string", "optional": True},
    ],
}


class FixedBytesTest(unittest.TestCase):
    """A payload whose bytes are known by hand: the layout is the contract."""

    def test_scalar_and_string_layout_is_little_endian_and_length_prefixed(self):
        payload = struct.pack("<i", 7) + struct.pack("<I", 3) + b"ab\x00"
        resolve = _resolver(SMALL)
        self.assertEqual(payload,
                         codec.encode_payload({"count": 7, "name": "ab"}, "test::Small", resolve))
        self.assertEqual({"count": 7, "name": "ab"},
                         codec.decode_payload(payload, "test::Small", resolve))

    def test_a_member_is_padded_to_its_natural_alignment(self):
        payload = b"\x01" + b"\x00" * 7 + struct.pack("<q", -5)
        resolve = _resolver(PADDED)
        self.assertEqual(16, len(payload))
        self.assertEqual(payload,
                         codec.encode_payload({"flag": True, "big": -5}, "test::Padded", resolve))
        self.assertEqual({"flag": True, "big": -5},
                         codec.decode_payload(payload, "test::Padded", resolve))

    def test_an_absent_optional_member_is_a_zero_length_parameter(self):
        resolve = _resolver(OPTIONAL_ONLY)
        payload = codec.encode_payload({"note": None}, "test::Optional", resolve)
        self.assertEqual(struct.pack("<III", 0x00087F01, 3, 0), payload)
        self.assertEqual({"note": None}, codec.decode_payload(payload, "test::Optional", resolve))

    def test_a_present_optional_member_carries_its_id_and_length(self):
        resolve = _resolver(OPTIONAL_ONLY)
        payload = codec.encode_payload({"note": "ok"}, "test::Optional", resolve)
        self.assertEqual(struct.pack("<III", 0x00087F01, 3, 7) + struct.pack("<I", 3) + b"ok\x00",
                         payload)
        self.assertEqual({"note": "ok"}, codec.decode_payload(payload, "test::Optional", resolve))


class GeneratedTypeRoundTripTest(unittest.TestCase):
    """The generated Sample class: every construct the codec covers, both directions."""

    @classmethod
    def setUpClass(cls):
        try:
            import rclpy_codec
        except ImportError as failure:  # pragma: no cover - only without a build tree
            raise unittest.SkipTest("the generated rclpy_codec module is not on the path: %s"
                                    % failure)
        cls.module = rclpy_codec

    def build_sample(self):
        module = self.module
        return module.Sample(
            text="frame-7", count=42, ratio=0.5, flag=True, tag=200, big=1234567890123,
            values=[1.5, -2.25, 3.75],
            devices=[module.Device(model="sda", cores=8, usage=0.75),
                     module.Device(model="nvme0n1", cores=4, usage=0.5)],
            primary=module.Device(model="cpu", cores=16, usage=0.125),
            color=module.Color.GREEN, grid=[0.5, 1.25], note="unit-test", codes=[7, 8, 9])

    def test_every_construct_survives_a_round_trip(self):
        sample = self.build_sample()
        decoded = self.module.Sample.decode(sample.encode())
        self.assertEqual(sample, decoded)
        self.assertEqual(1234567890123, decoded.big)
        self.assertEqual("unit-test", decoded.note)
        self.assertEqual([7, 8, 9], decoded.codes)
        self.assertIsNone(decoded.missing, "an absent @optional member decodes to None")
        self.assertIsInstance(decoded.primary, self.module.Device,
                              "a nested member decodes into the generated class")

    def test_a_default_message_round_trips_and_stays_default(self):
        sample = self.module.Sample()
        decoded = self.module.Sample.decode(sample.encode())
        self.assertEqual(sample, decoded)
        self.assertEqual([], decoded.values)
        self.assertEqual([0.0, 0.0], decoded.grid, "an array member keeps its fixed size")

    def test_the_bytes_are_the_declaration_order_of_the_idl(self):
        module = self.module
        sample = module.Sample(text="a", count=1)
        payload = sample.encode()
        # The first member is the string 'a': length prefix 2, then 'a' and the NUL.
        self.assertEqual(struct.pack("<I", 2) + b"a\x00", payload[0:6])
        # The second member is an int32, aligned to 4: two padding bytes, then 1.
        self.assertEqual(b"\x00\x00" + struct.pack("<i", 1), payload[6:12])


class UnsupportedConstructTest(unittest.TestCase):
    """Everything the codec does not implement has to fail with a reason."""

    def assert_unsupported(self, schema, message_part):
        resolve = _resolver(schema)
        for call in ("encode", "decode"):
            with self.subTest(call=call):
                with self.assertRaises(codec.UnsupportedSchema) as raised:
                    if call == "encode":
                        codec.encode_payload({"value": 0}, schema["type_name"], resolve)
                    else:
                        codec.decode_payload(b"", schema["type_name"], resolve)
                self.assertIn(message_part, str(raised.exception))

    def test_a_map_member_is_refused(self):
        schema = {"schema_version": 1, "type_name": "test::Map", "extensibility": "final",
                  "fields": [{"name": "value", "id": 0, "kind": "map",
                              "element_kind": "int32", "bound": -1}]}
        self.assert_unsupported(schema, "map members are not supported")

    def test_a_union_member_is_refused(self):
        schema = {"schema_version": 1, "type_name": "test::Union", "extensibility": "final",
                  "fields": [{"name": "value", "id": 0, "kind": "union"}]}
        self.assert_unsupported(schema, "union members are not supported")

    def test_a_mutable_type_is_refused(self):
        schema = {"schema_version": 1, "type_name": "test::Mutable",
                  "extensibility": "mutable",
                  "fields": [{"name": "value", "id": 0, "kind": "int32"}]}
        self.assert_unsupported(schema, "@mutable")

    def test_a_non_xcdr1_document_is_refused(self):
        schema = {"schema_version": 1, "type_name": "test::Xcdr2",
                  "extensibility": "final", "encoding": "xcdr2",
                  "fields": [{"name": "value", "id": 0, "kind": "int32"}]}
        self.assert_unsupported(schema, "XCDR1")

    def test_an_unknown_kind_is_refused(self):
        schema = {"schema_version": 1, "type_name": "test::Unknown",
                  "extensibility": "final",
                  "fields": [{"name": "value", "id": 0, "kind": "quaternion"}]}
        self.assert_unsupported(schema, "which this codec does not know")


class EncodeErrorTest(unittest.TestCase):

    def setUp(self):
        self.resolve = _resolver(SMALL, PADDED, OPTIONAL_ONLY)

    def test_a_missing_member_is_reported(self):
        with self.assertRaises(codec.EncodeError) as raised:
            codec.encode_payload({"count": 1}, "test::Small", self.resolve)
        self.assertIn("'name'", str(raised.exception))

    def test_a_none_member_that_is_not_optional_is_reported(self):
        with self.assertRaises(codec.EncodeError) as raised:
            codec.encode_payload({"count": 1, "name": None}, "test::Small", self.resolve)
        self.assertIn("@optional", str(raised.exception))

    def test_an_out_of_range_scalar_is_reported(self):
        with self.assertRaises(codec.EncodeError) as raised:
            codec.encode_payload({"count": 1 << 40, "name": "x"}, "test::Small", self.resolve)
        self.assertIn("int32", str(raised.exception))

    def test_a_wrong_container_shape_is_reported(self):
        with self.assertRaises(codec.EncodeError) as raised:
            codec.encode_payload({"count": 1, "name": 5}, "test::Small", self.resolve)
        self.assertIn("string", str(raised.exception))


class DecodeErrorTest(unittest.TestCase):

    def test_a_truncated_sample_is_reported(self):
        resolve = _resolver(SMALL)
        with self.assertRaises(codec.DecodeError):
            codec.decode_payload(struct.pack("<i", 7), "test::Small", resolve)

    def test_a_string_without_its_nul_is_reported(self):
        resolve = _resolver(SMALL)
        payload = struct.pack("<i", 7) + struct.pack("<I", 3) + b"abc"
        with self.assertRaises(codec.DecodeError) as raised:
            codec.decode_payload(payload, "test::Small", resolve)
        self.assertIn("NUL", str(raised.exception))

    def test_a_wrong_optional_header_is_reported(self):
        resolve = _resolver(OPTIONAL_ONLY)
        payload = struct.pack("<III", 0x00000001, 3, 0)
        with self.assertRaises(codec.DecodeError) as raised:
            codec.decode_payload(payload, "test::Optional", resolve)
        self.assertIn("0x00087f01", str(raised.exception))


if __name__ == "__main__":
    unittest.main()
