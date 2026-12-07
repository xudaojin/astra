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

"""Schema driven XCDR1 codec, in both directions (docs/08-type-model.md section 5).

It reads and writes exactly the layout astra_typesupport implements for an @final or
@appendable type: little endian, every member at its natural alignment relative to
the start of the sample, strings and sequences length prefixed by 32 bits, arrays
without a length, and an @optional member as the 12 byte parameter list entry Cyclone
DDS emits. That is the same codec the C++ TypeSupport<T> runs; the CTest
astra_rclpy.python_cross_language holds the two against one payload in both
directions (docs/design/astra_rclpy.md section 8).

Why encoding exists here, unlike in a read-only tool: a Python publisher has no
compiled message type, so these bytes are what astra_rcl_publish_serialized() sends.
The value is a plain dict (astra_rclpy.message.Message.to_dict() produces one), and
the schema comes from a callable, so the same codec is driven by a generated message
module, by the installed type registry or by a test table.

Deliberately unsupported, and reported as such instead of guessing at the bytes:
map, union, @mutable types (docs/08 section 5 covers @final and @appendable) and a
schema document that declares an encoding other than XCDR1 (XCDR2 is a different
layout, see docs/design/astra_rclpy.md section 9).
"""

import struct
from collections.abc import Mapping

__all__ = [
    "CodecError",
    "DecodeError",
    "EncodeError",
    "UnsupportedSchema",
    "Decoder",
    "Encoder",
    "decode_payload",
    "encode_payload",
    "SCALAR_FORMATS",
    "OPTIONAL_PARAMETER_HEADER",
]

#: The 4 byte short header Cyclone DDS writes for an @optional member, extended
#: form with the must-understand flag: a longer header follows.
OPTIONAL_PARAMETER_HEADER = 0x00087F01

#: Size of the short header plus the extended header (member id, byte length).
OPTIONAL_HEADER_SIZE = 12

#: kind -> (struct format, alignment). The format is the whole definition of the
#: wire shape of a scalar: little endian, fixed width.
SCALAR_FORMATS = {
    "bool": ("<?", 1),
    "int8": ("<b", 1),
    "uint8": ("<B", 1),
    "char8": ("<B", 1),
    "int16": ("<h", 2),
    "uint16": ("<H", 2),
    "int32": ("<i", 4),
    "uint32": ("<I", 4),
    "int64": ("<q", 8),
    "uint64": ("<Q", 8),
    "float32": ("<f", 4),
    "float64": ("<d", 8),
}

_STRING_KIND = "string"
_ENUM_KIND = "enum"
_STRUCT_KIND = "struct"
_SEQUENCE_KIND = "sequence"
_ARRAY_KIND = "array"

_UNSUPPORTED_KINDS = {
    "map": "map members are not supported (docs/08-type-model.md section 5)",
    "union": "union members are not supported (the generator does not emit them)",
}

#: Schema keys that would select another wire format than XCDR1. A registry written
#: by a future generator that emits XCDR2 carries one of them; reading the bytes with
#: this layout would produce plausible numbers, so it is refused instead.
_ENCODING_KEYS = ("encoding", "cdr_encoding", "xcdr_version", "cdr_version")

_XCDR1_NAMES = ("xcdr1", "xcdr-1", "cdr1", "cdr-1", "plain_cdr", "plain-cdr", "1", "1.0")


class CodecError(ValueError):
    """The bytes or the value do not belong to the type, or the schema is unusable."""


class DecodeError(CodecError):
    """The bytes are not a valid encoding of the type."""


class EncodeError(CodecError):
    """The value cannot be encoded as the type (missing member, wrong shape, range)."""


class UnsupportedSchema(CodecError):
    """The schema is valid but asks for a construct this codec refuses."""


class _Reader(object):
    """A bounds checked little endian reader whose alignment origin is its start.

    A window (an @optional payload) is a reader of its own, so its alignment is
    relative to the payload and not to the sample, exactly as Cyclone encodes it.
    """

    __slots__ = ("data", "index", "ok")

    def __init__(self, data):
        self.data = data
        self.index = 0
        self.ok = True

    def remaining(self):
        return len(self.data) - self.index

    def align(self, alignment):
        if not self.ok:
            return
        remainder = self.index % alignment
        if remainder:
            padding = alignment - remainder
            if padding > self.remaining():
                self.ok = False
                return
            self.index += padding

    def read(self, size):
        if not self.ok or self.remaining() < size:
            self.ok = False
            raise DecodeError(
                "the sample ends after %d bytes but %d more were needed" % (self.index, size))
        start = self.index
        self.index += size
        return self.data[start:start + size]

    def read_uint32(self):
        self.align(4)
        return struct.unpack("<I", self.read(4))[0]

    def window(self, size):
        """A reader over the next size bytes; the caller owns the advance."""
        return _Reader(self.read(size))


