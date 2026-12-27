#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <ext4.h>
#include <ext4_fs.h>
#include <ext4_mkfs.h>
#include <ext4_errno.h>
#include <ext4_oflags.h>
#include <ext4_blockdev.h>
#include "extfs.h"

#define MP "/t/"

static extfs_io_t dev_io;
static struct ext4_blockdev bd;
static struct ext4_blockdev_iface iface;
static struct ext4_fs mkfs_fs;
static uint8_t sector[512];
static ext4_file cur;
static int cur_open;
static char cur_path[1024];

void *ext4_user_malloc(size_t n) { return malloc(n); }
void *ext4_user_calloc(size_t n, size_t s) { return calloc(n, s); }
void *ext4_user_realloc(void *p, size_t n) { return realloc(p, n); }
void ext4_user_free(void *p) { free(p); }

static int bd_nop(struct ext4_blockdev *b) { (void)b; return EOK; }

static int bd_read(struct ext4_blockdev *b, void *buf, uint64_t lba, uint32_t n)
{
    (void)b;
    return dev_io(lba, n, buf, 0) ? EIO : EOK;
}

static int bd_write(struct ext4_blockdev *b, const void *buf, uint64_t lba, uint32_t n)
{
    (void)b;
    return dev_io(lba, n, (void *)buf, 1) ? EIO : EOK;
}

static void setup(extfs_io_t io, uint64_t base, uint64_t count)
{
    dev_io = io;
    memset(&bd, 0, sizeof(bd));
    memset(&iface, 0, sizeof(iface));
    iface.open = bd_nop;
    iface.close = bd_nop;
    iface.bread = bd_read;
    iface.bwrite = bd_write;
    iface.ph_bsize = 512;
    iface.ph_bcnt = base + count;
    iface.ph_bbuf = sector;
    bd.bdif = &iface;
    bd.part_offset = base * 512;
    bd.part_size = count * 512;
}

static const char *full(const char *p)
{
    static char out[2][1100];
    static int i;
    i ^= 1;
    while (*p == '/')
        p++;
    snprintf(out[i], sizeof(out[i]), MP "%s", p);
    return out[i];
}

int extfs_probe(extfs_io_t io, uint64_t base)
{
    uint8_t s[512];
    return !io(base + 2, 1, s, 0) && s[56] == 0x53 && s[57] == 0xEF;
}

int extfs_format(extfs_io_t io, uint64_t base, uint64_t count, const char *label)
{
    struct ext4_mkfs_info info;
    memset(&info, 0, sizeof(info));
    memset(&mkfs_fs, 0, sizeof(mkfs_fs));
    info.block_size = 4096;
    info.journal = true;
    info.label = label;
    setup(io, base, count);
    return ext4_mkfs(&mkfs_fs, &bd, &info, F_SET_EXT4) == EOK ? 0 : -1;
}

int extfs_attach(extfs_io_t io, uint64_t base, uint64_t count)
{
    setup(io, base, count);
    if (ext4_device_register(&bd, "t") != EOK)
        return -1;
    if (ext4_mount("t", MP, false) != EOK)
    {
        ext4_device_unregister("t");
        return -1;
    }
    ext4_recover(MP);
    ext4_cache_write_back(MP, 1);
    return 0;
}

int extfs_mkdir(const char *path)
{
    ext4_dir d;
    if (!strcmp(path, "/"))
        return 0;
    if (ext4_dir_open(&d, full(path)) == EOK)
    {
        ext4_dir_close(&d);
        return 0;
    }
    if (ext4_dir_mk(full(path)) != EOK)
        return -1;
    ext4_mode_set(full(path), 0755);
    ext4_mtime_set(full(path), (uint32_t)time(NULL));
    return 0;
}

int extfs_begin(const char *path)
{
    snprintf(cur_path, sizeof(cur_path), "%s", full(path));
    if (ext4_fopen2(&cur, cur_path, O_RDWR | O_CREAT | O_TRUNC) != EOK)
        return -1;
    cur_open = 1;
    return 0;
}

int extfs_write(const void *buf, uint32_t n)
{
    size_t done = 0;
    if (!cur_open || ext4_fwrite(&cur, buf, n, &done) != EOK || done != n)
        return -1;
    return 0;
}

int extfs_end(void)
{
    if (!cur_open)
        return -1;
    cur_open = 0;
    if (ext4_fclose(&cur) != EOK)
        return -1;
    ext4_mode_set(cur_path, 0755);
    ext4_mtime_set(cur_path, (uint32_t)time(NULL));
    return 0;
}

int extfs_perm(const char *path, uint32_t mode, uint32_t uid, uint32_t gid)
{
    if (ext4_owner_set(full(path), uid, gid) != EOK)
        return -1;
    return ext4_mode_set(full(path), mode) == EOK ? 0 : -1;
}

int extfs_remove(const char *path, int recursive)
{
    ext4_dir d;
    struct ext4_inode in;
    uint32_t ino;
    if (ext4_raw_inode_fill(full(path), &ino, &in) != EOK)
        return -1;
    if (ext4_dir_open(&d, full(path)) != EOK)
        return ext4_fremove(full(path)) == EOK ? 0 : -1;
    int entries = 0;
    const ext4_direntry *e;
    while ((e = ext4_dir_entry_next(&d)))
        if (e->inode && !(e->name[0] == '.' && (e->name_length == 1 || (e->name_length == 2 && e->name[1] == '.'))))
            entries++;
    ext4_dir_close(&d);
    if (entries && !recursive)
        return -1;
    return ext4_dir_rm(full(path)) == EOK ? 0 : -1;
}

int extfs_export(const char *path, int (*sink)(const void *, uint32_t, void *), void *arg)
{
    ext4_file f;
    uint8_t buf[4096];
    size_t n = 0;
    int r = 0;
    if (ext4_fopen2(&f, full(path), O_RDONLY) != EOK)
        return -1;
    while (!r && ext4_fread(&f, buf, sizeof(buf), &n) == EOK && n)
        r = sink(buf, (uint32_t)n, arg);
    ext4_fclose(&f);
    return r;
}

int extfs_list(const char *path, void (*each)(const char *, int))
{
    ext4_dir d;
    const ext4_direntry *e;
    if (ext4_dir_open(&d, full(path)) != EOK)
        return -1;
    while ((e = ext4_dir_entry_next(&d)))
    {
        char name[256];
        if (!e->inode)
            continue;
        memcpy(name, e->name, e->name_length);
        name[e->name_length] = 0;
        if (strcmp(name, ".") && strcmp(name, ".."))
            each(name, e->inode_type == EXT4_DE_DIR);
    }
    ext4_dir_close(&d);
    return 0;
}

int extfs_usage(uint64_t *total_kb, uint64_t *free_kb)
{
    struct ext4_mount_stats s;
    if (ext4_mount_point_stats(MP, &s) != EOK)
        return -1;
    *total_kb = s.blocks_count * (uint64_t)s.block_size / 1024;
    *free_kb = s.free_blocks_count * (uint64_t)s.block_size / 1024;
    return 0;
}

int extfs_finish(void)
{
    if (cur_open)
        extfs_end();
    ext4_cache_write_back(MP, 0);
    int r = ext4_umount(MP) == EOK ? 0 : -1;
    ext4_device_unregister("t");
    return r;
}
