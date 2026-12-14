/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Drug-library service. pumpd asks over MsgSend; the answer is a hard
 * block, a soft limit, or an acceptance. Confirmation cannot override
 * a hard limit. Runs at a lower priority than the control loop so a
 * library lookup cannot preempt a tick.
 */
#include "infusafe/dose.h"
#include "infusafe/limits.h"
#include "infusafe/prio.h"
#include "infusafe/protocol.h"

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(const char *argv0)
{
    fprintf(stderr, "usage: %s [-d drug_library.jsonl]\n", argv0);
}

int main(int argc, char **argv)
{
    const char *path = getenv("INFUSAFE_LIBRARY");
    drug_library_t lib;
    name_attach_t *att;
    int i;

    if (path == NULL || path[0] == '\0') {
        path = "data/drug_library.jsonl";
    }
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-d") == 0 && i + 1 < argc) {
            path = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (drug_library_load(&lib, path) != 0) {
        fprintf(stderr, "dersd: failed to load %s\n", path);
        return 1;
    }
    (void)infusafe_set_fifo(INFUSAFE_PRIO_DERS);
    att = name_attach(NULL, INFUSAFE_NAME_DERS, 0);
    if (att == NULL) {
        perror("dersd name_attach");
        return 1;
    }
    fprintf(stderr, "dersd: %d drugs from %s, name %s\n", lib.count, path, INFUSAFE_NAME_DERS);
    for (;;) {
        uint8_t buf[1024];
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, buf, (int)sizeof(buf), &info);
        uint16_t type = 0;
        if (rcvid <= 0) {
            continue;
        }
        memcpy(&type, buf, sizeof(type));
        if (type == MSG_DOSE_CHECK) {
            dose_check_msg_t msg;
            dose_result_t result;
            memset(&msg, 0, sizeof(msg));
            memset(&result, 0, sizeof(result));
            if (info.msglen > 0 && info.msglen < (int)sizeof(msg)) {
                MsgReply(rcvid, EINVAL, NULL, 0);
                continue;
            }
            memcpy(&msg, buf, sizeof(msg));
            dose_check(&lib, &msg.req, &result);
            MsgReply(rcvid, 0, &result, (int)sizeof(result));
        } else if (type == MSG_PING) {
            simple_msg_t reply;
            memset(&reply, 0, sizeof(reply));
            reply.arg0 = 1;
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
        } else if (type == MSG_SHUTDOWN) {
            simple_msg_t reply;
            memset(&reply, 0, sizeof(reply));
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
            fprintf(stderr, "dersd: shutdown\n");
            name_detach(att, 0);
            return 0;
        } else {
            MsgReply(rcvid, ENOSYS, NULL, 0);
        }
    }
}