class _Writer(object):
    """A little endian writer whose alignment origin is its start.

    A window (an @optional payload) is a writer of its own, so its internal alignment
    starts at the payload, exactly as the C++ codec writes it.
    """

    __slots__ = ("data",)

    def __init__(self):
        self.data = bytearray()

    def align(self, alignment):
        remainder = len(self.data) % alignment
        if remainder:
            self.data.extend(b"\x00" * (alignment - remainder))

    def put(self, fmt, value):
        self.data.extend(struct.pack(fmt, value))

    def put_bytes(self, data):
        self.data.extend(data)


class _Codec(object):
    """The rules both directions share: what the schema may say at all."""

    def __init__(self, resolve):
        if not callable(resolve):
            raise ValueError("the codec needs a resolve(type_name) callable")
        self._resolve = resolve

    # -- schema validation ------------------------------------------------

    def _check_schema(self, schema, type_name):
        extensibility = (schema.get("extensibility") or "final").lower()
        if extensibility == "mutable":
            raise UnsupportedSchema(
                "'%s' is @mutable: that needs the EMHEADER and length prefix encoding "
                "(docs/08-type-model.md section 5), which this codec does not implement"
                % type_name)
        for key in _ENCODING_KEYS:
            if key in schema:
                declared = str(schema[key]).strip().lower()
                if declared not in _XCDR1_NAMES:
                    raise UnsupportedSchema(
                        "'%s' declares the encoding %r; this codec only implements XCDR1 "
                        "(PLAIN_CDR version 1, docs/08-type-model.md section 5)"
                        % (type_name, schema[key]))

    def _check_struct_schema(self, schema, type_name):
        self._check_schema(schema, type_name)
        if schema.get("is_enum") or "literals" in schema:
            raise UnsupportedSchema(
                "'%s' is an enumeration, not a structure: only a structure can be a sample"
                % type_name)
        fields = schema.get("fields")
        if not isinstance(fields, list):
            raise UnsupportedSchema("'%s' carries no 'fields' list" % type_name)
        return fields

    def _nested(self, field, type_name):
        reference = field.get("type")
        if not reference:
            raise UnsupportedSchema(
                "'%s': member '%s' is a composite without a 'type' reference, so its schema "
                "cannot be resolved" % (type_name, field.get("name")))
        return self._resolve(reference)


