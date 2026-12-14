# InfuSafe-QNX — Devpost text

**Simulation only. Not a medical device. Not for clinical use.**

Category: Robotics & Medical, QNX Global Hackathon 2026. Also entered for
the Best Codelab / Tutorial and Best use of QNX-specific Technologies
bonus prizes.

Repo: https://github.com/ayothedoc3/infusafe-qnx (Apache-2.0)
Codelab: `docs/codelab.md` in the repo.

## Results on QNX 8.0 (measured)

Everything in this section is a real run on **QNX SDP 8.0** in an x86_64
`mkqnximage --type=qemu` image under QEMU **without KVM** (software
emulation, 2 vCPU, 1 GB). Emulated times are slower and noisier than
hardware, so read them as indicative. Three back-to-back runs of the
fault suite inside the guest; median and range.

- **27 of 27 scenario runs passed** (safe-dose control + 8 fault
  scenarios, three runs each).
- **All 24 fault runs stopped the flow inside the 250 ms end-to-end
  design budget.** The slowest is the stuck sensor at 105 ms, which needs
  ten disagreeing samples by design.
- **SIGKILL of the control process: 12.8 ms end to end (12.6–13.1), and
  0.11 ms from the supervisor's decision to the stop-line reply.**
- **The SHA-256 black-box chain verified OK** with `logverify` after the
  runs.

| Scenario (QNX 8.0, QEMU TCG) | End to end | Decision to stop line | Pass |
| --- | --- | --- | --- |
| decimal_10x (hard limit blocks 50 unit/h insulin) | 1.9 ms | n/a | 3/3 |
| stuck_sensor | 103.5 ms | 1.01 ms | 3/3 |
| runaway_rate (400 mL/h vs 5 mL/h) | 37.3 ms | 0.15 ms | 3/3 |
| hung_loop (control thread stops, I/O band alive) | 58.3 ms | 0.12 ms | 3/3 |
| **process_death (SIGKILL pumpd)** | **12.8 ms** | **0.11 ms** | 3/3 |
| cpu_starvation (priority-25 hog on both vCPUs) | 79.2 ms | 0.41 ms | 3/3 |
| occlusion | 25.4 ms | 0.08 ms | 3/3 |
| air_in_line | 14.3 ms | 0.11 ms | 3/3 |
| safe_dose (control run, not a fault) | 524 ms | n/a | 3/3 |

"End to end" is the fault-suite clock from injection until the alarm is
latched and the pump reports flow stopped. "Decision to stop line" is
`ClockCycles` inside `safetyd`, from the decision to the reply from the
priority-28 interlock thread. Files: `results/qnx_qemu_results.json`,
`results/qnx/evidence.md`, README "QEMU on QNX 8.0".

**Linux host numbers are a different thing.** The same sources also build
on Linux with gcc, through a small shim (`port/linux/`), so GitHub
Actions can run the tests without the SDP. That run has no QNX kernel,
no priorities and no kernel death pulses: process death there is 457 µs
end to end, and the CPU-hog row is a cooperative stall. Those figures are
CI-grade, they are not QNX measurements, and none of the claims above
rest on them. They are listed separately in the README.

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
  10 ms, from a timer pulse at priority 20. It is a resource manager at
  `/dev/pump0`: program, start, stop, status, fault injection and reset
  are `devctl` calls.
- `dersd` is the drug library. Hard limits block. Soft limits need
  confirmation. Confirmation cannot override a hard limit. Insulin 50
  unit/h, concentrated KCl, and a 10x heparin rate are rejected.
- `safetyd` runs at priority 30. It watches heartbeats, a liveness
  pulse from a priority-22 thread, kernel death notifications, and status
  messages. It recomputes the expected delivery itself. When it detects a
  fault it commands a stop on a priority-28 thread, then raises an alarm.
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

C, QNX SDP 8.0 (baseline `com.qnx.qnx800` plus patch set 806),
`qcc -Vgcc_ntox86_64` with `-Wall -Wextra -Werror`, x86_64 image built
with `mkqnximage --type=qemu`, run under QEMU. The same logic compiles on
Linux with gcc through `port/linux/`, which answers `MsgSend`,
`MsgReceive`, pulses, and `name_attach` with Unix sockets, so CI can
run the unit tests and the fault suite. The QNX resource manager and the
process-death APIs are in the QNX sources and are not stubbed out.

