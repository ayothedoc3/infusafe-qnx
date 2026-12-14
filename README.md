# InfuSafe-QNX

**Simulation only. Not a medical device. Not for clinical use.**

InfuSafe-QNX is a simulated infusion-pump control stack for the QNX
Global Hackathon 2026 (Robotics & Medical). It is a software model of
why a microkernel RTOS fits the independent-safety story in IEC 62304,
IEC 60601-1-8, and the FDA's infusion-pump guidance. It does not move
fluid, it does not connect to a patient, and the drug library is a
teaching profile written by a physician (MD, MPH), not a hospital protocol.

Infusion pumps injure people when a decimal point slips, when a
concentrated electrolyte is hung, or when the software that was supposed
to notice is the same software that failed. The usual response is a
second check inside the same process. That check dies with the process,
runs at the same priority, and shares the same address space. This
project puts the control loop, the drug-library check, and the safety
supervisor in different processes, at different priorities, talking only
by QNX message passing and pulses.

## Why a microkernel

A safety supervisor that lives in the control process is not independent.
On a microkernel the supervisor is a different address space. A bad
pointer in `pumpd` cannot overwrite `safetyd`. A `SIGKILL` of `pumpd`
is visible to the supervisor as a kernel pulse, not as a timeout it has
to guess at. Priorities are enforced by the kernel: a CPU hog at
priority 25 can freeze the control loop at 20 and still cannot delay
the supervisor at 30 or the stop thread at 28.

Heartbeats are pulses, not shared memory. Pulses do not carry a buffer
the sender can corrupt, and they do not priority-inherit into the
receiver, so a slow client cannot drag the supervisor down. The one
mutex in the pump covers state inside `pumpd` only, and it is created
with priority inheritance so the stop thread is not stuck behind a
lower-priority holder.

The same C sources build for QNX 8.0 (`qcc -Vgcc_ntox86_64`) and, through
a thin shim, for Linux. The Linux path is how the unit tests and the
fault suite run in CI. It is not a substitute for the QEMU image. See
[BUILD.md](BUILD.md).

## Architecture

```mermaid
flowchart LR
  subgraph pumpd ["pumpd  priority 20 / 22 / 28"]
    tick["10 ms timer pulse"]
    loop["control loop"]
    live["liveness thread"]
    stop["interlock thread"]
    tick --> loop
  end
  ders["dersd  priority 16<br/>drug library"]
  safety["safetyd  priority 30<br/>independent supervisor"]
  alarm["alarmd  priority 14<br/>IEC 60601-1-8 alarms<br/>SHA-256 black box"]
  dash["host dashboard<br/>TCP 9000 / HTTP 8080"]

  loop -->|"MsgSend dose check"| ders
  loop -->|"pulse heartbeat + MsgSend status"| safety
  live -->|"pulse liveness"| safety
  safety -->|"MsgSend safe-stop"| stop
  loop -->|"MsgSend alarm"| alarm
  safety -->|"MsgSend alarm"| alarm
  alarm -->|"JSON line"| dash
```

`pumpd` owns a simulated motor, flow, occlusion pressure, and an
air-in-line flag (`src/lib/plant.c`). The enable line is cleared only
by the interlock thread. A runaway actuator ignores the commanded rate
and still honours enable. Operator stop clears `running` and leaves
enable set. Only reset sets enable again. That split is what makes
"safe state" a different path from "the control loop decided to pause".

| Process | Priority | Talks by | Role |
| --- | --- | --- | --- |
| `pumpd` control | 20 | timer pulse in, pulses and MsgSend out | 10 ms plant step |
| `pumpd` liveness | 22 | pulse | proves the I/O band is still scheduled |
| `pumpd` interlock | 28 | receives MsgSend | the stop line, above a priority-25 hog |
| `dersd` | 16 | MsgReceive | hard block and soft confirmation |
| `safetyd` | 30 | pulses in, MsgSend stop | independent check, then alarm |
| `alarmd` | 14 | MsgReceive, TCP | latched alarms and the hash chain |
| `hog` | 25 | none | the starvation scenario, on QNX |

