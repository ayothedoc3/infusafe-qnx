# Demo script — 2:21 (final video)

**Simulation only. Not a medical device.** The video says so in the cards and
keeps a banner on every card and on the dashboard.

This file is the script of the video that was actually recorded, so it matches
the real run. Everything on screen is a real run: the QNX 8.0 image booting in
QEMU (TCG, no KVM), commands typed into the guest over ssh, and the read-only host
dashboard polling alarmd through the QEMU port forward. Only idle waits are
cut or sped up, and sped-up parts carry an on-screen label. The voice is
synthetic text-to-speech. No music, no third-party logos, no SDP licence dialog.

The guest session is reproducible with `scripts/run-qemu.sh`,
`scripts/guest-fresh.sh` and the commands in `docs/codelab.md` section 7.

| Scene | Spoken text | On-screen captions |
|---|---|---|
| Problem | Infusion pump errors injure patients: a misplaced decimal, a frozen program, a crashed controller. Infu-Safe Q N X is a simulated pump on Q N X eight, where the safety check does not share the controller's fate. | Infusion pump errors injure patients: / a misplaced decimal, a frozen program, a crashed controller. / InfuSafe-QNX: a simulated pump on QNX 8, where the safety check does not share the controller's fate. |
| Architecture | Four isolated processes. Pump D is a resource manager at slash dev slash pump zero, on a ten millisecond timer pulse. Ders D blocks hard-limit doses. Safety D runs at priority thirty, in its own address space. Alarm D keeps a hash-chained black box. | Four isolated processes. / pumpd: resource manager at /dev/pump0, 10 ms timer pulse. / dersd blocks hard-limit doses. / safetyd: priority 30, its own address space. / alarmd keeps a hash-chained black box. |
| Live QNX boot in QEMU | This is the real Q N X eight image, booting in QEMU. No KVM, so it is emulated and slower than hardware. The four services start at boot, and pidin shows safety D above the pump's control loop. | The real QNX 8.0 image, booting in QEMU. / No KVM: emulated, slower than hardware. / Four services start at boot; pidin shows safetyd above the pump's control loop. |
| Drug library: 10x insulin rate | First, a ten-times insulin rate. The drug library rejects it before the pump ever runs. A normal five unit rate is accepted, and the infusion starts. | A 10x insulin rate: rejected by the drug library. / A normal 5 unit/h rate is accepted and starts. |
| Fault 1: hung control loop | Now live faults. First, the control loop hangs. The I O thread keeps pulsing, so safety D classifies a hung loop, and stops the pump. | Fault 1: the control loop hangs; the I/O thread still pulses. / safetyd classifies hung_loop and stops the pump. |
| Fault 2: SIGKILL of pumpd | Next, I kill the pump with sig kill. The kernel delivers a channel death pulse and a process death event, and the supervisor acts in about a tenth of a millisecond. | Fault 2: SIGKILL of pumpd. / Kernel channel-death pulse and process-death event; / the supervisor acts in about 0.1 ms. |
| Fault 3: priority-25 CPU hog | Finally, a priority twenty-five hog starves the control loop. The supervisor, at thirty, is still scheduled, and reports C P U starvation. | Fault 3: a priority-25 hog starves the control loop. / The supervisor at priority 30 is still scheduled: cpu_starvation. |
| Whole suite and black-box tamper check | The whole suite, live: nine scenarios, all pass, and the black box hash chain verifies. Flip one byte, and verification fails. | Whole fault suite, live: 9 scenarios, all PASS. / Black-box hash chain verifies. / Flip one byte: verification fails. |
| Measured results | Measured on Q N X, three runs. Twenty-seven of twenty-seven pass, every fault inside the two hundred fifty millisecond budget. Process death: under thirteen milliseconds end to end, about a tenth of a millisecond to stop. Emulated, indicative times. | Measured on QNX 8.0 under QEMU, no KVM: 3 runs. / 27 of 27 pass; every fault inside the 250 ms budget. / Process death: 12.8 ms end to end, 0.11 ms to stop. / Emulated, indicative times. |
| QNX features used | Q N X features: a resource manager, message passing, pulses, fixed priorities, priority inheritance, process death events, channel disconnect pulses, and Clock Cycles. Plus a codelab. | QNX features: resource manager, message passing, pulses, / fixed priorities, priority inheritance, process-death events, / channel-disconnect pulses, ClockCycles. Plus a codelab. |
| Close | Infu-Safe Q N X. Open source, Apache two. Simulation only. Not a medical device. | InfuSafe-QNX. Open source, Apache-2.0. / Simulation only. Not a medical device. |

## Scene sources

1. Title card, then the architecture card (generated images, no recorded footage).
2. Boot: `ls /dev/kvm` (absent, so TCG), `tail -f` of the QEMU serial log through startup, then `uname -a`, `pidin` priorities and `ls -l /dev/pump0` in the guest.
3. Drug library: `pumpctl program insulin_regular 1 50 20` (hard_limit, rejected), then `pumpctl program insulin_regular 1 5 20`, `start`, `status`.
4. Faults: injections on a freshly restarted guest with the live dashboard on the right and the daemon log below the shell: control-loop hang, a SIGKILL of pumpd, and a priority-25 hog.
5. Suite: `/system/bin/faultctl --out /tmp/results.json` (9 scenarios, 0 failed), `logverify` OK, then an `awk` edit of one black-box line and `logverify` FAIL.
6. Results card: medians and ranges of 3 runs from `results/qnx_qemu_results.json`.

Caveat to keep in the Devpost text: timings come from QEMU TCG, so they are indicative.
