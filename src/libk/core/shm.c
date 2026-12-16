#include "shm.h"
#include "mem.h"
#include "../string.h"

static uint64_t pages_for(uint64_t size)
{
    return (size + PAGE_SIZE - 1) / PAGE_SIZE;
}

static uint64_t page_locked(shm_obj_t *o, uint64_t index)
{
    if (index >= o->npages)
        return 0;
    if (!o->pages[index])
    {
        uint64_t p = alloc_page();
        if (!p)
            return 0;
        memset((void *)(p + KERNEL_VIRT_OFFSET), 0, PAGE_SIZE);
        o->pages[index] = p;
    }
    return o->pages[index];
}

static int resize_locked(shm_obj_t *o, uint64_t size)
{
    if (size > SHM_MAX_SIZE)
        return -27;

    uint64_t want = pages_for(size);
    if (want != o->npages)
    {
        uint64_t *np = NULL;
        if (want)
        {
            np = (uint64_t *)kmalloc(want * sizeof(uint64_t));
            if (!np)
                return -12;
            memset(np, 0, want * sizeof(uint64_t));
            uint64_t keep = want < o->npages ? want : o->npages;
            for (uint64_t i = 0; i < keep; i++)
                np[i] = o->pages[i];
        }
        for (uint64_t i = want; i < o->npages; i++)
            if (o->pages[i])
                free_page(o->pages[i]);
        if (o->pages)
            kfree(o->pages);
        o->pages = np;
        o->npages = want;
    }

    uint64_t tail = size & (PAGE_SIZE - 1);
    if (size < o->size && tail && want && o->pages[want - 1])
        memset((uint8_t *)(o->pages[want - 1] + KERNEL_VIRT_OFFSET) + tail, 0, PAGE_SIZE - tail);

    o->size = size;
    return 0;
}

shm_obj_t *shm_obj_create(void)
{
    shm_obj_t *o = (shm_obj_t *)kmalloc(sizeof(shm_obj_t));
    if (!o)
        return NULL;
    memset(o, 0, sizeof(*o));
    spinlock_init(&o->lock);
    o->refs = 1;
    return o;
}

void shm_obj_retain(shm_obj_t *o)
{
    if (o)
        __atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST);
}

void shm_obj_release(shm_obj_t *o)
{
    if (!o)
        return;
    if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST) > 0)
        return;
    for (uint64_t i = 0; i < o->npages; i++)
        if (o->pages[i])
            free_page(o->pages[i]);
    if (o->pages)
        kfree(o->pages);
    kfree(o);
}

int shm_obj_resize(shm_obj_t *o, uint64_t size)
{
    if (!o)
        return -22;
    spinlock_acquire(&o->lock);
    int ret = resize_locked(o, size);
    spinlock_release(&o->lock);
    return ret;
}

uint64_t shm_obj_page(shm_obj_t *o, uint64_t index)
{
    if (!o)
        return 0;
    spinlock_acquire(&o->lock);
    uint64_t phys = page_locked(o, index);
    spinlock_release(&o->lock);
    return phys;
}

int64_t shm_obj_read(shm_obj_t *o, void *buf, uint64_t len)
{
    if (!o)
        return -9;
    uint64_t done = 0;
    spinlock_acquire(&o->lock);
    while (done < len && o->pos < o->size)
    {
        uint64_t idx = o->pos / PAGE_SIZE;
        uint64_t off = o->pos % PAGE_SIZE;
        uint64_t n = PAGE_SIZE - off;
        if (n > len - done)
            n = len - done;
        if (n > o->size - o->pos)
            n = o->size - o->pos;
        if (o->pages[idx])
            memcpy((uint8_t *)buf + done, (void *)(o->pages[idx] + KERNEL_VIRT_OFFSET + off), n);
        else
            memset((uint8_t *)buf + done, 0, n);
        o->pos += n;
        done += n;
    }
    spinlock_release(&o->lock);
    return (int64_t)done;
}

int64_t shm_obj_write(shm_obj_t *o, const void *buf, uint64_t len)
{
    if (!o)
        return -9;
    uint64_t done = 0;
    int err = 0;
    spinlock_acquire(&o->lock);
    if (o->pos + len > o->size)
        err = resize_locked(o, o->pos + len);
    while (!err && done < len)
    {
        uint64_t idx = o->pos / PAGE_SIZE;
        uint64_t off = o->pos % PAGE_SIZE;
        uint64_t n = PAGE_SIZE - off;
        if (n > len - done)
            n = len - done;
        uint64_t phys = page_locked(o, idx);
        if (!phys)
        {
            err = -12;
            break;
        }
        memcpy((void *)(phys + KERNEL_VIRT_OFFSET + off), (const uint8_t *)buf + done, n);
        o->pos += n;
        done += n;
    }
    spinlock_release(&o->lock);
    return done ? (int64_t)done : err;
}

int64_t shm_obj_seek(shm_obj_t *o, int64_t off, int whence)
{
    if (!o)
        return -9;
    spinlock_acquire(&o->lock);
    int64_t base;
    if (whence == 0)
        base = 0;
    else if (whence == 1)
        base = (int64_t)o->pos;
    else if (whence == 2)
        base = (int64_t)o->size;
    else
    {
        spinlock_release(&o->lock);
        return -22;
    }
    int64_t np = base + off;
    if (np < 0)
    {
        spinlock_release(&o->lock);
        return -22;
    }
    o->pos = (uint64_t)np;
    spinlock_release(&o->lock);
    return np;
}
