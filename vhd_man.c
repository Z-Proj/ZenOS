/**
 *
 * @file : /vhd_man.c
 * @brief : Host-side FAT32 disk image manager with raw and VHD support.
 *
 * Build: clang vhd_man.c src/drv/disk/fatfs/ff.c src/drv/disk/fatfs/ffunicode.c \
 *        -Isrc/drv/disk/fatfs -o vhd_man
 *
 * This file is a part of the Zen (ZenOS)
 * Operating System build process, and is
 * released under the terms of the MIT
 * Licensing : Read LICENSE at the root of
 * the repository.
 *
 * @copyright (c) 2026
 * @author : Rishies2010
 *
 */

#include "tools/extfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>

#include "src/drv/disk/fatfs/ff.h"
#include "src/drv/disk/fatfs/diskio.h"

#include <time.h>
DWORD get_fattime(void)
{
    time_t now = time(NULL);
    struct tm *t = getenv("ZENOS_FAT_LOCALTIME") ? localtime(&now) : gmtime(&now);
    return ((DWORD)(t->tm_year - 80) << 25) | ((DWORD)(t->tm_mon + 1) << 21) | ((DWORD)t->tm_mday << 16) | ((DWORD)t->tm_hour << 11) | ((DWORD)t->tm_min << 5) | ((DWORD)(t->tm_sec / 2));
}

#define VHD_COOKIE_FOOTER 0x636f6e6563746978ULL
#define VHD_TYPE_FIXED 2
#define VHD_TYPE_DYNAMIC 3
#define VHD_BAT_FREE 0xFFFFFFFF

static int img_fd = -1;
static int is_vhd = 0;
static int vhd_type = 0;
static off_t fixed_data_start = 0;

static uint64_t dyn_bat_file_off;
static uint32_t dyn_max_bat;
static uint32_t dyn_block_size;
static uint32_t dyn_sectors_per_block;
static uint32_t dyn_bitmap_sectors;
static uint64_t dyn_virtual_size;
static uint32_t *bat = NULL;
static uint8_t saved_footer[512];
static int g_rc;

