/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Shared pump state is covered by a priority-inheriting mutex. The
 * control thread (priority 20), the I/O path (22) and the interlock
 * thread (28) all take it. The dose-check callback is invoked WITHOUT
 * the mutex: it MsgSends to dersd and must not invert that wait.
 */
#include "pump_core.h"

#include "infusafe/alarm.h"
#include "infusafe/dose.h"
#include "infusafe/limits.h"
#include "infusafe/plant.h"
#include "infusafe/prio.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct pump_core {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    plant_t plant;
    pump_dose_fn dose_fn;
    void *dose_ctx;
    int program_ok;
    int hang;
    int stall;
    uint32_t seq;
    uint32_t stopped_by;
    uint32_t fault;
    int last_dose_status;
    double clinical_rate;
    double concentration;
    double vtbi_ml;
    char drug_id[INFUSAFE_ID_LEN];
    char dose_reason[INFUSAFE_TEXT_LEN];
};

static void copy_str(char *dst, size_t n, const char *src)
{
    size_t i = 0;
    if (n == 0) {
        return;
    }
    if (src != NULL) {
        while (src[i] != '\0' && i + 1 < n) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static void fill_status_locked(pump_core_t *core, pump_status_t *status)
{
    memset(status, 0, sizeof(*status));
    status->seq = core->seq;
    status->running = (uint32_t)core->plant.running;
    status->enable = (uint32_t)core->plant.enable;
    status->air = (uint32_t)core->plant.air;
    status->occlusion = (uint32_t)core->plant.occlusion;
    status->sensor_stuck = (uint32_t)core->plant.sensor_stuck;
    status->runaway = (uint32_t)core->plant.runaway;
    status->stopped_by = core->stopped_by;
    status->fault = core->fault;
    status->last_dose_status = core->last_dose_status;
    status->commanded_ml_h = core->plant.commanded_ml_h;
    status->actual_ml_h = core->plant.actual_ml_h;
    status->primary_ml_h = core->plant.primary_ml_h;
    status->volume_ml = core->plant.volume_ml;
    status->vtbi_ml = core->vtbi_ml;
    status->pressure_mmhg = core->plant.pressure_mmhg;
    status->clinical_rate = core->clinical_rate;
    status->concentration = core->concentration;
    memcpy(status->drug_id, core->drug_id, sizeof(status->drug_id));
    memcpy(status->dose_reason, core->dose_reason, sizeof(status->dose_reason));
}

pump_core_t *pump_core_create(pump_dose_fn dose_fn, void *ctx)
{
    pump_core_t *core = (pump_core_t *)calloc(1, sizeof(*core));
    if (core == NULL) {
        return NULL;
    }
    if (infusafe_mutex_init(&core->mu) != 0) {
        free(core);
        return NULL;
    }
    if (pthread_cond_init(&core->cv, NULL) != 0) {
        pthread_mutex_destroy(&core->mu);
        free(core);
        return NULL;
    }
    plant_init(&core->plant);
    core->dose_fn = dose_fn;
    core->dose_ctx = ctx;
    core->last_dose_status = -1;
    return core;
}

void pump_core_destroy(pump_core_t *core)
{
    if (core == NULL) {
        return;
    }
    pthread_cond_destroy(&core->cv);
    pthread_mutex_destroy(&core->mu);
    free(core);
}

int pump_core_program(pump_core_t *core, const dose_request_t *req, dose_result_t *res)
{
    dose_result_t local;
    if (core == NULL || req == NULL || res == NULL || core->dose_fn == NULL) {
        return -1;
    }
    memset(&local, 0, sizeof(local));
    if (core->dose_fn(req, &local, core->dose_ctx) != 0) {
        local.status = DOSE_BAD_INPUT;
        copy_str(local.reason, sizeof(local.reason), "dose check failed");
    }
    pthread_mutex_lock(&core->mu);
    core->last_dose_status = local.status;
    copy_str(core->dose_reason, sizeof(core->dose_reason), local.reason);
    if (local.status == DOSE_OK) {
        core->program_ok = 1;
        core->plant.commanded_ml_h = local.commanded_ml_h;
        core->clinical_rate = req->rate;
        core->concentration = req->concentration;
        core->vtbi_ml = req->vtbi_ml;
        copy_str(core->drug_id, sizeof(core->drug_id), req->drug_id);
    } else if (!core->plant.running) {
        core->program_ok = 0;
        core->plant.commanded_ml_h = 0.0;
    }
    pthread_mutex_unlock(&core->mu);
    *res = local;
    return 0;
}

int pump_core_start(pump_core_t *core, char *err, size_t errlen)
{
    int rc = 0;
    if (core == NULL) {
        return -1;
    }
    pthread_mutex_lock(&core->mu);
    if (!core->plant.enable) {
        copy_str(err, errlen, "latched safe-stop; reset required");
        rc = -1;
    } else if (!core->program_ok) {
        copy_str(err, errlen, "no accepted program");
        rc = -1;
    } else {
        core->plant.running = 1;
        core->plant.enable = 1;
        core->stopped_by = STOP_NONE;
        if (err != NULL && errlen > 0) {
            err[0] = '\0';
        }
    }
    pthread_mutex_unlock(&core->mu);
    return rc;
}

int pump_core_operator_stop(pump_core_t *core)
{
    if (core == NULL) {
        return -1;
    }
    pthread_mutex_lock(&core->mu);
    core->plant.running = 0;
    core->plant.actual_ml_h = 0.0;
    core->stopped_by |= STOP_OPERATOR;
    pthread_mutex_unlock(&core->mu);
    return 0;
}

int pump_core_safe_stop(pump_core_t *core)
{
    if (core == NULL) {
        return -1;
    }
    pthread_mutex_lock(&core->mu);
    /* Independent stop line. The control loop cannot set enable back
     * to 1; only reset can. Runaway flow honours this bit in plant_step. */
    core->plant.enable = 0;
    core->plant.running = 0;
    core->plant.actual_ml_h = 0.0;
    core->plant.primary_ml_h = 0.0;
    core->plant.secondary_ml_h = 0.0;
    core->stopped_by |= STOP_SUPERVISOR;
    pthread_mutex_unlock(&core->mu);
    return 0;
}

int pump_core_reset(pump_core_t *core)
{
    if (core == NULL) {
        return -1;
    }
    pthread_mutex_lock(&core->mu);
    core->hang = 0;
    core->stall = 0;
    core->fault = FAULT_NONE;
    core->program_ok = 0;
    core->seq = 0;
    core->stopped_by = STOP_NONE;
    core->last_dose_status = -1;
    core->clinical_rate = 0;
    core->concentration = 0;
    core->vtbi_ml = 0;
    core->drug_id[0] = '\0';
    core->dose_reason[0] = '\0';
    plant_init(&core->plant);
    pthread_cond_broadcast(&core->cv);
    pthread_mutex_unlock(&core->mu);
    return 0;
}

int pump_core_inject(pump_core_t *core, int fault, double arg)
{
    if (core == NULL) {
        return -1;
    }
    pthread_mutex_lock(&core->mu);
    core->fault = (uint32_t)fault;
    switch (fault) {
    case FAULT_NONE:
        core->hang = 0;
        core->stall = 0;
        plant_set_stuck(&core->plant, 0);
        plant_set_runaway(&core->plant, 0, 0);
        plant_set_occlusion(&core->plant, 0);
        plant_set_air(&core->plant, 0);
        break;
    case FAULT_STUCK_SENSOR:
        plant_set_stuck(&core->plant, 1);
        break;
    case FAULT_RUNAWAY:
        plant_set_runaway(&core->plant, 1, arg > 0.0 ? arg : 400.0);
        break;
    case FAULT_HANG:
        core->hang = 1;
        break;
    case FAULT_OCCLUSION:
        plant_set_occlusion(&core->plant, 1);
        break;
    case FAULT_AIR:
        plant_set_air(&core->plant, 1);
        break;
    case FAULT_STALL_LOW_BANDS:
        core->stall = 1;
        break;
    default:
        pthread_mutex_unlock(&core->mu);
        return -1;
    }
    pthread_cond_broadcast(&core->cv);
    pthread_mutex_unlock(&core->mu);
    return 0;
}

void pump_core_status(pump_core_t *core, pump_status_t *status)
{
    if (core == NULL || status == NULL) {
        return;
    }
    pthread_mutex_lock(&core->mu);
    fill_status_locked(core, status);
    pthread_mutex_unlock(&core->mu);
}

static void local_safety_locked(pump_core_t *core, pump_tick_info_t *info)
{
    info->alarm_code = 0;
    if (core->plant.air && core->plant.running) {
        core->plant.running = 0;
        core->plant.actual_ml_h = 0.0;
        core->stopped_by |= STOP_LOCAL;
        info->alarm_code = ALARM_AIR_IN_LINE;
    } else if (core->plant.pressure_mmhg >= INFUSAFE_PRESSURE_TRIP_MMHG && core->plant.running) {
        core->plant.running = 0;
        core->plant.actual_ml_h = 0.0;
        core->stopped_by |= STOP_LOCAL;
        info->alarm_code = ALARM_OCCLUSION;
    } else if (core->plant.running && core->vtbi_ml > 0.0 &&
               core->plant.volume_ml >= core->vtbi_ml) {
        core->plant.running = 0;
        core->plant.actual_ml_h = 0.0;
        core->stopped_by |= STOP_LOCAL;
        info->alarm_code = ALARM_INFUSION_COMPLETE;
    }
}

int pump_core_tick(pump_core_t *core, pump_tick_info_t *info)
{
    if (core == NULL || info == NULL) {
        return -1;
    }
    memset(info, 0, sizeof(*info));
    pthread_mutex_lock(&core->mu);
    while (core->hang || core->stall) {
        pthread_cond_wait(&core->cv, &core->mu);
    }
    plant_step(&core->plant, (double)INFUSAFE_TICK_NS / 1e9);
    core->seq++;
    local_safety_locked(core, info);
    info->seq = core->seq;
    fill_status_locked(core, &info->status);
    pthread_mutex_unlock(&core->mu);
    return 0;
}

void pump_core_wait_liveness(pump_core_t *core)
{
    if (core == NULL) {
        return;
    }
    pthread_mutex_lock(&core->mu);
    while (core->stall) {
        pthread_cond_wait(&core->cv, &core->mu);
    }
    pthread_mutex_unlock(&core->mu);
}
