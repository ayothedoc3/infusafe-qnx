/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include "unit.h"

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static int g_failed;
static int g_passed;

void unit_check(const char *name, int cond, const char *file, int line)
{
    const char *path = getenv("INFUSAFE_UNIT_JSONL");
    if (cond) {
        g_passed++;
        printf("PASS %s\n", name);
    } else {
        g_failed++;
        fprintf(stderr, "FAIL %s (%s:%d)\n", name, file, line);
    }
    if (path != NULL && path[0] != '\0') {
        char linebuf[256];
        int n = snprintf(linebuf, sizeof(linebuf),
                         "{\"name\":\"%s\",\"pass\":%s}\n",
                         name, cond ? "true" : "false");
        int fd;
        if (n > 0 && (size_t)n < sizeof(linebuf)) {
            fd = open(path, O_CREAT | O_WRONLY | O_APPEND, 0644);
            if (fd >= 0) {
                ssize_t w = write(fd, linebuf, (size_t)n);
                (void)w;
                close(fd);
            }
        }
    }
}

int unit_finish(void)
{
    printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
