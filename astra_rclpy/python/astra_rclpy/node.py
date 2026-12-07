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

"""Context, Node, Publisher, Subscription and Timer: the API a user writes against.

The shape is rclpy's (docs/design/astra_rclpy.md section 4):

    ctx = Context(domain_id=42, backend='fastrtps')
    node = ctx.create_node('talker')
    pub = node.create_publisher(Chatter, '/chatter', 10)
    sub = node.create_subscription(Chatter, '/chatter', on_message, 10)
    generic = node.create_generic_subscription('/chatter', type_name, schema_hash, 10)
    timer = node.create_timer(0.5, tick)

The message class is a generated one (astra_idl_gen --python-out): it carries the type
name, the schema hash and the schema document, which is all a publisher needs to hand
bytes to astra_rcl_publish_serialized() and a subscription needs to turn the bytes it
took back into an instance of that class.

A reader of a topic this process has no class for -- the tools, a diagnostic -- is
created from the type identity of the topic instead, with create_generic_subscription()
(rclpy's name for the same thing): it hands back the payload bytes and leaves decoding
to astra_rclpy.codec.decode_payload() and an installed type registry.

Everything here is idempotent on the way down: destroy_node(), destroy(), shutdown()
and the context managers may be called twice, and a second call is a no-op. That is
what a ROS 2 user expects, and a program that exits through an exception handler has
to be able to release everything twice.
"""

import re

from . import rcl as _rcl
from .message import Message
from .qos import _profile_from

__all__ = [
    "UnsupportedApi",
    "TopicEndpointInfo",
    "Context",
    "Node",
    "Publisher",
    "Subscription",
    "GenericSubscription",
    "Timer",
]

#: The schema hash of astra_rcl_message_type_support_t: 32 lowercase hex characters
#: (docs/02-wire-protocol.md §5).
_SCHEMA_HASH = re.compile(r"^[0-9a-f]{32}$")


class UnsupportedApi(NotImplementedError):
    """A query rclpy offers that the astra_rcl graph C ABI cannot answer.

    Raised instead of guessing: a half invented answer is worse than a clear "this
    build cannot tell you" (docs/design/astra_rclpy.md section 9).
    """


class TopicEndpointInfo(object):
    """One writer or reader of a topic, the shape rclpy's introspection returns.

    node_name and node_namespace stay empty: the astra_rcl graph ABI reports the
    endpoint GUID, its type identity and its direction, but not the node that owns it
    (docs/design/astra_rclpy.md section 9).
    """

    __slots__ = ("endpoint_gid", "topic_type", "schema_hash", "node_name", "node_namespace")

    def __init__(self, endpoint_gid, topic_type, schema_hash, node_name="",
                 node_namespace=""):
        self.endpoint_gid = endpoint_gid
        self.topic_type = topic_type
        self.schema_hash = schema_hash
        self.node_name = node_name
        self.node_namespace = node_namespace

    def __repr__(self):
        return "TopicEndpointInfo(%r, %r)" % (self.topic_type, self.endpoint_gid)


# ---------------------------------------------------------------------- context

