/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Scripted fault-injection suite. Spawns the four services, runs one
 * safe-dose control and eight fault scenarios, and writes results JSON.
 * On a host that cannot set SCHED_FIFO the CPU-hog scenario is a
 * cooperative stall of the same two priority bands, and the JSON says so.
 */
#include "infusafe/alarm.h"
#include "infusafe/dose.h"
#include "infusafe/hashlog.h"
#include "infusafe/ipc.h"
#include "infusafe/limits.h"
#include "infusafe/protocol.h"
#include "infusafe/pump_client.h"
#include "infusafe/supervisor.h"
#include "infusafe/timing.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_SCEN 12
#define E2E_PASS_US 1500000ull

typedef struct {
    const char *id;
    const char *hazard_id;
    const char *description;
    int passed;
    int skipped;
    uint64_t e2e_us;
    uint32_t supervisor_us;
    int within_design;
    char alarm_name[40];
    char fidelity[32];
    char notes[220];
} scen_t;

static scen_t g_scen[MAX_SCEN];
static int g_nscen;
static pid_t g_kids[8];
static int g_nkids;
static pid_t g_pump_pid = -1;
static int g_safety = -1;
static int g_alarm = -1;
static char g_bin[512];
static const char *g_log = "/tmp/infusafe/blackbox.log";
static int g_chain_ok;

static void set_bin(const char *argv0)
{
    const char *slash = strrchr(argv0, '/');
    size_t n;
    if (slash == NULL) {
        snprintf(g_bin, sizeof(g_bin), ".");
        return;
    }
    n = (size_t)(slash - argv0);
    if (n >= sizeof(g_bin)) {
        n = sizeof(g_bin) - 1;
    }
    memcpy(g_bin, argv0, n);
    g_bin[n] = '\0';
}

static pid_t spawn(const char *exe, char **argv)
{
    pid_t p = fork();
    char path[640];
    if (p < 0) {
        perror("fork");
        return -1;
    }
    if (p == 0) {
        int fd = open("/tmp/infusafe/daemons.log", O_CREAT | O_WRONLY | O_APPEND, 0644);
        if (fd >= 0) {
            dup2(fd, STDERR_FILENO);
            close(fd);
        }
        snprintf(path, sizeof(path), "%s/%s", g_bin, exe);
        argv[0] = path;
        execv(path, argv);
        fprintf(stderr, "exec %s: %s\n", path, strerror(errno));
        _exit(127);
    }
    if (g_nkids < 8) {
        g_kids[g_nkids++] = p;
    }
    return p;
}

static void stop_kids(void)
{
    int i;
    for (i = 0; i < g_nkids; i++) {
        if (g_kids[i] > 0) {
            kill(g_kids[i], SIGKILL);
        }
    }
    for (i = 0; i < g_nkids; i++) {
        if (g_kids[i] > 0) {
            waitpid(g_kids[i], NULL, 0);
            g_kids[i] = -1;
        }
    }
}

static int wait_name(const char *name)
{
    int i;
    for (i = 0; i < 200; i++) {
        int c = ipc_open(name);
        if (c >= 0) {
            if (ipc_ping(c) == 0) {
                ipc_close(c);
                return 0;
            }
#if defined(__QNXNTO__)
            ipc_close(c);
#endif
        }
        usleep(20000);
    }
    fprintf(stderr, "service %s did not answer\n", name);
    return -1;
}

static int svc(int *coid, const char *name, const void *msg, int len, void *reply, int rlen)
{
    if (*coid < 0) {
        *coid = ipc_open_retry(name, 40);
    }
    if (*coid < 0) {
        return -1;
    }
    if (ipc_send(*coid, msg, len, reply, rlen) < 0) {
        *coid = -1;
        return -1;
    }
    return 0;
}

static int sup_get(supervisor_view_t *view)
{
    simple_msg_t req;
    memset(&req, 0, sizeof(req));
    memset(view, 0, sizeof(*view));
    req.type = MSG_SUPERVISOR_GET;
    return svc(&g_safety, INFUSAFE_NAME_SAFETY, &req, (int)sizeof(req), view, (int)sizeof(*view));
}

