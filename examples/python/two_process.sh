#!/usr/bin/env bash
# Runs the Python example pair (talker.py, listener.py) as two OS processes and fails
# unless the messages really crossed the process boundary
# (docs/design/astra_rclpy.md section 8).
#
# usage: two_process.sh <talker.py> <listener.py> [domain-id] [samples]

set -euo pipefail

talker=$1
listener=$2
domain=${3:-43}
samples=${4:-3}
python=${PYTHON:-python3}

workdir=$(mktemp -d)
listener_pid=""
cleanup() {
    if [[ -n "${listener_pid}" ]]; then
        kill "${listener_pid}" 2>/dev/null || true
    fi
    rm -rf "${workdir}"
}
trap cleanup EXIT

"${python}" "${listener}" --domain-id "${domain}" --count "${samples}" \
    >"${workdir}/listener.log" 2>&1 &
listener_pid=$!

ready=""
for _ in $(seq 1 100); do
    if grep -q "waiting for messages" "${workdir}/listener.log" 2>/dev/null; then
        ready="yes"
        break
    fi
    if ! kill -0 "${listener_pid}" 2>/dev/null; then
        break
    fi
    sleep 0.1
done

if [[ -z "${ready}" ]]; then
    echo "listener did not start:"
    cat "${workdir}/listener.log" || true
    exit 1
fi

# The talker sends a few extra messages: with discovery latency the listener may miss
# the first ones and must still reach its own budget.
talker_count=$((samples + 10))

set +e
timeout 120 "${python}" "${talker}" --domain-id "${domain}" --count "${talker_count}" \
    --period 0.2 >"${workdir}/talker.log" 2>&1
talker_status=$?
wait "${listener_pid}"
listener_status=$?
listener_pid=""
set -e

echo "--- listener ---"
cat "${workdir}/listener.log"
echo "--- talker ---"
cat "${workdir}/talker.log"

if [[ ${talker_status} -ne 0 ]]; then
    echo "talker exited with ${talker_status}"
    exit 1
fi
# Both processes exit 0 only after their budget was met, so the exit codes are the
# authoritative check; the log greps are human readable confirmation.
if [[ ${listener_status} -ne 0 ]]; then
    echo "listener exited with ${listener_status} (fewer than ${samples} samples arrived)"
    exit 1
fi
if ! grep -q "I heard: '" "${workdir}/listener.log"; then
    echo "no message crossed the process boundary"
    exit 1
fi
echo "python two-process round trip OK (${samples} samples, domain ${domain})"
