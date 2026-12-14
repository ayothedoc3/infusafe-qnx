/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Ties the plant to the rest of the stack with messages only:
 *   dersd      dose check (MsgSend)
 *   safetyd    heartbeat pulse + status message
 *   alarmd     alarm raise + slow status for the dashboard
 *   interlock  high-priority stop line owned by this process
 */
#include "pump_runtime.h"

#include "pump_core.h"

#include "infusafe/alarm.h"
#include "infusafe/dose.h"
#include "infusafe/ipc.h"
#include "infusafe/limits.h"
#include "infusafe/prio.h"

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pump_core_t *g_core;
static int g_ders = -1;
static int g_alarm = -1;
static int g_safety_pulse = -1;
static int g_safety_status = -1;
static int g_liveness = -1;
static unsigned g_ticks;
static pthread_mutex_t g_alarm_mu = PTHREAD_MUTEX_INITIALIZER;

static void interlock_cut(void);

static void invalidate(int *coid)
{
    if (coid == NULL || *coid < 0) {
        return;
    }
#if defined(__QNXNTO__)
    ipc_close(*coid);
#else
    /* Linux MsgSend failure already ConnectDetach'd the coid. */
#endif
    *coid = -1;
}

static int ensure(int *coid, const char *name)
{
    if (*coid >= 0) {
        return 0;
    }
    *coid = ipc_open_retry(name, 50);
    return *coid >= 0 ? 0 : -1;
}

static int dose_cb(const dose_request_t *req, dose_result_t *res, void *ctx)
{
    dose_check_msg_t msg;
    dose_result_t reply;
    (void)ctx;
    memset(&msg, 0, sizeof(msg));
    memset(&reply, 0, sizeof(reply));
    memset(res, 0, sizeof(*res));
    msg.type = MSG_DOSE_CHECK;
    msg.req = *req;
    if (ensure(&g_ders, INFUSAFE_NAME_DERS) != 0 ||
        ipc_send(g_ders, &msg, (int)sizeof(msg), &reply, (int)sizeof(reply)) < 0) {
        invalidate(&g_ders);
        res->status = DOSE_BAD_INPUT;
        snprintf(res->reason, sizeof(res->reason), "drug library service unavailable");
        return 0;
    }
    *res = reply;
    return 0;
}

static void raise_alarm(int code, const char *text)
{
    alarm_raise_msg_t msg;
    simple_msg_t reply;
    const alarm_def_t *def = alarm_def(code);
    if (def == NULL) {
        return;
    }
    memset(&msg, 0, sizeof(msg));
    memset(&reply, 0, sizeof(reply));
    msg.type = MSG_ALARM_RAISE;
    msg.code = code;
    msg.prio = (uint16_t)def->prio;
    msg.latched = def->latched ? 1u : 0u;
    snprintf(msg.text, sizeof(msg.text), "%s", text != NULL ? text : def->name);
    pthread_mutex_lock(&g_alarm_mu);
    if (ensure(&g_alarm, INFUSAFE_NAME_ALARM) == 0 &&
        ipc_send_timeout(g_alarm, &msg, (int)sizeof(msg), &reply, (int)sizeof(reply),
                         20000000ull) < 0) {
        invalidate(&g_alarm);
    }
    pthread_mutex_unlock(&g_alarm_mu);
}

int pump_runtime_init(void)
{
    g_core = pump_core_create(dose_cb, NULL);
    if (g_core == NULL) {
        fprintf(stderr, "pumpd: cannot create core\n");
        return -1;
    }
    /* Best-effort early connects. Tick retries if a peer is still down. */
    (void)ensure(&g_ders, INFUSAFE_NAME_DERS);
    (void)ensure(&g_alarm, INFUSAFE_NAME_ALARM);
    (void)ensure(&g_safety_pulse, INFUSAFE_NAME_SAFETY);
    (void)ensure(&g_safety_status, INFUSAFE_NAME_SAFETY);
    (void)ensure(&g_liveness, INFUSAFE_NAME_SAFETY);
    fprintf(stderr, "pumpd: core ready (control %d, liveness %d, interlock %d)\n",
            INFUSAFE_PRIO_CONTROL, INFUSAFE_PRIO_LIVENESS, INFUSAFE_PRIO_INTERLOCK);
    return 0;
}