class Decoder(_Codec):
    """Decodes payload bytes into plain Python values of one type.

    resolve(type_name) returns the schema document of that type (the per type JSON of
    docs/09-type-registry.md); it is called once per nested type per sample, so a
    caller that caches (Registry.resolve does) pays once.
    """

    def decode(self, type_name, payload):
        """The value of one sample of type_name, as an insertion ordered dict."""
        schema = self._resolve(type_name)
        reader = _Reader(bytes(payload))
        value = self._decode_struct(schema, reader, type_name)
        if not reader.ok:
            raise DecodeError("'%s': the sample is truncated" % type_name)
        return value

    # -- structure --------------------------------------------------------

    def _decode_struct(self, schema, reader, type_name):
        fields = self._check_struct_schema(schema, type_name)
        value = {}
        for field in fields:
            name = field.get("name")
            if not name:
                raise UnsupportedSchema("'%s' has a member without a name" % type_name)
            value[name] = self._decode_member(field, reader, type_name)
        return value

    # -- members ----------------------------------------------------------

    def _decode_member(self, field, reader, type_name):
        if field.get("optional"):
            return self._decode_optional(field, reader, type_name)
        return self._decode_member_payload(field, reader, type_name)

    def _decode_optional(self, field, reader, type_name):
        """One parameter list entry: short header, member id, byte length, payload."""
        header = reader.read_uint32()
        if header != OPTIONAL_PARAMETER_HEADER:
            raise DecodeError(
                "'%s': member '%s' starts with 0x%08x where the extended parameter header "
                "Cyclone DDS writes (0x%08x) belongs; the schema and the bytes disagree"
                % (type_name, field.get("name"), header, OPTIONAL_PARAMETER_HEADER))
        member_id = reader.read_uint32()
        length = reader.read_uint32()
        if "id" in field and member_id != int(field["id"]):
            raise DecodeError(
                "'%s': member '%s' carries id %d where the schema says %d"
                % (type_name, field.get("name"), member_id, int(field["id"])))
        if length == 0:
            return None  # absent, encoded as a zero length parameter
        window = reader.window(length)
        value = self._decode_member_payload(field, window, type_name)
        if not window.ok:
            raise DecodeError(
                "'%s': the payload of member '%s' is truncated" % (type_name, field.get("name")))
        return value

    def _decode_member_payload(self, field, reader, type_name):
        kind = field.get("kind")
        if kind in _UNSUPPORTED_KINDS:
            raise UnsupportedSchema("'%s': member '%s': %s"
                                    % (type_name, field.get("name"), _UNSUPPORTED_KINDS[kind]))
        if kind in SCALAR_FORMATS:
            return self._read_scalar(kind, reader)
        if kind == _STRING_KIND:
            return self._read_string(reader)
        if kind == _ENUM_KIND:
            return self._read_enum(field, reader)
        if kind == _STRUCT_KIND:
            return self._decode_struct(self._nested(field, type_name), reader,
                                       field.get("type"))
        if kind == _SEQUENCE_KIND:
            return self._read_sequence(field, reader, type_name)
        if kind == _ARRAY_KIND:
            return self._read_array(field, reader, type_name)
        raise UnsupportedSchema(
            "'%s': member '%s' has kind '%s', which this codec does not know"
            % (type_name, field.get("name"), kind))

    # -- scalars and strings ----------------------------------------------

    @staticmethod
    def _read_scalar(kind, reader):
        fmt, alignment = SCALAR_FORMATS[kind]
        reader.align(alignment)
        return struct.unpack(fmt, reader.read(alignment))[0]

    @staticmethod
    def _read_string(reader):
        reader.align(4)
        length = struct.unpack("<I", reader.read(4))[0]
        if length == 0:
            raise DecodeError(
                "a string length prefix counts the terminating NUL, so it can never be 0")
        raw = reader.read(length)
        if raw[-1] != 0:
            raise DecodeError("the string is not NUL terminated (last byte 0x%02x)" % raw[-1])
        return raw[:-1].decode("utf-8", "replace")

    def _read_enum(self, field, reader):
        underlying = "int32"
        type_name = field.get("type")
        if type_name:
            schema = self._resolve(type_name)
            underlying = (schema.get("underlying") or underlying).lower()
        if underlying not in SCALAR_FORMATS:
            raise UnsupportedSchema(
                "enumeration '%s' declares the underlying type '%s', which this codec does "
                "not know" % (type_name, underlying))
        return self._read_scalar(underlying, reader)

    # -- containers -------------------------------------------------------

    def _read_sequence(self, field, reader, type_name):
        count = reader.read_uint32()
        bound = field.get("bound", -1)
        if bound is None:
            bound = -1
        if int(bound) >= 0 and count > int(bound):
            raise DecodeError(
                "'%s': member '%s' holds %d elements, more than the bound %d in the schema"
                % (type_name, field.get("name"), count, int(bound)))
        self._check_count(field, reader, count, type_name)
        return [self._read_element(field, reader, type_name) for _ in range(count)]

    def _read_array(self, field, reader, type_name):
        bound = field.get("bound")
        if bound is None or int(bound) < 0:
            raise UnsupportedSchema(
                "'%s': array member '%s' carries no bound; an array is decoded from its fixed "
                "size" % (type_name, field.get("name")))
        return [self._read_element(field, reader, type_name) for _ in range(int(bound))]

    def _read_element(self, field, reader, type_name):
        element_kind = field.get("element_kind")
        if element_kind in _UNSUPPORTED_KINDS:
            raise UnsupportedSchema("'%s': member '%s': %s"
                                    % (type_name, field.get("name"),
                                       _UNSUPPORTED_KINDS[element_kind]))
        if element_kind in SCALAR_FORMATS:
            return self._read_scalar(element_kind, reader)
        if element_kind == _STRING_KIND:
            return self._read_string(reader)
        if element_kind == _ENUM_KIND:
            return self._read_enum(field, reader)
        if element_kind == _STRUCT_KIND:
            return self._decode_struct(self._nested(field, type_name), reader,
                                       field.get("type"))
        raise UnsupportedSchema(
            "'%s': the elements of member '%s' have kind '%s', which this codec does not "
            "know" % (type_name, field.get("name"), element_kind))

    @staticmethod
    def _check_count(field, reader, count, type_name):
        """Refuse an element count the remaining bytes cannot hold."""
        element_kind = field.get("element_kind")
        minimum = SCALAR_FORMATS[element_kind][1] if element_kind in SCALAR_FORMATS else 1
        if count * minimum > reader.remaining():
            raise DecodeError(
                "'%s': member '%s' claims %d elements but only %d bytes are left"
                % (type_name, field.get("name"), count, reader.remaining()))