No QNX headers or libraries are in the repository. The SDP stays on
the machine that has the licence.

## How the judging criteria map

- **Technological Implementation.** About 5,500 lines of C (sources and headers) across four
  daemons and four tools, built with `qcc` and run on QNX 8.0: a
  resource manager, kernel message passing, pulses, `SCHED_FIFO`
  priorities, a POSIX timer pulse, priority-inheriting mutexes, process
  death and channel disconnect notifications, `ClockCycles` timing, and
  an image built with `mkqnximage`. The proof is the QEMU table above,
  the guest console in the demo video, and `results/qnx_qemu_results.json`.
  Unit tests and CI cover the logic that is not QNX-specific.
- **Design.** A coherent product, not a loop: operator CLI, drug library
  with hard and soft limits, IEC-style alarm priorities and latching, a
  tamper-evident black box, a read-only dashboard, and a generated
  hazard-to-test traceability report.
- **Potential Impact.** Infusion errors are a known, specific harm in a
  market QNX serves (IEC 62304 medical devices). The project shows why the
  independence of a safety check is a property of the OS: separate
  address space, kernel-enforced priority, and a kernel-delivered death
  pulse instead of a guess from a timeout.
- **Innovation and AI creativity.** Not a watchdog: the supervisor
  classifies hang, starvation and death differently from two
  different-priority liveness signals plus its own scheduling gap, and it
  recomputes delivered volume independently. The measurements and the
  traceability report are generated from real runs. The project was built
  with AI assistance, and the clinical hazard model comes from a physician.

## Bonus prize: Best use of QNX-specific technologies

| Feature | Where | What it does here |
| --- | --- | --- |
| Resource manager, `resmgr_attach`, `iofunc`, `io_devctl` at `/dev/pump0` | `src/pumpd/platform_qnx.c` | the pump's whole control API is devctl |
| `SIGEV_PULSE_INIT` + `timer_create` | `control_thread` | 10 ms tick delivered as a pulse at priority 20 |
| `MsgSend` / `MsgReceive` / `MsgReply` | `pump_runtime.c`, `dersd`, `safetyd`, `alarmd` | dose check, status, safe-stop, alarms |
| `MsgSendPulse`, `name_attach` | `pump_runtime_on_tick`, the four servers | heartbeat and liveness pulses |
| Fixed priorities 14 / 16 / 20 / 22 / 25 / 28 / 30 | `include/infusafe/limits.h`, `src/lib/prio.c` | a hog at 25 starves the control loop and cannot touch the supervisor |
| `PTHREAD_PRIO_INHERIT` | `infusafe_mutex_init` | stop thread is not stuck behind a low-priority holder |
| `_PULSE_CODE_DISCONNECT` | `safetyd` receive loop | heartbeat client dropped |
| `procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH)`, `SIGEV_MAKE_UPDATEABLE`, `MsgRegisterEvent(SYSMGR_COID)` | `proc_death_thread` | the process manager tells safetyd the pid that died |
| `_NTO_CHF_COID_DISCONNECT`, `_PULSE_CODE_COIDDEATH`, `ConnectServerInfo` | `coid_death_thread` | arrives first when pumpd is killed; stale pulses are rejected |
| `ClockCycles` | `safety_act`, `timing.h` | the 0.11 ms decision-to-stop figure |
| `mkqnximage --type=qemu` snippets | `qnx/image/snippets/`, `scripts/run-qemu.sh` | services start from `post_start` at boot |

In the real run, after `SIGKILL` of `pumpd`, `safetyd` logged the
`_PULSE_CODE_COIDDEATH` first, stopped the pump, and then received the
heartbeat `_PULSE_CODE_DISCONNECT` and the `PROCMGR_EVENT_PROCESS_DEATH`
pulse carrying the pid. All three paths fire on QNX 8.0.

## Bonus prize: Best Codelab / Tutorial

`docs/codelab.md`: **"A safety supervisor with QNX message passing and
death notifications"**. It is deliberately not a resource-manager
tutorial. It walks from a 90-line channel-and-pulse example
(`examples/watchdog.c`, which compiles with `qcc` and was run on the QNX
8.0 guest: disconnect pulse in about 1.1–1.3 ms under QEMU TCG) through
priorities and why the supervisor must not `MsgSend` to a thread it is
accusing, hang versus starvation versus death, the three ways QNX tells
you a peer is gone, and then runs the full fault suite on a QEMU image
with the measured results. It has exercises, exact commands for SDP 8.0
and QEMU without KVM, and the pitfalls we actually hit.