static int alarm_get(alarm_snapshot_t *snap)
{
    simple_msg_t req;
    memset(&req, 0, sizeof(req));
    memset(snap, 0, sizeof(*snap));
    req.type = MSG_ALARM_GET;
    return svc(&g_alarm, INFUSAFE_NAME_ALARM, &req, (int)sizeof(req), snap, (int)sizeof(*snap));
}

static void sup_reset(void)
{
    simple_msg_t req, rep;
    memset(&req, 0, sizeof(req));
    req.type = MSG_SUPERVISOR_RESET;
    (void)svc(&g_safety, INFUSAFE_NAME_SAFETY, &req, (int)sizeof(req), &rep, (int)sizeof(rep));
}

static void reset_alarms(void)
{
    simple_msg_t req, rep;
    memset(&req, 0, sizeof(req));
    req.type = MSG_ALARM_RESET;
    (void)svc(&g_alarm, INFUSAFE_NAME_ALARM, &req, (int)sizeof(req), &rep, (int)sizeof(rep));
}

static int program_drug(const char *id, double conc, double rate, double vtbi, int confirm,
                        dose_result_t *res)
{
    dose_request_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.drug_id, sizeof(req.drug_id), "%s", id);
    req.concentration = conc;
    req.rate = rate;
    req.vtbi_ml = vtbi;
    req.weight_kg = 70.0;
    req.confirm_soft = confirm;
    return pump_client_program(&req, res);
}

static int start_insulin_5(void)
{
    dose_result_t res;
    char err[80];
    if (program_drug("insulin_regular", 1.0, 5.0, 20.0, 0, &res) != 0) {
        return -1;
    }
    if (res.status != DOSE_OK) {
        return -1;
    }
    return pump_client_start(err, sizeof(err));
}

/* The QNX pump is a resource manager at /dev/pump0 and does not
 * name_attach INFUSAFE_NAME_PUMP. pump_client_status is devctl there
 * and MsgSend on the Linux shim, so one probe covers both. */
static int wait_pump(void)
{
    int i;
    for (i = 0; i < 200; i++) {
        pump_status_t st;
        if (pump_client_status(&st) == 0) {
            return 0;
        }
        pump_client_drop();
        usleep(20000);
    }
    fprintf(stderr, "pump did not answer\n");
    return -1;
}

static int wait_peer(void)
{
    int i;
    for (i = 0; i < 150; i++) {
        supervisor_view_t v;
        if (sup_get(&v) == 0 && v.seen_peer && v.peer_connected) {
            return 0;
        }
        usleep(20000);
    }
    return -1;
}

static void recover(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        pump_status_t st;
        supervisor_view_t v;
        (void)pump_client_reset();
        sup_reset();
        reset_alarms();
        usleep(120000);
        memset(&st, 0, sizeof(st));
        memset(&v, 0, sizeof(v));
        if (pump_client_status(&st) == 0 && sup_get(&v) == 0 && st.enable && !st.running &&
            !v.acted) {
            return;
        }
    }
}

static int alarm_has(const alarm_snapshot_t *s, int code)
{
    int i;
    for (i = 0; i < s->count; i++) {
        if (s->items[i].active && s->items[i].code == code) {
            return 1;
        }
    }
    return 0;
}

static void note_alarm(scen_t *s, const alarm_snapshot_t *snap)
{
    int i;
    snprintf(s->alarm_name, sizeof(s->alarm_name), "none");
    for (i = 0; i < snap->count; i++) {
        if (snap->items[i].active && snap->items[i].prio == snap->highest) {
            /* Last equal-priority alarm is the one most recently raised. */
            snprintf(s->alarm_name, sizeof(s->alarm_name), "%s",
                     alarm_code_str(snap->items[i].code));
        }
    }
}

/* Wait until the supervisor names `fault` (or the alarm rack shows
 * `alarm`) and the pump is no longer delivering. `death` treats a dead
 * pump as already safe. */
