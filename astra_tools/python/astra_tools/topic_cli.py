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

"""`astra topic`: what is on the wire (docs/design/astra_tools.md section 2.1).

Five subcommands, in the shape ros2 offers them:

* list   the topics of the domain with type and endpoint counts;
* info   type, schema, endpoint counts and endpoint identities of one topic;
* type   the type name of each named topic, one per line;
* echo   the samples of one topic, decoded to YAML by default and as raw bytes
         with --raw (never silently: a type that is not installed is an error);
* hz     the publishing rate of each named topic: one row per topic every
         --interval-ms, over the newest --window arrival intervals, until --count
         rows are printed or the operator interrupts it (the shape of ros2 topic
         hz, whose window counts messages as well). An arrival interval longer than
         the interrupt threshold (three periods, and never less than three seconds) is
         not a publishing period but an outage: it is dropped and the window starts a
         new epoch (section 2.1.1).

Everything above the codec is astra_rclpy: the context, the node, the graph queries,
the type registry and the decoder all come from that package, and the commands below
only decide what to ask and how to print it (section 4.4 of the design document).

Everything the command prints is a record on stdout; every diagnostic is a line
on stderr that starts with "astra topic:". Exit codes: 0 success (an empty
answer included), 1 runtime failure, 2 usage error.
"""

import argparse
import collections
import json
import signal
import sys
import time

import astra_rclpy as astra
from astra_rclpy import codec as astra_codec
from astra_rclpy import registry as astra_registry

from . import completers
from . import daemon
from . import toolkit
from . import yamlprint

EXIT_OK = 0
EXIT_RUNTIME = 1
EXIT_USAGE = 2

#: The --timeout-ms budget of a one-shot command when the option is not given. hz reads an
#: absent option as "no limit" instead: it is a monitor, and it waits (section 2.1.1).
_DEFAULT_TIMEOUT_MS = 2000

_PROGRAM = "astra topic"

#: The read side of every subscription the tools create: keep-last depth of the queue.
#: It is the profile the C++ tools used and the one /astra/discovery_info is published
#: with (a plain integer depth is astra_rclpy's default profile of that depth).
_READER_DEPTH = 100
_READER_CAPACITY = 100


class _Failure(Exception):
    """A reported failure: the message goes to stderr, the code is the exit code."""

    def __init__(self, message, code=EXIT_RUNTIME):
        self.message = message
        self.code = code
        super().__init__(message)


def _global_options(parser, defaults=True, timeout_help=None):
    """-h/--help and the four options every command accepts, in one group.

    They share the argument group titled "Options", which is what keeps the help of
    the group two sections long: Commands and Options, nothing else. The subcommands
    carry the same options so they can be written after the command name; with
    defaults=False they stay silent when omitted, which is what keeps a value parsed
    before the command name from being overwritten.

    timeout_help replaces the --timeout-ms help of a command that reads the option
    differently (hz waits without a limit unless the option is given, section 2.1.1).

    Returns the group, so a command adds its own options to the same section.
    """
    options = parser.add_argument_group("Options")
    options.add_argument("-h", "--help", action="help",
                         help="show this help and exit")
    domain = 0 if defaults else argparse.SUPPRESS
    # None means "not given": main() gives a one-shot command its 2000 ms budget, while
    # hz reads None as "wait for the first sample, no limit".
    timeout = None if defaults else argparse.SUPPRESS
    backend = None if defaults else argparse.SUPPRESS
    json_default = False if defaults else argparse.SUPPRESS
    no_daemon = False if defaults else argparse.SUPPRESS
    options.add_argument("--domain-id", type=_domain_id, default=domain,
                         help="DDS domain id (default 0)")
    options.add_argument("--backend", default=backend,
                         help="backend plugin name (default %s)"
                              % astra.rcl.DEFAULT_BACKEND_NAME)
    options.add_argument("--timeout-ms", type=_timeout, default=timeout,
                         help=timeout_help or "how long to wait for graph data "
                                              "(default 2000)")
    options.add_argument("--json", action="store_true", default=json_default,
                         help="machine readable output")
    options.add_argument("--no-daemon", action="store_true", default=no_daemon,
                         help="open the domain here instead of asking the daemon")
    return options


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


def _positive_count(text):
    try:
        value = int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError("'%s' is not a sample count" % text)
    if value < 1:
        raise argparse.ArgumentTypeError("--count needs a positive sample count")
    return value


def _positive_integer(text, option):
    """An option that counts something: an integer >= 1, or a usage error (code 2)."""
    try:
        value = int(text, 10)
    except ValueError:
        value = 0
    if value < 1:
        raise argparse.ArgumentTypeError(
            "%s must be a positive integer (got '%s')" % (option, text))
    return value


def _window(text):
    """--window: the number of arrival intervals the rate is averaged over."""
    return _positive_integer(text, "window")


def _interval(text):
    """--interval-ms: how often a row is printed, in milliseconds."""
    return _positive_integer(text, "interval")


def _gap_reset(text):
    """--gap-reset-ms: the interrupt threshold in ms, 0 or less switches the reset off."""
    try:
        return int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError(
            "'%s' is not a gap in milliseconds (0 or a negative value switches the "
            "reset off)" % text)


