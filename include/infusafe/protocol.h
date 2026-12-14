/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Every cross-process payload starts with a uint16_t type so a QNX
 * MsgReceive loop and the Linux shim can demultiplex the same bytes.
 * Pulses use the positive codes below; kernel pulses are negative.
 */
#ifndef INFUSAFE_PROTOCOL_H
#define INFUSAFE_PROTOCOL_H

#include <stdint.h>

enum {
    MSG_DOSE_CHECK        = 0x1001,
    MSG_STATUS_UPDATE     = 0x1002,
    MSG_SAFE_STOP         = 0x1003,
    MSG_ALARM_RAISE       = 0x1004,
    MSG_ALARM_GET         = 0x1005,
    MSG_ALARM_ACK         = 0x1006,
    MSG_ALARM_RESET       = 0x1007,
    MSG_PING              = 0x1008,
    MSG_PUMP_PROGRAM      = 0x1009,
    MSG_PUMP_START        = 0x100A,
    MSG_PUMP_STOP         = 0x100B,
    MSG_PUMP_STATUS       = 0x100C,
    MSG_PUMP_FAULT        = 0x100D,
    MSG_PUMP_RESET        = 0x100E,
    MSG_SUPERVISOR_RESET  = 0x100F,
    MSG_SUPERVISOR_GET    = 0x1010,
    MSG_SHUTDOWN          = 0x10FF
};

/* Application pulse codes. Must be >= _PULSE_CODE_MINAVAIL (0). */
enum {
    PULSE_TICK        = 1,
    PULSE_HEARTBEAT   = 2,
    PULSE_LIVENESS    = 3,
    PULSE_HOUSEKEEP   = 4,
    PULSE_PROC_DEATH  = 5
};

enum {
    FAULT_NONE = 0,
    FAULT_STUCK_SENSOR,
    FAULT_RUNAWAY,
    FAULT_HANG,
    FAULT_OCCLUSION,
    FAULT_AIR,
    FAULT_STALL_LOW_BANDS
};

enum {
    STOP_NONE        = 0,
    STOP_OPERATOR    = 1,
    STOP_LOCAL       = 2,
    STOP_SUPERVISOR  = 4
};

#define INFUSAFE_ID_LEN   32
/* Long enough for a supervisor reason plus detect_to_safe_us. */
#define INFUSAFE_TEXT_LEN 180

typedef struct dose_request {
    char drug_id[INFUSAFE_ID_LEN];
    double concentration;
    double rate;
    double vtbi_ml;
    double weight_kg;
    int confirm_soft;
} dose_request_t;

typedef struct dose_result {
    int status;
    double commanded_ml_h;
    double hard_max;
    double soft_max;
    char reason[INFUSAFE_TEXT_LEN];
} dose_result_t;

typedef struct dose_check_msg {
    uint16_t type; /* MSG_DOSE_CHECK */
    uint16_t reserved;
    dose_request_t req;
} dose_check_msg_t;

typedef struct pump_status {
    uint32_t seq;
    uint32_t running;
    uint32_t enable;
    uint32_t air;
    uint32_t occlusion;
    uint32_t sensor_stuck;
    uint32_t runaway;
    uint32_t stopped_by;
    uint32_t fault;
    int32_t last_dose_status;
    double commanded_ml_h;
    double actual_ml_h;
    double primary_ml_h;
    double volume_ml;
    double vtbi_ml;
    double pressure_mmhg;
    double clinical_rate;
    double concentration;
    char drug_id[INFUSAFE_ID_LEN];
    char dose_reason[INFUSAFE_TEXT_LEN];
} pump_status_t;

typedef struct status_msg {
    uint16_t type; /* MSG_STATUS_UPDATE or MSG_PUMP_STATUS reply */
    uint16_t reserved;
    pump_status_t status;
} status_msg_t;

typedef struct program_msg {
    uint16_t type; /* MSG_PUMP_PROGRAM */
    uint16_t reserved;
    dose_request_t req;
    dose_result_t result; /* filled on reply */
} program_msg_t;

typedef struct simple_msg {
    uint16_t type;
    uint16_t reserved;
    int32_t arg0;
    int32_t arg1;
    double argd;
    char text[INFUSAFE_TEXT_LEN];
} simple_msg_t;

typedef struct alarm_raise_msg {
    uint16_t type; /* MSG_ALARM_RAISE */
    uint16_t prio;
    int32_t code;
    uint32_t latched;
    uint32_t latency_us;
    char text[INFUSAFE_TEXT_LEN];
} alarm_raise_msg_t;

typedef struct alarm_view {
    int32_t code;
    int32_t prio;
    int32_t latched;
    int32_t active;
    int32_t condition;
    uint32_t latency_us;
    char text[INFUSAFE_TEXT_LEN];
} alarm_view_t;

#define INFUSAFE_ALARM_SLOTS 8

typedef struct alarm_snapshot {
    uint16_t type;
    uint16_t reserved;
    int32_t count;
    int32_t highest;
    int32_t audio_on;
    int32_t audio_paused;
    alarm_view_t items[INFUSAFE_ALARM_SLOTS];
} alarm_snapshot_t;

typedef struct supervisor_view {
    uint16_t type;
    uint16_t reserved;
    int32_t fault;
    int32_t peer_connected;
    int32_t seen_peer;
    uint32_t last_stop_us;
    uint32_t acted;
    double expected_volume_ml;
    double authorized_ml_h;
    double reported_volume_ml;
    char reason[INFUSAFE_TEXT_LEN];
} supervisor_view_t;

#endif /* INFUSAFE_PROTOCOL_H */
