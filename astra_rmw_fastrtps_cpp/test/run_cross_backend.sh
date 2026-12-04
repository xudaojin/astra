#!/usr/bin/env bash
# Cross backend interop run: one publisher process using backend A, one
# subscriber process using backend B, a dedicated DDS domain, and one verdict.
#
# Usage: run_cross_backend.sh <publisher> <subscriber> <count> <domain>
# Environment: ASTRA_TEST_DOMAIN is exported for both children.
#
# The subscriber is started first and announces READY once its reader exists; the
# publisher then waits for its own match before writing. No fixed sleep is load
# bearing, so a slow CI machine fails with a diagnosis instead of a flake.
set -u

publisher="$1"
subscriber="$2"
count="${3:-5}"
domain="${4:-11}"

if [ ! -x "$publisher" ] || [ ! -x "$subscriber" ]; then
  echo "cross_backend: missing executable ($publisher / $subscriber)" >&2
  exit 2
fi

export ASTRA_TEST_DOMAIN="$domain"

work_dir="$(mktemp -d)"
subscriber_log="$work_dir/subscriber.log"
publisher_log="$work_dir/publisher.log"
cleanup() { rm -rf "$work_dir"; }
trap cleanup EXIT

echo "cross_backend: domain $domain, $count samples"
echo "cross_backend: publisher   $(basename "$publisher")"
echo "cross_backend: subscriber  $(basename "$subscriber")"

"$subscriber" "$count" >"$subscriber_log" 2>&1 &
subscriber_pid=$!

# Bounded wait for READY (the reader exists), not for a fixed sleep.
ready=0
deadline=$(( $(date +%s) + 15 ))
while [ "$(date +%s)" -lt "$deadline" ]; do
  if grep -q '^READY' "$subscriber_log" 2>/dev/null; then
    ready=1
    break
  fi
  if ! kill -0 "$subscriber_pid" 2>/dev/null; then
    break
  fi
  sleep 0.1
done

if [ "$ready" -ne 1 ]; then
  echo "cross_backend: the subscriber never reported READY" >&2
  cat "$subscriber_log" >&2
  kill -9 "$subscriber_pid" 2>/dev/null
  wait "$subscriber_pid" 2>/dev/null
  exit 1
fi

"$publisher" "$count" >"$publisher_log" 2>&1
publisher_rc=$?

# Bounded wait for the subscriber (total budget stays below the ctest timeout).
deadline=$(( $(date +%s) + 30 ))
while kill -0 "$subscriber_pid" 2>/dev/null && [ "$(date +%s)" -lt "$deadline" ]; do
  sleep 0.2
done

if kill -0 "$subscriber_pid" 2>/dev/null; then
  kill -9 "$subscriber_pid" 2>/dev/null
  wait "$subscriber_pid" 2>/dev/null
  subscriber_rc=124
else
  wait "$subscriber_pid"
  subscriber_rc=$?
fi

echo "--- subscriber (exit $subscriber_rc) ---"
cat "$subscriber_log"
echo "--- publisher (exit $publisher_rc) ---"
cat "$publisher_log"

if [ "$subscriber_rc" -ne 0 ] || [ "$publisher_rc" -ne 0 ]; then
  echo "cross_backend: FAILED (subscriber $subscriber_rc, publisher $publisher_rc)" >&2
  exit 1
fi

if ! grep -q "^SUBSCRIBER OK $count" "$subscriber_log"; then
  echo "cross_backend: FAILED (the subscriber did not validate $count samples)" >&2
  exit 1
fi

echo "cross_backend: OK"
exit 0
