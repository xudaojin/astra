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

"""The astra_rcl C ABI as a Python module (docs/design/astra_rcl.md section 3).

This file is the binding layer and nothing else: it mirrors the exported C structs
and functions of libastra_rcl.so one to one, adds the handle owning wrappers a
caller wants (Context, Node, Publisher, Subscription, WaitSet, Timer) and performs
the error check in exactly one place (_check). It is what astra_rclpy.node,
astra_rclpy.executor and the tooling build on; nobody above it inspects a return
code.

Three rules the C ABI imposes and this module keeps:

* every fallible call returns an astra_rcl_ret_t and, on failure, leaves the
  calling thread's error state set; _check reads it and raises RclError;
* the handles are opaque (one void*), are created by *_init and are released by
  *_fini; the classes here own that pairing, and a context refuses to shut down
  while one of its nodes is still alive;
* a payload crosses the ABI as bytes: publishing goes through
  astra_rcl_publish_serialized() and receiving through astra_rcl_take_serialized(),
  so the type support vtable this module installs carries no codec (the hooks are
  required to be non-null, they are never called).

The library is located by ASTRA_RCL_LIBRARY (a full path), then by walking up from
this file to a lib/libastra_rcl.so of the install prefix, then by the loader. The
load happens on first use, not at import: astra_rclpy.codec, .registry and
.message work in a process that has no middleware library at all (a pure consumer
of an installed type registry, for instance).
"""

import ctypes
import os

__all__ = [
    "RclError",
    "RclLibraryNotFound",
    "RET_OK",
    "RET_ERROR",
    "RET_INVALID_ARGUMENT",
    "RET_INVALID_STATE",
    "RET_NOT_INITIALIZED",
    "RET_ALREADY_INITIALIZED",
    "RET_TIMEOUT",
    "RET_MESSAGE_TYPE_MISMATCH",
    "RET_QOS_INCOMPATIBLE",
    "RET_SERIALIZE_FAILED",
    "RET_DESERIALIZE_FAILED",
    "RET_BAD_ALLOC",
    "RET_NOT_FOUND",
    "RET_ALREADY_EXISTS",
    "RET_UNSUPPORTED",
    "Qos",
    "Topic",
    "Endpoint",
    "Sample",
    "Context",
    "Node",
    "Publisher",
    "Subscription",
    "WaitSet",
    "Timer",
    "format_stamp",
    "initialize_backend_directory",
    "suppress_graph_discovery",
    "library_path",
]

# ---------------------------------------------------------------- return codes

RET_OK = 0
RET_ERROR = 1
RET_INVALID_ARGUMENT = 2
RET_INVALID_STATE = 3
RET_NOT_INITIALIZED = 4
RET_ALREADY_INITIALIZED = 5
RET_TIMEOUT = 6
RET_MESSAGE_TYPE_MISMATCH = 7
RET_QOS_INCOMPATIBLE = 8
RET_SERIALIZE_FAILED = 9
RET_DESERIALIZE_FAILED = 10
RET_BAD_ALLOC = 11
RET_NOT_FOUND = 12
RET_ALREADY_EXISTS = 13
RET_UNSUPPORTED = 14

# QoS enumerators (astra/rcl/types.hpp).
HISTORY_KEEP_LAST = 0
HISTORY_KEEP_ALL = 1
RELIABILITY_RELIABLE = 0
RELIABILITY_BEST_EFFORT = 1
DURABILITY_VOLATILE = 0
DURABILITY_TRANSIENT_LOCAL = 1
LIVELINESS_AUTOMATIC = 0
LIVELINESS_MANUAL_BY_TOPIC = 1

#: Environment variable that names the backend .so directory (astra/rcl/context.hpp).
BACKEND_LIBRARY_DIR_ENV = "ASTRA_RMW_LIBRARY_DIR"

#: The stable backend name rcl loads when none is named explicitly.
DEFAULT_BACKEND_NAME = "fastrtps"


class RclLibraryNotFound(RuntimeError):
    """libastra_rcl.so is not where this module looked."""


class RclError(RuntimeError):
    """A call of the C ABI returned a non-OK code.

    code is the astra_rcl_ret_t value, operation names the call and message is
    the error state the call left behind (the library prefixes it with
    "astra_rcl:").
    """

    def __init__(self, code, operation, message):
        self.code = code
        self.operation = operation
        self.message = message or ""
        detail = self.message if self.message else "no error state was set"
        super().__init__("%s failed (astra_rcl_ret_t %d): %s" % (operation, code, detail))


# ------------------------------------------------------------------- structures

_AllocateFn = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t)
_DeallocateFn = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p)
_ReallocateFn = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t)
_ZeroAllocateFn = ctypes.CFUNCTYPE(
    ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t
)


class Allocator(ctypes.Structure):
    """Mirror of astra_rcl_allocator_t (astra/rcl/types.hpp)."""

    _fields_ = [
        ("state", ctypes.c_void_p),
        ("allocate", _AllocateFn),
        ("deallocate", _DeallocateFn),
        ("reallocate", _ReallocateFn),
        ("zero_allocate", _ZeroAllocateFn),
    ]


class SerializedMessage(ctypes.Structure):
    """Mirror of astra_rcl_serialized_message_t."""

    _fields_ = [
        ("buffer", ctypes.POINTER(ctypes.c_uint8)),
        ("size", ctypes.c_size_t),
        ("capacity", ctypes.c_size_t),
        ("allocator", Allocator),
    ]