class Encoder(_Codec):
    """Encodes one plain Python value into the XCDR1 bytes of its type.

    The value is a mapping (a dict, or anything with a to_dict() method, which is what
    astra_rclpy.message.Message provides) keyed by member name. Every member must be
    present; an @optional member is None when absent.
    """

    def encode(self, type_name, value):
        """The bytes of one sample; value is a mapping of the type's members."""
        schema = self._resolve(type_name)
        writer = _Writer()
        self._encode_struct(schema, value, writer, type_name)
        return bytes(writer.data)

    # -- structure --------------------------------------------------------

    def _encode_struct(self, schema, value, writer, type_name):
        fields = self._check_struct_schema(schema, type_name)
        members = _as_mapping(value, type_name)
        for field in fields:
            name = field.get("name")
            if not name:
                raise UnsupportedSchema("'%s' has a member without a name" % type_name)
            if name not in members:
                raise EncodeError(
                    "'%s': the value carries no member '%s' (every member is required; an "
                    "@optional one is None when absent)" % (type_name, name))
            self._encode_member(field, members[name], writer, type_name)

    # -- members ----------------------------------------------------------

    def _encode_member(self, field, value, writer, type_name):
        if field.get("optional"):
            self._encode_optional(field, value, writer, type_name)
            return
        if value is None:
            raise EncodeError(
                "'%s': member '%s' is not @optional, so it cannot be None"
                % (type_name, field.get("name")))
        self._encode_member_payload(field, value, writer, type_name)

    def _encode_optional(self, field, value, writer, type_name):
        """One parameter list entry, absent as a zero length payload.

        The payload is written through a writer of its own, so its internal alignment
        starts at the payload, exactly as the C++ codec writes it.
        """
        payload = b""
        if value is not None:
            window = _Writer()
            self._encode_member_payload(field, value, window, type_name)
            payload = bytes(window.data)
        writer.align(4)
        writer.put("<I", OPTIONAL_PARAMETER_HEADER)
        writer.put("<I", int(field.get("id", 0)))
        writer.put("<I", len(payload))
        writer.put_bytes(payload)

    def _encode_member_payload(self, field, value, writer, type_name):
        kind = field.get("kind")
        if kind in _UNSUPPORTED_KINDS:
            raise UnsupportedSchema("'%s': member '%s': %s"
                                    % (type_name, field.get("name"), _UNSUPPORTED_KINDS[kind]))
        if kind in SCALAR_FORMATS:
            self._write_scalar(kind, value, writer, type_name, field.get("name"))
            return
        if kind == _STRING_KIND:
            self._write_string(value, writer, type_name, field.get("name"))
            return
        if kind == _ENUM_KIND:
            self._write_enum(field, value, writer, type_name)
            return
        if kind == _STRUCT_KIND:
            self._encode_struct(self._nested(field, type_name),
                                _require_mapping(value, type_name, field.get("name")), writer,
                                field.get("type"))
            return
        if kind == _SEQUENCE_KIND:
            self._write_sequence(field, value, writer, type_name)
            return
        if kind == _ARRAY_KIND:
            self._write_array(field, value, writer, type_name)
            return
        raise UnsupportedSchema(
            "'%s': member '%s' has kind '%s', which this codec does not know"
            % (type_name, field.get("name"), kind))

    # -- scalars and strings ----------------------------------------------

    @staticmethod
    def _write_scalar(kind, value, writer, type_name, member):
        fmt, alignment = SCALAR_FORMATS[kind]
        if kind == "char8" and isinstance(value, str):
            if len(value) != 1:
                raise EncodeError("'%s': member '%s': char8 takes one character, got %r"
                                  % (type_name, member, value))
            value = ord(value)
        if kind == "bool":
            value = bool(value)
        elif isinstance(value, bool):
            value = int(value)
        writer.align(alignment)
        try:
            writer.put(fmt, value)
        except (struct.error, TypeError) as failure:
            raise EncodeError("'%s': member '%s': %r is not a %s (%s)"
                              % (type_name, member, value, kind, failure))

    @staticmethod
    def _write_string(value, writer, type_name, member):
        if isinstance(value, str):
            raw = value.encode("utf-8")
        elif isinstance(value, (bytes, bytearray)):
            raw = bytes(value)
        else:
            raise EncodeError("'%s': member '%s': a string member takes str, got %r"
                              % (type_name, member, value))
        if len(raw) >= 0xFFFFFFFF:
            raise EncodeError("'%s': member '%s': a %d byte string exceeds the 32 bit CDR "
                              "length prefix" % (type_name, member, len(raw)))
        writer.align(4)
        writer.put("<I", len(raw) + 1)
        writer.put_bytes(raw)
        writer.put_bytes(b"\x00")

    def _write_enum(self, field, value, writer, type_name):
        underlying = "int32"
        reference = field.get("type")
        if reference:
            underlying = (self._resolve(reference).get("underlying") or underlying).lower()
        if underlying not in SCALAR_FORMATS:
            raise UnsupportedSchema(
                "enumeration '%s' declares the underlying type '%s', which this codec does "
                "not know" % (reference, underlying))
        try:
            number = int(value)
        except (TypeError, ValueError):
            raise EncodeError("'%s': member '%s': an enumeration member takes an int, got %r"
                              % (type_name, field.get("name"), value))
        self._write_scalar(underlying, number, writer, type_name, field.get("name"))

    # -- containers -------------------------------------------------------

    def _write_sequence(self, field, value, writer, type_name):
        elements = _require_sequence(value, type_name, field.get("name"))
        bound = field.get("bound", -1)
        if bound is None:
            bound = -1
        if int(bound) >= 0 and len(elements) > int(bound):
            raise EncodeError(
                "'%s': member '%s' holds %d elements, more than the bound %d in the schema"
                % (type_name, field.get("name"), len(elements), int(bound)))
        writer.align(4)
        writer.put("<I", len(elements))
        for element in elements:
            self._encode_element(field, element, writer, type_name)

    def _write_array(self, field, value, writer, type_name):
        bound = field.get("bound")
        if bound is None or int(bound) < 0:
            raise UnsupportedSchema(
                "'%s': array member '%s' carries no bound; an array is written from its fixed "
                "size" % (type_name, field.get("name")))
        elements = _require_sequence(value, type_name, field.get("name"))
        if len(elements) != int(bound):
            raise EncodeError(
                "'%s': array member '%s' takes exactly %d elements, got %d"
                % (type_name, field.get("name"), int(bound), len(elements)))
        for element in elements:
            self._encode_element(field, element, writer, type_name)

    def _encode_element(self, field, value, writer, type_name):
        element_kind = field.get("element_kind")
        if element_kind in _UNSUPPORTED_KINDS:
            raise UnsupportedSchema("'%s': member '%s': %s"
                                    % (type_name, field.get("name"),
                                       _UNSUPPORTED_KINDS[element_kind]))
        if element_kind in SCALAR_FORMATS:
            self._write_scalar(element_kind, value, writer, type_name, field.get("name"))
            return
        if element_kind == _STRING_KIND:
            self._write_string(value, writer, type_name, field.get("name"))
            return
        if element_kind == _ENUM_KIND:
            self._write_enum(field, value, writer, type_name)
            return
        if element_kind == _STRUCT_KIND:
            self._encode_struct(self._nested(field, type_name),
                                _require_mapping(value, type_name, field.get("name")), writer,
                                field.get("type"))
            return
        raise UnsupportedSchema(
            "'%s': the elements of member '%s' have kind '%s', which this codec does not "
            "know" % (type_name, field.get("name"), element_kind))


