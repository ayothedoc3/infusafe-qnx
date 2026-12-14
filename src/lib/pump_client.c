/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * On QNX this is a devctl client of /dev/pump0. On Linux it is MsgSend
 * to the infusafe_pump name. The payloads are the same structs.
 */
#include "infusafe/pump_client.h"

#include "infusafe/ipc.h"
#include "infusafe/limits.h"

#include <stdio.h>
#include <string.h>

#if defined(__QNXNTO__)
#include "infusafe/qnx_devctl.h"
#include <fcntl.h>
#include <unistd.h>
static int g_fd = -1;
static int ensure_fd(void)
{
    if (g_fd >= 0) {
        return 0;
    }
    g_fd = open(INFUSAFE_DEV_PATH, O_RDWR);
    return g_fd >= 0 ? 0 : -1;
}
#endif

#if !defined(__QNXNTO__)
static int g_coid = -1;

static int ensure_coid(void)
{
    if (g_coid >= 0) {
        return 0;
    }
    g_coid = ipc_open_retry(INFUSAFE_NAME_PUMP, 100);
    return g_coid >= 0 ? 0 : -1;
}
#endif

void pump_client_drop(void)
{
#if defined(__QNXNTO__)
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
#else
    /* Intentional drop of a coid that is still open. Send failures on
     * Linux have already invalidated g_coid, so this does not double-close. */
    if (g_coid >= 0) {
        ipc_close(g_coid);
        g_coid = -1;
    }
#endif
}

static int transact(void *msg, int len)
{
#if defined(__QNXNTO__)
    int dcmd = 0;
    uint16_t type = 0;
    memcpy(&type, msg, sizeof(type));
    if (ensure_fd() != 0) {
        return -1;
    }
    switch (type) {
    case MSG_PUMP_PROGRAM: dcmd = PUMP_DEVCTL_PROGRAM; break;
    case MSG_PUMP_START: dcmd = PUMP_DEVCTL_START; break;
    case MSG_PUMP_STOP: dcmd = PUMP_DEVCTL_STOP; break;
    case MSG_PUMP_STATUS: dcmd = PUMP_DEVCTL_STATUS; break;
    case MSG_PUMP_FAULT: dcmd = PUMP_DEVCTL_FAULT; break;
    case MSG_PUMP_RESET: dcmd = PUMP_DEVCTL_RESET; break;
    default: return -1;
    }
    if (devctl(g_fd, dcmd, msg, (size_t)len, NULL) != 0) {
        pump_client_drop();
        return -1;
    }
    return 0;
#else
    if (ensure_coid() != 0) {
        return -1;
    }
    if (ipc_send(g_coid, msg, len, msg, len) < 0) {
        /* Shim closed the coid. */
        g_coid = -1;
        return -1;
    }
    return 0;
#endif
}

int pump_client_program(const dose_request_t *req, dose_result_t *res)
{
    program_msg_t msg;
    if (req == NULL || res == NULL) {
        return -1;
    }
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_PUMP_PROGRAM;
    msg.req = *req;
    if (transact(&msg, (int)sizeof(msg)) != 0) {
        return -1;
    }
    *res = msg.result;
    return 0;
}

int pump_client_start(char *err, size_t errlen)
{
    simple_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_PUMP_START;
    if (transact(&msg, (int)sizeof(msg)) != 0) {
        return -1;
    }
    if (err != NULL && errlen > 0) {
        size_t n = strlen(msg.text);
        if (n >= errlen) {
            n = errlen - 1;
        }
        memcpy(err, msg.text, n);
        err[n] = '\0';
    }
    return msg.arg0 == 0 ? 0 : -1;
}

int pump_client_stop(void)
{
    simple_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_PUMP_STOP;
    return transact(&msg, (int)sizeof(msg));
}

int pump_client_status(pump_status_t *status)
{
    simple_msg_t req;
    status_msg_t msg;
    if (status == NULL) {
        return -1;
    }
    /* Status reply is a different struct than the request. Do not use
     * the in-place transact helper, which expects one buffer. */
    memset(&req, 0, sizeof(req));
    memset(&msg, 0, sizeof(msg));
    req.type = MSG_PUMP_STATUS;
#if defined(__QNXNTO__)
    {
        pump_status_t st;
        memset(&st, 0, sizeof(st));
        if (ensure_fd() != 0) {
            return -1;
        }
        if (devctl(g_fd, PUMP_DEVCTL_STATUS, &st, sizeof(st), NULL) != 0) {
            pump_client_drop();
            return -1;
        }
        *status = st;
        return 0;
    }
#else
    if (ensure_coid() != 0) {
        return -1;
    }
    if (ipc_send(g_coid, &req, (int)sizeof(req), &msg, (int)sizeof(msg)) < 0) {
        g_coid = -1;
        return -1;
    }
    *status = msg.status;
    return 0;
#endif
}

int pump_client_fault(int fault, double arg)
{
    simple_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_PUMP_FAULT;
    msg.arg0 = fault;
    msg.argd = arg;
    return transact(&msg, (int)sizeof(msg));
}

int pump_client_reset(void)
{
    simple_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_PUMP_RESET;
    return transact(&msg, (int)sizeof(msg));
}
