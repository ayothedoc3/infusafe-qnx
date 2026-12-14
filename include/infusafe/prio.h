/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#ifndef INFUSAFE_PRIO_H
#define INFUSAFE_PRIO_H

#include <pthread.h>

/* Best-effort SCHED_FIFO. Returns 0 on success. On Linux without
 * CAP_SYS_NICE this fails and the caller keeps SCHED_OTHER; the QNX
 * image is where the priority bands are the real mechanism. */
int infusafe_set_fifo(int priority);

/* Priority-inheriting mutex for in-process state shared by threads
 * that do not share a priority (control loop vs interlock vs I/O). */
int infusafe_mutex_init(pthread_mutex_t *mutex);

#endif /* INFUSAFE_PRIO_H */
