#ifndef INST_H
#define INST_H

#include <stdint.h>

int blk_rw(int fd, uint64_t lba, uint32_t n, void *buf, int wr);

int tfs_format(int fd, uint64_t base, uint64_t count, const char *label);
int tfs_mkdir(const char *path);
int tfs_begin(const char *path);
int tfs_write(const void *buf, uint32_t n);
int tfs_end(void);
int tfs_finish(void);
int tfs_perm(const char *path, unsigned mode, unsigned uid, unsigned gid);

extern int tfs_use_ext;

#endif
