/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Pure supervisor decision logic. The process in src/safetyd feeds it
 * heartbeats, liveness pulses, and status messages; unit tests feed it
 * snapshots. No clocks, threads, or message passing live here.
 */
#ifndef INFUSAFE_SUPERVISOR_H
#define INFUSAFE_SUPERVISOR_H

#include "infusafe/alarm.h"

#include <stdint.h>

enum {
    SUP_OK = 0,
    SUP_DEADLINE_MISS,
    SUP_HUNG_LOOP,
    SUP_CPU_STARVATION,
    SUP_PROCESS_DEATH,
    SUP_RUNAWAY_RATE,
    SUP_STUCK_SENSOR,
    SUP_AIR_IN_LINE,
    SUP_OCCLUSION
};

typedef struct sup_state {
    int seen_peer;
    int peer_connected;
    uint64_t last_hb_ns;
    uint64_t last_live_ns;
    uint64_t last_house_ns;
    uint64_t last_self_gap_ns;
    uint32_t last_seq;
    int have_program;
    int have_anchor;
    double authorized_ml_h;
    double expected_volume_ml;
    uint64_t last_integrate_ns;
    int runaway_trips;
    int stuck_trips;
    int air;
    int occlusion;
    int running;
    double last_measured_ml_h;
    double last_primary_ml_h;
    double last_volume_ml;
    double last_pressure_mmhg;
} sup_state_t;

typedef struct sup_status_sample {
    uint64_t now_ns;
    uint32_t seq;
    double measured_ml_h;
    double primary_ml_h;
    double volume_ml;
    double pressure_mmhg;
    int air;
    int running;
} sup_status_sample_t;

typedef struct sup_verdict {
    int fault;
    int safe_stop;
    int alarm_code;
    int alarm_prio;
    double expected_volume_ml;
    double expected_rate_ml_h;
    double reported_volume_ml;
    char reason[160];
} sup_verdict_t;

void supervisor_state_init(sup_state_t *state);
void supervisor_set_program(sup_state_t *state, double authorized_ml_h);
void supervisor_note_heartbeat(sup_state_t *state, uint64_t now_ns, uint32_t seq);
void supervisor_note_liveness(sup_state_t *state, uint64_t now_ns);
void supervisor_note_disconnect(sup_state_t *state);
void supervisor_note_housekeeping(sup_state_t *state, uint64_t now_ns);
void supervisor_observe_status(sup_state_t *state, const sup_status_sample_t *sample);
void supervisor_decide(const sup_state_t *state, uint64_t now_ns, sup_verdict_t *verdict);
const char *supervisor_fault_str(int fault);

#endif /* INFUSAFE_SUPERVISOR_H */
