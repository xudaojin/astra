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

"""YAML rendering of a decoded message (docs/09-type-registry.md section 5).

ros2 topic echo prints YAML, and so does this tool: a nested structure is
indented by two spaces per level, a sequence is a line per element starting with
"- " under its key, and an absent optional member is null. The writer is small on
purpose -- a decoder that already knows every type does not need a general YAML
library, and the tools must not depend on one.

It imports no other module of this package.
"""

import math

__all__ = ["dump", "dump_scalar"]

#: A plain (unquoted) scalar: what YAML reads back as the same string.
_PLAIN_SAFE = set(
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./ ")

#: Words YAML 1.1/1.2 reads as something other than a string.
_RESERVED = {
    "null", "~", "true", "false", "yes", "no", "on", "off", "y", "n",
    ".inf", "-.inf", ".nan", "nan", "inf",
}

_ESCAPES = {
    "\\": "\\\\",
    '"': '\\"',
    "\n": "\\n",
    "\r": "\\r",
    "\t": "\\t",
}


def _quote(text):
    """A double quoted YAML scalar with the escapes YAML needs."""
    pieces = ['"']
    for character in text:
        if character in _ESCAPES:
            pieces.append(_ESCAPES[character])
        elif ord(character) < 0x20:
            pieces.append("\\x%02x" % ord(character))
        else:
            pieces.append(character)
    pieces.append('"')
    return "".join(pieces)


def _looks_like_number(text):
    candidate = text.lstrip("+-")
    if not candidate:
        return False
    return candidate[0].isdigit() or candidate[0] == "."


def _needs_quotes(text):
    if not text:
        return True
    if text != text.strip():
        return True
    if text.lower() in _RESERVED or _looks_like_number(text):
        return True
    if text[0] in "-?:,[]{}#&*!|>'\"%@`":
        return True
    if ": " in text or " #" in text or text.endswith(":"):
        return True
    return any(character not in _PLAIN_SAFE for character in text)


def dump_scalar(value):
    """The YAML spelling of one scalar (None, bool, int, float or str)."""
    if value is None:
        return "null"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, int):
        return str(value)
    if isinstance(value, float):
        if math.isnan(value):
            return ".nan"
        if math.isinf(value):
            return ".inf" if value > 0 else "-.inf"
        return repr(value)
    text = str(value)
    return _quote(text) if _needs_quotes(text) else text


def _dump_mapping(mapping, indent):
    pad = " " * indent
    lines = []
    for key, value in mapping.items():
        name = dump_scalar(key)
        if isinstance(value, dict):
            lines.append("%s%s:\n" % (pad, name) if value else "%s%s: {}\n" % (pad, name))
            if value:
                lines.append(_dump_mapping(value, indent + 2))
        elif isinstance(value, (list, tuple)):
            if not value:
                lines.append("%s%s: []\n" % (pad, name))
            else:
                lines.append("%s%s:\n" % (pad, name))
                lines.append(_dump_sequence(value, indent))
        else:
            lines.append("%s%s: %s\n" % (pad, name, dump_scalar(value)))
    return "".join(lines)


def _dump_sequence(values, indent):
    pad = " " * indent
    lines = []
    for item in values:
        if isinstance(item, dict):
            if not item:
                lines.append("%s- {}\n" % pad)
                continue
            body = _dump_mapping(item, indent + 2)
            head, rest = body.split("\n", 1)
            lines.append("%s- %s\n" % (pad, head[indent + 2:]))
            lines.append(rest)
        elif isinstance(item, (list, tuple)):
            if not item:
                lines.append("%s- []\n" % pad)
            else:
                lines.append("%s-\n" % pad)
                lines.append(_dump_sequence(item, indent + 2))
        else:
            lines.append("%s- %s\n" % (pad, dump_scalar(item)))
    return "".join(lines)


def dump(value, indent=0):
    """The YAML document of one decoded value (a mapping, a sequence or a scalar)."""
    if isinstance(value, dict):
        body = _dump_mapping(value, indent)
    elif isinstance(value, (list, tuple)):
        body = _dump_sequence(value, indent)
    else:
        body = " " * indent + dump_scalar(value) + "\n"
    return body