#: bool (*)(const void*, astra_rcl_serialized_message_t*, const astra_rcl_allocator_t*)
SerializeFn = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.c_void_p,
                               ctypes.POINTER(SerializedMessage), ctypes.POINTER(Allocator))

#: bool (*)(const astra_rcl_serialized_message_t*, void*)
DeserializeFn = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.POINTER(SerializedMessage),
                                 ctypes.c_void_p)

#: void* (*)(void)
CreateMessageFn = ctypes.CFUNCTYPE(ctypes.c_void_p)

#: void (*)(void*)
DestroyMessageFn = ctypes.CFUNCTYPE(None, ctypes.c_void_p)


class MessageTypeSupport(ctypes.Structure):
    """Mirror of astra_rcl_message_type_support_t (astra/rcl/type_support.hpp)."""

    _fields_ = [
        ("type_name", ctypes.c_char_p),
        ("schema_hash", ctypes.c_char_p),
        ("serialize", SerializeFn),
        ("deserialize", DeserializeFn),
        ("create_message", CreateMessageFn),
        ("destroy_message", DestroyMessageFn),
        ("impl", ctypes.c_void_p),
    ]


class InitOptions(ctypes.Structure):
    """Mirror of astra_rcl_init_options_t (astra/rcl/context.hpp)."""

    _fields_ = [
        ("backend_name", ctypes.c_char_p),
        ("backend_library_path", ctypes.c_char_p),
        ("domain_id", ctypes.c_uint32),
    ]


class QosStruct(ctypes.Structure):
    """Mirror of astra_rcl_qos_t (astra/rcl/types.hpp)."""

    _fields_ = [
        ("history", ctypes.c_int),
        ("reliability", ctypes.c_int),
        ("durability", ctypes.c_int),
        ("depth", ctypes.c_uint32),
        ("deadline_ns", ctypes.c_int64),
        ("lifespan_ns", ctypes.c_int64),
        ("liveliness", ctypes.c_int),
        ("liveliness_lease_ns", ctypes.c_int64),
    ]


class _ContextHandle(ctypes.Structure):
    _fields_ = [("impl", ctypes.c_void_p)]


class _NodeHandle(ctypes.Structure):
    _fields_ = [("impl", ctypes.c_void_p)]


class _PublisherHandle(ctypes.Structure):
    _fields_ = [("impl", ctypes.c_void_p)]


class _SubscriptionHandle(ctypes.Structure):
    _fields_ = [("impl", ctypes.c_void_p)]


class _WaitSetHandle(ctypes.Structure):
    _fields_ = [("impl", ctypes.c_void_p)]


class _TimerHandle(ctypes.Structure):
    _fields_ = [("impl", ctypes.c_void_p)]


class StringArray(ctypes.Structure):
    """Mirror of astra_rcl_string_array_t (astra/rcl/graph.hpp)."""

    _fields_ = [
        ("data", ctypes.POINTER(ctypes.c_char_p)),
        ("size", ctypes.c_size_t),
        ("capacity", ctypes.c_size_t),
        ("allocator", Allocator),
    ]


class TopicNamesAndTypes(ctypes.Structure):
    """Mirror of astra_rcl_topic_names_and_types_t."""

    _fields_ = [
        ("names", StringArray),
        ("type_names", StringArray),
        ("schema_hashes", StringArray),
    ]


class EndpointInfo(ctypes.Structure):
    """Mirror of astra_rcl_endpoint_info_t."""

    _fields_ = [
        ("guid", ctypes.c_char_p),
        ("is_publisher", ctypes.c_bool),
        ("type_name", ctypes.c_char_p),
        ("schema_hash", ctypes.c_char_p),
    ]


class EndpointInfoArray(ctypes.Structure):
    """Mirror of astra_rcl_endpoint_info_array_t."""

    _fields_ = [
        ("data", ctypes.POINTER(EndpointInfo)),
        ("size", ctypes.c_size_t),
        ("allocator", Allocator),
    ]


class SampleStruct(ctypes.Structure):
    """Mirror of astra_rcl_sample_t (astra/rcl/sample.hpp)."""

    _fields_ = [
        ("type_name", ctypes.c_char_p),
        ("schema_hash", ctypes.c_char_p),
        ("sequence_number", ctypes.c_int64),
        ("stamp_sec", ctypes.c_int64),
        ("stamp_nanosec", ctypes.c_uint32),
        ("payload", SerializedMessage),
    ]


#: void (*)(void*) - the astra_rcl_timer_callback_t of astra/rcl/timer.hpp.
TimerCallbackFn = ctypes.CFUNCTYPE(None, ctypes.c_void_p)


# --------------------------------------------------------------- library lookup

def _library_candidates():
    explicit = os.environ.get("ASTRA_RCL_LIBRARY")
    if explicit:
        yield explicit
    prefix = os.environ.get("ASTRA_PREFIX")
    if prefix:
        for name in ("lib", "lib64"):
            yield os.path.join(prefix, name, "libastra_rcl.so")
    here = os.path.dirname(os.path.abspath(__file__))
    for _ in range(8):
        for name in ("lib", "lib64"):
            yield os.path.join(here, name, "libastra_rcl.so")
        parent = os.path.dirname(here)
        if parent == here:
            break
        here = parent
    # Last resort: whatever the dynamic loader finds (LD_LIBRARY_PATH, ldconfig).
    yield "libastra_rcl.so"


