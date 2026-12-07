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

"""QoS profiles, named and shaped like rclpy (docs/design/astra_rclpy.md section 4).

The six dimensions astra_rcl_publish() carries are the ones astra_rcl_qos_t declares
(astra/rcl/types.hpp); this module is the user facing name space for them, so a
publisher is created with a profile instead of two loose integers:

    node.create_publisher(Chatter, '/chatter',
                          QoSProfile(depth=5, reliability=QoSReliabilityPolicy.BEST_EFFORT))

The enumerator *names* are rclpy's (a reader switching between the two documents
should not be surprised) but the *values* are rclpy's too, not the C ABI's: the C
enumerators are a different numbering (astra_rcl_qos_t starts both reliability and
durability at 0), and the mapping is done in one place, to_rcl_qos(). SYSTEM_DEFAULT is
resolved here as well, because the C ABI has no "let the middleware decide" value.
"""

import datetime
import enum

from . import rcl

__all__ = [
    "QoSHistoryPolicy",
    "QoSReliabilityPolicy",
    "QoSDurabilityPolicy",
    "QoSLivelinessPolicy",
    "QoSProfile",
    "qos_profile_default",
    "qos_profile_sensor_data",
    "qos_profile_system_default",
]


class QoSHistoryPolicy(enum.IntEnum):
    """How many samples a writer keeps (rclpy values, RMW_* names as aliases)."""

    SYSTEM_DEFAULT = 0
    KEEP_LAST = 1
    KEEP_ALL = 2

    RMW_QOS_POLICY_HISTORY_SYSTEM_DEFAULT = 0
    RMW_QOS_POLICY_HISTORY_KEEP_LAST = 1
    RMW_QOS_POLICY_HISTORY_KEEP_ALL = 2


class QoSReliabilityPolicy(enum.IntEnum):
    """Delivery guarantee of a writer/reader pair."""

    SYSTEM_DEFAULT = 0
    RELIABLE = 1
    BEST_EFFORT = 2
    UNKNOWN = 3

    RMW_QOS_POLICY_RELIABILITY_SYSTEM_DEFAULT = 0
    RMW_QOS_POLICY_RELIABILITY_RELIABLE = 1
    RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT = 2
    RMW_QOS_POLICY_RELIABILITY_UNKNOWN = 3


class QoSDurabilityPolicy(enum.IntEnum):
    """Whether a late joining reader receives samples from before it matched."""

    SYSTEM_DEFAULT = 0
    TRANSIENT_LOCAL = 1
    VOLATILE = 2
    UNKNOWN = 3

    RMW_QOS_POLICY_DURABILITY_SYSTEM_DEFAULT = 0
    RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL = 1
    RMW_QOS_POLICY_DURABILITY_VOLATILE = 2
    RMW_QOS_POLICY_DURABILITY_UNKNOWN = 3


class QoSLivelinessPolicy(enum.IntEnum):
    """Who proves that a writer is still alive."""

    SYSTEM_DEFAULT = 0
    AUTOMATIC = 1
    MANUAL_BY_TOPIC = 2

    RMW_QOS_POLICY_LIVELINESS_SYSTEM_DEFAULT = 0
    RMW_QOS_POLICY_LIVELINESS_AUTOMATIC = 1
    RMW_QOS_POLICY_LIVELINESS_MANUAL_BY_TOPIC = 2


#: rclpy value -> astra_rcl_qos_t value. The two numberings differ, so every profile
#: goes through exactly one of these tables (docs/design/astra_rclpy.md section 4).
_HISTORY = {
    QoSHistoryPolicy.SYSTEM_DEFAULT: rcl.HISTORY_KEEP_LAST,
    QoSHistoryPolicy.KEEP_LAST: rcl.HISTORY_KEEP_LAST,
    QoSHistoryPolicy.KEEP_ALL: rcl.HISTORY_KEEP_ALL,
}

_RELIABILITY = {
    QoSReliabilityPolicy.SYSTEM_DEFAULT: rcl.RELIABILITY_RELIABLE,
    QoSReliabilityPolicy.RELIABLE: rcl.RELIABILITY_RELIABLE,
    QoSReliabilityPolicy.BEST_EFFORT: rcl.RELIABILITY_BEST_EFFORT,
}

_DURABILITY = {
    QoSDurabilityPolicy.SYSTEM_DEFAULT: rcl.DURABILITY_VOLATILE,
    QoSDurabilityPolicy.VOLATILE: rcl.DURABILITY_VOLATILE,
    QoSDurabilityPolicy.TRANSIENT_LOCAL: rcl.DURABILITY_TRANSIENT_LOCAL,
}

_LIVELINESS = {
    QoSLivelinessPolicy.SYSTEM_DEFAULT: rcl.LIVELINESS_AUTOMATIC,
    QoSLivelinessPolicy.AUTOMATIC: rcl.LIVELINESS_AUTOMATIC,
    QoSLivelinessPolicy.MANUAL_BY_TOPIC: rcl.LIVELINESS_MANUAL_BY_TOPIC,
}


