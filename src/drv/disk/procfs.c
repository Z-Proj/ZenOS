#include <stdarg.h>
#include "procfs.h"
#include "vfs_mount.h"
#include "../../libk/string.h"
#include "../../libk/core/mem.h"
#include "../../libk/core/fd.h"
#include "../../kernel/sched.h"

#define PROC_MAX_PIDS 512
#define PROC_PAGE 4096

typedef enum
{
    PN_NONE,
    PN_ROOT,
    PN_PIDDIR,
    PN_ROOTFILE,
    PN_PIDFILE
} pnode_type_t;

typedef struct
{
    pnode_type_t type;
    uint64_t pid;
    int file;
} pnode_t;

enum
{
    RF_UPTIME,
    RF_LOADAVG,
    RF_MEMINFO,
    RF_STAT,
    RF_MOUNTS,
    RF_COUNT
};

enum
{
    PF_STAT,
    PF_STATUS,
    PF_CMDLINE,
    PF_COMM,
    PF_COUNT
};

static const char *root_files[RF_COUNT] = {"uptime", "loadavg", "meminfo", "stat", "mounts"};
static const char *pid_files[PF_COUNT] = {"stat", "status", "cmdline", "comm"};

typedef struct
{
    char *buf;
    uint32_t len;
    uint32_t cap;
} out_t;

static void put(out_t *o, const char *fmt, ...)
{
    if (o->len + 1 >= o->cap)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(o->buf + o->len, o->cap - o->len, fmt, ap);
    va_end(ap);
    o->len += (uint32_t)strlen(o->buf + o->len);
}

static int parse_u64(const char *s, uint64_t *out)
{
    if (!*s)
        return 0;
    uint64_t v = 0;
    for (; *s; s++)
    {
        if (*s < '0' || *s > '9')
            return 0;
        v = v * 10 + (uint64_t)(*s - '0');
    }
    *out = v;
    return 1;
}

static int find_name(const char **table, int count, const char *name)
{
    for (int i = 0; i < count; i++)
        if (strcmp(table[i], name) == 0)
            return i;
    return -1;
}

static int proc_parse(const char *path, pnode_t *node)
{
    char buf[128];
    node->type = PN_NONE;
    node->pid = 0;
    node->file = -1;

    while (*path == '/')
        path++;
    size_t n = strlen(path);
    if (n >= sizeof(buf))
        return -1;
    memcpy(buf, path, n + 1);
    while (n > 0 && buf[n - 1] == '/')
        buf[--n] = '\0';

    if (n == 0)
    {
        node->type = PN_ROOT;
        return 0;
    }

    char *rest = buf;
    while (*rest && *rest != '/')
        rest++;
    if (*rest == '/')
        *rest++ = '\0';

    uint64_t pid = 0;
    int is_pid = 0;
    if (strcmp(buf, "self") == 0)
    {
        task_t *cur = sched_current_task();
        if (!cur)
            return -1;
        pid = task_tgid(cur);
        is_pid = 1;
    }
    else if (parse_u64(buf, &pid))
        is_pid = 1;

    if (!is_pid)
    {
        int f = find_name(root_files, RF_COUNT, buf);
        if (f < 0 || *rest)
            return -1;
        node->type = PN_ROOTFILE;
        node->file = f;
        return 0;
    }

    proc_snap_t snap;
    if (sched_proc_snapshot(pid, &snap) != 0)
        return -1;
    node->pid = pid;
    if (!*rest)
    {
        node->type = PN_PIDDIR;
        return 0;
    }
    int f = find_name(pid_files, PF_COUNT, rest);
    if (f < 0)
        return -1;
    node->type = PN_PIDFILE;
    node->file = f;
    return 0;
}

static const char *comm_of(const char *name)
{
    const char *base = name;
    for (const char *p = name; *p; p++)
        if (*p == '/')
            base = p + 1;
    return base;
}