def _load_library():
    """Load libastra_rcl.so; return (cdll, the path it was loaded from)."""
    tried = []
    for candidate in _library_candidates():
        tried.append(candidate)
        try:
            return ctypes.CDLL(candidate), candidate
        except OSError:
            continue
    raise RclLibraryNotFound(
        "cannot load libastra_rcl.so; set ASTRA_RCL_LIBRARY to its full path or add its "
        "directory to LD_LIBRARY_PATH (tried: %s)" % ", ".join(tried))


# ------------------------------------------------------------------ prototypes

def _declare(library):
    library.astra_rcl_get_error_string.restype = ctypes.c_char_p
    library.astra_rcl_get_error_string.argtypes = []

    library.astra_rcl_ret_to_string.restype = ctypes.c_char_p
    library.astra_rcl_ret_to_string.argtypes = [ctypes.c_int]

    library.astra_rcl_init_options_init.restype = ctypes.c_int
    library.astra_rcl_init_options_init.argtypes = [ctypes.POINTER(InitOptions),
                                                    ctypes.POINTER(Allocator)]

    library.astra_rcl_init_options_fini.restype = ctypes.c_int
    library.astra_rcl_init_options_fini.argtypes = [ctypes.POINTER(InitOptions)]

    library.astra_rcl_init_context.restype = ctypes.c_int
    library.astra_rcl_init_context.argtypes = [ctypes.POINTER(_ContextHandle),
                                               ctypes.POINTER(InitOptions)]

    library.astra_rcl_shutdown_context.restype = ctypes.c_int
    library.astra_rcl_shutdown_context.argtypes = [ctypes.POINTER(_ContextHandle)]

    library.astra_rcl_context_is_valid.restype = ctypes.c_bool
    library.astra_rcl_context_is_valid.argtypes = [ctypes.POINTER(_ContextHandle)]

    library.astra_rcl_node_init.restype = ctypes.c_int
    library.astra_rcl_node_init.argtypes = [
        ctypes.POINTER(_NodeHandle), ctypes.c_char_p, ctypes.c_char_p,
        ctypes.POINTER(_ContextHandle)]

    library.astra_rcl_node_fini.restype = ctypes.c_int
    library.astra_rcl_node_fini.argtypes = [ctypes.POINTER(_NodeHandle)]

    library.astra_rcl_node_get_name.restype = ctypes.c_char_p
    library.astra_rcl_node_get_name.argtypes = [ctypes.POINTER(_NodeHandle)]

    library.astra_rcl_node_get_namespace.restype = ctypes.c_char_p
    library.astra_rcl_node_get_namespace.argtypes = [ctypes.POINTER(_NodeHandle)]

    library.astra_rcl_message_type_support_is_valid.restype = ctypes.c_bool
    library.astra_rcl_message_type_support_is_valid.argtypes = [ctypes.POINTER(MessageTypeSupport)]

    library.astra_rcl_publisher_init.restype = ctypes.c_int
    library.astra_rcl_publisher_init.argtypes = [
        ctypes.POINTER(_PublisherHandle), ctypes.POINTER(_NodeHandle),
        ctypes.POINTER(MessageTypeSupport), ctypes.c_char_p, ctypes.POINTER(QosStruct)]

    library.astra_rcl_publish.restype = ctypes.c_int
    library.astra_rcl_publish.argtypes = [ctypes.POINTER(_PublisherHandle), ctypes.c_void_p]

    library.astra_rcl_publish_serialized.restype = ctypes.c_int
    library.astra_rcl_publish_serialized.argtypes = [
        ctypes.POINTER(_PublisherHandle), ctypes.c_void_p, ctypes.c_size_t]

    library.astra_rcl_publisher_fini.restype = ctypes.c_int
    library.astra_rcl_publisher_fini.argtypes = [ctypes.POINTER(_PublisherHandle)]

    library.astra_rcl_publisher_get_topic_name.restype = ctypes.c_char_p
    library.astra_rcl_publisher_get_topic_name.argtypes = [ctypes.POINTER(_PublisherHandle)]

    library.astra_rcl_publisher_get_matched_subscriptions.restype = ctypes.c_size_t
    library.astra_rcl_publisher_get_matched_subscriptions.argtypes = [
        ctypes.POINTER(_PublisherHandle)]

    library.astra_rcl_subscription_init.restype = ctypes.c_int
    library.astra_rcl_subscription_init.argtypes = [
        ctypes.POINTER(_SubscriptionHandle), ctypes.POINTER(_NodeHandle),
        ctypes.POINTER(MessageTypeSupport), ctypes.c_char_p, ctypes.POINTER(QosStruct),
        ctypes.c_size_t]

    library.astra_rcl_subscription_fini.restype = ctypes.c_int
    library.astra_rcl_subscription_fini.argtypes = [ctypes.POINTER(_SubscriptionHandle)]

    library.astra_rcl_subscription_get_topic_name.restype = ctypes.c_char_p
    library.astra_rcl_subscription_get_topic_name.argtypes = [
        ctypes.POINTER(_SubscriptionHandle)]

    library.astra_rcl_sample_init.restype = ctypes.c_int
    library.astra_rcl_sample_init.argtypes = [ctypes.POINTER(SampleStruct),
                                              ctypes.POINTER(Allocator)]

    library.astra_rcl_sample_fini.restype = ctypes.c_int
    library.astra_rcl_sample_fini.argtypes = [ctypes.POINTER(SampleStruct)]

    library.astra_rcl_take_serialized.restype = ctypes.c_int
    library.astra_rcl_take_serialized.argtypes = [
        ctypes.POINTER(_SubscriptionHandle), ctypes.POINTER(SampleStruct),
        ctypes.POINTER(ctypes.c_bool)]

    library.astra_rcl_timer_init.restype = ctypes.c_int
    library.astra_rcl_timer_init.argtypes = [
        ctypes.POINTER(_TimerHandle), ctypes.c_void_p, ctypes.c_int64, TimerCallbackFn,
        ctypes.c_void_p]

    library.astra_rcl_timer_is_ready.restype = ctypes.c_bool
    library.astra_rcl_timer_is_ready.argtypes = [ctypes.POINTER(_TimerHandle)]

    library.astra_rcl_timer_time_until_next.restype = ctypes.c_int64
    library.astra_rcl_timer_time_until_next.argtypes = [ctypes.POINTER(_TimerHandle)]

    library.astra_rcl_timer_call.restype = ctypes.c_int
    library.astra_rcl_timer_call.argtypes = [ctypes.POINTER(_TimerHandle)]

    library.astra_rcl_timer_reset.restype = ctypes.c_int
    library.astra_rcl_timer_reset.argtypes = [ctypes.POINTER(_TimerHandle)]

    library.astra_rcl_timer_fini.restype = ctypes.c_int
    library.astra_rcl_timer_fini.argtypes = [ctypes.POINTER(_TimerHandle)]

    library.astra_rcl_string_array_init.restype = ctypes.c_int
    library.astra_rcl_string_array_init.argtypes = [ctypes.POINTER(StringArray),
                                                    ctypes.POINTER(Allocator)]

    library.astra_rcl_string_array_fini.restype = ctypes.c_int
    library.astra_rcl_string_array_fini.argtypes = [ctypes.POINTER(StringArray)]

    library.astra_rcl_topic_names_and_types_init.restype = ctypes.c_int
    library.astra_rcl_topic_names_and_types_init.argtypes = [
        ctypes.POINTER(TopicNamesAndTypes), ctypes.POINTER(Allocator)]

    library.astra_rcl_topic_names_and_types_fini.restype = ctypes.c_int
    library.astra_rcl_topic_names_and_types_fini.argtypes = [ctypes.POINTER(TopicNamesAndTypes)]

    library.astra_rcl_get_topic_names_and_types.restype = ctypes.c_int
    library.astra_rcl_get_topic_names_and_types.argtypes = [
        ctypes.POINTER(_ContextHandle), ctypes.POINTER(TopicNamesAndTypes)]

    library.astra_rcl_count_endpoints.restype = ctypes.c_int
    library.astra_rcl_count_endpoints.argtypes = [
        ctypes.POINTER(_ContextHandle), ctypes.c_char_p, ctypes.POINTER(ctypes.c_size_t),
        ctypes.POINTER(ctypes.c_size_t)]

    library.astra_rcl_get_participants.restype = ctypes.c_int
    library.astra_rcl_get_participants.argtypes = [
        ctypes.POINTER(_ContextHandle), ctypes.POINTER(StringArray)]

    library.astra_rcl_endpoint_info_array_init.restype = ctypes.c_int
    library.astra_rcl_endpoint_info_array_init.argtypes = [
        ctypes.POINTER(EndpointInfoArray), ctypes.POINTER(Allocator)]

    library.astra_rcl_endpoint_info_array_fini.restype = ctypes.c_int
    library.astra_rcl_endpoint_info_array_fini.argtypes = [ctypes.POINTER(EndpointInfoArray)]

    library.astra_rcl_get_endpoint_info.restype = ctypes.c_int
    library.astra_rcl_get_endpoint_info.argtypes = [
        ctypes.POINTER(_ContextHandle), ctypes.c_char_p, ctypes.POINTER(EndpointInfoArray)]

    library.astra_rcl_wait_set_init.restype = ctypes.c_int
    library.astra_rcl_wait_set_init.argtypes = [
        ctypes.POINTER(_WaitSetHandle), ctypes.POINTER(_ContextHandle), ctypes.c_size_t,
        ctypes.c_size_t]

    library.astra_rcl_wait_set_clear.restype = ctypes.c_int
    library.astra_rcl_wait_set_clear.argtypes = [ctypes.POINTER(_WaitSetHandle)]

    library.astra_rcl_wait_set_add_subscription.restype = ctypes.c_int
    library.astra_rcl_wait_set_add_subscription.argtypes = [
        ctypes.POINTER(_WaitSetHandle), ctypes.POINTER(_SubscriptionHandle),
        ctypes.POINTER(ctypes.c_bool)]

    library.astra_rcl_wait.restype = ctypes.c_int
    library.astra_rcl_wait.argtypes = [
        ctypes.POINTER(_WaitSetHandle), ctypes.c_int64, ctypes.POINTER(ctypes.c_size_t)]

    library.astra_rcl_wait_set_fini.restype = ctypes.c_int
    library.astra_rcl_wait_set_fini.argtypes = [ctypes.POINTER(_WaitSetHandle)]


