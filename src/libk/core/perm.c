#include "perm.h"
#include "mem.h"
#include "../string.h"
#include "../../drv/disk/vfs.h"

#define PATH_SZ 512
#define S_FMT 0170000
#define S_DIR 0040000
#define S_REG 0100000
#define S_LNK 0120000
#define KEEP ((uint32_t)-1)

static int exec_has_uid, exec_has_gid;
static uint32_t exec_uid, exec_gid;

cred_t *perm_cred(void)
{
    task_t *t = sched_current_task();
    if (!t || t->is_kernel_task)
        return NULL;
    return &task_vm_owner(t)->cred;
}

int perm_is_root(void)
{
    cred_t *c = perm_cred();
    return !c || c->euid == 0;
}

static int cred_in_group(const cred_t *c, uint32_t gid)
{
    if (c->egid == gid)
        return 1;
    for (uint32_t i = 0; i < c->ngroups; i++)
        if (c->groups[i] == gid)
            return 1;
    return 0;
}

int perm_in_group(uint32_t gid)
{
    cred_t *c = perm_cred();
    return !c || cred_in_group(c, gid);
}

static int enforced(void)
{
    vfs_attr_t a;
    return vfs_permattr("/", 1, &a) >= 0;
}

static int may(const cred_t *c, const vfs_attr_t *a, int mask)
{
    int bits = a->mode;
    if (c->euid == a->uid)
        bits >>= 6;
    else if (cred_in_group(c, a->gid))
        bits >>= 3;
    return (bits & mask) == mask;
}

static int walk(const cred_t *c, const char *path, char *real, int follow)
{
    char *buf = kmalloc(PATH_SZ * 4);
    if (!buf)
        return -12;
    char *todo = buf, *next = buf + PATH_SZ, *target = buf + PATH_SZ * 2, *joined = buf + PATH_SZ * 3;
    int depth = 0, rc = 0;
    vfs_resolve_abs(path, todo, PATH_SZ);
restart:
    if (c->euid && strchr(todo, '\\'))
    {
        kfree(buf);
        return -22;
    }
    strcpy(real, "/");
    size_t pos = 1;
    while (todo[pos])
    {
        size_t end = pos;
        while (todo[end] && todo[end] != '/')
            end++;
        vfs_attr_t a;
        if (vfs_permattr(real, 1, &a) >= 0 && c->euid && !may(c, &a, PERM_X))
        {
            rc = -13;
            break;
        }
        size_t len = strlen(real);
        if (len + (end - pos) + 2 > PATH_SZ)
        {
            rc = -36;
            break;
        }
        memcpy(next, real, len);
        if (len > 1)
            next[len++] = '/';
        memcpy(next + len, todo + pos, end - pos);
        next[len + (end - pos)] = '\0';
        int last = !todo[end];
        if ((!last || follow) && vfs_permattr(next, 0, &a) >= 0 && (a.mode & S_FMT) == S_LNK)
        {
            int n = vfs_readlink(next, target, PATH_SZ - 1);
            if (n <= 0 || ++depth > 40)
            {
                rc = -40;
                break;
            }
            target[n] = '\0';
            size_t tl = target[0] == '/' ? 0 : strlen(real);
            size_t rl = strlen(todo + end);
            if (tl + 1 + (size_t)n + rl + 1 > PATH_SZ)
            {
                rc = -36;
                break;
            }
            if (tl)
            {
                memcpy(joined, real, tl);
                joined[tl++] = '/';
            }
            memcpy(joined + tl, target, (size_t)n);
            memcpy(joined + tl + n, todo + end, rl + 1);
            vfs_resolve_abs(joined, todo, PATH_SZ);
            goto restart;
        }
        strcpy(real, next);
        pos = last ? end : end + 1;
    }
    kfree(buf);
    return rc;
}

static int is_disk(const char *p)
{
    return !strncmp(p, "/dev/hd", 7) || !strncmp(p, "/dev/sr", 7);
}