def populate(parser):
    """Add the commands and the options of astra topic to the parser.

    The parser of this module and the "topic" subparser of the dispatcher are both
    built here, so astra topic has one definition of its command line: what
    astra topic --help prints, what the shell completes and what is parsed cannot
    drift apart. The commands are declared before the options of the group, so the
    help reads Commands and then Options.
    """
    commands = parser.add_subparsers(dest="command", metavar="<command>",
                                     title="Commands")

    lister = commands.add_parser("list", add_help=False,
                                 help="topics of the domain with type and endpoint counts")
    _global_options(lister, defaults=False).add_argument(
        "--verbose", action="store_true", help="also print the schema hash")

    info = commands.add_parser("info", add_help=False,
                               help="type, schema and endpoints of one topic")
    _global_options(info, defaults=False)
    completers.topic_names(info.add_argument("topic"))

    typer = commands.add_parser("type", add_help=False,
                                help="type name of each topic, one per line")
    _global_options(typer, defaults=False)
    completers.topic_names(typer.add_argument("topics", nargs="+", metavar="topic"))

    echo = commands.add_parser("echo", add_help=False,
                               help="samples of one topic, decoded to YAML by default")
    echo_options = _global_options(echo, defaults=False)
    completers.topic_names(echo.add_argument("topic"))
    echo_options.add_argument("--count", type=_positive_count, default=0,
                              help="stop after N samples (default: until interrupted)")
    echo_options.add_argument("--raw", action="store_true",
                              help="print the payload bytes and the envelope instead "
                                   "of decoding")
    echo_options.add_argument("--field", default=None, metavar="PATH",
                              help="print one field only, for example device.model or "
                                   "disks.0.device")
    echo_options.add_argument("--yaml", action="store_true",
                              help="print decoded messages as YAML")
    echo_options.add_argument("--no-arrived", action="store_true",
                              help="do not print the arrival time")

    hz = commands.add_parser("hz", add_help=False,
                             help="publishing rate of each topic, one row every interval "
                                  "until interrupted")
    hz_options = _global_options(
        hz, defaults=False,
        timeout_help="give up with exit code 1 when a topic carried no sample within "
                     "N ms (default: wait for one, no limit)")
    hz_options.add_argument(
        "--window", "-w", type=_window, default=_DEFAULT_WINDOW, metavar="WINDOW",
        help="window size, in number of messages, for calculating the rate "
             "(default %d)" % _DEFAULT_WINDOW)
    hz_options.add_argument(
        "--gap-reset-ms", type=_gap_reset, default=None, metavar="MS",
        help="interrupt threshold: an arrival interval longer than MS starts a new "
             "epoch -- the interval is dropped and the window is cleared; 0 or less "
             "switches the reset off. Default: adaptive, %d x the larger of %d ms and "
             "the mean interval of the window (the window keeps the epoch a reset "
             "ended until the new one starts, so a resume is judged against the period "
             "that stream had)"
             % (_GAP_RESET_FACTOR, _DEFAULT_GAP_RESET_MS))
    hz_options.add_argument(
        "--interval-ms", type=_interval, default=_DEFAULT_INTERVAL_MS, metavar="MS",
        help="how often a row is printed, in ms (default %d)"
             % _DEFAULT_INTERVAL_MS)
    hz_options.add_argument("--count", type=_positive_count, default=0,
                            help="stop after N rows (default: until interrupted)")
    completers.topic_names(hz.add_argument("topics", nargs="+", metavar="topic"))

    _global_options(parser)
    return parser


def build_parser():
    """The command line of astra topic (the group parser of astra_cli)."""
    return populate(argparse.ArgumentParser(prog=_PROGRAM, add_help=False))


def main(argv=None):
    """Entry point; returns the exit code."""
    arguments = list(sys.argv[1:] if argv is None else argv)
    # Only this process' records may reach stdout; everything else goes to stderr.
    toolkit.adopt_reporting_stdout()
    # A viewer must not broadcast on the channel it reads (section 3.5).
    astra.rcl.suppress_graph_discovery()
    parser = build_parser()
    options = parser.parse_args(arguments)
    if options.command is None:
        parser.error("no subcommand given")
    if options.command != "hz" and options.timeout_ms is None:
        # An absent --timeout-ms is the one-shot budget of section 3.4; hz keeps None,
        # which it reads as "wait for the first sample, no limit" (section 2.1.1).
        options.timeout_ms = _DEFAULT_TIMEOUT_MS
    if options.command == "echo" and options.yaml and options.json:
        parser.error("--yaml and --json are exclusive")
    try:
        if options.command == "list":
            return _command_list(options)
        if options.command == "info":
            return _command_info(options)
        if options.command == "type":
            return _command_type(options)
        if options.command == "echo":
            return _command_echo(options)
        return _command_hz(options)
    except _Failure as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure.message))
        return failure.code
    except astra.RclError as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME
    except astra_registry.RegistryError as failure:
        sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME
    except astra_codec.CodecError as failure:
        sys.stderr.write("%s: cannot decode the sample: %s\n" % (_PROGRAM, failure))
        return EXIT_RUNTIME


