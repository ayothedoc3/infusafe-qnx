/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 *
 * Simulation only. Not a medical device. Not for clinical use.
 *
 * In-process pulses plus Unix-domain sockets that follow the Neutrino
 * MsgSend / MsgReceive / MsgReply / MsgSendPulse shapes closely enough
 * for the same service loops to run on Linux. This is not a Neutrino
 * emulator: there is no kernel scheduling inheritance and no real
 * resource manager. Those paths are the QNX sources.
 */
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define SHIM_MAGIC      0x49465158u
#define SHIM_KIND_MSG   1
#define SHIM_KIND_PULSE 2
#define SHIM_KIND_REPLY 3

#define SHIM_MAX_CH      16
#define SHIM_MAX_CLIENTS 24
#define SHIM_MAX_CONN    64
#define SHIM_MAX_MSG     2048
#define SHIM_MAX_PULSES  128

#define ST_EMPTY      0
#define ST_READY      1
#define ST_INSERVICE  2

typedef struct frame_hdr {
    uint32_t magic;
    uint16_t kind;
    uint16_t reserved;
    int32_t status;
    int32_t pulse_code;
    int32_t pulse_value;
    int32_t pulse_prio;
    uint32_t nbytes;
} frame_hdr_t;

typedef struct client {
    int fd;
    int alive;
    int scoid;
    pid_t pid;
    int state;
    uint8_t msg[SHIM_MAX_MSG];
    uint32_t msg_len;
    uint8_t acc[sizeof(frame_hdr_t) + SHIM_MAX_MSG];
    uint32_t acc_len;
} client_t;

typedef struct channel {
    int used;
    unsigned flags;
    int listen_fd;
    int wake_r;
    int wake_w;
    char path[108];
    client_t clients[SHIM_MAX_CLIENTS];
    struct _pulse pulses[SHIM_MAX_PULSES];
    int pq_h;
    int pq_n;
    pthread_mutex_t mu;
    int next_scoid;
} channel_t;

typedef struct conn {
    int used;
    int kind; /* 1 = local channel, 2 = remote socket */
    int fd;
    int chid;
} conn_t;

static channel_t g_ch[SHIM_MAX_CH];
static conn_t g_conn[SHIM_MAX_CONN];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static int g_scoid = 1;

static void shim_once(void)
{
    signal(SIGPIPE, SIG_IGN);
    mkdir("/tmp/infusafe", 0777);
}

static void shim_init(void)
{
    pthread_once(&g_once, shim_once);
}

static channel_t *chid_to_ch(int chid)
{
    if (chid < 1 || chid > SHIM_MAX_CH || !g_ch[chid - 1].used) {
        return NULL;
    }
    return &g_ch[chid - 1];
}

static conn_t *coid_to_conn(int coid)
{
    if (coid < 1 || coid > SHIM_MAX_CONN || !g_conn[coid - 1].used) {
        return NULL;
    }
    return &g_conn[coid - 1];
}

