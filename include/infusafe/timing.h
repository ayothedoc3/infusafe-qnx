/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#ifndef INFUSAFE_TIMING_H
#define INFUSAFE_TIMING_H

#include <stdint.h>
#include <time.h>

#if defined(__QNXNTO__)
#include <sys/neutrino.h>
#include <sys/syspage.h>
static inline uint64_t infusafe_cycles_per_sec(void)
{
    return SYSPAGE_ENTRY(qtime)->cycles_per_sec;
}
#else
#include <sys/neutrino.h>
static inline uint64_t infusafe_cycles_per_sec(void)
{
    return 1000000000ull;
}
#endif

static inline uint64_t infusafe_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ClockCycles() delta to microseconds. Used for the latency claims. */
static inline uint64_t infusafe_cycles_to_us(uint64_t cycles)
{
    double cps = (double)infusafe_cycles_per_sec();
    if (cps <= 0.0) {
        return 0;
    }
    return (uint64_t)((double)cycles * 1e6 / cps);
}

#endif /* INFUSAFE_TIMING_H */
