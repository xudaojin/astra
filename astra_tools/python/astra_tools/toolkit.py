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

"""The pieces the two tools need on top of astra_rclpy.

Everything here is tool specific: waiting for discovery, formatting a table, hex
dumping a payload, stamp bookkeeping, and reading the node heartbeat. It holds no
binding of the C ABI and no decoder of its own: the entities a query needs are
created on the astra_rclpy Node the caller passes in, and the heartbeat is decoded by
astra_rclpy.codec from the installed type registry exactly like a topic payload, so
the layer below this file is astra_rclpy and nothing of the tools
(docs/design/astra_tools.md section 4.4, section 3.2).
"""

import os
import socket
import sys
import time

from astra_rclpy import codec as astra_codec
from astra_rclpy import registry as astra_registry

__all__ = [
    "DISCOVERY_INFO_TOPIC",
    "NODE_TTL_MS",
    "adopt_reporting_stdout",
    "DiscoveredEndpoint",
    "DiscoveredNode",
    "NodeTable",
    "TopicRecord",
    "poll_interval_ms",
    "stream_poll_seconds",
    "now_ms",
    "normalize_topic",
    "normalize_node_name",
    "wait_for_topic",
    "snapshot_topics",
    "collect_nodes",
    "heartbeat_schemas",
    "format_table",
    "format_fields",
    "format_double",
    "hex_dump",
    "is_schema_hash",
    "require_usable_identity",
    "DiscoveryError",
    "local_hostname",
    "local_pid",
]

#: The channel every node broadcasts its identity on (astra/rclcpp/graph.hpp).
DISCOVERY_INFO_TOPIC = "/astra/discovery_info"

#: A node whose newest heartbeat is older than this is gone (astra_rclcpp 3.10).
NODE_TTL_MS = 5000

#: How often a waiting query re-reads the graph or its subscription.
_POLL_INTERVAL_MS = 50

#: How often a streaming read re-tries take_serialized().
_STREAM_POLL_SECONDS = 0.002


_REPORTING_STREAM = None


def adopt_reporting_stdout():
    """Keep file descriptor 1 for records only (docs/design/astra_tools.md section 4.3).

    A vendor middleware logs to std::cout, and in a Python process that is fd 1:
    a routine "shared memory manager not available" warning would then land in the
    middle of a YAML document or between two JSON lines. The C++ tools solved this
    by duplicating stdout and pointing fd 1 at stderr; this does the same, and hands
    the private descriptor back as sys.stdout, so the records still reach whatever
    the caller redirected to.

    Call it once, as the first statement of main(), before anything can log.
    """
    global _REPORTING_STREAM
    if _REPORTING_STREAM is not None:
        return _REPORTING_STREAM
    try:
        descriptor = os.dup(1)
        os.dup2(2, 1)
    except OSError:
        return sys.stdout
    _REPORTING_STREAM = os.fdopen(descriptor, "w", encoding="utf-8", buffering=1)
    sys.stdout = _REPORTING_STREAM
    return _REPORTING_STREAM


def poll_interval_ms():
    return _POLL_INTERVAL_MS


def now_ms():
    """Milliseconds on a monotonic clock; the tools' own time base."""
    return int(time.monotonic() * 1000)


def stream_poll_seconds():
    return _STREAM_POLL_SECONDS


def normalize_topic(topic):
    """Normalize a topic the way astra_rcl does: exactly one leading slash."""
    if not topic or topic == "/":
        return topic
    return topic if topic.startswith("/") else "/" + topic


def normalize_node_name(name):
    """Normalize a node name the way the heartbeat composes it: one leading slash."""
    if not name:
        return name
    return name if name.startswith("/") else "/" + name


def is_schema_hash(text):
    """True for 32 lowercase hexadecimal characters, the only schema identity there is."""
    return (isinstance(text, str) and len(text) == 32
            and all(character in "0123456789abcdef" for character in text))


