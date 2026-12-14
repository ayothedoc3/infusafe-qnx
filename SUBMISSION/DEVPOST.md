# InfuSafe-QNX — Devpost text

**Simulation only. Not a medical device. Not for clinical use.**

Category: Robotics & Medical, QNX Global Hackathon 2026.

## Inspiration

Infusion-pump programming errors and software faults injure patients.
A decimal point on insulin, a bag of concentrated potassium chloride,
a heparin rate off by ten, an air bubble, a line that occludes: these
are ordinary clinical events, and the software is asked to be the last
check. IEC 62304, IEC 60601-1-8, and the FDA's infusion-pump guidance
all push in the same direction. The check that catches a failure of the
controller should not be the controller.

I kept seeing "independent safety" implemented as a second function in
the same process. It shares the address space, it dies in the same
crash, and it runs whenever the control loop runs, which is also
whenever a CPU hog has already frozen the control loop. QNX's
microkernel is a direct answer to that shape: another process, a real
priority, a kernel pulse when the peer disappears, and no shared
memory on the safety path.

The clinical side of the library was written from the point of view of
a physician (MD, MPH). The limits are a teaching profile, not an order
set.

## What it does

InfuSafe-QNX is a simulated infusion pump on QNX 8.0. Four processes:

- `pumpd` steps a simulated motor, flow, pressure, and air sensor every
  10 ms, from a timer pulse at priority 20. On QNX it is also a resource
  manager at `/dev/pump0`.
- `dersd` is the drug library. Hard limits block. Soft limits need
  confirmation. Confirmation cannot override a hard limit. Insulin 50
  unit/h, concentrated KCl, and a 10x heparin rate are rejected.
- `safetyd` runs at priority 30. It watches heartbeats, a liveness
  pulse from a priority-22 thread, and status messages. It recomputes
  the expected delivery itself. When it detects a fault it commands a
  stop on a priority-28 thread, then raises an alarm.
- `alarmd` keeps IEC 60601-1-8 priority ordering (high, medium, low),
  latched versus non-latched behaviour, and a SHA-256 hash-chained log.
  `logverify` checks the chain. A TCP port feeds a small host dashboard.

`faultctl` runs a safe dose and eight faults: stuck sensor, runaway
rate, hung control loop, `SIGKILL` of `pumpd`, a priority-25 CPU hog,
occlusion, air-in-line, and the 10x programming error. Each row records
detection-to-safe-state time. `tools/gen_evidence.py` turns that JSON
into a hazard, control, test, and measured-result report.

The enable line is cleared only by the stop path. The control loop
cannot quietly clear a supervisor stop. Reset is required before the
simulated pump will run again.

## How we built it

C, QNX 8.0, `qcc -Vgcc_ntox86_64`, x86_64 QEMU via `mkqnximage`. The
same logic compiles on Linux with gcc through `port/linux/`, which
answers `MsgSend`, `MsgReceive`, pulses, and `name_attach` with Unix
sockets. GitHub Actions runs that build, the unit tests, the watchdog
sample, and the fault suite. The QNX resource manager and the
process-death APIs are in the QNX sources and are not stubbed out.

No QNX headers or libraries are in the repository. The SDP stays on
the machine that has the licence.

## QNX features used