static int set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static int write_full(int fd, const void *buf, size_t n)
{
    const char *p = (const char *)buf;
    size_t off = 0;
    while (off < n) {
        ssize_t w = send(fd, p + off, n - off, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (w == 0) {
            errno = EPIPE;
            return -1;
        }
        off += (size_t)w;
    }
    return 0;
}

static int read_full_deadline(int fd, void *buf, size_t n, uint64_t deadline_ns)
{
    char *p = (char *)buf;
    size_t off = 0;
    while (off < n) {
        struct pollfd pfd;
        int wait_ms;
        uint64_t now;
        ssize_t r;
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        now = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
        if (deadline_ns != 0 && now >= deadline_ns) {
            errno = ETIMEDOUT;
            return -1;
        }
        if (deadline_ns == 0) {
            wait_ms = -1;
        } else {
            uint64_t left = deadline_ns - now;
            wait_ms = (int)(left / 1000000ull);
            if (wait_ms < 1) {
                wait_ms = 1;
            }
        }
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        r = poll(&pfd, 1, wait_ms);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (r == 0) {
            continue;
        }
        r = recv(fd, p + off, n - off, 0);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (r == 0) {
            errno = ECONNRESET;
            return -1;
        }
        off += (size_t)r;
    }
    return 0;
}

static void wake_channel(channel_t *ch)
{
    char b = 1;
    ssize_t w = write(ch->wake_w, &b, 1);
    (void)w;
}

static int enqueue_pulse(channel_t *ch, int code, int value, int scoid, int prio)
{
    struct _pulse *p;
    int idx;
    if (ch->pq_n >= SHIM_MAX_PULSES) {
        errno = EAGAIN;
        return -1;
    }
    idx = (ch->pq_h + ch->pq_n) % SHIM_MAX_PULSES;
    p = &ch->pulses[idx];
    memset(p, 0, sizeof(*p));
    p->type = _PULSE_TYPE;
    p->code = (int8_t)code;
    p->value.sival_int = value;
    p->scoid = scoid;
    (void)prio;
    ch->pq_n++;
    wake_channel(ch);
    return 0;
}

static void shift_acc(client_t *c, uint32_t n)
{
    if (n >= c->acc_len) {
        c->acc_len = 0;
        return;
    }
    memmove(c->acc, c->acc + n, c->acc_len - n);
    c->acc_len -= n;
}

static void promote_acc(channel_t *ch, client_t *c)
{
    while (c->alive && c->state == ST_EMPTY && c->acc_len >= sizeof(frame_hdr_t)) {
        frame_hdr_t hdr;
        uint32_t need;
        memcpy(&hdr, c->acc, sizeof(hdr));
        if (hdr.magic != SHIM_MAGIC || hdr.nbytes > SHIM_MAX_MSG) {
            c->alive = 0;
            close(c->fd);
            c->fd = -1;
            enqueue_pulse(ch, _PULSE_CODE_DISCONNECT, c->scoid, c->scoid, 0);
            return;
        }
        need = (uint32_t)sizeof(hdr) + hdr.nbytes;
        if (c->acc_len < need) {
            return;
        }
        if (hdr.kind == SHIM_KIND_PULSE) {
            enqueue_pulse(ch, hdr.pulse_code, hdr.pulse_value, c->scoid, hdr.pulse_prio);
            shift_acc(c, need);
            continue;
        }
        if (hdr.kind == SHIM_KIND_MSG) {
            memcpy(c->msg, c->acc + sizeof(hdr), hdr.nbytes);
            c->msg_len = hdr.nbytes;
            c->state = ST_READY;
            shift_acc(c, need);
            wake_channel(ch);
            return;
        }
        /* Unexpected reply on a server socket: drop the client. */
        c->alive = 0;
        close(c->fd);
        c->fd = -1;
        enqueue_pulse(ch, _PULSE_CODE_DISCONNECT, c->scoid, c->scoid, 0);
        return;
    }
}

static void ingest(channel_t *ch, client_t *c)
{
    while (c->alive && c->acc_len < sizeof(c->acc)) {
        ssize_t r = recv(c->fd, c->acc + c->acc_len, sizeof(c->acc) - c->acc_len, 0);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            c->alive = 0;
            close(c->fd);
            c->fd = -1;
            enqueue_pulse(ch, _PULSE_CODE_DISCONNECT, c->scoid, c->scoid, 0);
            return;
        }
        if (r == 0) {
            c->alive = 0;
            close(c->fd);
            c->fd = -1;
            enqueue_pulse(ch, _PULSE_CODE_DISCONNECT, c->scoid, c->scoid, 0);
            return;
        }
        c->acc_len += (uint32_t)r;
    }
    promote_acc(ch, c);
}

static int accept_one(channel_t *ch)
{
    struct sockaddr_un addr;
    socklen_t len = sizeof(addr);
    int fd = accept(ch->listen_fd, (struct sockaddr *)&addr, &len);
    struct ucred cred;
    socklen_t clen = sizeof(cred);
    int slot = -1;
    int i;
    if (fd < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    set_nonblock(fd);
    for (i = 0; i < SHIM_MAX_CLIENTS; i++) {
        if (!ch->clients[i].alive && ch->clients[i].state == ST_EMPTY && ch->clients[i].fd < 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        close(fd);
        errno = EAGAIN;
        return -1;
    }
    memset(&ch->clients[slot], 0, sizeof(ch->clients[slot]));
    ch->clients[slot].fd = fd;
    ch->clients[slot].alive = 1;
    ch->clients[slot].scoid = __sync_fetch_and_add(&g_scoid, 1);
    ch->clients[slot].pid = 0;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) == 0) {
        ch->clients[slot].pid = cred.pid;
    }
    return 0;
}

