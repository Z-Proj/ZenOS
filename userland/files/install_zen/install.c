#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <zauth.h>
#include "include/zblk.h"
#include "inst.h"

#ifndef SRC_ROOT
#define SRC_ROOT "/"
#endif

#define MIN_SECTORS (512ULL * 2048)
#define BIOS_LBA 2048ULL
#define ESP_SECTORS 262144ULL
#define ESP_LBA_GPT 4096ULL
#define ESP_LBA_MBR 2048ULL
#define MAX_LBA28 0x0FFFFFFFULL

typedef struct
{
    int n;
    int ok;
    zblk_info_t info;
} disk_t;

static uint32_t crc_tab[256];
static uint8_t root_type = 0x0C;
static int cd_fd = -1;
static uint8_t io_buf[65536];
static unsigned long n_files;
static unsigned long n_errs;
static uint64_t n_bytes;

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++)
    {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
        crc_tab[i] = c;
    }
}

static uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t c = 0xFFFFFFFFu;
    while (len--)
        c = crc_tab[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = v;
    p[1] = v >> 8;
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = v >> (8 * i);
}

static void put64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++)
        p[i] = v >> (8 * i);
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int blk_rw_ss(int fd, uint64_t lba, uint32_t n, void *buf, int wr, uint32_t ss)
{
    uint8_t *b = buf;
    while (n)
    {
        uint32_t c = n > 64 ? 64 : n;
        zblk_rw_t r = {.lba = lba, .count = c, .write = wr, .buf = b};
        if (ioctl(fd, ZBLK_RW, &r) != 0)
            return -1;
        lba += c;
        n -= c;
        b += (size_t)c * ss;
    }
    return 0;
}

int blk_rw(int fd, uint64_t lba, uint32_t n, void *buf, int wr)
{
    return blk_rw_ss(fd, lba, n, buf, wr, 512);
}

static int wr_bytes(int fd, uint64_t off, const void *data, size_t len)
{
    const uint8_t *p = data;
    uint8_t sec[512];
    while (len)
    {
        uint64_t lba = off / 512;
        size_t o = off % 512;
        size_t c = 512 - o;
        if (c > len)
            c = len;
        if (c < 512 && blk_rw(fd, lba, 1, sec, 0))
            return -1;
        memcpy(sec + o, p, c);
        if (blk_rw(fd, lba, 1, sec, 1))
            return -1;
        off += c;
        p += c;
        len -= c;
    }
    return 0;
}

static int wipe(int fd, uint64_t lba, uint64_t n)
{
    uint8_t z[64 * 512];
    memset(z, 0, sizeof(z));
    while (n)
    {
        uint32_t c = n > 64 ? 64 : (uint32_t)n;
        if (blk_rw(fd, lba, c, z, 1))
            return -1;
        lba += c;
        n -= c;
    }
    return 0;
}

static void rnd_bytes(uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++)
        p[i] = (uint8_t)(rand() >> 7);
}

static int ask(const char *prompt, char *buf, size_t n)
{
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, n, stdin))
        return -1;
    size_t l = strlen(buf);
    while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r'))
        buf[--l] = 0;
    return 0;
}

static uint32_t le32(const uint8_t *p)
{
    return get32(p);
}

static int cd_rd(uint32_t lba, uint8_t *b)
{
    return blk_rw_ss(cd_fd, lba, 1, b, 0, 2048);
}

typedef struct
{
    uint32_t lba;
    uint32_t size;
    int dir;
} ent_t;

static int rr_name(const uint8_t *rec, int idl, const uint8_t **nm, int *nl)
{
    const uint8_t *su = rec + 33 + idl + ((idl & 1) == 0 ? 1 : 0);
    const uint8_t *end = rec + rec[0];
    while (su + 4 <= end)
    {
        if (su[2] == 0)
            break;
        if (su[0] == 'N' && su[1] == 'M' && su[2] >= 5)
        {
            *nm = su + 5;
            *nl = su[2] - 5;
            return 1;
        }
        su += su[2];
    }
    return 0;
}