class Context(object):
    """One middleware context: a backend, a domain and the participant every node uses.

    One process may hold several (a domain per context), which is what makes the graph
    queries of one context answer about its own domain only.
    """

    def __init__(self, domain_id=0, backend=None, backend_library_path=None):
        self._rcl_context = _rcl.Context(domain_id=domain_id, backend=backend,
                                         backend_library_path=backend_library_path)
        self.domain_id = int(domain_id)
        self.backend = backend or _rcl.DEFAULT_BACKEND_NAME
        self._nodes = []

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.shutdown()
        return False

    # -- entities ---------------------------------------------------------

    def create_node(self, name, namespace="/"):
        """A node of this context; destroy it before the context is shut down."""
        node = Node(self, name, namespace)
        self._nodes.append(node)
        return node

    def destroy_node(self, node):
        """Forget a node and release it (idempotent)."""
        if node in self._nodes:
            self._nodes.remove(node)
        node.destroy_node()

    def shutdown(self):
        """Release the participant. Idempotent; every node must be destroyed first.

        A context with a live node refuses, exactly as astra_rcl_shutdown_context()
        documents, and the error names the call that failed. Destroy the nodes first;
        astra_rclpy.shutdown() does that for the default context.
        """
        for node in list(self._nodes):
            node.destroy_node()
        self._nodes = []
        self._rcl_context.shutdown()

    @property
    def ok(self):
        """True while this context may be used (not shut down)."""
        return not self._rcl_context.closed

    @property
    def valid(self):
        return self._rcl_context.valid

    @property
    def handle(self):
        return self._rcl_context.handle

    # -- graph queries ----------------------------------------------------
    #
    # The low level half of the graph API, phrased in the astra_rcl types. The rclpy
    # shaped half (name -> list of types, counts, endpoint info) is on Node, where
    # rclpy puts it; both answer from the same astra_rcl_* call (section 4).

    def get_topic_names_and_types(self):
        """Every topic of the domain as astra_rcl Topic records, sorted by name."""
        return self._rcl_context.get_topic_names_and_types()

    def count_endpoints(self, topic):
        """(publishers, subscribers) of one topic."""
        return self._rcl_context.count_endpoints(topic)

    def get_endpoint_info(self, topic):
        """One astra_rcl Endpoint record per writer and reader of the topic."""
        return self._rcl_context.get_endpoint_info(topic)

    def get_participants(self):
        """The vendor identity of every participant of the domain, this one included."""
        return self._rcl_context.get_participants()


# ------------------------------------------------------------------------- node