static client_t *find_client_by_scoid(channel_t *ch, int scoid)
{
    int i;
    for (i = 0; i < SHIM_MAX_CLIENTS; i++) {
        if (ch->clients[i].scoid == scoid &&
            (ch->clients[i].alive || ch->clients[i].state == ST_INSERVICE)) {
            return &ch->clients[i];
        }
    }
    return NULL;
}

int ChannelCreate(unsigned flags)
{
    int i;
    int pipes[2];
    shim_init();
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < SHIM_MAX_CH; i++) {
        if (!g_ch[i].used) {
            break;
        }
    }
    if (i == SHIM_MAX_CH) {
        pthread_mutex_unlock(&g_mu);
        errno = EAGAIN;
        return -1;
    }
    memset(&g_ch[i], 0, sizeof(g_ch[i]));
    if (pipe(pipes) != 0) {
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    set_nonblock(pipes[0]);
    set_nonblock(pipes[1]);
    g_ch[i].used = 1;
    g_ch[i].flags = flags;
    g_ch[i].listen_fd = -1;
    g_ch[i].wake_r = pipes[0];
    g_ch[i].wake_w = pipes[1];
    pthread_mutex_init(&g_ch[i].mu, NULL);
    {
        int c;
        for (c = 0; c < SHIM_MAX_CLIENTS; c++) {
            g_ch[i].clients[c].fd = -1;
        }
    }
    pthread_mutex_unlock(&g_mu);
    return i + 1;
}

int ChannelDestroy(int chid)
{
    channel_t *ch = chid_to_ch(chid);
    int i;
    if (ch == NULL) {
        errno = EINVAL;
        return -1;
    }
    pthread_mutex_lock(&ch->mu);
    if (ch->listen_fd >= 0) {
        close(ch->listen_fd);
        if (ch->path[0] != '\0') {
            unlink(ch->path);
        }
    }
    for (i = 0; i < SHIM_MAX_CLIENTS; i++) {
        if (ch->clients[i].fd >= 0) {
            close(ch->clients[i].fd);
        }
    }
    close(ch->wake_r);
    close(ch->wake_w);
    pthread_mutex_unlock(&ch->mu);
    pthread_mutex_destroy(&ch->mu);
    pthread_mutex_lock(&g_mu);
    ch->used = 0;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

int ConnectAttach(uint32_t nd, pid_t pid, int chid, unsigned index, int flags)
{
    int i;
    (void)nd;
    (void)index;
    (void)flags;
    shim_init();
    if (chid_to_ch(chid) == NULL) {
        errno = ESRCH;
        return -1;
    }
    if (pid != 0 && pid != getpid()) {
        errno = ENOTSUP;
        return -1;
    }
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < SHIM_MAX_CONN; i++) {
        if (!g_conn[i].used) {
            g_conn[i].used = 1;
            g_conn[i].kind = 1;
            g_conn[i].fd = -1;
            g_conn[i].chid = chid;
            pthread_mutex_unlock(&g_mu);
            return i + 1;
        }
    }
    pthread_mutex_unlock(&g_mu);
    errno = EAGAIN;
    return -1;
}

