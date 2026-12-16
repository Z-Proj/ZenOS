#ifndef SHMFS_H
#define SHMFS_H

#include "vfs_fs.h"

void shmfs_init(void);
fs_ops_t *shmfs_get_ops(void);

#endif
