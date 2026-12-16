#ifndef EVENTFD_H
#define EVENTFD_H

#include <stdint.h>
#include "../spinlock.h"

typedef struct eventfd_obj
{
    spinlock_t lock;
    int refs;
    uint64_t counter;
    int semaphore;
} eventfd_obj_t;

eventfd_obj_t *eventfd_obj_create(uint64_t initval, int semaphore);
void eventfd_obj_retain(eventfd_obj_t *o);
void eventfd_obj_release(eventfd_obj_t *o);
int64_t eventfd_obj_read(eventfd_obj_t *o, uint64_t *out, int nonblock);
int64_t eventfd_obj_write(eventfd_obj_t *o, uint64_t val, int nonblock);
int eventfd_obj_readable(eventfd_obj_t *o);
int eventfd_obj_writable(eventfd_obj_t *o);

#endif
