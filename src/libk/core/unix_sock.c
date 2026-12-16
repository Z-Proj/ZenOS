/**
 * 
 * @file : /src/libk/core/unix_sock.c
 * @brief : Unix domain sockets - stream/dgram, bind, listen, accept, and socketpairs.
 * 
 * This file is a part of the Zen (ZenOS)
 * Operating System, and is released under
 * the terms of the MIT Licensing : Read
 * LICENSE at the root of the repository.
 * 
 * @copyright (c) 2026
 * @author : Rishies2010
 * 
 */

#include "unix_sock.h"
#include "mem.h"
#include "fd.h"
#include "../../libk/string.h"
#include "../../kernel/sched.h"

#define UNIX_SOCK_STREAM 1
#define UNIX_SOCK_DGRAM  2

#define UNIX_MSG_CTRUNC 0x8
#define UNIX_MSG_TRUNC  0x20

static int unix_sock_is_conn(int type)
{
    return type == UNIX_SOCK_STREAM || type == UNIX_SOCK_SEQPACKET;
}

static int unix_sock_is_packet(int type)
{
    return type == UNIX_SOCK_DGRAM || type == UNIX_SOCK_SEQPACKET;
}

static void unix_sock_release_fds(void *fds, uint32_t n)
{
    fd_entry_t *e = (fd_entry_t *)fds;
    if (!e)
        return;
    for (uint32_t i = 0; i < n; i++)
        fd_entry_release(&e[i]);
    kfree(e);
}

static unix_sock_t unix_sock_pool[UNIX_SOCK_MAX];
static spinlock_t  pool_lock;

static uint32_t unix_sock_ring_write_locked(unix_sock_t *s, const uint8_t *src, uint32_t size)
{
    uint32_t first = UNIX_BUF_SIZE - s->rwrite;
    if (first > size)
        first = size;
    memcpy(s->rbuf + s->rwrite, src, first);
    s->rwrite = (s->rwrite + first) % UNIX_BUF_SIZE;
    if (first == size)
        return first;
    uint32_t second = size - first;
    memcpy(s->rbuf + s->rwrite, src + first, second);
    s->rwrite = (s->rwrite + second) % UNIX_BUF_SIZE;
    return size;
}

static uint32_t unix_sock_ring_read_locked(unix_sock_t *s, uint8_t *dst, uint32_t size)
{
    uint32_t first = UNIX_BUF_SIZE - s->rread;
    if (first > size)
        first = size;
    memcpy(dst, s->rbuf + s->rread, first);
    s->rread = (s->rread + first) % UNIX_BUF_SIZE;
    if (first == size)
        return first;
    uint32_t second = size - first;
    memcpy(dst + first, s->rbuf + s->rread, second);
    s->rread = (s->rread + second) % UNIX_BUF_SIZE;
    return size;
}

static int unix_sock_valid_path(const char *path)
{
    if (!path || path[0] != '/' || path[1] == '\0')
        return 0;

    size_t len = strlen(path);
    if (len >= UNIX_PATH_MAX)
        return 0;

    for (size_t i = 1; i < len; i++)
        if (path[i] == '/')
            return 0;

    return 1;
}

static void unix_sock_copy_path(char *dst, size_t dst_len, const char *src)
{
    if (!dst || dst_len == 0)
        return;

    if (!src)
    {
        dst[0] = '\0';
        return;
    }

    strncpy(dst, src, dst_len - 1);
    dst[dst_len - 1] = '\0';
}

static unix_sock_t *unix_sock_find_by_path_locked(const char *path)
{
    for (int i = 0; i < UNIX_SOCK_MAX; i++)
    {
        unix_sock_t *s = &unix_sock_pool[i];
        if (!s->in_use || !s->registered)
            continue;
        if (strcmp(s->path, path) == 0)
            return s;
    }

    return NULL;
}

void unix_sock_init(void)
{
    spinlock_init(&pool_lock);
    memset(unix_sock_pool, 0, sizeof(unix_sock_pool));
}

