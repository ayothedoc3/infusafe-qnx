# InfuSafe-QNX evidence report

**Simulation only. Not a medical device. Not for clinical use.**

Platform: `qnx`.

indicative on a non-real-time host; QEMU numbers belong in the README table

Design budgets: detection-to-safe-state end to end 250000 us (250.00 ms), stop-line send 100000 us (100.00 ms). Hash chain: **ok**.

Host numbers are indicative. A QEMU run without KVM is slower than the design budget and must be copied into the README results table separately. `within_design_budget` compares the measured end-to-end time with the QNX design value, not with the looser Linux pass bar (1.5 s).

| Hazard | Harm | Control | Test | Result | End to end | Stop line | Alarm | Within design |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| H-DOSE-OK A correct insulin order is rejected or delivered at the wrong rate | Under- or over-delivery of a drug the library considers safe | dersd accepts insulin regular at 5 unit/h and 1 unit/mL; pumpd integrates that commanded mL/h | `safe_dose` | pass | 527432 us (527.43 ms) | 0 us | none | yes |
| H-DOSE-10X Decimal-point slip programs a 10x insulin rate | Severe hypoglycaemia from insulin over-infusion | Hard limit 30 unit/h on insulin_regular. Confirmation cannot override a hard limit | `decimal_10x` | pass | 1833 us (1.83 ms) | 0 us | dose_rejected | yes |
| H-DOSE-KCL Concentrated potassium chloride (2 mEq/mL) selected from the library | Cardiac arrest from undiluted KCl | kcl concentration hard max 0.2 mEq/mL in data/drug_library.jsonl; unit-tested, not a faultctl scenario | `` | not measured | n/a | n/a |  |  |
| H-DOSE-HEPARIN Heparin 10000 unit/h entered instead of 1000 | Major haemorrhage | heparin hard max 2500 unit/h. Soft confirmation cannot raise it | `` | not measured | n/a | n/a |  |  |
| H-SENSOR-STUCK Primary flow sensor stuck at zero while fluid is still moving | Uncommanded delivery with a silent flow reading | safetyd compares primary and secondary flow. pumpd's local loop is not allowed to clear this fault | `stuck_sensor` | pass | 107807 us (107.81 ms) | 830 us | stuck_sensor | yes |
| H-RUNAWAY Actuator runs away above the authorized rate | Over-infusion of whatever drug is loaded | Independent rate check in safetyd (authorized x 1.25, at least +5 mL/h, three samples) then the priority-28 stop line | `runaway_rate` | pass | 39549 us (39.55 ms) | 124 us | runaway_rate | yes |
| H-HUNG-LOOP Control thread stops taking its 10 ms tick | Pump freezes in the last commanded state | Heartbeat deadline versus a live I/O-priority liveness pulse. Classified as hung, not as CPU starvation | `hung_loop` | pass | 58329 us (58.33 ms) | 114 us | hung_control_loop | yes |
| H-PROC-DEATH pumpd is killed or crashes | No control process, motor enable left in the last state | Channel disconnect pulse on the heartbeat connection. On QNX, also procmgr_event_notify_add and _NTO_CHF_COID_DISCONNECT | `process_death` | pass | 14519 us (14.52 ms) | 109 us | process_death | yes |
| H-CPU-STARVE A priority-25 CPU hog starves the control loop and the liveness thread | Missed therapy and a supervisor that cannot tell a hang from preemption if it shares their priority | safetyd at priority 30, stop thread at 28. Both bands silent while the supervisor's own housekeeping is on time | `cpu_starvation` | pass | 92751 us (92.75 ms) | 309 us | cpu_starvation | yes |
| H-OCCLUSION Downstream occlusion | Line rupture, extravasation, or a bolus when the occlusion clears | Plant pressure trips at 300 mmHg. Local stop plus supervisor safe-stop and a latched high alarm | `occlusion` | pass | 26393 us (26.39 ms) | 92 us | occlusion | yes |
| H-AIR Air in the administration set | Venous air embolism | Air forces flow to zero, latches, and is re-checked by safetyd. Reset is required before enable returns | `air_in_line` | pass | 14210 us (14.21 ms) | 77 us | air_in_line | yes |

## Notes

- **H-DOSE-OK** (`safe_dose`, fidelity `host`): running=1 actual_ml_h=5 volume_ml=0.0005556 highest=0
- **H-DOSE-10X** (`decimal_10x`, fidelity `host`): status=hard_limit reason=rate 50 units/h exceeds hard maximum 30 (10x-class errors are blocked here) running=0
- **H-DOSE-KCL** (``, fidelity `n/a`): No matching scenario in the results JSON.
- **H-DOSE-HEPARIN** (``, fidelity `n/a`): No matching scenario in the results JSON.
- **H-SENSOR-STUCK** (`stuck_sensor`, fidelity `host`): fault=stuck_sensor alarm=stuck_sensor e2e_us=107807 stop_us=830
- **H-RUNAWAY** (`runaway_rate`, fidelity `host`): fault=runaway_rate alarm=runaway_rate e2e_us=39549 stop_us=124
- **H-HUNG-LOOP** (`hung_loop`, fidelity `host`): fault=hung_loop alarm=hung_control_loop e2e_us=58329 stop_us=114
- **H-PROC-DEATH** (`process_death`, fidelity `host`): fault=process_death alarm=process_death e2e_us=14519 stop_us=109
- **H-CPU-STARVE** (`cpu_starvation`, fidelity `sched-fifo`): fault=cpu_starvation alarm=cpu_starvation e2e_us=92751 stop_us=309
- **H-OCCLUSION** (`occlusion`, fidelity `host`): fault=occlusion alarm=occlusion e2e_us=26393 stop_us=92
- **H-AIR** (`air_in_line`, fidelity `host`): fault=air_in_line alarm=air_in_line e2e_us=14210 stop_us=77

Standards named above are the design references for this simulation. This repository does not claim conformance.