| Feature | File |
| --- | --- |
| `resmgr_attach`, `iofunc`, `io_devctl` for `/dev/pump0` | `src/pumpd/platform_qnx.c` `pump_platform_run`, `io_devctl` |
| `SIGEV_PULSE_INIT`, `timer_create` 10 ms tick at priority 20 | `control_thread` in the same file |
| `MsgSend`, `MsgReceive`, `MsgReply` | `src/pumpd/pump_runtime.c`, `src/dersd/main.c`, `src/safetyd/main.c`, `src/alarmd/main.c` |
| `MsgSendPulse` heartbeats and liveness | `pump_runtime_on_tick`, `pump_runtime_on_liveness` |
| `name_attach` | the four servers |
| `_PULSE_CODE_DISCONNECT` | `src/safetyd/main.c` receive loop |
| `procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH)`, `SIGEV_MAKE_UPDATEABLE`, `MsgRegisterEvent` | `proc_death_thread` |
| `_NTO_CHF_COID_DISCONNECT`, `_PULSE_CODE_COIDDEATH`, `ConnectServerInfo` | `coid_death_thread` |
| `ClockCycles` | `safety_act`, `include/infusafe/timing.h` |
| `PTHREAD_PRIO_INHERIT` | `src/lib/prio.c` `infusafe_mutex_init` |
| `mkqnximage --type=qemu --arch=x86_64 --extra-dirs` | `scripts/run-qemu.sh`, `qnx/image/snippets/` |

`docs/codelab.md` is a standalone walkthrough of the supervisor and the
death notifications, with `examples/watchdog.c` as the short program.
It is a different topic from a resource-manager codelab.

## Challenges

The supervisor must not `MsgSend` to a thread it is accusing of being
starved. Priority inheritance would wake that thread and hide the bug.
Heartbeats are pulses from the pump to the supervisor. The stop message
goes to a thread that sits above the hog.

Hang, starvation, and death look similar if you only watch one counter.
A second thread at a different priority, plus the supervisor's own
housekeeping gap, splits them. Startup silence is not death: the
supervisor ignores a quiet channel until the first heartbeat.

On a Linux CI runner, `SCHED_FIFO` is not available. Pretending the hog
ran would fake the result. `faultctl` records `fidelity:
cooperative-stall` and stalls the same two bands the hog would have
starved. The JSON says so. The QNX image is where priority 25 is real.

`mkqnximage --extra-dirs` searches for snippets. It does not copy an
arbitrary directory into the image. The script copies
`qnx/image/snippets` into the image project's `local/snippets` and
passes `--repos` at a staging directory of basenames. `__BIN_PATH__`
is `bin` on SDP 8.0.2 and was `xbin` on older images; the startup
fragment tries both.

A status `MsgSend` that shares a coid with the heartbeat makes a
timeout look like process death. They are separate connections, and
only the heartbeat scoid counts.

## Accomplishments

- A control loop, a drug-library service, and a supervisor that share
  no memory and no priority.
- Realistic blocks: insulin 10x, concentrated KCl, heparin 10x,
  U-100 insulin as a concentration error, weight-based norepinephrine,
  undiluted magnesium, and a mechanical mL/h ceiling.
- Eight fault injections plus a safe-dose control, with measured
  latencies and a hash-chained log that detects tampering.
- A generated traceability report from hazard to measured result.
- A host dashboard a judge can open, and a Linux CI run that does not
  need the SDP.
- A codelab that is actually about death notifications.

## What we learned

Independence is a scheduling and an IPC property, not a comment. The
kernel already had the tools: a pulse on channel death, a process-death
event, a priority that a hog cannot reach, a message copy that does not
share a pointer. The work was to use them so that each fault has one
honest classification.

Also: a 2 ms status timeout is a bound, not a goal, and a client retry
loop against a dead name will happily hide a 400 µs detection behind
two seconds of reconnects. Measure the supervisor's own timestamp.

## What's next

Fill the QEMU column in the README with a guest that has KVM, and again
without, labelled as such. Add a soft-limit confirmation path to the
demo so a medium-priority alarm is on screen next to the high ones.
The teaching library should be reviewed by a second clinician before
anyone treats a number in it as an order. None of that turns this into
a medical device.

## Built with

QNX SDP 8.0, `qcc`, `mkqnximage`, QEMU x86_64, C11, POSIX threads,
Python 3 standard library. No third-party logos, no audio assets, no
copied drug database. Apache License 2.0.

## Demo

`SUBMISSION/DEMO_SCRIPT.md` is the 2:30 outline. Silence, or a tone you
generated yourself. No copyrighted music.
