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
* hz     the publishing rate of each named topic, window after window: one row
         per topic per --window-ms, until --count windows are measured or the
         operator interrupts it (the shape of ros2 topic hz).

Everything above the codec is astra_rclpy: the context, the node, the graph queries,
the type registry and the decoder all come from that package, and the commands below
only decide what to ask and how to print it (section 4.4 of the design document).

Everything the command prints is a record on stdout; every diagnostic is a line
on stderr that starts with "astra topic:". Exit codes: 0 success (an empty
answer included), 1 runtime failure, 2 usage error.
"""

import argparse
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


def _window(text):
    try:
        value = int(text, 10)
    except ValueError:
        raise argparse.ArgumentTypeError(
            "'%s' is not a measurement window in [100, 600000] ms" % text)
    if value < 100 or value > 600000:
        raise argparse.ArgumentTypeError(
            "'%s' is not a measurement window in [100, 600000] ms" % text)
    return value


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
                             help="publishing rate of each topic, window after window "
                                  "until interrupted")
    hz_options = _global_options(
        hz, defaults=False,
        timeout_help="give up with exit code 1 when a topic carried no sample within "
                     "N ms (default: wait for one, no limit)")
    hz_options.add_argument(
        "--window-ms", type=_window, default=1000,
        help="measurement window of each topic in ms (default 1000)")
    hz_options.add_argument("--count", type=_positive_count, default=0,
                            help="stop after N windows (default: until interrupted)")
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


#: The columns of the hz table (section 4.1). The header is printed once for the whole
#: run; the rows follow window after window.
_HZ_HEADERS = ("TOPIC", "RATE (Hz)", "MIN (Hz)", "MAX (Hz)", "SAMPLES", "WINDOW (s)")
_HZ_RIGHT_ALIGN = (False, True, True, True, True, True)

#: A window without a single sample is a status, not a failure (section 2.1.1): the row
#: keeps the newest measurement it had and says why the numbers did not move.
_HZ_NO_MESSAGE = "no_new_message"
_HZ_NO_MESSAGE_TEXT = "no new message"
_HZ_WAITING_TEXT = "no new message (waiting for %s to appear)"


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
    """One named topic of `astra topic hz`: its record, its reader and its newest row.

    A name the graph does not know yet -- or knows without a type identity a reader
    could be matched to -- is not an error any more: the command polls the graph while
    it runs, prints the waiting row, and starts measuring the moment the topic becomes
    readable. The reader then lives for the rest of the command, so a window boundary
    never costs a sample (section 2.1.1).
    """

    __slots__ = ("name", "topic", "reader", "previous", "deadline", "reported")

    def __init__(self, name, timeout_ms):
        self.name = name
        self.topic = None
        self.reader = None
        #: The newest row that carried samples; a quiet window reports it again.
        self.previous = None
        #: None means no --timeout-ms was given: the command waits for a sample forever.
        self.deadline = (None if timeout_ms is None
                         else toolkit.now_ms() + max(0, timeout_ms))
        self.reported = False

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

    def drain(self, arrivals):
        """Take what the queue of this window holds; one pass empties it."""
        for _ in range(_READER_CAPACITY):
            if self.reader.take_serialized() is None:
                break
            arrivals.append(time.monotonic_ns())

    def overdue(self):
        """True when an explicit --timeout-ms passed without a single sample."""
        return (self.deadline is not None and self.previous is None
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


def _collect_window(entries, window_ns, stop, node):
    """The take time (ns) of every sample each topic handed out inside one window.

    The graph is polled while the window runs: a topic that appears in the middle of one
    is measured in that same window instead of the next, and the rows of a topic that was
    absent stay the waiting ones without delaying it.
    """
    arrivals = [[] for _ in entries]
    started = time.monotonic_ns()
    window_end = started + window_ns
    poll_ns = toolkit.poll_interval_ms() * 1000000
    next_poll = started
    while not stop.stopped:
        taken = False
        for entry, window_arrivals in zip(entries, arrivals):
            if entry.reader is not None:
                before = len(window_arrivals)
                entry.drain(window_arrivals)
                taken = taken or len(window_arrivals) > before
        now = time.monotonic_ns()
        if now >= next_poll:
            _attach_pending(node, entries)
            next_poll = now + poll_ns
        if now >= window_end:
            break
        if not taken:
            time.sleep(min(toolkit.stream_poll_seconds(), (window_end - now) / 1e9))
    return arrivals


def _empty_row(entry, window_ms):
    """The row of a topic that never delivered a sample: nothing to measure yet."""
    return {"topic": entry.name,
            "type_name": entry.topic.type_name if entry.topic is not None else "",
            "samples": 0,
            "window_ms": int(window_ms),
            "rate_hz": 0.0,
            "min_rate_hz": 0.0,
            "max_rate_hz": 0.0,
            "mean_interval_ms": 0.0,
            "min_interval_ms": 0.0,
            "max_interval_ms": 0.0,
            "status": _HZ_NO_MESSAGE}


def _measure_window(entry, arrivals, window_ms):
    """One window of one topic: a row of the table and one NDJSON object (section 4.2).

    A window with samples reports its own intervals: avg = (samples-1)/span, min =
    1/max_interval, max = 1/min_interval, over the take times inside this window. Fewer
    than two samples carry no interval, so the rates of such a window are 0.0.

    A window without a sample does not clear the measurement: it reports samples 0 and
    status no_new_message, and keeps the rate columns of the newest window that had
    samples, so a topic that goes quiet still shows what it did before it went quiet.
    """
    if arrivals:
        samples = len(arrivals)
        span = (arrivals[-1] - arrivals[0]) / 1e9 if samples > 1 else 0.0
        intervals = [(arrivals[index] - arrivals[index - 1]) / 1e9
                     for index in range(1, samples)]
        minimum_interval = min(intervals) if intervals else 0.0
        maximum_interval = max(intervals) if intervals else 0.0
        row = {"topic": entry.name,
               "type_name": entry.topic.type_name,
               "samples": samples,
               "window_ms": int(window_ms),
               "rate_hz": (samples - 1) / span if span > 0 else 0.0,
               "min_rate_hz": 1.0 / maximum_interval if maximum_interval > 0 else 0.0,
               "max_rate_hz": 1.0 / minimum_interval if minimum_interval > 0 else 0.0,
               "mean_interval_ms": span / (samples - 1) * 1e3 if samples > 1 else 0.0,
               "min_interval_ms": minimum_interval * 1e3,
               "max_interval_ms": maximum_interval * 1e3,
               "status": "ok"}
        entry.previous = dict(row)
        return row
    if entry.previous is None:
        return _empty_row(entry, window_ms)
    row = dict(entry.previous)
    row["samples"] = 0
    row["window_ms"] = int(window_ms)
    row["status"] = _HZ_NO_MESSAGE
    return row


def _row_cells(row):
    """The cells of one row, in the order of _HZ_HEADERS."""
    return [row["topic"],
            toolkit.format_double(row["rate_hz"], 2),
            toolkit.format_double(row["min_rate_hz"], 2),
            toolkit.format_double(row["max_rate_hz"], 2),
            str(row["samples"]),
            toolkit.format_double(row["window_ms"] / 1e3, 3)]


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


def _print_windows(options, entries, stop, node):
    """One row per topic per window, until --count is spent or the operator stops us.

    Returns EXIT_RUNTIME only for an explicit --timeout-ms that passed without a single
    sample; everything else -- a topic that is not in the graph yet, a window without a
    sample -- is a row and the command keeps going (section 2.1.1).
    """
    header, render = _table_formatter(entries)
    if not options.json:
        sys.stdout.write(header)
        sys.stdout.flush()
    window_ns = options.window_ms * 1000000
    measured = 0
    while not stop.stopped and (not options.count or measured < options.count):
        arrivals = _collect_window(entries, window_ns, stop, node)
        # A window the interrupt cut short is not a measurement: what was measured are
        # the windows that were printed.
        if stop.stopped:
            break
        measured += 1
        for entry, times in zip(entries, arrivals):
            row = _measure_window(entry, times, options.window_ms)
            if options.json:
                sys.stdout.write(json.dumps(row) + "\n")
                continue
            line = render(_row_cells(row))
            if row["status"] == _HZ_NO_MESSAGE:
                marker = (_HZ_WAITING_TEXT % entry.name if entry.reader is None
                          else _HZ_NO_MESSAGE_TEXT)
                line = line.rstrip("\n") + "  " + marker + "\n"
            sys.stdout.write(line)
        sys.stdout.flush()
        late = [entry for entry in entries if entry.overdue()]
        if late:
            for entry in late:
                sys.stderr.write(
                    "%s: no sample arrived on '%s' within %d ms; --timeout-ms ends the run "
                    "when nothing has arrived yet (without it hz keeps waiting)\n"
                    % (_PROGRAM, entry.name, options.timeout_ms))
            return EXIT_RUNTIME
    return EXIT_OK


def _command_hz(options):
    """The publishing rate of every named topic, window after window.

    Exit codes: 0 when --count windows were measured or the operator interrupted the
    command, 1 only when an explicit --timeout-ms passed without a single sample, 2 for
    a usage error. A topic that carries no data, or that is not in the graph yet, is a
    waiting row per window -- never an exit (section 2.1.1).
    """
    names = [toolkit.normalize_topic(topic) for topic in options.topics]
    context = _context(options)
    try:
        node = context.create_node("astra_tools_hz")
        entries = [_HzReader(name, options.timeout_ms) for name in names]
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
