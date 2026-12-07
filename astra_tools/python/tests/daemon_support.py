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
"""What the tool tests share about the resident daemon (docs/design/astra_tools.md 3.8).

A daemon outlives the command that started it -- that is the point of it -- so a test
file that touches one stops the daemons of its own domains when it is done, and waits
until their processes are gone. A daemon tears its context, its node and its socket down
in that order, so "stop answered" is not yet "the participant left the domain": a case
that asserts half a second after a stop sees the previous case's publisher and counts
two of them. The domains are per file, so a stop cannot disturb a file ctest runs at the
same time.
"""

import json
import os
import signal
import subprocess
import time


def daemon_pids(socket):
    """The pids of the daemons of one socket, read from their command lines.

    A socket file cannot answer this question: when two daemons serve one domain the
    second one is the one that answers, so the count that matters is the count of
    processes. A daemon carries the socket it serves as the argument of its bootstrap
    (astra_tools/daemon.py), and /proc publishes a command line to every user -- an
    environment block does not, once the daemon has been reparented.
    """
    if not socket:
        return []
    marker = socket.encode()
    pids = []
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            with open("/proc/%s/cmdline" % entry, "rb") as handle:
                fields = handle.read().split(b"\0")
        except OSError:
            continue
        if marker in fields and any(b"serve_main" in field for field in fields):
            pids.append(int(entry))
    return sorted(pids)


def alive(pid):
    """True while that process runs; one that exited but was not reaped is gone."""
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


def wait_gone(pids, timeout_s):
    """True once none of these pids runs any more (checked from /proc, not assumed)."""
    wanted = [pid for pid in pids if isinstance(pid, int) and pid > 0]
    deadline = time.monotonic() + max(0.0, timeout_s)
    while True:
        running = [pid for pid in wanted if alive(pid)]
        if not running:
            return True
        if time.monotonic() >= deadline:
            return False
        time.sleep(0.02)


def end_processes(pids):
    """End processes that did not go on SIGTERM: stop means stopped."""
    for number in (signal.SIGTERM, signal.SIGKILL):
        running = [pid for pid in pids if alive(pid)]
        if not running:
            return
        for pid in running:
            try:
                os.kill(pid, number)
            except OSError:
                pass
        if wait_gone(running, 5.0):
            return


def stop_daemons(tool, env, domains, timeout=120):
    """Stop the daemon of each domain and wait until its process is really gone.

    A domain without a daemon is not an error, and one stop is not always enough: a
    daemon that a case started a moment ago may still be starting (its socket exists
    only once it is bound), and the daemon of the previous case may still be leaving.
    The wait is the point -- a stop that is only asked for leaves a participant in the
    domain that the next case counts.
    """
    for domain in domains:
        _stop_domain(tool, env, domain, timeout)


def _stop_domain(tool, env, domain, timeout):
    socket = ""
    for _ in range(4):
        state = daemon_state(tool, env, domain, timeout=timeout)
        socket = state.get("socket") or socket
        wanted = list(daemon_pids(socket))
        if state.get("running") and isinstance(state.get("pid"), int):
            wanted.append(state["pid"])
        subprocess.run([tool, "daemon", "stop", "--domain-id", str(domain)],
                       env=env, capture_output=True, text=True, timeout=timeout)
        if not wait_gone(wanted, 10.0):
            end_processes(wanted)
            wait_gone(wanted, 5.0)
        time.sleep(0.25)
        state = daemon_state(tool, env, domain, timeout=timeout)
        if not state.get("running") and not daemon_pids(state.get("socket") or socket):
            return


def fixture_pids(domains):
    """The pids of fixture processes still running on these domains.

    A fixture process publishes into its domain until it is told to stop, and a run that
    was interrupted -- a timeout, a killed ctest, a case that failed before its teardown
    -- leaves it there. Domains are per test file (docs/design/astra_tools.md, the domain
    table at its end), so a fixture still sitting on one of them belongs to an earlier run
    of this file and not to a file ctest is running next to it.
    """
    wanted = set(str(domain) for domain in domains)
    pids = []
    for entry in os.listdir("/proc"):
        if not entry.isdigit() or int(entry) == os.getpid():
            continue
        try:
            with open("/proc/%s/cmdline" % entry, "rb") as handle:
                fields = [field.decode("utf-8", "replace")
                          for field in handle.read().split(b"\0") if field]
        except OSError:
            continue
        if not fields or "fixture" not in os.path.basename(fields[0]):
            continue
        chosen = set(fields[index + 1] for index, field in enumerate(fields)
                     if field == "--domain-id" and index + 1 < len(fields))
        if chosen & wanted:
            pids.append(int(entry))
    return sorted(pids)


def stop_stray_fixtures(domains, timeout=30):
    """End what a previous run left on these domains; returns the pids it ended.

    One leftover is enough to fail a case that asserts a count: a fixture that publishes
    on /astra_tools/chatter makes the next run see two publishers in a domain that holds
    one. The cleanup is bounded and quiet -- no leftover, nothing done.
    """
    pids = fixture_pids(domains)
    if not pids:
        return []
    for pid in pids:
        try:
            os.kill(pid, signal.SIGTERM)
        except OSError:
            pass
    if not wait_gone(pids, timeout):
        end_processes(pids)
    return pids


def daemon_state(tool, env, domain, timeout=120):
    """The document of astra daemon status --json for one domain, answered or not."""
    completed = subprocess.run(
        [tool, "daemon", "status", "--json", "--domain-id", str(domain)],
        env=env, capture_output=True, text=True, timeout=timeout)
    try:
        return json.loads(completed.stdout)
    except ValueError:
        return {"running": False,
                "stdout": completed.stdout,
                "stderr": completed.stderr}
