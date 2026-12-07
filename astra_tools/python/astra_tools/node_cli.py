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

"""`astra node`: which nodes are there, what do they own, and how to stop one
(docs/design/astra_tools.md section 2.2).

Node identity is not in the DDS graph: it comes from /astra/discovery_info, the
1 Hz heartbeat every node broadcasts (astra_rclcpp 3.10). The channel is an ordinary
IDL topic (astra.graph.msg.NodeState): its type identity is read from the graph, its
schema from the installed type registry, and its bytes are decoded by
astra_rclpy.codec -- the same path `astra topic` walks for a payload
(docs/design/astra_tools.md 3.2). Nothing of the heartbeat is parsed by hand.

Exit codes: 0 success (an empty answer included), 1 runtime failure, 2 usage error.
"""

import argparse
import json
import os
import signal
import sys
import time

import astra_rclpy as astra
from astra_rclpy import registry as astra_registry

from . import completers
from . import daemon
from . import toolkit

EXIT_OK = 0
EXIT_RUNTIME = 1
EXIT_USAGE = 2

_PROGRAM = "astra node"


class _Failure(Exception):
    """A reported failure: the message goes to stderr, the code is the exit code."""

    def __init__(self, message, code=EXIT_RUNTIME):
        self.message = message
        self.code = code
        super().__init__(message)


def _domain_id(text):
    try:
        value = int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError("'%s' is not a domain id (0 .. 2147483647)" % text)
    if value < 0 or value > 2147483647:
        raise argparse.ArgumentTypeError("'%s' is not a domain id (0 .. 2147483647)" % text)
    return value


def _timeout(text):
    try:
        value = int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError(
            "'%s' is not a timeout in milliseconds (0 .. 3600000)" % text)
    if value < 0 or value > 3600000:
        raise argparse.ArgumentTypeError(
            "'%s' is not a timeout in milliseconds (0 .. 3600000)" % text)
    return value


def _global_options(parser, defaults=True):
    """-h/--help and the four options every command accepts, in one group.

    They share the argument group titled "Options", which is what keeps the help of
    the group two sections long: Commands and Options, nothing else. The subcommands
    carry the same options so they can be written after the command name; with
    defaults=False they stay silent when omitted, which is what keeps a value parsed
    before the command name from being overwritten.

    Returns the group, so a command adds its own options to the same section.
    """
    options = parser.add_argument_group("Options")
    options.add_argument("-h", "--help", action="help",
                         help="show this help and exit")
    domain = 0 if defaults else argparse.SUPPRESS
    timeout = 2000 if defaults else argparse.SUPPRESS
    backend = None if defaults else argparse.SUPPRESS
    json_default = False if defaults else argparse.SUPPRESS
    no_daemon = False if defaults else argparse.SUPPRESS
    options.add_argument("--domain-id", type=_domain_id, default=domain,
                         help="DDS domain id (default 0)")
    options.add_argument("--backend", default=backend,
                         help="backend plugin name (default %s)"
                              % astra.rcl.DEFAULT_BACKEND_NAME)
    options.add_argument("--timeout-ms", type=_timeout, default=timeout,
                         help="how long to wait for discovery data (default 2000)")
    options.add_argument("--json", action="store_true", default=json_default,
                         help="machine readable output")
    options.add_argument("--no-daemon", action="store_true", default=no_daemon,
                         help="read the heartbeat here instead of asking the daemon")
    return options


def populate(parser):
    """Add the commands and the options of astra node to the parser.

    The parser of this module and the "node" subparser of the dispatcher are both
    built here, so astra node has one definition of its command line: what
    astra node --help prints, what the shell completes and what is parsed cannot
    drift apart. The commands are declared before the options of the group, so the
    help reads Commands and then Options.
    """
    commands = parser.add_subparsers(dest="command", metavar="<command>",
                                     title="Commands")

    lister = commands.add_parser("list", add_help=False,
                                 help="nodes of the domain with pid, host and endpoint count")
    _global_options(lister, defaults=False)

    info = commands.add_parser("info", add_help=False, help="endpoints of one node")
    _global_options(info, defaults=False)
    completers.node_names(info.add_argument("node"))

    kill = commands.add_parser("kill", add_help=False,
                               help="send SIGTERM to one node of this host")
    _global_options(kill, defaults=False).add_argument(
        "--yes", action="store_true", help="really signal the node")
    completers.node_names(kill.add_argument("node"))

    _global_options(parser)
    return parser


def build_parser():
    """The command line of astra node (the group parser of astra_cli)."""
    return populate(argparse.ArgumentParser(prog=_PROGRAM, add_help=False))


def main(argv=None):
    """Entry point; returns the exit code."""
    arguments = list(sys.argv[1:] if argv is None else argv)
    # Only this process' records may reach stdout; everything else goes to stderr.
    toolkit.adopt_reporting_stdout()
    astra.rcl.suppress_graph_discovery()
    parser = build_parser()
    options = parser.parse_args(arguments)
    if options.command is None:
        parser.error("no subcommand given")
    try:
        if options.command == "list":
            return _command_list(options)
        if options.command == "info":
            return _command_info(options)
        return _command_kill(options)
    except _Failure as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure.message))
        return failure.code
    except astra.RclError as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME
    except toolkit.DiscoveryError as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME
    except astra_registry.RegistryError as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME


