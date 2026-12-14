/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Independent safety supervisor. It does not share an address space with
 * pumpd. It learns the control loop is alive from heartbeats, learns the
 * I/O band is alive from liveness pulses, and recomputes expected volume
 * from the authorized mL/h. Detection is src/lib/supervisor.c; this file
 * is the QNX (and Linux-shim) process around it.
 *
 * On QNX, safety_arm_death_notices() also arms:
 *   - procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH)
 *   - a channel with _NTO_CHF_COID_DISCONNECT
 * The name_attach channel delivers _PULSE_CODE_DISCONNECT when pumpd's
 * heartbeat connection drops. That path is the one the Linux shim
 * implements and the fault suite measures.
 */
#include "infusafe/alarm.h"
#include "infusafe/dose.h"
#include "infusafe/ipc.h"
#include "infusafe/limits.h"
#include "infusafe/prio.h"
#include "infusafe/protocol.h"
#include "infusafe/supervisor.h"
#include "infusafe/timing.h"

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__QNXNTO__)
#include <sys/procmgr.h>
#include <sys/siginfo.h>
#endif

static sup_state_t g_sup;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_hb_scoid;
static int g_acted;
static int g_fault;
static uint32_t g_last_stop_us;
static char g_reason[INFUSAFE_TEXT_LEN];
static int g_interlock = -1;
static int g_alarm = -1;
static int g_pump_pid;

static void invalidate(int *coid)
{
    if (coid == NULL || *coid < 0) {
        return;
    }
#if defined(__QNXNTO__)
    ipc_close(*coid);
#endif
    *coid = -1;
}

static void safety_act(const sup_verdict_t *verdict)
{
    simple_msg_t stop;
    simple_msg_t reply;
    alarm_raise_msg_t alarm;
    uint64_t t0;
    uint64_t us;
    int rc = -1;
    char text[INFUSAFE_TEXT_LEN];

    t0 = ClockCycles();
    memset(&stop, 0, sizeof(stop));
    memset(&reply, 0, sizeof(reply));
    stop.type = MSG_SAFE_STOP;
    stop.arg0 = verdict->fault;
    if (g_interlock < 0) {
        /* Cold path: the first fault after boot has no interlock coid yet.
         * If the pump process is already dead there is nothing to wait
         * for, so do not spend 10 x 20 ms retrying a name that is gone
         * before the alarm goes out (seen as detect_to_safe_us=210015). */
        g_interlock = ipc_open_retry(INFUSAFE_NAME_INTERLOCK,
                                     verdict->fault == SUP_PROCESS_DEATH ? 1 : 10);
    }
    if (g_interlock >= 0) {
        rc = ipc_send(g_interlock, &stop, (int)sizeof(stop), &reply, (int)sizeof(reply));
        if (rc < 0) {
            invalidate(&g_interlock);
        }
    }
    us = infusafe_cycles_to_us(ClockCycles() - t0);
    /*
     * Compose with memcpy. A single snprintf of reason[160] plus the
     * latency suffix does not fit in INFUSAFE_TEXT_LEN, and newer gcc
     * treats that as -Werror=format-truncation.
     */
    {
        char suffix[80];
        size_t head;
        size_t tail;
        if (rc == 0) {
            snprintf(suffix, sizeof(suffix), "; detect_to_safe_us=%llu",
                     (unsigned long long)us);
        } else {
            snprintf(suffix, sizeof(suffix),
                     "; detect_to_safe_us=%llu; stop-line send failed",
                     (unsigned long long)us);
        }
        tail = strlen(suffix);
        head = strlen(verdict->reason);
        if (head + tail >= sizeof(text)) {
            head = sizeof(text) - tail - 1;
        }
        memcpy(text, verdict->reason, head);
        memcpy(text + head, suffix, tail + 1);
    }

    memset(&alarm, 0, sizeof(alarm));
    alarm.type = MSG_ALARM_RAISE;
    alarm.code = verdict->alarm_code;
    alarm.prio = (uint16_t)verdict->alarm_prio;
    alarm.latched = 1;
    alarm.latency_us = (uint32_t)us;
    memcpy(alarm.text, text, sizeof(alarm.text));
    if (g_alarm < 0) {
        g_alarm = ipc_open_retry(INFUSAFE_NAME_ALARM, 10);
    }
    if (g_alarm >= 0 &&
        ipc_send(g_alarm, &alarm, (int)sizeof(alarm), &reply, (int)sizeof(reply)) < 0) {
        invalidate(&g_alarm);
    }

    pthread_mutex_lock(&g_mu);
    g_last_stop_us = (uint32_t)us;
    memcpy(g_reason, text, sizeof(g_reason));
    pthread_mutex_unlock(&g_mu);
    fprintf(stderr, "safetyd: %s (%s) %s\n",
            supervisor_fault_str(verdict->fault),
            alarm_prio_str(verdict->alarm_prio), text);
}