unix_sock_t *unix_sock_alloc(void)
{
    uint64_t f = spinlock_acquire_irqsave(&pool_lock);

    for (int i = 0; i < UNIX_SOCK_MAX; i++)
    {
        if (unix_sock_pool[i].in_use)
            continue;

        unix_sock_t *s = &unix_sock_pool[i];
        memset(s, 0, sizeof(*s));
        s->in_use = 1;
        s->refcount = 1;
        s->domain = 1;
        s->state = US_IDLE;
        spinlock_init(&s->lock);
        spinlock_release_irqrestore(&pool_lock, f);
        s->rbuf = (uint8_t *)kmalloc(UNIX_BUF_SIZE);
        if (!s->rbuf)
        {
            unix_sock_free(s);
            return NULL;
        }
        return s;
    }

    spinlock_release_irqrestore(&pool_lock, f);
    return NULL;
}

void unix_sock_retain(unix_sock_t *s)
{
    if (!s)
        return;

    uint64_t f = spinlock_acquire_irqsave(&pool_lock);
    if (s->in_use)
        s->refcount++;
    spinlock_release_irqrestore(&pool_lock, f);
}

void unix_sock_free(unix_sock_t *s)
{
    if (!s)
        return;

    uint64_t f = spinlock_acquire_irqsave(&pool_lock);
    if (s->refcount > 0)
        s->refcount--;
    if (s->refcount > 0)
    {
        spinlock_release_irqrestore(&pool_lock, f);
        return;
    }

    void *rec_fds[UNIX_REC_MAX];
    uint32_t rec_n[UNIX_REC_MAX];
    uint32_t rec_cnt = 0;

    spinlock_acquire(&s->lock);
    uint8_t *rbuf = s->rbuf;
    s->rbuf = NULL;
    s->rcount = 0;
    s->read_closed = 1;
    while (s->rec_count)
    {
        unix_rec_t *r = &s->recs[s->rec_head];
        if (r->fds)
        {
            rec_fds[rec_cnt] = r->fds;
            rec_n[rec_cnt] = r->nfds;
            rec_cnt++;
        }
        s->rec_head = (s->rec_head + 1) % UNIX_REC_MAX;
        s->rec_count--;
    }
    spinlock_release(&s->lock);

    s->in_use = 0;
    s->refcount = 0;
    s->acceptconn = 0;
    s->registered = 0;
    s->state = US_CLOSED;
    s->peer = NULL;
    s->path[0] = '\0';
    s->peer_path[0] = '\0';
    spinlock_release_irqrestore(&pool_lock, f);
    kfree(rbuf);
    for (uint32_t i = 0; i < rec_cnt; i++)
        unix_sock_release_fds(rec_fds[i], rec_n[i]);
}

unix_sock_t *unix_sock_find_by_path(const char *path)
{
    if (!unix_sock_valid_path(path))
        return NULL;

    uint64_t f = spinlock_acquire_irqsave(&pool_lock);
    unix_sock_t *s = unix_sock_find_by_path_locked(path);
    spinlock_release_irqrestore(&pool_lock, f);
    return s;
}

int unix_sock_path_exists(const char *path)
{
    if (!unix_sock_valid_path(path))
        return 0;

    uint64_t f = spinlock_acquire_irqsave(&pool_lock);
    int exists = unix_sock_find_by_path_locked(path) != NULL;
    spinlock_release_irqrestore(&pool_lock, f);
    return exists;
}

int unix_sock_unlink_path(const char *path)
{
    if (!unix_sock_valid_path(path))
        return -1;

    uint64_t f = spinlock_acquire_irqsave(&pool_lock);
    unix_sock_t *s = unix_sock_find_by_path_locked(path);
    if (!s)
    {
        spinlock_release_irqrestore(&pool_lock, f);
        return -1;
    }

    s->registered = 0;
    spinlock_release_irqrestore(&pool_lock, f);
    return 0;
}

uint32_t unix_sock_list_paths(char paths[][UNIX_PATH_MAX], uint32_t max_count)
{
    uint32_t count = 0;
    uint64_t f = spinlock_acquire_irqsave(&pool_lock);

    for (int i = 0; i < UNIX_SOCK_MAX && count < max_count; i++)
    {
        unix_sock_t *s = &unix_sock_pool[i];
        if (!s->in_use || !s->registered || s->path[0] == '\0')
            continue;
        unix_sock_copy_path(paths[count], UNIX_PATH_MAX, s->path);
        count++;
    }

    spinlock_release_irqrestore(&pool_lock, f);
    return count;
}

