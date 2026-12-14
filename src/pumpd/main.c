/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 */
#include "pump_runtime.h"

#include <stdio.h>

int pump_platform_run(void);

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    fprintf(stderr, "pumpd: simulated infusion controller (not a medical device)\n");
    if (pump_runtime_init() != 0) {
        return 1;
    }
    return pump_platform_run();
}