int pump_runtime_program(const dose_request_t *req, dose_result_t *res)
{
    int rc = pump_core_program(g_core, req, res);
    if (rc == 0 && res->status != DOSE_OK) {
        raise_alarm(ALARM_DOSE_REJECTED, res->reason);
    }
    return rc;
}

int pump_runtime_start(char *err, size_t errlen)
{
    return pump_core_start(g_core, err, errlen);
}

int pump_runtime_stop(void)
{
    return pump_core_operator_stop(g_core);
}

int pump_runtime_fault(int fault, double arg)
{
    fprintf(stderr, "pumpd: fault inject %d\n", fault);
    return pump_core_inject(g_core, fault, arg);
}

static void notify_supervisor_reset(void)
{
    simple_msg_t msg;
    simple_msg_t reply;
    int coid;
    memset(&msg, 0, sizeof(msg));
    memset(&reply, 0, sizeof(reply));
    msg.type = MSG_SUPERVISOR_RESET;
    /* Own connection. The status coid belongs to the control thread. */
    coid = ipc_open_retry(INFUSAFE_NAME_SAFETY, 20);
    if (coid < 0) {
        return;
    }
    if (ipc_send(coid, &msg, (int)sizeof(msg), &reply, (int)sizeof(reply)) < 0) {
#if defined(__QNXNTO__)
        ipc_close(coid);
#endif
        return;
    }
    ipc_close(coid);
}

int pump_runtime_reset(void)
{
    int rc = pump_core_reset(g_core);
    notify_supervisor_reset();
    return rc;
}

void pump_runtime_status(pump_status_t *status)
{
    pump_core_status(g_core, status);
}

void pump_runtime_on_tick(void)
{
    pump_tick_info_t info;
    status_msg_t msg;
    simple_msg_t reply;
    if (pump_core_tick(g_core, &info) != 0) {
        return;
    }
    if (g_safety_pulse >= 0 || ensure(&g_safety_pulse, INFUSAFE_NAME_SAFETY) == 0) {
        if (MsgSendPulse(g_safety_pulse, INFUSAFE_PRIO_CONTROL, PULSE_HEARTBEAT,
                         (int)info.seq) != 0) {
            invalidate(&g_safety_pulse);
        }
    }
    memset(&msg, 0, sizeof(msg));
    memset(&reply, 0, sizeof(reply));
    msg.type = MSG_STATUS_UPDATE;
    msg.status = info.status;
    if (ensure(&g_safety_status, INFUSAFE_NAME_SAFETY) == 0) {
        if (ipc_send_timeout(g_safety_status, &msg, (int)sizeof(msg), &reply, (int)sizeof(reply),
                             (uint64_t)INFUSAFE_SEND_TIMEOUT_NS) < 0) {
            invalidate(&g_safety_status);
        }
    }
    if (info.alarm_code != 0) {
        raise_alarm(info.alarm_code, alarm_code_str(info.alarm_code));
    }
    g_ticks++;
    if ((g_ticks % 20u) == 0u) {
        pthread_mutex_lock(&g_alarm_mu);
        if (ensure(&g_alarm, INFUSAFE_NAME_ALARM) == 0 &&
            ipc_send_timeout(g_alarm, &msg, (int)sizeof(msg), &reply, (int)sizeof(reply),
                             (uint64_t)INFUSAFE_SEND_TIMEOUT_NS) < 0) {
            invalidate(&g_alarm);
        }
        pthread_mutex_unlock(&g_alarm_mu);
    }
}

static void interlock_cut(void)
{
    pump_core_safe_stop(g_core);
}

void pump_runtime_on_liveness(void)
{
    struct timespec ts;
    pump_core_wait_liveness(g_core);
    ts.tv_sec = 0;
    ts.tv_nsec = (long)INFUSAFE_LIVENESS_PERIOD_NS;
    nanosleep(&ts, NULL);
    if (ensure(&g_liveness, INFUSAFE_NAME_SAFETY) == 0) {
        if (MsgSendPulse(g_liveness, INFUSAFE_PRIO_LIVENESS, PULSE_LIVENESS, 0) != 0) {
            invalidate(&g_liveness);
        }
    }
}

