#!/bin/sh
# Copyright 2026 InfuSafe-QNX contributors
# SPDX-License-Identifier: Apache-2.0
# Simulation only. Not a medical device.
#
# Runs ON THE QNX GUEST (ksh/sh). Restarts the four services the way
# post_start.infusafe does, then programs and starts a 5 unit/h insulin
# infusion so a fault can be injected by hand. Daemon output is appended
# to /tmp/infusafe/daemons.log so `tail -f` can follow it.
#
#   scp -P 2222 scripts/guest-fresh.sh root@127.0.0.1:/tmp/fresh.sh
#   ssh -p 2222 root@127.0.0.1 'sh /tmp/fresh.sh'
BIN=/system/bin
[ -x "$BIN/pumpd" ] || BIN=/system/xbin
LOG=/tmp/infusafe/daemons.log
mkdir -p /tmp/infusafe /data/infusafe
slay -f pumpd safetyd dersd alarmd hog >/dev/null 2>&1
sleep 1
rm -f /tmp/infusafe/blackbox.log
echo "--- services restarted ---" >> $LOG
"$BIN/alarmd" -l /tmp/infusafe/blackbox.log >> $LOG 2>&1 &
sleep 0.5
"$BIN/dersd" -d /data/infusafe/drug_library.jsonl >> $LOG 2>&1 &
sleep 0.5
"$BIN/safetyd" >> $LOG 2>&1 &
sleep 1
"$BIN/pumpd" >> $LOG 2>&1 &
sleep 1.5
"$BIN/pumpctl" program insulin_regular 1 5 20 >/dev/null
"$BIN/pumpctl" start
