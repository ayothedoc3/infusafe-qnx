/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#include "infusafe/alarm.h"

#include <string.h>

static const alarm_def_t DEFS[] = {
    { ALARM_AIR_IN_LINE, ALARM_PRIO_HIGH, 1, "air_in_line",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_OCCLUSION, ALARM_PRIO_HIGH, 1, "occlusion",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_RUNAWAY_RATE, ALARM_PRIO_HIGH, 1, "runaway_rate",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_DEADLINE_MISS, ALARM_PRIO_HIGH, 1, "deadline_miss",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_PROCESS_DEATH, ALARM_PRIO_HIGH, 1, "process_death",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_STUCK_SENSOR, ALARM_PRIO_HIGH, 1, "stuck_sensor",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_CPU_STARVATION, ALARM_PRIO_HIGH, 1, "cpu_starvation",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_HUNG_LOOP, ALARM_PRIO_HIGH, 1, "hung_control_loop",
      "IEC 60601-1-8 high: 10-pulse auditory burst, repeating, latched" },
    { ALARM_DOSE_REJECTED, ALARM_PRIO_LOW, 0, "dose_rejected",
      "IEC 60601-1-8 low: single tone, non-latched programming rejection" },
    { ALARM_INFUSION_COMPLETE, ALARM_PRIO_LOW, 0, "infusion_complete",
      "IEC 60601-1-8 low: single tone, non-latched" },
    { ALARM_ATTENTION, ALARM_PRIO_MEDIUM, 1, "attention",
      "IEC 60601-1-8 medium: 3-pulse auditory burst, latched" }
};

const alarm_def_t *alarm_def(int code)
{
    size_t i;
    for (i = 0; i < sizeof(DEFS) / sizeof(DEFS[0]); i++) {
        if (DEFS[i].code == code) {
            return &DEFS[i];
        }
    }
    return NULL;
}

const char *alarm_prio_str(int prio)
{
    switch (prio) {
    case ALARM_PRIO_HIGH: return "HIGH";
    case ALARM_PRIO_MEDIUM: return "MEDIUM";
    case ALARM_PRIO_LOW: return "LOW";
    default: return "NONE";
    }
}

const char *alarm_code_str(int code)
{
    const alarm_def_t *def = alarm_def(code);
    return def != NULL ? def->name : "none";
}

void alarm_rack_init(alarm_rack_t *rack)
{
    if (rack != NULL) {
        memset(rack, 0, sizeof(*rack));
    }
}

static void copy_text(char *dst, size_t dstlen, const char *src)
{
    size_t i = 0;
    if (dstlen == 0) {
        return;
    }
    if (src != NULL) {
        while (i + 1 < dstlen && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

int alarm_highest(const alarm_rack_t *rack)
{
    int i;
    int best = ALARM_PRIO_NONE;
    if (rack == NULL) {
        return ALARM_PRIO_NONE;
    }
    for (i = 0; i < rack->n; i++) {
        if (rack->slots[i].active && rack->slots[i].prio > best) {
            best = rack->slots[i].prio;
        }
    }
    return best;
}

int alarm_audio_on(const alarm_rack_t *rack)
{
    if (rack == NULL) {
        return 0;
    }
    return alarm_highest(rack) > ALARM_PRIO_NONE && !rack->audio_paused;
}

int alarm_raise(alarm_rack_t *rack, int code, uint32_t latency_us, const char *text)
{
    const alarm_def_t *def;
    alarm_slot_t *slot = NULL;
    int was_active = 0;
    int prev_high;
    int i;

    if (rack == NULL) {
        return -1;
    }
    def = alarm_def(code);
    if (def == NULL) {
        return -1;
    }
    for (i = 0; i < rack->n; i++) {
        if (rack->slots[i].code == code) {
            slot = &rack->slots[i];
            break;
        }
    }
    prev_high = alarm_highest(rack);
    if (slot == NULL) {
        if (rack->n >= ALARM_RACK_CAP) {
            return -1;
        }
        slot = &rack->slots[rack->n++];
        memset(slot, 0, sizeof(*slot));
        slot->code = code;
    } else {
        was_active = slot->active;
    }
    slot->prio = def->prio;
    slot->latched_type = def->latched;
    slot->condition = 1;
    slot->active = 1;
    slot->latency_us = latency_us;
    if (text != NULL && text[0] != '\0') {
        copy_text(slot->text, sizeof(slot->text), text);
    } else {
        copy_text(slot->text, sizeof(slot->text), def->name);
    }
    /* A newly displayed alarm at this priority or above restarts sound.
     * Re-raising an alarm that is already active does not. */
    if (!was_active && def->prio >= prev_high) {
        rack->audio_paused = 0;
    }
    return 0;
}

int alarm_clear_condition(alarm_rack_t *rack, int code)
{
    int i;
    if (rack == NULL) {
        return -1;
    }
    for (i = 0; i < rack->n; i++) {
        if (rack->slots[i].code == code) {
            rack->slots[i].condition = 0;
            if (!rack->slots[i].latched_type) {
                rack->slots[i].active = 0;
            }
            return 0;
        }
    }
    return -1;
}

void alarm_acknowledge(alarm_rack_t *rack)
{
    if (rack != NULL && alarm_highest(rack) > ALARM_PRIO_NONE) {
        rack->audio_paused = 1;
    }
}

void alarm_reset(alarm_rack_t *rack)
{
    int i;
    int w = 0;
    if (rack == NULL) {
        return;
    }
    for (i = 0; i < rack->n; i++) {
        if (rack->slots[i].condition) {
            rack->slots[w++] = rack->slots[i];
        }
    }
    for (i = w; i < rack->n; i++) {
        memset(&rack->slots[i], 0, sizeof(rack->slots[i]));
    }
    rack->n = w;
    if (alarm_highest(rack) == ALARM_PRIO_NONE) {
        rack->audio_paused = 0;
    }
}

void alarm_snapshot(const alarm_rack_t *rack, alarm_snapshot_t *out)
{
    int i;
    int n;
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->type = MSG_ALARM_GET;
    if (rack == NULL) {
        return;
    }
    out->highest = alarm_highest(rack);
    out->audio_paused = rack->audio_paused;
    out->audio_on = alarm_audio_on(rack);
    n = rack->n;
    if (n > INFUSAFE_ALARM_SLOTS) {
        n = INFUSAFE_ALARM_SLOTS;
    }
    out->count = 0;
    for (i = 0; i < rack->n && out->count < n; i++) {
        if (!rack->slots[i].active && !rack->slots[i].condition) {
            continue;
        }
        out->items[out->count].code = rack->slots[i].code;
        out->items[out->count].prio = rack->slots[i].prio;
        out->items[out->count].latched = rack->slots[i].latched_type;
        out->items[out->count].active = rack->slots[i].active;
        out->items[out->count].condition = rack->slots[i].condition;
        out->items[out->count].latency_us = rack->slots[i].latency_us;
        memcpy(out->items[out->count].text, rack->slots[i].text, INFUSAFE_TEXT_LEN);
        out->count++;
    }
}
