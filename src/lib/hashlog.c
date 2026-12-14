/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#include "infusafe/hashlog.h"
#include "infusafe/prio.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct hashlog {
    FILE *fp;
    uint32_t seq;
    uint8_t prev[HASHLOG_HASH_LEN];
    pthread_mutex_t mu;
};

static void sanitize(char *dst, size_t dstlen, const char *src)
{
    size_t i = 0;
    if (dstlen == 0) {
        return;
    }
    if (src != NULL) {
        for (; src[i] != '\0' && i + 1 < dstlen; i++) {
            char c = src[i];
            if (c == '\n' || c == '\r' || c == '|') {
                c = ' ';
            }
            dst[i] = c;
        }
    }
    dst[i] = '\0';
}

static void set_err(char *err, size_t errlen, const char *msg)
{
    size_t n;
    if (err == NULL || errlen == 0 || msg == NULL) {
        return;
    }
    n = strlen(msg);
    if (n >= errlen) {
        n = errlen - 1;
    }
    memcpy(err, msg, n);
    err[n] = '\0';
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int parse_hex(const char *s, uint8_t out[HASHLOG_HASH_LEN])
{
    int i;
    for (i = 0; i < HASHLOG_HASH_LEN; i++) {
        int hi = hex_nibble(s[i * 2]);
        int lo = hex_nibble(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    if (s[64] != '\0') {
        return -1;
    }
    return 0;
}

static void canonical(char *dst, size_t dstlen, uint32_t seq, uint64_t time_ns,
                      int prio, int code, unsigned flags, const char *text)
{
    int n = snprintf(dst, dstlen, "%u|%llu|%d|%d|%u|%s\n",
                     seq, (unsigned long long)time_ns, prio, code, flags,
                     text != NULL ? text : "");
    if (n < 0 || (size_t)n >= dstlen) {
        dst[dstlen - 1] = '\0';
    }
}

hashlog_t *hashlog_open(const char *path)
{
    hashlog_t *log;
    FILE *fp;
    if (path == NULL) {
        return NULL;
    }
    fp = fopen(path, "a+");
    if (fp == NULL) {
        return NULL;
    }
    log = (hashlog_t *)calloc(1, sizeof(*log));
    if (log == NULL) {
        fclose(fp);
        return NULL;
    }
    log->fp = fp;
    if (infusafe_mutex_init(&log->mu) != 0) {
        fclose(fp);
        free(log);
        return NULL;
    }
    rewind(fp);
    /* If the file is empty, write the magic. If it already has records,
     * verification (not open) is the integrity check; we still append. */
    if (fgetc(fp) == EOF) {
        fputs("INFUSAFE_BLACKBOX_1\n", fp);
        fflush(fp);
    }
    /* Restarting a process continues the file but starts a new chain
     * segment only if the file was empty. An existing file is read so
     * the next hash links to the last record. */
    rewind(fp);
    {
        char line[512];
        if (fgets(line, sizeof(line), fp) == NULL) {
            pthread_mutex_destroy(&log->mu);
            fclose(fp);
            free(log);
            return NULL;
        }
        while (fgets(line, sizeof(line), fp) != NULL) {
            unsigned seq = 0;
            char prev_hex[65];
            char hash_hex[65];
            unsigned long long time_ns = 0;
            int prio = 0;
            int code = 0;
            unsigned flags = 0;
            uint8_t hash[HASHLOG_HASH_LEN];
            if (sscanf(line, "%u %64s %64s %llu %d %d %u",
                       &seq, prev_hex, hash_hex, &time_ns, &prio, &code, &flags) != 7) {
                continue;
            }
            if (parse_hex(hash_hex, hash) == 0) {
                memcpy(log->prev, hash, HASHLOG_HASH_LEN);
                log->seq = seq;
            }
        }
        clearerr(fp);
    }
    return log;
}

void hashlog_close(hashlog_t *log)
{
    if (log == NULL) {
        return;
    }
    pthread_mutex_lock(&log->mu);
    if (log->fp != NULL) {
        fflush(log->fp);
        fclose(log->fp);
        log->fp = NULL;
    }
    pthread_mutex_unlock(&log->mu);
    pthread_mutex_destroy(&log->mu);
    free(log);
}

int hashlog_append(hashlog_t *log, uint64_t time_ns, int prio, int code,
                   unsigned flags, const char *text)
{
    char clean[HASHLOG_TEXT_MAX];
    char canon[256];
    uint8_t material[HASHLOG_HASH_LEN + 256];
    uint8_t hash[HASHLOG_HASH_LEN];
    char prev_hex[65];
    char hash_hex[65];
    size_t clen;
    uint32_t seq;

    if (log == NULL || log->fp == NULL) {
        return -1;
    }
    sanitize(clean, sizeof(clean), text);
    pthread_mutex_lock(&log->mu);
    seq = log->seq + 1u;
    canonical(canon, sizeof(canon), seq, time_ns, prio, code, flags, clean);
    clen = strlen(canon);
    memcpy(material, log->prev, HASHLOG_HASH_LEN);
    memcpy(material + HASHLOG_HASH_LEN, canon, clen);
    sha256(material, HASHLOG_HASH_LEN + clen, hash);
    sha256_hex(log->prev, prev_hex);
    sha256_hex(hash, hash_hex);
    if (fprintf(log->fp, "%u %s %s %llu %d %d %u %s\n",
                seq, prev_hex, hash_hex, (unsigned long long)time_ns,
                prio, code, flags, clean) < 0) {
        pthread_mutex_unlock(&log->mu);
        return -1;
    }
    fflush(log->fp);
    memcpy(log->prev, hash, HASHLOG_HASH_LEN);
    log->seq = seq;
    pthread_mutex_unlock(&log->mu);
    return 0;
}

int hashlog_verify_file(const char *path, char *err, size_t errlen)
{
    FILE *fp;
    char line[512];
    uint8_t prev[HASHLOG_HASH_LEN];
    uint32_t expect_seq = 1;

    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (path == NULL) {
        return -1;
    }
    fp = fopen(path, "r");
    if (fp == NULL) {
        if (err != NULL && errlen > 0) {
            char tmp[160];
            snprintf(tmp, sizeof(tmp), "cannot open %.*s", (int)(sizeof(tmp) - 16), path);
            set_err(err, errlen, tmp);
        }
        return -1;
    }
    if (fgets(line, sizeof(line), fp) == NULL ||
        strncmp(line, "INFUSAFE_BLACKBOX_1", 19) != 0) {
        fclose(fp);
        if (err != NULL && errlen > 0) {
            set_err(err, errlen, "missing black-box magic");
        }
        return -1;
    }
    memset(prev, 0, sizeof(prev));
    while (fgets(line, sizeof(line), fp) != NULL) {
        unsigned seq = 0;
        char prev_hex[65];
        char hash_hex[65];
        unsigned long long time_ns = 0;
        int prio = 0;
        int code = 0;
        unsigned flags = 0;
        int consumed = 0;
        char text[HASHLOG_TEXT_MAX];
        char canon[256];
        uint8_t material[HASHLOG_HASH_LEN + 256];
        uint8_t got_prev[HASHLOG_HASH_LEN];
        uint8_t got_hash[HASHLOG_HASH_LEN];
        uint8_t calc[HASHLOG_HASH_LEN];
        size_t clen;
        char *nl;

        if (line[0] == '\n' || line[0] == '\0') {
            continue;
        }
        if (sscanf(line, "%u %64s %64s %llu %d %d %u %n",
                   &seq, prev_hex, hash_hex, &time_ns, &prio, &code, &flags,
                   &consumed) < 7) {
            fclose(fp);
            if (err != NULL && errlen > 0) {
                set_err(err, errlen, "malformed record");
            }
            return -1;
        }
        if (parse_hex(prev_hex, got_prev) != 0 || parse_hex(hash_hex, got_hash) != 0) {
            fclose(fp);
            if (err != NULL && errlen > 0) {
                {
                    char tmp[64];
                    snprintf(tmp, sizeof(tmp), "bad hash encoding at seq %u", seq);
                    set_err(err, errlen, tmp);
                }
            }
            return -1;
        }
        text[0] = '\0';
        if (consumed > 0 && line[consumed] != '\0') {
            size_t n;
            const char *t = line + consumed;
            n = strlen(t);
            while (n > 0 && (t[n - 1] == '\n' || t[n - 1] == '\r')) {
                n--;
            }
            if (n >= sizeof(text)) {
                n = sizeof(text) - 1;
            }
            memcpy(text, t, n);
            text[n] = '\0';
        }
        nl = strchr(text, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        if (seq != expect_seq) {
            fclose(fp);
            if (err != NULL && errlen > 0) {
                {
                    char tmp[80];
                    snprintf(tmp, sizeof(tmp), "sequence break: got %u expected %u", seq, expect_seq);
                    set_err(err, errlen, tmp);
                }
            }
            return -1;
        }
        if (memcmp(got_prev, prev, HASHLOG_HASH_LEN) != 0) {
            fclose(fp);
            if (err != NULL && errlen > 0) {
                {
                    char tmp[64];
                    snprintf(tmp, sizeof(tmp), "prev-hash link broken at seq %u", seq);
                    set_err(err, errlen, tmp);
                }
            }
            return -1;
        }
        canonical(canon, sizeof(canon), seq, (uint64_t)time_ns, prio, code, flags, text);
        clen = strlen(canon);
        memcpy(material, prev, HASHLOG_HASH_LEN);
        memcpy(material + HASHLOG_HASH_LEN, canon, clen);
        sha256(material, HASHLOG_HASH_LEN + clen, calc);
        if (memcmp(calc, got_hash, HASHLOG_HASH_LEN) != 0) {
            fclose(fp);
            if (err != NULL && errlen > 0) {
                {
                    char tmp[80];
                    snprintf(tmp, sizeof(tmp), "hash mismatch at seq %u (record was modified)", seq);
                    set_err(err, errlen, tmp);
                }
            }
            return -1;
        }
        memcpy(prev, got_hash, HASHLOG_HASH_LEN);
        expect_seq++;
    }
    fclose(fp);
    if (expect_seq == 1) {
        /* Magic only. An empty chain is valid. */
        return 0;
    }
    return 0;
}
