/**
 * 
 * @file : /src/drv/disk/vfs.c
 * @brief : Virtual filesystem layer - path resolution, mount management, file/dir operations.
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

#include "vfs.h"
#include "vfs_mount.h"
#include "fatfs_ops.h"
#include "ext/ext_ops.h"
#include "devfs.h"
#include "procfs.h"
#include "shmfs.h"
#include "../../libk/core/shm.h"
#include "ata.h"
#include "../../libk/string.h"
#include "../../libk/spinlock.h"
#include "../../libk/core/perm.h"
#include "../../libk/debug/log.h"
#include "../../libk/core/fd.h"
#include "../../libk/core/unix_sock.h"
#include "../../libk/core/mem.h"
#include "../../kernel/sched.h"

#define FOPS(e) ((e)->type == FD_FILE && (e)->file && (e)->file->fops)

static int  drive_vol[4] = {-1, -1, -1, -1};
static char drive_path[4][32];
static uint8_t vol_used[FF_VOLUMES];
static void *drive_ext[4];
static int boot_drive_hint;

void vfs_set_boot_drive(int d)
{
    boot_drive_hint = d;
}

int vfs_drive_vol(int d)
{
    return (d >= 0 && d < 4) ? drive_vol[d] : -1;
}

void vfs_drive_path(int d, char *out, size_t sz)
{
    if (sz == 0) return;
    out[0] = '\0';
    if (d < 0 || d >= 4 || drive_vol[d] < 0) return;
    strncpy(out, drive_path[d], sz - 1);
    out[sz - 1] = '\0';
}

int vfs_attach_drive(int d)
{
    if (d < 0 || d >= 4 || drive_vol[d] >= 0 || ata_drive_exists(d) != ATA_SUCCESS)
        return -1;

    int vol = -1;
    for (int i = 0; i < FF_VOLUMES; i++) {
        if (!vol_used[i]) { vol = i; break; }
    }
    if (vol < 0) return -1;

    void *ext = ext_probe(d) ? ext_attach(d) : NULL;
    void *fdata;
    if (ext) {
        fdata = ext;
    } else {
        fat_map_volume(vol, (uint8_t)d);
        if (vol > 0 && fat_mount_vol(vol) != FAT_OK) {
            log("VFS: ATA drive %d: no usable filesystem, skipping", 3, 0, d);
            return -1;
        }
        fdata = fatfs_make_data(vol);
        if (!fdata) return -1;
    }

    char mpath[32];
    if (vol == 0)
        strcpy(mpath, "/");
    else
        snprintf(mpath, sizeof(mpath), "/mnt/drv%d", vol);
    if (vfs_mount(mpath, ext ? ext_get_ops() : fatfs_get_ops(), fdata) != 0) {
        if (ext) ext_detach(ext);
        else {
            kfree(fdata);
            if (vol > 0) fat_unmount_vol(vol);
        }
        return -1;
    }

    drive_ext[d] = ext;
    vol_used[vol] = 1;
    drive_vol[d] = vol;
    strcpy(drive_path[d], mpath);
    log("VFS: %s -> ATA drive %d", 4, 0, mpath, d);
    return vol;
}

int vfs_detach_drive(int d)
{
    if (d < 0 || d >= 4) return -1;
    int vol = drive_vol[d];
    if (vol < 0) return 0;
    if (vol == 0) return -1;
    if (drive_ext[d]) {
        if (ext_detach(drive_ext[d]) != 0) return -1;
        drive_ext[d] = NULL;
        vfs_umount(drive_path[d]);
    } else {
        if (vfs_umount(drive_path[d]) != 0) return -1;
        fat_unmount_vol(vol);
    }
    vol_used[vol] = 0;
    drive_vol[d] = -1;
    drive_path[d][0] = '\0';
    return 0;
}

int vfs_init(void)
{
    vfs_mount_init();
    devfs_init();

    if (vfs_mount("/dev", devfs_get_ops(), NULL) != 0) {
        log("VFS: failed to mount devfs", 3, 0);
        return -1;
    }
    log("VFS: mounted devfs at /dev", 4, 0);

    if (vfs_mount("/proc", procfs_get_ops(), NULL) != 0)
        log("VFS: failed to mount procfs", 3, 0);
    else
        log("VFS: mounted procfs at /proc", 4, 0);

    shmfs_init();
    if (vfs_mount("/dev/shm", shmfs_get_ops(), NULL) != 0)
        log("VFS: failed to mount shmfs", 3, 0);
    else
        log("VFS: mounted shmfs at /dev/shm", 4, 0);

    int mounted = 0;
    if (vfs_attach_drive(boot_drive_hint) >= 0)
        mounted++;
    for (int d = 0; d < 4; d++) {
        if (vfs_attach_drive(d) >= 0)
            mounted++;
    }

    log("VFS: %d volume(s) mounted.", 4, 0, mounted);
    return mounted;
}

static void normalize_path(const char *in, char *out, size_t outsz)
{
    char parts[32][256];
    int  depth = 0;
    int  abs   = (in[0] == '/');
    char tmp[512];
    strncpy(tmp, in, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    char *tok = tmp;
    while (*tok) {
        while (*tok == '/') tok++;
        if (!*tok) break;
        char *end = tok;
        while (*end && *end != '/') end++;
        int len = (int)(end - tok);
        if (len == 1 && tok[0] == '.') { tok = end; continue; }
        if (len == 2 && tok[0] == '.' && tok[1] == '.') {
            if (depth > 0) depth--;
        } else if (len > 0 && len < 256 && depth < 32) {
            memcpy(parts[depth], tok, len);
            parts[depth][len] = '\0';
            depth++;
        }
        tok = end;
    }

    size_t pos = 0;
    if (abs && pos + 1 < outsz) out[pos++] = '/';
    for (int i = 0; i < depth; i++) {
        if (i > 0 && pos + 1 < outsz) out[pos++] = '/';
        for (int j = 0; parts[i][j] && pos + 1 < outsz; j++)
            out[pos++] = parts[i][j];
    }
    if (pos == 0 && pos + 1 < outsz) out[pos++] = '/';
    out[pos] = '\0';
}

static const char *task_cwd(void)
{
    task_t *t = sched_current_task();
    if (t && t->cwd[0]) return t->cwd;
    return "/";
}

static void strip_legacy_root(char *path)
{
    static const char legacy[] = "/mnt/drv0";
    size_t n = sizeof(legacy) - 1;
    if (strncmp(path, legacy, n) != 0) return;
    if (path[n] == '\0') {
        path[0] = '/';
        path[1] = '\0';
    } else if (path[n] == '/') {
        memmove(path, path + n, strlen(path + n) + 1);
    }
}

static void resolve_path(const char *path, char *out, size_t outsz)
{
    char joined[512];
    if (path[0] == '/')
        strncpy(joined, path, sizeof(joined) - 1);
    else
        snprintf(joined, sizeof(joined), "%s/%s", task_cwd(), path);
    joined[sizeof(joined) - 1] = '\0';
    normalize_path(joined, out, outsz);
    strip_legacy_root(out);
}

static int mount_component(const char *dir, const char *mpath, char *comp, size_t sz)
{
    size_t dlen = strlen(dir);
    const char *after;
    if (dlen == 1) {
        if (mpath[0] != '/' || mpath[1] == '\0') return 0;
        after = mpath + 1;
    } else {
        if (strncmp(mpath, dir, dlen) != 0 || mpath[dlen] != '/' || mpath[dlen + 1] == '\0') return 0;
        after = mpath + dlen + 1;
    }
    size_t clen = 0;
    while (after[clen] && after[clen] != '/') clen++;
    if (clen == 0 || clen >= sz) return 0;
    memcpy(comp, after, clen);
    comp[clen] = '\0';
    return 1;
}

static int child_exists_on_fs(const char *dir, const char *comp)
{
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(dir, &rel);
    if (!m || !m->ops->stat) return 0;
    char p[512];
    if (strcmp(rel, "/") == 0)
        snprintf(p, sizeof(p), "/%s", comp);
    else
        snprintf(p, sizeof(p), "%s/%s", rel, comp);
    return m->ops->stat(m->fs_data, p) == 0;
}

static int virt_child_next(const char *dir, int *cursor, char *comp, size_t sz)
{
    int n = vfs_mount_count();
    while (*cursor < n) {
        int idx = (*cursor)++;
        vfs_mount_t *m = vfs_mount_get(idx);
        if (!m || !mount_component(dir, m->path, comp, sz)) continue;
        int dup = 0;
        for (int j = 0; j < idx; j++) {
            vfs_mount_t *p = vfs_mount_get(j);
            char pc[256];
            if (p && mount_component(dir, p->path, pc, sizeof(pc)) && strcmp(pc, comp) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;
        if (child_exists_on_fs(dir, comp)) continue;
        return 1;
    }
    return 0;
}

static void append_virtual_entries(const char *dir, char *buf, size_t buf_size)
{
    size_t pos = strlen(buf);
    int cursor = 0;
    char comp[256];
    while (virt_child_next(dir, &cursor, comp, sizeof(comp))) {
        const char *pre = "[DIR]  ";
        if (pos + strlen(pre) + strlen(comp) + 2 >= buf_size) break;
        for (int j = 0; pre[j]; j++) buf[pos++] = pre[j];
        for (int j = 0; comp[j]; j++) buf[pos++] = comp[j];
        buf[pos++] = '\n';
    }
    if (strcmp(dir, "/") == 0) {
        char sock_paths[UNIX_SOCK_MAX][UNIX_PATH_MAX];
        uint32_t sock_count = unix_sock_list_paths(sock_paths, UNIX_SOCK_MAX);
        for (uint32_t i = 0; i < sock_count; i++) {
            const char *name = sock_paths[i][0] == '/' ? sock_paths[i] + 1 : sock_paths[i];
            const char *pre = "[SOCK] ";
            if (pos + strlen(pre) + strlen(name) + 2 >= buf_size) break;
            for (int j = 0; pre[j]; j++) buf[pos++] = pre[j];
            for (int j = 0; name[j]; j++) buf[pos++] = name[j];
            buf[pos++] = '\n';
        }
    }
    buf[pos] = '\0';
}

static int is_parent_of_mount(const char *path)
{
    int n = vfs_mount_count();
    for (int i = 0; i < n; i++) {
        vfs_mount_t *m = vfs_mount_get(i);
        if (!m) continue;
        size_t plen = strlen(path);
        if (plen == 1 && path[0] == '/') return 1;
        if (strncmp(m->path, path, plen) == 0 && m->path[plen] == '/')
            return 1;
    }
    return 0;
}

static uint32_t path_ino(const char *p)
{
    uint32_t h = 2166136261u;
    while (*p) {
        h ^= (uint8_t)*p++;
        h *= 16777619u;
    }
    return h ? h : 1;
}

static uint32_t mount_devid(vfs_mount_t *m)
{
    int n = vfs_mount_count();
    for (int i = 0; i < n; i++)
        if (vfs_mount_get(i) == m) return (uint32_t)(i + 1);
    return 0;
}

static char *path_dup(const char *p)
{
    char *d = kmalloc(strlen(p) + 1);
    if (d) memcpy(d, p, strlen(p) + 1);
    return d;
}

int vfs_open_entry(const char *path, int write, fd_entry_t *out)
{
    if (!path || !out) return -1;
    char rpath[512];
    resolve_path(path, rpath, sizeof(rpath));

    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m) return -1;
    int r = m->ops->open(m->fs_data, rel, write, out);
    if (r == 0 && out->type == FD_FILE && out->file) {
        if (!out->file->fops) out->file->ino = path_ino(rpath);
        out->file->devid = mount_devid(m);
        out->file->opath = path_dup(rpath);
    }
    return r;
}

int vfs_read_entry(fd_entry_t *e, void *buf, uint32_t size, uint32_t *bytes_read)
{
    if (!e || !e->used) return -1;
    if (e->type == FD_DEV) {
        struct dev_entry *d = e->dev_ops;
        if (!d || !d->read) { if (bytes_read) *bytes_read = 0; return 0; }
        return d->read(buf, size, bytes_read);
    }
    if (e->type == FD_SHM) {
        int64_t n = shm_obj_read(e->shm, buf, size);
        if (n < 0) return -1;
        if (bytes_read) *bytes_read = (uint32_t)n;
        return 0;
    }
    if (FOPS(e)) return e->file->fops->read(e->file, buf, size, bytes_read);
    return fat_read_entry(e, buf, size, bytes_read);
}

int vfs_write_entry(fd_entry_t *e, const void *buf, uint32_t size)
{
    if (!e || !e->used) return -1;
    if (e->type == FD_DEV) {
        struct dev_entry *d = e->dev_ops;
        if (!d || !d->write) return 0;
        return d->write(buf, size);
    }
    if (e->type == FD_SHM) return shm_obj_write(e->shm, buf, size) < 0 ? -1 : 0;
    if (FOPS(e)) return e->file->fops->write(e->file, buf, size);
    return fat_write_entry(e, buf, size);
}

int vfs_close_entry(fd_entry_t *e)
{
    if (!e || !e->used) return -1;
    if (e->type == FD_DEV) { e->used = 0; return 0; }
    if (e->type == FD_SHM) {
        shm_obj_release(e->shm);
        e->shm = NULL;
        e->used = 0;
        return 0;
    }
    if (e->type == FD_PIPE_READ && e->pipe) {
        if (--e->pipe->refcount <= 0) kfree(e->pipe);
        e->used = 0;
        e->pipe = NULL;
        return 0;
    }
    if (FOPS(e)) {
        fd_file_t *f = e->file;
        e->used = 0;
        e->file = NULL;
        if (__atomic_sub_fetch(&f->refcount, 1, __ATOMIC_SEQ_CST) <= 0) {
            f->fops->release(f);
            kfree(f);
        }
        return 0;
    }
    return fat_close_entry(e);
}

int vfs_lseek_entry(fd_entry_t *e, int32_t offset, int whence)
{
    if (!e || !e->used) return -1;
    if (e->type == FD_DEV) return 0;
    if (e->type == FD_SHM) return (int)shm_obj_seek(e->shm, offset, whence);
    if (e->type == FD_PIPE_READ && e->pipe && e->pipe->is_proc) return procfs_seek(e->pipe, offset, whence);
    if (FOPS(e)) return e->file->fops->lseek(e->file, offset, whence);
    return fat_lseek_entry(e, offset, whence);
}

uint32_t vfs_size_entry(fd_entry_t *e)
{
    if (!e || !e->used) return 0;
    if (e->type == FD_DEV) return 0;
    if (e->type == FD_SHM) return (uint32_t)e->shm->size;
    if (FOPS(e)) return e->file->fops->size(e->file);
    return fat_size_entry(e);
}

int64_t vfs_mtime_entry(fd_entry_t *e)
{
    if (!e || !e->used || e->type != FD_FILE) return 0;
    if (FOPS(e)) return e->file->fops->mtime(e->file);
    return fat_mtime_entry(e);
}

int vfs_truncate_entry(fd_entry_t *e, uint32_t size)
{
    if (e && e->used && e->type == FD_SHM) return shm_obj_resize(e->shm, size) < 0 ? -1 : 0;
    if (!e || !e->used || e->type != FD_FILE) return -1;
    if (FOPS(e)) return e->file->fops->truncate(e->file, size);
    return fat_truncate_entry(e, size);
}

int vfs_sync_entry(fd_entry_t *e)
{
    if (!e || !e->used || e->type != FD_FILE) return -1;
    if (FOPS(e)) return e->file->fops->sync(e->file);
    return fat_sync_entry(e);
}

int vfs_opendir_entry(const char *path, fd_entry_t *out)
{
    if (!path || !out) return -1;
    char rpath[512];
    resolve_path(path, rpath, sizeof(rpath));
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (m && m->ops->opendir && m->ops->opendir(m->fs_data, rel, out) == 0) {
        if (out->type == FD_DIR && out->dir) {
            out->dir->vcursor = 0;
            out->dir->ino = path_ino(rpath);
            out->dir->devid = mount_devid(m);
            strncpy(out->dir->vpath, rpath, sizeof(out->dir->vpath) - 1);
            out->dir->vpath[sizeof(out->dir->vpath) - 1] = '\0';
            out->dir->opath = path_dup(rpath);
        }
        return 0;
    }
    if (!is_parent_of_mount(rpath)) return -1;

    fd_dir_t *dir = (fd_dir_t *)kmalloc(sizeof(fd_dir_t));
    if (!dir) return -1;
    memset(dir, 0, sizeof(*dir));
    dir->virt_only = 1;
    dir->first_read = 1;
    dir->refcount = 1;
    dir->ino = path_ino(rpath);
    strncpy(dir->vpath, rpath, sizeof(dir->vpath) - 1);
    dir->opath = path_dup(rpath);
    out->type = FD_DIR;
    out->used = 1;
    out->dir = dir;
    return 0;
}

int vfs_readdir_entry(fd_entry_t *e, char *name_out, int *is_dir_out)
{
    if (!e || !e->used || e->type != FD_DIR || !e->dir) return -1;
    fd_dir_t *d = e->dir;
    if (d->vnext) {
        int r = d->vnext(d, name_out, is_dir_out);
        if (r != 0) return r;
    } else if (!d->virt_only) {
        int r = fat_readdir_entry(e, name_out, is_dir_out);
        if (r != 0) return r;
    }
    char comp[256];
    if (!virt_child_next(d->vpath, &d->vcursor, comp, sizeof(comp))) return 0;
    if (name_out) {
        strncpy(name_out, comp, 255);
        name_out[255] = '\0';
    }
    if (is_dir_out) *is_dir_out = 1;
    return 1;
}
int vfs_closedir_entry(fd_entry_t *e)
{
    if (e && e->used && e->type == FD_DIR && e->dir && e->dir->refcount <= 1 && e->dir->opath) {
        kfree(e->dir->opath);
        e->dir->opath = NULL;
    }
    if (e && e->used && e->type == FD_DIR && e->dir && e->dir->release) {
        fd_dir_t *d = e->dir;
        e->used = 0;
        e->dir = NULL;
        if (--d->refcount <= 0) {
            d->release(d);
            kfree(d);
        }
        return 0;
    }
    return fat_closedir_entry(e);
}

int vfs_chdir(const char *path)
{
    if (!path) return -1;
    char rpath[512];
    resolve_path(path, rpath, sizeof(rpath));

    if (is_parent_of_mount(rpath)) {
        task_t *t = sched_current_task();
        if (t) { strncpy(t->cwd, rpath, sizeof(t->cwd) - 1); t->cwd[sizeof(t->cwd)-1] = '\0'; }
        return 0;
    }

    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->stat) return -1;
    if (m->ops->stat(m->fs_data, rel) != 0) return -1;

    task_t *t = sched_current_task();
    if (t) { strncpy(t->cwd, rpath, sizeof(t->cwd) - 1); t->cwd[sizeof(t->cwd)-1] = '\0'; }
    return 0;
}

void vfs_getcwd(char *buf, size_t size)
{
    if (!buf || size == 0) return;
    const char *cwd = task_cwd();
    strncpy(buf, cwd, size - 1);
    buf[size - 1] = '\0';
}

int vfs_list(char *buf, size_t buf_size)
{
    if (!buf || buf_size == 0) return -1;

    const char *cwd = task_cwd();
    char rpath[512];
    normalize_path(cwd, rpath, sizeof(rpath));

    if (is_parent_of_mount(rpath) && vfs_mount_find(rpath, NULL) == NULL) {
        size_t pos = 0;
        const char *hdr = "Directory: ";
        for (int i = 0; hdr[i] && pos + 1 < buf_size; i++) buf[pos++] = hdr[i];
        for (int i = 0; rpath[i] && pos + 1 < buf_size; i++) buf[pos++] = rpath[i];
        if (pos + 1 < buf_size) buf[pos++] = '\n';

        int n = vfs_mount_count();
        for (int i = 0; i < n && pos + 64 < buf_size; i++) {
            vfs_mount_t *m = vfs_mount_get(i);
            if (!m) continue;
            size_t rlen = strlen(rpath);
            if (strncmp(m->path, rpath, rlen) != 0) continue;
           
            const char *after = m->path + rlen;
            if (rlen > 1) {
                if (after[0] != '/') continue;
                after++;
            }
           
            char component[256];
            const char *slash = strchr(after, '/');
            if (slash) {
                size_t clen = (size_t)(slash - after);
                if (clen == 0 || clen >= sizeof(component)) continue;
                memcpy(component, after, clen);
                component[clen] = '\0';
               
                int dup = 0;
                for (int j = 0; j < i; j++) {
                    vfs_mount_t *prev = vfs_mount_get(j);
                    if (!prev) continue;
                    const char *pa = prev->path + rlen;
                    if (rlen > 1) { if (pa[0] != '/') continue; pa++; }
                    if (strncmp(pa, component, clen) == 0 &&
                        (pa[clen] == '/' || pa[clen] == '\0')) { dup = 1; break; }
                }
                if (dup) continue;
            } else {
                strncpy(component, after, sizeof(component) - 1);
                component[sizeof(component) - 1] = '\0';
            }
            const char *pre = "[DIR]  ";
            for (int j = 0; pre[j] && pos + 1 < buf_size; j++) buf[pos++] = pre[j];
            for (int j = 0; component[j] && pos + 1 < buf_size; j++) buf[pos++] = component[j];
            if (pos + 1 < buf_size) buf[pos++] = '\n';
        }
        if (strcmp(rpath, "/") == 0) {
            char sock_paths[UNIX_SOCK_MAX][UNIX_PATH_MAX];
            uint32_t sock_count = unix_sock_list_paths(sock_paths, UNIX_SOCK_MAX);
            for (uint32_t i = 0; i < sock_count && pos + 64 < buf_size; i++) {
                const char *name = sock_paths[i][0] == '/' ? sock_paths[i] + 1 : sock_paths[i];
                const char *pre = "[SOCK] ";
                for (int j = 0; pre[j] && pos + 1 < buf_size; j++) buf[pos++] = pre[j];
                for (int j = 0; name[j] && pos + 1 < buf_size; j++) buf[pos++] = name[j];
                if (pos + 1 < buf_size) buf[pos++] = '\n';
            }
        }
        buf[pos] = '\0';
        return 0;
    }

    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->readdir) return -1;
    int r = m->ops->readdir(m->fs_data, rel, buf, buf_size);
    if (r >= 0) append_virtual_entries(rpath, buf, buf_size);
    return r;
}

int vfs_create(const char *path)
{
    char rpath[512]; resolve_path(path, rpath, sizeof(rpath));
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->create) return -1;
    return m->ops->create(m->fs_data, rel);
}

#define OVL_MAX 128
#define OVL_PATH 160

typedef struct
{
    char path[OVL_PATH];
    uint32_t uid, gid, mode;
    int used;
} ovl_t;

static ovl_t ovl[OVL_MAX];
static spinlock_t ovl_lock;

static int ovl_key(const char *in, char *out)
{
    size_t n = 0;
    for (;; in++)
    {
        char c = *in == '\\' ? '/' : *in;
        if (!c || c == '/')
        {
            while (n && (out[n - 1] == '.' || out[n - 1] == ' '))
                n--;
            if (c && n && out[n - 1] == '/')
                continue;
        }
        if (n >= OVL_PATH - 1)
            return -1;
        if (!c)
            break;
        out[n++] = (c >= 'A' && c <= 'Z') ? c + 32 : c;
    }
    if (n > 1 && out[n - 1] == '/')
        n--;
    out[n] = '\0';
    return 0;
}

static ovl_t *ovl_find(const char *key)
{
    for (int i = 0; i < OVL_MAX; i++)
        if (ovl[i].used && !strcmp(ovl[i].path, key))
            return &ovl[i];
    return NULL;
}

static void ovl_default(const char *p, vfs_attr_t *a)
{
    uint32_t mode = 0755;
    if (!strncmp(p, "/dev/", 5))
    {
        if (!strcmp(p, "/dev/shm"))
            mode = 01777;
        else if (!strncmp(p, "/dev/input/", 11) || !strncmp(p, "/dev/hd", 7) || !strncmp(p, "/dev/sr", 7))
            mode = 0600;
        else if (strcmp(p, "/dev/input") && strcmp(p, "/dev/pts"))
            mode = 0666;
    }
    a->uid = a->gid = 0;
    a->mode = 0100000 | mode;
    a->nlink = 1;
}

static void ovl_get(const char *key, vfs_attr_t *a)
{
    char p[OVL_PATH];
    strcpy(p, key);
    ovl_default(key, a);
    spinlock_acquire(&ovl_lock);
    for (int up = 0;; up++)
    {
        ovl_t *e = ovl_find(p);
        if (e)
        {
            a->uid = e->uid;
            a->gid = e->gid;
            a->mode = 0100000 | (up ? e->mode & 0777 : e->mode);
            if (up && (e->mode & 01000))
            {
                cred_t *c = perm_cred();
                a->uid = c ? c->uid : 0;
            }
            break;
        }
        char *s = p, *last = p;
        for (; *s; s++)
            if (*s == '/')
                last = s;
        if (last == p)
            break;
        *last = '\0';
    }
    spinlock_release(&ovl_lock);
}

static int ovl_set(const char *path, uint32_t uid, uint32_t gid, uint32_t mode)
{
    char key[OVL_PATH];
    vfs_attr_t a;
    memset(&a, 0, sizeof(a));
    if (ovl_key(path, key))
        return -36;
    ovl_get(key, &a);
    spinlock_acquire(&ovl_lock);
    ovl_t *e = ovl_find(key);
    for (int i = 0; !e && i < OVL_MAX; i++)
        if (!ovl[i].used)
            e = &ovl[i];
    if (e)
    {
        strcpy(e->path, key);
        e->uid = uid == (uint32_t)-1 ? a.uid : uid;
        e->gid = gid == (uint32_t)-1 ? a.gid : gid;
        e->mode = mode == (uint32_t)-1 ? a.mode & 07777 : mode & 07777;
        e->used = 1;
    }
    spinlock_release(&ovl_lock);
    return e ? 0 : -28;
}

static void ovl_move(const char *from, const char *to)
{
    char a[OVL_PATH], b[OVL_PATH] = "";
    if (ovl_key(from, a) || (to && ovl_key(to, b)))
        return;
    spinlock_acquire(&ovl_lock);
    ovl_t *src = ovl_find(a), *dst = to ? ovl_find(b) : NULL;
    if (src)
    {
        if (dst && dst != src)
            dst->used = 0;
        if (to)
            strcpy(src->path, b);
        else
            src->used = 0;
    }
    spinlock_release(&ovl_lock);
}

int vfs_delete(const char *path)
{
    char rpath[512]; resolve_path(path, rpath, sizeof(rpath));
    if (unix_sock_unlink_path(rpath) == 0)
        return 0;
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->unlink) return -1;
    int r = m->ops->unlink(m->fs_data, rel);
    if (!r && !m->ops->getattr)
        ovl_move(rpath, NULL);
    return r;
}

int vfs_rename(const char *old_path, const char *new_path)
{
    char old_rpath[512];
    char new_rpath[512];
    resolve_path(old_path, old_rpath, sizeof(old_rpath));
    resolve_path(new_path, new_rpath, sizeof(new_rpath));
    if (unix_sock_path_exists(old_rpath) || unix_sock_path_exists(new_rpath))
        return -95;
    const char *old_rel = NULL;
    const char *new_rel = NULL;
    vfs_mount_t *old_m = vfs_mount_find(old_rpath, &old_rel);
    vfs_mount_t *new_m = vfs_mount_find(new_rpath, &new_rel);
    if (!old_m || !new_m)
        return -1;
    if (old_m != new_m)
        return -18;
    if (!old_m->ops->rename)
        return -95;
    int r = old_m->ops->rename(old_m->fs_data, old_rel, new_rel);
    if (!r && !old_m->ops->getattr)
        ovl_move(old_rpath, new_rpath);
    return r;
}

int vfs_utime(const char *path, uint64_t mtime)
{
    char rpath[512]; resolve_path(path, rpath, sizeof(rpath));
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->utime) return 0;
    return m->ops->utime(m->fs_data, rel, mtime);
}

int vfs_mkdir(const char *path)
{
    char rpath[512]; resolve_path(path, rpath, sizeof(rpath));
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->mkdir) return -1;
    return m->ops->mkdir(m->fs_data, rel);
}

int vfs_rmdir(const char *path)
{
    char rpath[512]; resolve_path(path, rpath, sizeof(rpath));
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->rmdir) return -1;
    int r = m->ops->rmdir(m->fs_data, rel);
    if (!r && !m->ops->getattr)
        ovl_move(rpath, NULL);
    return r;
}

int vfs_stat(const char *path)
{
    if (!path) return -1;
    char rpath[512]; resolve_path(path, rpath, sizeof(rpath));
    if (is_parent_of_mount(rpath)) return 0;
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->stat) return -1;
    return m->ops->stat(m->fs_data, rel);
}

int vfs_readlink(const char *path, char *buf, size_t size)
{
    if (!path || !buf) return -1;
    char rpath[512];
    resolve_path(path, rpath, sizeof(rpath));
    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->readlink) return -1;
    return m->ops->readlink(m->fs_data, rel, buf, size);
}

void vfs_resolve_abs(const char *path, char *out, size_t size)
{
    resolve_path(path, out, size);
}

int vfs_statfs(const char *path, vfs_statfs_t *out)
{
    if (!path || !out) return -1;

    char rpath[512];
    resolve_path(path, rpath, sizeof(rpath));

    const char *rel = NULL;
    vfs_mount_t *m = vfs_mount_find(rpath, &rel);
    if (!m || !m->ops->statfs) return -1;
    return m->ops->statfs(m->fs_data, rel, out);
}

#define VFS_KFDS 8

static fd_entry_t kfds[VFS_KFDS];

int vfs_open(const char *path, int write)
{
    for (int i = 0; i < VFS_KFDS; i++) {
        if (__atomic_exchange_n(&kfds[i].used, 1, __ATOMIC_ACQUIRE)) continue;
        fd_entry_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (vfs_open_entry(path, write, &tmp) < 0) {
            kfds[i].used = 0;
            return -1;
        }
        kfds[i] = tmp;
        return i;
    }
    return -1;
}

int vfs_read(int fd, void *buf, uint32_t size, uint32_t *br)
{
    return (fd >= 0 && fd < VFS_KFDS) ? vfs_read_entry(&kfds[fd], buf, size, br) : -1;
}

int vfs_close(int fd)
{
    return (fd >= 0 && fd < VFS_KFDS) ? vfs_close_entry(&kfds[fd]) : -1;
}

uint32_t vfs_size(int fd)
{
    return (fd >= 0 && fd < VFS_KFDS) ? vfs_size_entry(&kfds[fd]) : 0;
}

static vfs_mount_t *route(const char *path, char *rpath, size_t size, const char **rel)
{
    resolve_path(path, rpath, size);
    return vfs_mount_find(rpath, rel);
}

int vfs_getattr(const char *path, int follow, vfs_attr_t *out)
{
    char rpath[512];
    const char *rel = NULL;
    vfs_mount_t *m = route(path, rpath, sizeof(rpath), &rel);
    if (!m || !m->ops->getattr) return -95;
    int r = m->ops->getattr(m->fs_data, rel, follow, out);
    if (!r) out->ino = out->ino ? out->ino : path_ino(rpath);
    return r ? -2 : (int)mount_devid(m);
}

int vfs_symlink(const char *target, const char *path)
{
    char rpath[512];
    const char *rel = NULL;
    vfs_mount_t *m = route(path, rpath, sizeof(rpath), &rel);
    if (!m) return -2;
    return m->ops->symlink ? m->ops->symlink(m->fs_data, target, rel) : -1;
}

int vfs_link(const char *path, const char *new_path)
{
    char a[512], b[512];
    const char *ra = NULL, *rb = NULL;
    vfs_mount_t *ma = route(path, a, sizeof(a), &ra);
    vfs_mount_t *mb = route(new_path, b, sizeof(b), &rb);
    if (!ma || !mb) return -2;
    if (ma != mb) return -18;
    return ma->ops->link ? ma->ops->link(ma->fs_data, ra, rb) : -1;
}

int vfs_permattr(const char *path, int follow, vfs_attr_t *out)
{
    char rpath[512], key[OVL_PATH];
    const char *rel = NULL;
    vfs_mount_t *m = route(path, rpath, sizeof(rpath), &rel);
    if (!m)
        return -95;
    if (m->ops->getattr)
        return vfs_getattr(path, follow, out);
    memset(out, 0, sizeof(*out));
    if (ovl_key(rpath, key))
        ovl_default("/", out);
    else
        ovl_get(key, out);
    return 0;
}

int vfs_chmod(const char *path, uint32_t mode)
{
    char rpath[512];
    const char *rel = NULL;
    vfs_mount_t *m = route(path, rpath, sizeof(rpath), &rel);
    if (m && !m->ops->getattr) return vfs_stat(path) ? -2 : ovl_set(rpath, (uint32_t)-1, (uint32_t)-1, mode);
    if (!m || !m->ops->chmod) return vfs_stat(path) ? -2 : 0;
    return m->ops->chmod(m->fs_data, rel, mode) ? -2 : 0;
}

int vfs_chown(const char *path, uint32_t uid, uint32_t gid)
{
    char rpath[512];
    const char *rel = NULL;
    vfs_mount_t *m = route(path, rpath, sizeof(rpath), &rel);
    if (m && !m->ops->getattr) return vfs_stat(path) ? -2 : ovl_set(rpath, uid, gid, (uint32_t)-1);
    if (!m || !m->ops->chown) return vfs_stat(path) ? -2 : 0;
    return m->ops->chown(m->fs_data, rel, uid, gid) ? -2 : 0;
}
