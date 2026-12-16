#include "shmfs.h"
#include "../../libk/core/shm.h"
#include "../../libk/core/mem.h"
#include "../../libk/spinlock.h"
#include "../../libk/string.h"

#define SHMFS_NAME_MAX 255

typedef struct shmfs_node
{
    char name[SHMFS_NAME_MAX + 1];
    shm_obj_t *obj;
    struct shmfs_node *next;
} shmfs_node_t;

static shmfs_node_t *shmfs_nodes = NULL;
static spinlock_t shmfs_lock;

static const char *leaf_of(const char *path)
{
    while (*path == '/')
        path++;
    return path;
}

static int leaf_valid(const char *name)
{
    size_t len = strlen(name);
    if (!len || len > SHMFS_NAME_MAX)
        return 0;
    for (size_t i = 0; i < len; i++)
        if (name[i] == '/')
            return 0;
    if (name[0] == '.' && (len == 1 || (len == 2 && name[1] == '.')))
        return 0;
    return 1;
}

static shmfs_node_t *find_locked(const char *name)
{
    for (shmfs_node_t *n = shmfs_nodes; n; n = n->next)
        if (strcmp(n->name, name) == 0)
            return n;
    return NULL;
}

static int shmfs_open(void *fs_data, const char *path, int write, fd_entry_t *out)
{
    (void)fs_data;
    const char *name = leaf_of(path);
    if (!leaf_valid(name))
        return -1;

    spinlock_acquire(&shmfs_lock);
    shmfs_node_t *n = find_locked(name);
    if (!n)
    {
        spinlock_release(&shmfs_lock);
        return -1;
    }
    shm_obj_t *obj = n->obj;
    shm_obj_retain(obj);
    spinlock_release(&shmfs_lock);

    if (write == 2)
        shm_obj_resize(obj, 0);

    out->type = FD_SHM;
    out->used = 1;
    out->cloexec = 0;
    out->shm = obj;
    return 0;
}

static int shmfs_create(void *fs_data, const char *path)
{
    (void)fs_data;
    const char *name = leaf_of(path);
    if (!leaf_valid(name))
        return -1;

    shmfs_node_t *node = (shmfs_node_t *)kmalloc(sizeof(shmfs_node_t));
    shm_obj_t *obj = shm_obj_create();
    if (!node || !obj)
    {
        if (node)
            kfree(node);
        shm_obj_release(obj);
        return -1;
    }
    memset(node, 0, sizeof(*node));
    strncpy(node->name, name, SHMFS_NAME_MAX);
    node->obj = obj;

    spinlock_acquire(&shmfs_lock);
    if (find_locked(name))
    {
        spinlock_release(&shmfs_lock);
        shm_obj_release(obj);
        kfree(node);
        return -1;
    }
    node->next = shmfs_nodes;
    shmfs_nodes = node;
    spinlock_release(&shmfs_lock);
    return 0;
}

static int shmfs_unlink(void *fs_data, const char *path)
{
    (void)fs_data;
    const char *name = leaf_of(path);
    if (!leaf_valid(name))
        return -1;

    spinlock_acquire(&shmfs_lock);
    shmfs_node_t **link = &shmfs_nodes;
    while (*link && strcmp((*link)->name, name) != 0)
        link = &(*link)->next;
    shmfs_node_t *n = *link;
    if (!n)
    {
        spinlock_release(&shmfs_lock);
        return -1;
    }
    *link = n->next;
    spinlock_release(&shmfs_lock);

    shm_obj_release(n->obj);
    kfree(n);
    return 0;
}

static int shmfs_stat(void *fs_data, const char *path)
{
    (void)fs_data;
    const char *name = leaf_of(path);
    if (!*name)
        return 0;
    if (!leaf_valid(name))
        return -1;
    spinlock_acquire(&shmfs_lock);
    int found = find_locked(name) != NULL;
    spinlock_release(&shmfs_lock);
    return found ? 0 : -1;
}

static int shmfs_statfs(void *fs_data, const char *path, vfs_statfs_t *out)
{
    if (!out || shmfs_stat(fs_data, path) < 0)
        return -1;
    memset(out, 0, sizeof(*out));
    out->f_type = 0x01021994;
    out->f_bsize = PAGE_SIZE;
    out->f_frsize = PAGE_SIZE;
    out->f_namelen = SHMFS_NAME_MAX;
    return 0;
}

static int shmfs_dir_next(struct fd_dir *d, char *name_out, int *is_dir_out)
{
    int want = d->dcursor;
    int ok = 0;

    spinlock_acquire(&shmfs_lock);
    shmfs_node_t *n = shmfs_nodes;
    for (int i = 0; n && i < want; i++)
        n = n->next;
    if (n)
    {
        if (name_out)
            strcpy(name_out, n->name);
        ok = 1;
    }
    spinlock_release(&shmfs_lock);

    if (!ok)
        return 0;
    d->dcursor++;
    if (is_dir_out)
        *is_dir_out = 0;
    return 1;
}

static int shmfs_opendir(void *fs_data, const char *path, fd_entry_t *out)
{
    (void)fs_data;
    if (*leaf_of(path))
        return -1;

    fd_dir_t *d = (fd_dir_t *)kmalloc(sizeof(fd_dir_t));
    if (!d)
        return -1;
    memset(d, 0, sizeof(*d));
    d->virt_only = 1;
    d->first_read = 1;
    d->refcount = 1;
    d->vnext = shmfs_dir_next;
    out->type = FD_DIR;
    out->used = 1;
    out->cloexec = 0;
    out->dir = d;
    return 0;
}

static int shmfs_readdir(void *fs_data, const char *path, char *buf, size_t bufsz)
{
    (void)fs_data;
    (void)path;
    (void)buf;
    (void)bufsz;
    return -1;
}

static int shmfs_notsup(void *fs_data, const char *path)
{
    (void)fs_data;
    (void)path;
    return -1;
}

static fs_ops_t shmfs_ops = {
    .open = shmfs_open,
    .opendir = shmfs_opendir,
    .readdir = shmfs_readdir,
    .mkdir = shmfs_notsup,
    .rmdir = shmfs_notsup,
    .unlink = shmfs_unlink,
    .stat = shmfs_stat,
    .statfs = shmfs_statfs,
    .create = shmfs_create,
};

void shmfs_init(void)
{
    spinlock_init(&shmfs_lock);
}

fs_ops_t *shmfs_get_ops(void)
{
    return &shmfs_ops;
}