static void gen_uptime(out_t *o)
{
    uint64_t ticks = sched_now_ticks();
    uint32_t cpus = sched_cpu_count();
    uint64_t idle = 0;
    for (uint32_t c = 0; c < cpus; c++)
        idle += ticks * (100 - (uint64_t)sched_cpu_busy_pct(c)) / 100;
    put(o, "%llu.%02llu %llu.%02llu\n",
        (unsigned long long)(ticks / SCHED_HZ),
        (unsigned long long)((ticks % SCHED_HZ) * 100 / SCHED_HZ),
        (unsigned long long)(idle / SCHED_HZ),
        (unsigned long long)((idle % SCHED_HZ) * 100 / SCHED_HZ));
}

static void gen_loadavg(out_t *o)
{
    uint64_t la[3];
    sched_loadavg(la);
    uint64_t pids[PROC_MAX_PIDS];
    uint32_t n = sched_proc_list(pids, PROC_MAX_PIDS);
    uint64_t last = n ? pids[n - 1] : 0;
    put(o, "%u.%02u %u.%02u %u.%02u 1/%u %llu\n",
        (unsigned)(la[0] >> 16), (unsigned)(((la[0] & 0xFFFF) * 100) >> 16),
        (unsigned)(la[1] >> 16), (unsigned)(((la[1] & 0xFFFF) * 100) >> 16),
        (unsigned)(la[2] >> 16), (unsigned)(((la[2] & 0xFFFF) * 100) >> 16),
        (unsigned)sched_task_count(), (unsigned long long)last);
}

static void gen_meminfo(out_t *o)
{
    uint64_t total = get_total_memory() / 1024;
    uint64_t freem = get_free_memory() / 1024;
    put(o, "MemTotal:       %8llu kB\n", (unsigned long long)total);
    put(o, "MemFree:        %8llu kB\n", (unsigned long long)freem);
    put(o, "MemAvailable:   %8llu kB\n", (unsigned long long)freem);
    put(o, "Buffers:        %8u kB\n", 0u);
    put(o, "Cached:         %8u kB\n", 0u);
    put(o, "SwapCached:     %8u kB\n", 0u);
    put(o, "SwapTotal:      %8u kB\n", 0u);
    put(o, "SwapFree:       %8u kB\n", 0u);
}

static void gen_stat(out_t *o)
{
    uint64_t ticks = sched_now_ticks();
    uint64_t total = ticks * 100 / SCHED_HZ;
    uint32_t cpus = sched_cpu_count();
    uint64_t busy_sum = 0;
    uint64_t busy[32];
    uint32_t shown = cpus > 32 ? 32 : cpus;
    for (uint32_t c = 0; c < shown; c++)
    {
        busy[c] = total * sched_cpu_busy_pct(c) / 100;
        busy_sum += busy[c];
    }
    uint64_t idle_sum = total * shown - busy_sum;
    put(o, "cpu  %llu 0 0 %llu 0 0 0 0 0 0\n",
        (unsigned long long)busy_sum, (unsigned long long)idle_sum);
    for (uint32_t c = 0; c < shown; c++)
        put(o, "cpu%u %llu 0 0 %llu 0 0 0 0 0 0\n", c,
            (unsigned long long)busy[c], (unsigned long long)(total - busy[c]));
    put(o, "ctxt 0\nprocesses %u\nprocs_running 1\nprocs_blocked 0\n",
        (unsigned)sched_task_count());
}

static void gen_mounts(out_t *o)
{
    int n = vfs_mount_count();
    for (int i = 0; i < n; i++)
    {
        vfs_mount_t *m = vfs_mount_get(i);
        if (!m)
            continue;
        const char *type = "vfat";
        if (strcmp(m->path, "/dev") == 0)
            type = "devfs";
        else if (strcmp(m->path, "/proc") == 0)
            type = "proc";
        put(o, "%s %s %s rw 0 0\n", type, m->path, type);
    }
}

