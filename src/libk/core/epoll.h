#ifndef EPOLL_H
#define EPOLL_H

#include <stdint.h>
#include "../spinlock.h"

#define EPOLL_MAX_ITEMS 1024

typedef struct
{
    int fd;
    int type;
    void *obj;
    int armed;
    uint32_t events;
    uint64_t data;
} epoll_item_t;

typedef struct epoll_obj
{
    spinlock_t lock;
    int refs;
    uint32_t count;
    uint32_t cap;
    epoll_item_t *items;
} epoll_obj_t;

epoll_obj_t *epoll_obj_create(void);
void epoll_obj_retain(epoll_obj_t *o);
void epoll_obj_release(epoll_obj_t *o);
int epoll_obj_ctl(epoll_obj_t *o, int op, int fd, int type, void *obj, uint32_t events, uint64_t data);

#endif
