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
"""astra __complete: the candidates the shell consumes, one per line.

This is the half of the completion that knows the command line; the other half is
share/astra/completion/astra.bash, which hands it the words bash already has and
puts the answer into COMPREPLY (docs/06-install-layout.md section 5). The command is
hidden: it is not a group, it appears in no help text, and it is the only interface
between the two halves.

The words arrive as COMP_WORDS without the program name -- everything after "astra"
up to the word under the cursor, the last of them being the word itself, possibly
empty. COMP_CWORD travels in ASTRA_COMP_CWORD, so a cursor that is not at the end of
the line asks about the words in front of it and nothing else.

The static part of the answer is the parser tree of astra_cli, read back through
argparse: groups, commands and option strings are exactly what --help prints. A
position that holds a name has an action carrying a completer (completers.py), which
is where a topic or a node name comes from; nothing of the stack is touched until
such a position is reached.
"""

import argparse
import os
import sys

from . import toolkit

EXIT_OK = 0

#: The name of the hidden command; not a group and not in any help text.
_COMMAND = "__complete"

#: The environment variable the completion script uses to pass COMP_CWORD along.
_CWORD = "ASTRA_COMP_CWORD"


def main(words=None):
    """Entry point of astra __complete; returns the exit code, which is always 0."""
    # Only this process' records may reach stdout: a vendor warning on fd 1 would be
    # read as a candidate by the shell.
    toolkit.adopt_reporting_stdout()
    arguments = list(sys.argv[1:] if words is None else words)
    limit = _cursor(arguments)
    if limit is not None:
        arguments = arguments[:limit]
    if arguments:
        complete_words, prefix = arguments[:-1], arguments[-1]
    else:
        complete_words, prefix = [], ""
    try:
        from . import astra_cli
        found = candidates(astra_cli.build_parser, complete_words, prefix)
    except Exception:  # a tab never reports: silence is this command's contract
        found = []
    seen = set()
    for candidate in found:
        if candidate not in seen:
            seen.add(candidate)
            sys.stdout.write(candidate + "\n")
    sys.stdout.flush()
    return EXIT_OK


def serve_argcomplete(build_parser):
    """Answer a shell that asked through argcomplete's protocol, when it is installed.

    register-python-argcomplete astra -- the optional, ROS 2 shaped path of
    docs/06-install-layout.md section 5 -- sets _ARGCOMPLETE and calls astra with the
    words of the line; argcomplete prints the candidates and exits. Nothing happens
    without the package: the bundled script is the zero dependency path, and it needs
    none of this.
    """
    try:
        from argcomplete import autocomplete
    except ImportError:
        return
    toolkit.adopt_reporting_stdout()
    autocomplete(build_parser(), exclude=["-h", "--help"],
                 always_complete_options=False)


def candidates(build_parser, words, prefix):
    """The candidates for the prefix after the complete words."""
    parser = build_parser()
    values = {}
    pending = None          # an option whose value is the next word
    index = 0               # the positional of the parser the cursor is at
    for word in words:
        if pending is not None:
            values[pending.dest] = word
            pending = None
            continue
        action = _option(parser, word)
        if action is not None:
            if action.nargs == 0:
                values[action.dest] = True
            else:
                pending = action
            continue
        subparsers = _subparsers(parser)
        if subparsers is not None and word in subparsers.choices:
            parser = subparsers.choices[word]
            index = 0
            continue
        index = _consume(parser, index)
    if pending is not None:
        return []           # the next word is the value of an option: no candidates
    if prefix.startswith("-"):
        return _option_strings(parser, prefix)
    positionals = _positionals(parser)
    if index >= len(positionals):
        return []
    action = positionals[index]
    subparsers = _subparsers(parser)
    if subparsers is not None and action is subparsers:
        return [name for name in subparsers.choices if name.startswith(prefix)]
    completer = getattr(action, "completer", None)
    if completer is None:
        return []
    return completer(prefix, _namespace(values))


def _cursor(arguments):
    """How many words the shell asked about, or None when it did not say."""
    text = os.environ.get(_CWORD)
    if text is None:
        return None
    try:
        value = int(text, 10)
    except ValueError:
        return None
    if value < 0 or value > len(arguments):
        return None
    return value


def _option(parser, word):
    """The action of the parser that declares the word as an option, or None."""
    for action in parser._actions:  # argparse offers no public query of its actions
        if word in action.option_strings:
            return action
    return None


def _option_strings(parser, prefix):
    """Every option spelling of the parser that starts with the prefix."""
    return [spelling
            for action in parser._actions
            for spelling in action.option_strings
            if spelling.startswith(prefix)]


def _subparsers(parser):
    """The subcommand action of the parser, or None."""
    for action in parser._actions:
        if isinstance(action, argparse._SubParsersAction):
            return action
    return None


def _positionals(parser):
    """The value taking actions of the parser, in the order they are declared."""
    return [action for action in parser._actions if not action.option_strings]


def _consume(parser, index):
    """The positional index after one more value; '+' and '*' keep accepting names."""
    positionals = _positionals(parser)
    if index >= len(positionals):
        return index
    if positionals[index].nargs not in ("+", "*"):
        return index + 1
    return index


def _namespace(values):
    """The options typed so far, in the shape a completer reads them from."""
    namespace = argparse.Namespace(domain_id=0, backend=None, no_daemon=False)
    for name, value in values.items():
        if name == "domain_id":
            try:
                value = int(value)
            except (TypeError, ValueError):
                continue
        setattr(namespace, name, value)
    return namespace