static int name_match(const uint8_t *rec, const char *want)
{
    int idl = rec[32];
    const uint8_t *nm;
    int nl;
    size_t wl = strlen(want);
    if (rr_name(rec, idl, &nm, &nl) && (size_t)nl == wl && memcmp(nm, want, wl) == 0)
        return 1;
    const uint8_t *id = rec + 33;
    int l = 0;
    while (l < idl && id[l] != ';')
        l++;
    if (l > 0 && id[l - 1] == '.')
        l--;
    if ((size_t)l != wl)
        return 0;
    for (int i = 0; i < l; i++)
    {
        char a = id[i], b = want[i];
        if (a >= 'a' && a <= 'z')
            a -= 32;
        if (b >= 'a' && b <= 'z')
            b -= 32;
        if (a != b)
            return 0;
    }
    return 1;
}

static int iso_lookup(const char *path, ent_t *out)
{
    uint8_t sec[2048];
    if (cd_rd(16, sec) || sec[0] != 1 || memcmp(sec + 1, "CD001", 5))
        return -1;
    ent_t cur = {le32(sec + 156 + 2), le32(sec + 156 + 10), 1};
    char tmp[256];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = 0;
    char *save = tmp;
    while (*save)
    {
        char *comp = save;
        while (*save && *save != '/')
            save++;
        if (*save)
            *save++ = 0;
        if (!*comp)
            continue;
        if (!cur.dir)
            return -1;
        int found = 0;
        uint32_t nsec = (cur.size + 2047) / 2048;
        for (uint32_t s = 0; s < nsec && !found; s++)
        {
            if (cd_rd(cur.lba + s, sec))
                return -1;
            uint32_t pos = 0;
            while (pos < 2048 && sec[pos])
            {
                uint8_t *rec = sec + pos;
                if (!(rec[32] == 1 && (rec[33] == 0 || rec[33] == 1)) && name_match(rec, comp))
                {
                    cur.lba = le32(rec + 2);
                    cur.size = le32(rec + 10);
                    cur.dir = (rec[25] & 2) != 0;
                    found = 1;
                    break;
                }
                pos += rec[0];
            }
        }
        if (!found)
            return -1;
    }
    *out = cur;
    return 0;
}

static int find_cd(void)
{
    for (int n = 0; n < 4; n++)
    {
        char p[32];
        snprintf(p, sizeof(p), "/dev/sr%d", n);
        int fd = open(p, O_RDWR);
        if (fd < 0)
            continue;
        cd_fd = fd;
        ent_t e;
        if (iso_lookup("boot/kernel.bin", &e) == 0 && !e.dir)
            return n;
        close(fd);
        cd_fd = -1;
    }
    return -1;
}

static int cd_to_target(const char *iso_path, const char *dst)
{
    ent_t e;
    uint8_t sec[2048];
    if (iso_lookup(iso_path, &e) || e.dir)
        return -1;
    if (tfs_begin(dst))
        return -1;
    uint32_t left = e.size;
    for (uint32_t s = 0; left; s++)
    {
        if (cd_rd(e.lba + s, sec))
        {
            tfs_end();
            return -1;
        }
        uint32_t c = left > 2048 ? 2048 : left;
        if (tfs_write(sec, c))
        {
            tfs_end();
            return -1;
        }
        left -= c;
    }
    return tfs_end();
}

static uint8_t *cd_load(const char *iso_path, size_t *len)
{
    ent_t e;
    if (iso_lookup(iso_path, &e) || e.dir || e.size < 1024 || e.size > (1u << 20))
        return NULL;
    uint32_t nsec = (e.size + 2047) / 2048;
    uint8_t *buf = malloc((size_t)nsec * 2048);
    if (!buf)
        return NULL;
    for (uint32_t s = 0; s < nsec; s++)
    {
        if (cd_rd(e.lba + s, buf + (size_t)s * 2048))
        {
            free(buf);
            return NULL;
        }
    }
    *len = e.size;
    return buf;
}

static void mbr_entry(uint8_t *e, uint8_t flag, uint8_t type, uint64_t start, uint64_t n)
{
    e[0] = flag;
    e[1] = 0xFE;
    e[2] = 0xFF;
    e[3] = 0xFF;
    e[4] = type;
    e[5] = 0xFE;
    e[6] = 0xFF;
    e[7] = 0xFF;
    put32(e + 8, (uint32_t)start);
    put32(e + 12, (uint32_t)n);
}