def _context(options):
    try:
        return astra.Context(domain_id=options.domain_id, backend=options.backend)
    except astra.RclError as failure:
        raise _Failure("cannot initialize domain %d%s: %s"
                       % (options.domain_id,
                          "" if not options.backend else " on backend '%s'" % options.backend,
                          failure))


def _require_usable_identity(topic):
    """The type identity a reader needs (the wording is toolkit's, section 3.2)."""
    try:
        toolkit.require_usable_identity(topic)
    except toolkit.DiscoveryError as failure:
        raise _Failure(str(failure))


def _absent_topic(name, timeout_ms):
    """The one wording for "this name is not in the graph", both paths."""
    return ("the topic '%s' is not in the domain graph after %d ms; nothing is "
            "publishing or subscribing to it" % (name, timeout_ms))


def _list_rows(options):
    """(record, publishers, subscribers) for every topic of the domain.

    The daemon answers from its resident graph cache: one question for the names and one
    per topic for the counts, none of them opening a domain. A daemon this process
    cannot use leaves the direct path, which is the answer this command always had
    (docs/design/astra_tools.md section 3.8.5).
    """
    session = daemon.session(options)
    if session is not None:
        topics = session.topics()
        if topics is not None:
            rows = []
            for topic in topics:
                counts = session.counts(topic.name)
                if counts is None:
                    break
                rows.append((topic, counts[0], counts[1]))
            else:
                return rows
    return _direct_list_rows(options)


def _direct_list_rows(options):
    context = _context(options)
    try:
        node = context.create_node("astra_tools_list")
        return [(topic, node.count_publishers(topic.name),
                 node.count_subscribers(topic.name))
                for topic in toolkit.snapshot_topics(node, options.timeout_ms)]
    finally:
        context.shutdown()


def _command_list(options):
    rows = _list_rows(options)
    if options.json:
        document = {"topics": [
            {"name": topic.name,
             "type_name": topic.type_name,
             "schema": topic.schema_hash,
             "publishers": publishers,
             "subscribers": subscribers}
            for topic, publishers, subscribers in rows]}
        sys.stdout.write(json.dumps(document) + "\n")
        return EXIT_OK
    headers = ["TOPIC", "TYPE", "PUBLISHER COUNT", "SUBSCRIPTION COUNT"]
    right_align = [False, False, True, True]
    if options.verbose:
        headers.append("SCHEMA")
        right_align.append(False)
    table = []
    for topic, publishers, subscribers in rows:
        row = [topic.name, topic.type_name or "-", str(publishers), str(subscribers)]
        if options.verbose:
            row.append(topic.schema_hash or "-")
        table.append(row)
    sys.stdout.write(toolkit.format_table(headers, table, right_align))
    return EXIT_OK


def _topic_details(options, topic_name):
    """(record, publishers, subscribers, endpoints) of one topic already in the graph.

    Writers first and readers second, so the endpoint block reads the same whichever
    path answered (section 3.8.5).
    """
    session = daemon.session(options)
    if session is not None:
        topic = session.wait_for_topic(topic_name, options.timeout_ms)
        if session.alive:
            if topic is None:
                raise _Failure(_absent_topic(topic_name, options.timeout_ms))
            counts = session.counts(topic_name)
            if counts is not None:
                endpoints = session.endpoints(topic_name)
                if endpoints is not None:
                    return topic, counts[0], counts[1], endpoints
    return _direct_topic_details(options, topic_name)


def _direct_topic_details(options, topic_name):
    context = _context(options)
    try:
        node = context.create_node("astra_tools_info")
        topic = toolkit.wait_for_topic(node, topic_name, options.timeout_ms)
        if topic is None:
            raise _Failure(_absent_topic(topic_name, options.timeout_ms))
        publishers = node.count_publishers(topic_name)
        subscribers = node.count_subscribers(topic_name)
        # Writers first, then readers: the two introspection queries are the two
        # directions of one astra_rcl graph call.
        endpoints = [(True, info) for info in node.get_publishers_info_by_topic(topic_name)]
        endpoints += [(False, info)
                      for info in node.get_subscriptions_info_by_topic(topic_name)]
        return topic, publishers, subscribers, endpoints
    finally:
        context.shutdown()


def _command_info(options):
    topic_name = toolkit.normalize_topic(options.topic)
    topic, publishers, subscribers, endpoints = _topic_details(options, topic_name)
    if options.json:
        document = {"name": topic.name,
                    "type_name": topic.type_name,
                    "schema": topic.schema_hash,
                    "publishers": publishers,
                    "subscribers": subscribers,
                    "qos": None,
                    "endpoints": [
                        {"guid": info.endpoint_gid,
                         "is_publisher": is_publisher,
                         "type_name": info.topic_type,
                         "schema": info.schema_hash}
                        for is_publisher, info in endpoints]}
        sys.stdout.write(json.dumps(document) + "\n")
        return EXIT_OK
    sys.stdout.write(toolkit.format_fields([
        ("Topic", topic.name),
        ("Type", topic.type_name or "-"),
        ("Schema", topic.schema_hash or "-"),
        ("Publisher count", str(publishers)),
        ("Subscription count", str(subscribers)),
        ("QoS", "unavailable (the discovery graph reports no remote endpoint QoS)"),
    ]))
    for is_publisher, info in endpoints:
        sys.stdout.write("  %s  %s  %s  %s\n"
                         % ("pub  " if is_publisher else "sub  ",
                            info.endpoint_gid,
                            info.topic_type or "-",
                            info.schema_hash or "-"))
    return EXIT_OK


