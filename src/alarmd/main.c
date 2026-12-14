/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Alarm manager and black-box recorder. Priority is the IEC 60601-1-8
 * ordering implemented in src/lib/alarm.c. Every raise is appended to a
 * SHA-256 hash-chained log. A read-only TCP port publishes one JSON
 * object per line for the host dashboard (no commands accepted).
 */
#include "infusafe/alarm.h"
#include "infusafe/dose.h"
#include "infusafe/hashlog.h"
#include "infusafe/limits.h"
#include "infusafe/prio.h"
#include "infusafe/protocol.h"
#include "infusafe/timing.h"

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define TCP_CLIENTS 8

static alarm_rack_t g_rack;
static pump_status_t g_pump;
static int g_have_pump;
static hashlog_t *g_log;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_port = INFUSAFE_STATUS_PORT;

static void json_escape(char *dst, size_t dstlen, const char *src)
{
    size_t j = 0;
    size_t i;
    if (dstlen == 0) {
        return;
    }
    if (src == NULL) {
        src = "";
    }
    for (i = 0; src[i] != '\0' && j + 2 < dstlen; i++) {
        char c = src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = c;
        } else if (c == '\n' || c == '\r') {
            dst[j++] = ' ';
        } else {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

static void build_json(char *dst, size_t dstlen)
{
    alarm_snapshot_t snap;
    pump_status_t pump;
    int have;
    char text[INFUSAFE_TEXT_LEN * 2];
    char drug[INFUSAFE_ID_LEN * 2];
    char reason[INFUSAFE_TEXT_LEN * 2];
    int n;
    int i;
    int used;

    pthread_mutex_lock(&g_mu);
    alarm_snapshot(&g_rack, &snap);
    pump = g_pump;
    have = g_have_pump;
    pthread_mutex_unlock(&g_mu);

    json_escape(drug, sizeof(drug), pump.drug_id);
    json_escape(reason, sizeof(reason), pump.dose_reason);
    n = snprintf(dst, dstlen,
                 "{\"sim\":true,\"disclaimer\":\"simulation, not a medical device\","
                 "\"alarm_highest\":\"%s\",\"audio_on\":%s,\"alarm_count\":%d,\"alarms\":[",
                 alarm_prio_str(snap.highest), snap.audio_on ? "true" : "false", snap.count);
    if (n < 0 || (size_t)n >= dstlen) {
        dst[0] = '\0';
        return;
    }
    used = n;
    for (i = 0; i < snap.count && used < (int)dstlen; i++) {
        json_escape(text, sizeof(text), snap.items[i].text);
        n = snprintf(dst + used, dstlen - (size_t)used,
                     "%s{\"code\":\"%s\",\"prio\":\"%s\",\"active\":%s,\"latched\":%s,"
                     "\"latency_us\":%u,\"text\":\"%s\"}",
                     i == 0 ? "" : ",",
                     alarm_code_str(snap.items[i].code),
                     alarm_prio_str(snap.items[i].prio),
                     snap.items[i].active ? "true" : "false",
                     snap.items[i].latched ? "true" : "false",
                     snap.items[i].latency_us, text);
        if (n < 0 || used + n >= (int)dstlen) {
            break;
        }
        used += n;
    }
    n = snprintf(dst + used, dstlen - (size_t)used,
                 "],\"pump\":{\"present\":%s,\"drug\":\"%s\",\"running\":%u,\"enable\":%u,"
                 "\"commanded_ml_h\":%.3f,\"actual_ml_h\":%.3f,\"primary_ml_h\":%.3f,"
                 "\"volume_ml\":%.6f,\"vtbi_ml\":%.3f,\"pressure_mmhg\":%.1f,\"air\":%u,"
                 "\"occlusion\":%u,\"sensor_stuck\":%u,\"runaway\":%u,\"seq\":%u,"
                 "\"stopped_by\":%u,\"dose_status\":\"%s\",\"dose_reason\":\"%s\","
                 "\"clinical_rate\":%.4g}}\n",
                 have ? "true" : "false", drug, pump.running, pump.enable,
                 pump.commanded_ml_h, pump.actual_ml_h, pump.primary_ml_h,
                 pump.volume_ml, pump.vtbi_ml, pump.pressure_mmhg, pump.air,
                 pump.occlusion, pump.sensor_stuck, pump.runaway, pump.seq,
                 pump.stopped_by, dose_status_str(pump.last_dose_status), reason,
                 pump.clinical_rate);
    (void)n;
}

static void *tcp_thread(void *arg)
{
    int listen_fd;
    struct sockaddr_in addr;
    int opt = 1;
    int clients[TCP_CLIENTS];
    int i;
    (void)arg;
    for (i = 0; i < TCP_CLIENTS; i++) {
        clients[i] = -1;
    }
    listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("alarmd socket");
        return NULL;
    }
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)g_port);
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(listen_fd, 4) != 0) {
        perror("alarmd bind");
        close(listen_fd);
        return NULL;
    }
    fprintf(stderr, "alarmd: status JSON on tcp %d\n", g_port);
    for (;;) {
        struct pollfd pfds[1 + TCP_CLIENTS];
        char line[4096];
        int np = 1;
        int map[1 + TCP_CLIENTS];
        int pr;
        pfds[0].fd = listen_fd;
        pfds[0].events = POLLIN;
        pfds[0].revents = 0;
        map[0] = -1;
        for (i = 0; i < TCP_CLIENTS; i++) {
            if (clients[i] >= 0) {
                pfds[np].fd = clients[i];
                pfds[np].events = POLLIN | POLLHUP;
                pfds[np].revents = 0;
                map[np] = i;
                np++;
            }
        }
        pr = poll(pfds, (nfds_t)np, 200);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (pfds[0].revents & POLLIN) {
            int fd = accept(listen_fd, NULL, NULL);
            if (fd >= 0) {
                int slot = -1;
                for (i = 0; i < TCP_CLIENTS; i++) {
                    if (clients[i] < 0) {
                        slot = i;
                        break;
                    }
                }
                if (slot < 0) {
                    close(fd);
                } else {
                    clients[slot] = fd;
                }
            }
        }
        for (i = 1; i < np; i++) {
            if (pfds[i].revents & (POLLHUP | POLLERR)) {
                close(clients[map[i]]);
                clients[map[i]] = -1;
            } else if (pfds[i].revents & POLLIN) {
                char junk[256];
                ssize_t r = recv(clients[map[i]], junk, sizeof(junk), 0);
                if (r <= 0) {
                    close(clients[map[i]]);
                    clients[map[i]] = -1;
                }
            }
        }
        build_json(line, sizeof(line));
        for (i = 0; i < TCP_CLIENTS; i++) {
            size_t len;
            size_t off;
            if (clients[i] < 0 || line[0] == '\0') {
                continue;
            }
            len = strlen(line);
            off = 0;
            while (off < len) {
                ssize_t w = send(clients[i], line + off, len - off, MSG_NOSIGNAL);
                if (w < 0) {
                    close(clients[i]);
                    clients[i] = -1;
                    break;
                }
                off += (size_t)w;
            }
        }
    }
    return NULL;
}