class _Library(object):
    """The library, loaded on first use.

    A module level proxy instead of a CDLL constant so that "import astra_rclpy"
    works in a process that has no libastra_rcl.so (docs/design/astra_rclpy.md
    section 2): the codec, the registry and the generated message classes need no
    middleware, and only a Context (or a library_path() call) loads the library.
    """

    def __init__(self):
        self._cdll = None
        self._path = None

    def _ensure(self):
        if self._cdll is None:
            self._cdll, self._path = _load_library()
            _declare(self._cdll)
        return self._cdll

    def __getattr__(self, name):
        if name.startswith("__"):
            raise AttributeError(name)
        return getattr(self._ensure(), name)


_LIB = _Library()


def library_path():
    """The libastra_rcl.so this module bound to (loads the library)."""
    _LIB._ensure()
    return _LIB._path


# --------------------------------------------------------------- error handling

def _check(code, operation):
    """The one error check of this module: raise unless code is RET_OK."""
    if code == RET_OK:
        return
    raw = _LIB.astra_rcl_get_error_string()
    message = raw.decode("utf-8", "replace") if raw else ""
    raise RclError(code, operation, message)


def _utf8(text):
    """UTF-8 bytes of text; the C ABI takes NUL terminated strings."""
    return text.encode("utf-8") if isinstance(text, str) else text


