#include <ext4.h>
#include <ext4_inode.h>
#include <ext4_fs.h>
#include <ext4_errno.h>
#include <ext4_oflags.h>
#include <ext4_blockdev.h>
#include <ext4_super.h>
#include <string.h>
#include "ext_ops.h"
#include "../../../libk/core/perm.h"
#include "../fat.h"
#include "../ata.h"
#include "../../rtc.h"
#include "../../../libk/core/mem.h"

#define EXT_SLOTS 4
#define ORPHANS "/.zorphan"

typedef struct ext_node
{
    uint32_t ino;
    uint32_t refs;
    uint64_t size;
    int orphan;
    struct ext_node *next;
} ext_node_t;

typedef struct
{
    int used;
    int drive;
    int dirty;
    char dev[4];
    char mp[8];
    ext_node_t *nodes;
    struct ext4_blockdev bd;
    struct ext4_blockdev_iface iface;
    uint8_t pbuf[512];
} ext_fs_t;

typedef struct
{
    ext_fs_t *fs;
    ext_node_t *node;
    ext4_file file;
    uint64_t pos;
    int dirty;
} ext_handle_t;

typedef struct
{
    uint8_t is_dir;
    char name[256];
} ext_dent_t;

typedef struct
{
    ext_dent_t *items;
    uint32_t count;
} ext_snap_t;

static ext_fs_t slots[EXT_SLOTS];
static char full_a[640], full_b[640], res_a[512], res_b[512], walk_buf[512], next_buf[1024], link_buf[512];

static int bd_open(struct ext4_blockdev *bd) { (void)bd; return EOK; }
static int bd_close(struct ext4_blockdev *bd) { (void)bd; return EOK; }

static int bd_io(struct ext4_blockdev *bd, uint8_t *buf, uint64_t lba, uint32_t cnt, int write)
{
    ext_fs_t *fs = bd->bdif->p_user;
    while (cnt)
    {
        uint32_t n = cnt > 254 ? 254 : cnt;
        int r = write ? ata_write_sectors(fs->drive, lba, (uint8_t)n, buf)
                      : ata_read_sectors(fs->drive, lba, (uint8_t)n, buf);
        if (r != ATA_SUCCESS)
            return EIO;
        buf += n * 512;
        lba += n;
        cnt -= n;
    }
    return EOK;
}

static int bd_read(struct ext4_blockdev *bd, void *buf, uint64_t lba, uint32_t cnt)
{
    return bd_io(bd, buf, lba, cnt, 0);
}

static int bd_write(struct ext4_blockdev *bd, const void *buf, uint64_t lba, uint32_t cnt)
{
    ((ext_fs_t *)bd->bdif->p_user)->dirty = 1;
    return bd_io(bd, (uint8_t *)buf, lba, cnt, 1);
}

static uint64_t le(const uint8_t *p, int n)
{
    uint64_t v = 0;
    while (n--)
        v = (v << 8) | p[n];
    return v;
}

static int is_super(int drive, uint64_t start)
{
    uint8_t s[512];
    if (ata_read_sectors(drive, start + 2, 1, s) != ATA_SUCCESS)
        return 0;
    return le(s + 56, 2) == 0xEF53;
}