class DiscoveryError(Exception):
    """The discovery channel cannot be read: no usable identity, or unusable bytes.

    Not an astra_rclpy error: the identity and the schema of the channel are what the
    tool set checks before it creates a reader, and both commands answer with the same
    wording (docs/design/astra_tools.md section 3.2).
    """


# ------------------------------------------------------------------- discovery

class TopicRecord(object):
    """One topic of the graph: its name, its business type and its schema hash.

    The rclpy shaped graph query answers names and type names only, so the schema hash
    -- the second half of the type identity a reader is created with -- is read from the
    endpoints of the topic (get_publishers_info_by_topic() and its subscription
    counterpart). A topic no astra endpoint describes carries neither, and the tool
    refuses to read it instead of subscribing to an identity nothing can match.
    """

    __slots__ = ("name", "type_name", "schema_hash")

    def __init__(self, name, type_name="", schema_hash=""):
        self.name = name
        self.type_name = type_name
        self.schema_hash = schema_hash

    def __repr__(self):
        return "TopicRecord(%r, %r, %r)" % (self.name, self.type_name, self.schema_hash)


def _first_type_name(types):
    """The business type of one graph entry: no type is the empty string."""
    return types[0] if types else ""


def _schema_hash_of(node, topic):
    """The schema hash the endpoints of topic report, writers first."""
    for info in (node.get_publishers_info_by_topic(topic)
                 + node.get_subscriptions_info_by_topic(topic)):
        if info.schema_hash:
            return info.schema_hash
    return ""


def _record(node, name, types):
    return TopicRecord(name, _first_type_name(types), _schema_hash_of(node, name))


def topic_record(node, topic):
    """The record of one topic already in the graph; None when it is not there."""
    for name, types in node.get_topic_names_and_types():
        if name == topic:
            return _record(node, name, types)
    return None


def wait_for_topic(node, topic, timeout_ms):
    """Poll the graph until @p topic is in it; None when the deadline passed."""
    deadline = now_ms() + max(0, timeout_ms)
    while True:
        record = topic_record(node, topic)
        if record is not None:
            return record
        if now_ms() >= deadline:
            return None
        time.sleep(_POLL_INTERVAL_MS / 1000.0)


def snapshot_topics(node, timeout_ms):
    """Every topic of the graph after polling for @p timeout_ms, sorted by name.

    Polling to the deadline (instead of one snapshot) is what makes an empty
    answer mean "nothing exists" rather than "the tool looked too early". The
    endpoint records of a topic are read once, at the end of the polling.
    """
    deadline = now_ms() + max(0, timeout_ms)
    entries = node.get_topic_names_and_types()
    while now_ms() < deadline:
        time.sleep(_POLL_INTERVAL_MS / 1000.0)
        entries = node.get_topic_names_and_types()
    return [_record(node, name, types) for name, types in entries]


class DiscoveredEndpoint(object):
    """One endpoint of a discovered node (from /astra/discovery_info)."""

    __slots__ = ("topic", "type_name", "is_publisher")

    def __init__(self, topic, type_name, is_publisher):
        self.topic = topic
        self.type_name = type_name
        self.is_publisher = is_publisher


class DiscoveredNode(object):
    """One node of the domain, as its own heartbeat describes it."""

    __slots__ = ("name", "host", "pid", "endpoints", "backend", "domain", "last_seen_ms")

    def __init__(self, name, host, pid, endpoints, backend, domain, last_seen_ms):
        self.name = name
        self.host = host
        self.pid = pid
        self.endpoints = endpoints
        self.backend = backend
        self.domain = domain
        self.last_seen_ms = last_seen_ms


def compose_node_name(namespace, name):
    """The full name of a node: namespace and name the way a node is addressed."""
    if not namespace or namespace == "/":
        return "/" + name
    return namespace + "/" + name


