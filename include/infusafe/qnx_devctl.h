/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * devctl commands for /dev/pump0. Linux pump clients use MsgSend with
 * the same structs and never include this header. Command numbers are
 * stable so a host-side devctl and the resource manager agree.
 *
 * SDP note: __DIOTF / _DCMD_MISC live in <devctl.h> and <sys/dcmd_all.h>.
 * If a particular QNX 8 drop moves _DCMD_MISC, keep the numeric class
 * (0x0d is the historical _DCMD_MISC) rather than inventing a new one.
 */
#ifndef INFUSAFE_QNX_DEVCTL_H
#define INFUSAFE_QNX_DEVCTL_H

#include "infusafe/protocol.h"

#include <devctl.h>
#include <sys/dcmd_all.h>

#define PUMP_DEVCTL_PROGRAM __DIOTF(_DCMD_MISC, 1, program_msg_t)
#define PUMP_DEVCTL_START   __DIOTF(_DCMD_MISC, 2, simple_msg_t)
#define PUMP_DEVCTL_STOP    __DIOTF(_DCMD_MISC, 3, simple_msg_t)
#define PUMP_DEVCTL_STATUS  __DIOF(_DCMD_MISC, 4, pump_status_t)
#define PUMP_DEVCTL_FAULT   __DIOTF(_DCMD_MISC, 5, simple_msg_t)
#define PUMP_DEVCTL_RESET   __DIOTF(_DCMD_MISC, 6, simple_msg_t)

#endif