static int find_partition(int drive, uint64_t *start, uint64_t *count)
{
    uint8_t mbr[512], sec[512];
    if (ata_drive_exists(drive) != ATA_SUCCESS || ata_is_atapi(drive))
        return -1;
    if (is_super(drive, 0))
    {
        *start = 0;
        *count = ata_sector_count(drive);
        return 0;
    }
    if (ata_read_sectors(drive, 0, 1, mbr) != ATA_SUCCESS || le(mbr + 510, 2) != 0xAA55)
        return -1;
    if (mbr[450] == 0xEE)
    {
        if (ata_read_sectors(drive, 1, 1, sec) != ATA_SUCCESS || memcmp(sec, "EFI PART", 8))
            return -1;
        uint64_t table = le(sec + 72, 8);
        uint32_t n = le(sec + 80, 4), esz = le(sec + 84, 4);
        if (esz < 128 || esz > 512 || n > 128)
            return -1;
        uint32_t per = 512 / esz;
        for (uint32_t i = 0; i < n; i++)
        {
            if (i % per == 0 && ata_read_sectors(drive, table + i / per, 1, sec) != ATA_SUCCESS)
                return -1;
            uint8_t *e = sec + (i % per) * esz;
            uint64_t first = le(e + 32, 8), last = le(e + 40, 8);
            if (first && last > first && is_super(drive, first))
            {
                *start = first;
                *count = last - first + 1;
                return 0;
            }
        }
        return -1;
    }
    for (int i = 0; i < 4; i++)
    {
        uint8_t *e = mbr + 446 + i * 16;
        uint64_t first = le(e + 8, 4), len = le(e + 12, 4);
        if (e[4] && first && len && is_super(drive, first))
        {
            *start = first;
            *count = len;
            return 0;
        }
    }
    return -1;
}

int ext_probe(int drive)
{
    uint64_t s, c;
    fat_lock();
    int r = find_partition(drive, &s, &c);
    fat_unlock();
    return r == 0;
}

static const char *full(ext_fs_t *fs, const char *rel, char *out)
{
    while (*rel == '/')
        rel++;
    snprintf(out, 640, "%s%s", fs->mp, rel);
    return out;
}

static void squash(char *p)
{
    char *w = p;
    const char *r = p;
    while (*r)
    {
        while (*r == '/')
            r++;
        size_t n = 0;
        while (r[n] && r[n] != '/')
            n++;
        if (n == 2 && r[0] == '.' && r[1] == '.')
        {
            while (w > p && *--w != '/')
                ;
        }
        else if (n && !(n == 1 && r[0] == '.'))
        {
            *w++ = '/';
            memmove(w, r, n);
            w += n;
        }
        r += n;
    }
    if (w == p)
        *w++ = '/';
    *w = 0;
}

static int lookup(ext_fs_t *fs, const char *rel, uint32_t *ino, struct ext4_inode *in)
{
    return ext4_raw_inode_fill(full(fs, rel, full_a), ino, in) == EOK ? 0 : -1;
}

static uint32_t mode_of(ext_fs_t *fs, struct ext4_inode *in)
{
    struct ext4_sblock *sb;
    ext4_get_sblock(fs->mp, &sb);
    return ext4_inode_get_mode(sb, in);
}

static uint64_t size_of(ext_fs_t *fs, struct ext4_inode *in)
{
    struct ext4_sblock *sb;
    ext4_get_sblock(fs->mp, &sb);
    return ext4_inode_get_size(sb, in);
}

static int resolve(ext_fs_t *fs, const char *rel, int follow, char *out)
{
    snprintf(walk_buf, sizeof(walk_buf), "%s", rel);
    squash(walk_buf);
    for (int depth = 0; depth < 9; depth++)
    {
        size_t len = strlen(walk_buf), end = 1;
        int jumped = 0;
        while (end <= len && !jumped)
        {
            while (walk_buf[end] && walk_buf[end] != '/')
                end++;
            char keep = walk_buf[end];
            walk_buf[end] = 0;
            uint32_t ino;
            struct ext4_inode in;
            int found = lookup(fs, walk_buf, &ino, &in) == 0;
            if (found && (mode_of(fs, &in) & 0xF000) == 0xA000 && (keep || follow))
            {
                size_t n = 0;
                if (ext4_readlink(full(fs, walk_buf, full_a), link_buf, sizeof(link_buf) - 1, &n) != EOK)
                    return -1;
                link_buf[n] = 0;
                char *slash = strrchr(walk_buf, '/');
                *slash = 0;
                if (link_buf[0] == '/')
                    snprintf(next_buf, sizeof(next_buf), "%s/%s", link_buf, keep ? walk_buf + end + 1 : "");
                else
                {
                    char parent[512];
                    snprintf(parent, sizeof(parent), "%s", walk_buf);
                    snprintf(next_buf, sizeof(next_buf), "%s/%s/%s", parent, link_buf, keep ? slash + (walk_buf + end - slash) + 1 : "");
                }
                if (strlen(next_buf) >= sizeof(walk_buf))
                    return -1;
                squash(next_buf);
                strcpy(walk_buf, next_buf);
                jumped = 1;
            }
            else
            {
                walk_buf[end] = keep;
                if (!found || !keep)
                {
                    strcpy(out, walk_buf);
                    return 0;
                }
                end++;
            }
        }
        if (!jumped)
        {
            strcpy(out, walk_buf);
            return 0;
        }
    }
    return -40;
}