int ConnectDetach(int coid)
{
    conn_t *c;
    pthread_mutex_lock(&g_mu);
    c = coid_to_conn(coid);
    if (c == NULL) {
        pthread_mutex_unlock(&g_mu);
        errno = EINVAL;
        return -1;
    }
    if (c->kind == 2 && c->fd >= 0) {
        close(c->fd);
    }
    c->used = 0;
    c->fd = -1;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

int MsgSendPulse(int coid, int priority, int code, int value)
{
    conn_t *c;
    channel_t *ch;
    frame_hdr_t hdr;
    int rc;
    shim_init();
    pthread_mutex_lock(&g_mu);
    c = coid_to_conn(coid);
    if (c == NULL) {
        pthread_mutex_unlock(&g_mu);
        errno = EBADF;
        return -1;
    }
    if (c->kind == 1) {
        int chid = c->chid;
        pthread_mutex_unlock(&g_mu);
        ch = chid_to_ch(chid);
        if (ch == NULL) {
            errno = EBADF;
            return -1;
        }
        pthread_mutex_lock(&ch->mu);
        rc = enqueue_pulse(ch, code, value, 0, priority);
        pthread_mutex_unlock(&ch->mu);
        return rc;
    }
    if (c->fd < 0) {
        pthread_mutex_unlock(&g_mu);
        errno = EBADF;
        return -1;
    }
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = SHIM_MAGIC;
    hdr.kind = SHIM_KIND_PULSE;
    hdr.pulse_code = code;
    hdr.pulse_value = value;
    hdr.pulse_prio = priority;
    hdr.nbytes = 0;
    rc = write_full(c->fd, &hdr, sizeof(hdr));
    pthread_mutex_unlock(&g_mu);
    if (rc != 0) {
        ConnectDetach(coid);
    }
    return rc;
}

static int msg_send(int coid, const void *smsg, int sbytes, void *rmsg, int rbytes,
                    uint64_t timeout_ns, int use_timeout)
{
    conn_t *c;
    frame_hdr_t hdr;
    frame_hdr_t rh;
    uint64_t deadline = 0;
    int fd;

    if (sbytes < 0 || rbytes < 0 || (sbytes > 0 && smsg == NULL)) {
        errno = EINVAL;
        return -1;
    }
    if ((uint32_t)sbytes > SHIM_MAX_MSG) {
        errno = EMSGSIZE;
        return -1;
    }
    shim_init();
    if (use_timeout && timeout_ns > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        deadline = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec + timeout_ns;
    }
    pthread_mutex_lock(&g_mu);
    c = coid_to_conn(coid);
    if (c == NULL || c->kind != 2 || c->fd < 0) {
        pthread_mutex_unlock(&g_mu);
        errno = EBADF;
        return -1;
    }
    fd = c->fd;
    pthread_mutex_unlock(&g_mu);

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = SHIM_MAGIC;
    hdr.kind = SHIM_KIND_MSG;
    hdr.nbytes = (uint32_t)sbytes;
    if (write_full(fd, &hdr, sizeof(hdr)) != 0 ||
        (sbytes > 0 && write_full(fd, smsg, (size_t)sbytes) != 0)) {
        /* A partial write desynchronises the stream. The coid is dead. */
        ConnectDetach(coid);
        return -1;
    }
    if (read_full_deadline(fd, &rh, sizeof(rh), deadline) != 0) {
        ConnectDetach(coid);
        return -1;
    }
    if (rh.magic != SHIM_MAGIC || rh.kind != SHIM_KIND_REPLY) {
        errno = EPROTO;
        ConnectDetach(coid);
        return -1;
    }
    if (rh.nbytes > 0) {
        uint8_t tmp[SHIM_MAX_MSG];
        if (rh.nbytes > SHIM_MAX_MSG) {
            errno = EMSGSIZE;
            ConnectDetach(coid);
            return -1;
        }
        if (read_full_deadline(fd, tmp, rh.nbytes, deadline) != 0) {
            ConnectDetach(coid);
            return -1;
        }
        if (rmsg != NULL && rbytes > 0) {
            uint32_t n = rh.nbytes;
            if (n > (uint32_t)rbytes) {
                n = (uint32_t)rbytes;
            }
            memcpy(rmsg, tmp, n);
        }
    }
    return rh.status;
}

int MsgSend(int coid, const void *smsg, int sbytes, void *rmsg, int rbytes)
{
    return msg_send(coid, smsg, sbytes, rmsg, rbytes, 0, 0);
}

int MsgSendTimeout(int coid, const void *smsg, int sbytes, void *rmsg, int rbytes,
                   uint64_t timeout_ns)
{
    return msg_send(coid, smsg, sbytes, rmsg, rbytes, timeout_ns, 1);
}

int MsgReceive(int chid, void *msg, int bytes, struct _msg_info *info)
{
    channel_t *ch = chid_to_ch(chid);
    if (ch == NULL || msg == NULL || bytes < (int)sizeof(struct _pulse)) {
        errno = EINVAL;
        return -1;
    }
    for (;;) {
        int i;
        pthread_mutex_lock(&ch->mu);
        if (ch->pq_n > 0) {
            struct _pulse p = ch->pulses[ch->pq_h];
            ch->pq_h = (ch->pq_h + 1) % SHIM_MAX_PULSES;
            ch->pq_n--;
            pthread_mutex_unlock(&ch->mu);
            memcpy(msg, &p, sizeof(p) < (size_t)bytes ? sizeof(p) : (size_t)bytes);
            if (info != NULL) {
                memset(info, 0, sizeof(*info));
                info->scoid = p.scoid;
                info->chid = chid;
            }
            return 0;
        }
        for (i = 0; i < SHIM_MAX_CLIENTS; i++) {
            client_t *c = &ch->clients[i];
            if (c->state == ST_READY) {
                int n = (int)c->msg_len;
                if (n > bytes) {
                    n = bytes;
                }
                memcpy(msg, c->msg, (size_t)n);
                c->state = ST_INSERVICE;
                if (info != NULL) {
                    memset(info, 0, sizeof(*info));
                    info->pid = c->pid;
                    info->scoid = c->scoid;
                    info->msglen = (int32_t)c->msg_len;
                    info->chid = chid;
                }
                {
                    int rcvid = c->scoid;
                    pthread_mutex_unlock(&ch->mu);
                    return rcvid;
                }
            }
        }
        pthread_mutex_unlock(&ch->mu);

        {
            struct pollfd pfds[SHIM_MAX_CLIENTS + 2];
            int np = 0;
            int listen_idx = -1;
            int wake_idx = -1;
            int map[SHIM_MAX_CLIENTS + 2];
            int pr;
            pthread_mutex_lock(&ch->mu);
            if (ch->listen_fd >= 0) {
                pfds[np].fd = ch->listen_fd;
                pfds[np].events = POLLIN;
                pfds[np].revents = 0;
                map[np] = -1;
                listen_idx = np;
                np++;
            }
            pfds[np].fd = ch->wake_r;
            pfds[np].events = POLLIN;
            pfds[np].revents = 0;
            map[np] = -2;
            wake_idx = np;
            np++;
            for (i = 0; i < SHIM_MAX_CLIENTS; i++) {
                if (ch->clients[i].alive && ch->clients[i].fd >= 0) {
                    pfds[np].fd = ch->clients[i].fd;
                    pfds[np].events = POLLIN;
                    pfds[np].revents = 0;
                    map[np] = i;
                    np++;
                }
            }
            pthread_mutex_unlock(&ch->mu);
            pr = poll(pfds, (nfds_t)np, -1);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return -1;
            }
            pthread_mutex_lock(&ch->mu);
            if (wake_idx >= 0 && (pfds[wake_idx].revents & POLLIN)) {
                char buf[64];
                ssize_t r;
                do {
                    r = read(ch->wake_r, buf, sizeof(buf));
                } while (r > 0);
            }
            if (listen_idx >= 0 && (pfds[listen_idx].revents & POLLIN)) {
                accept_one(ch);
            }
            for (i = 0; i < np; i++) {
                if (map[i] >= 0 && (pfds[i].revents & (POLLIN | POLLHUP | POLLERR))) {
                    ingest(ch, &ch->clients[map[i]]);
                }
            }
            (void)wake_idx;
            pthread_mutex_unlock(&ch->mu);
        }
    }
}