static void safety_consider(uint64_t now_ns)
{
    sup_verdict_t verdict;
    int act = 0;
    pthread_mutex_lock(&g_mu);
    supervisor_decide(&g_sup, now_ns, &verdict);
    if (verdict.safe_stop && (!g_acted || g_fault != verdict.fault)) {
        g_acted = 1;
        g_fault = verdict.fault;
        act = 1;
    }
    pthread_mutex_unlock(&g_mu);
    if (act) {
        safety_act(&verdict);
    }
}

static void *housekeeping_thread(void *arg)
{
    (void)arg;
    (void)infusafe_set_fifo(INFUSAFE_PRIO_SAFETY);
    for (;;) {
        struct timespec ts;
        uint64_t now;
        ts.tv_sec = 0;
        ts.tv_nsec = (long)INFUSAFE_TICK_NS;
        nanosleep(&ts, NULL);
        now = infusafe_now_ns();
        pthread_mutex_lock(&g_mu);
        supervisor_note_housekeeping(&g_sup, now);
        pthread_mutex_unlock(&g_mu);
        safety_consider(now);
    }
    return NULL;
}

#if defined(__QNXNTO__)
/* Process-death pulses from procnto. Official QNX 8 pattern: private
 * channel, SIGEV_MAKE_UPDATEABLE, MsgRegisterEvent(..., SYSMGR_COID),
 * procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH). The value of
 * the pulse is the pid that died. */
static void *proc_death_thread(void *arg)
{
    int chid;
    int coid;
    struct sigevent event;
    struct _pulse pulse;
    (void)arg;
    chid = ChannelCreate(_NTO_CHF_PRIVATE);
    if (chid < 0) {
        perror("safetyd ChannelCreate death");
        return NULL;
    }
    coid = ConnectAttach(ND_LOCAL_NODE, 0, chid, _NTO_SIDE_CHANNEL, _NTO_COF_CLOEXEC);
    if (coid < 0) {
        perror("safetyd ConnectAttach death");
        return NULL;
    }
    SIGEV_PULSE_INIT(&event, coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_PROC_DEATH, 0);
    SIGEV_MAKE_UPDATEABLE(&event);
    if (MsgRegisterEvent(&event, SYSMGR_COID) == -1) {
        perror("safetyd MsgRegisterEvent");
        return NULL;
    }
    if (procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH, &event) == -1) {
        perror("safetyd procmgr_event_notify_add");
        return NULL;
    }
    fprintf(stderr, "safetyd: PROCMGR_EVENT_PROCESS_DEATH armed\n");
    for (;;) {
        if (MsgReceivePulse(chid, &pulse, sizeof(pulse), NULL) == -1) {
            continue;
        }
        if (pulse.code == PULSE_PROC_DEATH) {
            int pid = pulse.value.sival_int;
            int match = 0;
            pthread_mutex_lock(&g_mu);
            if (g_pump_pid > 0 && pid == g_pump_pid) {
                supervisor_note_disconnect(&g_sup);
                match = 1;
            }
            pthread_mutex_unlock(&g_mu);
            if (match) {
                fprintf(stderr, "safetyd: proc death pulse pid %d\n", pid);
                safety_consider(infusafe_now_ns());
            }
        }
    }
    return NULL;
}

/* Fires when a channel we are connected to (the pump interlock) is
 * destroyed. ConnectServerInfo rejects a stale pulse, per the QNX 8
 * ChannelCreate documentation. */
