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
"""astra daemon: start, stop and watch the resident graph service (design 3.8).

Three commands, in the shape ros2 offers them (ros2 daemon start/stop/status):

* start   spawn the daemon of one domain and wait until it answers;
* stop    ask it to go, wait for its socket to disappear, clean up a stale one;
* status  pid, socket path, domain, backend, cache age and what it holds.

Nothing here starts a daemon on its own: a command line starts one when it needs one
(daemon.py, section 3.8.4), so a machine where astra is never used keeps no resident
process, and the install scripts deliberately start none (docs/06-install-layout.md).

Exit codes follow the tool set: 0 for an answer (status says "not running" that way, like
ros2 daemon status), 1 when a start does not come up, 2 for a usage error.
"""

import argparse
import json
import os
import sys
import time

import astra_rclpy as astra

from . import daemon
from . import toolkit

EXIT_OK = 0
EXIT_RUNTIME = 1
EXIT_USAGE = 2

_PROGRAM = "astra daemon"


def _domain_id(text):
    try:
        value = int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError("'%s' is not a domain id (0 .. 2147483647)" % text)
    if value < 0 or value > 2147483647:
        raise argparse.ArgumentTypeError("'%s' is not a domain id (0 .. 2147483647)" % text)
    return value


def _cache_ms(text):
    try:
        value = int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError(
            "'%s' is not a cache window in milliseconds (0 .. %d)"
            % (text, daemon.MAXIMUM_CACHE_MS))
    if value < 0 or value > daemon.MAXIMUM_CACHE_MS:
        raise argparse.ArgumentTypeError(
            "'%s' is not a cache window in milliseconds (0 .. %d)"
            % (text, daemon.MAXIMUM_CACHE_MS))
    return value


def _global_options(parser, defaults=True):
    """-h/--help and the options every command accepts, in one group.

    They share the argument group titled "Options", which is what keeps the help of the
    group two sections long: Commands and Options, nothing else. The subcommands carry
    the same options so they can be written after the command name; with defaults=False
    they stay silent when omitted, which is what keeps a value parsed before the command
    name from being overwritten.
    """
    options = parser.add_argument_group("Options")
    options.add_argument("-h", "--help", action="help",
                         help="show this help and exit")
    domain = 0 if defaults else argparse.SUPPRESS
    backend = None if defaults else argparse.SUPPRESS
    cache = daemon.DEFAULT_CACHE_MS if defaults else argparse.SUPPRESS
    json_default = False if defaults else argparse.SUPPRESS
    options.add_argument("--domain-id", type=_domain_id, default=domain,
                         help="DDS domain id (default 0)")
    options.add_argument("--backend", default=backend,
                         help="backend plugin name (default %s)"
                              % astra.rcl.DEFAULT_BACKEND_NAME)
    options.add_argument("--json", action="store_true", default=json_default,
                         help="machine readable output")
    return options


def populate(parser):
    """Add the commands and the options of astra daemon to the parser.

    The parser of this module and the daemon subparser of the dispatcher are both built
    here, so astra daemon has one definition of its command line: what astra daemon
    --help prints, what the shell completes and what is parsed cannot drift apart.
    """
    commands = parser.add_subparsers(dest="command", metavar="<command>",
                                     title="Commands")

    starter = commands.add_parser("start", add_help=False,
                                  help="start the daemon of one domain and wait for it")
    _global_options(starter, defaults=False).add_argument(
        "--cache-ms", type=_cache_ms, metavar="MS", default=argparse.SUPPRESS,
        help="how long a graph answer stays valid (default %d)"
             % daemon.DEFAULT_CACHE_MS)

    stopper = commands.add_parser("stop", add_help=False,
                                  help="stop the daemon of one domain")
    _global_options(stopper, defaults=False)

    status = commands.add_parser("status", add_help=False,
                                 help="pid, socket, domain, backend and cache age")
    _global_options(status, defaults=False)

    _global_options(parser).add_argument(
        "--cache-ms", type=_cache_ms, metavar="MS", default=daemon.DEFAULT_CACHE_MS,
        help="how long a graph answer stays valid (default %d)"
             % daemon.DEFAULT_CACHE_MS)
    return parser


def build_parser():
    """The command line of astra daemon (the group parser of astra_cli)."""
    return populate(argparse.ArgumentParser(prog=_PROGRAM, add_help=False))


