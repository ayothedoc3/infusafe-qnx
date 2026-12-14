/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Recomputes the SHA-256 hash chain of a black-box log. Exits 0 when
 * every record links to the previous hash and the sequence is intact.
 */
#include "infusafe/hashlog.h"

#include <stdio.h>

int main(int argc, char **argv)
{
    char err[200];
    const char *path = argc > 1 ? argv[1] : "/tmp/infusafe/blackbox.log";
    err[0] = '\0';
    if (hashlog_verify_file(path, err, sizeof(err)) != 0) {
        fprintf(stderr, "FAIL %s: %s\n", path, err[0] ? err : "verification failed");
        return 1;
    }
    printf("OK %s\n", path);
    return 0;
}