static void log_event(int prio, int code, unsigned flags, const char *text)
{
    if (g_log != NULL) {
        hashlog_append(g_log, infusafe_now_ns(), prio, code, flags, text);
    }
}

int main(int argc, char **argv)
{
    const char *log_path = "/tmp/infusafe/blackbox.log";
    name_attach_t *att;
    pthread_t tcp;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0 && i + 1 < argc) {
            log_path = argv[++i];
        } else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            g_port = atoi(argv[++i]);
        } else {
            fprintf(stderr, "usage: %s [-l logfile] [-p tcp_port]\n", argv[0]);
            return 2;
        }
    }
    mkdir("/tmp/infusafe", 0777);
    g_log = hashlog_open(log_path);
    if (g_log == NULL) {
        fprintf(stderr, "alarmd: cannot open log %s\n", log_path);
        return 1;
    }
    alarm_rack_init(&g_rack);
    (void)infusafe_set_fifo(INFUSAFE_PRIO_ALARM);
    if (pthread_create(&tcp, NULL, tcp_thread, NULL) != 0) {
        fprintf(stderr, "alarmd: tcp thread failed\n");
        return 1;
    }
    att = name_attach(NULL, INFUSAFE_NAME_ALARM, 0);
    if (att == NULL) {
        perror("alarmd name_attach");
        return 1;
    }
    fprintf(stderr, "alarmd: log %s, name %s\n", log_path, INFUSAFE_NAME_ALARM);
    log_event(ALARM_PRIO_NONE, ALARM_NONE, 0, "alarmd started");
    for (;;) {
        uint8_t buf[1024];
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, buf, (int)sizeof(buf), &info);
        uint16_t type = 0;
        (void)info;
        if (rcvid <= 0) {
            continue;
        }
        memcpy(&type, buf, sizeof(type));
        if (type == MSG_ALARM_RAISE) {
            alarm_raise_msg_t msg;
            simple_msg_t reply;
            const alarm_def_t *def;
            memset(&msg, 0, sizeof(msg));
            memcpy(&msg, buf, sizeof(msg));
            def = alarm_def(msg.code);
            pthread_mutex_lock(&g_mu);
            alarm_raise(&g_rack, msg.code, msg.latency_us, msg.text);
            pthread_mutex_unlock(&g_mu);
            log_event(def != NULL ? def->prio : msg.prio, msg.code,
                      def != NULL && def->latched ? 1u : 0u, msg.text);
            memset(&reply, 0, sizeof(reply));
            reply.arg0 = 0;
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
        } else if (type == MSG_ALARM_GET) {
            alarm_snapshot_t snap;
            pthread_mutex_lock(&g_mu);
            alarm_snapshot(&g_rack, &snap);
            pthread_mutex_unlock(&g_mu);
            MsgReply(rcvid, 0, &snap, (int)sizeof(snap));
        } else if (type == MSG_ALARM_ACK) {
            simple_msg_t reply;
            pthread_mutex_lock(&g_mu);
            alarm_acknowledge(&g_rack);
            pthread_mutex_unlock(&g_mu);
            log_event(ALARM_PRIO_LOW, ALARM_NONE, 0, "audio acknowledged");
            memset(&reply, 0, sizeof(reply));
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
        } else if (type == MSG_ALARM_RESET) {
            simple_msg_t reply;
            int code;
            pthread_mutex_lock(&g_mu);
            /* Operator reset: drop latched alarms. A sensor that is still
             * in fault raises them again on the next report. */
            for (code = 1; code <= ALARM_ATTENTION; code++) {
                alarm_clear_condition(&g_rack, code);
            }
            alarm_reset(&g_rack);
            pthread_mutex_unlock(&g_mu);
            log_event(ALARM_PRIO_LOW, ALARM_NONE, 0, "alarms reset");
            memset(&reply, 0, sizeof(reply));
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
        } else if (type == MSG_STATUS_UPDATE) {
            status_msg_t msg;
            simple_msg_t reply;
            memset(&msg, 0, sizeof(msg));
            memcpy(&msg, buf, sizeof(msg) < sizeof(buf) ? sizeof(msg) : sizeof(buf));
            pthread_mutex_lock(&g_mu);
            g_pump = msg.status;
            g_have_pump = 1;
            pthread_mutex_unlock(&g_mu);
            memset(&reply, 0, sizeof(reply));
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
        } else if (type == MSG_PING) {
            simple_msg_t reply;
            memset(&reply, 0, sizeof(reply));
            reply.arg0 = 1;
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
        } else if (type == MSG_SHUTDOWN) {
            simple_msg_t reply;
            memset(&reply, 0, sizeof(reply));
            MsgReply(rcvid, 0, &reply, (int)sizeof(reply));
            log_event(ALARM_PRIO_NONE, ALARM_NONE, 0, "alarmd stopping");
            hashlog_close(g_log);
            g_log = NULL;
            fprintf(stderr, "alarmd: shutdown\n");
            name_detach(att, 0);
            exit(0);
        } else {
            MsgReply(rcvid, ENOSYS, NULL, 0);
        }
    }
}