static void mbr_build(uint8_t *s, int gpt, uint64_t total, uint64_t esp, uint64_t data)
{
    memset(s, 0, 512);
    rnd_bytes(s + 440, 4);
    if (gpt)
    {
        uint8_t *e = s + 446;
        e[2] = 2;
        e[4] = 0xEE;
        e[5] = 0xFF;
        e[6] = 0xFF;
        e[7] = 0xFF;
        put32(e + 8, 1);
        put32(e + 12, (uint32_t)(total - 1));
    }
    else
    {
        mbr_entry(s + 446, 0, root_type, data, total - data);
        mbr_entry(s + 462, 0x80, 0xEF, esp, ESP_SECTORS);
    }
    s[510] = 0x55;
    s[511] = 0xAA;
}

static void guid_rand(uint8_t *g)
{
    rnd_bytes(g, 16);
    g[7] = (g[7] & 0x0F) | 0x40;
    g[8] = (g[8] & 0x3F) | 0x80;
}

static void gpt_entry(uint8_t *e, const uint8_t *type, uint64_t first, uint64_t last, const char *name)
{
    memcpy(e, type, 16);
    guid_rand(e + 16);
    put64(e + 32, first);
    put64(e + 40, last);
    for (int i = 0; name[i] && i < 36; i++)
        put16(e + 56 + i * 2, (uint8_t)name[i]);
}

static void gpt_header(uint8_t *h, uint64_t cur, uint64_t alt, uint64_t elba, uint64_t total, const uint8_t *guid, uint32_t ecrc)
{
    memset(h, 0, 512);
    memcpy(h, "EFI PART", 8);
    put32(h + 8, 0x00010000);
    put32(h + 12, 92);
    put64(h + 24, cur);
    put64(h + 32, alt);
    put64(h + 40, 34);
    put64(h + 48, total - 34);
    memcpy(h + 56, guid, 16);
    put64(h + 72, elba);
    put32(h + 80, 128);
    put32(h + 84, 128);
    put32(h + 88, ecrc);
    put32(h + 16, crc32(h, 92));
}

static int write_gpt(int fd, uint64_t total, uint64_t *ds, uint64_t *dc)
{
    static const uint8_t t_bios[16] = {0x48, 0x61, 0x68, 0x21, 0x49, 0x64, 0x6F, 0x6E, 0x74, 0x4E, 0x65, 0x65, 0x64, 0x45, 0x46, 0x49};
    static const uint8_t t_esp[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};
    static const uint8_t t_data[16] = {0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7};
    uint8_t *ent = calloc(1, 16384);
    if (!ent)
        return -1;
    uint64_t last = total - 35;
    *ds = ESP_LBA_GPT + ESP_SECTORS;
    *dc = last - *ds + 1;
    gpt_entry(ent, t_bios, BIOS_LBA, ESP_LBA_GPT - 1, "BIOS boot");
    gpt_entry(ent + 128, t_esp, ESP_LBA_GPT, ESP_LBA_GPT + ESP_SECTORS - 1, "EFI System");
    gpt_entry(ent + 256, t_data, *ds, last, "ZenOS");
    uint32_t ecrc = crc32(ent, 16384);
    uint8_t guid[16];
    guid_rand(guid);
    uint8_t h[512];
    int r = 0;
    gpt_header(h, 1, total - 1, 2, total, guid, ecrc);
    r |= blk_rw(fd, 1, 1, h, 1);
    r |= blk_rw(fd, 2, 32, ent, 1);
    r |= blk_rw(fd, total - 33, 32, ent, 1);
    gpt_header(h, total - 1, 1, total - 33, total, guid, ecrc);
    r |= blk_rw(fd, total - 1, 1, h, 1);
    free(ent);
    return r;
}

