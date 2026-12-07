#!/usr/bin/env bash
# Runs the status publisher/subscriber pair as two OS processes and fails unless the
# whole StatusSnapshot crossed the process boundary (one topic, six message groups).
#
# The payload type is aos::status::msg::StatusSnapshot, generated from
# examples/idl/status.idl (nine structs: the six groups plus the two list wrappers and
# the frame itself). The six markers below are the subscriber's printed summaries, so
# each one that appears proves that group survived serialization -- the IDL switch did
# not change them, only the generated type behind them.
#
# usage: status_two_process.sh <subscriber-binary> <publisher-binary> [domain-id] [rounds]

set -euo pipefail

subscriber_binary=$1
publisher_binary=$2
domain=${3:-12}
rounds=${4:-2}

workdir=$(mktemp -d)
subscriber_pid=""
cleanup() {
    if [[ -n "${subscriber_pid}" ]]; then
        kill "${subscriber_pid}" 2>/dev/null || true
    fi
    rm -rf "${workdir}"
}
trap cleanup EXIT

"${subscriber_binary}" --domain-id "${domain}" --count "${rounds}" >"${workdir}/subscriber.log" 2>&1 &
subscriber_pid=$!

ready=""
for _ in $(seq 1 100); do
    if grep -q "Subscriber node started" "${workdir}/subscriber.log" 2>/dev/null; then
        ready="yes"
        break
    fi
    if ! kill -0 "${subscriber_pid}" 2>/dev/null; then
        break
    fi
    sleep 0.1
done

if [[ -z "${ready}" ]]; then
    echo "subscriber did not start:"
    cat "${workdir}/subscriber.log" || true
    exit 1
fi

set +e
# One extra round of slack: the first snapshot may be published before discovery.
timeout 60 "${publisher_binary}" --domain-id "${domain}" --count "$((rounds + 2))" >"${workdir}/publisher.log" 2>&1
publisher_status=$?
wait "${subscriber_pid}"
subscriber_status=$?
subscriber_pid=""
set -e

echo "--- subscriber ---"
cat "${workdir}/subscriber.log"
echo "--- publisher ---"
cat "${workdir}/publisher.log"

if [[ ${publisher_status} -ne 0 ]]; then
    echo "publisher exited with ${publisher_status}"
    exit 1
fi
if [[ ${subscriber_status} -ne 0 ]]; then
    echo "subscriber exited with ${subscriber_status} (fewer than ${rounds} rounds arrived)"
    exit 1
fi

# Every message type of the set must have crossed the boundary, not just one.
for marker in "DeviceInfo: model=" "MemoryInfo: used=" "GpuInfo: GA10B" "DiskInfo: /dev/nvme0n1" "NetworkInfo: eth0" "LoadInfo: 1.25"; do
    if ! grep -q "${marker}" "${workdir}/subscriber.log"; then
        echo "missing '\''${marker}'\'' in the subscriber log"
        exit 1
    fi
done
echo "status two-process round trip OK (${rounds} rounds on /aos/status)"
