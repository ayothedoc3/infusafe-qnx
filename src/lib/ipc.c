/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 */
#include "infusafe/ipc.h"
#include "infusafe/protocol.h"

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <string.h>
#include <unistd.h>

#if defined(__QNXNTO__)
#include <errno.h>
#endif

int ipc_open(const char *name)
{
    if (name == NULL) {
        return -1;
    }
    return name_open(name, 0);
}

int ipc_open_retry(const char *name, int attempts)
{
    int i;
    int coid = -1;
    if (attempts < 1) {
        attempts = 1;
    }
    for (i = 0; i < attempts; i++) {
        coid = ipc_open(name);
        if (coid >= 0) {
            return coid;
        }
        if (i + 1 < attempts) {
            usleep(20000);
        }
    }
    return -1;
}

int ipc_close(int coid)
{
    if (coid < 0) {
        return -1;
    }
    return name_close(coid);
}

int ipc_send(int coid, const void *msg, int msg_len, void *reply, int reply_len)
{
    return MsgSend(coid, msg, msg_len, reply, reply_len);
}

int ipc_send_timeout(int coid, const void *msg, int msg_len, void *reply, int reply_len,
                     uint64_t timeout_ns)
{
#if defined(__QNXNTO__)
    uint64_t to = timeout_ns;
    if (timeout_ns > 0) {
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    }
    return MsgSend(coid, msg, msg_len, reply, reply_len);
#else
    return MsgSendTimeout(coid, msg, msg_len, reply, reply_len, timeout_ns);
#endif
}

int ipc_ping(int coid)
{
    simple_msg_t msg;
    simple_msg_t reply;
    memset(&msg, 0, sizeof(msg));
    memset(&reply, 0, sizeof(reply));
    msg.type = MSG_PING;
    if (ipc_send(coid, &msg, sizeof(msg), &reply, sizeof(reply)) < 0) {
        return -1;
    }
    return reply.arg0 == 1 ? 0 : -1;
}

int ipc_shutdown(int coid)
{
    simple_msg_t msg;
    simple_msg_t reply;
    memset(&msg, 0, sizeof(msg));
    memset(&reply, 0, sizeof(reply));
    msg.type = MSG_SHUTDOWN;
    return ipc_send(coid, &msg, sizeof(msg), &reply, sizeof(reply));
}
