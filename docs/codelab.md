# Codelab: a safety supervisor with QNX message passing and death notifications

**Simulation only. Not a medical device.**

This codelab builds the piece of InfuSafe-QNX that watches another
process and drives a stop when that process hangs or dies. It is about
channels, pulses, priorities, `ClockCycles`, and the three ways QNX
tells you a peer is gone.

It is not a resource-manager tutorial. QNX has a separate codelab for
`resmgr` and `iofunc` (the resource-manager write-up discussed around
qnx/codelabs pull request 140). The pump's `/dev/pump0` manager lives
in `src/pumpd/platform_qnx.c` and you can read it afterwards. You do
not need it to finish this exercise.

You can do the first half on a Linux machine. `examples/watchdog.c`
compiles against `port/linux/` and the CI runs it. The death-notification
APIs in the second half need QNX SDP 8.0 and a QEMU target. Those calls
are already in `src/safetyd/main.c`; this document shows how to read
them and how to see them fire.

## Tested on

Every command and every number below was run on:

- QNX SDP 8.0 installed with `qnxsoftwarecenter_clt`: baseline
  `com.qnx.qnx800` plus `com.qnx.qnx800.patchset806`,
  `com.qnx.qnx800.target.net.openSSH` and `com.qnx.qnx800.osr.toybox`
  (the baseline alone has no target files to build an image from).
- A Linux x86_64 host, no KVM. The guest is an x86_64 `mkqnximage
  --type=qemu` image booted under QEMU TCG (software emulation),
  2 vCPUs, 1 GB. Guest `uname -a`: `QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64`.

Emulated timings are slower and noisier than hardware. Quote them as
"QEMU, no KVM". BUILD.md has the install and image steps in full.

## What you are building

A supervisor process and a worker process.

- The worker sends a heartbeat pulse a few times a second.
- The supervisor remembers the last pulse and the connection id.
- If the pulses stop and the worker is otherwise alive, that is a hang.
- If the kernel says the connection died, that is process death.
- Either way the supervisor records how many microseconds passed and
  prints a line. In the full project that line is a safe-stop message
  to a higher-priority thread inside the worker, then an alarm.

Keep the supervisor in its own process. A check that shares the
worker's address space dies in the same crash.

## 1. A channel and a pulse

On QNX a channel is the receiving end. `name_attach` creates one and
publishes a name. `name_open` in the other process returns a connection
id (`coid`). `MsgSendPulse` on that coid delivers a small pulse: a code
and a value, no buffer.

`examples/watchdog.c` is the whole of this step.

```sh
make build/watchdog
./build/watchdog
```

You should see a heartbeat value of 7, then `disconnect_us=` and a
small number. The parent waits for pulse code 1, kills the child, and
waits for `_PULSE_CODE_DISCONNECT`.

The same source, without `-Iport/linux/include` and without `shim.o`,
is a QNX program. `mk/qnx.mk` does not build the example because the
image already contains the full supervisor. Build it by hand with the
SDP environment sourced, copy it to the guest, and run it three times:

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -Wc,-Wall -Wc,-Wextra -Wc,-Werror -D_QNX_SOURCE \
    -o watchdog examples/watchdog.c
