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

"""Context, Node, Publisher, Subscription and Timer against a real middleware.

Every case runs over the backend plugin astra_rcl loads (ASTRA_RMW_LIBRARY_DIR points at
the build tree), i.e. through rmw and a real DDS participant: there is no test double of
the C ABI anywhere in this file (docs/design/astra_rclpy.md section 8).

The three groups are the ones a binding can get wrong without noticing: does a sample
really travel (publish, callback, timer), do the graph queries answer about this domain,
and are the error paths errors instead of silence.
"""

import os
import sys
import time
import unittest

import astra_rclpy as astra
from astra_rclpy import qos as astra_qos


def _add_messages_to_path():
    directory = os.environ.get("ASTRA_RCLPY_MESSAGES")
    if directory and directory not in sys.path:
        sys.path.insert(0, directory)


_add_messages_to_path()

try:
    import rclpy_codec
except ImportError:  # pragma: no cover - only without a build tree
    rclpy_codec = None

#: The domain every case uses. astra_rcl keeps one participant per process (one domain
#: per backend), so the cases share the domain and separate themselves by topic name.
TEST_DOMAIN = int(os.environ.get("ASTRA_RCLPY_TEST_DOMAIN", "71"))

#: The next free topic suffix, so two cases never see each other's topics.
_TopicAllocator = {"next": 0}


def next_suffix():
    _TopicAllocator["next"] += 1
    return _TopicAllocator["next"]


def wait_until(predicate, timeout=10.0, period=0.02):
    """Poll predicate() until it is true; returns the last value."""
    deadline = time.monotonic() + timeout
    value = predicate()
    while not value and time.monotonic() < deadline:
        time.sleep(period)
        value = predicate()
    return value


@unittest.skipIf(rclpy_codec is None, "the generated rclpy_codec module is not on the path")
class MiddlewareTestCase(unittest.TestCase):
    """A fresh context, node and executor per case, released in tearDown."""

    def setUp(self):
        self.context = astra.Context(domain_id=TEST_DOMAIN, backend="fastrtps")
        self.addCleanup(self._release)
        self.node = self.context.create_node("rclpy_test")
        self.executor = astra.SingleThreadedExecutor(self.context)
        self.executor.add_node(self.node)

    def _release(self):
        self.executor.shutdown()
        for node in list(self.context._nodes):
            node.destroy_node()
        self.context.shutdown()

    def make_topic(self, suffix):
        return "/astra_rclpy/%s_%d" % (suffix, next_suffix())


class RoundTripTest(MiddlewareTestCase):

    def test_a_published_message_is_taken_back(self):
        topic = self.make_topic("take")
        publisher = self.node.create_publisher(rclpy_codec.Sample, topic, 10)
        subscription = self.node.create_subscription(rclpy_codec.Sample, topic, None, 10)
        message = rclpy_codec.Sample(text="take", count=7, values=[1.0])

        received = []
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline and not received:
            publisher.publish(message)
            taken = subscription.take()
            if taken is not None:
                received.append(taken)
            time.sleep(0.05)
        self.assertTrue(received, "the message never arrived on '%s'" % topic)
        self.assertEqual(message, received[0])

    def test_a_callback_receives_the_decoded_message(self):
        topic = self.make_topic("callback")
        publisher = self.node.create_publisher(rclpy_codec.Sample, topic, 10)
        received = []
        self.node.create_subscription(rclpy_codec.Sample, topic, received.append, 10)
        message = rclpy_codec.Sample(text="callback", count=3)

        # Publish until the executor dispatched one sample: discovery needs a moment, and
        # nothing is delivered without a period of the executor.
        deadline = time.monotonic() + 15
        while not received and time.monotonic() < deadline:
            publisher.publish(message)
            self.executor.spin_once(0.2)
        self.assertTrue(received, "the callback never ran; no sample reached subscription")
        self.assertEqual("callback", received[0].text)
        self.assertIsInstance(received[0], rclpy_codec.Sample)

    def test_a_timer_fires_repeatedly(self):
        ticks = []
        self.node.create_timer(0.05, lambda: ticks.append(time.monotonic()))
        self.assertTrue(self.executor.spin_until(lambda: len(ticks) >= 3, timeout_sec=10),
                        "the timer did not fire three times")
        self.assertLessEqual(ticks[0], ticks[1])
        self.assertLessEqual(ticks[1], ticks[2])

    def test_take_returns_none_on_an_empty_queue(self):
        topic = self.make_topic("empty")
        subscription = self.node.create_subscription(rclpy_codec.Sample, topic, None, 10)
        self.assertIsNone(subscription.take())
        self.assertIsNone(subscription.take_serialized())


