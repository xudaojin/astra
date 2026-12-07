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

"""The executors: what turns a wait into callbacks (docs/design/astra_rclpy.md §7).

The model is rclpy's and so is the shape -- Executor, SingleThreadedExecutor,
MultiThreadedExecutor, add_node(), spin(), spin_once() -- because the two differ only
in the middleware under them, not in how a program is written.

One period of an executor is:

  1. a timer that is already due runs (astra_rcl_timer_is_ready / _call);
  2. otherwise the executor waits for a subscription with astra_rcl_wait, using the
     nearest timer deadline as its timeout, so a timer only node sleeps instead of
     spinning;
  3. a subscription that reported a sample runs its callback with the decoded message.

Timers are not wait set entities in the astra_rcl ABI (astra_rcl_wait_set_init takes
subscriptions and guard conditions only), which is why the timeout of step 2 is
computed from them. A subscription without a callback is never consumed here: it is
polled through Subscription.take(), which is what a tool wants (section 4).

Threading (section 7): the astra_rcl handles are not safe for two concurrent calls
into the same wait set, so collection -- wait, take, timer bookkeeping -- runs under
one lock, while the *callbacks* run outside it. In CPython the GIL already serializes
bytecode, so a MultiThreadedExecutor does not make a CPU bound callback faster; it
lets a callback that blocks (a file, a socket, a long C call that releases the GIL)
overlap with another. Callbacks therefore observe the GIL rule, not a stronger one,
and two callbacks of the same subscription never run at the same time: one sample is
taken by exactly one thread.
"""

import enum
import threading
import time

from . import rcl as _rcl

__all__ = [
    "ExitCode",
    "Executor",
    "SingleThreadedExecutor",
    "MultiThreadedExecutor",
    "spin",
    "spin_once",
]


class ExitCode(enum.IntEnum):
    """What one executor period did."""

    #: A callback ran (or a sample was dispatched).
    OK = 0
    #: The context is shut down or the executor was stopped; nothing runs any more.
    ERROR = 1
    #: Nothing was ready before the timeout expired.
    TIMEOUT = 2


#: Sentinel of _collect(): the executor may not run anything any more.
_STOPPED = object()

#: One wait slice: 100 ms. A blocking wait is cut into slices, so a shutdown is
#: observed within one of them (this ABI has no guard condition attached here).
_WAIT_SLICE_NS = 100000000


