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
"""The resident graph service of the tool set (docs/design/astra_tools.md section 3.8).

Every astra invocation that asks the graph opens a domain, asks, and closes it again,
and the domain -- creating and destroying the participant -- is the expensive part, not
the question: a warm tab costs 0.3 s of which the graph answers in a few milliseconds.
This module keeps one participant alive in a process of its own and answers the same
questions over a Unix domain socket, which is what ros2 does with the ros2cli daemon
(docs/design/astra_tools.md section 8).

Two halves, one protocol:

* Session -- the client: the conversation of one command with the daemon of its domain.
  It never raises for "no daemon": a missing or broken daemon is a slower answer (the
  direct path, which every command keeps), never a wrong one, and the daemon is started
  for the NEXT command instead of being waited for by this one (section 3.8.4).
* Server -- the daemon: one Context, one node, one socket, one graph cache and one
  resident node table fed by /astra/discovery_info, so a node query no longer depends
  on catching a 1 Hz heartbeat inside a 250 ms window (section 3.8.3).

The wire is one JSON object per line in each direction (section 3.8.2):

    -> {"op": "topic_names_and_types"}
    <- {"ok": true, "result": [...]}
    <- {"ok": false, "error": "<why>"}

Nothing here binds the C ABI: the daemon's Context, node and subscription are
astra_rclpy's, exactly like the direct path's (section 4.4).
"""

import errno
import fcntl
import json
import os
import select
import signal
import socket
import stat
import struct
import subprocess
import sys
import time

import astra_rclpy as astra

from . import toolkit

__all__ = [
    "DaemonError",
    "DaemonUnavailable",
    "Session",
    "CACHE_ENV",
    "CONNECT_TIMEOUT_MS",
    "DEFAULT_CACHE_MS",
    "DISABLE_ENV",
    "START_TIMEOUT_MS",
    "VERBOSE_ENV",
    "backend_name",
    "backend_option",
    "disabled",
    "domain_id",
    "exchange",
    "lock_path",
    "log_path",
    "log_tail",
    "probe",
    "serve_main",
    "session",
    "socket_path",
    "start_and_wait",
    "start_daemon",
    "stop_daemon",
    "verbose",
]

#: The variables the client and the daemon process agree on. The spawned daemon is
#: configured through them, so neither side parses a command line twice and the one
#: "astra daemon start" writes is the one the auto-start writes (section 3.8.4).
DOMAIN_ENV = "ASTRA_DAEMON_DOMAIN_ID"
BACKEND_ENV = "ASTRA_DAEMON_BACKEND"
CACHE_ENV = "ASTRA_DAEMON_CACHE_MS"
SOCKET_ENV = "ASTRA_DAEMON_SOCKET"

#: The flock a starter hands to the daemon it spawns (section 3.8.4). The lock is taken
#: before the fork and the child keeps that descriptor, so it is never free between "a
#: start began" and "the daemon holds it": a second start cannot slip in and spawn a
#: second daemon over the socket of the first.
LOCK_ENV = "ASTRA_DAEMON_LOCK_FD"

#: Set by a leading --no-daemon, or by the user: any command then answers directly.
DISABLE_ENV = "ASTRA_NO_DAEMON"

#: Set by a user who wants to see why a command answered directly. The fallback of
#: section 3.8.4 is silent by default: a slower answer is still the answer, and a tab,
#: a script or a pipeline that reads stderr must not see a diagnostic nobody asked for.
VERBOSE_ENV = "ASTRA_TOOLS_VERBOSE"

#: How long a graph answer stays valid. Two tabs of one burst see one DDS query, a
#: domain that changed is still reported inside a fifth of a second, and the window is
#: what keeps a burst of completions from touching the middleware at all (3.8.3).
DEFAULT_CACHE_MS = 150

#: The window a user may ask for: above it a tab would answer from a stale graph.
MAXIMUM_CACHE_MS = 5000

#: The connect budget of one client. A daemon that cannot be reached inside it is
#: treated as absent, which is what keeps a tab below the completion budget (3.8.4).
CONNECT_TIMEOUT_MS = 50

#: How long a request may take once the connection is up (a graph query of a large
#: domain, never a wait: the daemon does not poll on behalf of a client).
REQUEST_TIMEOUT_MS = 5000

#: How long the daemon waits for the one line of a connection before dropping it: a
#: client that connects and says nothing must not hold the loop, and a real client
#: writes its request immediately.
REQUEST_READ_TIMEOUT_MS = 1000

#: A daemon that was started less than this ago is not started a second time; the
#: window is what a burst of tabs shares, and it is why a failing start is retried
#: at most once per five seconds instead of once per tab (3.8.4).
START_WINDOW_MS = 5000

#: How long "astra daemon start" waits for the daemon it spawned to answer.
START_TIMEOUT_MS = 5000

#: How long "astra daemon stop" waits for the socket to disappear.
STOP_TIMEOUT_MS = 5000

#: How a waiting start polls the daemon it waits for: the first probe is immediate, then
#: the interval backs off to the ceiling, so a daemon that is ready in 40 ms is not polled
#: forty times and one that takes a second is not polled five times.
WAIT_FIRST_MS = 10
WAIT_MAXIMUM_MS = 100

#: The read budget of a probe inside that wait: a daemon that accepts a connection and
#: does not answer one small request inside it is not "starting", it is broken.
WAIT_PROBE_MS = 500

#: What a failed start quotes of the daemon's log: its last lines, and how much of the
#: file is read to find them (the log is bounded, a start must not read a megabyte).
LOG_TAIL_LINES = 10
LOG_TAIL_BYTES = 4096

#: One heartbeat pump per main loop iteration, and one retry this often while the
#: discovery channel is not in the graph yet (a daemon may outlive every node).
PUMP_INTERVAL_MS = 20
HEARTBEAT_RETRY_MS = 500