int MsgReceivePulse(int chid, void *pulse, int bytes, struct _msg_info *info)
{
    int rc = MsgReceive(chid, pulse, bytes, info);
    if (rc > 0) {
        MsgReply(rc, ENOSYS, NULL, 0);
        errno = EPROTO;
        return -1;
    }
    return rc;
}

int MsgReply(int rcvid, int status, const void *msg, int bytes)
{
    int i;
    if (bytes < 0 || (bytes > 0 && msg == NULL)) {
        errno = EINVAL;
        return -1;
    }
    if ((uint32_t)bytes > SHIM_MAX_MSG) {
        errno = EMSGSIZE;
        return -1;
    }
    for (i = 0; i < SHIM_MAX_CH; i++) {
        channel_t *ch;
        client_t *c;
        frame_hdr_t hdr;
        int fd;
        pthread_mutex_lock(&g_mu);
        if (!g_ch[i].used) {
            pthread_mutex_unlock(&g_mu);
            continue;
        }
        ch = &g_ch[i];
        pthread_mutex_unlock(&g_mu);
        pthread_mutex_lock(&ch->mu);
        c = find_client_by_scoid(ch, rcvid);
        if (c == NULL || c->state != ST_INSERVICE) {
            pthread_mutex_unlock(&ch->mu);
            continue;
        }
        fd = c->fd;
        c->state = ST_EMPTY;
        promote_acc(ch, c);
        pthread_mutex_unlock(&ch->mu);
        if (fd < 0) {
            return 0;
        }
        memset(&hdr, 0, sizeof(hdr));
        hdr.magic = SHIM_MAGIC;
        hdr.kind = SHIM_KIND_REPLY;
        hdr.status = status;
        hdr.nbytes = (uint32_t)bytes;
        if (write_full(fd, &hdr, sizeof(hdr)) != 0) {
            return -1;
        }
        if (bytes > 0 && write_full(fd, msg, (size_t)bytes) != 0) {
            return -1;
        }
        return 0;
    }
    errno = ESRCH;
    return -1;
}

