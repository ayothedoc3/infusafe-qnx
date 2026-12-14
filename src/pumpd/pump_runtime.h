/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 */
#ifndef PUMP_RUNTIME_H
#define PUMP_RUNTIME_H

#include "infusafe/protocol.h"

#include <stddef.h>

int pump_runtime_init(void);
void pump_runtime_on_tick(void);
void pump_runtime_on_liveness(void);

int pump_runtime_program(const dose_request_t *req, dose_result_t *res);
int pump_runtime_start(char *err, size_t errlen);
int pump_runtime_stop(void);
int pump_runtime_fault(int fault, double arg);
int pump_runtime_reset(void);
void pump_runtime_status(pump_status_t *status);

/* Linux message server (name infusafe_pump). Returns when shut down. */
int pump_runtime_serve_pump(void);
/* Priority-28 stop line (name infusafe_interlock). Returns when shut down. */
int pump_runtime_serve_interlock(void);

#endif
