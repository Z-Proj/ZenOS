#ifndef ZICON_H
#define ZICON_H

#include <stdint.h>
#include <stddef.h>

#define ZICON_PACK_PATH "/usr/share/icons/zenicons/icons.zpk"
#define ZICON_CONF_PATH "/sys/icons.conf"
#define ZICON_WHITE 0xFFFFFFFFu

typedef enum {
    ZICON_DEFAULT = -1,
    ZICON_LINE = 0,
    ZICON_SOLID = 1
} zicon_style_t;

typedef struct {
    int w;
    int h;
    int mask;
    uint32_t *px;
} zicon_t;

#ifdef __cplusplus
extern "C" {
#endif

int zicon_init(void);
void zicon_shutdown(void);
int zicon_ready(void);

void zicon_set_style(zicon_style_t style);
zicon_style_t zicon_get_style(void);
int zicon_save_style(zicon_style_t style);

int zicon_exists(const char *name);
const char *zicon_resolve(const char *name);
const zicon_t *zicon_get(const char *name, int size, zicon_style_t style);
zicon_t *zicon_load_png(const char *path);
void zicon_free(zicon_t *icon);

int zicon_count(void);
const char *zicon_name_at(int index);

#ifdef __cplusplus
}
#endif

static inline uint32_t zicon_mul8(uint32_t a, uint32_t b)
{
    uint32_t t = a * b + 128u;
    return (t + (t >> 8)) >> 8;
}

static inline uint32_t zicon_texel(const zicon_t *ic, int x, int y)
{
    if (x < 0)
        x = 0;
    else if (x >= ic->w)
        x = ic->w - 1;
    if (y < 0)
        y = 0;
    else if (y >= ic->h)
        y = ic->h - 1;
    return ic->px[y * ic->w + x];
}

static inline uint32_t zicon_sample(const zicon_t *ic, int fx, int fy)
{
    int x0 = fx >> 16;
    int y0 = fy >> 16;
    uint32_t tx = (uint32_t)(fx >> 8) & 0xFFu;
    uint32_t ty = (uint32_t)(fy >> 8) & 0xFFu;
    uint32_t p00 = zicon_texel(ic, x0, y0);
    uint32_t p10 = zicon_texel(ic, x0 + 1, y0);
    uint32_t p01 = zicon_texel(ic, x0, y0 + 1);
    uint32_t p11 = zicon_texel(ic, x0 + 1, y0 + 1);
    uint32_t w00 = (256u - tx) * (256u - ty);
    uint32_t w10 = tx * (256u - ty);
    uint32_t w01 = (256u - tx) * ty;
    uint32_t w11 = tx * ty;
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        uint32_t v = (((p00 >> sh) & 0xFFu) * w00 + ((p10 >> sh) & 0xFFu) * w10 +
                      ((p01 >> sh) & 0xFFu) * w01 + ((p11 >> sh) & 0xFFu) * w11) >> 16;
        out |= v << sh;
    }
    return out;
}

static inline void zicon_blit(uint32_t *dst, int dst_w, int dst_h, int dst_stride,
                              int x, int y, int w, int h,
                              const zicon_t *ic, uint32_t tint,
                              int cx, int cy, int cw, int ch)
{
    if (!dst || !ic || !ic->px || w <= 0 || h <= 0 || ic->w <= 0 || ic->h <= 0)
        return;

    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < cx)
        x0 = cx;
    if (y0 < cy)
        y0 = cy;
    if (x1 > cx + cw)
        x1 = cx + cw;
    if (y1 > cy + ch)
        y1 = cy + ch;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > dst_w)
        x1 = dst_w;
    if (y1 > dst_h)
        y1 = dst_h;
    if (x0 >= x1 || y0 >= y1)
        return;

    uint32_t ta = tint >> 24;
    uint32_t tr = (tint >> 16) & 0xFFu;
    uint32_t tg = (tint >> 8) & 0xFFu;
    uint32_t tb = tint & 0xFFu;
    int exact = (w == ic->w && h == ic->h);
    int64_t stepx = ((int64_t)ic->w << 16) / w;
    int64_t fx0 = ((int64_t)ic->w << 15) / w - 32768;

    for (int py = y0; py < y1; py++) {
        int fy = (int)((((int64_t)(py - y) << 16) + 32768) * ic->h / h - 32768);
        uint32_t *row = dst + (size_t)py * dst_stride;
        for (int px = x0; px < x1; px++) {
            uint32_t s;
            if (exact)
                s = ic->px[(py - y) * ic->w + (px - x)];
            else
                s = zicon_sample(ic, (int)(fx0 + (px - x) * stepx), fy);
            uint32_t sa = zicon_mul8(s >> 24, ta);
            if (!sa)
                continue;
            uint32_t sr = zicon_mul8((s >> 16) & 0xFFu, tr);
            uint32_t sg = zicon_mul8((s >> 8) & 0xFFu, tg);
            uint32_t sb = zicon_mul8(s & 0xFFu, tb);
            if (sa == 255u) {
                row[px] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
            } else {
                uint32_t d = row[px];
                uint32_t ia = 255u - sa;
                uint32_t r = (sr * sa + ((d >> 16) & 0xFFu) * ia + 127u) / 255u;
                uint32_t g = (sg * sa + ((d >> 8) & 0xFFu) * ia + 127u) / 255u;
                uint32_t b = (sb * sa + (d & 0xFFu) * ia + 127u) / 255u;
                row[px] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

#endif