int unix_sock_set_nonblock(unix_sock_t *s, int nonblock)
{
    if (!s)
        return -1;

    uint64_t f = spinlock_acquire_irqsave(&s->lock);
    s->nonblock = !!nonblock;
    spinlock_release_irqrestore(&s->lock, f);
    return 0;
}

int unix_sock_bind(unix_sock_t *s, const char *path)
{
    if (!s || !unix_sock_valid_path(path))
        return -1;

    uint64_t fp = spinlock_acquire_irqsave(&pool_lock);
    if (unix_sock_find_by_path_locked(path))
    {
        spinlock_release_irqrestore(&pool_lock, fp);
        return -1;
    }

    uint64_t fs = spinlock_acquire_irqsave(&s->lock);
    if (s->state != US_IDLE || s->registered)
    {
        spinlock_release_irqrestore(&s->lock, fs);
        spinlock_release_irqrestore(&pool_lock, fp);
        return -1;
    }

    unix_sock_copy_path(s->path, sizeof(s->path), path);
    s->registered = 1;
    s->state = US_BOUND;
    spinlock_release_irqrestore(&s->lock, fs);
    spinlock_release_irqrestore(&pool_lock, fp);
    return 0;
}

int unix_sock_listen(unix_sock_t *s, int backlog)
{
    if (!s)
        return -1;

    uint64_t f = spinlock_acquire_irqsave(&s->lock);
    if (!unix_sock_is_conn(s->type) || s->state != US_BOUND)
    {
        spinlock_release_irqrestore(&s->lock, f);
        return -1;
    }

    if (backlog <= 0)
        backlog = 1;
    if (backlog > UNIX_BACKLOG_MAX)
        backlog = UNIX_BACKLOG_MAX;

    s->acceptconn = 1;
    s->backlog_max = backlog;
    s->backlog_len = 0;
    s->state = US_LISTENING;
    spinlock_release_irqrestore(&s->lock, f);
    return 0;
}

int unix_sock_connect(unix_sock_t *s, const char *path)
{
    if (!s || !unix_sock_valid_path(path))
        return -1;

    unix_sock_t *server = unix_sock_find_by_path(path);
    if (!server)
        return -1;

    if (s->type != server->type)
        return -1;

    if (unix_sock_is_conn(s->type))
    {
        unix_sock_t *child = unix_sock_alloc();
        if (!child)
            return -1;

        uint64_t fs = spinlock_acquire_irqsave(&server->lock);
        if (!server->acceptconn || server->state != US_LISTENING ||
            server->backlog_len >= server->backlog_max)
        {
            spinlock_release_irqrestore(&server->lock, fs);
            unix_sock_free(child);
            return -1;
        }

        uint64_t fc = spinlock_acquire_irqsave(&s->lock);
        if (!(s->state == US_IDLE || s->state == US_BOUND))
        {
            spinlock_release_irqrestore(&s->lock, fc);
            spinlock_release_irqrestore(&server->lock, fs);
            unix_sock_free(child);
            return -1;
        }

        child->domain = s->domain;
        child->type = server->type;
        child->state = US_CONNECTED;
        child->peer = s;
        child->nonblock = server->nonblock;
        unix_sock_copy_path(child->path, sizeof(child->path), server->path);
        unix_sock_copy_path(child->peer_path, sizeof(child->peer_path), s->path);

        s->peer = child;
        s->state = US_CONNECTED;
        unix_sock_copy_path(s->peer_path, sizeof(s->peer_path), server->path);

        server->backlog[server->backlog_len++] = child;
        spinlock_release_irqrestore(&s->lock, fc);
        spinlock_release_irqrestore(&server->lock, fs);
        sched_wake_io();
        return 0;
    }

    uint64_t fs = spinlock_acquire_irqsave(&server->lock);
    uint64_t fc = spinlock_acquire_irqsave(&s->lock);
    if (!(s->state == US_IDLE || s->state == US_BOUND) || server->acceptconn)
    {
        spinlock_release_irqrestore(&s->lock, fc);
        spinlock_release_irqrestore(&server->lock, fs);
        return -1;
    }

    s->peer = server;
    s->state = US_CONNECTED;
    unix_sock_copy_path(s->peer_path, sizeof(s->peer_path), server->path);
    spinlock_release_irqrestore(&s->lock, fc);
    spinlock_release_irqrestore(&server->lock, fs);
    return 0;
}

