#!/usr/bin/env bash
# IDL-first S0 spike (decision D18): reproducible end-to-end run.
#
#   idlc -l c status.idl        -> C types + dds_topic_descriptor_t
#   cmake build                 -> ast_dump + loopback/pub/sub
#   ast_dump                    -> question 1 (vendored idlc AST)
#   loopback / pub+sub          -> question 2 (real DDS type, same + cross process)
#   builtin DCPSTopic           -> type_name the DDS graph reports
#
# Requirements: a Cyclone stage with idlc + libddsc + libcycloneddsidl. By
# default the in-tree stage <repo>/build/third_party/cyclone is used; override
# with ASTRA_CYCLONEDDS_STAGE=/path/to/prefix. The build directory is removed
# on success unless SPIKE_KEEP_BUILD=1.

set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "${here}/../.." && pwd)"
stage="${ASTRA_CYCLONEDDS_STAGE:-${repo}/build/third_party/cyclone}"
build="${here}/build"
idlc="${stage}/bin/idlc"
jobs="${SPIKE_JOBS:-$(nproc)}"
fail=0

if [[ ! -x "${idlc}" ]]; then
  echo "error: no idlc at ${idlc}" >&2
  echo "       set ASTRA_CYCLONEDDS_STAGE to a Cyclone install that has one" >&2
  exit 1
fi

export LD_LIBRARY_PATH="${stage}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"

cleanup() {
  if [[ ${SPIKE_KEEP_BUILD:-0} == 1 || ${fail} -ne 0 ]]; then
    echo "build tree kept at ${build}"
    return
  fi
  rm -rf "${build}"
  echo "build tree removed (${build})"
}
trap cleanup EXIT

expect() { # <log> <pattern> <description>
  if grep -q -- "$2" "$1"; then
    printf '  ok    %s\n' "$3"
  else
    printf '  FAIL  %s\n' "$3"
    fail=1
  fi
}

echo "== 1. idlc -l c status.idl"
rm -rf "${build}"
mkdir -p "${build}/gen-idlc"
"${idlc}" -l c -o "${build}/gen-idlc" "${here}/status.idl"
ls -1 "${build}/gen-idlc"
grep -n 'aos_status_msg_StatusSnapshot_desc' "${build}/gen-idlc/status.h" | head -1
echo "  topic descriptors generated: $(grep -c 'dds_topic_descriptor_t' "${build}/gen-idlc/status.h")"

echo
echo "== 2. cmake configure + build"
cmake -S "${here}" -B "${build}" \
      -DASTRA_CYCLONEDDS_STAGE="${stage}" \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo > "${build}/configure.log" 2>&1
cmake --build "${build}" -j "${jobs}" > "${build}/build.log" 2>&1
tail -3 "${build}/build.log"

echo
echo "== 3. question 1: vendored idlc AST (ast_dump status.idl)"
"${build}/ast_dump" "${here}/status.idl" > "${build}/ast.log" 2>&1
expect "${build}/ast.log" 'struct aos::status::msg::DeviceInfo \[appendable\]' 'struct DeviceInfo with extensibility'
expect "${build}/ast.log" 'core_usage_percent : sequence<float> (sequence)' 'sequence member type'
expect "${build}/ast.log" 'disks : sequence<aos::status::msg::DiskInfo> (sequence)' 'sequence of nested struct'
expect "${build}/ast.log" 'device : aos::status::msg::DeviceInfo (struct)' 'nested struct member'
expect "${build}/ast.log" 'stamp_ns : long long' 'int64 member (long long)'
expect "${build}/ast.log" 'SUMMARY structs=9 members=48 sequence_members=4 struct_members=6' 'full member walk'
echo
echo "  ast_dump on the include probe (probe_main.idl):"
"${build}/ast_dump" "${here}/probe_main.idl" > "${build}/ast_include.log" 2>&1
expect "${build}/ast_include.log" 'probe::base::Header' 'included translation unit is visible'
expect "${build}/ast_include.log" 'probe::main::Payload' 'include unit types resolve'
grep -E 'preprocessed|module probe|struct probe' "${build}/ast_include.log" | head -6

echo
echo "== 4. question 2a: same process"
"${build}/idl_status_loopback" > "${build}/loopback.log" 2>&1
cat "${build}/loopback.log"
expect "${build}/loopback.log" 'every field matches' 'same-process round trip, all fields'
expect "${build}/loopback.log" 'dds_get_name(topic)=spike_status' 'dds_get_name'
expect "${build}/loopback.log" 'dds_get_type_name(topic)=aos::status::msg::StatusSnapshot' 'dds_get_type_name is the IDL type'
expect "${build}/loopback.log" 'builtin DCPSTopic\[spike_status\].type_name=aos::status::msg::StatusSnapshot' 'builtin DCPSTopic type_name'
expect "${build}/loopback.log" '\[same-process\] PASS' 'loopback verdict'

echo
echo "== 5. question 2b: two processes"
"${build}/idl_status_sub" > "${build}/sub.log" 2>&1 &
subpid=$!
sleep 2
set +e
"${build}/idl_status_pub" > "${build}/pub.log" 2>&1
pubrc=$?
wait "${subpid}"
subrc=$?
set -e
echo "--- publisher (exit ${pubrc}) ---"; cat "${build}/pub.log"
echo "--- subscriber (exit ${subrc}) ---"; cat "${build}/sub.log"
[[ ${pubrc} -eq 0 ]] || { echo "  FAIL  publisher exit ${pubrc}"; fail=1; }
[[ ${subrc} -eq 0 ]] || { echo "  FAIL  subscriber exit ${subrc}"; fail=1; }
expect "${build}/pub.log" 'matched subscription' 'writer saw the remote reader'
expect "${build}/sub.log" 'every field matches' 'cross-process payload, all fields'
expect "${build}/sub.log" 'builtin DCPSTopic\[spike_status\].type_name=aos::status::msg::StatusSnapshot' 'cross-process builtin type_name'

echo
if [[ ${fail} -eq 0 ]]; then
  echo "SPIKE RESULT: PASS (question 1 and question 2 both answered with evidence)"
else
  echo "SPIKE RESULT: FAIL (see the FAIL lines above; build tree kept in ${build})"
fi
exit "${fail}"