def _type_records(options):
    """The record of each named topic; one timeout budget for the whole call.

    The daemon answers from the same budget and the same graph, so a name that is
    missing costs the wait once and then the same failure on either path (3.4, 3.8.5).
    """
    names = [toolkit.normalize_topic(topic) for topic in options.topics]
    session = daemon.session(options)
    if session is not None:
        deadline = toolkit.now_ms() + max(0, options.timeout_ms)
        records = []
        for name in names:
            topic = session.wait_for_topic(name, max(0, deadline - toolkit.now_ms()))
            if not session.alive:
                break
            if topic is None:
                raise _Failure(_absent_topic(name, options.timeout_ms))
            records.append(topic)
        else:
            return records
    return _direct_type_records(options, names)


def _direct_type_records(options, names):
    context = _context(options)
    try:
        node = context.create_node("astra_tools_type")
        deadline = toolkit.now_ms() + max(0, options.timeout_ms)
        topics = []
        for name in names:
            topic = toolkit.wait_for_topic(node, name, max(0, deadline - toolkit.now_ms()))
            if topic is None:
                raise _Failure(_absent_topic(name, options.timeout_ms))
            topics.append(topic)
        return topics
    finally:
        context.shutdown()


def _command_type(options):
    """Type name of each named topic, one line each; an absent topic is an error.

    The timeout is one budget for the whole call, not one per topic, so naming five
    topics does not turn a two second answer into ten.
    """
    topics = _type_records(options)
    if options.json:
        document = {"topics": [{"name": topic.name, "type_name": topic.type_name}
                               for topic in topics]}
        sys.stdout.write(json.dumps(document) + "\n")
        return EXIT_OK
    for topic in topics:
        sys.stdout.write("%s\n" % (topic.type_name or "-"))
    return EXIT_OK


def _resolve_field(message, path):
    """The value at a dotted path, with integers indexing sequences."""
    value = message
    walked = []
    for token in path.split("."):
        walked.append(token)
        if isinstance(value, dict):
            if token not in value:
                parent = ".".join(walked[:-1]) or "message"
                raise _Failure("no field '%s' in '%s'" % (token, parent))
            value = value[token]
        elif isinstance(value, (list, tuple)):
            try:
                index = int(token, 10)
            except ValueError:
                raise _Failure("'%s' is not an index into '%s'"
                               % (token, ".".join(walked[:-1])))
            if index < 0 or index >= len(value):
                raise _Failure("index %d is outside '%s' (%d elements)"
                               % (index, ".".join(walked[:-1]), len(value)))
            value = value[index]
        else:
            raise _Failure("'%s' is a scalar, so '%s' cannot be read from it"
                           % (".".join(walked[:-1]), token))
    return value


def _registry_failure(failure):
    """The one actionable wording for "this tool cannot decode that type"."""
    message = str(failure)
    if "--raw" not in message:
        message += " (for this topic use --raw to see the payload bytes)"
    return _Failure(message)


def _echo_decoded(options, topic, samples):
    """Print decoded samples; returns after the sample budget or on interrupt."""
    try:
        schemas = astra_registry.Registry()
        schemas.resolve(topic.type_name)
    except astra_registry.RegistryError as failure:
        raise _registry_failure(failure)
    printed = 0
    try:
        while not options.count or printed < options.count:
            sample = samples.take_serialized()
            if sample is None:
                time.sleep(toolkit.stream_poll_seconds())
                continue
            printed += 1
            type_name = sample.type_name or topic.type_name
            try:
                message = astra_codec.decode_payload(sample.payload, type_name, schemas.resolve)
            except astra_codec.CodecError as failure:
                sys.stderr.write("%s: a sample of '%s' is not a valid encoding of that type: "
                                 "%s\n" % (_PROGRAM, type_name, failure))
                continue
            if options.field:
                value = _resolve_field(message, options.field)
                if options.json:
                    sys.stdout.write(json.dumps(value) + "\n")
                else:
                    sys.stdout.write(yamlprint.dump(value))
                continue
            if options.json:
                document = {"topic": topic.name,
                            "type_name": sample.type_name,
                            "schema": sample.schema_hash,
                            "seq": sample.sequence_number,
                            "stamp": sample.stamp,
                            "message": message}
                if not options.no_arrived:
                    document["arrived"] = astra.rcl.format_stamp(*_now_stamp())
                sys.stdout.write(json.dumps(document) + "\n")
            else:
                sys.stdout.write(yamlprint.dump(message))
                sys.stdout.write("---\n")
            sys.stdout.flush()
    except KeyboardInterrupt:
        return EXIT_OK
    return EXIT_OK