static void *coid_death_thread(void *arg)
{
    int chid = ChannelCreate(_NTO_CHF_COID_DISCONNECT);
    (void)arg;
    if (chid < 0) {
        perror("safetyd ChannelCreate COID_DISCONNECT");
        return NULL;
    }
    fprintf(stderr, "safetyd: _NTO_CHF_COID_DISCONNECT armed\n");
    for (;;) {
        struct _pulse pulse;
        if (MsgReceivePulse(chid, &pulse, sizeof(pulse), NULL) == -1) {
            continue;
        }
        if (pulse.code == _PULSE_CODE_COIDDEATH) {
            int coid = pulse.value.sival_int;
            if (ConnectServerInfo(0, coid, NULL) != coid && coid == g_interlock) {
                pthread_mutex_lock(&g_mu);
                supervisor_note_disconnect(&g_sup);
                pthread_mutex_unlock(&g_mu);
                fprintf(stderr, "safetyd: _PULSE_CODE_COIDDEATH coid %d\n", coid);
                safety_consider(infusafe_now_ns());
            }
        }
    }
    return NULL;
}

static void safety_arm_death_notices(void)
{
    pthread_t proc_thr;
    pthread_t coid_thr;
    if (pthread_create(&proc_thr, NULL, proc_death_thread, NULL) != 0) {
        perror("safetyd proc death thread");
    }
    if (pthread_create(&coid_thr, NULL, coid_death_thread, NULL) != 0) {
        perror("safetyd coid death thread");
    }
}
#else
static void safety_arm_death_notices(void)
{
    fprintf(stderr, "safetyd: death notices via name_attach disconnect pulses "
                    "(Linux shim). procmgr_event_notify_add is QNX-only.\n");
}
#endif

static void safety_on_status(const status_msg_t *msg, int pid)
{
    sup_status_sample_t sample;
    uint64_t now = infusafe_now_ns();
    memset(&sample, 0, sizeof(sample));
    sample.now_ns = now;
    sample.seq = msg->status.seq;
    sample.measured_ml_h = msg->status.actual_ml_h;
    sample.primary_ml_h = msg->status.primary_ml_h;
    sample.volume_ml = msg->status.volume_ml;
    sample.pressure_mmhg = msg->status.pressure_mmhg;
    sample.air = (int)msg->status.air;
    sample.running = (int)msg->status.running;
    pthread_mutex_lock(&g_mu);
    if (pid > 0) {
        g_pump_pid = pid;
    }
    if (msg->status.last_dose_status == DOSE_OK && msg->status.commanded_ml_h > 0.0 &&
        (!g_sup.have_program ||
         fabs(g_sup.authorized_ml_h - msg->status.commanded_ml_h) > 0.05)) {
        supervisor_set_program(&g_sup, msg->status.commanded_ml_h);
    }
    supervisor_observe_status(&g_sup, &sample);
    pthread_mutex_unlock(&g_mu);
    safety_consider(now);
}

static void fill_view(supervisor_view_t *view)
{
    sup_verdict_t verdict;
    uint64_t now = infusafe_now_ns();
    memset(view, 0, sizeof(*view));
    view->type = MSG_SUPERVISOR_GET;
    pthread_mutex_lock(&g_mu);
    supervisor_decide(&g_sup, now, &verdict);
    view->peer_connected = g_sup.peer_connected;
    view->seen_peer = g_sup.seen_peer;
    view->last_stop_us = g_last_stop_us;
    view->acted = g_acted;
    view->expected_volume_ml = g_sup.expected_volume_ml;
    view->authorized_ml_h = g_sup.authorized_ml_h;
    view->reported_volume_ml = g_sup.last_volume_ml;
    if (g_acted) {
        view->fault = g_fault;
        snprintf(view->reason, sizeof(view->reason), "%s", g_reason);
    } else {
        view->fault = verdict.fault;
        snprintf(view->reason, sizeof(view->reason), "%s", verdict.reason);
    }
    pthread_mutex_unlock(&g_mu);
}

