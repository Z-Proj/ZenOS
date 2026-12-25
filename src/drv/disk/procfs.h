#ifndef PROCFS_H
#define PROCFS_H

#include "vfs_fs.h"

struct pipe_buf;

fs_ops_t *procfs_get_ops(void);
int procfs_seek(struct pipe_buf *pb, int32_t offset, int whence);

#endif