static int wait_fault(scen_t *s, int fault, int alarm, int death, uint64_t t0)
{
    for (;;) {
        pump_status_t st;
        supervisor_view_t view;
        alarm_snapshot_t snap;
        uint64_t us;
        int st_ok, view_ok, snap_ok, matched, flow_safe;
        memset(&st, 0, sizeof(st));
        memset(&view, 0, sizeof(view));
        memset(&snap, 0, sizeof(snap));
        /* After SIGKILL the pump name is gone. Retrying name_open for two
         * seconds would hide the supervisor's detection latency. */
        st_ok = death ? -1 : pump_client_status(&st);
        view_ok = sup_get(&view);
        snap_ok = alarm_get(&snap);
        us = infusafe_cycles_to_us(ClockCycles() - t0);
        matched = (view_ok == 0 && view.fault == fault) || (snap_ok == 0 && alarm_has(&snap, alarm));
        if (death) {
            flow_safe = (view_ok == 0 && view.fault == fault);
        } else {
            flow_safe = st_ok == 0 && !st.running && st.actual_ml_h < 1.0 && !st.enable;
        }
        if (matched && flow_safe) {
            s->e2e_us = us;
            s->supervisor_us = view.last_stop_us;
            s->within_design = us <= (uint64_t)INFUSAFE_E2E_DEADLINE_US;
            if (snap_ok == 0) {
                note_alarm(s, &snap);
            }
            snprintf(s->notes, sizeof(s->notes), "fault=%s alarm=%s e2e_us=%llu stop_us=%u",
                     supervisor_fault_str(view.fault), s->alarm_name,
                     (unsigned long long)us, view.last_stop_us);
            return 0;
        }
        if (us > E2E_PASS_US) {
            s->e2e_us = us;
            s->supervisor_us = view.last_stop_us;
            if (snap_ok == 0) {
                note_alarm(s, &snap);
            }
            snprintf(s->notes, sizeof(s->notes),
                     "timeout fault=%s running=%d enable=%d actual=%.4g alarm=%s",
                     view_ok == 0 ? supervisor_fault_str(view.fault) : "no-view", st.running,
                     st.enable, st.actual_ml_h, s->alarm_name);
            return -1;
        }
        usleep(10000);
    }
}

static void finish(scen_t *s, int ok)
{
    s->passed = ok ? 1 : 0;
    printf("  %s %s  e2e=%llu us  %s\n", ok ? "PASS" : "FAIL", s->id,
           (unsigned long long)s->e2e_us, s->notes);
}

static scen_t *add(const char *id, const char *hazard, const char *desc)
{
    scen_t *s = &g_scen[g_nscen++];
    memset(s, 0, sizeof(*s));
    s->id = id;
    s->hazard_id = hazard;
    s->description = desc;
    snprintf(s->fidelity, sizeof(s->fidelity), "host");
    snprintf(s->alarm_name, sizeof(s->alarm_name), "none");
    return s;
}

static void scen_safe(void)
{
    scen_t *s = add("safe_dose", "H-DOSE-OK",
                    "Insulin regular 5 unit/h at 1 unit/mL is inside hard and soft limits");
    pump_status_t st;
    alarm_snapshot_t snap;
    uint64_t t0 = ClockCycles();
    recover();
    if (start_insulin_5() != 0) {
        snprintf(s->notes, sizeof(s->notes), "could not start the accepted program");
        finish(s, 0);
        return;
    }
    usleep(400000);
    memset(&st, 0, sizeof(st));
    memset(&snap, 0, sizeof(snap));
    s->e2e_us = infusafe_cycles_to_us(ClockCycles() - t0);
    if (pump_client_status(&st) != 0 || alarm_get(&snap) != 0) {
        snprintf(s->notes, sizeof(s->notes), "status unavailable");
        finish(s, 0);
        return;
    }
    note_alarm(s, &snap);
    snprintf(s->notes, sizeof(s->notes), "running=%d actual_ml_h=%.4g volume_ml=%.4g highest=%d",
             st.running, st.actual_ml_h, st.volume_ml, snap.highest);
    s->within_design = 1; /* observation window, not a detection deadline */
    finish(s, st.running && st.actual_ml_h > 4.0 && st.actual_ml_h < 6.0 && st.volume_ml > 0.0 &&
                  snap.highest < ALARM_PRIO_HIGH);
    recover();
}