static ext_node_t *node_find(ext_fs_t *fs, uint32_t ino)
{
    for (ext_node_t *n = fs->nodes; n; n = n->next)
        if (n->ino == ino)
            return n;
    return NULL;
}

static void touch(ext_fs_t *fs, const char *rel)
{
    ext4_mtime_set(full(fs, rel, full_a), (uint32_t)rtc_unix_time());
}

static int sync_fs(ext_fs_t *fs)
{
    int r = ext4_cache_flush(fs->mp);
    if (r == EOK && fs->dirty)
    {
        r = ext4_sb_write(&fs->bd, &fs->bd.fs->sb);
        if (r == EOK)
            fs->dirty = 0;
    }
    return r;
}

void ext_sync_locked(void)
{
    for (int i = 0; i < EXT_SLOTS; i++)
        if (slots[i].used)
            sync_fs(&slots[i]);
}

static int h_read(fd_file_t *f, void *buf, uint32_t size, uint32_t *br)
{
    ext_handle_t *h = f->priv;
    size_t got = 0;
    int r = EOK;
    fat_lock();
    if (h->pos < h->node->size)
    {
        h->file.fsize = h->node->size;
        h->file.fpos = h->pos;
        r = ext4_fread(&h->file, buf, size, &got);
        h->pos += got;
    }
    fat_unlock();
    if (br)
        *br = got;
    return r == EOK ? 0 : -1;
}

static int write_at(ext_handle_t *h, uint64_t pos, const void *buf, uint32_t size)
{
    size_t done = 0;
    h->file.fsize = h->node->size;
    h->file.fpos = pos;
    int r = ext4_fwrite(&h->file, buf, size, &done);
    if (pos + done > h->node->size)
        h->node->size = pos + done;
    h->dirty = 1;
    return (r == EOK && done == size) ? 0 : -1;
}

static int zero_to(ext_handle_t *h, uint64_t target)
{
    static const uint8_t zeros[4096];
    while (h->node->size < target)
    {
        uint64_t n = target - h->node->size;
        if (write_at(h, h->node->size, zeros, n > sizeof(zeros) ? sizeof(zeros) : n))
            return -1;
    }
    return 0;
}

static int h_write(fd_file_t *f, const void *buf, uint32_t size)
{
    ext_handle_t *h = f->priv;
    if (!f->writable)
        return -1;
    fat_lock();
    int r = zero_to(h, h->pos);
    if (!r && size)
        r = write_at(h, h->pos, buf, size);
    if (!r)
        h->pos += size;
    fat_unlock();
    return r;
}

static int h_lseek(fd_file_t *f, int32_t offset, int whence)
{
    ext_handle_t *h = f->priv;
    if (whence < 0 || whence > 2)
        return -22;
    fat_lock();
    int64_t pos = offset;
    if (whence == 1)
        pos += h->pos;
    else if (whence == 2)
        pos += h->node->size;
    if (pos >= 0 && pos <= 0x7FFFFFFF)
        h->pos = pos;
    else
        pos = -22;
    fat_unlock();
    return (int)pos;
}

