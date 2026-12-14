/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Host stand-in for platform_qnx.c. The control period is a thread that
 * delivers PULSE_TICK through the shim; on QNX that pulse comes from a
 * real POSIX timer (SIGEV_PULSE_INIT + timer_create).
 */
#include "pump_runtime.h"

#include "infusafe/limits.h"
#include "infusafe/prio.h"

#include <sys/neutrino.h>

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static void *tick_generator(void *arg)
{
    int coid = (int)(intptr_t)arg;
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = (long)INFUSAFE_TICK_NS;
    for (;;) {
        nanosleep(&ts, NULL);
        if (MsgSendPulse(coid, INFUSAFE_PRIO_CONTROL, PULSE_TICK, 0) != 0) {
            break;
        }
    }
    return NULL;
}

static void *control_thread(void *arg)
{
    int chid;
    int coid;
    pthread_t gen;
    (void)arg;
    (void)infusafe_set_fifo(INFUSAFE_PRIO_CONTROL);
    chid = ChannelCreate(_NTO_CHF_PRIVATE);
    coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (chid < 0 || coid < 0) {
        fprintf(stderr, "pumpd: control channel failed\n");
        exit(1);
    }
    if (pthread_create(&gen, NULL, tick_generator, (void *)(intptr_t)coid) != 0) {
        exit(1);
    }
    for (;;) {
        struct _pulse pulse;
        if (MsgReceivePulse(chid, &pulse, (int)sizeof(pulse), NULL) != 0) {
            continue;
        }
        if (pulse.code == PULSE_TICK) {
            pump_runtime_on_tick();
        }
    }
    return NULL;
}

static void *liveness_thread(void *arg)
{
    (void)arg;
    (void)infusafe_set_fifo(INFUSAFE_PRIO_LIVENESS);
    for (;;) {
        pump_runtime_on_liveness();
    }
    return NULL;
}

static void *interlock_thread(void *arg)
{
    (void)arg;
    pump_runtime_serve_interlock();
    return NULL;
}

int pump_platform_run(void)
{
    pthread_t control;
    pthread_t liveness;
    pthread_t interlock;
    if (pthread_create(&interlock, NULL, interlock_thread, NULL) != 0 ||
        pthread_create(&liveness, NULL, liveness_thread, NULL) != 0 ||
        pthread_create(&control, NULL, control_thread, NULL) != 0) {
        fprintf(stderr, "pumpd: thread create failed\n");
        return 1;
    }
    return pump_runtime_serve_pump();
}