class Node(object):
    """A named grouping of publishers, subscriptions and timers under one context."""

    def __init__(self, context, name, namespace="/"):
        self._context = context
        self._rcl_node = _rcl.Node(context._rcl_context, name, namespace)
        self._publishers = []
        self._subscriptions = []
        self._timers = []
        self._destroyed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.destroy_node()
        return False

    @property
    def name(self):
        return self._rcl_node.name

    @property
    def namespace(self):
        return self._rcl_node.namespace

    @property
    def handle(self):
        return self._rcl_node.handle

    @property
    def context(self):
        return self._context

    @property
    def publishers(self):
        return list(self._publishers)

    @property
    def subscriptions(self):
        return list(self._subscriptions)

    @property
    def timers(self):
        return list(self._timers)

    # -- factories --------------------------------------------------------

    def create_publisher(self, message_type, topic, qos=None):
        """A writer of message_type on topic.

        qos is a QoSProfile or a plain integer depth, which means a default profile of
        that depth (section 4). message_type is a generated message class; its type name
        and schema hash become the identity the reader side matches against.
        """
        type_name, schema_hash = _type_identity(message_type)
        publisher = Publisher(self, message_type, topic, type_name, schema_hash,
                              _profile_from(qos))
        self._publishers.append(publisher)
        return publisher

    def create_subscription(self, message_type, topic, callback=None, qos=None,
                            capacity=None):
        """A reader of message_type on topic.

        callback is invoked by the executor with the message it took; a subscription
        without a callback is polled through take(), which is what a tool wants
        (section 4). capacity is the number of samples the backend may buffer.
        """
        type_name, schema_hash = _type_identity(message_type)
        profile = _profile_from(qos)
        subscription = Subscription(self, message_type, topic, type_name, schema_hash,
                                    callback, profile, capacity)
        self._subscriptions.append(subscription)
        return subscription

    def create_generic_subscription(self, topic, type_name, schema_hash, qos=None,
                                    capacity=None):
        """A reader of one type identity, without a message class.

        The name and the shape are rclpy's create_generic_subscription(): the caller
        knows the type of the topic but has no class for it, so the identity the rcl
        type guard matches a sample against -- the type name and the schema hash the
        graph reports -- is passed as two strings. qos is a QoSProfile or a plain
        integer depth, exactly like create_subscription() (section 4).

        The reader hands back bytes: take_serialized() returns the envelope and the
        payload, and the payload is decoded by whoever has a schema for it
        (astra_rclpy.codec.decode_payload() with an installed type registry). It
        carries no callback by design -- an executor dispatches decoded messages, and
        there is no class to decode into.
        """
        type_name, schema_hash = _generic_identity(type_name, schema_hash)
        subscription = GenericSubscription(self, topic, type_name, schema_hash,
                                           _profile_from(qos), capacity)
        self._subscriptions.append(subscription)
        return subscription

    def create_timer(self, period_sec, callback):
        """A periodic timer; the executor runs callback() every period_sec seconds."""
        timer = Timer(period_sec, callback)
        self._timers.append(timer)
        return timer

    def destroy_publisher(self, publisher):
        """Release a publisher (idempotent)."""
        if publisher in self._publishers:
            self._publishers.remove(publisher)
        publisher.destroy()

    def destroy_subscription(self, subscription):
        """Release a subscription (idempotent)."""
        if subscription in self._subscriptions:
            self._subscriptions.remove(subscription)
        subscription.destroy()

    def destroy_timer(self, timer):
        """Release a timer (idempotent)."""
        if timer in self._timers:
            self._timers.remove(timer)
        timer.destroy()

    def destroy_node(self):
        """Release every entity and the node itself. Idempotent."""
        if self._destroyed:
            return
        for timer in list(self._timers):
            timer.destroy()
        self._timers = []
        for subscription in list(self._subscriptions):
            subscription.destroy()
        self._subscriptions = []
        for publisher in list(self._publishers):
            publisher.destroy()
        self._publishers = []
        self._destroyed = True
        if self in self._context._nodes:
            self._context._nodes.remove(self)
        self._rcl_node.fini()

    # -- graph queries (the rclpy shape) ----------------------------------

    def get_topic_names_and_types(self):
        """Every topic of the domain as (name, [type names]), sorted by name."""
        return [(topic.name, [topic.type_name])
                for topic in self._context.get_topic_names_and_types()]

    def count_publishers(self, topic):
        """How many writers the graph reports on one topic."""
        return self._context.count_endpoints(topic)[0]

    def count_subscribers(self, topic):
        """How many readers the graph reports on one topic."""
        return self._context.count_endpoints(topic)[1]

    def get_publishers_info_by_topic(self, topic):
        """One TopicEndpointInfo per writer on the topic."""
        return [_endpoint_info(endpoint)
                for endpoint in self._context.get_endpoint_info(topic) if endpoint.is_publisher]

    def get_subscriptions_info_by_topic(self, topic):
        """One TopicEndpointInfo per reader on the topic."""
        return [_endpoint_info(endpoint)
                for endpoint in self._context.get_endpoint_info(topic)
                if not endpoint.is_publisher]

    def get_node_names_and_namespaces(self):
        """Unavailable: the graph C ABI reports endpoints, not the nodes that own them."""
        raise UnsupportedApi(
            "get_node_names_and_namespaces() is not available: astra_rcl's graph ABI "
            "reports topics and endpoints, and has no node list (use "
            "Context.get_participants() for the participants of the domain)")

    def get_topic_names_and_types_by_node(self, *args, **kwargs):
        """Unavailable: the graph C ABI cannot attribute a topic to a node."""
        raise UnsupportedApi(
            "get_topic_names_and_types_by_node() is not available: astra_rcl's graph ABI "
            "has no per node view (use get_topic_names_and_types() and filter)")


def _endpoint_info(endpoint):
    return TopicEndpointInfo(endpoint.guid, endpoint.type_name, endpoint.schema_hash)


