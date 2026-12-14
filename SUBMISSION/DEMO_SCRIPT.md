# Demo script — 2:30

**Simulation only. Not a medical device.** Say that in the first
sentence and leave the banner visible on the dashboard.

No third-party logos. No copyrighted music. Use silence, or a short
tone you generated yourself. Record the QEMU console, the host
terminal, and the dashboard. Do not show an SDP licence dialog.

Guest paths below assume `/system/bin`. If `ls` shows the binaries in
`/system/xbin` instead, use that directory. `post_start.infusafe` tries
both.

## 0:00–0:20 Problem

On camera, one sentence:

"Programming errors and software faults in infusion pumps injure
patients. A safety check that lives inside the control process dies
with it. This is a simulation of an independent supervisor on QNX, not
a medical device."

Cut to the architecture picture in the README (the mermaid diagram is
fine as a still) or to a slide you drew yourself. Name the three
priorities: control 20, stop line 28, supervisor 30.

## 0:20–0:50 QEMU console

You are already booted from `scripts/run-qemu.sh` (`--run=-h`).

```sh
uname -a
pidin | head
pidin -p pumpd
pidin -p safetyd
pidin -p dersd
pidin -p alarmd
```

Point at `safetyd` sitting above `pumpd`. If the services were started
by `post_start`, they are already there. If not:

```sh
/system/bin/alarmd -l /data/infusafe/blackbox.log &
/system/bin/dersd -d /data/infusafe/drug_library.jsonl &
/system/bin/safetyd &
/system/bin/pumpd &
```

## 0:50–1:20 A safe dose, then a dose the library blocks

```sh
/system/bin/pumpctl program insulin_regular 1 5 20
/system/bin/pumpctl start
/system/bin/pumpctl status
```

Say: "5 units an hour of regular insulin at 1 unit per mL is inside
the hard and soft limits. The simulated pump is running."

```sh
/system/bin/pumpctl stop
/system/bin/pumpctl program insulin_regular 1 50 20 --confirm
```

Say: "50 units an hour is a ten-times decimal error. The hard limit is
30. Confirmation does not override it. Nothing was delivered."

The command exits non-zero. Leave that on screen.

## 1:20–2:00 Runaway, then a killed pumpd

On the host, the dashboard is already open against the guest:

```sh
python3 tools/infusafe_dash.py --status-host <guest-ip> --port 8080
```

Back on the guest, start the safe program again, then:

```sh
/system/bin/pumpctl start
/system/bin/pumpctl fault runaway 400
/system/bin/pumpctl status
```

The dashboard goes to a high alarm, `runaway_rate`, and the enable line
shows safe-stop. Say the stop-line time from the log line
`detect_to_safe_us`.

Reset so the next fault is visible:

```sh
# supervisor and alarm resets are inside faultctl; for the live demo:
/system/bin/pumpctl reset
```

Then kill the controller:

```sh
pidin -p pumpd
kill -9 <pumpd-pid>
```

`safetyd` logs `process_death`. The dashboard shows that alarm. Say:
"The supervisor did not time out and guess. The kernel told it the
channel died."

Bring `pumpd` back if you still need it for the next shot:

```sh
/system/bin/pumpd &
```

## 2:00–2:25 Priority

```sh
/system/bin/pumpctl program insulin_regular 1 5 20
/system/bin/pumpctl start
/system/bin/hog --ms 800 &
```

`hog` runs at priority 25. The control loop is 20. The supervisor is
30 and the stop thread is 28, so the hog cannot block the stop.

Point at the log line `cpu_starvation` and at `detect_to_safe_us`. Say:
"The supervisor still met its deadline because it does not share the
control loop's priority."

If you are recording the Linux host instead of QEMU, do not claim this
shot. The host suite uses a cooperative stall and the JSON says
`cooperative-stall`. The priority shot is the QEMU shot.

## 2:25–2:30 Evidence and the repo

Cut to `results/evidence.html` (or the guest JSON you just generated)
and to the repository URL.

"Hazard, control, test, measured time. Apache 2.0. Simulation only."

Stop. Do not add a logo sting or a music bed.
