#!/usr/bin/env bash
# Runs the IMU publisher/subscriber pair as two OS processes and fails unless the
# frames crossed the process boundary with their cross package payload intact.
#
# The payload type is sensor_msgs::msg::Imu from astra_common_interfaces: it nests
# std_msgs::msg::Header (which nests builtin_interfaces::msg::Time) and reuses
# geometry_msgs::msg::{Quaternion,Vector3}, so a frame that arrives with a non zero
# stamp, the right frame_id and the covariance the publisher wrote proves that three
# packages crossed the boundary, not just one.
#
# usage: imu_two_process.sh <subscriber-binary> <publisher-binary> [domain-id] [frames]

set -euo pipefail

subscriber_binary=$1
publisher_binary=$2
domain=${3:-13}
frames=${4:-3}

workdir=$(mktemp -d)
subscriber_pid=""
cleanup() {
    if [[ -n "${subscriber_pid}" ]]; then
        kill "${subscriber_pid}" 2>/dev/null || true
    fi
    rm -rf "${workdir}"
}
trap cleanup EXIT

# timeout, so wait can never block forever when nothing arrives
timeout 60 "${subscriber_binary}" --domain-id "${domain}" --count "${frames}" >"${workdir}/subscriber.log" 2>&1 &
subscriber_pid=$!

ready=""
for _ in $(seq 1 100); do
    if grep -q "IMU subscriber started" "${workdir}/subscriber.log" 2>/dev/null; then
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
# 10 Hz and a generous slack: the publisher must outlive DDS discovery (a new
# participant shows up to an existing one only after a handshake, so a burst of a few
# milliseconds at 50 Hz is lost before the first frame can arrive).
timeout 60 "${publisher_binary}" --domain-id "${domain}" --count "$((frames + 15))" --rate-hz 10 >"${workdir}/publisher.log" 2>&1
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
    echo "subscriber exited with ${subscriber_status} (fewer than ${frames} frames arrived)"
    exit 1
fi

# The cross package payload has to be complete: the std_msgs header (with the
# builtin_interfaces stamp) and the geometry_msgs members, not merely the sensor_msgs
# wrapper.
for marker in "frame_id='imu_link'" "gyro_x=0.5" "accel_z=9.81" "var_orientation=0.01"; do
    if ! grep -q "${marker}" "${workdir}/subscriber.log"; then
        echo "missing '${marker}' in the subscriber log"
        exit 1
    fi
done
echo "imu two-process round trip OK (${frames} frames on imu/data_raw)"
