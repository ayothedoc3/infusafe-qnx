/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Append-only black-box log. Each record's SHA-256 covers the previous
 * record's raw hash plus a canonical encoding of this record, so a
 * deleted, reordered, or edited line fails verification.
 */
#ifndef INFUSAFE_HASHLOG_H
#define INFUSAFE_HASHLOG_H

#include <stddef.h>
#include <stdint.h>

#define HASHLOG_HASH_LEN 32
#define HASHLOG_TEXT_MAX 180

typedef struct hashlog hashlog_t;

hashlog_t *hashlog_open(const char *path);
void hashlog_close(hashlog_t *log);
int hashlog_append(hashlog_t *log, uint64_t time_ns, int prio, int code,
                   unsigned flags, const char *text);
int hashlog_verify_file(const char *path, char *err, size_t errlen);

/* Exposed for the known-answer test. */
void sha256(const void *data, size_t len, uint8_t out[HASHLOG_HASH_LEN]);
void sha256_hex(const uint8_t in[HASHLOG_HASH_LEN], char out[65]);

#endif /* INFUSAFE_HASHLOG_H */