Names: `infusafe_pump`, `infusafe_interlock`, `infusafe_ders`,
`infusafe_safety`, `infusafe_alarm`. On QNX the operator path is also
`/dev/pump0`.

## QNX features, and where they are

These are the calls in the QNX sources. The Linux shim
(`port/linux/src/shim.c`) implements the same symbols with Unix sockets
so CI can run. It is not compiled into the QNX image (`mk/qnx.mk` does
not use `-Iport/linux`).

| Feature | Where |
| --- | --- |
| Resource manager `/dev/pump0` | `resmgr_attach`, `iofunc_func_init`, `io_devctl` in `src/pumpd/platform_qnx.c` (`pump_platform_run`) |
| 10 ms timer pulse at priority 20 | `SIGEV_PULSE_INIT`, `timer_create`, `timer_settime`, `MsgReceivePulse` in `control_thread` |
| Message passing | `MsgSend` / `MsgReceive` / `MsgReply` in `src/pumpd/pump_runtime.c`, `src/dersd/main.c`, `src/safetyd/main.c`, `src/alarmd/main.c` |
| Heartbeat and liveness pulses | `MsgSendPulse` in `pump_runtime_on_tick` and `pump_runtime_on_liveness` |
| `name_attach` services | `serve_loop` in `pump_runtime.c`; `main` in `dersd`, `safetyd`, `alarmd` |
| Disconnect when pumpd dies | `_PULSE_CODE_DISCONNECT` on the heartbeat scoid in `src/safetyd/main.c` |
| Process-death pulse | `procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH)` in `proc_death_thread`, with `SIGEV_MAKE_UPDATEABLE` and `MsgRegisterEvent` |
| Server-channel death | `_NTO_CHF_COID_DISCONNECT`, `_PULSE_CODE_COIDDEATH`, `ConnectServerInfo` stale-pulse check in `coid_death_thread` |
| Latency | `ClockCycles` in `safety_act` and `include/infusafe/timing.h` |
| Priority inheritance inside pumpd | `PTHREAD_PRIO_INHERIT` in `infusafe_mutex_init` (`src/lib/prio.c`), held by `pump_core.c` |
| devctl program / start / stop / fault | `include/infusafe/qnx_devctl.h` and `io_devctl` |
| Image | `qnx/image/snippets/*`, `scripts/run-qemu.sh` (`mkqnximage --type=qemu --arch=x86_64 --extra-dirs`) |

The codelab walks the supervisor and the death pulses without building
a resource manager. That is a different exercise from the resource-manager
codelab. See [docs/codelab.md](docs/codelab.md).

## Clinical hazards

The library is `data/drug_library.jsonl`. Hard limits cannot be confirmed
away. Soft limits need an explicit confirmation. A weight-based drug
without a weight is rejected. Anything that computes above 1200 mL/h is
rejected even if the clinical rate is inside the drug's own hard max
(a dilution error that would otherwise look legal).

| Drug | What a realistic error looks like | What the library does |
| --- | --- | --- |
| Insulin regular | 5 unit/h is an ordinary rate; 50 unit/h is a 10x decimal slip; U-100 (100 unit/mL) is the wrong concentration | hard 30 unit/h, concentration 0.5–1 unit/mL |
| Potassium chloride | 2 mEq/mL is concentrated KCl | concentration hard max 0.2 mEq/mL |
| Heparin | 1000 unit/h is a typical order; 10000 unit/h is a 10x | hard 2500 unit/h |
| Heparin per kg | needs a weight | `kg_hour`, hard 25 unit/kg/h |
| Norepinephrine | 0.1 mcg/kg/min on 70 kg at 16 mcg/mL is 26.25 mL/h | `kg_min` |
| Magnesium sulfate | undiluted 0.5 g/mL | concentration hard max 0.08 g/mL |
| Oxytocin, propofol, dopamine, morphine, saline | ordinary teaching rows | see the file |

