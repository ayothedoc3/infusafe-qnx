/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Linux stand-in for the subset of <sys/neutrino.h> that InfuSafe calls.
 * The QNX build does not use this header. Channels are Unix sockets;
 * a self-connection delivers pulses in-process. Numeric values of the
 * _NTO_CHF_* flags do not need to match QNX: they never leave the host.
 */
#ifndef INFUSAFE_LINUX_NEUTRINO_H
#define INFUSAFE_LINUX_NEUTRINO_H

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

#define _NTO_CHF_FIXED_PRIORITY   0x0001u
#define _NTO_CHF_UNBLOCK          0x0002u
#define _NTO_CHF_DISCONNECT       0x0004u
#define _NTO_CHF_COID_DISCONNECT  0x0008u
#define _NTO_CHF_PRIVATE          0x0010u

#define _NTO_SIDE_CHANNEL         0x40000000u
#define _NTO_COF_CLOEXEC          0x0001

#define _PULSE_CODE_UNBLOCK       (-32)
#define _PULSE_CODE_DISCONNECT    (-33)
#define _PULSE_CODE_THREADDEATH   (-34)
#define _PULSE_CODE_COIDDEATH     (-35)
#define _PULSE_CODE_MINAVAIL      0
#define _PULSE_CODE_MAXAVAIL      127
#define _PULSE_TYPE               0

#define SIGEV_PULSE_PRIO_INHERIT  (-1)

#define ND_LOCAL_NODE             0

struct _pulse {
    uint16_t type;
    uint16_t subtype;
    int8_t code;
    uint8_t zero[3];
    union sigval value;
    int32_t scoid;
};

struct _msg_info {
    int nd;
    int srcnd;
    pid_t pid;
    int32_t tid;
    int32_t chid;
    int32_t scoid;
    int32_t coid;
    int32_t msglen;
    int32_t srcmsglen;
    int32_t dstmsglen;
    int16_t priority;
    int16_t flags;
};

/* Monotonic nanoseconds. On QNX, ClockCycles is the cycle counter and
 * infusafe_cycles_per_sec() converts it. Here one "cycle" is one ns. */
static inline uint64_t ClockCycles(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int ChannelCreate(unsigned flags);
int ChannelDestroy(int chid);
int ConnectAttach(uint32_t nd, pid_t pid, int chid, unsigned index, int flags);
int ConnectDetach(int coid);

int MsgSend(int coid, const void *smsg, int sbytes, void *rmsg, int rbytes);
int MsgSendTimeout(int coid, const void *smsg, int sbytes, void *rmsg, int rbytes,
                   uint64_t timeout_ns);
int MsgSendPulse(int coid, int priority, int code, int value);
int MsgReceive(int chid, void *msg, int bytes, struct _msg_info *info);
int MsgReceivePulse(int chid, void *pulse, int bytes, struct _msg_info *info);
int MsgReply(int rcvid, int status, const void *msg, int bytes);

#endif /* INFUSAFE_LINUX_NEUTRINO_H */
