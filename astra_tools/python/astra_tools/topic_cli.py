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
* hz     the publishing rate of each named topic: one measurement window per
         topic, then one summary row for each.

Everything above the codec is astra_rclpy: the context, the node, the graph queries,
the type registry and the decoder all come from that package, and the commands below
only decide what to ask and how to print it (section 4.4 of the design document).

Everything the command prints is a record on stdout; every diagnostic is a line
on stderr that starts with "astra topic:". Exit codes: 0 success (an empty
answer included), 1 runtime failure, 2 usage error.
"""

import argparse
import json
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
                         help="how long to wait for graph data (default 2000)")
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
                             help="publishing rate of each topic, one row per topic")
    _global_options(hz, defaults=False).add_argument(
        "--window-ms", type=_window, default=1000,
        help="measurement window of each topic in ms (default 1000)")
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


def _measure_hz(node, topic, options):
    """Arrival statistics of one topic over one measurement window.

    The reader lives no longer than its own window: `astra topic hz` with several
    topics measures them one after the other on the same node, so the readers of
    earlier topics do not accumulate. The returned dict is one row of the table and
    one element of the JSON document.
    """
    # The rate needs arrivals only, so the reader is created from the identity the
    # graph reports and its bytes are never decoded (section 2.1).
    reader = node.create_generic_subscription(
        topic.name, topic.type_name, topic.schema_hash, _READER_DEPTH,
        capacity=_READER_CAPACITY)
    try:
        # Wait for the first sample: the graph can report a topic before its writer
        # matched this reader, and a rate over an empty window would be a lie.
        arrivals = []
        deadline = toolkit.now_ms() + options.timeout_ms
        while toolkit.now_ms() <= deadline:
            if reader.take_serialized() is not None:
                arrivals.append(time.monotonic_ns())
                break
            time.sleep(toolkit.stream_poll_seconds())
        if not arrivals:
            raise _Failure("no sample arrived on '%s' within %d ms; the topic exists but "
                           "nothing matched this reader" % (topic.name, options.timeout_ms))

        window_end = arrivals[0] + options.window_ms * 1000000
        while toolkit.now_ms() * 1000000 <= window_end:
            if reader.take_serialized() is not None:
                arrivals.append(time.monotonic_ns())
                if arrivals[-1] >= window_end:
                    break
                continue
            time.sleep(toolkit.stream_poll_seconds())
    finally:
        reader.destroy()

    samples = len(arrivals)
    window_seconds = (arrivals[-1] - arrivals[0]) / 1e9
    intervals = [(arrivals[index] - arrivals[index - 1]) / 1e9
                 for index in range(1, samples)]
    minimum_interval = min(intervals) if intervals else 0.0
    maximum_interval = max(intervals) if intervals else 0.0
    mean_interval = window_seconds / (samples - 1) if samples > 1 else 0.0
    average_rate = (samples - 1) / window_seconds if window_seconds > 0 else 0.0
    minimum_rate = 1.0 / maximum_interval if maximum_interval > 0 else 0.0
    maximum_rate = 1.0 / minimum_interval if minimum_interval > 0 else 0.0
    return {"topic": topic.name,
            "type_name": topic.type_name,
            "samples": samples,
            "window_ms": int(window_seconds * 1e3),
            "rate_hz": average_rate,
            "min_rate_hz": minimum_rate,
            "max_rate_hz": maximum_rate,
            "mean_interval_ms": mean_interval * 1e3,
            "min_interval_ms": minimum_interval * 1e3,
            "max_interval_ms": maximum_interval * 1e3}


def _command_hz(options):
    """Measure every named topic in turn: one window each, one summary row each."""
    names = [toolkit.normalize_topic(topic) for topic in options.topics]
    context = _context(options)
    try:
        node = context.create_node("astra_tools_hz")
        rows = []
        for name in names:
            topic = toolkit.wait_for_topic(node, name, options.timeout_ms)
            if topic is None:
                raise _Failure("the topic '%s' is not in the domain graph after %d ms; nothing "
                               "is publishing to it" % (name, options.timeout_ms))
            _require_usable_identity(topic)
            rows.append(_measure_hz(node, topic, options))
        if options.json:
            sys.stdout.write(json.dumps({"topics": rows}) + "\n")
            return EXIT_OK
        table = [[row["topic"],
                  toolkit.format_double(row["rate_hz"], 2),
                  toolkit.format_double(row["min_rate_hz"], 2),
                  toolkit.format_double(row["max_rate_hz"], 2),
                  str(row["samples"]),
                  toolkit.format_double(row["window_ms"] / 1e3, 3)]
                 for row in rows]
        sys.stdout.write(toolkit.format_table(
            ["TOPIC", "RATE (Hz)", "MIN (Hz)", "MAX (Hz)", "SAMPLES", "WINDOW (s)"], table,
            [False, True, True, True, True, True]))
        return EXIT_OK
    finally:
        context.shutdown()


if __name__ == "__main__":
    sys.exit(main())
