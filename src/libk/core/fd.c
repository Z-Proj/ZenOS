/**
 * 
 * @file : /src/libk/core/fd.c
 * @brief : File descriptor table management - alloc, clone, close, and refcounting.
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

#include "../../drv/net/net.h"
#include "fd.h"
#include "fsx.h"
#include "mem.h"
#include "shm.h"
#include "eventfd.h"
#include "epoll.h"
#include "../../drv/disk/fat.h"
#include "../../libk/string.h"

void sched_wake_io(void);

fd_table_t *fd_table_alloc(void)
{
    fd_table_t *t = (fd_table_t *)kmalloc(sizeof(fd_table_t));
    if (!t) return NULL;
    memset(t, 0, sizeof(fd_table_t));
    return t;
}

void fd_table_free(fd_table_t *t)
{
    if (!t) return;
    fd_table_close_all(t);
    kfree(t);
}

int fd_alloc(fd_table_t *t)
{
    return fd_alloc_from(t, 3);
}

int fd_alloc_from(fd_table_t *t, int minfd)
{
    if (!t)
        return -1;
    if (minfd < 0)
        return -1;
    if (minfd < 3)
        minfd = 3;
    for (int i = minfd; i < TASK_MAX_FDS; i++)
        if (!t->entries[i].used)
            return i;
    return -1;
}

static void fd_close_entry(fd_entry_t *e)
{
    if (!e->used) return;

    if (e->type == FD_FILE && e->file && e->file->refcount <= 1) {
        fsx_lock_release(e->file, 0, 0, 1);
        if (e->file->opath) kfree(e->file->opath);
        e->file->opath = NULL;
    } else if (e->type == FD_DIR && e->dir && e->dir->refcount <= 1) {
        fsx_lock_release(e->dir, 0, 0, 1);
        if (e->dir->opath) kfree(e->dir->opath);
        e->dir->opath = NULL;
    } else if (e->type == FD_INOTIFY && e->inotify) {
        inotify_release(e->inotify);
    }

    if (e->type == FD_FILE) {
        if (e->file) {
            e->file->refcount--;
            if (e->file->refcount <= 0) {
                if (e->file->fops) {
                    e->file->fops->release(e->file);
                } else {
                    fat_lock();
                    f_close(&e->file->fil);
                    fat_untrack_file(e->file);
                    fat_unlock();
                }
                kfree(e->file);
            }
        }
    } else if (e->type == FD_DIR) {
        if (e->dir) {
            e->dir->refcount--;
            if (e->dir->refcount <= 0) {
                if (e->dir->release) {
                    e->dir->release(e->dir);
                } else if (!e->dir->virt_only) {
                    fat_lock();
                    f_closedir(&e->dir->dir);
                    fat_unlock();
                }
                kfree(e->dir);
            }
        }
    } else if (e->type == FD_PIPE_READ) {
        if (__atomic_sub_fetch(&e->pipe->readers, 1, __ATOMIC_SEQ_CST) <= 0) e->pipe->read_closed = 1;
        sched_wake_io();
        if (__atomic_sub_fetch(&e->pipe->refcount, 1, __ATOMIC_SEQ_CST) <= 0)
            kfree(e->pipe);
    } else if (e->type == FD_PIPE_WRITE) {
        if (__atomic_sub_fetch(&e->pipe->writers, 1, __ATOMIC_SEQ_CST) <= 0) e->pipe->write_closed = 1;
        sched_wake_io();
        if (__atomic_sub_fetch(&e->pipe->refcount, 1, __ATOMIC_SEQ_CST) <= 0)
            kfree(e->pipe);
    } else if (e->type == FD_PTY_MASTER) {
        e->pty->master_refs--;
        if (e->pty->master_refs <= 0) e->pty->master_open = 0;
        sched_wake_io();
        e->pty->refcount--;
        if (e->pty->refcount <= 0)
            kfree(e->pty);
    } else if (e->type == FD_PTY_SLAVE) {
        e->pty->slave_refs--;
        if (e->pty->slave_refs <= 0) e->pty->slave_open = 0;
        sched_wake_io();
        e->pty->refcount--;
        if (e->pty->refcount <= 0)
            kfree(e->pty);
    } else if (e->type == FD_INET_SOCK) {
        zsock_release(e->isock);
    } else if (e->type == FD_SHM) {
        shm_obj_release(e->shm);
    } else if (e->type == FD_EVENTFD) {
        eventfd_obj_release(e->eventfd);
    } else if (e->type == FD_EPOLL) {
        epoll_obj_release(e->epoll);
    } else if (e->type == FD_UNIX_SOCK) {
        if (e->usock && e->usock->refcount <= 1)
            unix_sock_shutdown(e->usock);
        unix_sock_free(e->usock);
    }

    memset(e, 0, sizeof(fd_entry_t));
}

void fd_entry_release(fd_entry_t *e)
{
    if (e)
        fd_close_entry(e);
}

int fd_entry_clone(fd_entry_t *dst, const fd_entry_t *src, int inherit_cloexec)
{
    if (!dst || !src || !src->used)
        return -1;

    memset(dst, 0, sizeof(fd_entry_t));
    dst->used = src->used;
    dst->type = src->type;
    dst->cloexec = inherit_cloexec ? src->cloexec : 0;
    dst->nonblock = src->nonblock;

    if (src->type == FD_FILE) {
        if (!src->file)
            return -1;
        dst->file = src->file;
        __atomic_add_fetch(&dst->file->refcount, 1, __ATOMIC_SEQ_CST);
    } else if (src->type == FD_DIR) {
        if (!src->dir)
            return -1;
        dst->dir = src->dir;
        dst->dir->refcount++;
    } else if (src->type == FD_PIPE_READ || src->type == FD_PIPE_WRITE) {
        dst->pipe = src->pipe;
        __atomic_add_fetch(&dst->pipe->refcount, 1, __ATOMIC_SEQ_CST);
        if (src->type == FD_PIPE_READ) __atomic_add_fetch(&dst->pipe->readers, 1, __ATOMIC_SEQ_CST);
        if (src->type == FD_PIPE_WRITE) __atomic_add_fetch(&dst->pipe->writers, 1, __ATOMIC_SEQ_CST);
    } else if (src->type == FD_PTY_MASTER) {
        dst->pty = src->pty;
        dst->pty->refcount++;
        dst->pty->master_refs++;
        dst->pty->master_open = 1;
    } else if (src->type == FD_PTY_SLAVE) {
        dst->pty = src->pty;
        dst->pty->refcount++;
        dst->pty->slave_refs++;
        dst->pty->slave_open = 1;
    } else if (src->type == FD_INET_SOCK) {
        dst->isock = src->isock;
        zsock_retain(dst->isock);
    } else if (src->type == FD_UNIX_SOCK) {
        dst->usock = src->usock;
        unix_sock_retain(dst->usock);
    } else if (src->type == FD_EVENTFD) {
        if (!src->eventfd)
            return -1;
        dst->eventfd = src->eventfd;
        eventfd_obj_retain(dst->eventfd);
    } else if (src->type == FD_EPOLL) {
        if (!src->epoll)
            return -1;
        dst->epoll = src->epoll;
        epoll_obj_retain(dst->epoll);
    } else if (src->type == FD_INOTIFY) {
        dst->inotify = src->inotify;
        inotify_retain(dst->inotify);
    } else if (src->type == FD_SHM) {
        if (!src->shm)
            return -1;
        dst->shm = src->shm;
        shm_obj_retain(dst->shm);
    } else if (src->type == FD_DEV) {
        dst->dev_ops = src->dev_ops;
    } else if (src->type == FD_STDIO) {
        dst->stdio_fd = src->stdio_fd;
    }

    return 0;
}

fd_table_t *fd_table_clone(fd_table_t *src)
{
    if (!src) return NULL;
    fd_table_t *dst = fd_table_alloc();
    if (!dst) return NULL;

    for (int i = 0; i < TASK_MAX_FDS; i++) {
        fd_entry_t *se = &src->entries[i];
        fd_entry_t *de = &dst->entries[i];
        if (!se->used) continue;
        if (fd_entry_clone(de, se, 1) < 0) {
            fd_table_free(dst);
            return NULL;
        }
    }

    return dst;
}

void fd_table_close_cloexec(fd_table_t *t)
{
    if (!t) return;
    for (int i = 0; i < TASK_MAX_FDS; i++)
        if (t->entries[i].used && t->entries[i].cloexec)
            fd_close_entry(&t->entries[i]);
}

void fd_table_close_all(fd_table_t *t)
{
    if (!t) return;
    fsx_lock_release(t, 0, 0, 1);
    for (int i = 0; i < TASK_MAX_FDS; i++)
        if (t->entries[i].used)
            fd_close_entry(&t->entries[i]);
}

int fd_close(fd_table_t *t, int fd)
{
    if (!t || fd < 0 || fd >= TASK_MAX_FDS) return -1;
    fd_entry_t *e = &t->entries[fd];
    if (e->used && e->type == FD_FILE && e->file)
        fsx_lock_release(t, e->file->devid, e->file->ino, 0);
    fd_close_entry(e);
    return 0;
}