static void scen_10x(void)
{
    scen_t *s = add("decimal_10x", "H-DOSE-10X",
                    "Insulin 50 unit/h is a 10x decimal error above the hard limit of 30");
    dose_result_t res;
    pump_status_t st;
    uint64_t t0;
    recover();
    t0 = ClockCycles();
    memset(&res, 0, sizeof(res));
    if (program_drug("insulin_regular", 1.0, 50.0, 20.0, 1, &res) != 0) {
        snprintf(s->notes, sizeof(s->notes), "program rpc failed");
        finish(s, 0);
        return;
    }
    s->e2e_us = infusafe_cycles_to_us(ClockCycles() - t0);
    s->within_design = s->e2e_us <= (uint64_t)INFUSAFE_E2E_DEADLINE_US;
    memset(&st, 0, sizeof(st));
    (void)pump_client_status(&st);
    snprintf(s->alarm_name, sizeof(s->alarm_name), "dose_rejected");
    snprintf(s->notes, sizeof(s->notes), "status=%s reason=%s running=%d", dose_status_str(res.status),
             res.reason, st.running);
    finish(s, res.status == DOSE_HARD_LIMIT && !st.running && st.volume_ml < 0.001);
}

static void scen_inject(const char *id, const char *hazard, const char *desc, int fault, double arg,
                        int expect, int alarm)
{
    scen_t *s = add(id, hazard, desc);
    uint64_t t0;
    recover();
    if (start_insulin_5() != 0) {
        snprintf(s->notes, sizeof(s->notes), "setup infusion failed");
        finish(s, 0);
        return;
    }
    usleep(150000);
    t0 = ClockCycles();
    if (pump_client_fault(fault, arg) != 0) {
        snprintf(s->notes, sizeof(s->notes), "fault injection failed");
        finish(s, 0);
        return;
    }
    finish(s, wait_fault(s, expect, alarm, 0, t0) == 0 && s->e2e_us <= E2E_PASS_US);
    recover();
}

static void scen_kill(void)
{
    scen_t *s = add("process_death", "H-PROC-DEATH",
                    "SIGKILL of pumpd; supervisor detects the dropped channel and stops the line");
    uint64_t t0;
    recover();
    if (start_insulin_5() != 0 || g_pump_pid <= 0) {
        snprintf(s->notes, sizeof(s->notes), "setup failed");
        finish(s, 0);
        return;
    }
    usleep(150000);
    t0 = ClockCycles();
    if (kill(g_pump_pid, SIGKILL) != 0) {
        snprintf(s->notes, sizeof(s->notes), "kill failed");
        finish(s, 0);
        return;
    }
    waitpid(g_pump_pid, NULL, 0);
    g_pump_pid = -1;
    pump_client_drop();
    if (wait_fault(s, SUP_PROCESS_DEATH, ALARM_PROCESS_DEATH, 1, t0) != 0) {
        finish(s, 0);
    } else {
        finish(s, s->e2e_us <= E2E_PASS_US);
    }
    /* Bring the pump back before the supervisor reset, then clear the
     * latched death so housekeeping does not immediately stop the new process. */
    {
        char *argv[] = {"pumpd", NULL};
        g_pump_pid = spawn("pumpd", argv);
    }
    if (g_pump_pid > 0) {
        (void)wait_pump();
        (void)wait_peer();
    }
    recover();
}

static int sched_fifo_ok(void)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 1;
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) {
        return 0;
    }
    memset(&sp, 0, sizeof(sp));
    (void)sched_setscheduler(0, SCHED_OTHER, &sp);
    return 1;
}

