#!/bin/sh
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
# The behaviour of an installed Astra prefix, case by case (docs/06-install-layout.md
# section 5). This is the shell half of the CTest astra.installed_setup; its CMake half
# (check_installed_setup.cmake) configures and installs the prefix and then runs this.
#
#   check_installed_setup.sh <prefix> <work-dir>
#
# Every case starts from an empty environment (`env -i`), so the scripts set a
# variable is the only reason it is there. The cases are the promises of setup.sh:
# the five variables, the command and the Python package they reach, find_package(astra)
# through CMAKE_PREFIX_PATH alone, one entry per variable after a second source, POSIX sh
# and set -u, any working directory, and no output unless ASTRA_TRACE_SETUP_FILES asks
# for it.

set -eu

prefix=${1:?usage: check_installed_setup.sh <prefix> <work-dir>}
work=${2:?usage: check_installed_setup.sh <prefix> <work-dir>}

checks=0
pass() { checks=$((checks + 1)); printf '  ok: %s\n' "$1"; }
fail() {
    printf '  FAIL: %s\n' "$1" >&2
    if [ $# -gt 1 ]; then printf '%s\n' "$2" >&2; fi
    exit 1
}

# A bash or sh snippet with an empty environment: $1 is the prefix, further arguments
# follow it. Nothing of the build tree and nothing of a previous install leaks in.
# XDG_RUNTIME_DIR keeps this check out of the real user session: the first graph
# command auto-starts a daemon, and without a private runtime dir it would socket
# into /tmp/astra (or /run/user/<uid>) and outlive the test.
_runtime_dir="${prefix%/}/.setup-check-runtime"
mkdir -p "${_runtime_dir}"
in_bash() { _snippet=$1; shift; env -i XDG_RUNTIME_DIR="${_runtime_dir}" bash -c "${_snippet}" astra-setup-check "${prefix}" "$@"; }
in_sh() { _snippet=$1; shift; env -i XDG_RUNTIME_DIR="${_runtime_dir}" sh -c "${_snippet}" astra-setup-check "${prefix}" "$@"; }

# --- the three files the install carries -------------------------------------
for _script in setup.sh setup.bash setup.zsh; do
    [ -f "${prefix}/${_script}" ] || fail "${prefix}/${_script} is missing"
done
grep -q -F "${prefix}" "${prefix}/setup.sh" ||
    fail "setup.sh does not name ${prefix}"
grep -q -F 'setup.sh' "${prefix}/setup.bash" ||
    fail "setup.bash does not hand over to setup.sh"
grep -q -F 'setup.sh' "${prefix}/setup.zsh" ||
    fail "setup.zsh does not hand over to setup.sh"
pass "the install carries setup.sh, setup.bash and setup.zsh, and they name the prefix"

# --- the command line the scripts put on PATH --------------------------------
output=$(in_bash '. "$1/setup.bash" && command -v astra && astra topic list --timeout-ms 500') ||
    fail "sourcing setup.bash and running astra failed" "${output}"
case ${output} in
    "${prefix}/bin/astra"*) ;;
    *) fail "command -v astra does not report ${prefix}/bin/astra" "${output}" ;;
esac
case ${output} in
    *TOPIC*) ;;
    *) fail "astra topic list printed no table" "${output}" ;;
esac
pass "source setup.bash: astra is on PATH and astra topic list --timeout-ms 500 prints its table"

# --- the Python package the scripts put on PYTHONPATH ------------------------
output=$(in_bash '. "$1/setup.bash" && python3 -c "import astra_rclpy; print(astra_rclpy.__name__)"') ||
    fail "python3 could not import astra_rclpy" "${output}"
[ "${output}" = "astra_rclpy" ] ||
    fail "the import printed '${output}', want astra_rclpy"
pass "source setup.bash: python3 imports astra_rclpy"

# --- find_package(astra), from CMAKE_PREFIX_PATH alone -----------------------
mkdir -p "${work}/consumer"
cat > "${work}/consumer/CMakeLists.txt" <<'ASTRA_SETUP_CONSUMER'
cmake_minimum_required(VERSION 3.16)
project(astra_setup_consumer C)
find_package(astra CONFIG REQUIRED)
message(STATUS "astra_DIR=${astra_DIR}")
ASTRA_SETUP_CONSUMER
output=$(in_bash '. "$1/setup.bash" && cd "$2" && cmake -S . -B build' "${work}/consumer") ||
    fail "find_package(astra) failed in the sourced environment" "${output}"
pass "source setup.bash: find_package(astra) resolves the prefix without -DCMAKE_PREFIX_PATH"

