/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include "infusafe/alarm.h"
#include "unit.h"

#include <string.h>

static int slot_active(const alarm_rack_t *rack, int code)
{
    int i;
    for (i = 0; i < rack->n; i++) {
        if (rack->slots[i].code == code) {
            return rack->slots[i].active;
        }
    }
    return 0;
}

int main(void)
{
    alarm_rack_t rack;
    alarm_snapshot_t snap;

    alarm_rack_init(&rack);
    CHECK("empty_highest_none", alarm_highest(&rack) == ALARM_PRIO_NONE);
    CHECK("empty_audio_off", alarm_audio_on(&rack) == 0);

    CHECK("raise_low", alarm_raise(&rack, ALARM_DOSE_REJECTED, 0, "programming rejected") == 0);
    CHECK("low_is_highest", alarm_highest(&rack) == ALARM_PRIO_LOW);
    CHECK("low_audio_on", alarm_audio_on(&rack) == 1);
    CHECK("low_pattern_named", alarm_def(ALARM_DOSE_REJECTED)->iec_pattern[0] != '\0');

    alarm_acknowledge(&rack);
    CHECK("ack_pauses_audio", alarm_audio_on(&rack) == 0);
    CHECK("ack_keeps_visual", slot_active(&rack, ALARM_DOSE_REJECTED) == 1);

    CHECK("raise_medium", alarm_raise(&rack, ALARM_ATTENTION, 0, "check line") == 0);
    CHECK("medium_preempts_low", alarm_highest(&rack) == ALARM_PRIO_MEDIUM);
    CHECK("new_medium_restarts_audio", alarm_audio_on(&rack) == 1);

    alarm_acknowledge(&rack);
    CHECK("raise_high", alarm_raise(&rack, ALARM_AIR_IN_LINE, 1200, "air") == 0);
    CHECK("high_preempts_medium", alarm_highest(&rack) == ALARM_PRIO_HIGH);
    CHECK("new_high_restarts_audio", alarm_audio_on(&rack) == 1);
    CHECK("high_is_latched_type", alarm_def(ALARM_AIR_IN_LINE)->latched == 1);

    alarm_acknowledge(&rack);
    CHECK("ack_high_audio_off", alarm_audio_on(&rack) == 0);
    alarm_clear_condition(&rack, ALARM_AIR_IN_LINE);
    CHECK("latched_high_stays_after_clear", slot_active(&rack, ALARM_AIR_IN_LINE) == 1);
    CHECK("latched_high_still_highest", alarm_highest(&rack) == ALARM_PRIO_HIGH);

    alarm_clear_condition(&rack, ALARM_DOSE_REJECTED);
    CHECK("nonlatched_low_clears", slot_active(&rack, ALARM_DOSE_REJECTED) == 0);

    /* A lower-priority new alarm must not restart audio paused by HIGH. */
    alarm_acknowledge(&rack);
    CHECK("raise_second_medium", alarm_raise(&rack, ALARM_INFUSION_COMPLETE, 0, "done") == 0);
    CHECK("lower_alarm_does_not_unpause", alarm_audio_on(&rack) == 0);
    CHECK("high_still_wins", alarm_highest(&rack) == ALARM_PRIO_HIGH);

    alarm_reset(&rack);
    CHECK("reset_drops_cleared_latch", slot_active(&rack, ALARM_AIR_IN_LINE) == 0);
    /* ATTENTION is still in condition, so it remains. INFUSION_COMPLETE is
     * non-latched and was not cleared, so it also remains. */
    CHECK("reset_keeps_active_condition", slot_active(&rack, ALARM_ATTENTION) == 1);

    alarm_clear_condition(&rack, ALARM_ATTENTION);
    alarm_clear_condition(&rack, ALARM_INFUSION_COMPLETE);
    alarm_reset(&rack);
    CHECK("reset_empty", alarm_highest(&rack) == ALARM_PRIO_NONE);

    alarm_raise(&rack, ALARM_RUNAWAY_RATE, 42, "runaway");
    alarm_raise(&rack, ALARM_OCCLUSION, 7, "occlusion");
    alarm_snapshot(&rack, &snap);
    CHECK("snapshot_highest_high", snap.highest == ALARM_PRIO_HIGH);
    CHECK("snapshot_audio_on", snap.audio_on == 1);
    CHECK("snapshot_has_both", snap.count == 2);
    CHECK("unknown_code_rejected", alarm_raise(&rack, 999, 0, "nope") == -1);
    CHECK("runaway_code_name", strcmp(alarm_code_str(ALARM_RUNAWAY_RATE), "runaway_rate") == 0);

    return unit_finish();
}