unix_sock_t *unix_sock_accept(unix_sock_t *s)
{
    if (!s)
        return NULL;

    for (;;)
    {
        uint32_t seq = sched_io_seq();
        uint64_t f = spinlock_acquire_irqsave(&s->lock);
        if (!unix_sock_is_conn(s->type) || !s->acceptconn)
        {
            spinlock_release_irqrestore(&s->lock, f);
            return NULL;
        }

        if (s->backlog_len > 0)
        {
            unix_sock_t *conn = s->backlog[0];
            for (int i = 1; i < s->backlog_len; i++)
                s->backlog[i - 1] = s->backlog[i];
            s->backlog_len--;
            spinlock_release_irqrestore(&s->lock, f);
            return conn;
        }

        spinlock_release_irqrestore(&s->lock, f);
        if (s->nonblock)
            return NULL;
        sched_wait_io(seq, 20);
    }
}

static int unix_sock_write_locked(unix_sock_t *dst, const uint8_t *src, size_t len, int nonblock)
{
    size_t written = 0;

    while (written < len)
    {
        uint32_t seq = sched_io_seq();
        uint64_t f = spinlock_acquire_irqsave(&dst->lock);
        if (dst->read_closed || !dst->rbuf)
        {
            spinlock_release_irqrestore(&dst->lock, f);
            return written > 0 ? (int)written : -1;
        }

        uint32_t space = UNIX_BUF_SIZE - dst->rcount;
        if (space > len - written)
            space = (uint32_t)(len - written);
        if (space)
        {
            written += unix_sock_ring_write_locked(dst, src + written, space);
            dst->rcount += space;
            dst->wtotal += space;
        }

        spinlock_release_irqrestore(&dst->lock, f);
        if (space)
            sched_wake_io();
        if (written < len)
        {
            if (nonblock)
                break;
            if (!space)
                sched_wait_io(seq, 20);
        }
    }

    return (int)written;
}

static int unix_sock_enqueue_msg(unix_sock_t *dst, const uint8_t *src, size_t len, void *fds, uint32_t nfds, int packet, int nonblock)
{
    if (len > UNIX_BUF_SIZE)
        return -90;
    if (!packet && len == 0)
        return -22;

    int need_rec = packet || nfds;

    for (;;)
    {
        uint32_t seq = sched_io_seq();
        uint64_t f = spinlock_acquire_irqsave(&dst->lock);
        if (dst->read_closed || !dst->rbuf)
        {
            spinlock_release_irqrestore(&dst->lock, f);
            return -32;
        }

        if (UNIX_BUF_SIZE - dst->rcount >= len && (!need_rec || dst->rec_count < UNIX_REC_MAX))
        {
            if (need_rec)
            {
                unix_rec_t *r = &dst->recs[(dst->rec_head + dst->rec_count) % UNIX_REC_MAX];
                r->start = dst->wtotal;
                r->len = (uint32_t)len;
                r->nfds = nfds;
                r->fds = fds;
                dst->rec_count++;
            }
            if (len)
            {
                unix_sock_ring_write_locked(dst, src, (uint32_t)len);
                dst->rcount += (uint32_t)len;
                dst->wtotal += len;
            }
            spinlock_release_irqrestore(&dst->lock, f);
            sched_wake_io();
            return (int)len;
        }

        spinlock_release_irqrestore(&dst->lock, f);
        if (nonblock)
            return -11;
        sched_wait_io(seq, 20);
    }
}