class GenericSubscriptionTest(MiddlewareTestCase):
    """A reader created from a type identity instead of a message class (section 4.1)."""

    def _publish_until_taken(self, publish, take, timeout=15.0):
        """Publish and poll until take() answers a sample; None when the deadline passed."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            publish()
            sample = take()
            if sample is not None:
                return sample
            time.sleep(0.02)
        return None

    def test_bytes_arrive_without_a_message_class(self):
        topic = self.make_topic("generic")
        publisher = self.node.create_publisher(rclpy_codec.Sample, topic, 10)
        subscription = self.node.create_generic_subscription(
            topic, rclpy_codec.Sample.__astra_type_name__,
            rclpy_codec.Sample.__astra_schema_hash__, 10)
        message = rclpy_codec.Sample(text="generic", count=5, values=[2.0])

        sample = self._publish_until_taken(lambda: publisher.publish(message),
                                           subscription.take_serialized)
        self.assertIsNotNone(sample, "the bytes never arrived on '%s'" % topic)
        self.assertEqual(message.encode(), sample.payload)
        self.assertEqual(rclpy_codec.Sample.__astra_type_name__, sample.type_name)
        self.assertEqual(rclpy_codec.Sample.__astra_schema_hash__, sample.schema_hash)

        # The tool path: no instance, so the payload is decoded against the schema of the
        # type (the table the generated module carries) instead of against the class.
        decoded = astra.codec.decode_payload(sample.payload, sample.type_name,
                                             rclpy_codec.__astra_types__.__getitem__)
        self.assertEqual(message.to_dict(), decoded)

    def test_a_sample_of_another_schema_hash_is_dropped_by_the_type_guard(self):
        topic = self.make_topic("generic_guard")
        publisher = self.node.create_publisher(rclpy_codec.Sample, topic, 10)
        matched = self.node.create_generic_subscription(
            topic, rclpy_codec.Sample.__astra_type_name__,
            rclpy_codec.Sample.__astra_schema_hash__, 10)
        # The same type name with another schema hash is another type identity: the rcl
        # type guard drops its samples, exactly like a sample of another class.
        foreign = self.node.create_generic_subscription(
            topic, rclpy_codec.Sample.__astra_type_name__,
            "0123456789abcdef0123456789abcdef", 10)
        message = rclpy_codec.Sample(text="guarded", count=1)

        sample = self._publish_until_taken(lambda: publisher.publish(message),
                                           matched.take_serialized)
        self.assertIsNotNone(sample, "the matched reader received nothing on '%s'" % topic)
        deadline = time.monotonic() + 2.0
        rounds = 0
        while time.monotonic() < deadline:
            publisher.publish(message)
            self.assertIsNone(foreign.take_serialized(),
                              "a sample of another schema hash reached a generic reader")
            rounds += 1
            time.sleep(0.02)
        self.assertGreater(rounds, 1)

    def test_an_unusable_type_identity_is_refused(self):
        topic = self.make_topic("generic_bad")
        type_name = rclpy_codec.Sample.__astra_type_name__
        schema_hash = rclpy_codec.Sample.__astra_schema_hash__
        with self.assertRaises(ValueError):
            self.node.create_generic_subscription(topic, "", schema_hash, 10)
        with self.assertRaises(ValueError):
            self.node.create_generic_subscription(topic, type_name, "not-a-schema-hash", 10)
        subscription = self.node.create_generic_subscription(
            topic, rclpy_codec.Sample.__astra_type_name__,
            rclpy_codec.Sample.__astra_schema_hash__, 10)
        self.assertIsNone(subscription.message_type)
        with self.assertRaises(astra.UnsupportedApi):
            subscription.take()


class GraphQueryTest(MiddlewareTestCase):

    def test_the_node_sees_its_own_topic(self):
        topic = self.make_topic("graph")
        publisher = self.node.create_publisher(rclpy_codec.Sample, topic, 10)
        self.node.create_subscription(rclpy_codec.Sample, topic, None, 10)

        self.assertTrue(wait_until(lambda: topic in dict(self.node.get_topic_names_and_types()),
                                   timeout=15),
                        "the topic of this node is not in the graph")
        types = dict(self.node.get_topic_names_and_types())[topic]
        self.assertEqual(["astra::rclpy::test::Sample"], types)

        # The rclpy shaped query and the low level one answer from the same call.
        self.assertTrue(wait_until(lambda: self.node.count_publishers(topic) == 1, timeout=15))
        self.assertEqual(1, self.node.count_subscribers(topic))
        self.assertEqual((1, 1), self.context.count_endpoints(topic))
        self.assertEqual([], self.node.get_publishers_info_by_topic("/astra_rclpy/no_such_topic"))
        self.assertGreaterEqual(publisher.get_matched_subscriptions(), 0)

    def test_the_endpoint_info_names_the_type_and_the_direction(self):
        topic = self.make_topic("endpoint")
        self.node.create_publisher(rclpy_codec.Sample, topic, 10)
        self.node.create_subscription(rclpy_codec.Sample, topic, None, 10)
        self.assertTrue(wait_until(lambda: self.node.get_publishers_info_by_topic(topic),
                                   timeout=15))
        publishers = self.node.get_publishers_info_by_topic(topic)
        subscriptions = self.node.get_subscriptions_info_by_topic(topic)
        self.assertEqual(1, len(publishers))
        self.assertEqual(1, len(subscriptions))
        self.assertEqual("astra::rclpy::test::Sample", publishers[0].topic_type)
        self.assertEqual(rclpy_codec.Sample.__astra_schema_hash__, publishers[0].schema_hash)

    def test_a_query_the_abi_cannot_answer_raises(self):
        with self.assertRaises(astra.UnsupportedApi):
            self.node.get_node_names_and_namespaces()
        with self.assertRaises(astra.UnsupportedApi):
            self.node.get_topic_names_and_types_by_node("/", "whatever")


class ErrorPathTest(MiddlewareTestCase):

    def test_an_invalid_topic_is_refused(self):
        with self.assertRaises(astra.RclError) as raised:
            self.node.create_publisher(rclpy_codec.Sample, "", 10)
        self.assertEqual(astra.rcl.RET_INVALID_ARGUMENT, raised.exception.code)
        self.assertIn("topic", raised.exception.message)

    def test_a_message_class_and_its_schema_must_agree(self):
        class Mismatched(astra.Message):
            __astra_type_name__ = "astra::rclpy::test::Sample"
            __astra_schema_hash__ = "0123456789abcdef0123456789abcdef"
            __astra_schema__ = {"schema_version": 1, "type_name": "astra::rclpy::test::Other",
                                "fields": []}

        with self.assertRaises(ValueError) as raised:
            self.node.create_publisher(Mismatched, "/astra_rclpy/mismatch", 10)
        self.assertIn("disagree", str(raised.exception))

    def test_a_class_without_a_valid_schema_hash_is_refused(self):
        class NoHash(astra.Message):
            __astra_type_name__ = "astra::rclpy::test::NoHash"
            __astra_schema_hash__ = "not-a-hash"
            __astra_schema__ = {"schema_version": 1, "type_name": "astra::rclpy::test::NoHash",
                                "fields": []}

        with self.assertRaises(ValueError) as raised:
            self.node.create_publisher(NoHash, "/astra_rclpy/nohash", 10)
        self.assertIn("32", str(raised.exception))

    def test_publishing_another_message_class_is_refused(self):
        publisher = self.node.create_publisher(rclpy_codec.Sample, self.make_topic("wrong"), 10)
        with self.assertRaises(TypeError):
            publisher.publish(rclpy_codec.Device(model="sda", cores=1, usage=0.0))

    def test_a_shut_down_context_refuses_to_be_used(self):
        context = astra.Context(domain_id=TEST_DOMAIN, backend="fastrtps")
        node = context.create_node("doomed")
        node.destroy_node()
        context.shutdown()
        self.assertFalse(context.ok)
        context.shutdown()  # idempotent
        self.assertFalse(context.valid)
        with self.assertRaises(astra.RclError):
            astra.Node(context, "late")
        with self.assertRaises(astra.RclError):
            context.create_node("later")


class LifecycleTest(MiddlewareTestCase):

    def test_every_destroy_is_idempotent(self):
        publisher = self.node.create_publisher(rclpy_codec.Sample, self.make_topic("life"), 10)
        publisher.destroy()
        publisher.destroy()
        subscription = self.node.create_subscription(rclpy_codec.Sample,
                                                     self.make_topic("life2"), None, 10)
        subscription.destroy()
        subscription.destroy()
        timer = self.node.create_timer(0.05, None)
        timer.destroy()
        timer.destroy()
        self.node.destroy_node()
        self.node.destroy_node()

    def test_the_context_manager_releases_the_context(self):
        with astra.Context(domain_id=TEST_DOMAIN, backend="fastrtps") as context:
            with context.create_node("scoped") as node:
                self.assertEqual("scoped", node.name)
            self.assertEqual([], context._nodes)
        self.assertFalse(context.ok)

    def test_the_module_level_api_owns_one_default_context(self):
        self.assertFalse(astra.ok(), "no default context before init()")
        context = astra.init(domain_id=TEST_DOMAIN, backend="fastrtps")
        self.assertTrue(astra.ok())
        self.assertIs(context, astra.init(), "init() twice returns the same context")
        node = astra.create_node("default_node")
        self.assertEqual("default_node", node.name)
        node.destroy_node()
        astra.shutdown()
        self.assertFalse(astra.ok())
        astra.shutdown()  # idempotent
        with self.assertRaises(RuntimeError):
            astra.create_node("no_context")

    def test_a_qos_profile_is_carried_to_the_abi(self):
        profile = astra.QoSProfile(depth=5,
                                   reliability=astra.QoSReliabilityPolicy.BEST_EFFORT,
                                   durability=astra.QoSDurabilityPolicy.TRANSIENT_LOCAL)
        publisher = self.node.create_publisher(rclpy_codec.Sample,
                                               self.make_topic("qos"), profile)
        self.assertEqual(5, publisher.qos_profile.depth)
        self.assertEqual(astra.qos_profile_default.depth, astra.QoSProfile().depth)
        self.assertEqual(astra_qos.QoSReliabilityPolicy.BEST_EFFORT, profile.reliability)
        # An invalid profile is refused before the C ABI sees it.
        with self.assertRaises(ValueError):
            astra.QoSProfile(depth=0)


if __name__ == "__main__":
    unittest.main()
