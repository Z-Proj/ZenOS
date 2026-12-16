#ifndef SHM_H
#define SHM_H

#include <stdint.h>
#include <stddef.h>
#include "../spinlock.h"

#define SHM_MAX_SIZE 0x7FFFFFFFULL

typedef struct shm_obj
{
    spinlock_t lock;
    int refs;
    uint64_t size;
    uint64_t pos;
    uint64_t npages;
    uint64_t *pages;
} shm_obj_t;

shm_obj_t *shm_obj_create(void);
void shm_obj_retain(shm_obj_t *o);
void shm_obj_release(shm_obj_t *o);
int shm_obj_resize(shm_obj_t *o, uint64_t size);
uint64_t shm_obj_page(shm_obj_t *o, uint64_t index);
int64_t shm_obj_read(shm_obj_t *o, void *buf, uint64_t len);
int64_t shm_obj_write(shm_obj_t *o, const void *buf, uint64_t len);
int64_t shm_obj_seek(shm_obj_t *o, int64_t off, int whence);

#endif
