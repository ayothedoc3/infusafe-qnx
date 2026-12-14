/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Drug-library dose-error reduction. Hard limits cannot be confirmed
 * away. Soft limits require an explicit clinician confirmation flag.
 * Limits are a teaching profile for a general acute-care pump, not a
 * hospital protocol and not a clearance to infuse.
 */
#include "infusafe/dose.h"
#include "infusafe/limits.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *dose_status_str(int status)
{
    switch (status) {
    case DOSE_OK: return "ok";
    case DOSE_SOFT_LIMIT: return "soft_limit";
    case DOSE_HARD_LIMIT: return "hard_limit";
    case DOSE_UNKNOWN_DRUG: return "unknown_drug";
    case DOSE_BAD_INPUT: return "bad_input";
    case DOSE_CONC_LIMIT: return "concentration_limit";
    case DOSE_VTBI_LIMIT: return "vtbi_limit";
    case DOSE_NEEDS_WEIGHT: return "needs_weight";
    default: return "unknown_status";
    }
}

static int basis_from_str(const char *s)
{
    if (strcmp(s, "hour") == 0) {
        return DOSE_BASIS_HOUR;
    }
    if (strcmp(s, "min") == 0) {
        return DOSE_BASIS_MIN;
    }
    if (strcmp(s, "kg_hour") == 0) {
        return DOSE_BASIS_KG_HOUR;
    }
    if (strcmp(s, "kg_min") == 0) {
        return DOSE_BASIS_KG_MIN;
    }
    return -1;
}

static int weight_based(int basis)
{
    return basis == DOSE_BASIS_KG_HOUR || basis == DOSE_BASIS_KG_MIN;
}

/* Locate "key" as a JSON object key and return a pointer to the value. */
static const char *json_value(const char *line, const char *key)
{
    size_t klen = strlen(key);
    const char *p = line;
    int in_str = 0;
    int esc = 0;

    while (*p) {
        if (in_str) {
            if (esc) {
                esc = 0;
            } else if (*p == '\\') {
                esc = 1;
            } else if (*p == '"') {
                in_str = 0;
            }
            p++;
            continue;
        }
        if (*p == '"') {
            if (strncmp(p + 1, key, klen) == 0 && p[1 + klen] == '"') {
                const char *v = p + 2 + klen;
                while (*v == ' ' || *v == '\t') {
                    v++;
                }
                if (*v != ':') {
                    return NULL;
                }
                v++;
                while (*v == ' ' || *v == '\t') {
                    v++;
                }
                return v;
            }
            in_str = 1;
        }
        p++;
    }
    return NULL;
}

static int json_copy_string(const char *value, char *out, size_t outlen)
{
    size_t n = 0;
    if (value == NULL || *value != '"') {
        return -1;
    }
    value++;
    while (*value && *value != '"') {
        char c = *value++;
        if (c == '\\' && *value) {
            char e = *value++;
            if (e == 'n') {
                c = '\n';
            } else if (e == 't') {
                c = '\t';
            } else {
                c = e;
            }
        }
        if (n + 1 < outlen) {
            out[n++] = c;
        }
    }
    if (*value != '"') {
        return -1;
    }
    out[n] = '\0';
    return 0;
}

static int json_get_string(const char *line, const char *key, char *out, size_t outlen)
{
    return json_copy_string(json_value(line, key), out, outlen);
}

static int json_get_number(const char *line, const char *key, double *out)
{
    const char *v = json_value(line, key);
    char *end = NULL;
    double x;
    if (v == NULL) {
        return -1;
    }
    x = strtod(v, &end);
    if (end == v) {
        return -1;
    }
    *out = x;
    return 0;
}

static int copy_trunc(char *dst, size_t dstlen, const char *src)
{
    size_t i;
    if (dstlen == 0) {
        return -1;
    }
    for (i = 0; i + 1 < dstlen && src[i] != '\0'; i++) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
    return src[i] == '\0' ? 0 : -1;
}