static const char *state_name(char s)
{
    switch (s)
    {
    case 'R':
        return "running";
    case 'T':
        return "stopped";
    case 'Z':
        return "zombie";
    default:
        return "sleeping";
    }
}

static void gen_pid_stat(out_t *o, const proc_snap_t *s)
{
    char comm[16];
    strncpy(comm, comm_of(s->name), sizeof(comm) - 1);
    comm[sizeof(comm) - 1] = '\0';
    put(o, "%llu (%s) %c %llu %llu %llu 0 -1 0 0 0 0 0 0 0 0 0 20 0 %u 0 0 %llu %llu 18446744073709551615 0 0 0 0 0 %llu %llu 0 0 0 0 0 17 %u 0 0 0 0 0 0 0 0 0 0 0 0 0\n",
        (unsigned long long)s->pid, comm, s->state,
        (unsigned long long)s->ppid, (unsigned long long)s->pgid, (unsigned long long)s->sid,
        s->threads, (unsigned long long)s->vsize, (unsigned long long)(s->vsize / 4096),
        (unsigned long long)s->sig_pending, (unsigned long long)s->sig_mask, s->cpu);
}

static void gen_pid_status(out_t *o, const proc_snap_t *s)
{
    put(o, "Name:\t%s\n", comm_of(s->name));
    put(o, "State:\t%c (%s)\n", s->state, state_name(s->state));
    put(o, "Tgid:\t%llu\nPid:\t%llu\nPPid:\t%llu\n",
        (unsigned long long)s->pid, (unsigned long long)s->pid, (unsigned long long)s->ppid);
    put(o, "Uid:\t0\t0\t0\t0\nGid:\t0\t0\t0\t0\n");
    put(o, "VmSize:\t%llu kB\nVmRSS:\t%llu kB\n",
        (unsigned long long)(s->vsize / 1024), (unsigned long long)(s->vsize / 1024));
    put(o, "Threads:\t%u\n", s->threads);
    put(o, "SigPnd:\t%016llx\nSigBlk:\t%016llx\n",
        (unsigned long long)s->sig_pending, (unsigned long long)s->sig_mask);
}

static int proc_fill(const pnode_t *node, char *buf, uint32_t cap)
{
    out_t o = {buf, 0, cap};
    buf[0] = '\0';

    if (node->type == PN_ROOTFILE)
    {
        switch (node->file)
        {
        case RF_UPTIME:
            gen_uptime(&o);
            break;
        case RF_LOADAVG:
            gen_loadavg(&o);
            break;
        case RF_MEMINFO:
            gen_meminfo(&o);
            break;
        case RF_STAT:
            gen_stat(&o);
            break;
        case RF_MOUNTS:
            gen_mounts(&o);
            break;
        }
        return (int)o.len;
    }

    proc_snap_t snap;
    if (sched_proc_snapshot(node->pid, &snap) != 0)
        return -1;
    switch (node->file)
    {
    case PF_STAT:
        gen_pid_stat(&o, &snap);
        break;
    case PF_STATUS:
        gen_pid_status(&o, &snap);
        break;
    case PF_COMM:
        put(&o, "%s\n", comm_of(snap.name));
        break;
    case PF_CMDLINE:
        if (snap.cmdlen > 0)
        {
            uint32_t n = (uint32_t)snap.cmdlen < cap ? (uint32_t)snap.cmdlen : cap;
            memcpy(buf, snap.cmdline, n);
            o.len = n;
        }
        break;
    }
    return (int)o.len;
}