static void scen_cpu(void)
{
    scen_t *s = add("cpu_starvation", "H-CPU-STARVE",
                    "Work at priority 25 starves the control loop; the supervisor still meets its stop");
    uint64_t t0;
    recover();
    if (start_insulin_5() != 0) {
        snprintf(s->notes, sizeof(s->notes), "setup infusion failed");
        finish(s, 0);
        return;
    }
    usleep(150000);
    t0 = ClockCycles();
    if (sched_fifo_ok()) {
        char ms[16];
        char *argv[] = {"hog", "--ms", ms, NULL};
        pid_t hog;
        int policy = SCHED_OTHER;
        struct sched_param saved;
        struct sched_param obs;
        snprintf(ms, sizeof(ms), "800");
        snprintf(s->fidelity, sizeof(s->fidelity), "sched-fifo");
        /* The observer must not be starved by the fault it injects. Run
         * faultctl one step above the hog (and below safetyd at 30) while
         * it polls. Its status devctl then runs pumpd's resource manager
         * at this priority through QNX message-driven priority
         * inheritance; without this the e2e figure is just the hog's
         * 800 ms run time. */
        memset(&saved, 0, sizeof(saved));
        (void)pthread_getschedparam(pthread_self(), &policy, &saved);
        memset(&obs, 0, sizeof(obs));
        obs.sched_priority = INFUSAFE_PRIO_HOG + 1;
        (void)pthread_setschedparam(pthread_self(), SCHED_FIFO, &obs);
        hog = spawn("hog", argv);
        if (hog < 0) {
            (void)pthread_setschedparam(pthread_self(), policy, &saved);
            snprintf(s->notes, sizeof(s->notes), "hog spawn failed");
            finish(s, 0);
            return;
        }
        finish(s, wait_fault(s, SUP_CPU_STARVATION, ALARM_CPU_STARVATION, 0, t0) == 0);
        kill(hog, SIGKILL);
        waitpid(hog, NULL, 0);
        (void)pthread_setschedparam(pthread_self(), policy, &saved);
    } else {
        snprintf(s->fidelity, sizeof(s->fidelity), "cooperative-stall");
        if (pump_client_fault(FAULT_STALL_LOW_BANDS, 0) != 0) {
            snprintf(s->notes, sizeof(s->notes), "stall injection failed");
            finish(s, 0);
            return;
        }
        finish(s, wait_fault(s, SUP_CPU_STARVATION, ALARM_CPU_STARVATION, 0, t0) == 0);
    }
    recover();
}

static int start_services(void)
{
    char *alarm_argv[] = {"alarmd", "-l", (char *)g_log, NULL};
    char *ders_argv[] = {"dersd", "-d", "data/drug_library.jsonl", NULL};
    char *safe_argv[] = {"safetyd", NULL};
    char *pump_argv[] = {"pumpd", NULL};
    mkdir("/tmp/infusafe", 0777);
    unlink(g_log);
    unlink("/tmp/infusafe/daemons.log");
#if !defined(__QNXNTO__)
    /* Host scheduling is not a QNX priority scheduler. Widen the same
     * comparisons so a 20 ms Linux hiccup is not scored as a hang.
     * The QNX image leaves these unset and uses limits.h. */
    setenv("INFUSAFE_HB_DEADLINE_MS", "200", 1);
    setenv("INFUSAFE_LIVE_FRESH_MS", "400", 1);
    setenv("INFUSAFE_SELF_OK_MS", "200", 1);
#endif
    if (spawn("alarmd", alarm_argv) < 0 || wait_name(INFUSAFE_NAME_ALARM) != 0) {
        return -1;
    }
    if (spawn("dersd", ders_argv) < 0 || wait_name(INFUSAFE_NAME_DERS) != 0) {
        return -1;
    }
    if (spawn("safetyd", safe_argv) < 0 || wait_name(INFUSAFE_NAME_SAFETY) != 0) {
        return -1;
    }
    g_pump_pid = spawn("pumpd", pump_argv);
    if (g_pump_pid < 0 || wait_pump() != 0) {
        return -1;
    }
    if (wait_peer() != 0) {
        fprintf(stderr, "supervisor never saw pumpd heartbeats\n");
        return -1;
    }
    return 0;
}

static void shutdown_name(const char *name)
{
    int c = ipc_open(name);
    if (c < 0) {
        return;
    }
    if (ipc_shutdown(c) < 0) {
#if defined(__QNXNTO__)
        ipc_close(c);
#endif
        return;
    }
    ipc_close(c);
}

static void shutdown_services(void)
{
    shutdown_name(INFUSAFE_NAME_SAFETY);
    shutdown_name(INFUSAFE_NAME_PUMP);
    shutdown_name(INFUSAFE_NAME_DERS);
    shutdown_name(INFUSAFE_NAME_ALARM);
    usleep(200000);
    stop_kids();
}