def _type_identity(message_type):
    """The (type name, schema hash) of a message class, validated.

    A class that disagrees with itself -- no type name, a schema hash that is not 32
    hexadecimal characters, or a schema document that calls itself something else -- is
    refused here, before a publisher of the wrong identity could exist on the wire
    (docs/design/astra_rclpy.md section 5).
    """
    if not isinstance(message_type, type) or not issubclass(message_type, Message):
        raise TypeError("create_publisher()/create_subscription() take a generated message "
                        "class (a subclass of astra_rclpy.Message), got %r"
                        % (message_type,))
    type_name = message_type.__astra_type_name__
    if not type_name:
        raise ValueError("%s carries no __astra_type_name__: it is not a generated message "
                         "class" % message_type.__name__)
    schema = message_type.__astra_schema__
    if not isinstance(schema, dict):
        raise ValueError("%s carries no __astra_schema__ document" % message_type.__name__)
    declared = schema.get("type_name")
    if declared not in (None, type_name):
        raise ValueError(
            "%s is '%s' while its schema document describes '%s'; the two disagree, so a "
            "publisher of it could not be matched by any reader"
            % (message_type.__name__, type_name, declared))
    schema_hash = message_type.__astra_schema_hash__
    if not isinstance(schema_hash, str) or not _SCHEMA_HASH.match(schema_hash):
        raise ValueError(
            "%s declares the schema hash %r; astra_rcl needs 32 lowercase hexadecimal "
            "characters (docs/02-wire-protocol.md section 5)"
            % (message_type.__name__, schema_hash))
    return type_name, schema_hash


def _generic_identity(type_name, schema_hash):
    """The (type name, schema hash) a generic subscription is created with, validated.

    Both halves are what the rcl type guard compares a sample against, so a malformed
    one is refused before a reader nothing can ever match exists on the wire
    (docs/design/astra_rclpy.md section 4.1).
    """
    if not isinstance(type_name, str) or not type_name:
        raise ValueError(
            "create_generic_subscription() takes the type name of the topic -- the name the "
            "graph reports for it -- got %r" % (type_name,))
    if not isinstance(schema_hash, str) or not _SCHEMA_HASH.match(schema_hash):
        raise ValueError(
            "create_generic_subscription() needs the schema hash of '%s': 32 lowercase "
            "hexadecimal characters (docs/02-wire-protocol.md section 5), got %r"
            % (type_name, schema_hash))
    return type_name, schema_hash


# -------------------------------------------------------------------- publisher

class Publisher(object):
    """A writer of one message class on one topic."""

    def __init__(self, node, message_type, topic, type_name, schema_hash, profile):
        self._node = node
        self._message_type = message_type
        self._type_name = type_name
        self._schema_hash = schema_hash
        self.qos_profile = profile
        self._rcl_publisher = _rcl.Publisher(node._rcl_node, topic, type_name, schema_hash,
                                             qos=profile.to_rcl_qos())
        self._destroyed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.destroy()
        return False

    @property
    def topic(self):
        return self._rcl_publisher.topic

    @property
    def message_type(self):
        return self._message_type

    @property
    def type_name(self):
        return self._type_name

    def publish(self, message):
        """Encode message and hand the bytes to the transport.

        The bytes carry this publisher's type identity; a message of another class is
        refused here instead of being sent as the wrong type (docs/design/astra_rcl.md
        section 3.6).
        """
        if not isinstance(message, self._message_type):
            raise TypeError("%s publishes %s, got %r" % (self.topic, self._message_type.__name__,
                                                        type(message).__name__))
        if message.astra_type_name() != self._type_name:
            raise ValueError("%s publishes '%s', got a message of '%s'"
                             % (self.topic, self._type_name, message.astra_type_name()))
        self._rcl_publisher.publish_serialized(message.encode())

    def get_matched_subscriptions(self):
        """Peers the middleware reports as matched (a same-process delivery is not counted)."""
        return self._rcl_publisher.get_matched_subscriptions()

    def destroy(self):
        """Release the writer. Idempotent."""
        if self._destroyed:
            return
        self._destroyed = True
        self._rcl_publisher.fini()