static uint32_t h_size(fd_file_t *f)
{
    return (uint32_t)((ext_handle_t *)f->priv)->node->size;
}

static void fill_attr(ext_fs_t *fs, uint32_t ino, struct ext4_inode *in, vfs_attr_t *a)
{
    a->mode = mode_of(fs, in);
    a->nlink = ext4_inode_get_links_cnt(in);
    a->uid = ext4_inode_get_uid(in);
    a->gid = ext4_inode_get_gid(in);
    a->ino = ino;
    a->size = size_of(fs, in);
    a->mtime = ext4_inode_get_modif_time(in);
}

static int h_getattr(fd_file_t *f, vfs_attr_t *a)
{
    ext_handle_t *h = f->priv;
    a->mode = 0100644;
    a->nlink = 1;
    a->uid = a->gid = 0;
    a->ino = h->node->ino;
    a->size = h->node->size;
    a->mtime = 0;
    if (h->node->orphan)
        return 0;
    fat_lock();
    struct ext4_inode_ref ref;
    if (ext4_fs_get_inode_ref((struct ext4_fs *)h->fs->bd.fs, h->node->ino, &ref) == EOK)
    {
        fill_attr(h->fs, h->node->ino, ref.inode, a);
        ext4_fs_put_inode_ref(&ref);
    }
    fat_unlock();
    return 0;
}

static int64_t h_mtime(fd_file_t *f)
{
    vfs_attr_t a;
    h_getattr(f, &a);
    return a.mtime;
}

static int h_truncate(fd_file_t *f, uint32_t size)
{
    ext_handle_t *h = f->priv;
    int r;
    if (!f->writable)
        return -1;
    fat_lock();
    if (size > h->node->size)
        r = zero_to(h, size);
    else
    {
        h->file.fsize = h->node->size;
        r = ext4_ftruncate(&h->file, size) == EOK ? 0 : -1;
        if (!r)
            h->node->size = size;
        h->dirty = 1;
    }
    fat_unlock();
    return r;
}

static int h_sync(fd_file_t *f)
{
    ext_handle_t *h = f->priv;
    fat_lock();
    int r = sync_fs(h->fs);
    fat_unlock();
    return r == EOK ? 0 : -1;
}

static const char *orphan_path(uint32_t ino)
{
    static char p[32];
    snprintf(p, sizeof(p), ORPHANS "/%u", ino);
    return p;
}

static void h_release(fd_file_t *f)
{
    ext_handle_t *h = f->priv;
    ext_fs_t *fs = h->fs;
    ext_node_t *node = h->node;
    fat_lock();
    if (h->dirty && !node->orphan)
    {
        struct ext4_inode_ref ref;
        if (ext4_fs_get_inode_ref((struct ext4_fs *)fs->bd.fs, node->ino, &ref) == EOK)
        {
            ext4_inode_set_modif_time(ref.inode, (uint32_t)rtc_unix_time());
            ref.dirty = true;
            ext4_fs_put_inode_ref(&ref);
        }
    }
    ext4_fclose(&h->file);
    if (--node->refs == 0)
    {
        if (node->orphan)
            ext4_fremove(full(fs, orphan_path(node->ino), full_a));
        ext_node_t **pp = &fs->nodes;
        while (*pp != node)
            pp = &(*pp)->next;
        *pp = node->next;
        kfree(node);
    }
    fat_unlock();
    kfree(h);
}

static const vfs_file_ops_t file_ops = {
    .read = h_read,
    .write = h_write,
    .lseek = h_lseek,
    .size = h_size,
    .mtime = h_mtime,
    .truncate = h_truncate,
    .sync = h_sync,
    .getattr = h_getattr,
    .release = h_release,
};

static void own(const char *p)
{
    cred_t *c = perm_cred();
    if (c && (c->euid || c->egid))
        ext4_owner_set(p, c->euid, c->egid);
}

