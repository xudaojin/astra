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
#
# The bash completion of astra (docs/06-install-layout.md section 5):
#
#   source <prefix>/share/astra/completion/astra.bash
#
# setup.bash sources this file, so an installed prefix completes without editing
# .bashrc. The candidates are not written down here: astra __complete prints them,
# one per line -- the groups and commands the CLI knows, and the topic and node
# names that exist in the domain right now. This file only hands the words of the
# line over and puts the answer into COMPREPLY, which is what keeps the command
# line and its completion one fact (docs/design/astra_tools.md section 2).
#
# bash 4 or newer: mapfile is what turns the lines into an array.

_astra_completion()
{
    local -a candidates

    # Directly after the command name there is no word to complete.
    if [ "${COMP_CWORD}" -eq 0 ]; then
        return 0
    fi
    if ! command -v astra > /dev/null 2>&1; then
        return 0
    fi
    # COMP_WORDS without the program name, up to the word under the cursor: the last
    # element is the (possibly empty) word being completed, and every element before
    # it is a word the user already accepted. COMP_CWORD travels along, so a cursor
    # that is not at the end of the line asks about the same words.
    mapfile -t candidates < <(
        ASTRA_COMP_CWORD="${COMP_CWORD}" astra __complete "${COMP_WORDS[@]:1}" 2> /dev/null
    )
    COMPREPLY=("${candidates[@]}")
    # A topic or node name is a path and another Tab completes deeper into it, so
    # bash must not append the space a command name gets. compopt fails outside a
    # completion function, which is why its diagnostic is dropped.
    case "${COMPREPLY[0]-}" in
        /*) compopt -o nospace 2> /dev/null ;;
    esac
    return 0
}

complete -F _astra_completion astra
