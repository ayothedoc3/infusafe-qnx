/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Discrete-time infusion plant. Actuator response is immediate once the
 * enable line is deasserted: the quantity under test is the software
 * deadline, not motor coast-down (which a real device would add).
 */
#ifndef INFUSAFE_PLANT_H
#define INFUSAFE_PLANT_H

typedef struct plant {
    double commanded_ml_h;
    double actual_ml_h;
    double primary_ml_h;
    double secondary_ml_h;
    double volume_ml;
    double pressure_mmhg;
    double runaway_ml_h;
    int enable;
    int running;
    int air;
    int occlusion;
    int sensor_stuck;
    int runaway;
} plant_t;

void plant_init(plant_t *plant);
void plant_step(plant_t *plant, double dt_s);
void plant_set_air(plant_t *plant, int on);
void plant_set_occlusion(plant_t *plant, int on);
void plant_set_stuck(plant_t *plant, int on);
void plant_set_runaway(plant_t *plant, int on, double ml_h);

#endif /* INFUSAFE_PLANT_H */