static int limine_install(int fd, int gpt, const uint8_t *img, size_t isz)
{
    size_t s2 = isz - 512;
    size_t sects = (s2 + 511) / 512;
    if (sects > 254)
        return -1;
    uint16_t sa = (sects / 2) * 512 + (sects % 2 ? 512 : 0);
    uint16_t sb = (sects / 2) * 512;
    uint64_t la = gpt ? BIOS_LBA * 512 : 512;
    uint64_t lb = la + sa;
    uint8_t s0[512], ts[6], om[70];
    if (blk_rw(fd, 0, 1, s0, 0))
        return -1;
    memcpy(ts, s0 + 218, 6);
    memcpy(om, s0 + 440, 70);
    memcpy(s0, img, 512);
    put16(s0 + 0x1a4, sa);
    put16(s0 + 0x1a6, sb);
    put64(s0 + 0x1a8, la);
    put64(s0 + 0x1b0, lb);
    memcpy(s0 + 218, ts, 6);
    memcpy(s0 + 440, om, 70);
    if (wr_bytes(fd, la, img + 512, sa))
        return -1;
    if (wr_bytes(fd, lb, img + 512 + sa, s2 - sa))
        return -1;
    return blk_rw(fd, 0, 1, s0, 1);
}

static void join(char *out, size_t sz, const char *a, const char *b)
{
    size_t l = strlen(a);
    snprintf(out, sz, "%s%s%s", a, (l && a[l - 1] == '/') ? "" : "/", b);
}

static int copy_file(const char *src, const char *dst)
{
    int f = open(src, O_RDONLY);
    if (f < 0)
        return -1;
    if (tfs_begin(dst))
    {
        close(f);
        return -1;
    }
    int rc = 0;
    for (;;)
    {
        ssize_t n = read(f, io_buf, sizeof(io_buf));
        if (n < 0)
        {
            rc = -1;
            break;
        }
        if (n == 0)
            break;
        if (tfs_write(io_buf, (uint32_t)n))
        {
            rc = -1;
            break;
        }
        n_bytes += n;
    }
    close(f);
    if (tfs_end())
        rc = -1;
    return rc;
}

static void copy_dir(const char *src, const char *dst, int depth)
{
    DIR *d = opendir(src);
    if (!d)
    {
        printf("\nFAILED opendir %s: %s\n", src, strerror(errno));
        n_errs++;
        return;
    }
    struct dirent *e;
    while ((e = readdir(d)))
    {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (depth == 0 && (!strcmp(e->d_name, "dev") || !strcmp(e->d_name, "mnt") || !strcmp(e->d_name, "home")))
            continue;
        char s[512], t[512];
        join(s, sizeof(s), src, e->d_name);
        join(t, sizeof(t), dst, e->d_name);
        struct stat st;
        if (stat(s, &st))
        {
            printf("\nFAILED stat %s: %s\n", s, strerror(errno));
            n_errs++;
            continue;
        }
        if (S_ISDIR(st.st_mode))
        {
            if (depth >= 12 || tfs_mkdir(t))
            {
                printf("\nFAILED mkdir %s\n", t);
                n_errs++;
                continue;
            }
            copy_dir(s, t, depth + 1);
        }
        else if (S_ISREG(st.st_mode))
        {
            printf("\r  %-60.60s", t);
            fflush(stdout);
            if (copy_file(s, t))
            {
                printf("\nFAILED copy %s\n", s);
                n_errs++;
            }
            else
                n_files++;
        }
    }
    closedir(d);
}

static int put_file(const char *path, const char *text, unsigned mode)
{
    if (tfs_begin(path) || tfs_write(text, (uint32_t)strlen(text)) || tfs_end())
        return -1;
    return tfs_perm(path, mode, 0, 0);
}

static int write_accounts(const char *name, const char *hash)
{
    char buf[512], home[64];
    snprintf(home, sizeof(home), "/home/%s", name);
    if (tfs_mkdir("/etc") || tfs_mkdir("/root") || tfs_mkdir("/tmp") || tfs_mkdir("/home") || tfs_mkdir(home))
        return -1;
    snprintf(buf, sizeof(buf), "root:x:0:0:root:/root:/bin/sh\n%s:x:1000:1000:%s:%s:/bin/sh\n", name, name, home);
    if (put_file("/etc/passwd", buf, 0644))
        return -1;
    snprintf(buf, sizeof(buf), "root:x:0:\nwheel:x:10:%s\n%s:x:1000:\n", name, name);
    if (put_file("/etc/group", buf, 0644))
        return -1;
    snprintf(buf, sizeof(buf), "root:!:0:0:99999:7:::\n%s:%s:0:0:99999:7:::\n", name, hash);
    if (put_file("/etc/shadow", buf, 0600))
        return -1;
    static const char *suid[] = {"/bin/sudo", "/bin/pls", "/bin/su", "/bin/passwd"};
    for (int i = 0; i < 4; i++)
        tfs_perm(suid[i], 04755, 0, 0);
    tfs_perm("/root", 0700, 0, 0);
    tfs_perm("/tmp", 01777, 0, 0);
    return tfs_perm(home, 0750, 1000, 1000);
}