static int op_open(void *data, const char *path, int write, fd_entry_t *out)
{
    ext_fs_t *fs = data;
    ext_handle_t *h = kmalloc(sizeof(*h));
    fd_file_t *file = kmalloc(sizeof(*file));
    if (!h || !file)
        goto fail_nolock;
    memset(h, 0, sizeof(*h));
    memset(file, 0, sizeof(*file));
    fat_lock();
    uint32_t ino;
    struct ext4_inode in;
    if (resolve(fs, path, 1, res_a))
        goto fail;
    int exists = lookup(fs, res_a, &ino, &in) == 0;
    if (exists && (mode_of(fs, &in) & 0xF000) != 0x8000)
        goto fail;
    if (!exists && !write)
        goto fail;
    int flags = !write ? O_RDONLY : (O_RDWR | O_CREAT | (write == 2 ? O_TRUNC : 0));
    if (ext4_fopen2(&h->file, full(fs, res_a, full_a), flags) != EOK)
        goto fail;
    if (!exists)
    {
        ext4_mode_set(full_a, 0644);
        own(full_a);
        touch(fs, res_a);
    }
    if (lookup(fs, res_a, &ino, &in))
        goto fail;
    ext_node_t *node = node_find(fs, ino);
    if (!node)
    {
        node = kmalloc(sizeof(*node));
        if (!node)
            goto fail;
        memset(node, 0, sizeof(*node));
        node->ino = ino;
        node->next = fs->nodes;
        fs->nodes = node;
    }
    node->size = size_of(fs, &in);
    node->refs++;
    h->fs = fs;
    h->node = node;
    fat_unlock();
    file->writable = write;
    file->refcount = 1;
    file->ino = ino;
    file->fops = &file_ops;
    file->priv = h;
    out->type = FD_FILE;
    out->used = 1;
    out->file = file;
    return 0;
fail:
    fat_unlock();
fail_nolock:
    if (h)
        kfree(h);
    if (file)
        kfree(file);
    return -1;
}

static int scan_dir(ext_fs_t *fs, const char *rel, ext_snap_t *snap)
{
    ext4_dir d;
    uint32_t cap = 0;
    snap->items = NULL;
    snap->count = 0;
    if (ext4_dir_open(&d, full(fs, rel, full_b)) != EOK)
        return -1;
    const ext4_direntry *e;
    while ((e = ext4_dir_entry_next(&d)))
    {
        uint32_t n = e->name_length;
        if (!e->inode || !n || n > 255)
            continue;
        if (e->name[0] == '.' && (n == 1 || (n == 2 && e->name[1] == '.')))
            continue;
        if (n == 8 && !memcmp(e->name, ORPHANS + 1, 8))
            continue;
        if (snap->count == cap)
        {
            cap = cap ? cap * 2 : 32;
            ext_dent_t *ni = krealloc(snap->items, cap * sizeof(*ni));
            if (!ni)
                break;
            snap->items = ni;
        }
        ext_dent_t *it = &snap->items[snap->count++];
        memcpy(it->name, e->name, n);
        it->name[n] = 0;
        it->is_dir = e->inode_type == EXT4_DE_DIR;
    }
    ext4_dir_close(&d);
    return 0;
}

static int d_next(fd_dir_t *d, char *name, int *is_dir)
{
    ext_snap_t *s = d->priv;
    if ((uint32_t)d->dcursor >= s->count)
        return 0;
    ext_dent_t *it = &s->items[d->dcursor++];
    if (name)
        strcpy(name, it->name);
    if (is_dir)
        *is_dir = it->is_dir;
    return 1;
}

static void d_release(fd_dir_t *d)
{
    ext_snap_t *s = d->priv;
    if (s->items)
        kfree(s->items);
    kfree(s);
}