`dose_check` in `src/lib/dose.c` is the decision. `tests/test_dose.c`
covers the rows above, including the mechanical 1200 mL/h ceiling.

## Fault scenarios

`faultctl` starts the four services, runs one safe program and eight
faults, and writes JSON. Detection is `supervisor_decide` in
`src/lib/supervisor.c`. The stop is `safety_act` in `src/safetyd/main.c`.

| Scenario | Injection | What independent supervision must see |
| --- | --- | --- |
| `safe_dose` | insulin 5 unit/h at 1 unit/mL | running near 5 mL/h, no high alarm |
| `decimal_10x` | insulin 50 unit/h, confirmation set | hard limit, pump never starts |
| `stuck_sensor` | primary flow forced to 0, secondary still reports delivery | stuck after 10 samples |
| `runaway_rate` | actuator at 400 mL/h | three samples over the margin, then stop |
| `hung_loop` | control thread waits; liveness keeps pulsing | hung, not starvation |
| `process_death` | `SIGKILL` of pumpd | disconnect pulse, then alarm |
| `cpu_starvation` | `hog` at priority 25, or a cooperative stall of both low bands when the host cannot set `SCHED_FIFO` | both bands silent, supervisor's own gap still small |
| `occlusion` | downstream occlusion | pressure ≥ 300 mmHg, flow cut |
| `air_in_line` | air flag | flow forced to 0, latched, enable cleared by the supervisor |

Startup silence is not death. `seen_peer` stays false until the first
heartbeat, so a supervisor that boots first does not safe-stop an empty
channel.

Alarms follow IEC 60601-1-8 ordering: high above medium above low,
latched alarms stay until the operator resets them after the condition
clears, acknowledge pauses the auditory signal only
(`src/lib/alarm.c`). Patterns are names, not audio files. There is no
third-party sound and no logo.

The black box is an append-only SHA-256 chain (`src/lib/sha256.c`,
`src/lib/hashlog.c`). `logverify` recomputes it. A flipped byte or a
deleted middle line fails.

## Results

Design budgets, from `include/infusafe/limits.h`: the stop line is
commanded within **100 ms** of the decision (`INFUSAFE_SAFE_STOP_DEADLINE_US`),
and faultctl's end-to-end detection budget is **250 ms**
(`INFUSAFE_E2E_DEADLINE_US`). The Linux pass bar is looser (1.5 s)
because this host is not a priority scheduler. `within_design_budget`
in the JSON is the 250 ms figure, not the 1.5 s bar.

### QEMU on QNX 8.0

Measured on 14 Dec 2026 on QNX SDP 8.0 (`QNX noname 8.0.0 2026/10/30`,
patch set 806) in an x86_64 `mkqnximage --type=qemu` image, booted
under QEMU 2 vCPU / 1 GB **with TCG, no KVM**. TCG is an emulator, so
these times are indicative, not hardware numbers. Three back-to-back
runs of `/system/bin/faultctl` in the guest (27 scenario runs: the
safe-dose control plus 8 fault scenarios, three times each). The table
gives the median with the range in brackets.

- 27 of 27 runs passed.
- Every one of the 24 fault runs was classified and the flow stopped
  inside the 250 ms end-to-end design budget; the slowest was
  `stuck_sensor` at 105 ms, which needs 10 disagreeing samples by design.
- `logverify` reported the SHA-256 black-box chain OK after the runs.
- Raw JSON: `results/qnx_qemu_results.json` (run 1 of 3); generated
  report: `results/qnx/`.

"End to end" is faultctl's own clock from injection until the alarm is
latched and the pump reports flow stopped. "Stop line" is safetyd's
`ClockCycles` time from its decision to the interlock reply
(`last_stop_us`). `safe_dose` is a control run, not a fault: it is the
time to confirm that a 5 unit/h infusion is running.