#: How long a fresh daemon may answer "I do not know yet" about the nodes. Until it has
#: attached to the discovery channel AND decoded one heartbeat it cannot tell an empty
#: domain from a warm one, so node queries fall back to their own read meanwhile
#: (section 3.8.3).
HEARTBEAT_GRACE_MS = 3000

#: The largest line either side accepts; a larger one is a broken peer, not a request.
MAXIMUM_REQUEST_BYTES = 65536
MAXIMUM_REPLY_BYTES = 8 * 1024 * 1024

#: The daemon log is appended to by the daemon's own stdout and stderr. It is bounded:
#: a resident process must not fill the runtime directory with a vendor warning loop.
LOG_LIMIT_BYTES = 1024 * 1024

#: The bootstrap of the daemon process. The socket it serves is its one argument: the
#: daemon is configured through its environment (serve_main, 3.8.4), but a process whose
#: command line names its socket is one ps(1) or pgrep(1) can find -- and the socket file
#: cannot answer "how many daemons serve me" when the answer is "more than one".
_BOOTSTRAP = "from astra_tools.daemon import serve_main\nraise SystemExit(serve_main())"


class DaemonUnavailable(Exception):
    """No daemon listens on the socket of this domain: the caller answers directly.

    stale marks the one case that is more than "absent": a socket file is there and
    nobody answers on it, so its daemon is gone for good and a start is not a burst but
    a restart (section 3.8.4).
    """

    def __init__(self, message, stale=False):
        super(DaemonUnavailable, self).__init__(message)
        self.stale = stale


class DaemonError(Exception):
    """A daemon answered a request with a failure, or was too slow to answer."""


# ------------------------------------------------------------------ locations

def disabled(options=None):
    """True when this invocation must query the domain itself (section 3.8.4)."""
    if getattr(options, "no_daemon", False):
        return True
    return os.environ.get(DISABLE_ENV, "").strip().lower() in ("1", "true", "yes", "on")


def verbose():
    """True when the diagnostics of a fallback should reach stderr (section 3.8.4)."""
    return os.environ.get(VERBOSE_ENV, "").strip().lower() in ("1", "true", "yes", "on")


def domain_id(options=None):
    """The domain a command asked for; 0 when it named none."""
    try:
        return int(getattr(options, "domain_id", 0))
    except (TypeError, ValueError):
        return 0


def backend_option(options=None):
    """The backend as the command line spells it: None when the rcl default applies."""
    return getattr(options, "backend", None) or None


def backend_name(options=None):
    """The backend as a name: the one the rcl default resolves to when none is given."""
    return backend_option(options) or astra.rcl.DEFAULT_BACKEND_NAME


def runtime_directory():
    """The directory the socket lives in: the user's runtime directory, else /tmp."""
    return os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "astra")


def socket_path(domain_id, backend):
    """The socket of one (domain, backend) pair (section 3.8.1).

    The path names both, so two domains or two backends never share a daemon, and it
    carries nothing secret: it is a filesystem name in a directory only this user may
    enter, and the socket itself is created 0600.
    """
    override = os.environ.get(SOCKET_ENV)
    if override:
        return override
    return os.path.join(runtime_directory(),
                        "daemon-%d-%s.sock" % (int(domain_id), _file_safe(backend)))


def lock_path(path):
    """The lock of one socket: it serializes the starts and lives as long as a daemon."""
    return path + ".lock"


def log_path(path):
    """Where the spawned daemon's stdout and stderr go (its own diagnostics)."""
    return path[:-len(".sock")] + ".log" if path.endswith(".sock") else path + ".log"


def _file_safe(text):
    """A backend name as a file name piece: no separator, no relative path."""
    name = text or astra.rcl.DEFAULT_BACKEND_NAME
    safe = "".join(character if (character.isalnum() or character in "._-") else "_"
                   for character in name)
    return safe if safe not in ("", ".", "..") else "default"


def _make_directory(directory):
    """Create the runtime directory private to this user (0700); existing is fine."""
    try:
        os.makedirs(directory, mode=0o700)
    except OSError as failure:
        if failure.errno != errno.EEXIST:
            raise
    try:
        if stat.S_IMODE(os.stat(directory).st_mode) & 0o077:
            os.chmod(directory, 0o700)
    except OSError:
        pass


# ---------------------------------------------------------------------- wire

def _read_line(connection, limit):
    """One line of a peer, without a trailing newline; raises on a broken peer."""
    buffer = bytearray()
    while True:
        chunk = connection.recv(4096)
        if not chunk:
            if not buffer:
                raise DaemonUnavailable("the peer closed the connection without a line")
            break
        buffer.extend(chunk)
        if b"\n" in chunk:
            break
        if len(buffer) > limit:
            raise DaemonError("the peer sent more than %d bytes on one line" % limit)
    return bytes(buffer).split(b"\n", 1)[0]


def _remove_stale_socket(path):
    """Unlink a socket file this user owns that no daemon answers on any more."""
    try:
        info = os.stat(path)
    except OSError:
        return
    if not stat.S_ISSOCK(info.st_mode) or info.st_uid != os.getuid():
        return
    try:
        os.unlink(path)
    except OSError:
        pass