static int op_opendir(void *data, const char *path, fd_entry_t *out)
{
    ext_fs_t *fs = data;
    fd_dir_t *dir = kmalloc(sizeof(*dir));
    ext_snap_t *s = kmalloc(sizeof(*s));
    int r = -1;
    if (dir && s)
    {
        fat_lock();
        if (!resolve(fs, path, 1, res_a))
            r = scan_dir(fs, res_a, s);
        fat_unlock();
    }
    if (r)
    {
        if (dir)
            kfree(dir);
        if (s)
            kfree(s);
        return -1;
    }
    memset(dir, 0, sizeof(*dir));
    dir->virt_only = 1;
    dir->first_read = 1;
    dir->refcount = 1;
    dir->priv = s;
    dir->vnext = d_next;
    dir->release = d_release;
    out->type = FD_DIR;
    out->used = 1;
    out->dir = dir;
    return 0;
}

static int op_readdir(void *data, const char *path, char *buf, size_t size)
{
    fd_entry_t e;
    if (!size || op_opendir(data, path, &e))
        return -1;
    ext_snap_t *s = e.dir->priv;
    size_t pos = 0;
    for (uint32_t i = 0; i < s->count; i++)
    {
        if (pos + strlen(s->items[i].name) + 9 >= size)
            break;
        pos += snprintf(buf + pos, size - pos, "%s%s\n", s->items[i].is_dir ? "[DIR]  " : "       ", s->items[i].name);
    }
    buf[pos] = 0;
    d_release(e.dir);
    kfree(e.dir);
    return 0;
}

static int do_remove(ext_fs_t *fs, const char *rel)
{
    uint32_t ino;
    struct ext4_inode in;
    if (lookup(fs, rel, &ino, &in) || (mode_of(fs, &in) & 0xF000) == 0x4000)
        return -1;
    ext_node_t *node = node_find(fs, ino);
    if (node && ext4_inode_get_links_cnt(&in) <= 1)
    {
        ext4_dir_mk(full(fs, ORPHANS, full_a));
        if (ext4_frename(full(fs, rel, full_a), full(fs, orphan_path(ino), full_b)) != EOK)
            return -1;
        node->orphan = 1;
        return 0;
    }
    return ext4_fremove(full(fs, rel, full_a)) == EOK ? 0 : -1;
}

static int empty_dir(ext_fs_t *fs, const char *rel)
{
    ext_snap_t s;
    if (scan_dir(fs, rel, &s))
        return 0;
    if (s.items)
        kfree(s.items);
    return s.count == 0;
}

#define LOCKED(follow, body)                          \
    ext_fs_t *fs = data;                              \
    int r = -1;                                       \
    fat_lock();                                       \
    if (!resolve(fs, path, follow, res_a))            \
    {                                                 \
        body                                          \
    }                                                 \
    fat_unlock();                                     \
    return r;

static int op_mkdir(void *data, const char *path)
{
    LOCKED(0, uint32_t ino; struct ext4_inode in;
           if (lookup(fs, res_a, &ino, &in) && ext4_dir_mk(full(fs, res_a, full_a)) == EOK) {
               ext4_mode_set(full_a, 0755);
               own(full_a);
               touch(fs, res_a);
               r = 0;
           })
}

static int op_rmdir(void *data, const char *path)
{
    LOCKED(0, if (strcmp(res_a, "/") && empty_dir(fs, res_a))
               r = ext4_dir_rm(full(fs, res_a, full_a)) == EOK ? 0 : -1;)
}

static int op_unlink(void *data, const char *path)
{
    LOCKED(0, r = do_remove(fs, res_a);)
}

static int op_stat(void *data, const char *path)
{
    LOCKED(1, uint32_t ino; struct ext4_inode in; r = lookup(fs, res_a, &ino, &in);)
}