## QNX features used (build and run)

- QNX version: SDP 8.0 (guest `QNX 8.0.0 2026/10/30`), target x86_64
  under QEMU. No hardware needed.
- Toolchain: `qcc -Vgcc_ntox86_64`, host Linux. Image: `mkqnximage`.
- `BUILD.md` has the exact steps, including the SDP packages the CLI
  install needs and the pitfalls below. `scripts/run-qemu.sh` builds the
  image and boots it with user-mode networking when libvirt is not there.

## Challenges

The supervisor must not `MsgSend` to a thread it is accusing of being
starved. Priority inheritance would wake that thread and hide the bug.
Heartbeats are pulses from the pump to the supervisor. The stop message
goes to a thread that sits above the hog.

Hang, starvation, and death look similar if you only watch one counter.
A second thread at a different priority, plus the supervisor's own
housekeeping gap, splits them. Startup silence is not death: the
supervisor ignores a quiet channel until the first heartbeat.

The first real QNX run found things a Linux build could not:

- `resmgr_io_funcs_t.devctl` takes `RESMGR_OCB_T *`, not
  `iofunc_ocb_t *`; `-Werror` caught it.
- With 2 vCPUs, one spinning hog thread never starved `pumpd`: the
  scheduler moved the pump to the idle core. The hog now spins one thread
  per CPU, and the fault suite polls at priority 26 so the observer is not
  starved by the fault it injects.
- The first fault after boot had no interlock connection, and the
  supervisor retried a dead name for 200 ms before raising the alarm
  (`detect_to_safe_us=210015`). After the fix, process death on a cold
  start is 315 µs.
- `mkqnximage --repos` replaces its default search path; passing only
  the staging directory makes toybox and libc++ "missing".
- The CLI baseline install alone is a host-only tree; patch set 806 and
  a few target packages provide the QEMU image's files.

On a Linux CI runner, `SCHED_FIFO` is not available. Pretending the hog
ran would fake the result. The suite records `fidelity:
cooperative-stall` there. The QNX image is where priority 25 is real.

## Accomplishments

- A control loop, a drug-library service, and a supervisor that share
  no memory and no priority, running on QNX 8.0.
- Realistic blocks: insulin 10x, concentrated KCl, heparin 10x,
  U-100 insulin as a concentration error, weight-based norepinephrine,
  undiluted magnesium, and a mechanical mL/h ceiling.
- Eight fault scenarios plus a safe-dose control, measured on QNX, with
  a hash-chained log that detects tampering.
- A generated traceability report from hazard to measured result.
- A host dashboard a judge can open, and a Linux CI run that does not
  need the SDP.
- A codelab that is actually about death notifications, tested on the
  guest.

## What we learned

Independence is a scheduling and an IPC property, not a comment. The
kernel already had the tools: a pulse on channel death, a process-death
event, a priority that a hog cannot reach, a message copy that does not
share a pointer. The work was to use them so that each fault has one
honest classification.

Also: a retry loop against a dead name will happily hide a 300 µs
detection behind 200 ms of reconnects. Measure the supervisor's own
timestamp, and test the cold path, not only the warm one.

## What's next

Run the same suite on a KVM host or a Raspberry Pi 5 and publish the
two columns side by side, labelled. Add a soft-limit confirmation path to
the demo so a medium-priority alarm is on screen next to the high ones.
Run `mkqnximage` with the security option and write the `secpol`
policy for `/dev/pump0`. The teaching library should be reviewed by a
second clinician before anyone treats a number in it as an order. None of
that turns this into a medical device.

## Built with

QNX SDP 8.0, `qcc`, `mkqnximage`, QEMU x86_64, C11, POSIX threads,
Python 3 standard library. No third-party logos, no audio assets, no
copied drug database. Apache License 2.0.

## Demo

A video under three minutes, recorded from the real QNX guest: boot,
services and priorities from `pidin`, a blocked 10x dose, live fault
injection with the dashboard, the suite, the black-box verification and
the measured table. The narration is synthetic speech. See
`SUBMISSION/DEMO_SCRIPT.md` for the outline. No copyrighted music.