def _exchange(path, request, timeout_ms):
    """One request/response round trip; returns the result of an ok answer."""
    try:
        info = os.stat(path)
    except FileNotFoundError:
        raise DaemonUnavailable("no socket at %s" % path)
    except OSError as failure:
        raise DaemonUnavailable("cannot look at %s: %s" % (path, failure.strerror or failure))
    if not stat.S_ISSOCK(info.st_mode):
        raise DaemonUnavailable("%s is not a socket" % path)
    if info.st_uid != os.getuid():
        # The kernel already refuses this connect; saying so beats an errno.
        raise DaemonUnavailable("%s belongs to uid %d, not to this user" % (path, info.st_uid))

    payload = (json.dumps(request) + "\n").encode("utf-8")
    connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        connection.settimeout(CONNECT_TIMEOUT_MS / 1000.0)
        try:
            connection.connect(path)
        except FileNotFoundError:
            raise DaemonUnavailable("no socket at %s" % path)
        except ConnectionRefusedError:
            _remove_stale_socket(path)
            raise DaemonUnavailable("no process listens on %s" % path, stale=True)
        except socket.timeout:
            raise DaemonUnavailable("connecting to %s took longer than %d ms"
                                    % (path, CONNECT_TIMEOUT_MS))
        except PermissionError:
            raise DaemonUnavailable("%s refuses this user" % path)
        except OSError as failure:
            raise DaemonUnavailable("cannot connect to %s: %s"
                                    % (path, failure.strerror or failure))
        connection.settimeout(max(1, timeout_ms) / 1000.0)
        try:
            connection.sendall(payload)
            line = _read_line(connection, MAXIMUM_REPLY_BYTES)
        except socket.timeout:
            raise DaemonError("the daemon did not answer within %d ms" % timeout_ms)
        except (BrokenPipeError, ConnectionResetError):
            raise DaemonUnavailable("the daemon closed the connection")
    finally:
        connection.close()

    try:
        document = json.loads(line.decode("utf-8"))
    except (UnicodeDecodeError, ValueError):
        raise DaemonError("the daemon answered something that is not a protocol line")
    if not isinstance(document, dict) or "ok" not in document:
        raise DaemonError("the daemon answered a line without 'ok'")
    if not document["ok"]:
        raise DaemonError(str(document.get("error") or "the daemon reported a failure"))
    return document.get("result")


# -------------------------------------------------------------------- client

class Session(object):
    """The conversation of one command with the daemon of its domain.

    The session answers None once it has given up -- no daemon, a --no-daemon run, a
    refusal, a timeout -- and the caller then walks the direct path. Giving up starts
    the daemon (once per session) so the next command is warm, and marks this session
    dead so a command with ten questions does not pay ten timeouts (section 3.8.4).
    """

    __slots__ = ("_path", "_domain_id", "_backend", "_quiet", "_timeout_ms", "_dead",
                 "_started")

    def __init__(self, path, domain, backend, quiet=False, timeout_ms=REQUEST_TIMEOUT_MS):
        self._path = path
        self._domain_id = domain
        self._backend = backend
        self._quiet = quiet
        self._timeout_ms = max(1, int(timeout_ms))
        self._dead = False
        self._started = False

    @property
    def alive(self):
        """True while the daemon still answers: what tells "absent" from "no such name"."""
        return not self._dead

    # -- the protocol, one helper per question a command asks -----------------

    def topics(self):
        """Every topic of the graph as toolkit records, or None when the daemon is gone."""
        entries = self.request("topic_names_and_types")
        if entries is None:
            return None
        return [toolkit.TopicRecord(entry["name"], entry["type_name"], entry["schema_hash"])
                for entry in entries]

    def wait_for_topic(self, topic, timeout_ms):
        """The record of topic once it is in the graph, or None (dead or absent).

        The waiting is the caller's: the daemon refuses to poll on behalf of one client
        (it serves a socket, not a request), and polling it costs one cached question
        per interval instead of one context per interval (section 3.4).
        """
        deadline = toolkit.now_ms() + max(0, timeout_ms)
        while True:
            records = self.topics()
            if records is None:
                return None
            for record in records:
                if record.name == topic:
                    return record
            if toolkit.now_ms() >= deadline:
                return None
            time.sleep(toolkit.poll_interval_ms() / 1000.0)

    def counts(self, topic):
        """(publishers, subscribers) of one topic, or None."""
        entry = self.request("count_endpoints", topic=topic)
        if entry is None:
            return None
        return entry["publishers"], entry["subscribers"]

    def endpoints(self, topic):
        """The endpoints of one topic as (is_publisher, TopicEndpointInfo), or None.

        Writers first, then readers: the order the direct path reports, so the two
        paths print the same document instead of the same set (section 3.8.5).
        """
        entries = self.request("get_endpoint_info", topic=topic)
        if entries is None:
            return None
        writers = [_endpoint_info(entry) for entry in entries if entry["is_publisher"]]
        readers = [_endpoint_info(entry) for entry in entries if not entry["is_publisher"]]
        return [(True, info) for info in writers] + [(False, info) for info in readers]

    def nodes(self):
        """The nodes of the daemon's resident table, or None."""
        entries = self.request("nodes")
        if entries is None:
            return None
        return [_discovered_node(entry) for entry in entries]

    # -- the one place a request is sent --------------------------------------

    def request(self, op, timeout_ms=None, **params):
        """The result of one request, or None once this session has given up."""
        if self._dead:
            return None
        request = dict(params)
        request["op"] = op
        try:
            return _exchange(self._path, request,
                             self._timeout_ms if timeout_ms is None else timeout_ms)
        except DaemonUnavailable as failure:
            self._give_up(str(failure), start=True, stale=failure.stale)
        except DaemonError as failure:
            self._give_up(str(failure), start=False)
        return None

    def _give_up(self, reason, start, stale=False):
        self._dead = True
        # Nothing reaches stderr unless the user asked for it (VERBOSE_ENV): the direct
        # answer is the answer, and a tab or a script greps stderr for its own reasons.
        # quiet stays in the condition as well: a completion candidate must never print,
        # not even with the diagnostics switched on.
        if verbose() and not self._quiet:
            sys.stderr.write("astra: the daemon is not answering (%s); answering directly\n"
                             % reason)
        if start and not self._started:
            self._started = True
            try:
                start_daemon(self._domain_id, self._backend, quiet=self._quiet,
                             restart=stale)
            except DaemonError as failure:
                if verbose() and not self._quiet:
                    sys.stderr.write("astra: %s\n" % failure)


