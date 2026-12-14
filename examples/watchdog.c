/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * Codelab sample: a parent channel, a child that heartbeats with
 * MsgSendPulse, and a _PULSE_CODE_DISCONNECT when the child is killed.
 * On QNX this is the kernel. On Linux, port/linux answers the same
 * calls. See docs/codelab.md.
 */
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

#define WD_NAME "infusafe_wd_demo"

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void *timeout_thread(void *arg)
{
    (void)arg;
    sleep(3);
    fprintf(stderr, "watchdog: timed out waiting for a pulse\n");
    _exit(1);
    return NULL;
}

static int run_child(void)
{
    int coid;
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 50000000L;
    nanosleep(&ts, NULL);
    coid = name_open(WD_NAME, 0);
    if (coid < 0) {
        fprintf(stderr, "child: name_open failed (%s)\n", strerror(errno));
        return 1;
    }
    if (MsgSendPulse(coid, 10, 1, 7) != 0) {
        fprintf(stderr, "child: pulse failed\n");
        return 1;
    }
    for (;;) {
        pause();
    }
    return 0;
}

int main(int argc, char **argv)
{
    name_attach_t *att;
    pid_t child;
    pthread_t timer;
    int saw_hb = 0;
    uint64_t t_kill = 0;
    if (argc > 1 && strcmp(argv[1], "--child") == 0) {
        return run_child();
    }
    if (pthread_create(&timer, NULL, timeout_thread, NULL) != 0) {
        return 1;
    }
    att = name_attach(NULL, WD_NAME, 0);
    if (att == NULL) {
        perror("name_attach");
        return 1;
    }
    child = fork();
    if (child < 0) {
        perror("fork");
        return 1;
    }
    if (child == 0) {
        char *child_argv[] = {argv[0], "--child", NULL};
        execv(argv[0], child_argv);
        perror("execv");
        _exit(127);
    }
    for (;;) {
        uint8_t buf[256];
        int rcvid = MsgReceive(att->chid, buf, (int)sizeof(buf), NULL);
        if (rcvid == 0) {
            struct _pulse *pulse = (struct _pulse *)buf;
            if (pulse->code == 1 && !saw_hb) {
                saw_hb = 1;
                printf("heartbeat value=%d\n", pulse->value.sival_int);
                t_kill = now_ns();
                if (kill(child, SIGKILL) != 0) {
                    perror("kill");
                    return 1;
                }
            } else if (pulse->code == _PULSE_CODE_DISCONNECT && saw_hb) {
                uint64_t us = (now_ns() - t_kill) / 1000ull;
                waitpid(child, NULL, 0);
                printf("disconnect_us=%llu\n", (unsigned long long)us);
                name_detach(att, 0);
                return 0;
            }
        }
    }
}