# --- the five variables ------------------------------------------------------
output=$(in_bash '
set -eu
. "$1/setup.bash"
[ "${ASTRA_INSTALL_PREFIX}" = "$1" ] ||
    { echo "ASTRA_INSTALL_PREFIX=${ASTRA_INSTALL_PREFIX}, want $1"; exit 1; }
bin=${PATH%%:*}
[ -x "${bin}/astra" ] || { echo "the first PATH entry ${bin} holds no astra"; exit 1; }
lib=${LD_LIBRARY_PATH%%:*}
[ -f "${lib}/libastra_rcl.so" ] ||
    { echo "the first LD_LIBRARY_PATH entry ${lib} holds no libastra_rcl.so"; exit 1; }
python=${PYTHONPATH%%:*}
[ -d "${python}/astra_rclpy" ] ||
    { echo "the first PYTHONPATH entry ${python} holds no astra_rclpy"; exit 1; }
[ "${CMAKE_PREFIX_PATH%%:*}" = "$1" ] ||
    { echo "CMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}, want a leading $1"; exit 1; }
') || fail "the five variables are not set the way setup.sh promises" "${output}"
pass "PATH, LD_LIBRARY_PATH, PYTHONPATH, CMAKE_PREFIX_PATH and ASTRA_INSTALL_PREFIX point at the prefix"

# --- idempotency -------------------------------------------------------------
output=$(in_bash '
set -eu
. "$1/setup.bash"
snapshot() { printf '%s\n%s\n%s\n%s\n%s\n' "${PATH}" "${LD_LIBRARY_PATH}" "${PYTHONPATH}" "${CMAKE_PREFIX_PATH}" "${ASTRA_INSTALL_PREFIX}"; }
first=$(snapshot)
. "$1/setup.bash"
second=$(snapshot)
[ "${first}" = "${second}" ] ||
    { printf "the second source changed the environment:\\n%s\\n%s\\n" "${first}" "${second}"; exit 1; }
count() {
    n=0
    rest=${1}
    while [ -n "${rest}" ]; do
        case ${rest} in
            *:*) head=${rest%%:*}; rest=${rest#*:} ;;
            *) head=${rest}; rest= ;;
        esac
        if [ "${head}" = "${2}" ]; then n=$((n + 1)); fi
    done
    echo "${n}"
}
for name in PATH LD_LIBRARY_PATH PYTHONPATH CMAKE_PREFIX_PATH; do
    eval "value=\$\${name}"
    entry=${value%%:*}
    n=$(count "${value}" "${entry}")
    [ "${n}" = 1 ] || { echo "${name} holds ${n} copies of ${entry}: ${value}"; exit 1; }
done
') || fail "sourcing setup.bash twice is not idempotent" "${output}"
pass "a second source leaves one entry per variable and changes nothing"

# --- POSIX sh, and set -u with no variable set at all ------------------------
output=$(in_sh '. "$1/setup.sh" && command -v astra') ||
    fail "POSIX sh could not source setup.sh" "${output}"
[ "${output}" = "${prefix}/bin/astra" ] ||
    fail "under sh, command -v astra printed '${output}'"
pass "POSIX sh: source setup.sh puts astra on PATH"

output=$(in_sh 'set -u; . "$1/setup.sh"; printf "%s\n" "${ASTRA_INSTALL_PREFIX}"') ||
    fail "POSIX sh with set -u and an empty environment failed" "${output}"
[ "${output}" = "${prefix}" ] ||
    fail "under sh with set -u, ASTRA_INSTALL_PREFIX printed '${output}'"
pass "POSIX sh with set -u and an empty environment"

output=$(in_bash 'set -u; . "$1/setup.bash"; command -v astra') ||
    fail "bash with set -u and an empty environment failed" "${output}"
[ "${output}" = "${prefix}/bin/astra" ] ||
    fail "under bash with set -u, command -v astra printed '${output}'"
pass "bash with set -u and an empty environment"

# --- any working directory ---------------------------------------------------
output=$(in_bash 'cd / && . "$1/setup.bash" && command -v astra') ||
    fail "sourcing setup.bash from / failed" "${output}"
[ "${output}" = "${prefix}/bin/astra" ] ||
    fail "sourced from /, command -v astra printed '${output}'"
pass "sourcing works from any working directory"

# --- silence, and the one line ASTRA_TRACE_SETUP_FILES asks for --------------
output=$(in_bash '. "$1/setup.bash"' 2>&1) ||
    fail "sourcing setup.bash failed" "${output}"
[ -z "${output}" ] ||
    fail "sourcing setup.bash printed" "${output}"
output=$(env -i ASTRA_TRACE_SETUP_FILES=1 bash -c '. "$1/setup.bash"' \
    astra-setup-check "${prefix}" 2>&1) ||
    fail "sourcing setup.bash with ASTRA_TRACE_SETUP_FILES failed" "${output}"
[ "${output}" = "# . \"${prefix}/setup.sh\"" ] ||
    fail "the trace line is not the one setup.sh prints" "${output}"
pass "sourcing is silent, and ASTRA_TRACE_SETUP_FILES=1 prints the one trace line"

# `astra topic list` above auto-started a graph daemon in the private runtime dir.
# Stop it here, so the check leaves no process behind (a daemon is meant to outlive
# a command, but not the check that created it).
output=$(in_bash '. "$1/setup.bash" && astra daemon stop' 2>&1) ||
    fail "stopping the daemon the check started failed" "${output}"
pass "the daemon the check started is stopped again"

printf '  %d checks passed\n' "${checks}"
