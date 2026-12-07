#!/usr/bin/env bash
# Runs the example publisher and subscriber as two OS processes and fails unless a
# message really crossed the process boundary.
#
# The payload type is astra::demo::strings::StringData, generated from
# examples/idl/std_string.idl (the IDL path). The asserted strings are the ones the
# examples print, and the IDL switch did not change them: what changed is the type on
# the wire, not the log text.
#
# usage: two_process.sh <subscriber-binary> <publisher-binary> [domain-id] [samples]

set -euo pipefail

subscriber_binary=$1
publisher_binary=$2
domain=${3:-7}
samples=${4:-3}

workdir=$(mktemp -d)
subscriber_pid=""
cleanup() {
    if [[ -n "${subscriber_pid}" ]]; then
        kill "${subscriber_pid}" 2>/dev/null || true
    fi
    rm -rf "${workdir}"
}
trap cleanup EXIT

"${subscriber_binary}" --domain-id "${domain}" --count "${samples}" >"${workdir}/subscriber.log" 2>&1 &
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

# The publisher sends a few extra samples: with 10 Hz and discovery latency the
# subscriber may miss the first ones, and it must still reach its own budget.
publisher_count=$((samples + 10))

set +e
timeout 60 "${publisher_binary}" --domain-id "${domain}" --count "${publisher_count}" >"${workdir}/publisher.log" 2>&1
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
# Both processes exit 0 only after their sample budget was met, so the exit codes
# are the authoritative check; the log greps are human-readable confirmation.
if [[ ${subscriber_status} -ne 0 ]]; then
    echo "subscriber exited with ${subscriber_status} (fewer than ${samples} samples arrived)"
    exit 1
fi
if ! grep -q "Received: '" "${workdir}/subscriber.log"; then
    echo "no message crossed the process boundary"
    exit 1
fi
echo "two-process round trip OK (${samples} samples)"