class Executor(object):
    """The base executor: a set of nodes, one wait set and the dispatch loop.

    A caller that wants callbacks adds nodes and calls spin(); a caller that wants one
    period -- a test, a program with its own main loop -- calls spin_once() and reads
    the ExitCode.
    """

    def __init__(self, context=None):
        self._context = context
        self._nodes = []
        self._wait_set = None
        self._entities = []
        self._lock = threading.RLock()
        self._stopped = False

    # -- nodes ------------------------------------------------------------

    def add_node(self, node):
        """Watch the entities of node from now on."""
        with self._lock:
            if node not in self._nodes:
                if self._context is None:
                    self._context = node.context
                self._nodes.append(node)
                self._drop_wait_set()
        return node

    def remove_node(self, node):
        """Stop watching the entities of node (idempotent)."""
        with self._lock:
            if node in self._nodes:
                self._nodes.remove(node)
                self._drop_wait_set()

    @property
    def nodes(self):
        return list(self._nodes)

    @property
    def context(self):
        return self._context

    # -- lifetime ---------------------------------------------------------

    def shutdown(self, timeout_sec=None):
        """Stop the loop; a spin() in another thread returns (idempotent).

        timeout_sec is accepted for rclpy compatibility and ignored: astra_rcl's wait
        is bounded by the timeout the loop passed, so a shutdown is observed at the
        next period (section 7).
        """
        del timeout_sec
        with self._lock:
            self._stopped = True
            self._drop_wait_set()

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.shutdown()
        return False

    # -- the loop ---------------------------------------------------------

    def spin_once(self, timeout_sec=None):
        """Run at most one callback, waiting up to timeout_sec (None: until work).

        Returns ExitCode.OK when a callback ran, ExitCode.TIMEOUT when the timeout
        expired first and ExitCode.ERROR when the executor was stopped or the context
        is gone.
        """
        work = self._collect(timeout_sec)
        if work is None:
            return ExitCode.TIMEOUT
        if work is _STOPPED:
            return ExitCode.ERROR
        kind, item = work
        if kind == "timer":
            item.call()
        else:
            subscription, message = item
            subscription.callback(message)
        return ExitCode.OK

    def spin(self):
        """Run callbacks until shutdown() or the context is shut down.

        A Ctrl-C (KeyboardInterrupt) ends the loop as well; the executor stays usable,
        so a caller may spin again or release its nodes afterwards.
        """
        try:
            while self.spin_once(None) != ExitCode.ERROR:
                pass
        except KeyboardInterrupt:  # pragma: no cover - interactive only
            pass

    def spin_until(self, predicate, timeout_sec=None):
        """Spin until predicate() is true or timeout_sec passed; True when it became true."""
        deadline = None if timeout_sec is None else time.monotonic() + timeout_sec
        while not predicate():
            if deadline is not None:
                left = deadline - time.monotonic()
                if left <= 0:
                    return False
                code = self.spin_once(left)
            else:
                code = self.spin_once(None)
            if code == ExitCode.ERROR:
                return predicate()
        return True

    # -- collection -------------------------------------------------------

    def _collect(self, timeout_sec):
        """Wait for work and return it: ("timer", timer), ("subscription", (sub, msg)).

        Runs under the executor lock; returns None on timeout and _STOPPED when nothing
        may run any more. The callback itself runs outside the lock (spin_once).

        A wait never blocks for longer than one slice (_WAIT_SLICE_NS): the ABI offers
        no guard condition on a subscription wait, so a shutdown is observable only at
        the next period, and a test that stops an executor must not wait forever for a
        sample that never comes (section 7).
        """
        deadline = None if timeout_sec is None else time.monotonic() + timeout_sec
        while True:
            with self._lock:
                if self._stopped:
                    return _STOPPED
                if not self._nodes or self._context is None or not self._context.ok:
                    return _STOPPED
                due = self._due_timer()
                if due is not None:
                    return ("timer", due)

                budget_ns = self._budget_ns(deadline)
                if budget_ns is None:
                    return None  # the caller's deadline passed with nothing ready
                wait_set = self._ensure_wait_set()
                if wait_set is None:
                    # No subscription: sleep until the nearest timer is due.
                    self._sleep(budget_ns)
                    due = self._due_timer()
                    if due is not None:
                        return ("timer", due)
                elif wait_set.wait(budget_ns):
                    work = self._take_one()
                    if work is not None:
                        return work
            if deadline is not None and time.monotonic() >= deadline:
                return None

    def _take_one(self):
        """Take one sample of a subscription that has a callback."""
        for node in self._nodes:
            for subscription in node.subscriptions:
                if subscription.callback is None or subscription._destroyed:
                    continue
                sample = subscription.take_serialized()
                if sample is None:
                    continue
                return ("subscription",
                        (subscription, subscription.message_type.decode(sample.payload)))
        return None

    def _due_timer(self):
        """The first timer whose deadline passed, or None."""
        for node in self._nodes:
            for timer in node.timers:
                if not timer._destroyed and timer.is_ready():
                    return timer
        return None

    def _budget_ns(self, deadline):
        """One wait slice: bounded by the deadline, the nearest timer and the slice cap.

        None means the caller's deadline already passed, so the period is over.
        """
        budget = _WAIT_SLICE_NS
        if deadline is not None:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return None
            budget = min(budget, max(0, int(remaining * 1000000000)))
        for node in self._nodes:
            for timer in node.timers:
                if timer._destroyed:
                    continue
                left = timer.time_until_next()
                if left >= 0:
                    budget = min(budget, left)
        return budget

    @staticmethod
    def _sleep(timeout_ns):
        """Sleep for timeout_ns (0 is legal: the caller wants a poll)."""
        if timeout_ns > 0:
            time.sleep(timeout_ns / 1000000000.0)

    # -- the wait set -----------------------------------------------------

    def _ensure_wait_set(self):
        """The wait set of the watched subscriptions, or None when there is none.

        Rebuilt whenever the watched set changed (add/remove node, shutdown): the C
        wait set is created with a fixed capacity and registering the same reader in two
        wait sets is not something astra_rcl promises (section 6).
        """
        subscriptions = [subscription for node in self._nodes
                         for subscription in node.subscriptions
                         if not subscription._destroyed]
        if not subscriptions:
            self._drop_wait_set()
            return None
        if self._wait_set is not None and len(subscriptions) == len(self._entities):
            # Identity, not equality: a destroyed subscription must never be left behind
            # in the C wait set while a live one takes its place.
            if all(new is watched for new, watched in zip(subscriptions, self._entities)):
                return self._wait_set
        self._drop_wait_set()
        wait_set = _rcl.WaitSet(self._context._rcl_context, max(len(subscriptions), 1))
        for subscription in subscriptions:
            wait_set.add_subscription(subscription._rcl_subscription)
        self._wait_set = wait_set
        self._entities = subscriptions
        return self._wait_set

    def _drop_wait_set(self):
        if self._wait_set is not None:
            self._wait_set.fini()
            self._wait_set = None
        self._entities = []


class SingleThreadedExecutor(Executor):
    """The default executor: one thread, one callback at a time."""


class MultiThreadedExecutor(Executor):
    """An executor whose callbacks may overlap in several worker threads.

    spin() starts number_of_threads workers and joins them; collection is serialized by
    the executor lock, so two threads never touch the wait set at the same time, and a
    sample is taken by exactly one of them. What the threads buy is overlap of callbacks
    that block, not throughput of pure Python code (the GIL serializes that, section 7).
    """

    def __init__(self, context=None, number_of_threads=4):
        super().__init__(context)
        self.number_of_threads = max(1, int(number_of_threads))
        self._workers = []

    @property
    def threads(self):
        return list(self._workers)

    def spin(self):
        """Start the workers and join them; returns when shutdown() was called."""
        self._workers = []
        for _ in range(self.number_of_threads):
            worker = threading.Thread(target=self._worker, daemon=True)
            worker.start()
            self._workers.append(worker)
        for worker in self._workers:
            worker.join()
        self._workers = []

    def _worker(self):
        while True:
            with self._lock:
                if self._stopped:
                    return
            code = self.spin_once(None)
            if code == ExitCode.ERROR:
                return

    def shutdown(self, timeout_sec=None):
        """Stop every worker and wait up to timeout_sec for them."""
        super().shutdown()
        for worker in list(self._workers):
            worker.join(0.1 if timeout_sec is None else timeout_sec)


def spin(node):
    """Run the callbacks of node until the process is stopped (rclpy.spin(node))."""
    executor = SingleThreadedExecutor(node.context)
    executor.add_node(node)
    try:
        executor.spin()
    finally:
        executor.shutdown()


def spin_once(node, timeout_sec=None):
    """Run one callback of node, waiting up to timeout_sec; returns an ExitCode."""
    executor = SingleThreadedExecutor(node.context)
    executor.add_node(node)
    try:
        return executor.spin_once(timeout_sec)
    finally:
        executor.shutdown()
