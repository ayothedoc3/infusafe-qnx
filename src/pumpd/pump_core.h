/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 */
#ifndef PUMP_CORE_H
#define PUMP_CORE_H

#include "infusafe/protocol.h"

#include <stddef.h>

typedef int (*pump_dose_fn)(const dose_request_t *req, dose_result_t *res, void *ctx);

typedef struct pump_tick_info {
    uint32_t seq;
    int alarm_code;
    pump_status_t status;
} pump_tick_info_t;

typedef struct pump_core pump_core_t;

pump_core_t *pump_core_create(pump_dose_fn dose_fn, void *ctx);
void pump_core_destroy(pump_core_t *core);

int pump_core_program(pump_core_t *core, const dose_request_t *req, dose_result_t *res);
int pump_core_start(pump_core_t *core, char *err, size_t errlen);
int pump_core_operator_stop(pump_core_t *core);
int pump_core_safe_stop(pump_core_t *core);
int pump_core_reset(pump_core_t *core);
int pump_core_inject(pump_core_t *core, int fault, double arg);
void pump_core_status(pump_core_t *core, pump_status_t *status);

/* Blocks while a hang or low-band stall fault is latched, then steps 10 ms. */
int pump_core_tick(pump_core_t *core, pump_tick_info_t *info);

/* Blocks while a low-band stall is latched. Hang does not block liveness:
 * that is how a stuck control thread is distinguished from starvation. */
void pump_core_wait_liveness(pump_core_t *core);

#endif