class NodeTable(object):
    """The nodes a heartbeat reader has seen that are still alive (astra_rclcpp 3.10).

    The table is where the heartbeat becomes node identity: the one-shot read of
    collect_nodes() and the resident table of the daemon (daemon.py) both observe their
    samples here, so the two paths cannot disagree about a name, a pid or a bye
    (docs/design/astra_tools.md section 3.8).
    """

    __slots__ = ("_ttl_ms", "_entries")

    def __init__(self, ttl_ms=NODE_TTL_MS):
        self._ttl_ms = ttl_ms
        self._entries = {}

    def observe(self, payload, type_name, schemas):
        """Add or remove one heartbeat; bytes the schema cannot explain raise."""
        state = _decode_heartbeat(payload, type_name, schemas)
        name = compose_node_name(state["namespace_"], state["name"])
        key = "%s:%d" % (name, state["pid"])
        if not state["is_alive"]:
            # A bye is final: the node is gone now, no TTL to wait for.
            self._entries.pop(key, None)
            return
        self._entries[key] = DiscoveredNode(
            name, state["host"], state["pid"],
            [DiscoveredEndpoint(endpoint["topic"], endpoint["type_name"],
                                endpoint["is_publisher"])
             for endpoint in state["endpoints"]],
            state["rmw_implementation"], state["domain"], now_ms())

    def nodes(self):
        """The nodes whose newest heartbeat is inside the TTL, sorted by name."""
        now = now_ms()
        result = [entry for entry in self._entries.values()
                  if now - entry.last_seen_ms <= self._ttl_ms]
        result.sort(key=lambda entry: entry.name)
        return result


def collect_nodes(context, timeout_ms):
    """The nodes of the domain, gathered from the heartbeat for @p timeout_ms.

    The context is an astra_rclpy Context; the reader of the heartbeat is created on a
    node of it, which is the only entity this tool needs (ASTRA_GRAPH_DISCOVERY keeps
    that node out of the nodes it lists). The heartbeat is an ordinary topic of the
    graph, so its type identity is read from the graph first: a domain with no
    broadcasting node has no topic to subscribe to and the answer is an empty list,
    while a channel that is there but unusable is an error (DiscoveryError).
    """
    node = context.create_node("astra_tools_graph")
    try:
        return _collect_nodes(node, timeout_ms)
    finally:
        node.destroy_node()


