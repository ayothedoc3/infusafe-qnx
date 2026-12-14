/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 */
#ifndef INFUSAFE_DOSE_H
#define INFUSAFE_DOSE_H

#include "infusafe/protocol.h"

#include <stddef.h>

enum {
    DOSE_OK = 0,
    DOSE_SOFT_LIMIT = 1,
    DOSE_HARD_LIMIT = 2,
    DOSE_UNKNOWN_DRUG = 3,
    DOSE_BAD_INPUT = 4,
    DOSE_CONC_LIMIT = 5,
    DOSE_VTBI_LIMIT = 6,
    DOSE_NEEDS_WEIGHT = 7
};

enum {
    DOSE_BASIS_HOUR = 0,
    DOSE_BASIS_MIN,
    DOSE_BASIS_KG_HOUR,
    DOSE_BASIS_KG_MIN
};

#define DRUG_LIB_MAX 32

typedef struct drug_entry {
    char id[INFUSAFE_ID_LEN];
    char name[64];
    char rate_units[24];
    char conc_units[24];
    int basis;
    double soft_max;
    double hard_max;
    double conc_min;
    double conc_max;
    double vtbi_hard_max_ml;
    int high_alert;
    char note[180];
} drug_entry_t;

typedef struct drug_library {
    drug_entry_t drugs[DRUG_LIB_MAX];
    int count;
} drug_library_t;

int drug_library_load(drug_library_t *lib, const char *path);
const drug_entry_t *drug_library_find(const drug_library_t *lib, const char *id);
int dose_check(const drug_library_t *lib, const dose_request_t *req, dose_result_t *out);
const char *dose_status_str(int status);

#endif /* INFUSAFE_DOSE_H */
