/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Operator CLI for the demo. On Linux it MsgSends to infusafe_pump.
 * On QNX it devctls /dev/pump0 (see pump_client.c).
 */
#include "infusafe/dose.h"
#include "infusafe/protocol.h"
#include "infusafe/pump_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage:\n"
            "  %s program <drug_id> <concentration> <rate> <vtbi_ml> [--weight kg] [--confirm]\n"
            "  %s start|stop|reset|status\n"
            "  %s fault <stuck|runaway|hang|occlusion|air|stall> [arg]\n"
            "Simulation only. Not a medical device.\n",
            argv0, argv0, argv0);
}

static int fault_id(const char *name)
{
    if (strcmp(name, "stuck") == 0) return FAULT_STUCK_SENSOR;
    if (strcmp(name, "runaway") == 0) return FAULT_RUNAWAY;
    if (strcmp(name, "hang") == 0) return FAULT_HANG;
    if (strcmp(name, "occlusion") == 0) return FAULT_OCCLUSION;
    if (strcmp(name, "air") == 0) return FAULT_AIR;
    if (strcmp(name, "stall") == 0) return FAULT_STALL_LOW_BANDS;
    return -1;
}

static int cmd_status(void)
{
    pump_status_t st;
    if (pump_client_status(&st) != 0) {
        fprintf(stderr, "status: pump is not answering\n");
        return 1;
    }
    printf("drug=%s running=%u enable=%u commanded_ml_h=%.3f actual_ml_h=%.3f "
           "primary_ml_h=%.3f volume_ml=%.4f vtbi_ml=%.3f pressure_mmhg=%.1f "
           "air=%u occlusion=%u stuck=%u runaway=%u seq=%u stopped_by=%u "
           "dose=%s\n",
           st.drug_id, st.running, st.enable, st.commanded_ml_h, st.actual_ml_h,
           st.primary_ml_h, st.volume_ml, st.vtbi_ml, st.pressure_mmhg, st.air,
           st.occlusion, st.sensor_stuck, st.runaway, st.seq, st.stopped_by,
           dose_status_str(st.last_dose_status));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "status") == 0) {
        return cmd_status();
    }
    if (strcmp(argv[1], "start") == 0) {
        char err[INFUSAFE_TEXT_LEN];
        if (pump_client_start(err, sizeof(err)) != 0) {
            fprintf(stderr, "start: %s\n", err);
            return 1;
        }
        printf("started\n");
        return 0;
    }
    if (strcmp(argv[1], "stop") == 0) {
        if (pump_client_stop() != 0) {
            fprintf(stderr, "stop failed\n");
            return 1;
        }
        printf("stopped\n");
        return 0;
    }
    if (strcmp(argv[1], "reset") == 0) {
        if (pump_client_reset() != 0) {
            fprintf(stderr, "reset failed\n");
            return 1;
        }
        printf("reset\n");
        return 0;
    }
    if (strcmp(argv[1], "fault") == 0 && argc >= 3) {
        int id = fault_id(argv[2]);
        double arg = argc >= 4 ? strtod(argv[3], NULL) : 0.0;
        if (id < 0) {
            usage(argv[0]);
            return 2;
        }
        if (pump_client_fault(id, arg) != 0) {
            fprintf(stderr, "fault injection failed\n");
            return 1;
        }
        printf("injected %s\n", argv[2]);
        return 0;
    }
    if (strcmp(argv[1], "program") == 0 && argc >= 6) {
        dose_request_t req;
        dose_result_t res;
        int i;
        memset(&req, 0, sizeof(req));
        snprintf(req.drug_id, sizeof(req.drug_id), "%s", argv[2]);
        req.concentration = strtod(argv[3], NULL);
        req.rate = strtod(argv[4], NULL);
        req.vtbi_ml = strtod(argv[5], NULL);
        req.weight_kg = 70.0;
        for (i = 6; i < argc; i++) {
            if (strcmp(argv[i], "--confirm") == 0) {
                req.confirm_soft = 1;
            } else if (strcmp(argv[i], "--weight") == 0 && i + 1 < argc) {
                req.weight_kg = strtod(argv[++i], NULL);
            }
        }
        if (pump_client_program(&req, &res) != 0) {
            fprintf(stderr, "program: drug library or pump is not answering\n");
            return 1;
        }
        printf("status=%s commanded_ml_h=%.3f hard=%.4g soft=%.4g reason=%s\n",
               dose_status_str(res.status), res.commanded_ml_h, res.hard_max, res.soft_max,
               res.reason);
        return res.status == DOSE_OK ? 0 : 1;
    }
    usage(argv[0]);
    return 2;
}
