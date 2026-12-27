#ifndef EXT_OPS_H
#define EXT_OPS_H

#include "../vfs_fs.h"

fs_ops_t *ext_get_ops(void);
int ext_probe(int drive);
int ext_has_file(int drive, const char *path);
void *ext_attach(int drive);
int ext_detach(void *fs_data);
void ext_sync_locked(void);

#endif
