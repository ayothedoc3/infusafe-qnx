/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Busy loop at INFUSAFE_PRIO_HOG (25). On QNX this sits between the
 * control loop (20) and the supervisor (30), so it starves pumpd's
 * tick thread and leaves safetyd running. On a Linux host that cannot
 * set SCHED_FIFO, faultctl does not use this process.
 *
 * One spinning thread per online CPU. With a single thread on an SMP
 * target, pumpd simply migrates to an idle core and is never starved
 * (seen on a 2-vCPU QNX 8.0 QEMU guest). --threads N overrides.
 */
#include "infusafe/limits.h"
#include "infusafe/prio.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define HOG_MAX_THREADS 64

static int g_ms = 800;

static void *spin(void *arg)
{
    struct timespec start, now;
    volatile unsigned acc = 0;
    int *ok = (int *)arg;
    if (infusafe_set_fifo(INFUSAFE_PRIO_HOG) != 0) {
        *ok = 0;
        return NULL;
    }
    *ok = 1;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
        return NULL;
    }
    for (;;) {
        uint64_t elapsed;
        acc++;
        if ((acc & 0xffffu) == 0u) {
            clock_gettime(CLOCK_MONOTONIC, &now);
            elapsed = (uint64_t)(now.tv_sec - start.tv_sec) * 1000ull +
                      (uint64_t)(now.tv_nsec - start.tv_nsec) / 1000000ull;
            if (elapsed >= (uint64_t)g_ms) {
                break;
            }
        }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int nthreads = 0;
    int i;
    long ncpu;
    pthread_t tid[HOG_MAX_THREADS];
    int ok[HOG_MAX_THREADS];
    int any_ok = 0;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ms") == 0 && i + 1 < argc) {
            g_ms = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
            nthreads = atoi(argv[++i]);
        }
    }
    if (nthreads <= 0) {
        ncpu = sysconf(_SC_NPROCESSORS_ONLN);
        nthreads = ncpu > 0 ? (int)ncpu : 1;
    }
    if (nthreads > HOG_MAX_THREADS) {
        nthreads = HOG_MAX_THREADS;
    }
    /* Raise the main thread first so the spinners are created at the
     * hog priority and the creator is not starved by its own children. */
    if (infusafe_set_fifo(INFUSAFE_PRIO_HOG) != 0) {
        fprintf(stderr, "hog: SCHED_FIFO %d unavailable\n", INFUSAFE_PRIO_HOG);
        return 2;
    }
    for (i = 0; i < nthreads; i++) {
        ok[i] = 0;
        if (pthread_create(&tid[i], NULL, spin, &ok[i]) != 0) {
            nthreads = i;
            break;
        }
    }
    for (i = 0; i < nthreads; i++) {
        pthread_join(tid[i], NULL);
        any_ok |= ok[i];
    }
    return any_ok ? 0 : 2;
}
