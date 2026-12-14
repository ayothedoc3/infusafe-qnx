/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include "infusafe/limits.h"
#include "infusafe/plant.h"
#include "infusafe/supervisor.h"
#include "unit.h"

#include <string.h>

static sup_status_sample_t sample(uint64_t now, double measured, double primary,
                                  double volume, double pressure, int air, int running)
{
    sup_status_sample_t s;
    memset(&s, 0, sizeof(s));
    s.now_ns = now;
    s.seq = 1;
    s.measured_ml_h = measured;
    s.primary_ml_h = primary;
    s.volume_ml = volume;
    s.pressure_mmhg = pressure;
    s.air = air;
    s.running = running;
    return s;
}

static void healthy(sup_state_t *st, uint64_t now)
{
    supervisor_state_init(st);
    supervisor_set_program(st, 5.0);
    supervisor_note_heartbeat(st, now, 10);
    supervisor_note_liveness(st, now);
    supervisor_note_housekeeping(st, now - 10000000ull);
    supervisor_note_housekeeping(st, now);
}

int main(void)
{
    sup_state_t st;
    sup_verdict_t v;
    sup_status_sample_t s;
    plant_t plant;
    int i;
    uint64_t t;
    const uint64_t ms = 1000000ull;

    healthy(&st, 1000 * ms);
    s = sample(1000 * ms, 5.0, 5.0, 0.01, 8.0, 0, 1);
    supervisor_observe_status(&st, &s);
    supervisor_decide(&st, 1000 * ms, &v);
    CHECK("healthy_no_fault", v.fault == SUP_OK && v.safe_stop == 0);

    /* 3600 mL/h for exactly 1 second integrates to 1 mL. */
    supervisor_state_init(&st);
    supervisor_set_program(&st, 3600.0);
    s = sample(0, 3600.0, 3600.0, 0.0, 8.0, 0, 1);
    supervisor_observe_status(&st, &s);
    s = sample(1000000000ull, 3600.0, 3600.0, 1.0, 8.0, 0, 1);
    supervisor_observe_status(&st, &s);
    CHECK("independent_volume_1ml", st.expected_volume_ml > 0.999 && st.expected_volume_ml < 1.001);

    /* An hour stopped must not look like an hour of delivery. */
    supervisor_state_init(&st);
    supervisor_set_program(&st, 3600.0);
    s = sample(0, 0.0, 0.0, 0.0, 8.0, 0, 0);
    supervisor_observe_status(&st, &s);
    s = sample(3600ull * 1000000000ull, 0.0, 0.0, 0.0, 8.0, 0, 0);
    supervisor_observe_status(&st, &s);
    CHECK("idle_hour_adds_no_volume", st.expected_volume_ml == 0.0);
    s = sample(3600ull * 1000000000ull + 1000000000ull, 3600.0, 3600.0, 0.0, 8.0, 0, 1);
    supervisor_observe_status(&st, &s);
    CHECK("delivery_after_idle_adds_1ml",
          st.expected_volume_ml > 0.999 && st.expected_volume_ml < 1.001);

    healthy(&st, 1000 * ms);
    supervisor_decide(&st, 1000 * ms + 80 * ms, &v);
    CHECK("hung_when_liveness_fresh", v.fault == SUP_HUNG_LOOP && v.alarm_code == ALARM_HUNG_LOOP);

    healthy(&st, 1000 * ms);
    st.last_live_ns = 1000 * ms - 200 * ms;
    st.last_self_gap_ns = 10 * ms;
    supervisor_decide(&st, 1000 * ms + 80 * ms, &v);
    CHECK("starvation_when_supervisor_on_time",
          v.fault == SUP_CPU_STARVATION && v.safe_stop == 1 && v.alarm_prio == ALARM_PRIO_HIGH);

    healthy(&st, 1000 * ms);
    st.last_live_ns = 1000 * ms - 200 * ms;
    st.last_self_gap_ns = 100 * ms;
    supervisor_decide(&st, 1000 * ms + 80 * ms, &v);
    CHECK("deadline_when_supervisor_also_late", v.fault == SUP_DEADLINE_MISS);

    healthy(&st, 1000 * ms);
    supervisor_note_disconnect(&st);
    supervisor_decide(&st, 1010 * ms, &v);
    CHECK("process_death", v.fault == SUP_PROCESS_DEATH && v.alarm_code == ALARM_PROCESS_DEATH);

    supervisor_state_init(&st);
    supervisor_decide(&st, 5000 * ms, &v);
    CHECK("startup_silence_is_not_death", v.fault == SUP_OK);

    supervisor_state_init(&st);
    supervisor_set_program(&st, 5.0);
    supervisor_note_heartbeat(&st, 0, 1);
    supervisor_note_liveness(&st, 0);
    t = 0;
    for (i = 0; i < 2; i++) {
        t += 10 * ms;
        s = sample(t, 12.0, 12.0, 0, 8, 0, 1);
        supervisor_observe_status(&st, &s);
        supervisor_note_heartbeat(&st, t, (uint32_t)(i + 2));
    }
    supervisor_decide(&st, t, &v);
    CHECK("runaway_needs_three_samples", v.fault == SUP_OK);
    t += 10 * ms;
    s = sample(t, 12.0, 12.0, 0, 8, 0, 1);
    supervisor_observe_status(&st, &s);
    supervisor_note_heartbeat(&st, t, 4);
    supervisor_decide(&st, t, &v);
    CHECK("runaway_on_third_sample", v.fault == SUP_RUNAWAY_RATE && v.safe_stop == 1);
    CHECK("runaway_reason_mentions_volume", strstr(v.reason, "volume") != NULL);

    /* 6 mL/h against 5 mL/h authorized is inside the 5 mL/h absolute margin. */
    supervisor_state_init(&st);
    supervisor_set_program(&st, 5.0);
    for (i = 0; i < 5; i++) {
        s = sample((uint64_t)(i + 1) * 10 * ms, 6.0, 6.0, 0, 8, 0, 1);
        supervisor_observe_status(&st, &s);
    }
    supervisor_note_heartbeat(&st, 50 * ms, 5);
    supervisor_note_liveness(&st, 50 * ms);
    supervisor_decide(&st, 50 * ms, &v);
    CHECK("small_rate_error_not_runaway", v.fault == SUP_OK && st.runaway_trips == 0);

    supervisor_state_init(&st);
    supervisor_set_program(&st, 50.0);
    supervisor_note_heartbeat(&st, 0, 1);
    supervisor_note_liveness(&st, 0);
    for (i = 0; i < INFUSAFE_STUCK_TRIPS; i++) {
        t = (uint64_t)(i + 1) * 10 * ms;
        s = sample(t, 50.0, 0.0, 0.1, 8, 0, 1);
        supervisor_observe_status(&st, &s);
        supervisor_note_heartbeat(&st, t, (uint32_t)(i + 2));
        supervisor_note_liveness(&st, t);
    }
    supervisor_decide(&st, t, &v);
    CHECK("stuck_sensor", v.fault == SUP_STUCK_SENSOR && v.alarm_code == ALARM_STUCK_SENSOR);

    healthy(&st, 1000 * ms);
    s = sample(1000 * ms, 0.0, 0.0, 0.2, 8, 1, 1);
    supervisor_observe_status(&st, &s);
    supervisor_decide(&st, 1000 * ms, &v);
    CHECK("air_in_line", v.fault == SUP_AIR_IN_LINE && v.alarm_prio == ALARM_PRIO_HIGH);

    healthy(&st, 1000 * ms);
    s = sample(1000 * ms, 0.0, 0.0, 0.2, 450.0, 0, 1);
    supervisor_observe_status(&st, &s);
    supervisor_decide(&st, 1000 * ms, &v);
    CHECK("occlusion", v.fault == SUP_OCCLUSION);

    /* Plant model: enable line kills a runaway; stuck primary reads zero. */
    plant_init(&plant);
    plant.running = 1;
    plant.commanded_ml_h = 5.0;
    plant_set_runaway(&plant, 1, 400.0);
    plant_step(&plant, 0.01);
    CHECK("plant_runaway_flow", plant.actual_ml_h == 400.0 && plant.secondary_ml_h == 400.0);
    plant.enable = 0;
    plant_step(&plant, 0.01);
    CHECK("plant_enable_cuts_runaway", plant.actual_ml_h == 0.0);

    plant_init(&plant);
    plant.running = 1;
    plant.commanded_ml_h = 3600.0;
    for (i = 0; i < 100; i++) {
        plant_step(&plant, 0.01);
    }
    CHECK("plant_integrates_1ml", plant.volume_ml > 0.999 && plant.volume_ml < 1.001);

    plant_init(&plant);
    plant.running = 1;
    plant.commanded_ml_h = 100.0;
    plant_set_occlusion(&plant, 1);
    plant_step(&plant, 0.02);
    CHECK("plant_occlusion_stops_flow", plant.actual_ml_h == 0.0 && plant.pressure_mmhg >= 300.0);

    plant_init(&plant);
    plant.running = 1;
    plant.commanded_ml_h = 25.0;
    plant_set_air(&plant, 1);
    plant_step(&plant, 0.01);
    CHECK("plant_air_stops_flow", plant.actual_ml_h == 0.0 && plant.air == 1);

    plant_init(&plant);
    plant.running = 1;
    plant.commanded_ml_h = 25.0;
    plant_set_stuck(&plant, 1);
    plant_step(&plant, 0.01);
    CHECK("plant_stuck_primary_zero", plant.primary_ml_h == 0.0 && plant.secondary_ml_h == 25.0);

    CHECK("fault_name_death", strcmp(supervisor_fault_str(SUP_PROCESS_DEATH), "process_death") == 0);
    return unit_finish();
}
