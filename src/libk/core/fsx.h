#ifndef FSX_H
#define FSX_H

#include "fd.h"

#define FSX_RD 0
#define FSX_WR 1
#define FSX_UN 2

#define IN_MODIFY 0x2u
#define IN_ATTRIB 0x4u
#define IN_CLOSE_WRITE 0x8u
#define IN_CLOSE_NOWRITE 0x10u
#define IN_OPEN 0x20u
#define IN_MOVED_FROM 0x40u
#define IN_MOVED_TO 0x80u
#define IN_CREATE 0x100u
#define IN_DELETE 0x200u
#define IN_DELETE_SELF 0x400u
#define IN_MOVE_SELF 0x800u
#define IN_IGNORED 0x8000u
#define IN_ONLYDIR 0x01000000u
#define IN_MASK_ADD 0x20000000u
#define IN_ISDIR 0x40000000u
#define IN_ONESHOT 0x80000000u

typedef struct
{
    const void *owner;
    uint32_t dev;
    uint32_t ino;
    int64_t start;
    int64_t end;
    int pid;
    short type;
    uint8_t posix;
    uint8_t used;
} fsx_lock_t;

int fsx_lock_apply(const fsx_lock_t *req);
int fsx_lock_test(const fsx_lock_t *req, fsx_lock_t *conflict);
void fsx_lock_release(const void *owner, uint32_t dev, uint32_t ino, int all_files);

struct inotify_obj *inotify_create(void);
void inotify_retain(struct inotify_obj *o);
void inotify_release(struct inotify_obj *o);
int inotify_add(struct inotify_obj *o, const char *path, uint32_t mask);
int inotify_remove(struct inotify_obj *o, int wd);
int inotify_read(struct inotify_obj *o, void *buf, uint32_t size);
int inotify_readable(struct inotify_obj *o);
int inotify_active(void);
void inotify_emit(const char *path, uint32_t mask, uint32_t cookie);

#endif