def session(options=None, *, quiet=False, timeout_ms=REQUEST_TIMEOUT_MS):
    """The daemon session a command should use, or None when it must answer directly."""
    if disabled(options):
        return None
    return Session(socket_path(domain_id(options), backend_name(options)),
                   domain_id(options), backend_option(options),
                   quiet=quiet, timeout_ms=timeout_ms)


def _endpoint_info(entry):
    return astra.TopicEndpointInfo(entry["guid"], entry["type_name"], entry["schema_hash"])


def _discovered_node(entry):
    """A wire node as the record the node commands print (toolkit.DiscoveredNode)."""
    return toolkit.DiscoveredNode(
        entry["name"], entry["host"], entry["pid"],
        [toolkit.DiscoveredEndpoint(endpoint["topic"], endpoint["type_name"],
                                    endpoint["is_publisher"])
         for endpoint in entry["endpoints"]],
        entry["backend"], entry["domain"],
        toolkit.now_ms() - int(entry.get("age_ms") or 0))


# -------------------------------------------------------------------- launcher

def start_daemon(domain, backend, cache_ms=None, quiet=False, restart=False):
    """Start the daemon of one domain in the background; returns its pid or None.

    Nothing is waited for: the caller answers its own question directly and the next
    command finds the daemon (section 3.8.4). A start that is already in flight wins --
    the second process finds the lock taken and spawns nothing, because the lock is
    handed to the child this call spawns and is therefore never free while a daemon is
    being born -- and a start that failed is not retried for START_WINDOW_MS, so a broken
    backend costs one dead process per five seconds instead of one per tab. restart skips
    that window: a socket nobody answers on says the daemon is gone, which a user asking
    for a start has already worked out by themselves.
    """
    path = socket_path(domain, backend)
    try:
        _make_directory(os.path.dirname(path))
    except OSError as failure:
        raise DaemonError("cannot create %s: %s"
                          % (os.path.dirname(path), failure.strerror or failure))
    lock = lock_path(path)
    descriptor = _claim_start(lock)
    if descriptor is None:
        # A daemon serves this domain, or another process is starting one: that process
        # owns the answer, and a second daemon would take the socket from the first.
        return None
    try:
        if not restart and _started_recently(lock):
            return None
        child = _spawn(path, domain, backend, cache_ms, descriptor)
        _mark_start(lock)
    finally:
        os.close(descriptor)
    if verbose() and not quiet:
        sys.stderr.write("astra: starting astra daemon (domain %d, backend %s)\n"
                         % (int(domain), backend or astra.rcl.DEFAULT_BACKEND_NAME))
    return child.pid


def start_and_wait(domain, backend, cache_ms=None, timeout_ms=START_TIMEOUT_MS):
    """Start the daemon of one domain and wait until it answers (section 3.8.4).

    The start is idempotent and safe to run any number of times at once: the lock of the
    socket decides who spawns, and a caller that finds it taken waits for the daemon the
    other one is starting instead of starting a second one over the same socket -- a
    second daemon unlinks the socket of the first, and a client that connected to that
    file never hears an answer again.

    The criterion of the wait is an answer, never the socket file: a file whose process
    is gone is exactly what a start must not mistake for a daemon. Such a file is removed
    once and the start retried once, so a crashed daemon costs one restart and not a
    loop.

    Returns (status document, already_running). Raises DaemonError when nothing answers
    inside timeout_ms, naming the log and quoting its last lines once the spawned process
    is gone.
    """
    path = socket_path(domain, backend)
    try:
        _make_directory(os.path.dirname(path))
    except OSError as failure:
        raise DaemonError("cannot create %s: %s"
                          % (os.path.dirname(path), failure.strerror or failure))
    lock = lock_path(path)
    deadline = time.monotonic() + max(1, int(timeout_ms)) / 1000.0
    removed_stale = False
    while True:
        document = probe(path, WAIT_PROBE_MS)
        if document is not None:
            return document, True
        descriptor = _claim_start(lock)
        if descriptor is None:
            # A daemon serves this domain, or another start owns the lock: wait for what
            # that process is bringing up instead of starting a second daemon.
            document = _wait_for_answer(path, deadline)
            if document is not None:
                return document, True
            raise DaemonError(_start_failure(path, domain, timeout_ms, None, lock))
        child = None
        try:
            document = probe(path, WAIT_PROBE_MS)  # it may have answered meanwhile
            if document is not None:
                return document, True
            if not removed_stale and os.path.exists(path):
                # The file is there and nobody answers on it: its daemon is gone, so it
                # is removed here and the start retried once (removed_stale bounds it).
                removed_stale = True
                _remove_stale_socket(path)
                continue
            child = _spawn(path, domain, backend, cache_ms, descriptor)
            _mark_start(lock)
        finally:
            os.close(descriptor)
        document = _wait_for_answer(path, deadline, child)
        if document is not None:
            return document, False
        raise DaemonError(_start_failure(path, domain, timeout_ms, child, lock))


def _answers(path, timeout_ms=WAIT_PROBE_MS):
    """True when a daemon answers a ping on path: the wait of a start asks nothing else.

    A ping is the cheapest question the protocol has, and a daemon answers it only once
    it serves: a socket file answers nothing, which is exactly the state a start must not
    mistake for a daemon.
    """
    try:
        _exchange(path, {"op": "ping"}, timeout_ms)
    except (DaemonUnavailable, DaemonError):
        return False
    return True


