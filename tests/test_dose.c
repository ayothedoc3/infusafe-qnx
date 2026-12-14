/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#include "infusafe/dose.h"
#include "unit.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static dose_request_t req(const char *id, double conc, double rate, double vtbi,
                          double weight, int confirm)
{
    dose_request_t r;
    memset(&r, 0, sizeof(r));
    snprintf(r.drug_id, sizeof(r.drug_id), "%s", id);
    r.concentration = conc;
    r.rate = rate;
    r.vtbi_ml = vtbi;
    r.weight_kg = weight;
    r.confirm_soft = confirm;
    return r;
}

static int near(double a, double b)
{
    double d = a - b;
    if (d < 0) {
        d = -d;
    }
    return d < 1e-6;
}

int main(void)
{
    drug_library_t lib;
    dose_result_t out;
    dose_request_t r;
    const char *path = getenv("INFUSAFE_LIBRARY");
    FILE *fp;
    char tmp[] = "/tmp/infusafe_dose_XXXXXX";
    int fd;

    if (path == NULL) {
        path = "data/drug_library.jsonl";
    }
    CHECK("library_loads", drug_library_load(&lib, path) == 0);
    CHECK("library_has_insulin", drug_library_find(&lib, "insulin_regular") != NULL);
    CHECK("library_has_kcl", drug_library_find(&lib, "kcl") != NULL);
    CHECK("library_eleven_entries", lib.count == 11);

    r = req("insulin_regular", 1.0, 5.0, 20.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("insulin_5_units_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 5.0));

    r = req("insulin_regular", 1.0, 20.0, 20.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("insulin_20_soft_limit", out.status == DOSE_SOFT_LIMIT && out.commanded_ml_h == 0.0);

    r = req("insulin_regular", 1.0, 20.0, 20.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("insulin_20_confirmed", out.status == DOSE_OK && near(out.commanded_ml_h, 20.0));

    r = req("insulin_regular", 1.0, 50.0, 20.0, 70.0, 1);
    dose_check(&lib, &r, &out);
    CHECK("insulin_50_units_hard_block", out.status == DOSE_HARD_LIMIT);

    r = req("insulin_regular", 100.0, 5.0, 20.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("insulin_u100_concentration_block", out.status == DOSE_CONC_LIMIT);

    r = req("insulin_regular", 1.0, 5.0, 80.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("insulin_vtbi_hard_block", out.status == DOSE_VTBI_LIMIT);

    r = req("kcl", 2.0, 10.0, 50.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("kcl_concentrate_hard_block", out.status == DOSE_CONC_LIMIT);

    r = req("kcl", 0.04, 8.0, 100.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("kcl_8_meq_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 200.0));

    r = req("kcl", 0.04, 15.0, 100.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("kcl_15_meq_soft_limit", out.status == DOSE_SOFT_LIMIT);

    r = req("kcl", 0.04, 40.0, 100.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("kcl_40_meq_hard_block", out.status == DOSE_HARD_LIMIT);

    r = req("heparin", 100.0, 1000.0, 50.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("heparin_1000_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 10.0));

    r = req("heparin", 100.0, 2000.0, 50.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("heparin_2000_soft_limit", out.status == DOSE_SOFT_LIMIT);

    r = req("heparin", 100.0, 10000.0, 50.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("heparin_10000_hard_block", out.status == DOSE_HARD_LIMIT);

    r = req("heparin_kg", 100.0, 18.0, 50.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("heparin_kg_needs_weight", out.status == DOSE_NEEDS_WEIGHT);

    r = req("heparin_kg", 100.0, 18.0, 50.0, 80.0, 0);
    dose_check(&lib, &r, &out);
    CHECK("heparin_kg_18_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 14.4));

    r = req("norepinephrine", 16.0, 0.1, 50.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("norepi_needs_weight", out.status == DOSE_NEEDS_WEIGHT);

    r = req("norepinephrine", 16.0, 0.1, 50.0, 70.0, 0);
    dose_check(&lib, &r, &out);
    CHECK("norepi_0_1_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 26.25));

    r = req("norepinephrine", 16.0, 5.0, 50.0, 70.0, 1);
    dose_check(&lib, &r, &out);
    CHECK("norepi_5_hard_block", out.status == DOSE_HARD_LIMIT);

    r = req("oxytocin", 20.0, 6.0, 500.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("oxytocin_6_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 18.0));

    r = req("oxytocin", 20.0, 30.0, 500.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("oxytocin_30_soft_limit", out.status == DOSE_SOFT_LIMIT);

    r = req("oxytocin", 20.0, 50.0, 500.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("oxytocin_50_hard_block", out.status == DOSE_HARD_LIMIT);

    r = req("magnesium_sulfate", 0.5, 1.0, 100.0, 0, 1);
    dose_check(&lib, &r, &out);
    CHECK("magnesium_undiluted_block", out.status == DOSE_CONC_LIMIT);

    r = req("magnesium_sulfate", 0.04, 1.5, 100.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("magnesium_1_5_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 37.5));

    r = req("propofol", 10.0, 2.0, 50.0, 70.0, 0);
    dose_check(&lib, &r, &out);
    CHECK("propofol_2_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 14.0));

    r = req("propofol", 10.0, 20.0, 50.0, 70.0, 1);
    dose_check(&lib, &r, &out);
    CHECK("propofol_20_hard_block", out.status == DOSE_HARD_LIMIT);

    r = req("dopamine", 1600.0, 5.0, 100.0, 70.0, 0);
    dose_check(&lib, &r, &out);
    CHECK("dopamine_5_accepted", out.status == DOSE_OK && near(out.commanded_ml_h, 13.125));

    r = req("not_a_drug", 1.0, 1.0, 10.0, 70.0, 1);
    dose_check(&lib, &r, &out);
    CHECK("unknown_drug_rejected", out.status == DOSE_UNKNOWN_DRUG);

    r = req("", 1.0, 1.0, 10.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("empty_drug_id_rejected", out.status == DOSE_BAD_INPUT);

    r = req("saline", 1.0, -5.0, 100.0, 0, 0);
    dose_check(&lib, &r, &out);
    CHECK("negative_rate_rejected", out.status == DOSE_BAD_INPUT);

    fd = mkstemp(tmp);
    CHECK("mechanical_fixture", fd >= 0);
    if (fd >= 0) {
        drug_library_t one;
        FILE *tf = fdopen(fd, "w");
        fputs("{\"id\":\"wide\",\"name\":\"Wide\",\"rate_units\":\"mL/h\","
              "\"conc_units\":\"fraction\",\"basis\":\"hour\",\"soft_max\":500,"
              "\"hard_max\":2000,\"conc_min\":1,\"conc_max\":1,"
              "\"vtbi_hard_max_ml\":2000,\"high_alert\":0,\"note\":\"test\"}\n",
              tf);
        fclose(tf);
        CHECK("mechanical_library_loads", drug_library_load(&one, tmp) == 0);
        r = req("wide", 1.0, 1500.0, 100.0, 0, 1);
        dose_check(&one, &r, &out);
        CHECK("mechanical_ml_h_ceiling", out.status == DOSE_HARD_LIMIT);
        unlink(tmp);
    }

    fp = fopen(path, "r");
    CHECK("library_file_readable", fp != NULL);
    if (fp) {
        fclose(fp);
    }
    return unit_finish();
}
