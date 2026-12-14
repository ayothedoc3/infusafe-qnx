/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * IEC 60601-1-8 alarm priority model used by this simulation:
 *   HIGH   > MEDIUM > LOW
 *   latched alarms stay displayed after the condition clears, until reset
 *   acknowledge pauses the auditory signal only
 *   a newly active alarm at equal or higher priority restarts the signal
 * Auditory patterns are named, not synthesized (no audio assets).
 */
#ifndef INFUSAFE_ALARM_H
#define INFUSAFE_ALARM_H

#include "infusafe/protocol.h"

enum {
    ALARM_PRIO_NONE = 0,
    ALARM_PRIO_LOW = 1,
    ALARM_PRIO_MEDIUM = 2,
    ALARM_PRIO_HIGH = 3
};

enum {
    ALARM_NONE = 0,
    ALARM_AIR_IN_LINE = 1,
    ALARM_OCCLUSION = 2,
    ALARM_RUNAWAY_RATE = 3,
    ALARM_DEADLINE_MISS = 4,
    ALARM_PROCESS_DEATH = 5,
    ALARM_STUCK_SENSOR = 6,
    ALARM_CPU_STARVATION = 7,
    ALARM_HUNG_LOOP = 8,
    ALARM_DOSE_REJECTED = 9,
    ALARM_INFUSION_COMPLETE = 10,
    ALARM_ATTENTION = 11
};

#define ALARM_RACK_CAP 16

typedef struct alarm_slot {
    int code;
    int prio;
    int latched_type;
    int condition;
    int active;
    uint32_t latency_us;
    char text[INFUSAFE_TEXT_LEN];
} alarm_slot_t;

typedef struct alarm_rack {
    alarm_slot_t slots[ALARM_RACK_CAP];
    int n;
    int audio_paused;
} alarm_rack_t;

typedef struct alarm_def {
    int code;
    int prio;
    int latched;
    const char *name;
    const char *iec_pattern;
} alarm_def_t;

const alarm_def_t *alarm_def(int code);
const char *alarm_prio_str(int prio);
const char *alarm_code_str(int code);

void alarm_rack_init(alarm_rack_t *rack);
/* Returns 0 on success, -1 if the rack is full or the code is unknown. */
int alarm_raise(alarm_rack_t *rack, int code, uint32_t latency_us, const char *text);
int alarm_clear_condition(alarm_rack_t *rack, int code);
void alarm_acknowledge(alarm_rack_t *rack);
void alarm_reset(alarm_rack_t *rack);
int alarm_highest(const alarm_rack_t *rack);
int alarm_audio_on(const alarm_rack_t *rack);
void alarm_snapshot(const alarm_rack_t *rack, alarm_snapshot_t *out);

#endif /* INFUSAFE_ALARM_H */