def _collect(options, name=None):
    """The nodes of the domain, waiting up to --timeout-ms for @a name to appear.

    The daemon answers from its resident heartbeat table, so a node that broadcast in
    the last five seconds is reported without waiting for the next heartbeat; a daemon
    this process cannot use leaves the direct read, which waits for a heartbeat the way
    it always did (docs/design/astra_tools.md sections 2.5 and 3.8.4).
    """
    session = daemon.session(options)
    if session is not None:
        nodes = _collect_from_daemon(session, name, options.timeout_ms)
        if nodes is not None:
            return nodes
    return _collect_directly(options)


def _collect_from_daemon(session, name, timeout_ms):
    """The daemon's table, retried until @a name is in it or the budget is spent."""
    deadline = toolkit.now_ms() + (max(0, timeout_ms) if name else 0)
    while True:
        nodes = session.nodes()
        if nodes is None:
            return None
        if name is None or _find(nodes, name) is not None:
            return nodes
        if toolkit.now_ms() >= deadline:
            return nodes
        time.sleep(toolkit.poll_interval_ms() / 1000.0)


def _collect_directly(options):
    """The nodes of the domain as its heartbeat reports them; the context is released."""
    try:
        context = astra.Context(domain_id=options.domain_id, backend=options.backend)
    except astra.RclError as failure:
        raise _Failure("cannot initialize domain %d: %s" % (options.domain_id, failure))
    try:
        return toolkit.collect_nodes(context, options.timeout_ms)
    finally:
        context.shutdown()


def _find(nodes, name):
    for node in nodes:
        if node.name == name:
            return node
    return None


def _report_unknown(nodes, name, timeout_ms):
    message = "no node '%s' in the domain after %d ms" % (name, timeout_ms)
    if not nodes:
        return message + ("; no node broadcast on %s at all (is the domain and backend right?)"
                          % toolkit.DISCOVERY_INFO_TOPIC)
    return message + "; known nodes:" + "".join(" " + node.name for node in nodes)


def _command_list(options):
    nodes = _collect(options)
    if options.json:
        document = {"nodes": [
            {"name": node.name,
             "pid": node.pid,
             "host": node.host,
             "endpoints": len(node.endpoints),
             "backend": node.backend,
             "domain": node.domain}
            for node in nodes]}
        sys.stdout.write(json.dumps(document) + "\n")
        return EXIT_OK
    rows = [[node.name, str(node.pid), node.host, str(len(node.endpoints))] for node in nodes]
    sys.stdout.write(toolkit.format_table(["NODE", "PID", "HOST", "ENDPOINTS"], rows,
                                          [False, True, False, True]))
    return EXIT_OK


def _command_info(options):
    name = toolkit.normalize_node_name(options.node)
    nodes = _collect(options, name)
    node = _find(nodes, name)
    if node is None:
        raise _Failure(_report_unknown(nodes, name, options.timeout_ms))
    if options.json:
        document = {"name": node.name,
                    "pid": node.pid,
                    "host": node.host,
                    "backend": node.backend,
                    "domain": node.domain,
                    "endpoints": [
                        {"topic": endpoint.topic,
                         "type_name": endpoint.type_name,
                         "is_publisher": endpoint.is_publisher}
                        for endpoint in node.endpoints]}
        sys.stdout.write(json.dumps(document) + "\n")
        return EXIT_OK
    sys.stdout.write(toolkit.format_fields([
        ("Node", node.name),
        ("PID", str(node.pid)),
        ("Host", node.host),
        ("Backend", node.backend),
        ("Domain", node.domain),
        ("Endpoints", str(len(node.endpoints))),
    ]))
    for endpoint in node.endpoints:
        sys.stdout.write("  %s  %s  %s\n"
                         % ("pub  " if endpoint.is_publisher else "sub  ",
                            endpoint.topic,
                            endpoint.type_name or "-"))
    return EXIT_OK


def _command_kill(options):
    name = toolkit.normalize_node_name(options.node)
    nodes = _collect(options, name)
    node = _find(nodes, name)
    if node is None:
        raise _Failure(_report_unknown(nodes, name, options.timeout_ms))
    local_host = toolkit.local_hostname()
    if local_host and node.host != local_host:
        raise _Failure("refusing to signal '%s': it runs on host '%s', this tool runs on '%s' "
                       "(only a node of this host can be signalled)"
                       % (node.name, node.host, local_host))
    if node.pid == os.getpid():
        raise _Failure("refusing to signal '%s': its pid %d is this process"
                       % (node.name, node.pid))
    if node.pid <= 0:
        raise _Failure("refusing to signal '%s': it reported pid %d" % (node.name, node.pid))
    if not options.yes:
        raise _Failure("would send SIGTERM to '%s' (pid %d on %s); pass --yes to do it"
                       % (node.name, node.pid, node.host), EXIT_USAGE)
    try:
        os.kill(node.pid, signal.SIGTERM)
    except OSError as failure:
        raise _Failure("cannot signal '%s' (pid %d): %s"
                       % (node.name, node.pid, failure.strerror or failure))
    if options.json:
        document = {"name": node.name,
                    "pid": node.pid,
                    "host": node.host,
                    "signal": "SIGTERM",
                    "sent": True}
        sys.stdout.write(json.dumps(document) + "\n")
    else:
        sys.stdout.write("sent SIGTERM to %s (pid %d on %s)\n" % (node.name, node.pid, node.host))
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
