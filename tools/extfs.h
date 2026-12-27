#ifndef EXTFS_H
#define EXTFS_H

#include <stdint.h>

typedef int (*extfs_io_t)(uint64_t lba, uint32_t count, void *buf, int write);

int extfs_probe(extfs_io_t io, uint64_t base);
int extfs_format(extfs_io_t io, uint64_t base, uint64_t count, const char *label);
int extfs_attach(extfs_io_t io, uint64_t base, uint64_t count);
int extfs_mkdir(const char *path);
int extfs_begin(const char *path);
int extfs_write(const void *buf, uint32_t n);
int extfs_end(void);
int extfs_perm(const char *path, uint32_t mode, uint32_t uid, uint32_t gid);
int extfs_remove(const char *path, int recursive);
int extfs_export(const char *path, int (*sink)(const void *buf, uint32_t n, void *arg), void *arg);
int extfs_list(const char *path, void (*each)(const char *name, int is_dir));
int extfs_usage(uint64_t *total_kb, uint64_t *free_kb);
int extfs_finish(void);

#endif