static int parse_drug_line(const char *line, drug_entry_t *drug)
{
    char basis[24];
    double high_alert = 0.0;
    memset(drug, 0, sizeof(*drug));
    memset(basis, 0, sizeof(basis));
    if (json_get_string(line, "id", drug->id, sizeof(drug->id)) != 0 || drug->id[0] == '\0') {
        return -1;
    }
    if (json_get_string(line, "name", drug->name, sizeof(drug->name)) != 0) {
        return -1;
    }
    if (json_get_string(line, "rate_units", drug->rate_units, sizeof(drug->rate_units)) != 0) {
        return -1;
    }
    if (json_get_string(line, "conc_units", drug->conc_units, sizeof(drug->conc_units)) != 0) {
        return -1;
    }
    if (json_get_string(line, "basis", basis, sizeof(basis)) != 0) {
        return -1;
    }
    drug->basis = basis_from_str(basis);
    if (drug->basis < 0) {
        return -1;
    }
    if (json_get_number(line, "soft_max", &drug->soft_max) != 0 ||
        json_get_number(line, "hard_max", &drug->hard_max) != 0 ||
        json_get_number(line, "conc_min", &drug->conc_min) != 0 ||
        json_get_number(line, "conc_max", &drug->conc_max) != 0 ||
        json_get_number(line, "vtbi_hard_max_ml", &drug->vtbi_hard_max_ml) != 0) {
        return -1;
    }
    if (json_get_number(line, "high_alert", &high_alert) == 0) {
        drug->high_alert = high_alert != 0.0;
    }
    if (json_get_string(line, "note", drug->note, sizeof(drug->note)) != 0) {
        drug->note[0] = '\0';
    }
    if (!(drug->soft_max > 0.0) || !(drug->hard_max >= drug->soft_max)) {
        return -1;
    }
    if (!(drug->conc_max >= drug->conc_min) || !(drug->conc_max > 0.0)) {
        return -1;
    }
    return 0;
}

int drug_library_load(drug_library_t *lib, const char *path)
{
    FILE *fp;
    char line[1024];
    if (lib == NULL || path == NULL) {
        return -1;
    }
    memset(lib, 0, sizeof(*lib));
    fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        drug_entry_t drug;
        char *p = line;
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0' || *p == '#') {
            continue;
        }
        if (parse_drug_line(p, &drug) != 0) {
            fclose(fp);
            return -1;
        }
        if (drug_library_find(lib, drug.id) != NULL) {
            fclose(fp);
            return -1;
        }
        if (lib->count >= DRUG_LIB_MAX) {
            fclose(fp);
            return -1;
        }
        lib->drugs[lib->count++] = drug;
    }
    fclose(fp);
    return lib->count > 0 ? 0 : -1;
}

const drug_entry_t *drug_library_find(const drug_library_t *lib, const char *id)
{
    int i;
    if (lib == NULL || id == NULL) {
        return NULL;
    }
    for (i = 0; i < lib->count; i++) {
        if (strcmp(lib->drugs[i].id, id) == 0) {
            return &lib->drugs[i];
        }
    }
    return NULL;
}

static int finite_nonneg(double x)
{
    return isfinite(x) && x >= 0.0;
}

static void set_reason(dose_result_t *out, const char *text)
{
    copy_trunc(out->reason, sizeof(out->reason), text);
}

static int compute_ml_h(const drug_entry_t *drug, const dose_request_t *req, double *ml_h)
{
    double clinical_per_h;
    switch (drug->basis) {
    case DOSE_BASIS_HOUR:
        clinical_per_h = req->rate;
        break;
    case DOSE_BASIS_MIN:
        clinical_per_h = req->rate * 60.0;
        break;
    case DOSE_BASIS_KG_HOUR:
        clinical_per_h = req->rate * req->weight_kg;
        break;
    case DOSE_BASIS_KG_MIN:
        clinical_per_h = req->rate * req->weight_kg * 60.0;
        break;
    default:
        return -1;
    }
    if (!(req->concentration > 0.0) || !isfinite(clinical_per_h)) {
        return -1;
    }
    *ml_h = clinical_per_h / req->concentration;
    return isfinite(*ml_h) ? 0 : -1;
}