static int op_getattr(void *data, const char *path, int follow, vfs_attr_t *a)
{
    LOCKED(follow, uint32_t ino; struct ext4_inode in;
           if (!lookup(fs, res_a, &ino, &in)) {
               fill_attr(fs, ino, &in, a);
               r = 0;
           })
}

static int op_create(void *data, const char *path)
{
    fd_entry_t e;
    if (op_open(data, path, 1, &e))
        return -1;
    h_release(e.file);
    kfree(e.file);
    return 0;
}

static int op_utime(void *data, const char *path, uint64_t mtime)
{
    LOCKED(1, r = ext4_mtime_set(full(fs, res_a, full_a), (uint32_t)mtime) == EOK ? 0 : -1;)
}

static int op_chmod(void *data, const char *path, uint32_t mode)
{
    LOCKED(1, r = ext4_mode_set(full(fs, res_a, full_a), mode & 07777) == EOK ? 0 : -1;)
}

static int op_chown(void *data, const char *path, uint32_t uid, uint32_t gid)
{
    LOCKED(1, uint32_t u; uint32_t g; full(fs, res_a, full_a);
           if (ext4_owner_get(full_a, &u, &g) == EOK)
               r = ext4_owner_set(full_a, uid == (uint32_t)-1 ? u : uid, gid == (uint32_t)-1 ? g : gid) == EOK ? 0 : -1;)
}

static int op_readlink(void *data, const char *path, char *buf, size_t size)
{
    LOCKED(0, size_t n = 0;
           if (ext4_readlink(full(fs, res_a, full_a), buf, size, &n) == EOK)
               r = (int)n;)
}

static int op_symlink(void *data, const char *target, const char *path)
{
    LOCKED(0, uint32_t ino; struct ext4_inode in;
           if (!lookup(fs, res_a, &ino, &in))
               r = -17;
           else if (ext4_fsymlink(target, full(fs, res_a, full_a)) == EOK) {
               own(full_a);
               r = 0;
           })
}

static int op_link(void *data, const char *path, const char *new_path)
{
    LOCKED(0, uint32_t ino; struct ext4_inode in;
           if (resolve(fs, new_path, 0, res_b) == 0) {
               if (!lookup(fs, res_b, &ino, &in))
                   r = -17;
               else if (!lookup(fs, res_a, &ino, &in) && (mode_of(fs, &in) & 0xF000) != 0x4000)
                   r = ext4_flink(full(fs, res_a, full_a), full(fs, res_b, full_b)) == EOK ? 0 : -1;
           })
}

static int do_rename(ext_fs_t *fs, const char *from, const char *to)
{
    uint32_t ino, ino2;
    struct ext4_inode in, in2;
    if (lookup(fs, from, &ino, &in))
        return -1;
    int dir = (mode_of(fs, &in) & 0xF000) == 0x4000;
    size_t n = strlen(from);
    if (dir && !strncmp(from, to, n) && to[n] == '/')
        return -22;
    if (!lookup(fs, to, &ino2, &in2))
    {
        if (ino == ino2)
            return 0;
        int dir2 = (mode_of(fs, &in2) & 0xF000) == 0x4000;
        if (dir != dir2)
            return dir2 ? -21 : -20;
        if (dir2)
        {
            if (!empty_dir(fs, to))
                return -39;
            if (ext4_dir_rm(full(fs, to, full_a)) != EOK)
                return -1;
        }
        else if (do_remove(fs, to))
            return -1;
    }
    return ext4_frename(full(fs, from, full_a), full(fs, to, full_b)) == EOK ? 0 : -1;
}

static int op_rename(void *data, const char *path, const char *new_path)
{
    LOCKED(0, if (resolve(fs, new_path, 0, res_b) == 0) r = do_rename(fs, res_a, res_b);)
}