scp -P 2222 watchdog root@127.0.0.1:/tmp/watchdog      # password: root
ssh -p 2222 root@127.0.0.1 'cd /tmp && for i in 1 2 3; do ./watchdog; done'
```

Measured on the QEMU guest (not Linux):

```text
heartbeat value=7
disconnect_us=1296
heartbeat value=7
disconnect_us=1183
heartbeat value=7
disconnect_us=1113
```

About 1.1 to 1.3 ms from `kill` to the disconnect pulse under TCG. On
the Linux shim the number is a few hundred microseconds; neither is a
hardware figure.

Things to notice in the file:

- `name_attach(NULL, "infusafe_wd_demo", 0)` is the server.
- The child `exec`s the same binary with `--child` so it does not keep
  a copy of the parent's channel state.
- `MsgReceive` returns 0 for a pulse. The buffer starts with
  `struct _pulse`.
- A positive `rcvid` would be a message you must `MsgReply`. This
  example has no messages. The full supervisor does.

## 2. Priorities

A pulse is delivered at a priority. The receiver runs at its own
priority when it wakes up. In InfuSafe the bands are fixed in
`include/infusafe/limits.h`:

| Band | Priority | Who |
| --- | --- | --- |
| Drug library | 16 | `dersd` |
| Control loop | 20 | `pumpd` tick thread |
| Liveness | 22 | `pumpd` second thread |
| Hog, for the starvation test | 25 | `src/hog/main.c` |
| Stop line | 28 | `pumpd` interlock thread |
| Supervisor | 30 | `safetyd` |

`infusafe_set_fifo` in `src/lib/prio.c` calls `pthread_setschedparam`
with `SCHED_FIFO`. On a Linux host that call usually fails, and the
function leaves the thread at `SCHED_OTHER` and returns -1. On QNX it
is the priority the kernel will enforce.

The hog sits between the control plane and the safety plane on purpose.
If the supervisor were at priority 20, the hog would freeze the
supervisor too and you would learn nothing. At 30, the supervisor keeps
its 10 ms housekeeping tick (`housekeeping_thread` in
`src/safetyd/main.c`) and can still tell "I am being scheduled, they
are not" from "the whole CPU is stuck, including me".

Do not `MsgSend` from the supervisor to a thread you are trying to
prove is starved. A send to a lower-priority server boosts that server
until it replies, which hides the starvation. The heartbeat is a pulse
from `pumpd` to `safetyd`. The status message is also sent by `pumpd`.
The supervisor only sends when it has already decided to stop, and it
sends to the priority-28 interlock, which is above the hog.

## 3. Time

`ClockCycles` is the counter. `include/infusafe/timing.h` converts it.

- On QNX, `infusafe_cycles_per_sec` reads
  `SYSPAGE_ENTRY(qtime)->cycles_per_sec`.
- On Linux the shim's `ClockCycles` is `CLOCK_MONOTONIC` nanoseconds
  and the divisor is 1e9, so the same helper returns microseconds.

`safety_act` in `src/safetyd/main.c` samples the counter around the
safe-stop `MsgSend` and stores `last_stop_us`. That is the
detection-to-stop-line number in the results JSON. Decisions themselves
use `infusafe_now_ns()` (`CLOCK_MONOTONIC`), not the cycle counter, so
a change in CPU frequency cannot move a deadline.

The design deadlines are in the header: 50 ms without a heartbeat, 100 ms
to command the stop, 250 ms end to end including detection. A QEMU
guest without KVM will miss the tight ones. Record the number and say
the guest had no KVM.

## 4. Hang versus starvation versus death

`supervisor_decide` in `src/lib/supervisor.c` is a pure function. The
process in `safetyd` feeds it. The unit test feeds it the same way.
Read `tests/test_supervisor.c` next to the function.

The order is deliberate.

1. If this supervisor has seen a peer and the peer is now disconnected,
   the fault is process death. Silence before the first heartbeat is
   not death. `seen_peer` starts false.
2. If heartbeats are late and the liveness pulse is still fresh, the
   control thread is hung and the I/O band is alive.
3. If heartbeats are late, liveness is stale, and the supervisor's own
   housekeeping gap is still small, the lower bands are starved and
   the safety band is not.
4. If heartbeats are late and the supervisor's own gap is also large,
   call it a deadline miss. You cannot claim starvation if you yourself
   were not scheduled.
5. Otherwise look at the status samples: air, occlusion pressure,
   runaway rate, stuck sensor. The supervisor integrates the authorized
   mL/h itself. It does not trust the volume `pumpd` reports.

Run the decision tests:

```sh
make build/test_supervisor
./build/test_supervisor
```

## 5. Death, three ways

`examples/watchdog.c` shows one of them. `src/safetyd/main.c` has all
three. On Linux only the first is armed (`safety_arm_death_notices`
prints that and returns). On QNX the `#if defined(__QNXNTO__)` block
starts the other two threads.

### 5.1 The client dropped the connection

`pumpd` holds a coid to `infusafe_safety` and pulses heartbeats on it
(`pump_runtime_on_tick`). The server channel comes from `name_attach`,
which requests disconnect notification. When that coid's process dies,
the kernel queues `_PULSE_CODE_DISCONNECT`. The pulse's server
connection id is `pulse.scoid`.

