#include <stdio.h>
#include <string.h>
#include <time.h>
#include "ff.h"
#include "diskio.h"
#include "inst.h"
#include "extfs.h"

static int t_fd = -1;
static uint64_t t_base;
static uint64_t t_count;
static FATFS t_fs;
static FIL t_fil;
static int t_open;
static uint8_t t_work[16384];

DWORD get_fattime(void)
{
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    if (!t)
        return (DWORD)((2026 - 1980) << 25) | (1 << 21) | (1 << 16);
    return ((DWORD)(t->tm_year - 80) << 25) | ((DWORD)(t->tm_mon + 1) << 21) | ((DWORD)t->tm_mday << 16) |
           ((DWORD)t->tm_hour << 11) | ((DWORD)t->tm_min << 5) | ((DWORD)(t->tm_sec / 2));
}

int ff_mutex_create(int vol)
{
    (void)vol;
    return 1;
}

void ff_mutex_delete(int vol)
{
    (void)vol;
}

int ff_mutex_take(int vol)
{
    (void)vol;
    return 1;
}

void ff_mutex_give(int vol)
{
    (void)vol;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    (void)pdrv;
    return t_fd >= 0 ? 0 : STA_NOINIT;
}

DSTATUS disk_status(BYTE pdrv)
{
    (void)pdrv;
    return t_fd >= 0 ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    (void)pdrv;
    if (sector + count > t_count)
        return RES_PARERR;
    return blk_rw(t_fd, t_base + sector, count, buff, 0) == 0 ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    (void)pdrv;
    if (sector + count > t_count)
        return RES_PARERR;
    return blk_rw(t_fd, t_base + sector, count, (void *)buff, 1) == 0 ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    (void)pdrv;
    switch (cmd)
    {
    case CTRL_SYNC:
        return RES_OK;
    case GET_SECTOR_COUNT:
        *(LBA_t *)buff = (LBA_t)t_count;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = 512;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;
        return RES_OK;
    }
    return RES_PARERR;
}

int tfs_use_ext;

static int tfs_ext_io(uint64_t lba, uint32_t n, void *buf, int wr)
{
    return blk_rw(t_fd, lba, n, buf, wr) != 0;
}

int tfs_format(int fd, uint64_t base, uint64_t count, const char *label)
{
    t_fd = fd;
    t_base = base;
    t_count = count;
    if (tfs_use_ext)
    {
        if (extfs_format(tfs_ext_io, base, count, label))
            return -1;
        return extfs_attach(tfs_ext_io, base, count) ? -2 : 0;
    }
    MKFS_PARM opt = {.fmt = FM_FAT32 | FM_SFD, .n_fat = 2, .align = 0, .n_root = 0, .au_size = 0};
    if (f_mkfs("0:", &opt, t_work, sizeof(t_work)) != FR_OK)
        return -1;
    if (f_mount(&t_fs, "0:", 1) != FR_OK)
        return -2;
    char l[32];
    snprintf(l, sizeof(l), "0:%s", label);
    f_setlabel(l);
    return 0;
}

static void mkpath(const char *in, char *out, size_t sz)
{
    snprintf(out, sz, "0:%s%s", in[0] == '/' ? "" : "/", in);
}

int tfs_mkdir(const char *path)
{
    if (tfs_use_ext)
        return extfs_mkdir(path);
    char p[300];
    mkpath(path, p, sizeof(p));
    FRESULT fr = f_mkdir(p);
    return (fr == FR_OK || fr == FR_EXIST) ? 0 : -1;
}

int tfs_begin(const char *path)
{
    if (tfs_use_ext)
        return extfs_begin(path);
    char p[300];
    mkpath(path, p, sizeof(p));
    if (f_open(&t_fil, p, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK)
        return -1;
    t_open = 1;
    return 0;
}

int tfs_write(const void *buf, uint32_t n)
{
    if (tfs_use_ext)
        return extfs_write(buf, n);
    UINT bw;
    if (!t_open || f_write(&t_fil, buf, n, &bw) != FR_OK || bw != n)
        return -1;
    return 0;
}

int tfs_end(void)
{
    if (tfs_use_ext)
        return extfs_end();
    if (!t_open)
        return -1;
    t_open = 0;
    return f_close(&t_fil) == FR_OK ? 0 : -1;
}

int tfs_perm(const char *path, unsigned mode, unsigned uid, unsigned gid)
{
    return tfs_use_ext ? extfs_perm(path, mode, uid, gid) : 0;
}

int tfs_finish(void)
{
    if (tfs_use_ext)
        return extfs_finish();
    if (t_open)
        tfs_end();
    f_mount(NULL, "0:", 0);
    return 0;
}
