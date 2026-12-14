/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Busy loop at INFUSAFE_PRIO_HOG (25). On QNX this sits between the
 * control loop (20) and the supervisor (30), so it starves pumpd's
 * tick thread and leaves safetyd running. On a Linux host that cannot
 * set SCHED_FIFO, faultctl does not use this process.
 */
#include "infusafe/limits.h"
#include "infusafe/prio.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(int argc, char **argv)
{
    int ms = 800;
    int i;
    struct timespec start, now;
    volatile unsigned acc = 0;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ms") == 0 && i + 1 < argc) {
            ms = atoi(argv[++i]);
        }
    }
    if (infusafe_set_fifo(INFUSAFE_PRIO_HOG) != 0) {
        fprintf(stderr, "hog: SCHED_FIFO %d unavailable\n", INFUSAFE_PRIO_HOG);
        return 2;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
        return 1;
    }
    for (;;) {
        uint64_t elapsed;
        acc++;
        if ((acc & 0xffffu) == 0u) {
            clock_gettime(CLOCK_MONOTONIC, &now);
            elapsed = (uint64_t)(now.tv_sec - start.tv_sec) * 1000ull +
                      (uint64_t)(now.tv_nsec - start.tv_nsec) / 1000000ull;
            if (elapsed >= (uint64_t)ms) {
                break;
            }
        }
    }
    return 0;
}