int unix_sock_send_msg(unix_sock_t *s, const void *buf, size_t len, void *fds, uint32_t nfds, const char *path, int nonblock)
{
    if (!s || (!buf && len))
        return -22;
    if (nfds > UNIX_SCM_MAX)
        return -22;

    unix_sock_t *dst = NULL;
    if (unix_sock_is_conn(s->type))
        dst = s->peer;
    else
    {
        if (path && path[0])
            dst = unix_sock_find_by_path(path);
        else
            dst = s->peer;
        if (dst && dst->type != UNIX_SOCK_DGRAM)
            dst = NULL;
    }
    if (!dst)
        return -32;

    if (!unix_sock_is_conn(s->type))
        unix_sock_copy_path(dst->peer_path, sizeof(dst->peer_path), s->path);

    if (nfds == 0 && !unix_sock_is_packet(s->type))
        return unix_sock_write_locked(dst, (const uint8_t *)buf, len, nonblock);

    return unix_sock_enqueue_msg(dst, (const uint8_t *)buf, len, fds, nfds, unix_sock_is_packet(s->type), nonblock);
}

int unix_sock_sendto(unix_sock_t *s, const void *buf, size_t len, const char *path)
{
    if (!s || !buf || len == 0)
        return -1;
    int r = unix_sock_send_msg(s, buf, len, NULL, 0, path, s->nonblock);
    return r < 0 ? -1 : r;
}

int unix_sock_write(unix_sock_t *s, const void *buf, size_t len)
{
    return unix_sock_sendto(s, buf, len, NULL);
}

static void unix_sock_rec_pop_locked(unix_sock_t *s)
{
    s->rec_head = (s->rec_head + 1) % UNIX_REC_MAX;
    s->rec_count--;
}

int unix_sock_recv_msg(unix_sock_t *s, void *buf, size_t len, void *fds_out, uint32_t max_fds, uint32_t *nfds_out, int *flags_out, char *path, size_t path_len, int nonblock)
{
    if (!s || (!buf && len))
        return -22;

    if (nfds_out)
        *nfds_out = 0;
    if (flags_out)
        *flags_out = 0;

    int packet = unix_sock_is_packet(s->type);
    if (!packet && len == 0)
        return 0;

    for (;;)
    {
        uint32_t seq = sched_io_seq();
        uint64_t f = spinlock_acquire_irqsave(&s->lock);
        if (s->rcount > 0 || (packet && s->rec_count > 0))
        {
            uint32_t n = 0;
            int flags = 0;
            void *taken = NULL;
            uint32_t taken_n = 0;
            unix_rec_t *head = s->rec_count ? &s->recs[s->rec_head] : NULL;

            if (packet && head)
            {
                uint32_t msglen = head->len;
                n = msglen < len ? msglen : (uint32_t)len;
                if (n)
                    unix_sock_ring_read_locked(s, (uint8_t *)buf, n);
                if (msglen > n)
                {
                    s->rread = (s->rread + (msglen - n)) % UNIX_BUF_SIZE;
                    flags |= UNIX_MSG_TRUNC;
                }
                s->rcount -= msglen;
                s->rtotal += msglen;
                taken = head->fds;
                taken_n = head->nfds;
                unix_sock_rec_pop_locked(s);
            }
            else
            {
                n = s->rcount < len ? s->rcount : (uint32_t)len;
                if (head)
                {
                    if (head->start > s->rtotal)
                    {
                        uint64_t lim = head->start - s->rtotal;
                        if (n > lim)
                            n = (uint32_t)lim;
                    }
                    else if (fds_out)
                    {
                        taken = head->fds;
                        taken_n = head->nfds;
                        unix_sock_rec_pop_locked(s);
                        head = s->rec_count ? &s->recs[s->rec_head] : NULL;
                        if (head && head->start > s->rtotal && n > head->start - s->rtotal)
                            n = (uint32_t)(head->start - s->rtotal);
                    }
                }
                unix_sock_ring_read_locked(s, (uint8_t *)buf, n);
                s->rcount -= n;
                s->rtotal += n;
            }

            if (path && path_len)
                unix_sock_copy_path(path, path_len, s->peer_path);
            spinlock_release_irqrestore(&s->lock, f);
            sched_wake_io();

            uint32_t give = 0;
            if (taken)
            {
                fd_entry_t *src = (fd_entry_t *)taken;
                give = (fds_out && taken_n < max_fds) ? taken_n : (fds_out ? max_fds : 0);
                for (uint32_t i = 0; i < give; i++)
                    ((fd_entry_t *)fds_out)[i] = src[i];
                for (uint32_t i = give; i < taken_n; i++)
                    fd_entry_release(&src[i]);
                if (give < taken_n)
                    flags |= UNIX_MSG_CTRUNC;
                kfree(src);
            }
            if (nfds_out)
                *nfds_out = give;
            if (flags_out)
                *flags_out = flags;
            return (int)n;
        }

        int closed = s->write_closed || (!s->peer && unix_sock_is_conn(s->type));
        spinlock_release_irqrestore(&s->lock, f);
        if (closed)
            return 0;
        if (nonblock)
            return -11;
        sched_wait_io(seq, 20);
    }
}