static int ask_account(char *name, size_t n, char *hash)
{
    char a[256], b[256];
    for (;;)
    {
        if (z_readline("\nUsername [zenuser]: ", name, n, 0))
            return -1;
        if (!*name)
            snprintf(name, n, "zenuser");
        if (z_valid_name(name) && strcmp(name, "root") && strcmp(name, "wheel"))
            break;
        printf("Use lowercase letters, digits, '_' or '-', starting with a letter.\n");
    }
    for (;;)
    {
        if (z_readline("Password: ", a, sizeof(a), 1) || z_readline("Retype password: ", b, sizeof(b), 1))
            return -1;
        if (*a && !strcmp(a, b))
            break;
        printf("Passwords are empty or do not match.\n");
    }
    int rc = z_hash_new(a, hash);
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    return rc;
}

static int open_disk(int n)
{
    char p[32];
    snprintf(p, sizeof(p), "/dev/hd%d", n);
    return open(p, O_RDWR);
}

static void step(int i, const char *msg)
{
    printf("\n[%d/8] %s\n", i, msg);
    fflush(stdout);
}

static int fail(const char *msg)
{
    printf("\n\nFAILED: %s\nThe target disk may be in an inconsistent state.\n", msg);
    return 1;
}

int main(void)
{
    char line[64];
    disk_t disks[4];
    crc_init();
    srand((unsigned)time(NULL) ^ (unsigned)clock());

    printf("\n=> ZenOS Disk Installer\n\n");

    if (geteuid())
    {
        printf("Root privileges required: run 'sudo install_zen'.\n");
        return 1;
    }

    int cdn = find_cd();
    if (cdn < 0)
    {
        printf("No ZenOS install CD found. Boot ZenOS from the ISO and run 'zinstall' again.\n");
        return 1;
    }
    printf("Install media: /dev/sr%d\n\nDisks:\n", cdn);

    int usable = 0;
    for (int n = 0; n < 4; n++)
    {
        disks[n].n = n;
        disks[n].ok = 0;
        int fd = open_disk(n);
        if (fd < 0)
            continue;
        if (ioctl(fd, ZBLK_INFO, &disks[n].info) != 0)
        {
            close(fd);
            continue;
        }
        close(fd);
        zblk_info_t *i = &disks[n].info;
        const char *note = "";
        char nb[64];
        if (!strcmp(i->mount, "/"))
            note = "  (boot disk, cannot be chosen)";
        else if (i->sectors < MIN_SECTORS)
            note = "  (too small, minimum 512 MB)";
        else
        {
            disks[n].ok = 1;
            usable++;
            if (i->mount[0])
            {
                snprintf(nb, sizeof(nb), "  (mounted at %s)", i->mount);
                note = nb;
            }
        }
        printf("  [%d] hd%d  %6llu MB  %s%s\n", n, n, (unsigned long long)(i->sectors / 2048), i->model, note);
    }
    if (!usable)
    {
        printf("\nNo usable target disk found.\n");
        return 1;
    }

    if (ask("\nTarget disk number: ", line, sizeof(line)) || line[0] < '0' || line[0] > '3' || !disks[line[0] - '0'].ok)
    {
        printf("Invalid selection.\n");
        return 1;
    }
    disk_t *dk = &disks[line[0] - '0'];

    if (ask("Partition table  1) MBR  2) GPT : ", line, sizeof(line)) || (line[0] != '1' && line[0] != '2'))
    {
        printf("Invalid selection.\n");
        return 1;
    }
    int gpt = line[0] == '2';

    if (ask("Root filesystem  1) ext4 (recommended)  2) FAT32 : ", line, sizeof(line)) || (line[0] != '1' && line[0] != '2'))
    {
        printf("Invalid selection.\n");
        return 1;
    }
    int want_ext = line[0] == '1';
    root_type = want_ext ? 0x83 : 0x0C;

    char user[32], hash[Z_HASH_LEN];
    if (ask_account(user, sizeof(user), hash))
        return 1;

    uint64_t total = dk->info.sectors;
    if (total > MAX_LBA28)
        total = MAX_LBA28;

    printf("\nInstall ZenOS to hd%d (%llu MB, %s)?\nALL DATA ON THIS DISK WILL BE ERASED.\n", dk->n,
           (unsigned long long)(total / 2048), gpt ? "GPT" : "MBR");
    if (ask("Type YES to continue: ", line, sizeof(line)) || strcmp(line, "YES"))
    {
        printf("Aborted.\n");
        return 1;
    }

    int was_mounted = dk->info.mount[0] != 0;
    int fd = open_disk(dk->n);
    if (fd < 0)
        return fail("cannot open target disk");

    if (was_mounted && ioctl(fd, ZBLK_DETACH, 0) != 0)
        return fail("cannot unmount target disk");

    size_t isz = 0;
    uint8_t *img = cd_load("boot/limine-bios-hdd.bin", &isz);
    if (!img)
        return fail("boot/limine-bios-hdd.bin missing on install media");
    ent_t efi;
    if (iso_lookup("EFI/BOOT/BOOTX64.EFI", &efi) || efi.dir)
        return fail("EFI/BOOT/BOOTX64.EFI missing on install media");

    step(1, "Wiping old boot area");
    if (wipe(fd, 0, 2048) || wipe(fd, total - 64, 64))
        return fail("disk write error");

    step(2, gpt ? "Writing GPT" : "Writing MBR");
    uint64_t es, ds, dc;
    uint8_t s0[512];
    if (gpt)
    {
        es = ESP_LBA_GPT;
        if (write_gpt(fd, total, &ds, &dc))
            return fail("cannot write GPT");
        mbr_build(s0, 1, total, 0, 0);
    }
    else
    {
        es = ESP_LBA_MBR;
        ds = es + ESP_SECTORS;
        dc = total - ds;
        mbr_build(s0, 0, total, es, ds);
    }
    if (blk_rw(fd, 0, 1, s0, 1))
        return fail("cannot write sector 0");

    step(3, "Creating EFI system partition");
    int fr = tfs_format(fd, es, ESP_SECTORS, "ZENOSESP");
    if (fr)
        return fail(fr == -1 ? "ESP mkfs failed" : "ESP mount failed");

    step(4, "Installing boot files from CD");
    if (tfs_mkdir("/boot") || tfs_mkdir("/EFI") || tfs_mkdir("/EFI/BOOT") ||
        cd_to_target("EFI/BOOT/BOOTX64.EFI", "/EFI/BOOT/BOOTX64.EFI") ||
        cd_to_target("boot/kernel.bin", "/boot/kernel.bin") ||
        cd_to_target("boot/limine.conf", "/boot/limine.conf") ||
        cd_to_target("boot/limine-bios.sys", "/boot/limine-bios.sys"))
        return fail("cannot copy boot files");
    tfs_finish();

    step(5, "Creating system partition");
    tfs_use_ext = want_ext;
    fr = tfs_format(fd, ds, dc, "ZENOS");
    if (fr)
        return fail(fr == -1 ? "mkfs failed" : "mount failed");

    step(6, "Copying system files");
    copy_dir(SRC_ROOT, "/", 0);
    printf("\r%-70s\n  %lu files, %llu KB copied, %lu errors\n", "", n_files, (unsigned long long)(n_bytes / 1024), n_errs);

    if (write_accounts(user, hash))
        return fail("cannot create user accounts");

    step(7, "Finalizing filesystem");
    tfs_finish();

    tfs_use_ext = 0;

    step(8, "Installing Limine bootloader (BIOS)");
    if (limine_install(fd, gpt, img, isz))
        return fail("cannot install Limine");
    free(img);

    if (was_mounted)
        ioctl(fd, ZBLK_ATTACH, 0);
    close(fd);
    close(cd_fd);

    printf("\nZenOS successfully installed on hd%d.\n", dk->n);
    printf("Remove the install media, set the disk as first boot device, and reboot.\n");
    return n_errs ? 2 : 0;
}