def _wait_for_answer(path, deadline, child=None):
    """The status document once the daemon answers, or None at the deadline.

    The criterion is an answer, not the socket file: that file says "up" for a daemon
    that is already dead, which is the state a start exists to recover from. A ping says
    "up", and the status document is then fetched once, for the report.
    """
    delay = WAIT_FIRST_MS / 1000.0
    while True:
        if _answers(path):
            document = probe(path, WAIT_PROBE_MS)
            if document is not None:
                return document
        if child is not None and child.poll() is not None:
            # The process this start spawned is gone: nothing will answer, and its log
            # holds the reason (the caller quotes it).
            return probe(path, WAIT_PROBE_MS)
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return None
        time.sleep(min(delay, remaining))
        delay = min(delay * 1.5, WAIT_MAXIMUM_MS / 1000.0)


def _start_failure(path, domain, timeout_ms, child, lock):
    """The message of a start that ran out of time: the log a user diagnoses it with."""
    lines = ["the daemon of domain %d did not answer within %d ms; its log is %s"
             % (int(domain), int(timeout_ms), log_path(path))]
    if child is None:
        lines.append("%s is held by another start, which brought no daemon up" % lock)
    elif child.poll() is None:
        lines.append("the process this start spawned (pid %d) is still running"
                     % child.pid)
    else:
        lines.append("the process this start spawned exited with status %s"
                     % child.returncode)
    tail = log_tail(log_path(path))
    if tail:
        lines.append("the last %d line(s) of its log:" % len(tail))
        lines.extend("    " + line for line in tail)
    return "\n".join(lines)


def log_tail(path, lines=LOG_TAIL_LINES):
    """The last lines a daemon wrote into its log (bounded read, empty when none)."""
    try:
        with open(path, "rb") as handle:
            handle.seek(0, os.SEEK_END)
            handle.seek(max(0, handle.tell() - LOG_TAIL_BYTES))
            text = handle.read().decode("utf-8", "replace")
    except OSError:
        return []
    kept = [line for line in text.splitlines() if line.strip()]
    return kept[-max(1, int(lines)):]


