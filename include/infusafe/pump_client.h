/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 */
#ifndef INFUSAFE_PUMP_CLIENT_H
#define INFUSAFE_PUMP_CLIENT_H

#include "infusafe/protocol.h"

#include <stddef.h>

int pump_client_program(const dose_request_t *req, dose_result_t *res);
int pump_client_start(char *err, size_t errlen);
int pump_client_stop(void);
int pump_client_status(pump_status_t *status);
int pump_client_fault(int fault, double arg);
int pump_client_reset(void);
void pump_client_drop(void);

#endif