static void socket_name(const char *name, char *out, size_t outlen)
{
    size_t j = 0;
    size_t i;
    const char *prefix = "/tmp/infusafe/ns_";
    for (i = 0; prefix[i] != '\0' && j + 1 < outlen; i++) {
        out[j++] = prefix[i];
    }
    for (i = 0; name[i] != '\0' && j + 6 < outlen; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9'))) {
            c = '_';
        }
        out[j++] = c;
    }
    {
        const char *suf = ".sock";
        for (i = 0; suf[i] != '\0' && j + 1 < outlen; i++) {
            out[j++] = suf[i];
        }
    }
    out[j] = '\0';
}

name_attach_t *name_attach(dispatch_t *dpp, const char *path, unsigned flags)
{
    name_attach_t *att;
    channel_t *ch;
    int chid;
    int fd;
    struct sockaddr_un addr;
    (void)dpp;
    (void)flags;
    if (path == NULL || path[0] == '\0') {
        errno = EINVAL;
        return NULL;
    }
    chid = ChannelCreate(_NTO_CHF_DISCONNECT | _NTO_CHF_COID_DISCONNECT);
    if (chid < 0) {
        return NULL;
    }
    ch = chid_to_ch(chid);
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        ChannelDestroy(chid);
        return NULL;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    socket_name(path, ch->path, sizeof(ch->path));
    if (strlen(ch->path) >= sizeof(addr.sun_path)) {
        close(fd);
        ChannelDestroy(chid);
        errno = ENAMETOOLONG;
        return NULL;
    }
    memcpy(addr.sun_path, ch->path, strlen(ch->path) + 1);
    unlink(ch->path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        ChannelDestroy(chid);
        return NULL;
    }
    chmod(ch->path, 0666);
    if (listen(fd, 16) != 0) {
        unlink(ch->path);
        close(fd);
        ChannelDestroy(chid);
        return NULL;
    }
    set_nonblock(fd);
    ch->listen_fd = fd;
    att = (name_attach_t *)calloc(1, sizeof(*att));
    if (att == NULL) {
        ChannelDestroy(chid);
        return NULL;
    }
    att->chid = chid;
    return att;
}

int name_detach(name_attach_t *attach, unsigned flags)
{
    (void)flags;
    if (attach == NULL) {
        errno = EINVAL;
        return -1;
    }
    ChannelDestroy(attach->chid);
    free(attach);
    return 0;
}

int name_open(const char *name, int flags)
{
    char path[108];
    struct sockaddr_un addr;
    int fd;
    int i;
    (void)flags;
    if (name == NULL) {
        errno = EINVAL;
        return -1;
    }
    shim_init();
    socket_name(name, path, sizeof(path));
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(addr.sun_path, path, strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < SHIM_MAX_CONN; i++) {
        if (!g_conn[i].used) {
            g_conn[i].used = 1;
            g_conn[i].kind = 2;
            g_conn[i].fd = fd;
            g_conn[i].chid = -1;
            pthread_mutex_unlock(&g_mu);
            return i + 1;
        }
    }
    pthread_mutex_unlock(&g_mu);
    close(fd);
    errno = EAGAIN;
    return -1;
}

int name_close(int coid)
{
    return ConnectDetach(coid);
}
