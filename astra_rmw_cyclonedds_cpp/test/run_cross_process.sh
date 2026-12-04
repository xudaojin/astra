#!/usr/bin/env bash
# Cross process end to end run: one subscriber process, one publisher process, a
# dedicated DDS domain, and one verdict.
#
# Usage: run_cross_process.sh <subscriber> <publisher> [count]
# Environment: ASTRA_TEST_DOMAIN (default 73).
#
# The subscriber is started first and the publisher waits for its own match
# (MatchedSubscriptions() > 0), so the run does not depend on a fixed sleep being
# long enough for DDS discovery.
set -u

subscriber="$1"
publisher="$2"
count="${3:-5}"

if [ ! -x "$subscriber" ] || [ ! -x "$publisher" ]; then
  echo "cross_process: missing executable ($subscriber / $publisher)" >&2
  exit 2
fi

domain="${ASTRA_TEST_DOMAIN:-73}"
export ASTRA_TEST_DOMAIN="$domain"

work_dir="$(mktemp -d)"
subscriber_log="$work_dir/subscriber.log"
publisher_log="$work_dir/publisher.log"
cleanup() { rm -rf "$work_dir"; }
trap cleanup EXIT

echo "cross_process: domain $domain, $count samples"

"$subscriber" "$count" >"$subscriber_log" 2>&1 &
subscriber_pid=$!

# Give the subscriber a head start so its reader exists before the publisher looks
# for a match; the publisher's bounded match wait covers the rest.
sleep 1

"$publisher" "$count" >"$publisher_log" 2>&1
publisher_rc=$?

# Bounded wait for the subscriber (total budget stays below the ctest timeout).
deadline=$(( $(date +%s) + 20 ))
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
  echo "cross_process: FAILED (subscriber $subscriber_rc, publisher $publisher_rc)" >&2
  exit 1
fi

echo "cross_process: OK"
exit 0
