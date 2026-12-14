/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Symbols only, so a shared header can mention them. The calls themselves
 * are compiled on QNX (see safety_arm_death_notices in src/safetyd/safetyd.c).
 * Linking this stub's functions on Linux is intentionally not provided.
 */
#ifndef INFUSAFE_LINUX_PROCMGR_H
#define INFUSAFE_LINUX_PROCMGR_H

#define PROCMGR_EVENT_PROCESS_DEATH 0x00000001u
#define PROCMGR_EVENT_DAEMON_DEATH  0x00000002u

#endif