int main(void)
{
    name_attach_t *att;
    pthread_t house;

    supervisor_state_init(&g_sup);
    (void)infusafe_set_fifo(INFUSAFE_PRIO_SAFETY);
    safety_arm_death_notices();
    if (pthread_create(&house, NULL, housekeeping_thread, NULL) != 0) {
        fprintf(stderr, "safetyd: housekeeping thread failed\n");
        return 1;
    }
    att = name_attach(NULL, INFUSAFE_NAME_SAFETY, 0);
    if (att == NULL) {
        perror("safetyd name_attach");
        return 1;
    }
    fprintf(stderr, "safetyd: priority %d, name %s, heartbeat deadline %lld ms\n",
            INFUSAFE_PRIO_SAFETY, INFUSAFE_NAME_SAFETY,
            (long long)(INFUSAFE_HB_DEADLINE_NS / 1000000LL));
    for (;;) {
        uint8_t buf[2048];
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, buf, (int)sizeof(buf), &info);
        if (rcvid < 0) {
            continue;
        }
        if (rcvid == 0) {
            struct _pulse *pulse = (struct _pulse *)buf;
            uint64_t now = infusafe_now_ns();
            if (pulse->code == PULSE_HEARTBEAT) {
                pthread_mutex_lock(&g_mu);
                supervisor_note_heartbeat(&g_sup, now, (uint32_t)pulse->value.sival_int);
                if (pulse->scoid != 0) {
                    g_hb_scoid = pulse->scoid;
                }
                pthread_mutex_unlock(&g_mu);
                safety_consider(now);
            } else if (pulse->code == PULSE_LIVENESS) {
                pthread_mutex_lock(&g_mu);
                supervisor_note_liveness(&g_sup, now);
                pthread_mutex_unlock(&g_mu);
            } else if (pulse->code == _PULSE_CODE_DISCONNECT) {
                int scoid = pulse->scoid != 0 ? pulse->scoid : pulse->value.sival_int;
                int match = 0;
                pthread_mutex_lock(&g_mu);
                if (g_hb_scoid != 0 && scoid == g_hb_scoid) {
                    supervisor_note_disconnect(&g_sup);
                    match = 1;
                }
                pthread_mutex_unlock(&g_mu);
#if defined(__QNXNTO__)
                if (scoid > 0) {
                    ConnectDetach(scoid);
                }
#endif
                if (match) {
                    fprintf(stderr, "safetyd: heartbeat client disconnect scoid %d\n", scoid);
                    safety_consider(now);
                }
            }
            continue;
        }

        {
            uint16_t type = 0;
            memcpy(&type, buf, sizeof(type));
            if (type == MSG_STATUS_UPDATE) {
                status_msg_t msg;
                simple_msg_t reply;
                memset(&msg, 0, sizeof(msg));
                memset(&reply, 0, sizeof(reply));
                memcpy(&msg, buf, sizeof(msg));
                /* Reply before any stop MsgSend so the control loop is not
                 * stuck behind the action it just reported. */
                MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
                safety_on_status(&msg, (int)info.pid);
            } else if (type == MSG_SUPERVISOR_RESET) {
                simple_msg_t reply;
                pthread_mutex_lock(&g_mu);
                g_acted = 0;
                g_fault = SUP_OK;
                g_sup.air = 0;
                g_sup.occlusion = 0;
                g_sup.runaway_trips = 0;
                g_sup.stuck_trips = 0;
                g_sup.expected_volume_ml = 0.0;
                g_sup.have_anchor = 0;
                g_reason[0] = '\0';
                pthread_mutex_unlock(&g_mu);
                memset(&reply, 0, sizeof(reply));
                MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
            } else if (type == MSG_SUPERVISOR_GET) {
                supervisor_view_t view;
                fill_view(&view);
                MsgReply(rcvid, 0, &view, (int)sizeof(view));
            } else if (type == MSG_PING) {
                simple_msg_t reply;
                memset(&reply, 0, sizeof(reply));
                reply.arg0 = 1;
                MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
            } else if (type == MSG_SHUTDOWN) {
                simple_msg_t reply;
                memset(&reply, 0, sizeof(reply));
                MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
                fprintf(stderr, "safetyd: shutdown\n");
                name_detach(att, 0);
                exit(0);
            } else {
                MsgReply(rcvid, ENOSYS, NULL, 0);
            }
        }
    }
}
