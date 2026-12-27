/**
 * 
 * @file : /src/drv/disk/vfs.h
 * @brief : Virtual filesystem layer - path resolution, mount management, file/dir operations.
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

#ifndef VFS_H
#define VFS_H

#include <stdint.h>
#include <stddef.h>
#include "fat.h"
#include "vfs_mount.h"
#include "../../libk/core/fd.h"

int      vfs_init(void);
int      vfs_attach_drive(int d);
int      vfs_detach_drive(int d);
int      vfs_drive_vol(int d);
void     vfs_drive_path(int d, char *out, size_t sz);

int      vfs_open_entry   (const char *path, int write, fd_entry_t *out);
int      vfs_read_entry   (fd_entry_t *e, void *buf, uint32_t size, uint32_t *bytes_read);
int      vfs_write_entry  (fd_entry_t *e, const void *buf, uint32_t size);
int      vfs_close_entry  (fd_entry_t *e);
int      vfs_lseek_entry  (fd_entry_t *e, int32_t offset, int whence);
uint32_t vfs_size_entry   (fd_entry_t *e);
int64_t  vfs_mtime_entry  (fd_entry_t *e);
int      vfs_truncate_entry(fd_entry_t *e, uint32_t size);
int      vfs_sync_entry   (fd_entry_t *e);

int      vfs_opendir_entry (const char *path, fd_entry_t *out);
int      vfs_readdir_entry (fd_entry_t *e, char *name_out, int *is_dir_out);
int      vfs_closedir_entry(fd_entry_t *e);

void     vfs_set_boot_drive(int d);
int      vfs_permattr(const char *path, int follow, vfs_attr_t *out);
int      vfs_getattr(const char *path, int follow, vfs_attr_t *out);
int      vfs_symlink(const char *target, const char *path);
int      vfs_link   (const char *path, const char *new_path);
int      vfs_chmod  (const char *path, uint32_t mode);
int      vfs_chown  (const char *path, uint32_t uid, uint32_t gid);
int      vfs_create (const char *path);
int      vfs_delete (const char *path);
int      vfs_rename (const char *old_path, const char *new_path);
int      vfs_mkdir  (const char *path);
int      vfs_rmdir  (const char *path);
int      vfs_chdir  (const char *path);
void     vfs_getcwd (char *buf, size_t size);
int      vfs_list   (char *buf, size_t buf_size);
int      vfs_stat   (const char *path);
int      vfs_readlink(const char *path, char *buf, size_t size);
void     vfs_resolve_abs(const char *path, char *out, size_t size);
int      vfs_utime  (const char *path, uint64_t mtime);
int      vfs_statfs (const char *path, vfs_statfs_t *out);

int      vfs_open (const char *path, int write);
int      vfs_read (int fd, void *buf, uint32_t size, uint32_t *bytes_read);
int      vfs_close(int fd);
uint32_t vfs_size (int fd);

#endif
