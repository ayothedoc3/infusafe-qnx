/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * QNX-only process shell for pumpd. The Linux build does not compile
 * this file (see mk/qnx.mk). What is real here:
 *
 *   - a resource manager at /dev/pump0 (resmgr + iofunc)
 *   - a 10 ms POSIX timer that delivers PULSE_TICK on a private channel
 *     at SCHED_FIFO priority 20 (SIGEV_PULSE_INIT + timer_create)
 *   - the liveness thread and the priority-28 interlock server
 *
 * The plant, the dose callback, and the message payloads live in
 * pump_core.c / pump_runtime.c and are shared with the Linux shim.
 */
#include "pump_runtime.h"

#include "infusafe/limits.h"
#include "infusafe/prio.h"
#include "infusafe/qnx_devctl.h"

#include <devctl.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/netmgr.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static resmgr_connect_funcs_t g_connect;
static resmgr_io_funcs_t g_io;
static iofunc_attr_t g_attr;

static int reply_out(resmgr_context_t *ctp, io_devctl_t *msg, const void *src, size_t n)
{
    memset(&msg->o, 0, sizeof(msg->o));
    if (n > 0 && src != NULL) {
        memcpy(_DEVCTL_DATA(msg->o), src, n);
    }
    msg->o.ret_val = EOK;
    msg->o.nbytes = (int)n;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + n);
}

/* Copy the inbound devctl payload out of the union before writing the
 * reply. _DEVCTL_DATA(msg->i) and _DEVCTL_DATA(msg->o) alias. */
static int copy_in(resmgr_context_t *ctp, io_devctl_t *msg, void *dst, size_t n)
{
    size_t have = 0;
    if (ctp->size > (int)sizeof(msg->i)) {
        have = (size_t)ctp->size - sizeof(msg->i);
    }
    if (have < n) {
        return EBADMSG;
    }
    memcpy(dst, _DEVCTL_DATA(msg->i), n);
    return EOK;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int sts = iofunc_devctl_default(ctp, msg, ocb);
    int dcmd;
    if (sts != _RESMGR_DEFAULT) {
        return sts;
    }
    dcmd = msg->i.dcmd;
    switch (dcmd) {
    case PUMP_DEVCTL_PROGRAM: {
        program_msg_t local;
        int rc = copy_in(ctp, msg, &local, sizeof(local));
        if (rc != EOK) {
            return rc;
        }
        pump_runtime_program(&local.req, &local.result);
        return reply_out(ctp, msg, &local, sizeof(local));
    }
    case PUMP_DEVCTL_START: {
        simple_msg_t local;
        char err[INFUSAFE_TEXT_LEN];
        int rc = copy_in(ctp, msg, &local, sizeof(local));
        if (rc != EOK) {
            return rc;
        }
        local.arg0 = pump_runtime_start(err, sizeof(err));
        snprintf(local.text, sizeof(local.text), "%s", err);
        return reply_out(ctp, msg, &local, sizeof(local));
    }
    case PUMP_DEVCTL_STOP: {
        simple_msg_t local;
        memset(&local, 0, sizeof(local));
        local.type = MSG_PUMP_STOP;
        local.arg0 = pump_runtime_stop();
        snprintf(local.text, sizeof(local.text), "stopped");
        return reply_out(ctp, msg, &local, sizeof(local));
    }
    case PUMP_DEVCTL_STATUS: {
        pump_status_t st;
        memset(&st, 0, sizeof(st));
        pump_runtime_status(&st);
        return reply_out(ctp, msg, &st, sizeof(st));
    }
    case PUMP_DEVCTL_FAULT: {
        simple_msg_t local;
        int rc = copy_in(ctp, msg, &local, sizeof(local));
        if (rc != EOK) {
            return rc;
        }
        pump_runtime_fault(local.arg0, local.argd);
        local.arg0 = 0;
        snprintf(local.text, sizeof(local.text), "injected");
        return reply_out(ctp, msg, &local, sizeof(local));
    }
    case PUMP_DEVCTL_RESET: {
        simple_msg_t local;
        memset(&local, 0, sizeof(local));
        local.type = MSG_PUMP_RESET;
        local.arg0 = pump_runtime_reset();
        snprintf(local.text, sizeof(local.text), "reset");
        return reply_out(ctp, msg, &local, sizeof(local));
    }
    default:
        return ENOSYS;
    }
}

static void *control_thread(void *arg)
{
    int chid;
    int coid;
    timer_t timerid;
    struct sigevent event;
    struct itimerspec spec;
    (void)arg;
    (void)infusafe_set_fifo(INFUSAFE_PRIO_CONTROL);
    chid = ChannelCreate(_NTO_CHF_PRIVATE);
    if (chid < 0) {
        perror("pumpd ChannelCreate");
        exit(1);
    }
    coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, _NTO_COF_CLOEXEC);
    if (coid < 0) {
        perror("pumpd ConnectAttach");
        exit(1);
    }
    SIGEV_PULSE_INIT(&event, coid, INFUSAFE_PRIO_CONTROL, PULSE_TICK, 0);
    if (timer_create(CLOCK_MONOTONIC, &event, &timerid) == -1) {
        perror("pumpd timer_create");
        exit(1);
    }
    memset(&spec, 0, sizeof(spec));
    spec.it_value.tv_sec = 0;
    spec.it_value.tv_nsec = (long)INFUSAFE_TICK_NS;
    spec.it_interval = spec.it_value;
    if (timer_settime(timerid, 0, &spec, NULL) == -1) {
        perror("pumpd timer_settime");
        exit(1);
    }
    fprintf(stderr, "pumpd: 10 ms timer pulse at priority %d\n", INFUSAFE_PRIO_CONTROL);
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
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    resmgr_attr_t rattr;
    pthread_t control;
    pthread_t liveness;
    pthread_t interlock;
    int id;

    (void)infusafe_set_fifo(INFUSAFE_PRIO_IO);
    if (pthread_create(&interlock, NULL, interlock_thread, NULL) != 0 ||
        pthread_create(&liveness, NULL, liveness_thread, NULL) != 0 ||
        pthread_create(&control, NULL, control_thread, NULL) != 0) {
        fprintf(stderr, "pumpd: thread create failed\n");
        return 1;
    }

    dpp = dispatch_create();
    if (dpp == NULL) {
        perror("dispatch_create");
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect, _RESMGR_IO_NFUNCS, &g_io);
    g_io.devctl = io_devctl;
    iofunc_attr_init(&g_attr, S_IFCHR | 0666, 0, 0);
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    id = resmgr_attach(dpp, &rattr, INFUSAFE_DEV_PATH, _FTYPE_ANY, 0,
                       &g_connect, &g_io, &g_attr);
    if (id == -1) {
        perror(INFUSAFE_DEV_PATH);
        return 1;
    }
    fprintf(stderr, "pumpd: resource manager %s\n", INFUSAFE_DEV_PATH);
    ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        fprintf(stderr, "pumpd: dispatch_context_alloc failed\n");
        return 1;
    }
    for (;;) {
        ctp = dispatch_block(ctp);
        if (ctp == NULL) {
            if (errno == EINTR) {
                continue;
            }
            perror("dispatch_block");
            return 1;
        }
        dispatch_handler(ctp);
    }
}
