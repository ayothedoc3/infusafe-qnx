/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include "infusafe/hashlog.h"
#include "unit.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int hex_eq(const uint8_t raw[32], const char *hex)
{
    char got[65];
    sha256_hex(raw, got);
    return strcmp(got, hex) == 0;
}

static void flip_text(const char *path)
{
    FILE *fp = fopen(path, "r+");
    char line[512];
    long pos = 0;
    if (fp == NULL) {
        return;
    }
    if (fgets(line, sizeof(line), fp) == NULL) {
        fclose(fp);
        return;
    }
    pos = ftell(fp);
    if (fgets(line, sizeof(line), fp) == NULL) {
        fclose(fp);
        return;
    }
    /* Flip a payload character that is not part of the hex hashes. */
    if (strlen(line) > 80) {
        line[strlen(line) - 2] = (line[strlen(line) - 2] == 'A') ? 'B' : 'A';
        fseek(fp, pos, SEEK_SET);
        fputs(line, fp);
    }
    fclose(fp);
}

int main(void)
{
    uint8_t dig[32];
    hashlog_t *log;
    char err[128];
    const char *path = "/tmp/infusafe_hash_test.log";
    const char *empty = "/tmp/infusafe_hash_empty.log";
    FILE *fp;
    int rc;

    sha256("", 0, dig);
    CHECK("sha256_empty",
          hex_eq(dig, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    sha256("abc", 3, dig);
    CHECK("sha256_abc",
          hex_eq(dig, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    unlink(path);
    log = hashlog_open(path);
    CHECK("hashlog_open", log != NULL);
    if (log != NULL) {
        CHECK("append_1", hashlog_append(log, 1000, 3, 3, 1, "runaway") == 0);
        CHECK("append_2", hashlog_append(log, 2000, 3, 5, 1, "process death") == 0);
        CHECK("append_3", hashlog_append(log, 3000, 1, 9, 0, "dose rejected") == 0);
        hashlog_close(log);
    }
    rc = hashlog_verify_file(path, err, sizeof(err));
    CHECK("chain_verifies", rc == 0);

    flip_text(path);
    rc = hashlog_verify_file(path, err, sizeof(err));
    CHECK("tamper_detected", rc != 0);
    CHECK("tamper_message", strstr(err, "seq") != NULL);

    unlink(empty);
    fp = fopen(empty, "w");
    CHECK("empty_chain_file", fp != NULL);
    if (fp) {
        fputs("INFUSAFE_BLACKBOX_1\n", fp);
        fclose(fp);
    }
    CHECK("empty_chain_valid", hashlog_verify_file(empty, err, sizeof(err)) == 0);

    /* Drop the middle record and confirm the link breaks. */
    {
        FILE *in;
        FILE *out;
        char line[512];
        int n = 0;
        unlink("/tmp/infusafe_hash_gap.log");
        /* Rebuild a good chain then delete line 2 (first record). */
        unlink(path);
        log = hashlog_open(path);
        if (log) {
            hashlog_append(log, 1, 1, 1, 0, "a");
            hashlog_append(log, 2, 1, 1, 0, "b");
            hashlog_append(log, 3, 1, 1, 0, "c");
            hashlog_close(log);
        }
        in = fopen(path, "r");
        out = fopen("/tmp/infusafe_hash_gap.log", "w");
        if (in && out) {
            while (fgets(line, sizeof(line), in) != NULL) {
                if (n != 2) {
                    fputs(line, out);
                }
                n++;
            }
        }
        if (in) {
            fclose(in);
        }
        if (out) {
            fclose(out);
        }
        rc = hashlog_verify_file("/tmp/infusafe_hash_gap.log", err, sizeof(err));
        CHECK("deleted_record_detected", rc != 0);
    }

    CHECK("missing_file", hashlog_verify_file("/tmp/infusafe_no_such_log", err, sizeof(err)) != 0);
    unlink(path);
    unlink(empty);
    unlink("/tmp/infusafe_hash_gap.log");
    return unit_finish();
}