def _now_stamp():
    nanoseconds = time.time_ns()
    return nanoseconds // 1000000000, nanoseconds % 1000000000


def _echo_raw(options, topic, samples):
    """Print the envelope and the payload bytes, the behaviour before decoding existed."""
    printed = 0
    try:
        while not options.count or printed < options.count:
            sample = samples.take_serialized()
            if sample is None:
                time.sleep(toolkit.stream_poll_seconds())
                continue
            printed += 1
            arrived = astra.rcl.format_stamp(*_now_stamp())
            if options.json:
                document = {"topic": topic.name,
                            "type_name": sample.type_name,
                            "schema": sample.schema_hash,
                            "seq": sample.sequence_number,
                            "stamp": sample.stamp}
                if not options.no_arrived:
                    document["arrived"] = arrived
                document["bytes"] = len(sample.payload)
                document["hex"] = toolkit.hex_dump(sample.payload, 32)
                sys.stdout.write(json.dumps(document) + "\n")
            else:
                sys.stdout.write("[%d] %s\n" % (printed, topic.name))
                fields = [("type_name", sample.type_name),
                          ("schema", sample.schema_hash),
                          ("seq", str(sample.sequence_number)),
                          ("stamp", sample.stamp)]
                if not options.no_arrived:
                    fields.append(("arrived", arrived))
                fields.append(("bytes", str(len(sample.payload))))
                fields.append(("hex", toolkit.hex_dump(sample.payload, 32)))
                sys.stdout.write(toolkit.format_fields(fields, 4))
            sys.stdout.flush()
    except KeyboardInterrupt:
        return EXIT_OK
    return EXIT_OK


def _command_echo(options):
    topic_name = toolkit.normalize_topic(options.topic)
    context = _context(options)
    try:
        node = context.create_node("astra_tools_echo")
        topic = toolkit.wait_for_topic(node, topic_name, options.timeout_ms)
        if topic is None:
            raise _Failure("the topic '%s' is not in the domain graph after %d ms; nothing is "
                           "publishing to it" % (topic_name, options.timeout_ms))
        _require_usable_identity(topic)
        samples = node.create_generic_subscription(
            topic.name, topic.type_name, topic.schema_hash, _READER_DEPTH,
            capacity=_READER_CAPACITY)
        if options.raw:
            return _echo_raw(options, topic, samples)
        return _echo_decoded(options, topic, samples)
    finally:
        context.shutdown()


#: The default of --window, the size ros2 topic hz defaults to as well: the newest N
#: arrival intervals of a topic are what its rates average over.
_DEFAULT_WINDOW = 10000

#: The default of --interval-ms: one row per topic a second, whatever the window holds.
#: The window and the print cadence are two clocks by design (section 2.1.1).
_DEFAULT_INTERVAL_MS = 1000

#: The columns of the hz table (section 4.1). The header is printed once for the whole
#: run; the rows follow row after row. SAMPLES is the number of arrival intervals the
#: window holds -- one fewer than the messages behind them, which is what --window caps.
_HZ_HEADERS = ("TOPIC", "RATE (Hz)", "MIN (Hz)", "MAX (Hz)", "SAMPLES")
_HZ_RIGHT_ALIGN = (False, True, True, True, True)

#: A row without a single new sample is a status, not a failure (section 2.1.1): the
#: window keeps what it holds and the row says why the numbers did not move.
_HZ_NO_MESSAGE = "no_new_message"
_HZ_NO_MESSAGE_TEXT = "no new message"
_HZ_WAITING_TEXT = "no new message (waiting for %s to appear)"

#: The floor of the adaptive interrupt threshold, in milliseconds: no arrival interval
#: shorter than this can be an interruption, whatever the topic publishes. It is a
#: scale, not the threshold: _GAP_RESET_FACTOR multiplies it too, so a 1 Hz topic --
#: whose period is exactly one floor -- does not report its own period as an outage.
_DEFAULT_GAP_RESET_MS = 1000

#: The factor of the adaptive threshold: an interruption is at least three periods long,
#: one period being the mean arrival interval the window holds. Three, because a topic
#: that publishes every ten seconds must not be "interrupted" every ten seconds, and
#: because the one second floor times this factor (3 s) is safely above the period of a
#: 1 Hz topic -- whose period is exactly the floor.
_GAP_RESET_FACTOR = 3.0

#: The statuses of a row that reports the shape of the stream rather than only its rate:
#: the row that ends an interruption ("restarted", with the length of the gap), and the
#: rows whose rate rests on a single interval until the window holds two ("warming_up",
#: which is a real number and not 0.00 -- a resumed 1 Hz stream reads 1.00 Hz at once).
_HZ_RESTARTED = "restarted"
_HZ_WARMING_UP = "warming_up"

#: The human readable suffix of those two rows. The wording of the first one is fixed:
#: "stream resumed after 30.1 s".
_HZ_RESTARTED_TEXT = "stream resumed after %.1f s"
_HZ_WARMING_TEXT = "warming up"


