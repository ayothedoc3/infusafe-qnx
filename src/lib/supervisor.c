/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#include "infusafe/supervisor.h"
#include "infusafe/alarm.h"
#include "infusafe/limits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Runtime overrides so a non-real-time host can widen the same logic
 * the QNX image runs at the design values in limits.h. Unset means
 * the design constant. */
static uint64_t env_ns(const char *name, uint64_t fallback)
{
    const char *v = getenv(name);
    long ms;
    if (v == NULL || v[0] == '\0') {
        return fallback;
    }
    ms = strtol(v, NULL, 10);
    if (ms <= 0) {
        return fallback;
    }
    return (uint64_t)ms * 1000000ull;
}

void supervisor_state_init(sup_state_t *state)
{
    if (state != NULL) {
        memset(state, 0, sizeof(*state));
    }
}

void supervisor_set_program(sup_state_t *state, double authorized_ml_h)
{
    if (state == NULL) {
        return;
    }
    state->authorized_ml_h = authorized_ml_h;
    state->have_program = 1;
    state->expected_volume_ml = 0.0;
    state->last_integrate_ns = 0;
    state->have_anchor = 0;
    state->runaway_trips = 0;
    state->stuck_trips = 0;
}

void supervisor_note_heartbeat(sup_state_t *state, uint64_t now_ns, uint32_t seq)
{
    if (state == NULL) {
        return;
    }
    state->seen_peer = 1;
    state->peer_connected = 1;
    state->last_hb_ns = now_ns;
    state->last_seq = seq;
}

void supervisor_note_liveness(sup_state_t *state, uint64_t now_ns)
{
    if (state != NULL) {
        state->last_live_ns = now_ns;
    }
}

void supervisor_note_disconnect(sup_state_t *state)
{
    if (state != NULL) {
        state->peer_connected = 0;
    }
}

void supervisor_note_housekeeping(sup_state_t *state, uint64_t now_ns)
{
    if (state == NULL) {
        return;
    }
    if (state->last_house_ns != 0 && now_ns >= state->last_house_ns) {
        state->last_self_gap_ns = now_ns - state->last_house_ns;
    } else {
        state->last_self_gap_ns = 0;
    }
    state->last_house_ns = now_ns;
}

void supervisor_observe_status(sup_state_t *state, const sup_status_sample_t *sample)
{
    double limit;
    int disagree = 0;

    if (state == NULL || sample == NULL) {
        return;
    }
    /* Advance the anchor while the pump is idle so a later start does not
     * bill the stopped interval. Volume counts only while delivery is on. */
    if (state->have_program && state->have_anchor && sample->running &&
        sample->now_ns > state->last_integrate_ns) {
        double dt_h = (double)(sample->now_ns - state->last_integrate_ns) / 1e9 / 3600.0;
        state->expected_volume_ml += state->authorized_ml_h * dt_h;
    }
    if (state->have_program) {
        state->last_integrate_ns = sample->now_ns;
        state->have_anchor = 1;
    }
    state->last_measured_ml_h = sample->measured_ml_h;
    state->last_primary_ml_h = sample->primary_ml_h;
    state->last_volume_ml = sample->volume_ml;
    state->last_pressure_mmhg = sample->pressure_mmhg;
    state->running = sample->running;
    if (sample->air) {
        state->air = 1;
    }
    if (sample->pressure_mmhg >= INFUSAFE_PRESSURE_TRIP_MMHG) {
        state->occlusion = 1;
    }

    limit = state->authorized_ml_h * INFUSAFE_RUNAWAY_RATIO;
    if (limit < state->authorized_ml_h + INFUSAFE_RUNAWAY_ABS_ML_H) {
        limit = state->authorized_ml_h + INFUSAFE_RUNAWAY_ABS_ML_H;
    }
    if (sample->running && sample->measured_ml_h > limit) {
        state->runaway_trips++;
    } else {
        state->runaway_trips = 0;
    }

    if (sample->running && sample->measured_ml_h > 1.0) {
        double rel = (sample->primary_ml_h - sample->measured_ml_h);
        if (rel < 0.0) {
            rel = -rel;
        }
        rel /= sample->measured_ml_h;
        if (rel > INFUSAFE_STUCK_REL) {
            disagree = 1;
        }
    }
    if (disagree) {
        state->stuck_trips++;
    } else {
        state->stuck_trips = 0;
    }
}

