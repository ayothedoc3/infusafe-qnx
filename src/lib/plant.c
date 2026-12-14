/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#include "infusafe/plant.h"

#include <string.h>

void plant_init(plant_t *plant)
{
    if (plant == NULL) {
        return;
    }
    memset(plant, 0, sizeof(*plant));
    plant->enable = 1;
    plant->pressure_mmhg = 8.0;
}

void plant_set_air(plant_t *plant, int on)
{
    if (plant != NULL) {
        plant->air = on ? 1 : 0;
    }
}

void plant_set_occlusion(plant_t *plant, int on)
{
    if (plant != NULL) {
        plant->occlusion = on ? 1 : 0;
    }
}

void plant_set_stuck(plant_t *plant, int on)
{
    if (plant != NULL) {
        plant->sensor_stuck = on ? 1 : 0;
    }
}

void plant_set_runaway(plant_t *plant, int on, double ml_h)
{
    if (plant == NULL) {
        return;
    }
    plant->runaway = on ? 1 : 0;
    plant->runaway_ml_h = (on && ml_h > 0.0) ? ml_h : 0.0;
}

void plant_step(plant_t *plant, double dt_s)
{
    double target;
    if (plant == NULL || !(dt_s > 0.0)) {
        return;
    }
    if (!plant->enable || !plant->running || plant->air) {
        target = 0.0;
    } else if (plant->occlusion) {
        target = 0.0;
        plant->pressure_mmhg += 20000.0 * dt_s;
        if (plant->pressure_mmhg > 800.0) {
            plant->pressure_mmhg = 800.0;
        }
    } else if (plant->runaway) {
        target = plant->runaway_ml_h;
        if (plant->pressure_mmhg > 8.0) {
            plant->pressure_mmhg -= 50.0 * dt_s;
            if (plant->pressure_mmhg < 8.0) {
                plant->pressure_mmhg = 8.0;
            }
        }
    } else {
        target = plant->commanded_ml_h;
        if (plant->pressure_mmhg > 8.0) {
            plant->pressure_mmhg -= 50.0 * dt_s;
            if (plant->pressure_mmhg < 8.0) {
                plant->pressure_mmhg = 8.0;
            }
        }
    }
    if (!plant->occlusion && plant->air) {
        /* Air-in-line: flow is already zero. Pressure is not diagnostic. */
    }
    plant->actual_ml_h = target;
    if (plant->actual_ml_h < 0.0) {
        plant->actual_ml_h = 0.0;
    }
    plant->volume_ml += plant->actual_ml_h * dt_s / 3600.0;
    plant->secondary_ml_h = plant->actual_ml_h;
    /* Stuck-at-zero primary. The control process is modelled as trusting
     * this sensor; the supervisor compares it with the secondary. */
    plant->primary_ml_h = plant->sensor_stuck ? 0.0 : plant->actual_ml_h;
}
