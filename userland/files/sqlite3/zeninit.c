#include "sqlite3.h"

int zen_sqlite_init(const char *arg)
{
    sqlite3_vfs *v = sqlite3_vfs_find("unix-none");
    (void)arg;
    if (v)
        sqlite3_vfs_register(v, 1);
    return SQLITE_OK;
}
