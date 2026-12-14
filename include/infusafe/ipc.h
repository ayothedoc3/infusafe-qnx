/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Small helpers over name_open / MsgSend. On QNX these are the real
 * Neutrino calls. On Linux they hit port/linux.
 */
#ifndef INFUSAFE_IPC_H
#define INFUSAFE_IPC_H

#include <stdint.h>

int ipc_open(const char *name);
int ipc_open_retry(const char *name, int attempts);
int ipc_close(int coid);
int ipc_send(int coid, const void *msg, int msg_len, void *reply, int reply_len);
int ipc_send_timeout(int coid, const void *msg, int msg_len, void *reply, int reply_len,
                     uint64_t timeout_ns);
int ipc_ping(int coid);
int ipc_shutdown(int coid);

#endif