#: A composite value is a mapping (astra_rclpy.message.Message.to_dict() produces one)
#: or any object that offers the same method, so a caller may pass a message directly.
_MAPPING_TYPES = (Mapping,)


def _as_mapping(value, type_name):
    """The members of one composite value: a mapping, or an object with to_dict()."""
    if isinstance(value, _MAPPING_TYPES):
        return value
    to_dict = getattr(value, "to_dict", None)
    if callable(to_dict):
        return to_dict()
    raise EncodeError("'%s': a composite value takes a mapping or a message object, got %r"
                      % (type_name, type(value).__name__))


def _require_mapping(value, type_name, member):
    if isinstance(value, _MAPPING_TYPES):
        return value
    to_dict = getattr(value, "to_dict", None)
    if callable(to_dict):
        return to_dict()
    raise EncodeError("'%s': member '%s': a composite member takes a mapping or a message "
                      "object, got %r" % (type_name, member, type(value).__name__))


def _require_sequence(value, type_name, member):
    if isinstance(value, (list, tuple)):
        return value
    raise EncodeError("'%s': member '%s': a container member takes a list, got %r"
                      % (type_name, member, type(value).__name__))


def decode_payload(payload, type_name, resolve):
    """One shot decode of one sample; resolve is Registry.resolve or an equivalent."""
    return Decoder(resolve).decode(type_name, payload)


def encode_payload(value, type_name, resolve):
    """One shot encode of one value; resolve is Registry.resolve or an equivalent."""
    return Encoder(resolve).encode(type_name, value)