static int check(const cred_t *c, const char *path, int mask, int follow)
{
    char real[PATH_SZ];
    if (!c || !enforced())
        return 0;
    int rc = walk(c, path, real, follow);
    if (rc || c->euid == 0 || !mask)
        return rc;
    if (is_disk(real))
        return -13;
    vfs_attr_t a;
    if (vfs_permattr(real, follow, &a) < 0)
        return 0;
    return may(c, &a, mask) ? 0 : -13;
}

int perm_access(const char *path, int mask, int follow)
{
    return check(perm_cred(), path, mask, follow);
}

int perm_real_access(const char *path, int mask)
{
    cred_t *cur = perm_cred();
    if (vfs_stat(path) < 0)
        return -2;
    if (!cur)
        return 0;
    cred_t c = *cur;
    c.euid = c.uid;
    c.egid = c.gid;
    int rc = check(&c, path, mask, 1);
    vfs_attr_t a;
    if (!rc && c.uid == 0 && (mask & PERM_X) && vfs_permattr(path, 1, &a) >= 0 &&
        (a.mode & S_FMT) == S_REG && !(a.mode & 0111))
        return -13;
    return rc;
}

static void parent_of(char *p)
{
    char *s = p, *last = p;
    for (; *s; s++)
        if (*s == '/')
            last = s;
    if (last == p)
        last++;
    *last = '\0';
}

int perm_create(const char *path, int follow)
{
    cred_t *c = perm_cred();
    char real[PATH_SZ];
    if (!c || c->euid == 0 || !enforced())
        return 0;
    int rc = walk(c, path, real, follow);
    if (rc)
        return rc;
    parent_of(real);
    vfs_attr_t a;
    if (vfs_permattr(real, 1, &a) < 0)
        return 0;
    return may(c, &a, PERM_W | PERM_X) ? 0 : -13;
}

int perm_remove(const char *path)
{
    cred_t *c = perm_cred();
    char real[PATH_SZ];
    if (!c || c->euid == 0 || !enforced())
        return 0;
    int rc = perm_create(path, 0);
    if (rc)
        return rc;
    if ((rc = walk(c, path, real, 0)))
        return rc;
    vfs_attr_t file, dir;
    if (vfs_permattr(real, 0, &file) < 0)
        return 0;
    parent_of(real);
    if (vfs_permattr(real, 1, &dir) >= 0 && (dir.mode & 01000) && c->euid != file.uid && c->euid != dir.uid)
        return -1;
    return 0;
}

int perm_owner(const char *path, int follow)
{
    cred_t *c = perm_cred();
    int rc = perm_access(path, 0, follow);
    if (rc || !c || c->euid == 0)
        return rc;
    vfs_attr_t a;
    if (vfs_permattr(path, follow, &a) < 0)
        return 0;
    return a.uid == c->euid ? 0 : -1;
}

int perm_open(const char *path, int flags)
{
    int acc = flags & 3;
    int mask = acc == 0 ? PERM_R : acc == 1 ? PERM_W : PERM_R | PERM_W;
    if (flags & 0x200)
        mask |= PERM_W;
    if (flags & 0200000)
        mask = PERM_R;
    else if ((flags & 0x40) && vfs_stat(path) < 0)
        return perm_create(path, 1);
    return perm_access(path, mask, 1);
}

int perm_chmod(const char *path, uint32_t *mode)
{
    int rc = perm_owner(path, 1);
    vfs_attr_t a;
    if (!rc && !perm_is_root() && vfs_permattr(path, 1, &a) >= 0 && !perm_in_group(a.gid))
        *mode &= ~02000u;
    return rc;
}

int perm_chown(const char *path, uint32_t uid, uint32_t gid)
{
    cred_t *c = perm_cred();
    int rc = perm_owner(path, 1);
    if (rc || !c || c->euid == 0 || !enforced())
        return rc;
    if (uid != KEEP && uid != c->euid)
        return -1;
    if (gid != KEEP && !cred_in_group(c, gid))
        return -1;
    return 0;
}