static int procfs_open(void *fs_data, const char *path, int write, fd_entry_t *out)
{
    (void)fs_data;
    if (write)
        return -1;
    pnode_t node;
    if (proc_parse(path, &node) != 0)
        return -1;
    if (node.type != PN_ROOTFILE && node.type != PN_PIDFILE)
        return -1;

    pipe_buf_t *pb = (pipe_buf_t *)kmalloc(sizeof(pipe_buf_t));
    if (!pb)
        return -1;
    memset(pb, 0, sizeof(*pb));
    spinlock_init(&pb->lock);

    int len = proc_fill(&node, (char *)pb->data, PROC_PAGE);
    if (len < 0)
    {
        kfree(pb);
        return -1;
    }
    pb->count = (uint32_t)len;
    pb->write_pos = (uint32_t)len % sizeof(pb->data);
    pb->readers = 1;
    pb->writers = 0;
    pb->write_closed = 1;
    pb->refcount = 1;

    out->type = FD_PIPE_READ;
    out->used = 1;
    out->cloexec = 0;
    out->pipe = pb;
    return 0;
}

static int procfs_dir_next(fd_dir_t *d, char *name_out, int *is_dir_out)
{
    int idx = d->dcursor;
    if (d->drel[0] == '\0')
    {
        if (idx < RF_COUNT)
        {
            d->dcursor++;
            if (name_out)
                strcpy(name_out, root_files[idx]);
            if (is_dir_out)
                *is_dir_out = 0;
            return 1;
        }
        uint64_t pids[PROC_MAX_PIDS];
        uint32_t n = sched_proc_list(pids, PROC_MAX_PIDS);
        uint32_t pi = (uint32_t)(idx - RF_COUNT);
        if (pi >= n)
            return 0;
        d->dcursor++;
        if (name_out)
            snprintf(name_out, 24, "%llu", (unsigned long long)pids[pi]);
        if (is_dir_out)
            *is_dir_out = 1;
        return 1;
    }
    if (idx >= PF_COUNT)
        return 0;
    d->dcursor++;
    if (name_out)
        strcpy(name_out, pid_files[idx]);
    if (is_dir_out)
        *is_dir_out = 0;
    return 1;
}

static int procfs_opendir(void *fs_data, const char *path, fd_entry_t *out)
{
    (void)fs_data;
    pnode_t node;
    if (proc_parse(path, &node) != 0)
        return -1;
    if (node.type != PN_ROOT && node.type != PN_PIDDIR)
        return -1;

    fd_dir_t *d = (fd_dir_t *)kmalloc(sizeof(fd_dir_t));
    if (!d)
        return -1;
    memset(d, 0, sizeof(*d));
    d->virt_only = 1;
    d->first_read = 1;
    d->refcount = 1;
    d->vnext = procfs_dir_next;
    if (node.type == PN_PIDDIR)
        snprintf(d->drel, sizeof(d->drel), "%llu", (unsigned long long)node.pid);
    out->type = FD_DIR;
    out->used = 1;
    out->cloexec = 0;
    out->dir = d;
    return 0;
}

static int procfs_stat(void *fs_data, const char *path)
{
    (void)fs_data;
    pnode_t node;
    return proc_parse(path, &node) == 0 ? 0 : -1;
}

static int procfs_statfs(void *fs_data, const char *path, vfs_statfs_t *out)
{
    if (!out || procfs_stat(fs_data, path) < 0)
        return -1;
    memset(out, 0, sizeof(*out));
    out->f_type = 0x9fa0;
    out->f_bsize = 4096;
    out->f_frsize = 4096;
    out->f_namelen = 255;
    return 0;
}

static int procfs_readdir(void *fs_data, const char *path, char *buf, size_t bufsz)
{
    (void)fs_data; (void)path; (void)buf; (void)bufsz;
    return -1;
}

static int procfs_notsup(void *fs_data, const char *path)
{
    (void)fs_data; (void)path;
    return -1;
}

static fs_ops_t procfs_ops = {
    .open    = procfs_open,
    .opendir = procfs_opendir,
    .readdir = procfs_readdir,
    .mkdir   = procfs_notsup,
    .rmdir   = procfs_notsup,
    .unlink  = procfs_notsup,
    .stat    = procfs_stat,
    .statfs  = procfs_statfs,
    .create  = procfs_notsup,
};

fs_ops_t *procfs_get_ops(void)
{
    return &procfs_ops;
}