def _claim_start(lock):
    """The lock descriptor when this process is the one that may start, else None."""
    try:
        descriptor = os.open(lock, os.O_CREAT | os.O_RDWR, 0o600)
    except OSError:
        return None
    try:
        fcntl.flock(descriptor, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        os.close(descriptor)
        return None
    return descriptor


def _started_recently(lock):
    """True while the start a previous command made may still be warming up.

    The marker is the timestamp a start writes into the lock file -- not the file
    mtime, which its creation would set too: the lock a daemon holds for its whole life
    is created once and must not suppress the restart a crash needs (3.8.4).
    """
    try:
        with open(lock, "r") as handle:
            text = handle.read().strip()
    except OSError:
        return False
    try:
        started = float(text) if text else 0.0
    except ValueError:
        return False
    age_ms = (time.time() - started) * 1000.0
    return started > 0 and 0 <= age_ms < START_WINDOW_MS


def _mark_start(lock):
    """Record when this start happened, for _started_recently()."""
    try:
        with open(lock, "w") as handle:
            handle.write("%.3f\n" % time.time())
    except OSError:
        pass


def _adopt_lock(lock):
    """The lock a daemon serves under: the one its starter handed over, else its own.

    The handed-over descriptor is the open file description the starter locked, so the
    lock never lapses between the fork and the daemon's exit; a daemon started by hand
    (no starter, no variable) claims the file itself.
    """
    text = os.environ.pop(LOCK_ENV, "")
    if text:
        try:
            descriptor = int(text, 10)
            os.fstat(descriptor)
        except (ValueError, OSError):
            pass
        else:
            return descriptor
    return _claim_start(lock)


def _spawn(path, domain, backend, cache_ms, lock=None):
    """Fork the daemon of one domain; its stdout and stderr go to the log.

    lock is the flock this start already holds: the child inherits that descriptor and
    keeps it for its whole life, which is what makes "who spawns the daemon" a decision
    taken once instead of a window two starts can both win (section 3.8.4).
    """
    environment = dict(os.environ)
    environment[DOMAIN_ENV] = str(int(domain))
    environment[BACKEND_ENV] = backend or ""
    environment[SOCKET_ENV] = path
    if cache_ms is not None:
        environment[CACHE_ENV] = str(int(cache_ms))
    if lock is not None:
        environment[LOCK_ENV] = str(lock)
    environment["PYTHONPATH"] = _python_path()
    log = log_path(path)
    try:
        if os.path.getsize(log) > LOG_LIMIT_BYTES:
            os.truncate(log, 0)
    except OSError:
        pass
    descriptor = os.open(log, os.O_CREAT | os.O_WRONLY | os.O_APPEND, 0o600)
    try:
        return subprocess.Popen([sys.executable, "-c", _BOOTSTRAP, path],
                                env=environment, stdin=subprocess.DEVNULL,
                                stdout=descriptor, stderr=descriptor,
                                start_new_session=True, close_fds=True,
                                pass_fds=() if lock is None else (lock,))
    except OSError as failure:
        raise DaemonError("cannot start the daemon: %s" % (failure.strerror or failure))
    finally:
        os.close(descriptor)


def _python_path():
    """PYTHONPATH for the spawned daemon: the two package roots the caller imports.

    The entry point is a shim that puts both roots on sys.path itself, so the child
    cannot inherit that: it is handed the same two directories instead (section 2.0).
    """
    roots = []
    modules = (sys.modules.get("astra_tools"), sys.modules.get("astra_rclpy"), astra)
    for module in modules:
        origin = getattr(module, "__file__", None)
        if not origin:
            continue
        root = os.path.dirname(os.path.dirname(os.path.abspath(origin)))
        if root not in roots:
            roots.append(root)
    inherited = os.environ.get("PYTHONPATH")
    if inherited:
        for entry in inherited.split(os.pathsep):
            if entry and entry not in roots:
                roots.append(entry)
    return os.pathsep.join(roots)


def exchange(path, request, timeout_ms=REQUEST_TIMEOUT_MS):
    """One request/response round trip with the daemon on path: the protocol itself.

    Returns the result of an ok answer and raises DaemonError for a refusal;
    DaemonUnavailable means nothing answers there at all (section 3.8.2).
    """
    return _exchange(path, request, timeout_ms)


def probe(path, timeout_ms=REQUEST_TIMEOUT_MS):
    """The daemon's own status document, or None when nothing answers on path."""
    try:
        return _exchange(path, {"op": "status"}, timeout_ms)
    except (DaemonUnavailable, DaemonError):
        return None


def stop_daemon(path, timeout_ms=STOP_TIMEOUT_MS):
    """Stop the daemon of one socket; returns (pid, stopped).

    A daemon that answers reports its pid before it goes, and the socket file is the
    first sign that it went; the process is the second, and it is what "stopped" means.
    A daemon tears its context, its node and its socket down in that order, so a caller
    that asserts on a stopped daemon -- a test, the tab that restarts it -- must not be
    handed a process that is still there. A daemon that no longer answers leaves only a
    socket file, which is removed here so the next command starts a fresh one (3.8.1).
    """
    document = probe(path)
    if document is None:
        _remove_stale_socket(path)
        return None, False
    pid = document.get("pid")
    try:
        _exchange(path, {"op": "shutdown"}, REQUEST_TIMEOUT_MS)
    except (DaemonUnavailable, DaemonError):
        pass
    deadline = time.monotonic() + max(0, timeout_ms) / 1000.0
    while time.monotonic() < deadline and os.path.exists(path):
        time.sleep(0.01)
    if not _wait_gone(pid, 2.0):
        try:
            os.kill(pid, signal.SIGTERM)
        except OSError:
            pass
        if not _wait_gone(pid, 2.0):
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
            _wait_gone(pid, 1.0)
    if not _alive(pid):
        _remove_stale_socket(path)
    return pid, not os.path.exists(path) and not _alive(pid)


def _alive(pid):
    """True while that process runs; a process that exited but was not reaped is gone.

    A daemon is spawned in a session of its own and is nobody's child, so kill(pid, 0)
    answers ESRCH once it exits; a daemon that IS somebody's child stays a zombie until
    it is reaped, and a zombie is gone for every purpose of this module (section 3.8.1).
    """
    if not isinstance(pid, int) or pid <= 0:
        return False
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    try:
        with open("/proc/%d/stat" % pid, "rb") as handle:
            text = handle.read()
    except OSError:
        return True
    try:
        return text.rsplit(b")", 1)[1].split()[0] != b"Z"
    except IndexError:
        return True


def _wait_gone(pid, timeout_s):
    """Wait until that process is gone; True once it is (a pid of None is gone)."""
    if not isinstance(pid, int) or pid <= 0:
        return True
    deadline = time.monotonic() + max(0.0, float(timeout_s))
    while _alive(pid):
        if time.monotonic() >= deadline:
            return False
        time.sleep(0.01)
    return True


# -------------------------------------------------------------------- service

class Server(object):
    """The resident half: one domain, one node, one socket, one JSON line per request.

    A single thread owns everything (context, subscription, table, cache): the loop
    accepts one connection, answers one line and pumps the heartbeat in between, so no
    lock protects the state of the daemon and a request cannot see a half updated table
    (section 3.8.3).
    """

    __slots__ = ("_path", "_domain_id", "_backend", "_cache_ms", "_cache", "_started_ms",
                 "_context", "_node", "_subscription", "_schemas", "_heartbeat_type",
                 "_heartbeat_error", "_heartbeats", "_last_probe_ms", "_table", "_running",
                 "_lock", "_listener", "_bound")

    def __init__(self, path, domain, backend, cache_ms):
        self._path = path
        self._domain_id = int(domain)
        self._backend = backend
        self._cache_ms = int(cache_ms)
        self._cache = {}
        self._started_ms = toolkit.now_ms()
        self._context = None
        self._node = None
        self._subscription = None
        self._schemas = None
        self._heartbeat_type = ""
        self._heartbeat_error = ""
        self._heartbeats = 0
        self._last_probe_ms = 0
        self._table = toolkit.NodeTable()
        self._running = True
        self._lock = None
        self._listener = None
        self._bound = False

    # -- lifecycle ------------------------------------------------------------

    def serve(self):
        """Bind, open the domain and answer until a shutdown request or a signal."""
        try:
            _make_directory(os.path.dirname(self._path) or ".")
            # The lock is what "one daemon per (domain, backend)" means: a daemon whose
            # starter took it inherits that descriptor, one started by hand claims it
            # here.
            self._lock = _adopt_lock(lock_path(self._path))
            if self._lock is None:
                # Another daemon of this domain is alive or starting: it serves this
                # socket, and this process leaves without touching it.
                return 0
            self._listener = self._bind()
            if self._listener is None:
                return 1
            if not self._open_domain():
                return 1
            self._install_signals()
            self._log("serving domain %d on backend %s"
                      % (self._domain_id, self._backend or astra.rcl.DEFAULT_BACKEND_NAME))
            while self._running:
                self._pump()
                self._accept()
        finally:
            self._close()
        return 0

    def _bind(self):
        # The lock is held, so a file still at that path belongs to a daemon that is gone.
        _remove_stale_socket(self._path)
        listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            listener.bind(self._path)
        except OSError as failure:
            self._log("cannot bind %s: %s" % (self._path, failure.strerror or failure))
            listener.close()
            return None
        self._bound = True
        try:
            os.chmod(self._path, 0o600)
        except OSError:
            pass
        listener.listen(8)
        return listener

    def _open_domain(self):
        try:
            self._context = astra.Context(domain_id=self._domain_id, backend=self._backend)
            self._node = self._context.create_node("astra_tools_daemon")
        except astra.RclError as failure:
            self._log("cannot initialize domain %d: %s" % (self._domain_id, failure))
            return False
        return True

    def _install_signals(self):
        for number in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
            try:
                signal.signal(number, self._on_signal)
            except (OSError, ValueError):
                pass

    def _on_signal(self, number, frame):
        del number, frame
        self._running = False

    def _close(self):
        if self._node is not None:
            try:
                self._node.destroy_node()
            except astra.RclError:
                pass
            self._node = None
        if self._context is not None:
            try:
                self._context.shutdown()
            except astra.RclError:
                pass
            self._context = None
        if self._listener is not None:
            try:
                self._listener.close()
            except OSError:
                pass
            self._listener = None
        # The socket file is the presence of the daemon: the one this process bound goes
        # with it (3.8.1). A daemon that never bound one removes nothing.
        if self._bound:
            _remove_stale_socket(self._path)
            self._bound = False
        if self._lock is not None:
            try:
                os.close(self._lock)
            except OSError:
                pass
            self._lock = None
            # The lock file stays: unlinking it would leave the process that waited on
            # this inode and the one that creates a new file both holding "the" lock.
            # The log stays too, it is what a failed start is diagnosed with (3.8.1).

    def _log(self, message):
        sys.stderr.write("%s astra daemon: %s\n"
                         % (time.strftime("%Y-%m-%d %H:%M:%S"), message))
        sys.stderr.flush()

    # -- the loop -------------------------------------------------------------

    def _accept(self):
        try:
            readable, _, _ = select.select([self._listener], [], [],
                                           PUMP_INTERVAL_MS / 1000.0)
        except (OSError, ValueError):
            return
        if not readable:
            return
        try:
            connection, _ = self._listener.accept()
        except OSError:
            return
        try:
            self._serve_connection(connection)
        finally:
            try:
                connection.close()
            except OSError:
                pass

    def _serve_connection(self, connection):
        if not _is_this_user(connection):
            self._log("refused a connection from another user")
            return
        connection.settimeout(REQUEST_READ_TIMEOUT_MS / 1000.0)
        try:
            line = _read_line(connection, MAXIMUM_REQUEST_BYTES)
        except (DaemonUnavailable, DaemonError, socket.timeout, OSError):
            return
        answer = self._answer(line)
        try:
            connection.sendall((json.dumps(answer) + "\n").encode("utf-8"))
        except OSError:
            return

    def _answer(self, line):
        """One request as one response; a broken request never ends the daemon."""
        try:
            request = json.loads(line.decode("utf-8"))
        except (UnicodeDecodeError, ValueError):
            return {"ok": False, "error": "a request is one JSON object per line"}
        if not isinstance(request, dict):
            return {"ok": False, "error": "a request is a JSON object with an 'op'"}
        op = request.get("op")
        handler = _OPERATIONS.get(op)
        if handler is None:
            return {"ok": False, "error": "unknown op %r" % (op,)}
        try:
            return {"ok": True, "result": handler(self, request)}
        except (astra.RclError, toolkit.DiscoveryError) as failure:
            return {"ok": False, "error": str(failure)}
        except Exception as failure:  # a resident service outlives one bad request
            self._log("%s failed: %s" % (op, failure))
            return {"ok": False, "error": "%s: %s" % (type(failure).__name__, failure)}

    # -- the heartbeat table ---------------------------------------------------

    def _pump(self):
        """Drain the discovery channel into the table; the table answers nodes."""
        self._ensure_heartbeat()
        if self._subscription is None:
            return
        while True:
            sample = self._subscription.take_serialized()
            if sample is None:
                return
            try:
                self._table.observe(sample.payload, self._heartbeat_type, self._schemas)
            except toolkit.DiscoveryError as failure:
                self._heartbeat_error = str(failure)
            else:
                self._heartbeats += 1

    def _ensure_heartbeat(self):
        """Attach to /astra/discovery_info once, retrying while it is not in the graph."""
        if self._subscription is not None:
            return
        now = toolkit.now_ms()
        if now - self._last_probe_ms < HEARTBEAT_RETRY_MS:
            return
        self._last_probe_ms = now
        try:
            records = self._context.get_topic_names_and_types()
        except astra.RclError as failure:
            self._heartbeat_error = str(failure)
            return
        record = None
        for entry in records:
            if entry.name == toolkit.DISCOVERY_INFO_TOPIC:
                record = toolkit.TopicRecord(entry.name, entry.type_name, entry.schema_hash)
                break
        if record is None:
            # No node broadcasts: an empty domain is an empty answer, not an error.
            self._heartbeat_error = ""
            return
        try:
            toolkit.require_usable_identity(record)
            self._schemas = toolkit.heartbeat_schemas(record.type_name)
            self._subscription = self._node.create_generic_subscription(
                record.name, record.type_name, record.schema_hash, 100, capacity=100)
        except (toolkit.DiscoveryError, astra.RclError) as failure:
            # The channel is there and unusable: the caller must hear which half is
            # missing, so nodes refuses instead of answering an empty list (3.2).
            self._heartbeat_error = str(failure)
            return
        self._heartbeat_type = record.type_name
        self._heartbeat_error = ""

    def _heartbeat_state(self):
        if self._subscription is not None:
            return "listening (%d heartbeat(s))" % self._heartbeats
        if self._heartbeat_error:
            return self._heartbeat_error
        return "waiting for %s" % toolkit.DISCOVERY_INFO_TOPIC

    # -- the answer of one question --------------------------------------------

    def _cached(self, key, produce):
        entry = self._cache.get(key)
        now = toolkit.now_ms()
        if entry is not None and now - entry[0] <= self._cache_ms:
            return entry[1]
        value = produce()
        self._cache[key] = (now, value)
        return value

    def _cache_age_ms(self):
        if not self._cache:
            return None
        newest = max(entry[0] for entry in self._cache.values())
        return toolkit.now_ms() - newest

    def op_ping(self, request):
        del request
        return {"pid": os.getpid(),
                "domain_id": self._domain_id,
                "backend": self._backend or astra.rcl.DEFAULT_BACKEND_NAME}

    def op_status(self, request):
        del request
        return {"pid": os.getpid(),
                "socket": self._path,
                "domain_id": self._domain_id,
                "backend": self._backend or astra.rcl.DEFAULT_BACKEND_NAME,
                "cache_ms": self._cache_ms,
                "cache_age_ms": self._cache_age_ms(),
                "uptime_s": int((toolkit.now_ms() - self._started_ms) / 1000),
                "nodes": len(self._table.nodes()),
                "participants": len(self._context.get_participants()),
                "heartbeat": self._heartbeat_state()}

    def op_topic_names_and_types(self, request):
        del request

        def produce():
            return [{"name": topic.name,
                     "type_name": topic.type_name,
                     "schema_hash": topic.schema_hash}
                    for topic in self._context.get_topic_names_and_types()]

        return self._cached(("topics",), produce)

    def op_count_endpoints(self, request):
        topic = _request_topic(request)

        def produce():
            publishers, subscribers = self._context.count_endpoints(topic)
            return {"publishers": publishers, "subscribers": subscribers}

        return self._cached(("count_endpoints", topic), produce)

    def op_get_endpoint_info(self, request):
        topic = _request_topic(request)

        def produce():
            return [{"guid": endpoint.guid,
                     "is_publisher": endpoint.is_publisher,
                     "type_name": endpoint.type_name,
                     "schema_hash": endpoint.schema_hash}
                    for endpoint in self._context.get_endpoint_info(topic)]

        return self._cached(("endpoints", topic), produce)

    def op_get_participants(self, request):
        del request
        return self._context.get_participants()

    def op_nodes(self, request):
        del request
        if self._heartbeat_error:
            # The channel is in the graph and cannot be read: an empty list would claim
            # the domain has no node, so the caller falls back to its own answer (3.8.3).
            raise toolkit.DiscoveryError(self._heartbeat_error)
        if not self._heartbeats and toolkit.now_ms() - self._started_ms < HEARTBEAT_GRACE_MS:
            # A daemon that has not decoded one heartbeat yet cannot tell an empty domain
            # from a warm one, so it says so instead of answering "no node" (3.8.3).
            raise toolkit.DiscoveryError(
                "the daemon has only just started and has not read a heartbeat on %s yet"
                % toolkit.DISCOVERY_INFO_TOPIC)
        now = toolkit.now_ms()
        return [{"name": node.name,
                 "host": node.host,
                 "pid": node.pid,
                 "backend": node.backend,
                 "domain": node.domain,
                 "age_ms": now - node.last_seen_ms,
                 "endpoints": [{"topic": endpoint.topic,
                                "type_name": endpoint.type_name,
                                "is_publisher": endpoint.is_publisher}
                               for endpoint in node.endpoints]}
                for node in self._table.nodes()]

    def op_shutdown(self, request):
        del request
        self._running = False
        return {"pid": os.getpid()}


def _request_topic(request):
    topic = request.get("topic")
    if not isinstance(topic, str) or not topic:
        raise ValueError("this request needs a topic")
    return topic


def _is_this_user(connection):
    """True when the peer on one accepted connection is this user (SO_PEERCRED).

    The socket is created 0600 inside a 0700 directory, so the kernel is the control;
    this check is the second one, for a runtime directory somebody widened.
    """
    option = getattr(socket, "SO_PEERCRED", None)
    if option is None:
        return True
    try:
        raw = connection.getsockopt(socket.SOL_SOCKET, option, struct.calcsize("3i"))
    except OSError:
        return False
    _, uid, _ = struct.unpack("3i", raw)
    return uid == os.getuid()


_OPERATIONS = {
    "ping": Server.op_ping,
    "status": Server.op_status,
    "topic_names_and_types": Server.op_topic_names_and_types,
    "count_endpoints": Server.op_count_endpoints,
    "get_endpoint_info": Server.op_get_endpoint_info,
    "get_participants": Server.op_get_participants,
    "nodes": Server.op_nodes,
    "shutdown": Server.op_shutdown,
}


def serve_main():
    """Entry point of the daemon process; configured through and only through env.

    "astra daemon start" and the auto-start of a command line spawn the same process
    with the same variables, so the daemon a user started by hand and the one a tab
    started are the same daemon (section 3.8.4).
    """
    domain = int(os.environ.get(DOMAIN_ENV) or 0)
    backend = os.environ.get(BACKEND_ENV) or None
    path = os.environ.get(SOCKET_ENV) or socket_path(domain, backend)
    try:
        cache_ms = int(os.environ.get(CACHE_ENV) or DEFAULT_CACHE_MS)
    except ValueError:
        cache_ms = DEFAULT_CACHE_MS
    cache_ms = max(0, min(MAXIMUM_CACHE_MS, cache_ms))
    # A viewer must not appear in the list it answers (section 3.5).
    astra.rcl.suppress_graph_discovery()
    try:
        return Server(path, domain, backend, cache_ms).serve()
    except Exception as failure:  # the log has to say why the daemon is not there
        sys.stderr.write("astra daemon: %s: %s\n" % (type(failure).__name__, failure))
        return 1
