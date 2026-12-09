#ifndef ZBLK_H
#define ZBLK_H

#include <stdint.h>

#define ZBLK_INFO    0x5A01
#define ZBLK_RW      0x5A02
#define ZBLK_DETACH  0x5A03
#define ZBLK_ATTACH  0x5A04

#define ZBLK_KIND_DISK 0
#define ZBLK_KIND_CD   1

typedef struct {
    uint64_t sectors;
    uint32_t sector_size;
    uint32_t kind;
    int32_t  vol;
    char     mount[32];
    char     model[48];
} zblk_info_t;

typedef struct {
    uint64_t lba;
    uint32_t count;
    uint32_t write;
    void    *buf;
} zblk_rw_t;

#endif