int unix_sock_recvfrom(unix_sock_t *s, void *buf, size_t len, char *path, size_t path_len)
{
    if (!s || !buf || len == 0)
        return -1;
    return unix_sock_recv_msg(s, buf, len, NULL, 0, NULL, NULL, path, path_len, s->nonblock);
}

int unix_sock_read(unix_sock_t *s, void *buf, size_t len)
{
    return unix_sock_recvfrom(s, buf, len, NULL, 0);
}

int unix_sock_socketpair(int type, int nonblock, unix_sock_t **a, unix_sock_t **b)
{
    if (!a || !b)
        return -1;
    if (type != UNIX_SOCK_STREAM && type != UNIX_SOCK_DGRAM && type != UNIX_SOCK_SEQPACKET)
        return -1;

    unix_sock_t *left = unix_sock_alloc();
    if (!left)
        return -1;
    unix_sock_t *right = unix_sock_alloc();
    if (!right)
    {
        unix_sock_free(left);
        return -1;
    }

    left->type = type;
    left->nonblock = !!nonblock;
    left->state = US_CONNECTED;
    left->peer = right;

    right->type = type;
    right->nonblock = !!nonblock;
    right->state = US_CONNECTED;
    right->peer = left;

    *a = left;
    *b = right;
    return 0;
}

int unix_sock_getsockname(unix_sock_t *s, char *path, size_t path_len)
{
    if (!s || !path || path_len == 0)
        return -1;
    unix_sock_copy_path(path, path_len, s->path);
    return 0;
}

int unix_sock_getpeername(unix_sock_t *s, char *path, size_t path_len)
{
    if (!s || !path || path_len == 0)
        return -1;
    unix_sock_copy_path(path, path_len, s->peer_path);
    return 0;
}

void unix_sock_shutdown(unix_sock_t *s)
{
    if (!s)
        return;

    uint64_t f = spinlock_acquire_irqsave(&s->lock);
    s->write_closed = 1;
    s->state = US_CLOSED;
    s->acceptconn = 0;
    s->registered = 0;

    for (int i = 0; i < s->backlog_len; i++)
    {
        unix_sock_t *p = s->backlog[i];
        if (!p)
            continue;
        uint64_t fp = spinlock_acquire_irqsave(&p->lock);
        p->write_closed = 1;
        p->state = US_CLOSED;
        if (p->peer)
        {
            unix_sock_t *q = p->peer;
            uint64_t fq = spinlock_acquire_irqsave(&q->lock);
            q->write_closed = 1;
            q->peer = NULL;
            spinlock_release_irqrestore(&q->lock, fq);
        }
        p->peer = NULL;
        spinlock_release_irqrestore(&p->lock, fp);
    }
    s->backlog_len = 0;

    if (s->peer)
    {
        unix_sock_t *p = s->peer;
        s->peer = NULL;
        uint64_t fp = spinlock_acquire_irqsave(&p->lock);
        p->write_closed = 1;
        p->peer = NULL;
        spinlock_release_irqrestore(&p->lock, fp);
    }

    spinlock_release_irqrestore(&s->lock, f);
    sched_wake_io();
}
