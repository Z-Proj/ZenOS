#include "fsx.h"
#include "mem.h"
#include "../string.h"

#define FSX_LOCKS 256
#define IN_WATCHES 64
#define IN_QUEUE 8192

void sched_wake_io(void);

static fsx_lock_t locks[FSX_LOCKS];
static spinlock_t lk_guard;

static int same_file(const fsx_lock_t *a, const fsx_lock_t *b)
{
    return a->posix == b->posix && a->dev == b->dev && a->ino == b->ino;
}

static int overlaps(const fsx_lock_t *a, const fsx_lock_t *b)
{
    return a->start <= b->end && b->start <= a->end;
}

static fsx_lock_t *conflict_of(const fsx_lock_t *req)
{
    for (int i = 0; i < FSX_LOCKS; i++)
    {
        fsx_lock_t *l = &locks[i];
        if (l->used && same_file(l, req) && l->owner != req->owner && overlaps(l, req) &&
            (l->type == FSX_WR || req->type == FSX_WR))
            return l;
    }
    return NULL;
}

static int free_slot(int skip)
{
    for (int i = 0; i < FSX_LOCKS; i++)
        if (!locks[i].used && skip-- == 0)
            return i;
    return -1;
}

int fsx_lock_apply(const fsx_lock_t *req)
{
    int ret = 0;
    uint64_t fl = spinlock_acquire_irqsave(&lk_guard);
    if (req->type != FSX_UN && conflict_of(req))
        ret = -11;
    else if (free_slot(1) < 0)
        ret = -37;
    else
    {
        for (int i = 0; i < FSX_LOCKS; i++)
        {
            fsx_lock_t *l = &locks[i];
            if (!l->used || !same_file(l, req) || l->owner != req->owner || !overlaps(l, req))
                continue;
            fsx_lock_t old = *l;
            l->used = 0;
            if (old.start < req->start)
            {
                int s = free_slot(0);
                if (s >= 0)
                {
                    locks[s] = old;
                    locks[s].end = req->start - 1;
                }
            }
            if (old.end > req->end)
            {
                int s = free_slot(0);
                if (s >= 0)
                {
                    locks[s] = old;
                    locks[s].start = req->end + 1;
                }
            }
        }
        if (req->type != FSX_UN)
        {
            int s = free_slot(0);
            if (s >= 0)
            {
                locks[s] = *req;
                locks[s].used = 1;
            }
            else
                ret = -37;
        }
    }
    spinlock_release_irqrestore(&lk_guard, fl);
    return ret;
}

int fsx_lock_test(const fsx_lock_t *req, fsx_lock_t *conflict)
{
    uint64_t fl = spinlock_acquire_irqsave(&lk_guard);
    fsx_lock_t *l = conflict_of(req);
    if (l)
        *conflict = *l;
    spinlock_release_irqrestore(&lk_guard, fl);
    return l != NULL;
}

void fsx_lock_release(const void *owner, uint32_t dev, uint32_t ino, int all_files)
{
    uint64_t fl = spinlock_acquire_irqsave(&lk_guard);
    for (int i = 0; i < FSX_LOCKS; i++)
        if (locks[i].used && locks[i].owner == owner &&
            (all_files || (locks[i].dev == dev && locks[i].ino == ino)))
            locks[i].used = 0;
    spinlock_release_irqrestore(&lk_guard, fl);
}

typedef struct
{
    int wd;
    uint32_t mask;
    char *path;
} in_watch_t;

struct inotify_obj
{
    struct inotify_obj *next;
    int refs;
    int next_wd;
    uint32_t used;
    in_watch_t watch[IN_WATCHES];
    uint8_t queue[IN_QUEUE];
};

typedef struct
{
    int32_t wd;
    uint32_t mask;
    uint32_t cookie;
    uint32_t len;
} in_event_t;

static struct inotify_obj *in_list;
static spinlock_t in_guard;

struct inotify_obj *inotify_create(void)
{
    struct inotify_obj *o = kmalloc(sizeof(*o));
    if (!o)
        return NULL;
    memset(o, 0, sizeof(*o));
    o->refs = 1;
    o->next_wd = 1;
    uint64_t fl = spinlock_acquire_irqsave(&in_guard);
    o->next = in_list;
    in_list = o;
    spinlock_release_irqrestore(&in_guard, fl);
    return o;
}

void inotify_retain(struct inotify_obj *o)
{
    __atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST);
}

void inotify_release(struct inotify_obj *o)
{
    if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST) > 0)
        return;
    uint64_t fl = spinlock_acquire_irqsave(&in_guard);
    for (struct inotify_obj **p = &in_list; *p; p = &(*p)->next)
        if (*p == o)
        {
            *p = o->next;
            break;
        }
    spinlock_release_irqrestore(&in_guard, fl);
    for (int i = 0; i < IN_WATCHES; i++)
        if (o->watch[i].path)
            kfree(o->watch[i].path);
    kfree(o);
}

