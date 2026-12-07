#!/usr/bin/env bash
# Cross process graph query run: one host process that creates a writer and a reader, one
# observer process that has nothing but a participant, and one verdict.
#
# Usage: run_cross_process_graph.sh <host> <observer>
# Environment: ASTRA_TEST_GRAPH_DOMAIN (default 74).
#
# The host announces its topic on stdout and the observer polls the DDS graph with its own
# deadline, so the run is ordered by discovery and not by a fixed sleep. The host is stopped
# by this script once the observer has its verdict; the graph case itself (an endpoint leaving
# the graph again) is covered by the contract suite in one process.
set -u

host_exe="$1"
observer_exe="$2"

if [ ! -x "$host_exe" ] || [ ! -x "$observer_exe" ]; then
  echo "cross_process_graph: missing executable ($host_exe / $observer_exe)" >&2
  exit 2
fi

domain="${ASTRA_TEST_GRAPH_DOMAIN:-74}"
export ASTRA_TEST_GRAPH_DOMAIN="$domain"

work_dir="$(mktemp -d)"
host_log="$work_dir/host.log"
observer_log="$work_dir/observer.log"
host_pid=""
cleanup() {
  if [ -n "$host_pid" ] && kill -0 "$host_pid" 2>/dev/null; then
    kill -TERM "$host_pid" 2>/dev/null
    wait "$host_pid" 2>/dev/null
  fi
  rm -rf "$work_dir"
}
trap cleanup EXIT

echo "cross_process_graph: domain $domain"

"$host_exe" >"$host_log" 2>&1 &
host_pid=$!

# Bounded wait for the host's ready line; the observer's own deadline covers the rest.
deadline=$(( $(date +%s) + 15 ))
while [ "$(date +%s)" -lt "$deadline" ]; do
  if grep -q '^host: ready' "$host_log" 2>/dev/null; then
    break
  fi
  if ! kill -0 "$host_pid" 2>/dev/null; then
    break
  fi
  sleep 0.1
done

if ! grep -q '^host: ready' "$host_log" 2>/dev/null; then
  echo "--- host (never became ready) ---" >&2
  cat "$host_log" >&2
  echo "cross_process_graph: FAILED (host did not start)" >&2
  exit 1
fi

"$observer_exe" >"$observer_log" 2>&1
observer_rc=$?

echo "--- host ---"
cat "$host_log"
echo "--- observer (exit $observer_rc) ---"
cat "$observer_log"

if [ "$observer_rc" -ne 0 ]; then
  echo "cross_process_graph: FAILED (observer exit $observer_rc)" >&2
  exit 1
fi

echo "cross_process_graph: OK"
exit 0
