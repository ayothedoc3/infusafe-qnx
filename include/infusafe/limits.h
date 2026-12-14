/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Design constants shared by the control loop, the supervisor, faultctl
 * and the evidence report. Changing a deadline here changes the claim
 * the report makes; keep them aligned.
 */
#ifndef INFUSAFE_LIMITS_H
#define INFUSAFE_LIMITS_H

/* Control loop period: 10 ms. */
#define INFUSAFE_TICK_NS            10000000LL

/* SCHED_FIFO bands. The CPU-hog fault sits BETWEEN the control plane
 * and the safety plane on purpose: priority 25 must not be able to
 * delay the supervisor (30) or the stop line (28). */
#define INFUSAFE_PRIO_CONTROL       20
#define INFUSAFE_PRIO_IO            22
#define INFUSAFE_PRIO_LIVENESS      22
#define INFUSAFE_PRIO_HOG           25
#define INFUSAFE_PRIO_INTERLOCK     28
#define INFUSAFE_PRIO_SAFETY        30
#define INFUSAFE_PRIO_ALARM         14
#define INFUSAFE_PRIO_DERS          16

/* Heartbeat deadline: five missed 10 ms ticks. */
#define INFUSAFE_HB_DEADLINE_NS     50000000LL

/* Liveness pulses are every 50 ms. "Fresh" means the I/O band has run
 * inside this window, so a stalled control loop is a hang rather than
 * whole-process starvation. */
#define INFUSAFE_LIVENESS_PERIOD_NS 50000000LL
#define INFUSAFE_LIVE_FRESH_NS      80000000LL

/* Supervisor housekeeping is 10 ms. A gap under this bound is evidence
 * the safety priority band itself is still being scheduled. */
#define INFUSAFE_SELF_OK_NS         40000000LL

/* Design requirement: command the safe state within 100 ms of detection.
 * faultctl's end-to-end budget is wider because it includes detection. */
#define INFUSAFE_SAFE_STOP_DEADLINE_US  100000
#define INFUSAFE_E2E_DEADLINE_US        250000

/* Runaway if measured flow exceeds BOTH a 25% ratio and a 5 mL/h
 * absolute margin, for this many consecutive status samples. */
#define INFUSAFE_RUNAWAY_RATIO      1.25
#define INFUSAFE_RUNAWAY_ABS_ML_H   5.0
#define INFUSAFE_RUNAWAY_TRIPS      3

/* Stuck sensor: primary and secondary disagree by more than half the
 * secondary reading, while secondary shows real flow, for this many
 * consecutive samples (10 x 10 ms = 100 ms). */
#define INFUSAFE_STUCK_REL          0.5
#define INFUSAFE_STUCK_TRIPS        10

/* Downstream occlusion pressure trip, mmHg. */
#define INFUSAFE_PRESSURE_TRIP_MMHG 300.0

/* Mechanical ceiling of the simulated pump mechanism. */
#define INFUSAFE_PUMP_MAX_ML_H      1200.0

/* Status/alarm TCP published by alarmd for the host dashboard. */
#define INFUSAFE_STATUS_PORT        9000

/* IPC send budget from the control loop. A slow peer must not stall
 * the 10 ms tick; the supervisor detects the missed update instead. */
/* Upper bound on a status MsgSend, not the measured stop latency.
 * The server replies before it acts, so this is slack for a loaded host. */
#define INFUSAFE_SEND_TIMEOUT_NS    20000000LL

#define INFUSAFE_NAME_SAFETY        "infusafe_safety"
#define INFUSAFE_NAME_DERS          "infusafe_ders"
#define INFUSAFE_NAME_ALARM         "infusafe_alarm"
#define INFUSAFE_NAME_PUMP          "infusafe_pump"
#define INFUSAFE_NAME_INTERLOCK     "infusafe_interlock"

#define INFUSAFE_DEV_PATH           "/dev/pump0"

#endif /* INFUSAFE_LIMITS_H */