def main(argv=None):
    """Entry point; returns the exit code."""
    arguments = list(sys.argv[1:] if argv is None else argv)
    # Only this process' records may reach stdout; everything else goes to stderr.
    toolkit.adopt_reporting_stdout()
    parser = build_parser()
    options = parser.parse_args(arguments)
    if options.command is None:
        parser.error("no subcommand given")
    try:
        if options.command == "start":
            return _command_start(options)
        if options.command == "stop":
            return _command_stop(options)
        return _command_status(options)
    except daemon.DaemonError as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME


def _path(options):
    return daemon.socket_path(options.domain_id, daemon.backend_name(options))


def _command_start(options):
    path = _path(options)
    document = daemon.probe(path)
    if document is not None:
        return _report_started(options, document, path, already=True)
    daemon.start_daemon(options.domain_id, daemon.backend_option(options),
                        cache_ms=options.cache_ms, quiet=True, restart=True)
    deadline = time.monotonic() + daemon.START_TIMEOUT_MS / 1000.0
    while time.monotonic() < deadline:
        document = daemon.probe(path)
        if document is not None:
            return _report_started(options, document, path, already=False)
        time.sleep(0.02)
    sys.stderr.write("%s: the daemon of domain %d did not answer within %d ms; its log is %s\n"
                     % (_PROGRAM, options.domain_id, daemon.START_TIMEOUT_MS,
                        daemon.log_path(path)))
    if options.json:
        sys.stdout.write(json.dumps({"running": False,
                                     "socket": path,
                                     "domain_id": options.domain_id,
                                     "backend": daemon.backend_name(options)}) + "\n")
    return EXIT_RUNTIME


def _report_started(options, document, path, already):
    if options.json:
        sys.stdout.write(json.dumps(dict(document, running=True, already_running=already))
                         + "\n")
        return EXIT_OK
    sys.stdout.write(toolkit.format_fields([
        ("Daemon", "already running" if already else "started"),
        ("PID", str(document.get("pid", "-"))),
        ("Socket", path),
        ("Domain", str(options.domain_id)),
        ("Backend", daemon.backend_name(options)),
        ("Cache", "%d ms" % document.get("cache_ms", daemon.DEFAULT_CACHE_MS)),
    ]))
    return EXIT_OK


def _command_stop(options):
    path = _path(options)
    pid, stopped = daemon.stop_daemon(path)
    if options.json:
        sys.stdout.write(json.dumps({"stopped": bool(stopped),
                                     "pid": pid,
                                     "socket": path}) + "\n")
        return EXIT_OK
    if not stopped:
        sys.stdout.write(toolkit.format_fields([
            ("Daemon", "not running"),
            ("Socket", path),
        ]))
        return EXIT_OK
    sys.stdout.write(toolkit.format_fields([
        ("Daemon", "stopped"),
        ("PID", str(pid)),
        ("Socket", path),
    ]))
    return EXIT_OK


def _command_status(options):
    path = _path(options)
    document = daemon.probe(path)
    if document is None:
        stale = os.path.exists(path)
        if options.json:
            sys.stdout.write(json.dumps({"running": False,
                                         "socket": path,
                                         "domain_id": options.domain_id,
                                         "backend": daemon.backend_name(options),
                                         "stale_socket": stale}) + "\n")
            return EXIT_OK
        fields = [("Daemon", "not running" + (" (a stale socket file is left behind)" if stale else "")),
                  ("Socket", path),
                  ("Domain", str(options.domain_id)),
                  ("Backend", daemon.backend_name(options))]
        sys.stdout.write(toolkit.format_fields(fields))
        return EXIT_OK
    if options.json:
        sys.stdout.write(json.dumps(dict(document, running=True)) + "\n")
        return EXIT_OK
    age = document.get("cache_age_ms")
    sys.stdout.write(toolkit.format_fields([
        ("Daemon", "running"),
        ("PID", str(document.get("pid", "-"))),
        ("Socket", document.get("socket") or path),
        ("Domain", str(document.get("domain_id", options.domain_id))),
        ("Backend", str(document.get("backend") or daemon.backend_name(options))),
        ("Cache", "%d ms" % document.get("cache_ms", daemon.DEFAULT_CACHE_MS)),
        ("Cache age", "-" if age is None else "%d ms" % age),
        ("Nodes", str(document.get("nodes", 0))),
        ("Participants", str(document.get("participants", 0))),
        ("Uptime", "%d s" % document.get("uptime_s", 0)),
        ("Heartbeat", str(document.get("heartbeat", "-"))),
    ]))
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