| Scenario | End to end | Stop line | Pass | Notes |
| --- | --- | --- | --- | --- |
| safe_dose | 524 ms (524–527) | n/a | 3/3 | control run, not a detection |
| decimal_10x | 1.9 ms (1.8–3.5) | n/a | 3/3 | 50 unit/h rejected by the hard limit before the pump starts |
| stuck_sensor | 103.5 ms (103.5–105.3) | 1.01 ms (0.59–1.30) | 3/3 | needs 10 disagreeing samples by design |
| runaway_rate | 37.3 ms (36.6–37.4) | 0.15 ms (0.10–0.16) | 3/3 | 400 mL/h against a 5 mL/h program |
| hung_loop | 58.3 ms (58.2–60.3) | 0.12 ms (0.10–0.14) | 3/3 | 50 ms heartbeat deadline, I/O band still alive |
| process_death | 12.8 ms (12.6–13.1) | 0.11 ms (0.11–0.11) | 3/3 | SIGKILL of pumpd; `_PULSE_CODE_COIDDEATH` arrived first, then `PROCMGR_EVENT_PROCESS_DEATH` |
| cpu_starvation | 79.2 ms (68.3–80.2) | 0.41 ms (0.10–0.42) | 3/3 | fidelity `sched-fifo`: `hog` spins one thread per vCPU at priority 25 |
| occlusion | 25.4 ms (25.4–27.5) | 0.08 ms (0.08–0.08) | 3/3 | 408 mmHg, flow cut |
| air_in_line | 14.3 ms (14.3–15.3) | 0.11 ms (0.09–0.16) | 3/3 | latched |

These are the numbers to quote for QNX. The Linux-host table below is
CI-grade only and is not a QNX measurement.

### Linux host, indicative

One run of `make evidence` on the development host. These are not QNX
numbers. The CPU-hog row is a cooperative stall (`fidelity` is
`cooperative-stall` in the JSON) because this environment cannot set
`SCHED_FIFO`. The host also widens the heartbeat deadline to 200 ms and
the liveness window to 400 ms (`INFUSAFE_HB_DEADLINE_MS` and friends in
`faultctl` and `scripts/run-host.sh`). On QNX those variables stay unset
and the header values (50 ms, 80 ms, 40 ms) apply, so the starvation
row should move under the 250 ms budget. The stop-line column is the
`ClockCycles` span around the safe-stop message and is the number that
should stay small on both platforms.

| Scenario | End to end | Stop line | Within 250 ms | Alarm |
| --- | --- | --- | --- | --- |
| safe_dose | observation window | n/a | yes (not a detection) | none |
| decimal_10x | 135 µs | n/a | yes | dose rejected |
| stuck_sensor | 102 ms | 98 µs | yes | stuck_sensor |
| runaway_rate | 30 ms | 52 µs | yes | runaway_rate |
| hung_loop | 203 ms | 56 µs | yes | hung_control_loop |
| process_death | 457 µs | 8 µs | yes | process_death |
| cpu_starvation | 447 ms | 38 µs | no (widened host window) | cpu_starvation |
| occlusion | 20 ms | 40 µs | yes | occlusion |
| air_in_line | 10 ms | 56 µs | yes | air_in_line |

The hash chain verified. Full traceability, including the hazards that
are unit-tested rather than injected (concentrated KCl, heparin 10x),
is generated by `tools/gen_evidence.py` into `results/evidence.md` and
`results/evidence.html`.

## Layout

```
include/infusafe/     shared headers, including the QNX devctl numbers
src/pumpd/            plant owner; platform_qnx.c is the resource manager
src/dersd/            drug library service
src/safetyd/          independent supervisor
src/alarmd/           alarms and the black-box log
src/faultctl/         the eight-fault suite
src/lib/              dose, alarm, SHA-256, plant, supervisor decision
port/linux/           Neutrino shim used only by the host build
qnx/image/snippets/   mkqnximage snippets
tools/                dashboard and evidence generator
docs/codelab.md       supervisor and death-notification tutorial
examples/watchdog.c   the codelab's small runnable sample
```

## Licence

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).

Do not commit the QNX Software Development Platform. No QNX headers,
libraries, or binaries belong in this repository.
