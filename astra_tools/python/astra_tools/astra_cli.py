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
"""astra: the one entry point of the tool set (docs/design/astra_tools.md section 2).

The command line is the shape astra_tools/README.md documents: one `astra` command
with a group per subject -- `astra topic <command>`, `astra node <command>`. The
groups are the two modules next to this file; this module names them, hands a group
the rest of the vector and lets it parse, so each group keeps exactly one argument
parser and the options of a command are the ones `astra topic <command> --help`
prints.

`astra --help` is the parser's own output and has two sections: Commands, one line
per group, and Options, the flags this level takes. The groups of the README that are
not delivered yet (param, doctor, component, service) are named here and nowhere
else: naming them is what keeps --help the README shape, and asking for one is a
usage error with a reason instead of the "unknown command" a typo would also produce.

Everything a group prints is a record on stdout; every diagnostic is a line on
stderr. Exit codes: 0 success (an empty answer included), 1 runtime failure,
2 usage error.
"""

import argparse
import os
import sys

from . import daemon
from . import daemon_cli
from . import node_cli
from . import topic_cli

EXIT_OK = 0
EXIT_USAGE = 2

_PROGRAM = "astra"

#: The delivered groups: the module that parses the rest of the vector, and the one
#: line `astra --help` prints next to the name.
_GROUPS = {
    "topic": (topic_cli, "what is on the wire"),
    "node": (node_cli, "the nodes of the domain"),
    "daemon": (daemon_cli, "the resident graph query service (docs 3.8)"),
}

#: The groups of astra_tools/README.md that this version does not deliver.
_PLANNED = {
    "param": "parameters of a node",
    "doctor": "system diagnosis",
    "component": "component query and management",
    "service": "service query and call",
}


def build_parser():
    """The command line of `astra` itself: the group names and -h/--help.

    A group parses everything after its name, so this parser knows the group names
    and nothing about their commands. It is what renders `astra --help` -- Commands
    and Options, both built from the two tables below -- and main() dispatches on
    those same tables, so a group cannot be in the help and missing from the
    dispatcher (or the other way round).
    """
    parser = argparse.ArgumentParser(
        prog=_PROGRAM, add_help=False, usage="%(prog)s <group> <command> [<args>]")
    commands = parser.add_subparsers(dest="group", metavar="<group>", title="Commands")
    for name, (module, summary) in _GROUPS.items():
        # The group fills the subparser in itself, so its commands are declared once:
        # here they are what argcomplete completes, in the group module they are what
        # its own main() parses and what its help prints.
        module.populate(commands.add_parser(name, add_help=False, help=summary))
    for name, summary in _PLANNED.items():
        commands.add_parser(name, add_help=False, help="(planned) " + summary)
    options = parser.add_argument_group("Options")
    options.add_argument("-h", "--help", action="help",
                         help="show this help and exit")
    options.add_argument("--no-daemon", action="store_true",
                         help="query the domain directly, never through the daemon")
    return parser


def usage():
    """The text of `astra --help`: the parser's Commands and Options, nothing else."""
    return build_parser().format_help()


def _delivered():
    """The delivered group names, spelled the way the usage errors quote them."""
    return ", ".join("'%s'" % name for name in _GROUPS)


def main(argv=None):
    """Entry point; returns the exit code."""
    arguments = list(sys.argv[1:] if argv is None else argv)
    if "_ARGCOMPLETE" in os.environ:
        # argcomplete, when installed, answers its own protocol instead of running the
        # tool (complete.py): it reads COMP_LINE and writes the candidates to fd 8, so
        # it has to run before anything reads argv -- the generated shell function
        # calls astra with no arguments at all. Without the package this is a no-op.
        from . import complete
        complete.serve_argcomplete(build_parser)
    if arguments and arguments[0] == "--no-daemon":
        # The one option that belongs to the command and not to a group (3.8.4): every
        # command of every group reads it back, so it is answered before a group parses.
        os.environ[daemon.DISABLE_ENV] = "1"
        arguments = arguments[1:]
    if arguments and arguments[0] in ("-h", "--help", "help"):
        sys.stdout.write(usage())
        return EXIT_OK
    if not arguments:
        sys.stderr.write(usage())
        return EXIT_USAGE
    if arguments[0] == "__complete":
        # The hidden interface of the shell completion (complete.py); it takes the
        # words of the line and prints candidates, so it is not a group.
        from . import complete
        return complete.main(arguments[1:])
    group = arguments[0]
    if group in _GROUPS:
        return _GROUPS[group][0].main(arguments[1:])
    if group in _PLANNED:
        sys.stderr.write("%s: '%s' is planned (%s) and not implemented yet; the delivered "
                         "groups are %s\n"
                         % (_PROGRAM, group, _PLANNED[group], _delivered()))
        return EXIT_USAGE
    if group.startswith("-"):
        sys.stderr.write("%s: the options of a group come after it: "
                         "'astra <group> <command> --json' (see --help)\n" % _PROGRAM)
        return EXIT_USAGE
    sys.stderr.write("%s: unknown group '%s'; the delivered groups are %s (see --help)\n"
                     % (_PROGRAM, group, _delivered()))
    return EXIT_USAGE


if __name__ == "__main__":
    sys.exit(main())