def _duration_ns(value, dimension):
    """Nanoseconds of a duration: a timedelta or an int, None meaning "not set"."""
    if value is None:
        return 0
    if isinstance(value, datetime.timedelta):
        return int(value.total_seconds() * 1000000000)
    if isinstance(value, bool) or not isinstance(value, int):
        raise TypeError("%s takes a datetime.timedelta or an int of nanoseconds, got %r"
                        % (dimension, type(value).__name__))
    if value < 0:
        raise ValueError("%s cannot be negative (got %d ns)" % (dimension, value))
    return int(value)


def _policy(table, value, name, enum_class):
    """The C value of one policy, accepting the enum, its value or its name."""
    if isinstance(value, str):
        try:
            value = enum_class[value]
        except KeyError:
            raise ValueError("%s has no policy named %r" % (name, value))
    try:
        return table[enum_class(value)]
    except (KeyError, ValueError):
        raise ValueError("%s has no policy %r that astra_rcl can carry" % (name, value))


class QoSProfile(object):
    """One QoS profile: the six dimensions of astra_rcl_qos_t plus their rclpy names.

    depth is the history depth of a KEEP_LAST profile and must be at least 1, exactly
    as astra_rcl_qos_t requires (a keep-last profile of depth 0 is rejected by the C
    ABI, so it is rejected here as well).
    """

    def __init__(self, *, history=QoSHistoryPolicy.KEEP_LAST, depth=10,
                 reliability=QoSReliabilityPolicy.RELIABLE,
                 durability=QoSDurabilityPolicy.VOLATILE, lifespan=None, deadline=None,
                 liveliness=QoSLivelinessPolicy.AUTOMATIC, liveliness_lease_duration=None,
                 avoid_ros_namespace_conventions=False):
        self.history = QoSHistoryPolicy(history)
        self.depth = int(depth)
        self.reliability = QoSReliabilityPolicy(reliability)
        self.durability = QoSDurabilityPolicy(durability)
        self.lifespan = lifespan
        self.deadline = deadline
        self.liveliness = QoSLivelinessPolicy(liveliness)
        self.liveliness_lease_duration = liveliness_lease_duration
        self.avoid_ros_namespace_conventions = bool(avoid_ros_namespace_conventions)
        if self.history == QoSHistoryPolicy.KEEP_LAST and self.depth < 1:
            raise ValueError("a KEEP_LAST profile needs depth >= 1 (got %d)" % self.depth)
        if self.depth < 0:
            raise ValueError("depth cannot be negative (got %d)" % self.depth)

    def to_rcl_qos(self):
        """The astra_rcl_qos_t value of this profile (what the C ABI takes)."""
        return rcl.Qos(
            depth=self.depth,
            history=_policy(_HISTORY, self.history, "history", QoSHistoryPolicy),
            reliability=_policy(_RELIABILITY, self.reliability, "reliability",
                                QoSReliabilityPolicy),
            durability=_policy(_DURABILITY, self.durability, "durability", QoSDurabilityPolicy),
            deadline_ns=_duration_ns(self.deadline, "deadline"),
            lifespan_ns=_duration_ns(self.lifespan, "lifespan"),
            liveliness=_policy(_LIVELINESS, self.liveliness, "liveliness", QoSLivelinessPolicy),
            liveliness_lease_ns=_duration_ns(self.liveliness_lease_duration,
                                             "liveliness_lease_duration"))

    def __repr__(self):
        return ("QoSProfile(history=%s, depth=%d, reliability=%s, durability=%s, "
                "liveliness=%s)" % (self.history.name, self.depth, self.reliability.name,
                                    self.durability.name, self.liveliness.name))


def _profile_from(value):
    """A profile from a QoSProfile, an integer depth or None.

    An integer is the rclpy convenience overload: create_publisher(msg, topic, 10) means
    a default profile of depth 10 (docs/design/astra_rclpy.md section 4).
    """
    if value is None:
        return QoSProfile()
    if isinstance(value, QoSProfile):
        return value
    if isinstance(value, bool) or not isinstance(value, int):
        raise TypeError("a QoS argument takes a QoSProfile or an integer depth, got %r"
                        % type(value).__name__)
    return QoSProfile(depth=value)


#: The default profile: keep-last 10, reliable, volatile, automatic liveliness.
qos_profile_default = QoSProfile()

#: What a sensor stream subscribes with: best effort, a short queue.
qos_profile_sensor_data = QoSProfile(depth=5, reliability=QoSReliabilityPolicy.BEST_EFFORT)

#: The profile the C ABI itself calls the default (astra_rcl_qos_default()).
qos_profile_system_default = QoSProfile(depth=10)
