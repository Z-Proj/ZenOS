/**
 * 
 * @file : /src/drv/disk/fat.h
 * @brief : FAT32 filesystem integration to FatFs with VFS integration and caching.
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

#ifndef FAT_H
#define FAT_H

#include <stdint.h>
#include <stddef.h>

#define FAT_MAX_FDS     32
#define FAT_MAX_PATH    256

typedef enum {
    FAT_OK = 0,
    FAT_ERR_NOT_INITIALIZED,
    FAT_ERR_NOT_FOUND,
    FAT_ERR_NO_SPACE,
    FAT_ERR_ALREADY_EXISTS,
    FAT_ERR_BAD_FD,
    FAT_ERR_IS_DIR,
    FAT_ERR_NOT_DIR,
    FAT_ERR_NOT_EMPTY,
    FAT_ERR_IO,
    FAT_ERR_INVALID_PARAM,
} fat_error_t;

fat_error_t fat_init(uint8_t drive);
uint8_t     fat_get_drive(void);
uint8_t     fat_is_initialized(void);
void        fat_lock(void);
void        fat_unlock(void);
void        fat_sync_all(void);
void        fat_sync_shutdown(void);
fat_error_t fat_format(uint8_t drive);
int         fat_open(const char *path, int write);
int         fat_read(int fd, void *buf, uint32_t size, uint32_t *bytes_read);
int         fat_write(int fd, const void *buf, uint32_t size);
int         fat_close(int fd);
int         fat_seek(int fd, uint32_t pos);
int         fat_lseek(int fd, int32_t offset, int whence);
uint32_t    fat_size(int fd);                     
int         fat_create(const char *path);         
int         fat_delete(const char *path);
int         fat_rename(const char *old_path, const char *new_path);
int         fat_mkdir(const char *path);
int         fat_rmdir(const char *path);
int         fat_chdir(const char *path);
void        fat_getcwd(char *buf, size_t size);
int         fat_list(char *buf, size_t buf_size); 
void        fat_print_stats(char *buf, size_t buf_size);
int         fat_statfs_vol(int vol, uint64_t *block_size, uint64_t *blocks, uint64_t *free_blocks);


#include "../../libk/core/fd.h"

int         fat_open_entry(const char *path, int write, fd_entry_t *out);
int         fat_read_entry(fd_entry_t *e, void *buf, uint32_t size, uint32_t *bytes_read);
int         fat_write_entry(fd_entry_t *e, const void *buf, uint32_t size);
int         fat_close_entry(fd_entry_t *e);
int         fat_lseek_entry(fd_entry_t *e, int32_t offset, int whence);
uint32_t    fat_size_entry(fd_entry_t *e);
int64_t     fat_mtime_entry(fd_entry_t *e);
int         fat_truncate_entry(fd_entry_t *e, uint32_t size);
int         fat_sync_entry(fd_entry_t *e);

int         fat_opendir_entry(const char *path, fd_entry_t *out);
int         fat_readdir_entry(fd_entry_t *e, char *name_out, int *is_dir_out);
int         fat_closedir_entry(fd_entry_t *e);

#endif

fat_error_t fat_mount_vol        (int slot);
fat_error_t fat_unmount_vol      (int slot);
void        fat_map_volume       (int vol, uint8_t pdrv);
int         fat_probe_file       (uint8_t drive, const char *path);
void        make_fatpath_vol     (const char *path, int vol, char *out, size_t outsz);
int         fat_open_vol         (const char *path, int write, int vol);
int         fat_create_vol       (const char *path, int vol);
int         fat_delete_vol       (const char *path, int vol);
int         fat_rename_vol       (const char *old_path, const char *new_path, int vol);
void        fat_track_file       (fd_file_t *f);
void        fat_untrack_file     (fd_file_t *f);
int         fat_utime_vol        (const char *path, uint64_t mtime, int vol);
int         fat_mkdir_vol        (const char *path, int vol);
int         fat_rmdir_vol        (const char *path, int vol);
int         fat_chdir_vol        (const char *path, int vol);
void        fat_getcwd_vol       (char *buf, size_t size, int vol);
int         fat_list_vol         (char *buf, size_t buf_size, int vol);
int         fat_open_entry_vol   (const char *path, int write, fd_entry_t *out, int vol);
int         fat_opendir_entry_vol(const char *path, fd_entry_t *out, int vol);