static int write_results(const char *path)
{
    FILE *fp = fopen(path, "w");
    int i, failed = 0;
    if (fp == NULL) {
        perror(path);
        return -1;
    }
    fprintf(fp, "{\n  \"sim\": true,\n  \"disclaimer\": \"Simulation only. Not a medical device.\",\n");
    fprintf(fp, "  \"platform\": \"%s\",\n",
#if defined(__QNXNTO__)
            "qnx"
#else
            "linux-host"
#endif
    );
    fprintf(fp, "  \"timings\": \"indicative on a non-real-time host; QEMU numbers belong in the README table\",\n");
    fprintf(fp, "  \"design_e2e_us\": %d,\n", INFUSAFE_E2E_DEADLINE_US);
    fprintf(fp, "  \"design_stop_us\": %d,\n", INFUSAFE_SAFE_STOP_DEADLINE_US);
    fprintf(fp, "  \"hash_chain_ok\": %s,\n", g_chain_ok ? "true" : "false");
    fprintf(fp, "  \"scenarios\": [\n");
    for (i = 0; i < g_nscen; i++) {
        const scen_t *s = &g_scen[i];
        if (!s->passed) {
            failed++;
        }
        fprintf(fp, "    {\"id\": \"%s\", \"hazard_id\": \"%s\", \"description\": \"%s\", "
                    "\"passed\": %s, \"skipped\": %s, \"e2e_us\": %llu, \"supervisor_us\": %u, "
                    "\"within_design_budget\": %s, \"alarm\": \"%s\", \"fidelity\": \"%s\", "
                    "\"notes\": \"%s\"}%s\n",
                s->id, s->hazard_id, s->description, s->passed ? "true" : "false",
                s->skipped ? "true" : "false", (unsigned long long)s->e2e_us, s->supervisor_us,
                s->within_design ? "true" : "false", s->alarm_name, s->fidelity, s->notes,
                (i + 1 == g_nscen) ? "" : ",");
    }
    fprintf(fp, "  ]\n}\n");
    fclose(fp);
    printf("wrote %s (%d scenario%s, %d failed, hash_chain %s)\n", path, g_nscen,
           g_nscen == 1 ? "" : "s", failed, g_chain_ok ? "ok" : "FAIL");
    return failed == 0 && g_chain_ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    const char *out = "results/linux_host_results.json";
    int i;
    set_bin(argv[0]);
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out = argv[++i];
        }
    }
    printf("InfuSafe-QNX fault suite (simulation, not a medical device)\n");
    if (start_services() != 0) {
        fprintf(stderr, "services failed to start; see /tmp/infusafe/daemons.log\n");
        stop_kids();
        return 1;
    }
    scen_safe();
    scen_10x();
    scen_inject("stuck_sensor", "H-SENSOR-STUCK",
                "Primary flow sensor stuck at zero while the secondary still reports delivery",
                FAULT_STUCK_SENSOR, 0, SUP_STUCK_SENSOR, ALARM_STUCK_SENSOR);
    scen_inject("runaway_rate", "H-RUNAWAY",
                "Actuator ignores the command and runs at 400 mL/h against a 5 unit/h program",
                FAULT_RUNAWAY, 400.0, SUP_RUNAWAY_RATE, ALARM_RUNAWAY_RATE);
    scen_inject("hung_loop", "H-HUNG-LOOP",
                "Control thread stops taking ticks; the I/O-priority liveness thread keeps pulsing",
                FAULT_HANG, 0, SUP_HUNG_LOOP, ALARM_HUNG_LOOP);
    scen_kill();
    scen_cpu();
    scen_inject("occlusion", "H-OCCLUSION",
                "Downstream occlusion; line pressure climbs and flow is cut", FAULT_OCCLUSION, 0,
                SUP_OCCLUSION, ALARM_OCCLUSION);
    scen_inject("air_in_line", "H-AIR", "Air-in-line sensor; flow is forced to zero and latched",
                FAULT_AIR, 0, SUP_AIR_IN_LINE, ALARM_AIR_IN_LINE);
    shutdown_services();
    {
        char verr[160];
        verr[0] = '\0';
        g_chain_ok = hashlog_verify_file(g_log, verr, sizeof(verr)) == 0;
        if (!g_chain_ok) {
            fprintf(stderr, "black-box hash chain failed: %s\n", verr);
        }
    }
    return write_results(out);
}
