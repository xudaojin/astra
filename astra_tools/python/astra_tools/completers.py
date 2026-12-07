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
"""The candidates a shell offers: topic names and node names.

Two entry points call the callables below and neither owns a second implementation:
the hidden astra __complete command, which the bundled completion script runs
(docs/06-install-layout.md section 5), and argcomplete, whose action.completer hook
is the same protocol -- the action carries the callable, argcomplete calls it with
the word being typed and the options parsed so far. So the two shell paths cannot
offer different names.

Both are silent on failure and bounded in time. A tab that waits seconds, prints a
warning or fails is worse than a tab that offers nothing: a query that fails, times
out or finds an empty domain answers with an empty list, and the terminal stays
responsive.

The names come from the daemon when one answers (daemon.py): its graph cache answers a
burst of tabs without touching DDS, and its resident heartbeat table makes node names as
reliable as topic names -- the 1 Hz window that a fresh process has to catch is gone
(docs/design/astra_tools.md section 3.8). No daemon, no problem: the query then opens
the domain here, exactly as before.
"""

import os
import time

import astra_rclpy as astra

from . import daemon
from . import toolkit

#: The longest one completion query may take, opening and closing the domain
#: included. Discovery that has not answered by then is not offered: a tab that waits
#: is worse than a tab that offers nothing, and the whole process stays below half a
#: second.
BUDGET_MS = 250

#: The largest budget a user may ask for through the environment. A value outside
#: (0, MAXIMUM_BUDGET_MS] is a typo, and a typo must not turn a tab into a hang, so it
#: is ignored and the default applies -- silently, like every other completion failure.
MAXIMUM_BUDGET_MS = 5000

#: The variable that raises the budget (docs/06-install-layout.md section 5.1). Node
#: names come from a 1 Hz heartbeat, so the default window often misses them; a user
#: who wants them reliably asks for about one heartbeat period instead.
BUDGET_ENV = "ASTRA_COMPLETE_BUDGET_MS"

#: How often a query re-reads the graph while the budget lasts.
_POLL_MS = 50


def budget_ms():
    """The budget of one completion query: the default, or what the user asked for."""
    text = os.environ.get(BUDGET_ENV)
    if text is None:
        return BUDGET_MS
    try:
        value = int(text, 10)
    except ValueError:
        return BUDGET_MS
    if value <= 0 or value > MAXIMUM_BUDGET_MS:
        return BUDGET_MS
    return value


def _domain_id(parsed_args):
    """The domain the command line asked for; 0 when it named none."""
    try:
        return int(getattr(parsed_args, "domain_id", 0))
    except (TypeError, ValueError):
        return 0


def _backend(parsed_args):
    return getattr(parsed_args, "backend", None)


class _NameCompleter(object):
    """The shape both callers use: completer(prefix, parsed_args, **kwargs)."""

    def __call__(self, prefix, parsed_args=None, **kwargs):
        del kwargs  # argcomplete passes more; a name source needs none of it
        try:
            names = self.names(parsed_args)
        except Exception:  # a tab never reports: any failure is an empty answer
            return []
        prefix = prefix or ""
        return [name for name in names if name.startswith(prefix)]

    def names(self, parsed_args):
        """Every name this completer offers, unfiltered."""
        raise NotImplementedError


def _session(parsed_args, deadline):
    """The daemon a tab may ask, or None when the graph has to be read here.

    quiet: a tab prints nothing, not even why the daemon was skipped; the timeout is the
    rest of the budget, so a daemon that stops answering cannot hold the terminal
    (docs/design/astra_tools.md section 3.8.4).
    """
    return daemon.session(parsed_args, quiet=True,
                          timeout_ms=max(1, deadline - toolkit.now_ms()))


class TopicNameCompleter(_NameCompleter):
    """The topics of the domain: the daemon's cache first, the graph itself second."""

    def names(self, parsed_args):
        # The budget covers the whole query, opening the domain included: what is
        # left after that is the time the graph has to answer.
        deadline = toolkit.now_ms() + budget_ms()
        session = _session(parsed_args, deadline)
        if session is not None:
            topics = session.topics()
            if topics is not None:
                return sorted({topic.name for topic in topics})
        # A viewer must not broadcast on the channel it reads (design section 3.5).
        astra.rcl.suppress_graph_discovery()
        context = astra.Context(domain_id=_domain_id(parsed_args),
                                backend=_backend(parsed_args))
        try:
            node = context.create_node("astra_tools_complete")
            while True:
                names = sorted({name for name, _ in node.get_topic_names_and_types()})
                if names or toolkit.now_ms() >= deadline:
                    return names
                time.sleep(_POLL_MS / 1000.0)
        finally:
            context.shutdown()


class NodeNameCompleter(_NameCompleter):
    """The nodes of the domain, from the /astra/discovery_info heartbeat.

    A node broadcasts its identity once a second, so a process that listens for 250 ms
    offers the nodes whose heartbeat happened to arrive in that window -- there is no
    other source of node names: the DDS graph carries none (design section 3.2). The
    daemon listens all the time and keeps a five second table, so the same tab answers
    every time; a direct read still trades the wait for reliability through
    ASTRA_COMPLETE_BUDGET_MS (docs/06-install-layout.md 5.1).
    """

    def names(self, parsed_args):
        deadline = toolkit.now_ms() + budget_ms()
        session = _session(parsed_args, deadline)
        if session is not None:
            nodes = session.nodes()
            if nodes is not None:
                return sorted({node.name for node in nodes})
        astra.rcl.suppress_graph_discovery()
        context = astra.Context(domain_id=_domain_id(parsed_args),
                                backend=_backend(parsed_args))
        try:
            remaining = max(0, deadline - toolkit.now_ms())
            return sorted({node.name
                           for node in toolkit.collect_nodes(context, remaining)})
        finally:
            context.shutdown()


def topic_names(action):
    """Let the action complete the topic names of the domain (argcomplete's hook).

    The attribute is inert without argcomplete; astra __complete reads it back, so a
    parser declares its candidates once and both shell paths use that one fact.
    """
    action.completer = TopicNameCompleter()
    return action


def node_names(action):
    """Let the action complete the node names of the domain."""
    action.completer = NodeNameCompleter()
    return action