static int reply_simple(int rcvid, int arg0, const char *text)
{
    simple_msg_t reply;
    memset(&reply, 0, sizeof(reply));
    reply.type = (uint16_t)arg0;
    reply.arg0 = arg0;
    if (text != NULL) {
        snprintf(reply.text, sizeof(reply.text), "%s", text);
    }
    return MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
}

static int serve_loop(const char *name, int interlock)
{
    name_attach_t *att = name_attach(NULL, name, 0);
    if (att == NULL) {
        perror(name);
        return 1;
    }
    fprintf(stderr, "pumpd: %s attached\n", name);
    for (;;) {
        uint8_t buf[2048];
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, buf, (int)sizeof(buf), &info);
        uint16_t type = 0;
        if (rcvid == 0) {
            continue; /* disconnect / other pulses: clients come and go */
        }
        if (rcvid < 0) {
            continue;
        }
        if (info.msglen > 0 && info.msglen < (int)sizeof(type)) {
            MsgReply(rcvid, EINVAL, NULL, 0);
            continue;
        }
        memcpy(&type, buf, sizeof(type));
        if (type == MSG_PING) {
            reply_simple(rcvid, 1, "ok");
            continue;
        }
        if (type == MSG_SHUTDOWN) {
            reply_simple(rcvid, 0, "bye");
            name_detach(att, 0);
            fprintf(stderr, "pumpd: %s shutdown\n", name);
            exit(0);
        }
        if (interlock) {
            if (type == MSG_SAFE_STOP) {
                interlock_cut();
                reply_simple(rcvid, 0, "stopped");
            } else {
                MsgReply(rcvid, ENOSYS, NULL, 0);
            }
            continue;
        }
        if (type == MSG_PUMP_PROGRAM && rcvid > 0) {
            program_msg_t msg;
            memset(&msg, 0, sizeof(msg));
            if (info.msglen > 0 && info.msglen < (int)sizeof(msg)) {
                MsgReply(rcvid, EINVAL, NULL, 0);
                continue;
            }
            memcpy(&msg, buf, sizeof(msg));
            pump_runtime_program(&msg.req, &msg.result);
            MsgReply(rcvid, 0, &msg, (int)sizeof(msg));
        } else if (type == MSG_PUMP_START) {
            char err[INFUSAFE_TEXT_LEN];
            int rc = pump_runtime_start(err, sizeof(err));
            reply_simple(rcvid, rc, err);
        } else if (type == MSG_PUMP_STOP) {
            pump_runtime_stop();
            reply_simple(rcvid, 0, "stopped");
        } else if (type == MSG_PUMP_STATUS) {
            status_msg_t msg;
            memset(&msg, 0, sizeof(msg));
            msg.type = MSG_PUMP_STATUS;
            pump_runtime_status(&msg.status);
            MsgReply(rcvid, 0, &msg, (int)sizeof(msg));
        } else if (type == MSG_PUMP_FAULT) {
            simple_msg_t msg;
            memset(&msg, 0, sizeof(msg));
            memcpy(&msg, buf, sizeof(msg) < sizeof(buf) ? sizeof(msg) : sizeof(buf));
            pump_runtime_fault(msg.arg0, msg.argd);
            reply_simple(rcvid, 0, "injected");
        } else if (type == MSG_PUMP_RESET) {
            pump_runtime_reset();
            reply_simple(rcvid, 0, "reset");
        } else {
            MsgReply(rcvid, ENOSYS, NULL, 0);
        }
    }
}

int pump_runtime_serve_pump(void)
{
    return serve_loop(INFUSAFE_NAME_PUMP, 0);
}

int pump_runtime_serve_interlock(void)
{
    (void)infusafe_set_fifo(INFUSAFE_PRIO_INTERLOCK);
    return serve_loop(INFUSAFE_NAME_INTERLOCK, 1);
}