static inline uint32_t be32r(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline uint64_t be64r(const uint8_t *p)
{
    return ((uint64_t)be32r(p) << 32) | be32r(p + 4);
}

static void bat_flush(void)
{
    lseek(img_fd, (off_t)dyn_bat_file_off, SEEK_SET);
    for (uint32_t i = 0; i < dyn_max_bat; i++)
    {

        uint32_t v = bat[i];
        uint8_t b[4] = {v >> 24, v >> 16, v >> 8, v};
        write(img_fd, b, 4);
    }
    fsync(img_fd);
}

static int bat_alloc_block(uint32_t block_idx)
{
    if (block_idx >= dyn_max_bat || bat[block_idx] != VHD_BAT_FREE)
        return 0;

    struct stat st;
    fstat(img_fd, &st);
    off_t footer_off = st.st_size - 512;

    uint32_t new_sector = (uint32_t)(footer_off / 512);

    uint32_t bitmap_bytes = dyn_bitmap_sectors * 512;
    uint32_t data_bytes = dyn_block_size;
    uint8_t *buf = (uint8_t *)calloc(1, bitmap_bytes + data_bytes);
    if (!buf)
    {
        fprintf(stderr, "OOM allocating block\n");
        return -1;
    }
    memset(buf, 0xFF, bitmap_bytes);

    lseek(img_fd, footer_off, SEEK_SET);
    write(img_fd, buf, bitmap_bytes + data_bytes);
    free(buf);

    lseek(img_fd, footer_off + bitmap_bytes + data_bytes, SEEK_SET);
    write(img_fd, saved_footer, 512);
    fsync(img_fd);

    bat[block_idx] = new_sector;
    bat_flush();
    return 0;
}

static off_t lba_to_off(LBA_t lba, int alloc)
{
    if (!is_vhd || vhd_type == VHD_TYPE_FIXED)
        return fixed_data_start + (off_t)lba * 512;

    uint32_t block_idx = (uint32_t)((uint64_t)lba / dyn_sectors_per_block);
    uint32_t sector_in_blk = (uint32_t)((uint64_t)lba % dyn_sectors_per_block);

    if (bat[block_idx] == VHD_BAT_FREE)
    {
        if (!alloc)
            return -1;
        if (bat_alloc_block(block_idx) != 0)
            return -1;
    }

    return (off_t)bat[block_idx] * 512 + (off_t)dyn_bitmap_sectors * 512 + (off_t)sector_in_blk * 512;
}

static int open_image(const char *path)
{
    img_fd = open(path, O_RDWR);
    if (img_fd < 0)
    {
        perror(path);
        return -1;
    }
    if (flock(img_fd, LOCK_EX) != 0)
    {
        perror("flock");
        return -1;
    }

    uint8_t hdr[8];
    lseek(img_fd, 0, SEEK_SET);
    if (read(img_fd, hdr, 8) != 8)
        return -1;

    uint64_t cookie = be64r(hdr);
    if (cookie != VHD_COOKIE_FOOTER)
    {

        is_vhd = 0;
        fixed_data_start = 0;
        printf("[img] Raw image\n");
        return 0;
    }

    is_vhd = 1;

    uint8_t ftr_buf[512];
    lseek(img_fd, 0, SEEK_SET);
    read(img_fd, ftr_buf, 512);

    uint32_t dtype = be32r(ftr_buf + 0x3c);
    vhd_type = (int)dtype;

    struct stat st;
    fstat(img_fd, &st);
    lseek(img_fd, st.st_size - 512, SEEK_SET);
    read(img_fd, saved_footer, 512);

    if (vhd_type == VHD_TYPE_FIXED)
    {
        fixed_data_start = 512;
        printf("[vhd] Fixed VHD\n");
    }
    else if (vhd_type == VHD_TYPE_DYNAMIC)
    {

        uint64_t dyn_off = be64r(ftr_buf + 0x10);
        uint8_t dyn_buf[1024];
        lseek(img_fd, (off_t)dyn_off, SEEK_SET);
        read(img_fd, dyn_buf, sizeof(dyn_buf));

        dyn_bat_file_off = be64r(dyn_buf + 16);
        dyn_max_bat = be32r(dyn_buf + 28);
        dyn_block_size = be32r(dyn_buf + 32);
        dyn_sectors_per_block = dyn_block_size / 512;
        dyn_bitmap_sectors = (dyn_sectors_per_block / 8 + 511) / 512;
        dyn_virtual_size = be64r(ftr_buf + 0x28);

        printf("[vhd] Dynamic VHD — %llu MB virtual, %u KB blocks, %u max blocks\n",
               (unsigned long long)dyn_virtual_size / 1024 / 1024,
               dyn_block_size / 1024, dyn_max_bat);

        bat = (uint32_t *)malloc(dyn_max_bat * 4);
        if (!bat)
        {
            fprintf(stderr, "OOM\n");
            return -1;
        }

        lseek(img_fd, (off_t)dyn_bat_file_off, SEEK_SET);
        int allocated = 0;
        for (uint32_t i = 0; i < dyn_max_bat; i++)
        {
            uint8_t b[4];
            read(img_fd, b, 4);
            bat[i] = be32r(b);
            if (bat[i] != VHD_BAT_FREE)
                allocated++;
        }
        printf("[vhd] %d / %d blocks allocated\n", allocated, dyn_max_bat);
    }
    else
    {
        fprintf(stderr, "[vhd] Unsupported type %d\n", vhd_type);
        return -1;
    }

    return 0;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    (void)pdrv;
    return img_fd >= 0 ? 0 : STA_NOINIT;
}
DSTATUS disk_status(BYTE pdrv)
{
    (void)pdrv;
    return img_fd >= 0 ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    (void)pdrv;
    for (UINT i = 0; i < count; i++)
    {
        off_t off = lba_to_off(sector + i, 0);
        if (off < 0)
        {
            memset(buff + i * 512, 0, 512);
            continue;
        }
        lseek(img_fd, off, SEEK_SET);
        if (read(img_fd, buff + i * 512, 512) != 512)
            return RES_ERROR;
    }
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    (void)pdrv;
    for (UINT i = 0; i < count; i++)
    {
        off_t off = lba_to_off(sector + i, 1);
        if (off < 0)
            return RES_ERROR;
        lseek(img_fd, off, SEEK_SET);
        if (write(img_fd, buff + i * 512, 512) != 512)
            return RES_ERROR;
    }
    return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    (void)pdrv;
    switch (cmd)
    {
    case CTRL_SYNC:
        fsync(img_fd);
        return RES_OK;
    case GET_SECTOR_COUNT:
        if (is_vhd && vhd_type == VHD_TYPE_DYNAMIC)
            *(LBA_t *)buff = (LBA_t)(dyn_virtual_size / 512);
        else
        {
            struct stat st;
            fstat(img_fd, &st);
            *(LBA_t *)buff = (LBA_t)((st.st_size - fixed_data_start) / 512);
        }
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;
        return RES_OK;
    default:
        return RES_PARERR;
    }
}

static FATFS fs;

static int do_mount(void)
{
    FRESULT fr = f_mount(&fs, "0:", 1);
    if (fr != FR_OK)
    {
        fprintf(stderr, "f_mount failed (%d)\n", fr);
        return -1;
    }
    return 0;
}

static void mkpath(const char *in, char *out, size_t sz)
{
    if (in[0] == '/')
        snprintf(out, sz, "0:%s", in);
    else
        snprintf(out, sz, "0:/%s", in);
}

static const char *fr_str(FRESULT fr)
{
    static const char *t[] = {
        "OK", "DISK_ERR", "INT_ERR", "NOT_READY", "NO_FILE", "NO_PATH",
        "INVALID_NAME", "DENIED", "EXIST", "INVALID_OBJECT", "WRITE_PROTECTED",
        "INVALID_DRIVE", "NOT_ENABLED", "NO_FILESYSTEM", "MKFS_ABORTED",
        "TIMEOUT", "LOCKED", "NOT_ENOUGH_CORE", "TOO_MANY_OPEN_FILES", "INVALID_PARAMETER"};
    return (unsigned)fr < sizeof(t) / sizeof(*t) ? t[fr] : "?";
}
#define CHECKFR(op, fr)                                  \
    do                                                   \
    {                                                    \
        if ((fr) != FR_OK)                               \
        {                                                \
            fprintf(stderr, "%s: %s\n", op, fr_str(fr)); \
            return;                                      \
        }                                                \
    } while (0)

static int looks_partitioned(void)
{
    uint8_t s[1024];
    for (int i = 0; i < 2; i++)
    {
        off_t o = lba_to_off(i, 0);
        if (o < 0)
        {
            memset(s + i * 512, 0, 512);
            continue;
        }
        lseek(img_fd, o, SEEK_SET);
        if (read(img_fd, s + i * 512, 512) != 512)
            return 0;
    }
    if (!memcmp(s + 512, "EFI PART", 8))
        return 1;
    if (s[510] != 0x55 || s[511] != 0xAA)
        return 0;
    int any = 0;
    for (int i = 0; i < 4; i++)
    {
        uint8_t *e = s + 446 + i * 16;
        if (e[0] != 0 && e[0] != 0x80)
            return 0;
        if (e[4])
            any = 1;
    }
    return any;
}

static void cmd_format(int force)
{
    if (!force && looks_partitioned())
    {
        fprintf(stderr, "Image has a partition table (MBR/GPT). Formatting would destroy it.\nUse 'format force' to wipe it and format the whole image.\n");
        return;
    }
    printf("Formatting as FAT32...\n");
    uint8_t work[FF_MAX_SS];
    MKFS_PARM opt = {.fmt = FM_FAT32 | FM_SFD, .n_fat = 2, .align = 0, .n_root = 0, .au_size = 4096};
    FRESULT fr = f_mkfs("0:", &opt, work, sizeof(work));
    CHECKFR("f_mkfs", fr);
    fr = f_mount(&fs, "0:", 1);
    CHECKFR("f_mount", fr);
    printf("Format complete.\n");
}

static void cmd_info(void)
{
    DWORD fc;
    FATFS *fsp;
    FRESULT fr = f_getfree("0:", &fc, &fsp);
    CHECKFR("f_getfree", fr);
    DWORD tot = (DWORD)((fsp->n_fatent - 2) * (uint64_t)fsp->csize / 2);
    DWORD fre = (DWORD)(fc * (uint64_t)fsp->csize / 2);
    printf("\nFAT32:\n");
    printf("  Total: %lu KB (%lu MB)\n", (unsigned long)tot, (unsigned long)tot / 1024);
    printf("  Free:  %lu KB (%lu MB)\n", (unsigned long)fre, (unsigned long)fre / 1024);
    printf("  Used:  %lu KB (%lu MB)\n", (unsigned long)(tot - fre), (unsigned long)(tot - fre) / 1024);
    printf("  Cluster: %u sectors\n\n", fsp->csize);
}

static void cmd_list(const char *path)
{
    char fp[1024];
    mkpath(path, fp, sizeof(fp));
    DIR dir;
    FRESULT fr = f_opendir(&dir, fp);
    CHECKFR("f_opendir", fr);
    printf("\n%s\n%-6s %-40s %12s\n", path, "Type", "Name", "Size");
    printf("%-6s %-40s %12s\n", "----", "----", "----");
    int files = 0, dirs = 0;
    FILINFO fno;
    while ((fr = f_readdir(&dir, &fno)) == FR_OK && fno.fname[0])
    {
        if (fno.fattrib & AM_DIR)
        {
            printf("%-6s %-40s %12s\n", "[DIR]", fno.fname, "-");
            dirs++;
        }
        else
        {
            printf("%-6s %-40s %12lu\n", "", fno.fname, (unsigned long)fno.fsize);
            files++;
        }
    }
    f_closedir(&dir);
    if (!files && !dirs)
        printf("(empty)\n");
    printf("\n%d dirs, %d files\n\n", dirs, files);
}

static FRESULT ensure_dir(const char *fp)
{
    char tmp[1024];
    size_t n = strlen(fp);
    if (n >= sizeof(tmp))
        return FR_INVALID_NAME;
    memcpy(tmp, fp, n + 1);
    for (size_t i = 3; i <= n; i++)
    {
        if (tmp[i] != '/' && tmp[i] != 0)
            continue;
        char c = tmp[i];
        if (i > 3 && tmp[i - 1] != '/')
        {
            tmp[i] = 0;
            FRESULT fr = f_mkdir(tmp);
            if (fr == FR_EXIST)
            {
                FILINFO fi;
                if (f_stat(tmp, &fi) != FR_OK || !(fi.fattrib & AM_DIR))
                    return FR_DENIED;
            }
            else if (fr != FR_OK)
                return fr;
        }
        tmp[i] = c;
    }
    return FR_OK;
}

static void cmd_mkdir(const char *path)
{
    char fp[1024];
    mkpath(path, fp, sizeof(fp));
    FRESULT fr = ensure_dir(fp);
    if (fr != FR_OK)
    {
        fprintf(stderr, "mkdir %s: %s\n", path, fr_str(fr));
        g_rc = 1;
        return;
    }
    printf("Created: %s\n", path);
}

static void cmd_rmdir(const char *path)
{
    char fp[1024];
    mkpath(path, fp, sizeof(fp));
    FRESULT fr = f_unlink(fp);
    CHECKFR("f_unlink", fr);
    printf("Removed: %s\n", path);
}

static void cmd_import(const char *host, const char *dst)
{
    FILE *src = fopen(host, "rb");
    if (!src)
    {
        perror(host);
        g_rc = 1;
        return;
    }
    char fp[1024];
    mkpath(dst, fp, sizeof(fp));
    FILINFO fi;
    if (f_stat(fp, &fi) == FR_OK && (fi.fattrib & AM_RDO))
        f_chmod(fp, 0, AM_RDO);
    char *slash = strrchr(fp, '/');
    if (slash && slash > fp + 2)
    {
        *slash = 0;
        FRESULT dr = ensure_dir(fp);
        *slash = '/';
        if (dr != FR_OK)
        {
            fprintf(stderr, "import %s: cannot create directory: %s\n", dst, fr_str(dr));
            fclose(src);
            g_rc = 1;
            return;
        }
    }
    FIL fil;
    FRESULT fr = f_open(&fil, fp, FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK)
    {
        fprintf(stderr, "import %s: f_open: %s\n", dst, fr_str(fr));
        fclose(src);
        g_rc = 1;
        return;
    }
    uint8_t buf[4096];
    size_t total = 0, n;
    int failed = 0;
    while ((n = fread(buf, 1, sizeof(buf), src)) > 0)
    {
        UINT bw;
        fr = f_write(&fil, buf, (UINT)n, &bw);
        if (fr != FR_OK || bw != n)
        {
            fprintf(stderr, "import %s: %s\n", dst, fr == FR_OK ? "short write, volume full" : fr_str(fr));
            failed = 1;
            break;
        }
        total += n;
    }
    if (ferror(src))
    {
        fprintf(stderr, "import %s: read error on %s\n", dst, host);
        failed = 1;
    }
    f_close(&fil);
    fclose(src);
    if (failed)
    {
        f_unlink(fp);
        g_rc = 1;
        return;
    }
    printf("Imported: %s -> %s (%zu bytes)\n", host, dst, total);
}

static void cmd_export(const char *src, const char *host)
{
    char fp[1024];
    mkpath(src, fp, sizeof(fp));
    FIL fil;
    FRESULT fr = f_open(&fil, fp, FA_OPEN_EXISTING | FA_READ);
    if (fr != FR_OK)
    {
        fprintf(stderr, "f_open: %s\n", fr_str(fr));
        return;
    }
    FILE *dst = fopen(host, "wb");
    if (!dst)
    {
        perror(host);
        f_close(&fil);
        return;
    }
    uint8_t buf[4096];
    size_t total = 0;
    UINT br;
    while ((fr = f_read(&fil, buf, sizeof(buf), &br)) == FR_OK && br > 0)
    {
        fwrite(buf, 1, br, dst);
        total += br;
    }
    f_close(&fil);
    fclose(dst);
    printf("Exported: %s -> %s (%zu bytes)\n", src, host, total);
}

static void cmd_delete(const char *path)
{
    char fp[1024];
    mkpath(path, fp, sizeof(fp));
    FRESULT fr = f_unlink(fp);
    CHECKFR("f_unlink", fr);
    printf("Deleted: %s\n", path);
}

static FRESULT rm_tree(const char *fp, int recursive)
{
    FILINFO fno;
    FRESULT fr = f_stat(fp, &fno);
    if (fr != FR_OK)
        return fr;
    if (fno.fattrib & AM_RDO)
        f_chmod(fp, 0, AM_RDO);
    if ((fno.fattrib & AM_DIR) && recursive)
    {
        DIR dir;
        fr = f_opendir(&dir, fp);
        if (fr != FR_OK)
            return fr;
        for (;;)
        {
            FILINFO e;
            fr = f_readdir(&dir, &e);
            if (fr != FR_OK || !e.fname[0])
                break;
            char child[1024];
            snprintf(child, sizeof(child), "%s/%s", fp, e.fname);
            fr = rm_tree(child, 1);
            if (fr != FR_OK)
                break;
        }
        f_closedir(&dir);
        if (fr != FR_OK)
            return fr;
    }
    return f_unlink(fp);
}

static void cmd_rm(const char *path, int recursive, int force)
{
    char fp[1024];
    mkpath(path, fp, sizeof(fp));
    FRESULT fr = rm_tree(fp, recursive);
    if (fr == FR_OK)
        return;
    if (force && (fr == FR_NO_FILE || fr == FR_NO_PATH))
        return;
    fprintf(stderr, "rm %s: %s\n", path, fr_str(fr));
    g_rc = 1;
}

static void show_help(void)
{
    printf("vhd_man - ZenOS FAT32 disk image manager\n");
    printf("Supports raw images and fixed/dynamic VHD files.\nMBR/GPT partitioned images are mounted automatically (first ext or FAT partition).\n\n");
    printf("Usage: vhd_man <image> <command> [args]\n\n");
    printf("Commands:\n");
    printf("  format [force]             Format as FAT32 (refuses partitioned images without force)\n");
    printf("  info                       Show filesystem stats\n");
    printf("  list [path]                List directory (default: /)\n");
    printf("  mkdir <path>               Create directory\n");
    printf("  rmdir <path>               Remove directory\n");
    printf("  import <host_file> <path>  Copy file from host into image\n");
    printf("  export <path> <host_file>  Copy file from image to host\n");
    printf("  delete <path>              Delete file\n");
    printf("  rm [-r] [-f] <path>        Delete file or (with -r) directory tree\n\n");
    printf("Examples:\n");
    printf("  vhd_man ZenOS.vhd format\n");
    printf("  vhd_man ZenOS.vhd import build/init /init\n");
    printf("  vhd_man ZenOS.vhd list /\n");
    printf("  vhd_man ZenOS.vhd export /init init_backup\n");
}

static int ext_io(uint64_t lba, uint32_t n, void *buf, int wr)
{
    DRESULT r = wr ? disk_write(0, buf, (LBA_t)lba, n) : disk_read(0, buf, (LBA_t)lba, n);
    return r != RES_OK;
}

static int ext_sink(const void *buf, uint32_t n, void *arg)
{
    return fwrite(buf, 1, n, arg) == n ? 0 : -1;
}

static void ext_each(const char *name, int is_dir)
{
    printf("%s%s\n", is_dir ? "[DIR]  " : "       ", name);
}

static void ext_ignore(const char *name, int is_dir)
{
    (void)name;
    (void)is_dir;
}

static int ext_import(const char *host, const char *dst)
{
    FILE *src = fopen(host, "rb");
    if (!src)
        return -1;
    char dir[1024], target[1024];
    size_t len = strlen(dst);
    if (len && (dst[len - 1] == '/' || !extfs_list(dst, ext_ignore)))
    {
        const char *base = strrchr(host, '/');
        snprintf(target, sizeof(target), "%s%s%s", dst, dst[len - 1] == '/' ? "" : "/", base ? base + 1 : host);
        dst = target;
    }
    snprintf(dir, sizeof(dir), "%s", dst);
    for (char *p = dir + 1; (p = strchr(p, '/')); p++)
    {
        *p = 0;
        extfs_mkdir(dir);
        *p = '/';
    }
    uint8_t buf[4096];
    size_t n;
    int r = extfs_begin(dst);
    while (!r && (n = fread(buf, 1, sizeof(buf), src)) > 0)
        r = extfs_write(buf, (uint32_t)n);
    if (ferror(src))
        r = -1;
    if (extfs_end())
        r = -1;
    fclose(src);
    return r;
}

static uint64_t le_read(const uint8_t *p, int n)
{
    uint64_t v = 0;
    while (n--)
        v = (v << 8) | p[n];
    return v;
}

static int try_ext(uint64_t start, uint64_t len, uint64_t total, uint64_t *base, uint64_t *count)
{
    if (!start || len < 3 || start >= total || len > total - start || !extfs_probe(ext_io, start))
        return 0;
    *base = start;
    *count = len;
    return 1;
}

static int find_ext(uint64_t total, uint64_t *base, uint64_t *count)
{
    *base = 0;
    *count = total;
    if (extfs_probe(ext_io, 0))
        return 1;
    uint8_t mbr[512], s[512];
    if (ext_io(0, 1, mbr, 0) || mbr[510] != 0x55 || mbr[511] != 0xAA)
        return 0;
    if (!ext_io(1, 1, s, 0) && !memcmp(s, "EFI PART", 8))
    {
        uint64_t table = le_read(s + 72, 8);
        uint32_t num = (uint32_t)le_read(s + 80, 4);
        uint32_t size = (uint32_t)le_read(s + 84, 4);
        if (size < 128 || size > 512 || 512 % size || table >= total)
            return 0;
        for (uint32_t i = 0; i < num && i < 128; i++)
        {
            uint32_t per = 512 / size;
            if (ext_io(table + i / per, 1, s, 0))
                return 0;
            uint8_t *e = s + (i % per) * size;
            uint64_t first = le_read(e + 32, 8), last = le_read(e + 40, 8);
            if (last >= first && try_ext(first, last - first + 1, total, base, count))
                return 1;
        }
        return 0;
    }
    for (int i = 0; i < 4; i++)
    {
        uint8_t *e = mbr + 446 + i * 16;
        if (e[4] && try_ext(le_read(e + 8, 4), le_read(e + 12, 4), total, base, count))
            return 1;
    }
    return 0;
}

static int ext_command(int argc, char **argv, uint64_t base, uint64_t sectors)
{
    const char *cmd = argv[2];
    const char *path = argc > 3 ? argv[argc - 1] : "/";
    int r = 0;
    if (extfs_attach(ext_io, base, sectors))
    {
        fputs("ext mount failed\n", stderr);
        return 1;
    }
    if (!strcmp(cmd, "info"))
    {
        uint64_t t, fr;
        r = extfs_usage(&t, &fr);
        if (!r)
            printf("\next:\n  Total: %llu KB\n  Free:  %llu KB\n", (unsigned long long)t, (unsigned long long)fr);
    }
    else if (!strcmp(cmd, "list"))
        r = extfs_list(path, ext_each);
    else if (!strcmp(cmd, "mkdir") && argc == 4)
        r = extfs_mkdir(path);
    else if (!strcmp(cmd, "import") && argc == 5)
        r = ext_import(argv[3], argv[4]);
    else if (!strcmp(cmd, "export") && argc == 5)
    {
        FILE *out = fopen(argv[4], "wb");
        r = out ? extfs_export(argv[3], ext_sink, out) : -1;
        if (out)
            fclose(out);
    }
    else if ((!strcmp(cmd, "delete") || !strcmp(cmd, "rmdir")) && argc == 4)
        r = extfs_remove(path, 0);
    else if (!strcmp(cmd, "rm") && argc > 3)
    {
        r = extfs_remove(path, argc > 4 && strchr(argv[3], 'r'));
        if (argc > 4 && (strchr(argv[3], 'f') || strchr(argv[argc - 2], 'f')))
            r = 0;
    }
    else
        r = -1;
    if (extfs_finish())
        r = -1;
    if (r)
        fprintf(stderr, "%s %s: failed\n", cmd, path);
    return r ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        show_help();
        return 1;
    }
    const char *img = argv[1];
    const char *cmd = argv[2];
    if (!strcmp(cmd, "help"))
    {
        show_help();
        return 0;
    }

    if (open_image(img) != 0)
        return 1;

    uint64_t sectors = 0, base = 0, count = 0;
    {
        LBA_t n = 0;
        disk_ioctl(0, GET_SECTOR_COUNT, &n);
        sectors = n;
    }
    if (!strcmp(cmd, "mkext4"))
        g_rc = extfs_format(ext_io, 0, sectors, "ZENOS") ? 1 : 0;
    else if (strcmp(cmd, "format") && find_ext(sectors, &base, &count))
        g_rc = ext_command(argc, argv, base, count);
    else if (!strcmp(cmd, "format"))
    {
        cmd_format(argc >= 4 && !strcmp(argv[3], "force"));
    }
    else
    {
        if (do_mount() != 0)
        {
            free(bat);
            close(img_fd);
            return 1;
        }
        if (!strcmp(cmd, "info"))
            cmd_info();
        else if (!strcmp(cmd, "list"))
            cmd_list(argc >= 4 ? argv[3] : "/");
        else if (!strcmp(cmd, "mkdir"))
        {
            if (argc != 4)
                fputs("Usage: mkdir <path>\n", stderr);
            else
                cmd_mkdir(argv[3]);
        }
        else if (!strcmp(cmd, "rmdir"))
        {
            if (argc != 4)
                fputs("Usage: rmdir <path>\n", stderr);
            else
                cmd_rmdir(argv[3]);
        }
        else if (!strcmp(cmd, "import"))
        {
            if (argc != 5)
                fputs("Usage: import <src> <dst>\n", stderr);
            else
                cmd_import(argv[3], argv[4]);
        }
        else if (!strcmp(cmd, "export"))
        {
            if (argc != 5)
                fputs("Usage: export <src> <dst>\n", stderr);
            else
                cmd_export(argv[3], argv[4]);
        }
        else if (!strcmp(cmd, "rm"))
        {
            int r = 0, f = 0, i = 3;
            for (; i < argc && argv[i][0] == '-'; i++)
            {
                if (strchr(argv[i], 'r'))
                    r = 1;
                if (strchr(argv[i], 'f'))
                    f = 1;
            }
            if (i != argc - 1)
                fputs("Usage: rm [-r] [-f] <path>\n", stderr);
            else
                cmd_rm(argv[i], r, f);
        }
        else if (!strcmp(cmd, "delete"))
        {
            if (argc != 4)
                fputs("Usage: delete <path>\n", stderr);
            else
                cmd_delete(argv[3]);
        }
        else
        {
            fprintf(stderr, "Unknown command: %s\n", cmd);
            show_help();
        }
    }

    free(bat);
    close(img_fd);
    return g_rc;
}