static void push(struct inotify_obj *o, int wd, uint32_t mask, uint32_t cookie, const char *name)
{
    uint32_t len = name ? ((strlen(name) + 16) & ~15u) : 0;
    uint32_t total = sizeof(in_event_t) + len;
    if (o->used + total + sizeof(in_event_t) > IN_QUEUE)
    {
        if (o->used + sizeof(in_event_t) > IN_QUEUE)
            return;
        wd = -1;
        mask = 0x4000;
        len = 0;
        total = sizeof(in_event_t);
    }
    in_event_t ev = {wd, mask, cookie, len};
    memcpy(o->queue + o->used, &ev, sizeof(ev));
    if (len)
    {
        memset(o->queue + o->used + sizeof(ev), 0, len);
        memcpy(o->queue + o->used + sizeof(ev), name, strlen(name));
    }
    o->used += total;
}

static void drop_watch(struct inotify_obj *o, in_watch_t *w)
{
    push(o, w->wd, IN_IGNORED, 0, NULL);
    kfree(w->path);
    w->path = NULL;
}

int inotify_add(struct inotify_obj *o, const char *path, uint32_t mask)
{
    char *copy = kmalloc(strlen(path) + 1);
    if (!copy)
        return -12;
    memcpy(copy, path, strlen(path) + 1);
    uint64_t fl = spinlock_acquire_irqsave(&in_guard);
    in_watch_t *slot = NULL;
    int ret = -28;
    for (int i = 0; i < IN_WATCHES; i++)
    {
        in_watch_t *w = &o->watch[i];
        if (w->path && strcmp(w->path, path) == 0)
        {
            w->mask = (mask & IN_MASK_ADD) ? (w->mask | mask) : mask;
            ret = w->wd;
            slot = NULL;
            break;
        }
        if (!w->path && !slot)
            slot = w;
    }
    if (ret < 0 && slot)
    {
        slot->path = copy;
        slot->mask = mask;
        ret = slot->wd = o->next_wd++;
        copy = NULL;
    }
    spinlock_release_irqrestore(&in_guard, fl);
    if (copy)
        kfree(copy);
    return ret;
}

int inotify_remove(struct inotify_obj *o, int wd)
{
    int ret = -22;
    uint64_t fl = spinlock_acquire_irqsave(&in_guard);
    for (int i = 0; i < IN_WATCHES; i++)
        if (o->watch[i].path && o->watch[i].wd == wd)
        {
            drop_watch(o, &o->watch[i]);
            ret = 0;
            break;
        }
    spinlock_release_irqrestore(&in_guard, fl);
    sched_wake_io();
    return ret;
}

int inotify_read(struct inotify_obj *o, void *buf, uint32_t size)
{
    uint32_t n = 0;
    uint64_t fl = spinlock_acquire_irqsave(&in_guard);
    while (n < o->used)
    {
        in_event_t ev;
        memcpy(&ev, o->queue + n, sizeof(ev));
        if (n + sizeof(ev) + ev.len > size)
            break;
        n += sizeof(ev) + ev.len;
    }
    int ret = n ? (int)n : (o->used ? -22 : -11);
    if (n)
    {
        memcpy(buf, o->queue, n);
        for (uint32_t i = n; i < o->used; i++)
            o->queue[i - n] = o->queue[i];
        o->used -= n;
    }
    spinlock_release_irqrestore(&in_guard, fl);
    return ret;
}

int inotify_readable(struct inotify_obj *o)
{
    return o->used != 0;
}

int inotify_active(void)
{
    return in_list != NULL;
}

void inotify_emit(const char *path, uint32_t mask, uint32_t cookie)
{
    size_t len = strlen(path);
    size_t cut = len;
    while (cut > 0 && path[cut - 1] != '/')
        cut--;
    const char *name = path + cut;
    size_t plen = cut > 1 ? cut - 1 : cut;
    uint64_t fl = spinlock_acquire_irqsave(&in_guard);
    for (struct inotify_obj *o = in_list; o; o = o->next)
        for (int i = 0; i < IN_WATCHES; i++)
        {
            in_watch_t *w = &o->watch[i];
            if (!w->path)
                continue;
            uint32_t hit = 0;
            const char *child = NULL;
            if (strcmp(w->path, path) == 0)
            {
                hit = mask & ~(IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
                if (mask & IN_DELETE)
                    hit |= IN_DELETE_SELF;
                if (mask & IN_MOVED_FROM)
                    hit |= IN_MOVE_SELF;
            }
            else if (*name && strlen(w->path) == plen && memcmp(w->path, path, plen) == 0)
            {
                hit = mask;
                child = name;
            }
            uint32_t got = hit & w->mask & 0xfff;
            if (got)
            {
                push(o, w->wd, got | (mask & IN_ISDIR), cookie, child);
                if (w->mask & IN_ONESHOT)
                    drop_watch(o, w);
            }
            if (w->path && !child && (mask & IN_DELETE))
                drop_watch(o, w);
        }
    spinlock_release_irqrestore(&in_guard, fl);
    sched_wake_io();
}
