#include "epoll.h"
#include "mem.h"
#include "../../libk/string.h"

#define EP_CTL_ADD 1
#define EP_CTL_DEL 2
#define EP_CTL_MOD 3

epoll_obj_t *epoll_obj_create(void)
{
    epoll_obj_t *o = (epoll_obj_t *)kmalloc(sizeof(epoll_obj_t));
    if (!o)
        return NULL;
    memset(o, 0, sizeof(*o));
    spinlock_init(&o->lock);
    o->refs = 1;
    return o;
}

void epoll_obj_retain(epoll_obj_t *o)
{
    if (o)
        __atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST);
}

void epoll_obj_release(epoll_obj_t *o)
{
    if (!o)
        return;
    if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST) > 0)
        return;
    if (o->items)
        kfree(o->items);
    kfree(o);
}

static int find_item(epoll_obj_t *o, int fd)
{
    for (uint32_t i = 0; i < o->count; i++)
        if (o->items[i].fd == fd)
            return (int)i;
    return -1;
}

int epoll_obj_ctl(epoll_obj_t *o, int op, int fd, int type, void *obj, uint32_t events, uint64_t data)
{
    uint64_t f = spinlock_acquire_irqsave(&o->lock);
    int idx = find_item(o, fd);
    int ret = 0;

    if (idx >= 0 && (o->items[idx].type != type || o->items[idx].obj != obj))
    {
        o->items[idx] = o->items[--o->count];
        idx = -1;
    }

    if (op == EP_CTL_ADD)
    {
        if (idx >= 0)
            ret = -17;
        else if (o->count >= EPOLL_MAX_ITEMS)
            ret = -28;
        else
        {
            if (o->count == o->cap)
            {
                uint32_t ncap = o->cap ? o->cap * 2 : 8;
                epoll_item_t *ni = (epoll_item_t *)kmalloc(ncap * sizeof(epoll_item_t));
                if (!ni)
                {
                    spinlock_release_irqrestore(&o->lock, f);
                    return -12;
                }
                if (o->items)
                {
                    memcpy(ni, o->items, o->count * sizeof(epoll_item_t));
                    kfree(o->items);
                }
                o->items = ni;
                o->cap = ncap;
            }
            epoll_item_t *it = &o->items[o->count++];
            it->fd = fd;
            it->type = type;
            it->obj = obj;
            it->armed = 1;
            it->events = events;
            it->data = data;
        }
    }
    else if (op == EP_CTL_MOD)
    {
        if (idx < 0)
            ret = -2;
        else
        {
            o->items[idx].events = events;
            o->items[idx].data = data;
            o->items[idx].armed = 1;
        }
    }
    else if (op == EP_CTL_DEL)
    {
        if (idx < 0)
            ret = -2;
        else
            o->items[idx] = o->items[--o->count];
    }
    else
        ret = -22;

    spinlock_release_irqrestore(&o->lock, f);
    return ret;
}