class _StopRequest(object):
    """A SIGINT that only raises a flag (section 3.4).

    The window loop is the only place that knows how to stop: it sits between two
    windows, with the readers still registered and the table half printed. A handler
    that tore the command down itself would reenter three levels of finally blocks,
    so this one sets a flag and does nothing else -- which is also what makes a second
    Ctrl-C a no-op instead of a traceback.
    """

    def __init__(self):
        self.stopped = False
        self._previous = None

    def install(self):
        try:
            self._previous = signal.signal(signal.SIGINT, self._handle)
        except ValueError:
            # Not the main thread, so no handler: the caller keeps KeyboardInterrupt
            # and _command_hz answers it the same way.
            self._previous = None
        return self

    def _handle(self, signum, frame):
        del signum, frame
        self.stopped = True

    def restore(self):
        if self._previous is not None:
            signal.signal(signal.SIGINT, self._previous)
            self._previous = None


class _HzReader(object):
    """One named topic of `astra topic hz`: its record, its reader and its window.

    A name the graph does not know yet -- or knows without a type identity a reader
    could be matched to -- is not an error any more: the command polls the graph while
    it runs, prints the waiting row, and starts measuring the moment the topic becomes
    readable. The reader then lives for the rest of the command, so a window boundary
    never costs a sample (section 2.1.1).
    """

    __slots__ = ("name", "topic", "reader", "intervals", "total", "last", "arrived",
                 "deadline", "reported", "gap_reset_ms", "restarted_after", "warming",
                 "clearing")

    def __init__(self, name, window, timeout_ms, gap_reset_ms):
        self.name = name
        self.topic = None
        self.reader = None
        #: The newest @p window arrival intervals, in seconds: what the rates average
        #: over. A deque, so the oldest interval leaves as the newest one arrives.
        self.intervals = collections.deque(maxlen=window)
        #: The sum of the intervals the window holds, kept as they come and go: the
        #: adaptive threshold then costs no pass over a window of ten thousand samples.
        self.total = 0.0
        #: The take time (ns) of the newest sample, or None until the first one arrives.
        self.last = None
        #: Samples taken since the previous row: what tells a quiet row from a busy one.
        self.arrived = 0
        #: None means no --timeout-ms was given: the command waits for a sample forever.
        self.deadline = (None if timeout_ms is None
                         else toolkit.now_ms() + max(0, timeout_ms))
        self.reported = False
        #: --gap-reset-ms as given: None is the adaptive threshold, 0 or less switches
        #: the reset off, a positive value is the threshold in milliseconds.
        self.gap_reset_ms = gap_reset_ms
        #: The length (s) of the interruption the previous sample ended, until the row
        #: that reports it consumes it: what makes that row name the gap.
        self.restarted_after = None
        #: True from an interruption until the window holds two intervals again: the
        #: rate of a one interval window is that interval, so the row says so.
        self.warming = False
        #: True when an interruption ended the epoch the window holds: the first
        #: interval of the new one drops it (see _remember).
        self.clearing = False

    def attach(self, node):
        """Create the reader once the graph can describe this topic."""
        if self.reader is not None:
            return
        record = toolkit.topic_record(node, self.name)
        if record is None:
            return
        try:
            toolkit.require_usable_identity(record)
        except toolkit.DiscoveryError as failure:
            # In the graph, but nothing a reader could be matched to: say so once and keep
            # the windows coming instead of turning a discovery race into an exit.
            if not self.reported:
                self.reported = True
                sys.stderr.write("%s: %s\n" % (_PROGRAM, failure))
            return
        self.topic = record
        # The rate needs arrivals only, so the reader is created from the identity the
        # graph reports and its bytes are never decoded (section 2.1).
        self.reader = node.create_generic_subscription(
            record.name, record.type_name, record.schema_hash, _READER_DEPTH,
            capacity=_READER_CAPACITY)

    def drain(self):
        """Take what the queue holds; True when it handed out a sample.

        A sample's interval is the time since the previous take, so whatever the queue
        held back arrives as the short intervals it arrived with.

        An interval longer than the interrupt threshold is not a publishing period: the
        stream stopped and started again, so that interval is dropped and the next
        interval starts a new epoch of the window. Keeping it would make a 1 Hz topic
        that paused for thirty seconds average a thirty second interval over a window
        that holds a handful of one second ones -- the wrong rate for as many rows as
        the window needs to flush it (section 2.1.1).
        """
        taken = False
        for _ in range(_READER_CAPACITY):
            if self.reader.take_serialized() is None:
                break
            arrived_at = time.monotonic_ns()
            if self.last is not None:
                interval = (arrived_at - self.last) / 1e9
                if not self._interrupted(interval):
                    self._remember(interval)
            self.last = arrived_at
            self.arrived += 1
            taken = True
        return taken

    def _interrupted(self, interval):
        """Start a new epoch if @p interval is an interruption; True when it did."""
        threshold = self.gap_threshold()
        if threshold is None or interval <= threshold:
            return False
        self.restarted_after = interval
        self.warming = True
        self.clearing = True
        return True

    def _remember(self, interval):
        """Append one arrival interval, keeping the sum in step with the deque.

        The window an interruption ended is dropped here, with the first interval of the
        new epoch, not when the interruption was recognised: between the two the rows
        keep reporting the rate of the epoch that ended -- the numbers the stream had
        before it went quiet -- and the row that names the gap is never a 0.00 row. No
        measurement mixes the epochs, because the clear precedes the append.
        """
        if self.clearing:
            self.intervals.clear()
            self.total = 0.0
            self.clearing = False
        if len(self.intervals) == self.intervals.maxlen:
            self.total -= self.intervals[0]
        self.intervals.append(interval)
        self.total += interval
        if self.warming and len(self.intervals) > 1:
            self.warming = False

    def mean_interval(self):
        """The mean arrival interval (s) of the window, or None while it is empty."""
        if not self.intervals:
            return None
        return self.total / len(self.intervals)

    def gap_threshold(self):
        """The interval (s) that separates a period from an interruption, or None.

        An explicit --gap-reset-ms of 0 or less switches the reset off and answers None;
        an explicit positive one is the threshold as given. Without the option the
        threshold is _GAP_RESET_FACTOR periods, one period being the larger of
        _DEFAULT_GAP_RESET_MS and the mean interval of the window -- which the window
        still holds right after an interruption ended the epoch before it, and which a
        stream that has measured nothing yet does not have.

        The floor alone would be a trap at exactly 1 Hz: one second is both the floor and
        the period there, so the threshold could not tell a period from an interruption
        and every interval of a healthy 1 Hz stream would start a new epoch.
        """
        if self.gap_reset_ms is not None:
            return self.gap_reset_ms / 1e3 if self.gap_reset_ms > 0 else None
        floor = _DEFAULT_GAP_RESET_MS / 1e3
        mean = self.mean_interval()
        return _GAP_RESET_FACTOR * max(floor, mean if mean is not None else 0.0)

    def overdue(self):
        """True when an explicit --timeout-ms passed without a single sample."""
        return (self.deadline is not None and self.last is None
                and toolkit.now_ms() >= self.deadline)

    def destroy(self):
        if self.reader is not None:
            self.reader.destroy()
            self.reader = None