The receive loop stores `g_hb_scoid` from the heartbeat pulse. A
disconnect matches only that id. `pumpd` also has a status connection
and a liveness connection. A timeout on the status connection must not
look like death, which is why those are three different coids and only
the heartbeat scoid counts.

On QNX, after you have handled `_PULSE_CODE_DISCONNECT`, call
`ConnectDetach(scoid)`. The samples do this. The Linux shim closes its
own bookkeeping and the QNX call is compiled out.

Try it on the host with the full stack:

```sh
./scripts/run-host.sh
./build/faultctl --out /tmp/death.json
```

On the QEMU guest the `process_death` scenario `SIGKILL`s `pumpd`.
In `/tmp/infusafe/daemons.log` you will see (real output, in this order):

```text
safetyd: _PULSE_CODE_COIDDEATH coid 1073741827
safetyd: process_death (HIGH) control process disconnected (death pulse / channel disconnect); detect_to_safe_us=107; stop-line send failed
safetyd: heartbeat client disconnect scoid 65538
safetyd: proc death pulse pid 954392
```

"stop-line send failed" is expected here: the interlock thread lived in
the process that was just killed. All three notices arrived; the first
one is enough to act.

### 5.2 `procmgr_event_notify_add`

A disconnect pulse depends on a coid that was open. If you also want
the process manager's own death notice, arm it the way the QNX 8
sample does. This is `proc_death_thread` in `src/safetyd/main.c`.

1. `ChannelCreate(_NTO_CHF_PRIVATE)`.
2. `ConnectAttach` to yourself with `_NTO_SIDE_CHANNEL`.
3. `SIGEV_PULSE_INIT` for `PULSE_PROC_DEATH`.
4. `SIGEV_MAKE_UPDATEABLE` and `MsgRegisterEvent(&event, SYSMGR_COID)`.
   The updateable flag is what makes the pulse value the pid that died.
   Without it the value stays the zero you registered.
5. `procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH, &event)`.

`procmgr_event_notify` (without `_add`) replaces any earlier
registration in the process. Use `_add` so you do not cancel a
notification some library already holds.

The thread compares the pid with `g_pump_pid`, which the status
message recorded, and only then calls `supervisor_note_disconnect`.

### 5.3 The server channel died

`_NTO_CHF_COID_DISCONNECT` on a channel you create asks for
`_PULSE_CODE_COIDDEATH` when a coid you hold points at a channel that
is gone. The value is the coid. The pulse can be stale: the kernel may
deliver it after you have already reused the id. `coid_death_thread`
rejects it unless `ConnectServerInfo(0, coid, NULL) != coid`.

In this project that path watches the interlock coid. Because the
interlock is a thread of `pumpd`, killing `pumpd` destroys that
channel, and on QNX 8.0 the `_PULSE_CODE_COIDDEATH` was the **first** of
the three notices to arrive in every run we did, ahead of the heartbeat
`_PULSE_CODE_DISCONNECT` and the process-manager event. The supervisor
latches on whichever comes first, so the fault is reported once.

One cold-start trap, found on the real target: if the first fault after
boot is process death, `g_interlock` has never been opened, and
`ipc_open_retry(name, 10)` against a name that no longer exists sleeps
10 x 20 ms before the alarm is raised (`detect_to_safe_us=210015`).
`safety_act` now makes a single attempt for `SUP_PROCESS_DEATH`, and
`ipc_open_retry` does not sleep after its last attempt. Cold-start
process death went from 210 ms to 315 us. Test the cold path.

## 6. Command a stop, then alarm

`safety_consider` decides under the mutex, sets a latch so a second
thread does not act twice, drops the mutex, and calls `safety_act`.

`safety_act` sends `MSG_SAFE_STOP` to `infusafe_interlock`. That server
is a thread at priority 28 inside `pumpd` (`pump_runtime_serve_interlock`).
It calls `pump_core_safe_stop`, which clears the enable line. The
control thread is not on this path. A hung control thread cannot block
the stop.

Then `safety_act` raises an alarm at `alarmd`. The alarm text includes
`detect_to_safe_us`. `alarmd` appends a SHA-256 record. `logverify`
checks the chain later.