def _decode_c_string(value, fallback=""):
    return value.decode("utf-8", "replace") if value else fallback


def format_stamp(seconds, nanoseconds):
    """The shape every tool prints a stamp in: seconds, a dot, nine digits."""
    return "%d.%09d" % (seconds, nanoseconds)


def _decode_array(array):
    """The NUL terminated strings of one astra_rcl_string_array_t."""
    values = []
    for index in range(array.size):
        entry = array.data[index]
        values.append(entry.decode("utf-8", "replace") if entry else "")
    return values


# ----------------------------------------------------------------- public types

class Qos(object):
    """The six QoS dimensions of astra/rcl/types.hpp, with the documented default."""

    def __init__(self, depth=10, history=HISTORY_KEEP_LAST, reliability=RELIABILITY_RELIABLE,
                 durability=DURABILITY_VOLATILE, deadline_ns=0, lifespan_ns=0,
                 liveliness=LIVELINESS_AUTOMATIC, liveliness_lease_ns=0):
        self.depth = depth
        self.history = history
        self.reliability = reliability
        self.durability = durability
        self.deadline_ns = deadline_ns
        self.lifespan_ns = lifespan_ns
        self.liveliness = liveliness
        self.liveliness_lease_ns = liveliness_lease_ns

    @classmethod
    def keep_last(cls, depth=10, **kwargs):
        """keep-last(depth), reliable, volatile: the default profile."""
        return cls(depth=depth, **kwargs)

    def to_c(self):
        structure = QosStruct()
        structure.history = self.history
        structure.reliability = self.reliability
        structure.durability = self.durability
        structure.depth = self.depth
        structure.deadline_ns = self.deadline_ns
        structure.lifespan_ns = self.lifespan_ns
        structure.liveliness = self.liveliness
        structure.liveliness_lease_ns = self.liveliness_lease_ns
        return structure

    def __repr__(self):
        return ("Qos(depth=%d, history=%d, reliability=%d, durability=%d)"
                % (self.depth, self.history, self.reliability, self.durability))


class Topic(object):
    """One entry of the topic list of the domain (name, business type, schema hash)."""

    __slots__ = ("name", "type_name", "schema_hash")

    def __init__(self, name, type_name, schema_hash):
        self.name = name
        self.type_name = type_name
        self.schema_hash = schema_hash

    def __repr__(self):
        return "Topic(%r, %r, %r)" % (self.name, self.type_name, self.schema_hash)


class Endpoint(object):
    """One writer or reader of one topic (astra/rcl/graph.hpp)."""

    __slots__ = ("guid", "is_publisher", "type_name", "schema_hash")

    def __init__(self, guid, is_publisher, type_name, schema_hash):
        self.guid = guid
        self.is_publisher = is_publisher
        self.type_name = type_name
        self.schema_hash = schema_hash

    def __repr__(self):
        return "Endpoint(%r, publisher=%r, %r)" % (self.guid, self.is_publisher, self.type_name)


class Sample(object):
    """One received sample: its envelope and its payload bytes (astra/rcl/sample.hpp)."""

    __slots__ = ("type_name", "schema_hash", "sequence_number", "stamp_sec", "stamp_nanosec",
                 "payload")

    def __init__(self, type_name, schema_hash, sequence_number, stamp_sec, stamp_nanosec,
                 payload):
        self.type_name = type_name
        self.schema_hash = schema_hash
        self.sequence_number = sequence_number
        self.stamp_sec = stamp_sec
        self.stamp_nanosec = stamp_nanosec
        self.payload = payload

    @property
    def stamp(self):
        return format_stamp(self.stamp_sec, self.stamp_nanosec)

    def __repr__(self):
        return "Sample(%r, seq=%d, %d bytes)" % (self.type_name, self.sequence_number,
                                                 len(self.payload))


# ---------------------------------------------------------------------- context