# ----------------------------------------------------------------- subscription

class Subscription(object):
    """A reader of one message class on one topic, with or without a callback."""

    def __init__(self, node, message_type, topic, type_name, schema_hash, callback, profile,
                 capacity=None):
        self._node = node
        self._message_type = message_type
        self._type_name = type_name
        self._schema_hash = schema_hash
        self.callback = callback
        self.qos_profile = profile
        self._rcl_subscription = _rcl.Subscription(
            node._rcl_node, topic, type_name, schema_hash, qos=profile.to_rcl_qos(),
            capacity=capacity if capacity is not None else max(10, profile.depth))
        self._destroyed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.destroy()
        return False

    @property
    def topic(self):
        return self._rcl_subscription.topic

    @property
    def message_type(self):
        return self._message_type

    @property
    def type_name(self):
        return self._type_name

    def take(self):
        """The oldest buffered message of this class, or None when nothing arrived.

        A sample of another type identity is dropped by the rcl type guard and never
        reaches the decoder, so a mismatched topic looks like an empty queue here (the
        raw view through take_serialized() reports it).
        """
        sample = self._rcl_subscription.take_serialized()
        if sample is None:
            return None
        return self._message_type.decode(sample.payload)

    def take_serialized(self):
        """The oldest buffered sample with its envelope, or None."""
        return self._rcl_subscription.take_serialized()

    def destroy(self):
        """Release the reader. Idempotent."""
        if self._destroyed:
            return
        self._destroyed = True
        self._rcl_subscription.fini()


class GenericSubscription(Subscription):
    """A reader created from a type identity: bytes out, no message class, no decoding.

    The counterpart of rclpy's create_generic_subscription() (rclcpp has the same name):
    a topic whose type this process only knows by name and schema hash is read with
    take_serialized(), and the bytes are decoded by codec.decode_payload() when a schema
    for the type is installed (docs/design/astra_rclpy.md section 4.1).

    It has no message class, so it has no callback and take() refuses instead of
    answering with a half decoded value: the executor dispatches decoded messages, and
    there is nothing here to decode with.
    """

    def __init__(self, node, topic, type_name, schema_hash, profile, capacity=None):
        super(GenericSubscription, self).__init__(node, None, topic, type_name, schema_hash,
                                                  None, profile, capacity)

    def take(self):
        raise UnsupportedApi(
            "a generic subscription has no message class to decode into: take the bytes "
            "with take_serialized() and decode them with astra_rclpy.codec.decode_payload()")


# ------------------------------------------------------------------------ timer

class Timer(object):
    """A periodic timer: the executor calls callback() every period."""

    def __init__(self, period_sec, callback=None):
        period_ns = int(round(float(period_sec) * 1000000000))
        if period_ns <= 0:
            raise ValueError("a timer needs a positive period in seconds, got %r"
                             % (period_sec,))
        self.period_ns = period_ns
        self.callback = callback
        self._rcl_timer = _rcl.Timer(period_ns, callback)
        self._destroyed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.destroy()
        return False

    @property
    def period_sec(self):
        return self.period_ns / 1000000000.0

    def is_ready(self):
        """True when the deadline passed; never blocks."""
        return self._rcl_timer.is_ready()

    def time_until_next(self):
        """Nanoseconds until the deadline; 0 when it passed, -1 for a dead timer."""
        return self._rcl_timer.time_until_next()

    def call(self):
        """Run one period; True when the callback ran."""
        return self._rcl_timer.call()

    def reset(self):
        """Restart the period from now."""
        self._rcl_timer.reset()

    def cancel(self):
        """Release the timer (idempotent); the executor also drops it."""
        self.destroy()

    def destroy(self):
        """Release the timer. Idempotent."""
        if self._destroyed:
            return
        self._destroyed = True
        self._rcl_timer.fini()
