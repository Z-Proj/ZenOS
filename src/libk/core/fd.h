/**
 * 
 * @file : /src/libk/core/fd.h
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

#ifndef FD_H
#define FD_H

#include <stdint.h>
#include <stddef.h>
#include "../../drv/disk/fatfs/ff.h"
#include "../spinlock.h"
#include "unix_sock.h"

#define TASK_MAX_FDS 128
#define PTY_NCCS 19

typedef enum
{
    FD_NONE = 0,
    FD_FILE,
    FD_PIPE_READ,
    FD_PIPE_WRITE,
    FD_DIR,
    FD_DEV,
    FD_PTY_MASTER,
    FD_PTY_SLAVE,
    FD_UNIX_SOCK,
    FD_STDIO,
    FD_INET_SOCK,
    FD_SHM,
    FD_EVENTFD,
    FD_EPOLL,
    FD_INOTIFY,
} fd_type_t;

#define PTY_BUF_SIZE 8192

typedef struct pty_buf
{

    uint8_t m2s_data[PTY_BUF_SIZE];
    uint32_t m2s_read;
    uint32_t m2s_write;
    uint32_t m2s_count;
    uint32_t m2s_ready;

    uint8_t s2m_data[PTY_BUF_SIZE];
    uint32_t s2m_read;
    uint32_t s2m_write;
    uint32_t s2m_count;

    uint16_t ws_rows;
    uint16_t ws_cols;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;

    int master_open;
    int master_refs;
    int slave_open;
    int slave_refs;
    int refcount;

    uint32_t iflag;
    uint32_t oflag;
    uint32_t cflag;
    uint32_t lflag;
    uint8_t cc[PTY_NCCS];
    uint32_t ispeed;
    uint32_t ospeed;
    int32_t pgrp;
    int eof_pending;
    uint8_t esc_state;
    spinlock_t lock;
} pty_buf_t;

typedef struct
{
    FIL fil;
    int writable;
    int flags;
    uint32_t seek_gap;
    uint32_t total_written;
    uint16_t fdate;
    uint16_t ftime;
    int refcount;
    uint32_t ino;
    uint32_t devid;
    const struct vfs_file_ops *fops;
    void *priv;
    char *opath;
} fd_file_t;

typedef struct vfs_attr
{
    uint32_t mode;
    uint32_t nlink;
    uint32_t uid;
    uint32_t gid;
    uint64_t ino;
    uint64_t size;
    uint64_t mtime;
} vfs_attr_t;

typedef struct vfs_file_ops
{
    int (*read)(fd_file_t *f, void *buf, uint32_t size, uint32_t *bytes_read);
    int (*write)(fd_file_t *f, const void *buf, uint32_t size);
    int (*lseek)(fd_file_t *f, int32_t offset, int whence);
    uint32_t (*size)(fd_file_t *f);
    int64_t (*mtime)(fd_file_t *f);
    int (*truncate)(fd_file_t *f, uint32_t size);
    int (*sync)(fd_file_t *f);
    int (*getattr)(fd_file_t *f, vfs_attr_t *out);
    void (*release)(fd_file_t *f);
} vfs_file_ops_t;

typedef struct pipe_buf
{
    uint8_t data[4096];
    uint32_t read_pos;
    uint32_t write_pos;
    uint32_t count;
    int write_closed;
    int read_closed;
    int readers;
    int writers;
    int refcount;
    spinlock_t lock;
    int is_proc;
    int proc_type;
    int proc_file;
    uint64_t proc_pid;
} pipe_buf_t;

typedef struct fd_dir
{
    DIR dir;
    FILINFO fno;
    int first_read;
    int refcount;
    int virt_only;
    int vcursor;
    char vpath[256];
    int dcursor;
    char drel[64];
    uint32_t ino;
    uint32_t devid;
    char *opath;
    int (*vnext)(struct fd_dir *d, char *name_out, int *is_dir_out);
    void *priv;
    void (*release)(struct fd_dir *d);
} fd_dir_t;

struct dev_entry;
struct shm_obj;
struct eventfd_obj;
struct epoll_obj;

typedef struct
{
    fd_type_t type;
    int used;
    int cloexec;
    uint8_t nonblock;
    union
    {
        fd_file_t *file;
        pipe_buf_t *pipe;
        fd_dir_t *dir;
        struct dev_entry *dev_ops;
        pty_buf_t *pty;
        unix_sock_t *usock;
        struct zsock *isock;
        struct shm_obj *shm;
        struct eventfd_obj *eventfd;
        struct epoll_obj *epoll;
        struct inotify_obj *inotify;
        int stdio_fd;
    };
} fd_entry_t;

typedef struct
{
    fd_entry_t entries[TASK_MAX_FDS];
} fd_table_t;

fd_table_t *fd_table_alloc(void);
void fd_table_free(fd_table_t *t);
fd_table_t *fd_table_clone(fd_table_t *src);
int fd_entry_clone(fd_entry_t *dst, const fd_entry_t *src, int inherit_cloexec);
void fd_table_close_cloexec(fd_table_t *t);
void fd_table_close_all(fd_table_t *t);
int fd_alloc(fd_table_t *t);
int fd_alloc_from(fd_table_t *t, int minfd);
int fd_close(fd_table_t *t, int fd);
void fd_entry_release(fd_entry_t *e);

#endif