int dose_check(const drug_library_t *lib, const dose_request_t *req, dose_result_t *out)
{
    const drug_entry_t *drug;
    double ml_h = 0.0;
    char buf[INFUSAFE_TEXT_LEN];

    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    if (lib == NULL || req == NULL) {
        out->status = DOSE_BAD_INPUT;
        set_reason(out, "missing request");
        return 0;
    }
    if (req->drug_id[0] == '\0') {
        out->status = DOSE_BAD_INPUT;
        set_reason(out, "drug id is empty");
        return 0;
    }
    if (!finite_nonneg(req->concentration) || !finite_nonneg(req->rate) ||
        !finite_nonneg(req->vtbi_ml) || !finite_nonneg(req->weight_kg)) {
        out->status = DOSE_BAD_INPUT;
        set_reason(out, "rate, concentration, VTBI, and weight must be finite and non-negative");
        return 0;
    }
    if (!(req->rate > 0.0) || !(req->concentration > 0.0) || !(req->vtbi_ml > 0.0)) {
        out->status = DOSE_BAD_INPUT;
        set_reason(out, "rate, concentration, and VTBI must be greater than zero");
        return 0;
    }

    drug = drug_library_find(lib, req->drug_id);
    if (drug == NULL) {
        out->status = DOSE_UNKNOWN_DRUG;
        snprintf(buf, sizeof(buf), "no library entry for '%s'", req->drug_id);
        set_reason(out, buf);
        return 0;
    }
    out->soft_max = drug->soft_max;
    out->hard_max = drug->hard_max;

    if (weight_based(drug->basis) && !(req->weight_kg > 0.0)) {
        out->status = DOSE_NEEDS_WEIGHT;
        set_reason(out, "weight-based drug requires patient weight in kilograms");
        return 0;
    }
    if (req->concentration < drug->conc_min || req->concentration > drug->conc_max) {
        out->status = DOSE_CONC_LIMIT;
        snprintf(buf, sizeof(buf),
                 "concentration %.4g %s is outside %.4g..%.4g (hard block, not confirmable)",
                 req->concentration, drug->conc_units, drug->conc_min, drug->conc_max);
        set_reason(out, buf);
        return 0;
    }
    if (req->vtbi_ml > drug->vtbi_hard_max_ml) {
        out->status = DOSE_VTBI_LIMIT;
        snprintf(buf, sizeof(buf), "VTBI %.4g mL exceeds hard maximum %.4g mL",
                 req->vtbi_ml, drug->vtbi_hard_max_ml);
        set_reason(out, buf);
        return 0;
    }
    if (req->rate > drug->hard_max) {
        out->status = DOSE_HARD_LIMIT;
        snprintf(buf, sizeof(buf),
                 "rate %.4g %s exceeds hard maximum %.4g (10x-class errors are blocked here)",
                 req->rate, drug->rate_units, drug->hard_max);
        set_reason(out, buf);
        return 0;
    }
    if (compute_ml_h(drug, req, &ml_h) != 0) {
        out->status = DOSE_BAD_INPUT;
        set_reason(out, "could not convert the programmed rate to mL/h");
        return 0;
    }
    if (ml_h > INFUSAFE_PUMP_MAX_ML_H) {
        out->status = DOSE_HARD_LIMIT;
        snprintf(buf, sizeof(buf),
                 "computed %.4g mL/h exceeds the pump mechanical maximum %.4g mL/h",
                 ml_h, INFUSAFE_PUMP_MAX_ML_H);
        set_reason(out, buf);
        return 0;
    }
    if (req->rate > drug->soft_max && !req->confirm_soft) {
        out->status = DOSE_SOFT_LIMIT;
        out->commanded_ml_h = 0.0;
        snprintf(buf, sizeof(buf),
                 "rate %.4g %s exceeds soft maximum %.4g; confirmation required",
                 req->rate, drug->rate_units, drug->soft_max);
        set_reason(out, buf);
        return 0;
    }

    out->status = DOSE_OK;
    out->commanded_ml_h = ml_h;
    if (req->rate > drug->soft_max) {
        snprintf(buf, sizeof(buf),
                 "accepted with soft-limit confirmation: %.4g %s (%.4g mL/h)",
                 req->rate, drug->rate_units, ml_h);
    } else {
        snprintf(buf, sizeof(buf), "accepted: %.4g %s (%.4g mL/h)",
                 req->rate, drug->rate_units, ml_h);
    }
    set_reason(out, buf);
    return 0;
}
