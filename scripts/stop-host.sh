#!/bin/sh
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
PIDFILE="$ROOT/build/host.pids"

if [ ! -f "$PIDFILE" ]; then
    exit 0
fi
while read -r pid; do
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        kill "$pid" 2>/dev/null || true
    fi
done < "$PIDFILE"
sleep 0.2
while read -r pid; do
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        kill -9 "$pid" 2>/dev/null || true
    fi
done < "$PIDFILE"
rm -f "$PIDFILE"
