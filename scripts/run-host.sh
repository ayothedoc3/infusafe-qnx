#!/bin/sh
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
# Start the Linux stand-in of the four services and the read-only dashboard.
# SCHED_FIFO is usually unavailable here, so the heartbeat windows are wider
# than include/infusafe/limits.h. Leave those variables unset on QNX.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
PIDFILE="$ROOT/build/host.pids"

make -C "$ROOT"
"$ROOT/scripts/stop-host.sh" || true
mkdir -p /tmp/infusafe "$ROOT/build"
: > /tmp/infusafe/daemons.log
rm -f "$PIDFILE"

export INFUSAFE_HB_DEADLINE_MS="${INFUSAFE_HB_DEADLINE_MS:-200}"
export INFUSAFE_LIVE_FRESH_MS="${INFUSAFE_LIVE_FRESH_MS:-400}"
export INFUSAFE_SELF_OK_MS="${INFUSAFE_SELF_OK_MS:-200}"
export INFUSAFE_LIBRARY="$ROOT/data/drug_library.jsonl"

start() {
    "$@" >>/tmp/infusafe/daemons.log 2>&1 &
    echo $! >> "$PIDFILE"
}

cd "$ROOT"
start "$ROOT/build/alarmd" -l /tmp/infusafe/blackbox.log
start "$ROOT/build/dersd" -d "$ROOT/data/drug_library.jsonl"
start "$ROOT/build/safetyd"
start "$ROOT/build/pumpd"
start python3 "$ROOT/tools/infusafe_dash.py" --host 0.0.0.0 --port 8080
echo "dashboard http://127.0.0.1:8080"
echo "status    tcp://127.0.0.1:9000"
echo "log       /tmp/infusafe/daemons.log"
echo "Simulation only. Not a medical device."