def _collect_nodes(node, timeout_ms):
    deadline = now_ms() + max(0, timeout_ms)
    # The channel's type identity comes from the graph, but it must not eat the whole
    # budget: a heartbeat arrives once a second, so a slow discovery that used up the
    # timeout would report "no node" while the nodes were there all along.
    identity_budget = min(max(0, timeout_ms), max(500, max(0, timeout_ms) // 2))
    topic = wait_for_topic(node, DISCOVERY_INFO_TOPIC, identity_budget)
    if topic is None:
        # No node broadcasts on the channel: it is not in the graph at all, so there is
        # no type to look up and an empty domain is an empty answer (section 5).
        return []
    require_usable_identity(topic)
    schemas = heartbeat_schemas(topic.type_name)
    table = NodeTable()

    # keep-last(100), reliable, volatile: the depth is the whole profile here, and the
    # channel is published once a second.
    subscription = node.create_generic_subscription(
        topic.name, topic.type_name, topic.schema_hash, 100, capacity=100)
    try:
        while now_ms() < deadline:
            sample = subscription.take_serialized()
            if sample is None:
                time.sleep(_STREAM_POLL_SECONDS)
                continue
            table.observe(sample.payload, topic.type_name, schemas)
    finally:
        subscription.destroy()
    return table.nodes()


# The heartbeat payload (astra.graph.msg.NodeState, astra_rclcpp/idl/graph.idl) is
# decoded exactly like a topic payload: the type identity comes from the graph, the
# schema from the installed type registry, the bytes from astra_rclpy.codec
# (docs/design/astra_tools.md section 3.2). Nothing here knows a field number.


def require_usable_identity(topic):
    """The type identity a reader needs; raises DiscoveryError when the topic has none.

    One wording for both halves of the tool set: a reader is created from the
    (type_name, schema_hash) pair the graph reports, so a topic carrying half of it -- or
    a hash that is not one -- is refused instead of subscribing to an identity nothing
    can match.
    """
    if not topic.type_name:
        raise DiscoveryError(
            "the topic '%s' carries no business type identity in this domain (its "
            "endpoints published none), so no reader can be matched to it" % topic.name)
    if not is_schema_hash(topic.schema_hash):
        raise DiscoveryError(
            "the topic '%s' reported the schema hash '%s', which is not a schema hash "
            "(32 lowercase hexadecimal characters)" % (topic.name, topic.schema_hash))


def heartbeat_schemas(type_name):
    """The installed registry with @p type_name resolved once, for the whole read.

    Resolved up front, so a heartbeat type that is not installed costs one actionable
    line instead of one per sample.
    """
    try:
        schemas = astra_registry.Registry()
        schemas.resolve(type_name)
    except astra_registry.TypeNotInstalled:
        raise DiscoveryError(
            "the type registry has no schema for '%s', the type of %s, so the heartbeat "
            "cannot be decoded: install the message package that ships it "
            "(astra_rclcpp installs it under share/astra/types/astra_rclcpp)"
            % (type_name, DISCOVERY_INFO_TOPIC))
    return schemas


def _decode_heartbeat(payload, type_name, schemas):
    """One heartbeat as a dict of its IDL members; raises DiscoveryError on bad bytes.

    A sample the registry schema cannot explain is reported instead of skipped: the
    encoding of the channel is one type, so a sample that does not fit it means the
    installed schema and the publisher disagree, and silently dropping it would turn
    that into a short node list.
    """
    try:
        return astra_codec.decode_payload(payload, type_name, schemas.resolve)
    except astra_codec.CodecError as failure:
        raise DiscoveryError(
            "a sample of %s is not a valid encoding of '%s': %s"
            % (DISCOVERY_INFO_TOPIC, type_name, failure))

# ------------------------------------------------------------------ formatting

def format_double(value, digits):
    return "%.*f" % (digits, value)


def format_fields(fields, indent=0):
    """The "name: value" block of info commands, colons aligned."""
    width = 0
    for name, _ in fields:
        width = max(width, len(name))
    pad = " " * indent
    lines = []
    for name, value in fields:
        lines.append("%s%s%s: %s\n" % (pad, name, " " * (width - len(name)), value))
    return "".join(lines)


def format_table(headers, rows, right_align=None):
    """Header plus one line per record, columns two spaces apart."""
    right_align = right_align or [False] * len(headers)
    widths = [len(header) for header in headers]
    for row in rows:
        for column, cell in enumerate(row[:len(widths)]):
            widths[column] = max(widths[column], len(cell))
    lines = []

    def append(row):
        pieces = []
        for column, cell in enumerate(row):
            right = column < len(right_align) and right_align[column]
            if right:
                pieces.append(" " * (widths[column] - len(cell)) + cell)
            else:
                pieces.append(cell + " " * (widths[column] - len(cell))
                              if column + 1 < len(row) else cell)
        lines.append("  ".join(pieces).rstrip() + "\n")

    append(headers)
    for row in rows:
        append(row)
    return "".join(lines)


def hex_dump(data, limit=32):
    """The first @p limit bytes in hex, with the number of bytes left out."""
    shown = min(len(data), limit)
    text = " ".join("%02x" % byte for byte in data[:shown])
    if len(data) > shown:
        text += " ... (+%d bytes)" % (len(data) - shown)
    return text


def local_hostname():
    try:
        return socket.gethostname()
    except OSError:
        return ""


def local_pid():
    return os.getpid()