class Context(object):
    """The process-wide runtime context: backend selection, domain and participant.

    Every entity of one process is created from one context, which is what makes the
    graph queries answer with the domain the caller's own participant sees
    (docs/design/astra_rclpy.md section 3).
    """

    def __init__(self, domain_id=0, backend=None, backend_library_path=None):
        self._handle = _ContextHandle()
        self._options = InitOptions()
        self._strings = []
        _check(_LIB.astra_rcl_init_options_init(ctypes.byref(self._options), None),
               "init_options_init")
        if backend:
            encoded = backend.encode("utf-8")
            self._strings.append(encoded)
            self._options.backend_name = encoded
        if backend_library_path:
            encoded = backend_library_path.encode("utf-8")
            self._strings.append(encoded)
            self._options.backend_library_path = encoded
        self._options.domain_id = int(domain_id)
        try:
            _check(_LIB.astra_rcl_init_context(ctypes.byref(self._handle),
                                               ctypes.byref(self._options)), "init_context")
        except RclError:
            _LIB.astra_rcl_init_options_fini(ctypes.byref(self._options))
            raise
        self.domain_id = int(domain_id)
        self.backend = backend or DEFAULT_BACKEND_NAME
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.shutdown()
        return False

    def shutdown(self):
        """Release the participant. A live node refuses, as the ABI documents.

        Idempotent: a second call is a no-op (docs/design/astra_rclpy.md section 3).
        """
        if self._closed:
            return
        _check(_LIB.astra_rcl_shutdown_context(ctypes.byref(self._handle)), "shutdown_context")
        _LIB.astra_rcl_init_options_fini(ctypes.byref(self._options))
        self._closed = True

    @property
    def valid(self):
        return bool(_LIB.astra_rcl_context_is_valid(ctypes.byref(self._handle)))

    @property
    def closed(self):
        return self._closed

    @property
    def handle(self):
        """The raw handle, for the sibling wrappers of this module."""
        return self._handle

    # -- graph queries ----------------------------------------------------

    def get_topic_names_and_types(self):
        """Every topic of the domain with at least one endpoint, sorted by name."""
        topics = TopicNamesAndTypes()
        _check(_LIB.astra_rcl_topic_names_and_types_init(ctypes.byref(topics), None),
               "topic_names_and_types_init")
        try:
            _check(_LIB.astra_rcl_get_topic_names_and_types(ctypes.byref(self._handle),
                                                            ctypes.byref(topics)),
                   "get_topic_names_and_types")
            names = _decode_array(topics.names)
            types = _decode_array(topics.type_names)
            hashes = _decode_array(topics.schema_hashes)
            entries = [Topic(name, type_name, schema_hash)
                       for name, type_name, schema_hash in zip(names, types, hashes)]
        finally:
            _LIB.astra_rcl_topic_names_and_types_fini(ctypes.byref(topics))
        entries.sort(key=lambda topic: topic.name)
        return entries

    def count_endpoints(self, topic):
        """(publishers, subscribers) of topic; a topic outside the graph is (0, 0)."""
        publishers = ctypes.c_size_t(0)
        subscribers = ctypes.c_size_t(0)
        _check(_LIB.astra_rcl_count_endpoints(ctypes.byref(self._handle), _utf8(topic),
                                              ctypes.byref(publishers),
                                              ctypes.byref(subscribers)), "count_endpoints")
        return publishers.value, subscribers.value

    def get_participants(self):
        """The vendor identity of every participant of the domain, this one included."""
        guids = StringArray()
        _check(_LIB.astra_rcl_string_array_init(ctypes.byref(guids), None), "string_array_init")
        try:
            _check(_LIB.astra_rcl_get_participants(ctypes.byref(self._handle),
                                                   ctypes.byref(guids)), "get_participants")
            return _decode_array(guids)
        finally:
            _LIB.astra_rcl_string_array_fini(ctypes.byref(guids))

    def get_endpoint_info(self, topic):
        """One record per writer and reader of topic."""
        endpoints = EndpointInfoArray()
        _check(_LIB.astra_rcl_endpoint_info_array_init(ctypes.byref(endpoints), None),
               "endpoint_info_array_init")
        try:
            _check(_LIB.astra_rcl_get_endpoint_info(ctypes.byref(self._handle), _utf8(topic),
                                                    ctypes.byref(endpoints)),
                   "get_endpoint_info")
            result = []
            for index in range(endpoints.size):
                record = endpoints.data[index]
                result.append(Endpoint(
                    _decode_c_string(record.guid),
                    bool(record.is_publisher),
                    _decode_c_string(record.type_name),
                    _decode_c_string(record.schema_hash)))
            return result
        finally:
            _LIB.astra_rcl_endpoint_info_array_fini(ctypes.byref(endpoints))


# ------------------------------------------------------------------------- node

class Node(object):
    """A named grouping of entities under one context (astra/rcl/node.hpp)."""

    def __init__(self, context, name, namespace=""):
        self._context = context
        self._handle = _NodeHandle()
        self._name = _utf8(name)
        self._namespace = _utf8(namespace)
        _check(_LIB.astra_rcl_node_init(ctypes.byref(self._handle), self._name,
                                        self._namespace if namespace else None,
                                        ctypes.byref(context.handle)), "node_init")
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.fini()
        return False

    def fini(self):
        if self._closed:
            return
        _check(_LIB.astra_rcl_node_fini(ctypes.byref(self._handle)), "node_fini")
        self._closed = True

    @property
    def handle(self):
        return self._handle

    @property
    def name(self):
        return _decode_c_string(_LIB.astra_rcl_node_get_name(ctypes.byref(self._handle)))

    @property
    def namespace(self):
        return _decode_c_string(
            _LIB.astra_rcl_node_get_namespace(ctypes.byref(self._handle)))

    # -- factories --------------------------------------------------------

    def create_serialized_subscription(self, topic, type_name, schema_hash, qos=None,
                                       capacity=100):
        """A reader that takes payload bytes, with the type identity of topic."""
        return Subscription(self, topic, type_name, schema_hash, qos=qos, capacity=capacity)

    def create_serialized_publisher(self, topic, type_name, schema_hash, qos=None):
        """A writer that publishes payload bytes with the type identity of topic."""
        return Publisher(self, topic, type_name, schema_hash, qos=qos)


