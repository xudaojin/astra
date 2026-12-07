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

"""The base class of every generated message (docs/design/astra_rclpy.md section 5).

astra_idl_gen writes one subclass per IDL type; this module is what those subclasses
share, and it is deliberately the only implementation of it:

* the type identity (__astra_type_name__ and __astra_schema_hash__) and the schema
  document (__astra_schema__) the generated module carries;
* the conversion between a message and the plain dict the codec reads and writes
  (codec.encode()/decode()), including the nested types, which are resolved through
  the generated module's __astra_classes__ and then, for a type the module does not
  carry, through the installed type registry;
* the reflection a rosidl generated message offers (get_fields_and_field_types()),
  plus readable __repr__ and structural __eq__.

Nested types resolve inside one module tree: a generated module maps every type name
of its run to its class and to its schema document, so a message never needs a file
on disk to encode or decode. Only a reference that leaves the module (a hand written
subclass, or a type from another .idl) reaches for share/astra/types.
"""

import sys

from . import codec as _codec

__all__ = [
    "Message",
    "MessageTypeNotFound",
    "field_type_of",
    "schema_of",
    "class_of",
    "encode",
    "decode",
]


class MessageTypeNotFound(LookupError):
    """The schema or the class of a referenced type is not reachable from here."""


#: The kind -> IDL type name table get_fields_and_field_types() reports, in the
#: spelling rosidl uses (docs/design/astra_rclpy.md section 5).
_SCALAR_TYPE_NAMES = {
    "bool": "boolean",
    "char8": "char",
    "int8": "int8",
    "uint8": "uint8",
    "int16": "int16",
    "uint16": "uint16",
    "int32": "int32",
    "uint32": "uint32",
    "int64": "int64",
    "uint64": "uint64",
    "float32": "float",
    "float64": "double",
    "string": "string",
}


def _reference_name(type_name):
    """'a::b::msg::C' -> 'a/b/msg/C', the shape rosidl prints a message type in."""
    return type_name.replace("::", "/")


def _element_type_name(field):
    element_kind = field.get("element_kind")
    if element_kind in _SCALAR_TYPE_NAMES:
        return _SCALAR_TYPE_NAMES[element_kind]
    return _reference_name(field.get("type", ""))


def field_type_of(field):
    """The IDL type string of one schema member, as rosidl prints it.

    An @optional member reports the type of its payload: presence is Python None, and
    rosidl's mapping has no syntax for it (docs/design/astra_rclpy.md section 5).
    """
    kind = field.get("kind")
    if kind == "sequence":
        return "sequence<%s>" % _element_type_name(field)
    if kind == "array":
        return "%s[%d]" % (_element_type_name(field), int(field.get("bound", 0)))
    if kind in _SCALAR_TYPE_NAMES:
        return _SCALAR_TYPE_NAMES[kind]
    return _reference_name(field.get("type", ""))


def _module_tables(cls):
    """The (types, classes) tables the generated module of cls carries."""
    module = sys.modules.get(cls.__module__)
    if module is None:
        return {}, {}
    return (getattr(module, "__astra_types__", {}) or {},
            getattr(module, "__astra_classes__", {}) or {})


def _registry_schema(type_name):
    """The schema of type_name from the installed registry, or None.

    A last resort, used only when the generated module does not carry the type (a
    reference that leaves this .idl). A registry that is not installed at all is not
    an error here: the caller decides what to say.
    """
    try:
        from .registry import Registry, RegistryNotFound
    except ImportError:  # pragma: no cover - the module is part of this package
        return None
    try:
        return Registry().resolve(type_name)
    except RegistryNotFound:
        return None


def schema_of(cls, type_name):
    """The schema document of type_name, seen from cls (its own module first)."""
    types, _ = _module_tables(cls)
    if type_name in types:
        return types[type_name]
    if type_name == getattr(cls, "__astra_type_name__", None):
        schema = getattr(cls, "__astra_schema__", None)
        if isinstance(schema, dict):
            return schema
    schema = _registry_schema(type_name)
    if schema is not None:
        return schema
    raise MessageTypeNotFound(
        "the schema of '%s' is not reachable from %s.%s: generate the message classes of "
        "that type in the same module, or install the message package that ships it "
        "(share/astra/types, docs/09-type-registry.md)"
        % (type_name, cls.__module__, cls.__qualname__))


def class_of(cls, type_name):
    """The generated class of type_name, seen from cls."""
    _, classes = _module_tables(cls)
    if type_name in classes:
        return classes[type_name]
    raise MessageTypeNotFound(
        "the message class of '%s' is not in module %s: a nested member decodes into the "
        "class of its own module, so generate that type together with %s "
        "(docs/design/astra_rclpy.md section 5)"
        % (type_name, cls.__module__, cls.__qualname__))