static int op_statfs(void *data, const char *path, vfs_statfs_t *out)
{
    ext_fs_t *fs = data;
    struct ext4_mount_stats s;
    (void)path;
    fat_lock();
    int r = ext4_mount_point_stats(fs->mp, &s);
    fat_unlock();
    if (r != EOK)
        return -1;
    memset(out, 0, sizeof(*out));
    out->f_type = 0xEF53;
    out->f_bsize = out->f_frsize = s.block_size;
    out->f_blocks = s.blocks_count;
    out->f_bfree = out->f_bavail = s.free_blocks_count;
    out->f_files = s.inodes_count;
    out->f_ffree = s.free_inodes_count;
    out->f_namelen = 255;
    return 0;
}

static fs_ops_t ops = {
    .open = op_open,
    .opendir = op_opendir,
    .readdir = op_readdir,
    .mkdir = op_mkdir,
    .rmdir = op_rmdir,
    .unlink = op_unlink,
    .rename = op_rename,
    .stat = op_stat,
    .statfs = op_statfs,
    .create = op_create,
    .utime = op_utime,
    .readlink = op_readlink,
    .getattr = op_getattr,
    .symlink = op_symlink,
    .link = op_link,
    .chmod = op_chmod,
    .chown = op_chown,
};

fs_ops_t *ext_get_ops(void) { return &ops; }

static void purge_orphans(ext_fs_t *fs)
{
    ext_snap_t s;
    if (scan_dir(fs, ORPHANS, &s))
        return;
    for (uint32_t i = 0; i < s.count; i++)
    {
        char p[300];
        snprintf(p, sizeof(p), ORPHANS "/%s", s.items[i].name);
        ext4_fremove(full(fs, p, full_a));
    }
    if (s.items)
        kfree(s.items);
}

void *ext_attach(int drive)
{
    uint64_t start, count;
    ext_fs_t *fs = NULL;
    int i;
    fat_lock();
    for (i = 0; i < EXT_SLOTS; i++)
        if (!slots[i].used)
        {
            fs = &slots[i];
            break;
        }
    if (!fs || find_partition(drive, &start, &count))
        goto fail;
    memset(fs, 0, sizeof(*fs));
    fs->drive = drive;
    fs->iface.open = bd_open;
    fs->iface.close = bd_close;
    fs->iface.bread = bd_read;
    fs->iface.bwrite = bd_write;
    fs->iface.ph_bsize = 512;
    fs->iface.ph_bcnt = start + count;
    fs->iface.ph_bbuf = fs->pbuf;
    fs->iface.p_user = fs;
    fs->bd.bdif = &fs->iface;
    fs->bd.part_offset = start * 512;
    fs->bd.part_size = count * 512;
    snprintf(fs->dev, sizeof(fs->dev), "e%d", i);
    snprintf(fs->mp, sizeof(fs->mp), "/e%d/", i);
    if (ext4_device_register(&fs->bd, fs->dev) != EOK)
        goto fail;
    if (ext4_mount(fs->dev, fs->mp, false) != EOK)
    {
        ext4_device_unregister(fs->dev);
        goto fail;
    }
    ext4_recover(fs->mp);
    ext4_cache_write_back(fs->mp, 1);
    fs->used = 1;
    purge_orphans(fs);
    fat_unlock();
    return fs;
fail:
    fat_unlock();
    return NULL;
}

int ext_detach(void *data)
{
    ext_fs_t *fs = data;
    int r = -1;
    fat_lock();
    if (!fs->nodes)
    {
        ext4_cache_write_back(fs->mp, 0);
        if (ext4_umount(fs->mp) == EOK)
        {
            ext4_device_unregister(fs->dev);
            fs->used = 0;
            r = 0;
        }
    }
    fat_unlock();
    return r;
}

int ext_has_file(int drive, const char *path)
{
    fs_ops_t *o = &ops;
    void *fs = ext_attach(drive);
    if (!fs)
        return 0;
    vfs_attr_t a;
    int found = o->getattr(fs, path, 1, &a) == 0 && (a.mode & 0xF000) == 0x8000;
    ext_detach(fs);
    return found;
}