def _attach_pending(node, entries):
    """Let the graph describe every topic that has no reader yet (section 2.1.1)."""
    for entry in entries:
        if entry.reader is None:
            entry.attach(node)


def _drain(entries):
    """Take what every reader holds; True when any of them handed out a sample."""
    taken = False
    for entry in entries:
        if entry.reader is not None:
            taken = entry.drain() or taken
    return taken


def _measure(entry, options):
    """One row of one topic: its numbers, and the note a human readable row carries.

    The window is the newest --window arrival intervals of this topic (section 2.1.1):
    rate = 1/mean(interval), min = 1/max(interval), max = 1/min(interval), and samples
    is how many intervals the window holds -- one fewer than the messages behind them.
    A topic that has not delivered a second sample has no interval yet, so its rates are
    0.0 and only the other topics of the row are meaningful.

    A row without a single new sample does not clear the measurement: the intervals stay
    in the window, the row reports the numbers they give and status no_new_message, so a
    topic that went quiet still shows what it did before it went quiet.

    Returns (row, note). The note is what the table row says after its numbers: the
    length of the interruption this row ends ("stream resumed after 30.1 s", status
    restarted), or the warming up marker of a row whose window a reset just cleared.
    """
    arrived, entry.arrived = entry.arrived, 0
    restarted, entry.restarted_after = entry.restarted_after, None
    row = {"topic": entry.name,
           "type_name": entry.topic.type_name if entry.topic is not None else "",
           "samples": len(entry.intervals),
           "window": int(options.window),
           "interval_ms": int(options.interval_ms),
           "rate_hz": 0.0,
           "min_rate_hz": 0.0,
           "max_rate_hz": 0.0,
           "mean_interval_ms": 0.0,
           "min_interval_ms": 0.0,
           "max_interval_ms": 0.0,
           "status": "ok" if arrived else _HZ_NO_MESSAGE}
    if restarted is not None:
        # The row that ends an interruption says so, and it names the gap: the numbers
        # beside it are the last ones the epoch that ended measured, because the window
        # is cleared by the first interval of the new epoch (_HzReader._remember).
        row["status"] = _HZ_RESTARTED
    elif arrived and entry.warming:
        # One interval is a measurement (1/interval) but not an average: say both.
        row["status"] = _HZ_WARMING_UP
    if entry.intervals:
        mean = entry.mean_interval()
        shortest = min(entry.intervals)
        longest = max(entry.intervals)
        row["rate_hz"] = 1.0 / mean if mean > 0.0 else 0.0
        row["min_rate_hz"] = 1.0 / longest if longest > 0.0 else 0.0
        row["max_rate_hz"] = 1.0 / shortest if shortest > 0.0 else 0.0
        row["mean_interval_ms"] = mean * 1e3
        row["min_interval_ms"] = shortest * 1e3
        row["max_interval_ms"] = longest * 1e3
    if restarted is not None:
        return row, _HZ_RESTARTED_TEXT % restarted
    if row["status"] == _HZ_WARMING_UP:
        return row, _HZ_WARMING_TEXT
    return row, None