class Message(object):
    """The base of every generated message type.

    A subclass carries __astra_type_name__, __astra_schema_hash__ and __astra_schema__,
    and one attribute per IDL member. The methods here are the whole behaviour.

    __slots__ is empty on purpose: the generated subclasses declare their own slots, so
    a message has exactly the members of its IDL type and a typo raises instead of
    silently creating a field.
    """

    __slots__ = ()

    #: Fully qualified IDL name, also the DDS type name (docs/08-type-model.md section 4).
    __astra_type_name__ = ""
    #: First 32 hex characters of SHA-256 over the type registry document of the type.
    __astra_schema_hash__ = ""
    #: The type registry document of the type, as a dict (docs/09-type-registry.md §3).
    __astra_schema__ = None

    # -- reflection -------------------------------------------------------

    def get_fields_and_field_types(self):
        """The field -> IDL type mapping a rosidl generated message exposes.

        Generated classes override this with a literal dict; the implementation here
        derives the same answer from __astra_schema__, so a hand written subclass has
        it as well. An instance method, like the rosidl generated one.
        """
        return {field["name"]: field_type_of(field) for field in type(self)._astra_fields()}

    @classmethod
    def _astra_fields(cls):
        schema = cls.__astra_schema__
        if not isinstance(schema, dict):
            raise MessageTypeNotFound(
                "%s carries no __astra_schema__: it is not a generated message class"
                % cls.__name__)
        return schema.get("fields") or []

    @classmethod
    def astra_schema(cls):
        """The schema document of this type (the same dict the codec reads)."""
        schema = cls.__astra_schema__
        if not isinstance(schema, dict):
            raise MessageTypeNotFound(
                "%s carries no __astra_schema__: it is not a generated message class"
                % cls.__name__)
        return schema

    @classmethod
    def astra_type_name(cls):
        """The fully qualified IDL name of this type."""
        name = cls.__astra_type_name__
        if not name:
            raise MessageTypeNotFound("%s carries no __astra_type_name__" % cls.__name__)
        return name

    # -- construction -----------------------------------------------------

    def __init__(self, **fields):
        """Set the members the caller named; a hand written subclass may override it.

        The generated subclasses replace this with a keyword only signature that has one
        default per member, so this path only runs for a class without its own __init__.
        """
        known = {field["name"] for field in self._astra_fields()}
        unknown = set(fields) - known
        if unknown:
            raise TypeError("%s has no member(s) %s" % (type(self).__name__,
                                                        ", ".join(sorted(unknown))))
        for name, value in fields.items():
            setattr(self, name, value)

    # -- value conversion -------------------------------------------------

    def to_dict(self):
        """The members of this message as a plain dict the codec accepts."""
        return {name: _plain(getattr(self, name)) for name in _member_names(self)}

    @classmethod
    def from_dict(cls, values):
        """A message of this class from a dict (as the codec produces one)."""
        if not isinstance(values, dict):
            raise TypeError("%s.from_dict() takes a dict, got %r"
                            % (cls.__name__, type(values).__name__))
        arguments = {}
        for field in cls._astra_fields():
            name = field["name"]
            if name in values:
                arguments[name] = _from_plain(cls, field, values[name])
        return cls(**arguments)

    # -- bytes ------------------------------------------------------------

    def encode(self):
        """The XCDR1 bytes of this message (what publish_serialized() sends)."""
        type_name = self.astra_type_name()
        return _codec.encode_payload(self.to_dict(), type_name, _resolver_for(type(self)))

    @classmethod
    def decode(cls, payload):
        """A message of this class from its XCDR1 bytes."""
        type_name = cls.astra_type_name()
        return cls.from_dict(_codec.decode_payload(payload, type_name, _resolver_for(cls)))

    # -- comparison and printing ------------------------------------------

    def __eq__(self, other):
        if type(self) is not type(other):
            return NotImplemented
        return all(getattr(self, name) == getattr(other, name) for name in _member_names(self))

    def __repr__(self):
        members = ", ".join("%s=%r" % (name, getattr(self, name)) for name in _member_names(self))
        return "%s(%s)" % (type(self).__name__, members)


def _member_names(cls_or_message):
    """The member names of one type, in declaration order."""
    if isinstance(cls_or_message, type):
        return [field["name"] for field in cls_or_message._astra_fields()]
    return [field["name"] for field in type(cls_or_message)._astra_fields()]


def _plain(value):
    """A member value as the codec wants it: nested messages become dicts."""
    if isinstance(value, Message):
        return value.to_dict()
    if isinstance(value, (list, tuple)):
        return [_plain(element) for element in value]
    to_dict = getattr(value, "to_dict", None)
    if callable(to_dict) and not isinstance(value, (str, bytes)):
        return to_dict()
    return value


def _from_plain(cls, field, value):
    """One decoded member value in its Python shape (nested messages, enum ints)."""
    if value is None:
        return None
    kind = field.get("kind")
    if kind == "struct":
        return class_of(cls, field.get("type")).from_dict(value)
    if kind in ("sequence", "array"):
        if not isinstance(value, (list, tuple)):
            raise TypeError("'%s': member '%s' should decode into a list, got %r"
                            % (cls.astra_type_name(), field.get("name"),
                               type(value).__name__))
        return [_element_from_plain(cls, field, element) for element in value]
    if kind == "enum":
        return int(value)
    return value


def _element_from_plain(cls, field, value):
    if value is None:
        return None
    element_kind = field.get("element_kind")
    if element_kind == "struct":
        return class_of(cls, field.get("type")).from_dict(value)
    if element_kind == "enum":
        return int(value)
    return value


def _resolver_for(cls):
    """A resolve(type_name) callable closed over the module tree of cls."""
    def resolve(type_name):
        return schema_of(cls, type_name)
    return resolve


def encode(message):
    """The bytes of one message object; a shortcut for message.encode()."""
    if not isinstance(message, Message):
        raise TypeError("encode() takes an astra_rclpy Message, got %r"
                        % type(message).__name__)
    return message.encode()


def decode(payload, message_class):
    """A message of message_class from its bytes; a shortcut for message_class.decode()."""
    return message_class.decode(payload)
