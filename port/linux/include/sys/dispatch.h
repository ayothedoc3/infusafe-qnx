/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Linux stand-in for name_attach / name_open. The pathname is published
 * as a Unix-domain socket under /tmp/infusafe/. QNX uses the real
 * <sys/dispatch.h> and the process manager namespace instead.
 */
#ifndef INFUSAFE_LINUX_DISPATCH_H
#define INFUSAFE_LINUX_DISPATCH_H

typedef struct dispatch_s dispatch_t;

typedef struct _name_attach {
    dispatch_t *dpp;
    int chid;
    int mntid;
    int zero[2];
} name_attach_t;

name_attach_t *name_attach(dispatch_t *dpp, const char *path, unsigned flags);
int name_detach(name_attach_t *attach, unsigned flags);
int name_open(const char *name, int flags);
int name_close(int coid);

#endif /* INFUSAFE_LINUX_DISPATCH_H */