# --------------------------------------------------------- type support vtables

def _reject_serialize(message, out, allocator):
    """A hook nothing here reaches: payloads go through publish_serialized()."""
    return False


def _reject_deserialize(incoming, message):
    """A hook nothing here reaches: payloads come back through take_serialized()."""
    return False


class TypeSupport(object):
    """One astra_rcl_message_type_support_t with its callbacks kept alive.

    The C ABI requires both codec hooks to be non-null (a type description without
    them is invalid), but neither is ever called on this path: rcl publishes the
    bytes astra_rclpy.codec produced and hands back the bytes it received, so no
    Python callback ever runs inside the C library.
    """

    def __init__(self, type_name, schema_hash):
        self.type_name = _utf8(type_name)
        self.schema_hash = _utf8(schema_hash)
        self.serialize = SerializeFn(_reject_serialize)
        self.deserialize = DeserializeFn(_reject_deserialize)
        self.structure = MessageTypeSupport()
        self.structure.type_name = self.type_name
        self.structure.schema_hash = self.schema_hash
        self.structure.serialize = self.serialize
        self.structure.deserialize = self.deserialize
        self.structure.create_message = CreateMessageFn()
        self.structure.destroy_message = DestroyMessageFn()
        self.structure.impl = None
        if not _LIB.astra_rcl_message_type_support_is_valid(ctypes.byref(self.structure)):
            raise ValueError(
                "type support '%s'/'%s' is not valid: the ABI needs a non-empty type name, a "
                "32 character hexadecimal schema hash and both codec hooks"
                % (type_name, schema_hash))


# ------------------------------------------------------------------ subscription

class Subscription(object):
    """A reader on one topic that takes payload bytes, not a message object."""

    def __init__(self, node, topic, type_name, schema_hash, qos=None, capacity=100):
        self._node = node
        self._handle = _SubscriptionHandle()
        self._vtable = TypeSupport(type_name, schema_hash)
        self._topic = _utf8(topic)
        self._qos = (qos or Qos.keep_last(10)).to_c()
        _check(_LIB.astra_rcl_subscription_init(
            ctypes.byref(self._handle), ctypes.byref(node.handle),
            ctypes.byref(self._vtable.structure), self._topic, ctypes.byref(self._qos),
            int(capacity)), "subscription_init")
        self.topic = _decode_c_string(
            _LIB.astra_rcl_subscription_get_topic_name(ctypes.byref(self._handle)),
            topic if isinstance(topic, str) else "")
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.fini()
        return False

    def fini(self):
        if self._closed:
            return
        _check(_LIB.astra_rcl_subscription_fini(ctypes.byref(self._handle)), "subscription_fini")
        self._closed = True

    @property
    def handle(self):
        return self._handle

    @property
    def closed(self):
        return self._closed

    def take_serialized(self):
        """The oldest buffered sample (envelope included), or None when nothing arrived.

        A sample of another type identity is dropped by the rcl type guard and
        reported here as None, exactly like an empty queue.
        """
        sample = SampleStruct()
        _check(_LIB.astra_rcl_sample_init(ctypes.byref(sample), None), "sample_init")
        taken = ctypes.c_bool(False)
        try:
            code = _LIB.astra_rcl_take_serialized(ctypes.byref(self._handle),
                                                  ctypes.byref(sample), ctypes.byref(taken))
            if code == RET_MESSAGE_TYPE_MISMATCH:
                return None
            _check(code, "take_serialized")
            if not taken.value:
                return None
            payload = b""
            if sample.payload.size > 0 and sample.payload.buffer:
                payload = ctypes.string_at(sample.payload.buffer, sample.payload.size)
            return Sample(
                _decode_c_string(sample.type_name),
                _decode_c_string(sample.schema_hash),
                sample.sequence_number, sample.stamp_sec, sample.stamp_nanosec, payload)
        finally:
            _LIB.astra_rcl_sample_fini(ctypes.byref(sample))


# ------------------------------------------------------------------- publisher

class Publisher(object):
    """A writer on one topic of pre-serialized payloads.

    publish() hands bytes straight to astra_rcl_publish_serialized(), which stamps
    them with the type identity this publisher was created with; the bytes reach the
    wire unchanged and the rcl type guard still applies on the reader side
    (docs/design/astra_rcl.md section 3.6).
    """

    def __init__(self, node, topic, type_name, schema_hash, qos=None):
        self._node = node
        self._handle = _PublisherHandle()
        self._vtable = TypeSupport(type_name, schema_hash)
        self._topic = _utf8(topic)
        self._qos = (qos or Qos.keep_last(10)).to_c()
        _check(_LIB.astra_rcl_publisher_init(
            ctypes.byref(self._handle), ctypes.byref(node.handle),
            ctypes.byref(self._vtable.structure), self._topic, ctypes.byref(self._qos)),
            "publisher_init")
        self.topic = _decode_c_string(
            _LIB.astra_rcl_publisher_get_topic_name(ctypes.byref(self._handle)),
            topic if isinstance(topic, str) else "")
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.fini()
        return False

    def fini(self):
        if self._closed:
            return
        _check(_LIB.astra_rcl_publisher_fini(ctypes.byref(self._handle)), "publisher_fini")
        self._closed = True

    @property
    def handle(self):
        return self._handle

    @property
    def closed(self):
        return self._closed

    def publish_serialized(self, payload):
        """Hand payload bytes to the transport as this publisher's business type."""
        data = bytes(payload)
        storage = ctypes.create_string_buffer(data, len(data)) if data else None
        _check(_LIB.astra_rcl_publish_serialized(
            ctypes.byref(self._handle),
            ctypes.cast(storage, ctypes.c_void_p) if storage is not None else None,
            len(data)), "publish_serialized")

    def publish(self, payload):
        """Alias of publish_serialized() for a caller that holds bytes (the tools)."""
        self.publish_serialized(payload)

    def get_matched_subscriptions(self):
        """Peers the middleware reports as matched; a same-process delivery is not counted."""
        return int(_LIB.astra_rcl_publisher_get_matched_subscriptions(
            ctypes.byref(self._handle)))