void perm_chown_done(const char *path)
{
    vfs_attr_t a;
    if (vfs_permattr(path, 1, &a) >= 0 && (a.mode & S_FMT) == S_REG && (a.mode & 06000))
        vfs_chmod(path, a.mode & 01777);
}

void perm_exec_prepare(const char *path)
{
    vfs_attr_t a;
    exec_has_uid = exec_has_gid = 0;
    if (vfs_permattr(path, 1, &a) < 0)
        return;
    if (a.mode & 04000)
    {
        exec_has_uid = 1;
        exec_uid = a.uid;
    }
    if (a.mode & 02000)
    {
        exec_has_gid = 1;
        exec_gid = a.gid;
    }
}

void perm_exec_commit(cred_t *c)
{
    if (exec_has_uid)
        c->euid = exec_uid;
    if (exec_has_gid)
        c->egid = exec_gid;
    c->suid = c->euid;
    c->sgid = c->egid;
    exec_has_uid = exec_has_gid = 0;
}

static int set_ids(uint32_t *r, uint32_t *e, uint32_t *s, uint32_t nr, uint32_t ne, uint32_t ns, int priv)
{
    uint32_t n[3] = {nr, ne, ns};
    for (int i = 0; i < 3; i++)
        if (n[i] != KEEP && !priv && n[i] != *r && n[i] != *e && n[i] != *s)
            return -1;
    if (nr != KEEP)
        *r = nr;
    if (ne != KEEP)
        *e = ne;
    if (ns != KEEP)
        *s = ns;
    return 0;
}

int perm_setresuid(uint32_t r, uint32_t e, uint32_t s)
{
    cred_t *c = perm_cred();
    if (!c)
        return -1;
    return set_ids(&c->uid, &c->euid, &c->suid, r, e, s, c->euid == 0 || !enforced());
}

int perm_setresgid(uint32_t r, uint32_t e, uint32_t s)
{
    cred_t *c = perm_cred();
    if (!c)
        return -1;
    return set_ids(&c->gid, &c->egid, &c->sgid, r, e, s, c->euid == 0 || !enforced());
}

int perm_setgroups(size_t n, const uint32_t *list)
{
    cred_t *c = perm_cred();
    if (!c || (c->euid && enforced()))
        return -1;
    if (n > CRED_GROUPS || (n && !list))
        return -22;
    if (n)
        memcpy(c->groups, list, n * sizeof(*list));
    c->ngroups = (uint32_t)n;
    return 0;
}

int perm_getgroups(size_t n, uint32_t *list)
{
    cred_t *c = perm_cred();
    if (!c)
        return 0;
    if (!n)
        return (int)c->ngroups;
    if (n < c->ngroups || !list)
        return -22;
    memcpy(list, c->groups, c->ngroups * sizeof(*list));
    return (int)c->ngroups;
}

int perm_can_power(void)
{
    vfs_attr_t a;
    cred_t *c = perm_cred();
    if (!c || c->euid == 0)
        return 1;
    return vfs_permattr("/dev/input/event0", 1, &a) >= 0 && a.uid == c->uid;
}

int perm_signal(uint64_t pid)
{
    cred_t *c = perm_cred();
    cred_t t;
    if (!c || c->euid == 0 || sched_get_cred(pid, &t) < 0)
        return 0;
    return c->uid == t.uid || c->uid == t.suid || c->euid == t.uid || c->euid == t.suid ? 0 : -1;
}

uint32_t perm_euid(void)
{
    cred_t *c = perm_cred();
    return c ? c->euid : 0;
}

int perm_ipc(uint32_t owner)
{
    cred_t *c = perm_cred();
    return !c || !c->euid || !owner || c->euid == owner;
}
