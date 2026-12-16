#include "eventfd.h"
#include "mem.h"
#include "../../libk/string.h"
#include "../../kernel/sched.h"

#define EVENTFD_MAX 0xFFFFFFFFFFFFFFFEULL

eventfd_obj_t *eventfd_obj_create(uint64_t initval, int semaphore)
{
    eventfd_obj_t *o = (eventfd_obj_t *)kmalloc(sizeof(eventfd_obj_t));
    if (!o)
        return NULL;
    memset(o, 0, sizeof(*o));
    spinlock_init(&o->lock);
    o->refs = 1;
    o->counter = initval;
    o->semaphore = semaphore;
    return o;
}

void eventfd_obj_retain(eventfd_obj_t *o)
{
    if (o)
        __atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST);
}

void eventfd_obj_release(eventfd_obj_t *o)
{
    if (!o)
        return;
    if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST) > 0)
        return;
    kfree(o);
}

int64_t eventfd_obj_read(eventfd_obj_t *o, uint64_t *out, int nonblock)
{
    for (;;)
    {
        uint32_t seq = sched_io_seq();
        uint64_t f = spinlock_acquire_irqsave(&o->lock);
        if (o->counter)
        {
            if (o->semaphore)
            {
                *out = 1;
                o->counter--;
            }
            else
            {
                *out = o->counter;
                o->counter = 0;
            }
            spinlock_release_irqrestore(&o->lock, f);
            sched_wake_io();
            return 8;
        }
        spinlock_release_irqrestore(&o->lock, f);
        if (nonblock)
            return -11;
        sched_wait_io(seq, 20);
    }
}

int64_t eventfd_obj_write(eventfd_obj_t *o, uint64_t val, int nonblock)
{
    if (val == 0xFFFFFFFFFFFFFFFFULL)
        return -22;
    for (;;)
    {
        uint32_t seq = sched_io_seq();
        uint64_t f = spinlock_acquire_irqsave(&o->lock);
        if (o->counter <= EVENTFD_MAX - val)
        {
            o->counter += val;
            spinlock_release_irqrestore(&o->lock, f);
            sched_wake_io();
            return 8;
        }
        spinlock_release_irqrestore(&o->lock, f);
        if (nonblock)
            return -11;
        sched_wait_io(seq, 20);
    }
}

int eventfd_obj_readable(eventfd_obj_t *o)
{
    uint64_t f = spinlock_acquire_irqsave(&o->lock);
    int r = o->counter > 0;
    spinlock_release_irqrestore(&o->lock, f);
    return r;
}

int eventfd_obj_writable(eventfd_obj_t *o)
{
    uint64_t f = spinlock_acquire_irqsave(&o->lock);
    int r = o->counter < EVENTFD_MAX;
    spinlock_release_irqrestore(&o->lock, f);
    return r;
}