def _row_cells(row):
    """The cells of one row, in the order of _HZ_HEADERS."""
    return [row["topic"],
            toolkit.format_double(row["rate_hz"], 2),
            toolkit.format_double(row["min_rate_hz"], 2),
            toolkit.format_double(row["max_rate_hz"], 2),
            str(row["samples"])]


def _table_formatter(entries):
    """The header line and a renderer for one row, widths fixed for the whole run.

    format_table() takes its column widths from the rows it is handed, which fits a
    table printed in one piece; this one gains a row every window, so the widths come
    from what does not change while the command runs -- the header and the topic names
    -- and the line of the hundredth window lines up with the line of the first.
    """
    widths = [len(header) for header in _HZ_HEADERS]
    widths[0] = max([widths[0]] + [len(entry.name) for entry in entries])

    def render(cells):
        pieces = []
        for column, cell in enumerate(cells):
            if column + 1 == len(cells):
                pieces.append(cell)
            elif _HZ_RIGHT_ALIGN[column]:
                pieces.append(cell.rjust(widths[column]))
            else:
                pieces.append(cell.ljust(widths[column]))
        return "  ".join(pieces).rstrip() + "\n"

    return render(_HZ_HEADERS), render


def _print_row_set(entries, options, render):
    """One row per topic: the table line, or one NDJSON object of the same numbers."""
    for entry in entries:
        row, note = _measure(entry, options)
        if options.json:
            sys.stdout.write(json.dumps(row) + "\n")
            continue
        line = render(_row_cells(row))
        if note is not None:
            line = line.rstrip("\n") + "  " + note + "\n"
        elif row["status"] == _HZ_NO_MESSAGE:
            marker = (_HZ_WAITING_TEXT % entry.name if entry.reader is None
                      else _HZ_NO_MESSAGE_TEXT)
            line = line.rstrip("\n") + "  " + marker + "\n"
        sys.stdout.write(line)
    sys.stdout.flush()


def _print_windows(options, entries, stop, node):
    """One row per topic every --interval-ms, until --count rows or the operator stops us.

    The window and the print cadence are two clocks: samples are taken continuously, so a
    row boundary costs no arrival, and a row is printed every --interval-ms over whatever
    the window holds at that moment. That is the split ros2 topic hz has, and it is what
    keeps a slow topic from reporting a rate built on a single interval.

    Returns EXIT_RUNTIME only for an explicit --timeout-ms that passed without a single
    sample; everything else -- a topic that is not in the graph yet, a row without a
    sample -- is a row and the command keeps going (section 2.1.1).
    """
    header, render = _table_formatter(entries)
    if not options.json:
        sys.stdout.write(header)
        sys.stdout.flush()
    interval_ns = options.interval_ms * 1000000
    graph_poll_ns = toolkit.poll_interval_ms() * 1000000
    printed = 0
    now = time.monotonic_ns()
    next_row = now + interval_ns
    next_poll = now
    while not stop.stopped and (not options.count or printed < options.count):
        taken = _drain(entries)
        now = time.monotonic_ns()
        if now >= next_poll:
            _attach_pending(node, entries)
            next_poll = now + graph_poll_ns
        if now >= next_row:
            # A row the interrupt cut short is not a measurement: what was measured are
            # the rows that went out.
            if stop.stopped:
                break
            printed += 1
            _print_row_set(entries, options, render)
            next_row += interval_ns
            if next_row <= now:
                # A row that fell behind (a blocked write) does not come as a burst.
                next_row = now + interval_ns
            late = [entry for entry in entries if entry.overdue()]
            if late:
                for entry in late:
                    sys.stderr.write(
                        "%s: no sample arrived on '%s' within %d ms; --timeout-ms ends the "
                        "run when nothing has arrived yet (without it hz keeps waiting)\n"
                        % (_PROGRAM, entry.name, options.timeout_ms))
                return EXIT_RUNTIME
            continue
        if not taken:
            time.sleep(min(toolkit.stream_poll_seconds(), (next_row - now) / 1e9))
    return EXIT_OK


def _command_hz(options):
    """The publishing rate of every named topic, one row every --interval-ms.

    Exit codes: 0 when --count rows were printed or the operator interrupted the command,
    1 only when an explicit --timeout-ms passed without a single sample, 2 for a usage
    error. A topic that carries no data, or that is not in the graph yet, is a waiting
    row -- never an exit (section 2.1.1).
    """
    names = [toolkit.normalize_topic(topic) for topic in options.topics]
    context = _context(options)
    try:
        node = context.create_node("astra_tools_hz")
        entries = [_HzReader(name, options.window, options.timeout_ms,
                             options.gap_reset_ms) for name in names]
        stop = _StopRequest().install()
        try:
            return _print_windows(options, entries, stop, node)
        finally:
            for entry in entries:
                entry.destroy()
            stop.restore()
    except KeyboardInterrupt:
        # A second Ctrl-C, or a caller that is not the main thread and so left the
        # default handler in place: the command stops quietly either way.
        return EXIT_OK
    finally:
        context.shutdown()

if __name__ == "__main__":
    sys.exit(main())