The supervisor replies to a status message before it acts. The control
loop's `MsgSend` of status must not wait behind the stop.

## 7. See it on QEMU

Follow BUILD.md through `source qnxsdp-env.sh`, `make`, and the image
build. Without libvirt on the host, use
`INFUSAFE_QEMU_USERNET=1 ./scripts/run-qemu.sh`, which boots the image
with user-mode networking (guest ssh on 127.0.0.1:2222, alarmd status on
127.0.0.1:9000). The boot takes a few seconds under TCG and the four
services start from `post_start.infusafe`.

```sh
ssh -p 2222 root@127.0.0.1                  # password: root
```

On the guest:

```sh
uname -a
pidin -f "aNp" | grep -E "pumpd|safetyd|dersd|alarmd"
ls -l /dev/pump0
```

Real output: `alarmd` 20 and 14, `dersd` 16, `pumpd` 22, 28, 22 and 20,
`safetyd` 20, 10, 30 and 30 (all FIFO). `/dev/pump0` is a character
device. `safetyd` has a thread at 30 above `pumpd`'s control thread at
20. If everything shows priority 10, `infusafe_set_fifo` did not run and
you are looking at the default, not at the design.

Now run the suite. The boot-time services own the names the suite wants,
so stop them first, run from a directory whose `data` points at the
drug library, and call `faultctl` by its full path (it finds its sibling
binaries from `argv[0]`):

```sh
slay -f pumpd safetyd dersd alarmd
mkdir -p /tmp/run && cd /tmp/run && ln -sf /data/infusafe data
/system/bin/faultctl --out /data/infusafe/results.json
/system/bin/logverify /tmp/infusafe/blackbox.log
```

Expect nine lines, all `PASS`, then `wrote ... (9 scenarios, 0 failed,
hash_chain ok)` and `OK /tmp/infusafe/blackbox.log`. Copy the JSON back
with `scp` and open `process_death`: `e2e_us` is kill to
classification and `supervisor_us` is the stop-line send. Our three QEMU
runs gave 12.6, 12.8 and 13.1 ms end to end and 0.11 ms for the stop
line; the README has the full table. Write your own numbers down and
label them "QEMU, no KVM".

To inject by hand and watch the daemon log, use `scripts/guest-fresh.sh`
(copy it to the guest; it restarts the four services and starts a 5
unit/h infusion):

```sh
sh /tmp/fresh.sh
tail -f /tmp/infusafe/daemons.log &
pumpctl fault hang                   # hung_loop; pumpctl status: running=0 enable=0
sh /tmp/fresh.sh; slay -9 pumpd      # process_death
sh /tmp/fresh.sh; hog --ms 800       # cpu_starvation (see exercise 3)
```

## 8. Exercises

1. Change `examples/watchdog.c` so the parent also prints the scoid.
   On QNX that is `pulse.scoid`. Confirm a second client (open another
   connection and close it) does not make the parent exit if you match
   only the heartbeat scoid. The full supervisor already does this.
2. In `supervisor_decide`, a heartbeat gap of 40 ms is not late. Add a
   test in `tests/test_supervisor.c` that a 40 ms gap with a live peer
   stays `SUP_OK`, and that 80 ms with fresh liveness is `SUP_HUNG_LOOP`.
   The existing tests are the pattern.
3. On the QEMU guest, start a 5 mL/h infusion with `sh /tmp/fresh.sh`,
   follow `/tmp/infusafe/daemons.log`, then run `hog --ms 800` by hand.
   `hog` spins one priority-25 thread per CPU, because on a 2-vCPU guest a
   single thread just lets the scheduler move `pumpd` to the idle core.
   Confirm `safetyd` logs `cpu_starvation` (it may log `hung_loop` a few
   milliseconds earlier, before the I/O band's liveness goes stale). If
   the log stays silent, the supervisor is not actually at priority 30.
4. Flip one byte of `/data/infusafe/blackbox.log` and run `logverify`.
   It must fail. Restore the file from a copy if you want the chain
   intact; the log is append-only on purpose.

## What this is not

This is a simulation of the software structure. It is not a certified
infusion pump, it is not IEC 62304 conformance evidence by itself, and
the drug limits are a teaching profile. The disclaimer in the README
is part of the project, not a footer.