static void fill(sup_verdict_t *verdict, const sup_state_t *state, int fault, const char *reason)
{
    verdict->fault = fault;
    verdict->safe_stop = fault != SUP_OK;
    verdict->expected_volume_ml = state->expected_volume_ml;
    verdict->expected_rate_ml_h = state->authorized_ml_h;
    verdict->reported_volume_ml = state->last_volume_ml;
    snprintf(verdict->reason, sizeof(verdict->reason), "%s", reason);
    switch (fault) {
    case SUP_PROCESS_DEATH:
        verdict->alarm_code = ALARM_PROCESS_DEATH;
        break;
    case SUP_HUNG_LOOP:
        verdict->alarm_code = ALARM_HUNG_LOOP;
        break;
    case SUP_CPU_STARVATION:
        verdict->alarm_code = ALARM_CPU_STARVATION;
        break;
    case SUP_DEADLINE_MISS:
        verdict->alarm_code = ALARM_DEADLINE_MISS;
        break;
    case SUP_AIR_IN_LINE:
        verdict->alarm_code = ALARM_AIR_IN_LINE;
        break;
    case SUP_OCCLUSION:
        verdict->alarm_code = ALARM_OCCLUSION;
        break;
    case SUP_RUNAWAY_RATE:
        verdict->alarm_code = ALARM_RUNAWAY_RATE;
        break;
    case SUP_STUCK_SENSOR:
        verdict->alarm_code = ALARM_STUCK_SENSOR;
        break;
    default:
        verdict->alarm_code = ALARM_NONE;
        verdict->safe_stop = 0;
        break;
    }
    if (fault == SUP_OK) {
        verdict->alarm_prio = ALARM_PRIO_NONE;
    } else {
        verdict->alarm_prio = ALARM_PRIO_HIGH;
    }
}

void supervisor_decide(const sup_state_t *state, uint64_t now_ns, sup_verdict_t *verdict)
{
    int hb_late;
    int live_fresh;
    char buf[512];

    if (verdict == NULL) {
        return;
    }
    memset(verdict, 0, sizeof(*verdict));
    if (state == NULL) {
        return;
    }
    verdict->expected_volume_ml = state->expected_volume_ml;
    verdict->expected_rate_ml_h = state->authorized_ml_h;
    verdict->reported_volume_ml = state->last_volume_ml;

    if (state->seen_peer && !state->peer_connected) {
        fill(verdict, state, SUP_PROCESS_DEATH,
             "control process disconnected (death pulse / channel disconnect)");
        return;
    }

    hb_late = state->seen_peer && state->last_hb_ns != 0 && now_ns > state->last_hb_ns &&
              (now_ns - state->last_hb_ns) > env_ns("INFUSAFE_HB_DEADLINE_MS",
                                                    (uint64_t)INFUSAFE_HB_DEADLINE_NS);
    if (hb_late) {
        live_fresh = state->last_live_ns != 0 && now_ns >= state->last_live_ns &&
                     (now_ns - state->last_live_ns) <=
                         env_ns("INFUSAFE_LIVE_FRESH_MS", (uint64_t)INFUSAFE_LIVE_FRESH_NS);
        if (live_fresh) {
            fill(verdict, state, SUP_HUNG_LOOP,
                 "control-loop heartbeats stopped; I/O priority band is still alive");
        } else if (state->last_self_gap_ns > 0 &&
                   state->last_self_gap_ns <=
                       env_ns("INFUSAFE_SELF_OK_MS", (uint64_t)INFUSAFE_SELF_OK_NS)) {
            fill(verdict, state, SUP_CPU_STARVATION,
                 "control and I/O bands are silent; supervisor priority band is still on time");
        } else {
            fill(verdict, state, SUP_DEADLINE_MISS,
                 "control-loop heartbeat deadline missed");
        }
        return;
    }

    if (state->air) {
        fill(verdict, state, SUP_AIR_IN_LINE, "air-in-line detected");
        return;
    }
    if (state->occlusion) {
        snprintf(buf, sizeof(buf), "downstream occlusion, pressure %.4g mmHg",
                 state->last_pressure_mmhg);
        fill(verdict, state, SUP_OCCLUSION, buf);
        return;
    }
    if (state->runaway_trips >= INFUSAFE_RUNAWAY_TRIPS) {
        snprintf(buf, sizeof(buf),
                 "measured %.4g mL/h vs authorized %.4g mL/h for %d samples; "
                 "independently integrated volume %.4g mL",
                 state->last_measured_ml_h, state->authorized_ml_h, state->runaway_trips,
                 state->expected_volume_ml);
        fill(verdict, state, SUP_RUNAWAY_RATE, buf);
        return;
    }
    if (state->stuck_trips >= INFUSAFE_STUCK_TRIPS) {
        snprintf(buf, sizeof(buf),
                 "primary sensor %.4g mL/h disagrees with secondary %.4g mL/h "
                 "for %d samples",
                 state->last_primary_ml_h, state->last_measured_ml_h, state->stuck_trips);
        fill(verdict, state, SUP_STUCK_SENSOR, buf);
        return;
    }

    snprintf(buf, sizeof(buf),
             "within limits; expected volume %.4g mL from authorized %.4g mL/h",
             state->expected_volume_ml, state->authorized_ml_h);
    fill(verdict, state, SUP_OK, buf);
}

const char *supervisor_fault_str(int fault)
{
    switch (fault) {
    case SUP_OK: return "ok";
    case SUP_DEADLINE_MISS: return "deadline_miss";
    case SUP_HUNG_LOOP: return "hung_loop";
    case SUP_CPU_STARVATION: return "cpu_starvation";
    case SUP_PROCESS_DEATH: return "process_death";
    case SUP_RUNAWAY_RATE: return "runaway_rate";
    case SUP_STUCK_SENSOR: return "stuck_sensor";
    case SUP_AIR_IN_LINE: return "air_in_line";
    case SUP_OCCLUSION: return "occlusion";
    default: return "unknown";
    }
}