# ---------------------------------------------------------------------- timer

class Timer(object):
    """A periodic deadline of one period (astra/rcl/timer.hpp).

    The C callback is a counter, not the caller's Python function: call() invokes
    the Python callback itself once the deadline passed, so no Python code ever runs
    inside an astra_rcl_* call, and a callback that publishes cannot re-enter rcl
    through a C stack frame (docs/design/astra_rclpy.md section 6).
    """

    def __init__(self, period_ns, callback=None):
        self._handle = _TimerHandle()
        self.period_ns = int(period_ns)
        self._callback = callback
        self._fired = 0
        self._trampoline = TimerCallbackFn(self._count)
        _check(_LIB.astra_rcl_timer_init(ctypes.byref(self._handle), None, self.period_ns,
                                         self._trampoline, None), "timer_init")
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.fini()
        return False

    def _count(self, user_data):
        self._fired += 1

    def fini(self):
        if self._closed:
            return
        _check(_LIB.astra_rcl_timer_fini(ctypes.byref(self._handle)), "timer_fini")
        self._closed = True

    @property
    def handle(self):
        return self._handle

    def is_ready(self):
        """True when the deadline passed; never blocks."""
        return bool(_LIB.astra_rcl_timer_is_ready(ctypes.byref(self._handle)))

    def time_until_next(self):
        """Nanoseconds left until the deadline, 0 when it passed, -1 for a dead handle."""
        return int(_LIB.astra_rcl_timer_time_until_next(ctypes.byref(self._handle)))

    def call(self):
        """Run one period: invoke the callback when the deadline passed.

        Returns True when the callback ran, False when the deadline has not passed.
        """
        before = self._fired
        _check(_LIB.astra_rcl_timer_call(ctypes.byref(self._handle)), "timer_call")
        if self._fired == before:
            return False
        if self._callback is not None:
            self._callback()
        return True

    def reset(self):
        """Re-arm the deadline to now + period."""
        _check(_LIB.astra_rcl_timer_reset(ctypes.byref(self._handle)), "timer_reset")


# -------------------------------------------------------------------- wait set

class WaitSet(object):
    """A wait set of one context that watches subscriptions (astra/rcl/wait_set.hpp)."""

    def __init__(self, context, max_subscriptions=8):
        self._handle = _WaitSetHandle()
        _check(_LIB.astra_rcl_wait_set_init(ctypes.byref(self._handle),
                                            ctypes.byref(context.handle),
                                            int(max_subscriptions), 0), "wait_set_init")
        self._closed = False
        self._subscriptions = []

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.fini()
        return False

    def fini(self):
        if self._closed:
            return
        _check(_LIB.astra_rcl_wait_set_fini(ctypes.byref(self._handle)), "wait_set_fini")
        self._closed = True

    def clear(self):
        """Forget every watched entity."""
        _check(_LIB.astra_rcl_wait_set_clear(ctypes.byref(self._handle)), "wait_set_clear")
        self._subscriptions = []

    def add_subscription(self, subscription):
        """Watch subscription; the set keeps a reference so it outlives the wait."""
        added = ctypes.c_bool(False)
        _check(_LIB.astra_rcl_wait_set_add_subscription(
            ctypes.byref(self._handle), ctypes.byref(subscription.handle), ctypes.byref(added)),
            "wait_set_add_subscription")
        if not added.value:
            raise RclError(RET_INVALID_STATE, "wait_set_add_subscription",
                           "the subscription was not registered")
        self._subscriptions.append(subscription)

    def wait(self, timeout_ns=None):
        """Block until something is ready or timeout_ns passed; False on timeout.

        An omitted timeout_ns waits until the process is interrupted, which the ABI
        only allows on a wait set that watches at least one entity.
        """
        ready = ctypes.c_size_t(0)
        code = _LIB.astra_rcl_wait(ctypes.byref(self._handle),
                                   -1 if timeout_ns is None else int(timeout_ns),
                                   ctypes.byref(ready))
        if code == RET_TIMEOUT:
            return False
        _check(code, "wait")
        return ready.value > 0


# --------------------------------------------------------------------- helpers

def initialize_backend_directory(directory):
    """Point the backend loader at directory (astra/rcl/context.hpp).

    Kept as a function because it must happen before the first context of the
    process is initialized, not at import time.
    """
    if directory:
        os.environ[BACKEND_LIBRARY_DIR_ENV] = str(directory)


def suppress_graph_discovery():
    """Stop this process' nodes from broadcasting on /astra/discovery_info.

    A viewer must not appear in the list it prints (docs/design/astra_tools.md
    section 3.5); the switch is read when a node is created, so this has to run
    before the first node.
    """
    os.environ["ASTRA_GRAPH_DISCOVERY"] = "0"
