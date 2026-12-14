/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Exercises the Linux Neutrino shim: request/reply, pulse, and the
 * disconnect pulse that safetyd uses as a process-death signal.
 */
#include "unit.h"

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <pthread.h>
#include <string.h>
#include <unistd.h>

static int g_got_msg;
static int g_got_pulse;
static int g_got_disc;
static int g_pulse_value;

static void *server(void *arg)
{
    name_attach_t *att = (name_attach_t *)arg;
    for (;;) {
        char buf[256];
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, buf, sizeof(buf), &info);
        if (rcvid == 0) {
            struct _pulse *p = (struct _pulse *)buf;
            if (p->code == 7) {
                g_got_pulse = 1;
                g_pulse_value = p->value.sival_int;
            } else if (p->code == _PULSE_CODE_DISCONNECT) {
                g_got_disc = 1;
                break;
            }
        } else if (rcvid > 0) {
            char reply[64];
            g_got_msg = 1;
            snprintf(reply, sizeof(reply), "echo");
            MsgReply(rcvid, 0, reply, (int)strlen(reply) + 1);
            (void)info;
        }
    }
    return NULL;
}

int main(void)
{
    name_attach_t *att;
    pthread_t thr;
    int coid;
    int self;
    int i;
    char reply[64];
    const char *req = "ping";
    struct _pulse pulse;
    int chid;

    att = name_attach(NULL, "infusafe_ipc_test", 0);
    CHECK("name_attach", att != NULL);
    CHECK("server_thread", att != NULL && pthread_create(&thr, NULL, server, att) == 0);

    coid = -1;
    for (i = 0; i < 50; i++) {
        coid = name_open("infusafe_ipc_test", 0);
        if (coid >= 0) {
            break;
        }
        usleep(10000);
    }
    CHECK("name_open", coid >= 0);
    memset(reply, 0, sizeof(reply));
    CHECK("msg_send", coid >= 0 && MsgSend(coid, req, (int)strlen(req) + 1, reply, sizeof(reply)) == 0);
    CHECK("msg_echo", strcmp(reply, "echo") == 0);
    CHECK("msg_pulse", coid >= 0 && MsgSendPulse(coid, 10, 7, 42) == 0);

    chid = ChannelCreate(0);
    self = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    CHECK("self_pulse", self >= 0 && MsgSendPulse(self, 20, 7, 99) == 0);
    CHECK("self_receive", MsgReceivePulse(chid, &pulse, sizeof(pulse), NULL) == 0);
    CHECK("self_pulse_value", pulse.code == 7 && pulse.value.sival_int == 99);
    ConnectDetach(self);
    ChannelDestroy(chid);

    usleep(50000);
    CHECK("remote_pulse_observed", g_got_pulse == 1 && g_pulse_value == 42);
    CHECK("message_observed", g_got_msg == 1);
    name_close(coid);
    pthread_join(thr, NULL);
    CHECK("disconnect_pulse", g_got_disc == 1);
    name_detach(att, 0);
    return unit_finish();
}
