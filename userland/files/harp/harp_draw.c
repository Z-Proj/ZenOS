/**
 * 
 * @file : harp_draw.c
 * @brief : Harp renderer - anti-aliased primitives, shadows, icons, windows, dock and compositor.
 * 
 * MIT License
 * 
 * Copyright (c) 2026 Rishies2010
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * 
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 * 
 * @author : Rishies2010
 * @copyright (c) 2026
 * 
 */
#include <string.h>
#include "zicon.h"
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <sys/time.h>

#include "harp_draw.h"
#include "harp_wm.h"
#include "harp_anim.h"
#include "harp_menu.h"
#include "stb_image.h"
#include "harp_desktop.h"
#include "harp_ctx.h"

#define TITLE_FONT   14
#define BTN_R        12
#define MAX_DMG       8

#define C_TITLEBAR   0x14161A
#define C_TITLEBAR_F 0x1E2127
#define C_TITLE_DIM  0x70757D
#define C_TITLE_ACT  0xE6E8EB
#define C_PANEL      0x0C0D10
#define C_WHITE      0xFFFFFF

static uint32_t    *s_backbuf;
static uint32_t    *s_bgbuf;
static uint32_t    *s_bgblur;
static font_face_t *s_font;
static int          cx0, cy0, cx1, cy1;
static uint32_t     s_galpha = 255;
static img_t       *s_ic_power, *s_ic_restart, *s_ic_network, *s_ic_start;

uint8_t dirty[MAX_DTY][MAX_DTX];
int     dtx_count, dty_count;
int     dirty_full = 1;

typedef struct { int x, y, w, h; } rect_t;
static rect_t dmg[MAX_DMG];
static int    dmg_n = 0;

void dirty_mark(int x, int y, int w, int h)
{
    if (dirty_full || w <= 0 || h <= 0) return;
    int tx0 = x / DTILE; if (tx0 < 0) tx0 = 0;
    int ty0 = y / DTILE; if (ty0 < 0) ty0 = 0;
    int tx1 = (x + w - 1) / DTILE; if (tx1 >= dtx_count) tx1 = dtx_count - 1;
    int ty1 = (y + h - 1) / DTILE; if (ty1 >= dty_count) ty1 = dty_count - 1;
    for (int ty = ty0; ty <= ty1; ty++)
        for (int tx = tx0; tx <= tx1; tx++)
            dirty[ty][tx] = 1;
}

void dirty_all(void) { dirty_full = 1; }

const uint32_t *draw_wallpaper(void) { return s_bgbuf; }

void draw_init(uint32_t *backbuf, uint32_t *bgbuf, uint32_t *bgblur, font_face_t *font)
{
    s_backbuf = backbuf;
    s_bgbuf   = bgbuf;
    s_bgblur  = bgblur;
    s_font    = font;
    dtx_count = ((int)SCR_W + DTILE - 1) / DTILE;
    if (dtx_count > MAX_DTX) dtx_count = MAX_DTX;
    dty_count = ((int)SCR_H + DTILE - 1) / DTILE;
    if (dty_count > MAX_DTY) dty_count = MAX_DTY;
    draw_reset_clip();
}

void draw_set_other_icons(img_t *power, img_t *restart, img_t *network, img_t *start)
{
    s_ic_power = power; s_ic_restart = restart; s_ic_network = network; s_ic_start = start;
}
img_t *draw_icon_power(void)   { return s_ic_power; }
img_t *draw_icon_restart(void) { return s_ic_restart; }
img_t *draw_icon_network(void) { return s_ic_network; }
img_t *draw_icon_start(void)   { return s_ic_start; }

void draw_reset_clip(void) { cx0 = 0; cy0 = 0; cx1 = (int)SCR_W; cy1 = (int)SCR_H; }

void draw_set_clip(int x, int y, int w, int h)
{
    cx0 = x < 0 ? 0 : x;
    cy0 = y < 0 ? 0 : y;
    cx1 = x + w > (int)SCR_W ? (int)SCR_W : x + w;
    cy1 = y + h > (int)SCR_H ? (int)SCR_H : y + h;
    if (cx1 < cx0) cx1 = cx0;
    if (cy1 < cy0) cy1 = cy0;
}

void draw_push_clip(int x, int y, int w, int h, int save[4])
{
    save[0] = cx0; save[1] = cy0; save[2] = cx1; save[3] = cy1;
    int nx0 = x > cx0 ? x : cx0;
    int ny0 = y > cy0 ? y : cy0;
    int nx1 = x + w < cx1 ? x + w : cx1;
    int ny1 = y + h < cy1 ? y + h : cy1;
    if (nx1 < nx0) nx1 = nx0;
    if (ny1 < ny0) ny1 = ny0;
    cx0 = nx0; cy0 = ny0; cx1 = nx1; cy1 = ny1;
}

void draw_pop_clip(const int save[4]) { cx0 = save[0]; cy0 = save[1]; cx1 = save[2]; cy1 = save[3]; }

int clip_hit(int x, int y, int w, int h)
{
    return x < cx1 && x + w > cx0 && y < cy1 && y + h > cy0;
}

void draw_set_alpha(uint32_t a) { s_galpha = a > 255 ? 255 : a; }
uint32_t draw_get_alpha(void)   { return s_galpha; }

static inline uint32_t blend_rgb(uint32_t dst, uint32_t rgb, uint32_t a)
{
    if (a == 0) return dst;
    if (a >= 255) return 0xFF000000u | (rgb & 0xFFFFFFu);
    uint32_t ia = 255 - a;
    uint32_t rb = ((dst & 0x00FF00FFu) * ia + (rgb & 0x00FF00FFu) * a + 0x00800080u);
    uint32_t g  = ((dst & 0x0000FF00u) * ia + (rgb & 0x0000FF00u) * a + 0x00008000u);
    rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    g  = ((g  + ((g  >> 8) & 0x0000FF00u)) >> 8) & 0x0000FF00u;
    return 0xFF000000u | rb | g;
}

static inline uint32_t eff_alpha(uint32_t a)
{
    if (s_galpha >= 255) return a;
    return (a * s_galpha + 127) / 255;
}

static inline void put_a(int x, int y, uint32_t rgb, uint32_t a)
{
    if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return;
    uint32_t *p = &s_backbuf[y * SCR_W + x];
    *p = blend_rgb(*p, rgb, a);
}

static uint8_t *cov_tab[48];

static const uint8_t *cov_for(int r)
{
    if (r < 1) r = 1;
    if (r > 47) r = 47;
    if (cov_tab[r]) return cov_tab[r];
    uint8_t *t = (uint8_t *)malloc((size_t)r * r);
    if (!t) return NULL;
    for (int j = 0; j < r; j++) {
        for (int i = 0; i < r; i++) {
            float dx = (float)r - (float)i - 0.5f;
            float dy = (float)r - (float)j - 0.5f;
            float d = sqrtf(dx * dx + dy * dy);
            float c = (float)r - d + 0.5f;
            if (c < 0.0f) c = 0.0f;
            if (c > 1.0f) c = 1.0f;
            t[j * r + i] = (uint8_t)(c * 255.0f + 0.5f);
        }
    }
    cov_tab[r] = t;
    return t;
}

void bb_rect_a(int x, int y, int w, int h, uint32_t argb)
{
    uint32_t a = eff_alpha(argb >> 24);
    uint32_t rgb = argb & 0xFFFFFFu;
    int x0 = x < cx0 ? cx0 : x;
    int y0 = y < cy0 ? cy0 : y;
    int x1 = x + w > cx1 ? cx1 : x + w;
    int y1 = y + h > cy1 ? cy1 : y + h;
    if (x0 >= x1 || y0 >= y1 || a == 0) return;
    for (int row = y0; row < y1; row++) {
        uint32_t *d = s_backbuf + row * SCR_W;
        if (a >= 255) { for (int i = x0; i < x1; i++) d[i] = 0xFF000000u | rgb; }
        else          { for (int i = x0; i < x1; i++) d[i] = blend_rgb(d[i], rgb, a); }
    }
}

typedef int (*src_fn)(int px, int py, uint32_t *out);

static void rrect_core(int x, int y, int w, int h, int r, uint32_t rgb, uint32_t a8,
                       round_corners_t corners, int use_backdrop)
{
    if (w <= 0 || h <= 0) return;
    if (!clip_hit(x, y, w, h)) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (corners == ROUND_NONE) r = 0;
    const uint8_t *lut = r > 0 ? cov_for(r) : NULL;
    if (r > 0 && !lut) r = 0;
    int y0 = y < cy0 ? cy0 : y;
    int y1 = y + h > cy1 ? cy1 : y + h;
    int x0 = x < cx0 ? cx0 : x;
    int x1 = x + w > cx1 ? cx1 : x + w;
    for (int py = y0; py < y1; py++) {
        int ry = py - y;
        int band = 0, j = 0;
        if (r > 0 && ry < r) { band = 1; j = ry; }
        else if (r > 0 && ry >= h - r) { band = 2; j = h - 1 - ry; }
        int tl = (band == 1 && (corners & 0x01)), tr = (band == 1 && (corners & 0x02));
        int bl = (band == 2 && (corners & 0x04)), br = (band == 2 && (corners & 0x08));
        int left_round = tl || bl, right_round = tr || br;
        uint32_t *d = s_backbuf + py * SCR_W;
        const uint32_t *bd = use_backdrop ? s_bgblur + (py / BLUR_SCALE) * ((SCR_W + BLUR_SCALE - 1) / BLUR_SCALE) : NULL;
        for (int px = x0; px < x1; px++) {
            int rx = px - x;
            uint32_t c = 255;
            if (left_round && rx < r) c = lut[j * r + rx];
            else if (right_round && rx >= w - r) c = lut[j * r + (w - 1 - rx)];
            if (c == 0) continue;
            uint32_t a = a8 == 255 ? c : (a8 * c + 127) / 255;
            a = eff_alpha(a);
            if (a == 0) continue;
            uint32_t col = bd ? bd[px / BLUR_SCALE] : rgb;
            d[px] = blend_rgb(d[px], col, a);
        }
    }
}

void bb_rrect_a(int x, int y, int w, int h, int r, uint32_t argb, round_corners_t corners)
{
    rrect_core(x, y, w, h, r, argb & 0xFFFFFFu, argb >> 24, corners, 0);
}

void bb_rrect_backdrop(int x, int y, int w, int h, int r)
{
    if (!s_bgblur) return;
    rrect_core(x, y, w, h, r, 0, 255, ROUND_ALL, 1);
}

void bb_rrect_ring(int x, int y, int w, int h, int r, uint32_t argb)
{
    if (w < 4 || h < 4) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    uint32_t a8 = argb >> 24;
    uint32_t rgb = argb & 0xFFFFFFu;
    const uint8_t *outer = cov_for(r < 1 ? 1 : r);
    const uint8_t *inner = r > 1 ? cov_for(r - 1) : NULL;
    if (!outer) return;
    if (!clip_hit(x, y, w, h)) return;
    int y0 = y < cy0 ? cy0 : y;
    int y1 = y + h > cy1 ? cy1 : y + h;
    int x0 = x < cx0 ? cx0 : x;
    int x1 = x + w > cx1 ? cx1 : x + w;
    for (int py = y0; py < y1; py++) {
        int ry = py - y;
        int band = 0, j = 0;
        if (ry < r) { band = 1; j = ry; }
        else if (ry >= h - r) { band = 2; j = h - 1 - ry; }
        for (int px = x0; px < x1; px++) {
            int rx = px - x;
            int cxn = rx < r ? rx : (rx >= w - r ? w - 1 - rx : -1);
            uint32_t co = 255, ci = 0;
            if (band && cxn >= 0) {
                co = outer[j * r + cxn];
                if (inner && j >= 1 && cxn >= 1) ci = inner[(j - 1) * (r - 1) + (cxn - 1)];
                else if (!inner) ci = 0;
            } else {
                int edge = (ry == 0 || ry == h - 1 || rx == 0 || rx == w - 1);
                ci = edge ? 0 : 255;
            }
            if (band && cxn >= 0 && !inner) {
                int edge = (ry == 0 || ry == h - 1 || rx == 0 || rx == w - 1);
                ci = edge ? 0 : 255;
            }
            if (co <= ci) continue;
            uint32_t a = ((co - ci) * a8 + 127) / 255;
            a = eff_alpha(a);
            if (a) put_a(px, py, rgb, a);
        }
    }
}

static float smooth01(float s)
{
    if (s < 0.0f) s = 0.0f;
    if (s > 1.0f) s = 1.0f;
    return s * s * (3.0f - 2.0f * s);
}

#define SH_MAXDIM 2400
static uint16_t sh_px[SH_MAXDIM];
static uint16_t sh_py[SH_MAXDIM];

void bb_shadow(int x, int y, int w, int h, int r, int blur, int dy, uint32_t alpha)
{
    if (w <= 0 || h <= 0 || blur < 1 || alpha == 0) return;
    int ox = x - blur, oy = y - blur + dy;
    int ow = w + blur * 2, oh = h + blur * 2;
    if (ow > SH_MAXDIM || oh > SH_MAXDIM) return;
    if (!clip_hit(ox, oy, ow, oh)) return;
    float inv = 1.0f / (2.0f * (float)blur);
    for (int i = 0; i < ow; i++) {
        float t = (float)(ox + i - x);
        float a = smooth01((t + (float)blur) * inv) - smooth01((t - (float)w + (float)blur) * inv);
        if (a < 0.0f) a = 0.0f;
        sh_px[i] = (uint16_t)(a * 256.0f);
    }
    for (int j = 0; j < oh; j++) {
        float t = (float)(oy + j - (y + dy));
        float a = smooth01((t + (float)blur) * inv) - smooth01((t - (float)h + (float)blur) * inv);
        if (a < 0.0f) a = 0.0f;
        sh_py[j] = (uint16_t)(a * 256.0f);
    }
    int y0 = oy < cy0 ? cy0 : oy;
    int y1 = oy + oh > cy1 ? cy1 : oy + oh;
    int x0 = ox < cx0 ? cx0 : ox;
    int x1 = ox + ow > cx1 ? cx1 : ox + ow;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    const uint8_t *lut = r > 0 ? cov_for(r) : NULL;
    for (int py = y0; py < y1; py++) {
        uint32_t vy = sh_py[py - oy];
        if (!vy) continue;
        int in_y = py - y;
        int skip_a = x, skip_b = x + w;
        if (in_y < 0 || in_y >= h) { skip_a = skip_b = 0; }
        else if (in_y < r || in_y >= h - r) { skip_a = x + r; skip_b = x + w - r; }
        int cj = -1;
        if (lut && in_y >= 0 && in_y < h) cj = in_y < r ? in_y : (in_y >= h - r ? h - 1 - in_y : -1);
        uint32_t *d = s_backbuf + py * SCR_W;
        for (int px = x0; px < x1; px++) {
            if (px >= skip_a && px < skip_b) { px = skip_b - 1; continue; }
            uint32_t vx = sh_px[px - ox];
            if (!vx) continue;
            uint32_t a = (alpha * ((vx * vy) >> 8)) >> 8;
            if (cj >= 0 && px >= x && px < x + w) {
                int rx = px - x;
                int ci = rx < r ? rx : (rx >= w - r ? w - 1 - rx : -1);
                if (ci >= 0) a = (a * (255u - lut[cj * r + ci]) + 127) / 255;
            }
            a = eff_alpha(a);
            if (a) d[px] = blend_rgb(d[px], 0x000000u, a);
        }
    }
}

void bb_circle_a(float cx, float cy, float rad, uint32_t argb)
{
    uint32_t a8 = argb >> 24, rgb = argb & 0xFFFFFFu;
    int bx0 = (int)floorf(cx - rad - 1), bx1 = (int)ceilf(cx + rad + 1);
    int by0 = (int)floorf(cy - rad - 1), by1 = (int)ceilf(cy + rad + 1);
    for (int py = by0; py <= by1; py++) {
        if (py < cy0 || py >= cy1) continue;
        for (int px = bx0; px <= bx1; px++) {
            if (px < cx0 || px >= cx1) continue;
            float dx = (float)px + 0.5f - cx, dy = (float)py + 0.5f - cy;
            float c = rad - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (c <= 0.0f) continue;
            if (c > 1.0f) c = 1.0f;
            uint32_t a = eff_alpha((uint32_t)(c * (float)a8 + 0.5f));
            if (a) put_a(px, py, rgb, a);
        }
    }
}

void bb_ring_a(float cx, float cy, float rad, float thick, uint32_t argb)
{
    uint32_t a8 = argb >> 24, rgb = argb & 0xFFFFFFu;
    float ro = rad, ri = rad - thick;
    int bx0 = (int)floorf(cx - ro - 1), bx1 = (int)ceilf(cx + ro + 1);
    int by0 = (int)floorf(cy - ro - 1), by1 = (int)ceilf(cy + ro + 1);
    for (int py = by0; py <= by1; py++) {
        if (py < cy0 || py >= cy1) continue;
        for (int px = bx0; px <= bx1; px++) {
            if (px < cx0 || px >= cx1) continue;
            float dx = (float)px + 0.5f - cx, dy = (float)py + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float co = ro - d + 0.5f, ci = d - ri + 0.5f;
            float c = co < ci ? co : ci;
            if (c <= 0.0f) continue;
            if (c > 1.0f) c = 1.0f;
            uint32_t a = eff_alpha((uint32_t)(c * (float)a8 + 0.5f));
            if (a) put_a(px, py, rgb, a);
        }
    }
}

void bb_line_a(float x0, float y0, float x1, float y1, float thick, uint32_t argb)
{
    uint32_t a8 = argb >> 24, rgb = argb & 0xFFFFFFu;
    float hw = thick * 0.5f;
    float minx = x0 < x1 ? x0 : x1, maxx = x0 > x1 ? x0 : x1;
    float miny = y0 < y1 ? y0 : y1, maxy = y0 > y1 ? y0 : y1;
    int bx0 = (int)floorf(minx - hw - 1), bx1 = (int)ceilf(maxx + hw + 1);
    int by0 = (int)floorf(miny - hw - 1), by1 = (int)ceilf(maxy + hw + 1);
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    for (int py = by0; py <= by1; py++) {
        if (py < cy0 || py >= cy1) continue;
        for (int px = bx0; px <= bx1; px++) {
            if (px < cx0 || px >= cx1) continue;
            float fx = (float)px + 0.5f - x0, fy = (float)py + 0.5f - y0;
            float t = len2 > 0.0f ? (fx * vx + fy * vy) / len2 : 0.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float dx = fx - vx * t, dy = fy - vy * t;
            float c = hw - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (c <= 0.0f) continue;
            if (c > 1.0f) c = 1.0f;
            uint32_t a = eff_alpha((uint32_t)(c * (float)a8 + 0.5f));
            if (a) put_a(px, py, rgb, a);
        }
    }
}

static uint32_t s_txt_tmp[1024 * 64];

static void text_raw(uint32_t *buf, int bw, int bh, int x, int baseline, int size, uint32_t rgb, const char *s)
{
    font_draw(s_font, buf, bw, bh, x, baseline, size, rgb & 0xFFFFFFu, 0, s);
}

int text_w_sz(const char *str, int size)
{
    if (!str || !*str) return 0;
    return font_measure(s_font, size, str);
}

int text_baseline(int box_y, int box_h, int size)
{
    return box_y + (box_h + (size * 7) / 10) / 2;
}

void bb_text_at(int x, int baseline, int size, uint32_t rgb, const char *str)
{
    if (!str || !*str || !s_font) return;
    int tw = font_measure(s_font, size, str);
    int bx = x - 2, by = baseline - size - 2, bw = tw + 6, bh = size + size / 2 + 8;
    if (!clip_hit(bx, by, bw, bh)) return;
    if (s_galpha < 255) {
        int sx = x + tw / 2, sy = baseline - size / 3;
        if (sx >= 0 && sx < (int)SCR_W && sy >= 0 && sy < (int)SCR_H) {
            uint32_t under = s_backbuf[sy * SCR_W + sx];
            rgb = blend_rgb(under, rgb, s_galpha) & 0xFFFFFFu;
        }
    }
    if (bx >= cx0 && by >= cy0 && bx + bw <= cx1 && by + bh <= cy1) {
        text_raw(s_backbuf, (int)SCR_W, (int)SCR_H, x, baseline, size, rgb, str);
        return;
    }
    int tx0 = bx < 0 ? 0 : bx, ty0 = by < 0 ? 0 : by;
    int tx1 = bx + bw > (int)SCR_W ? (int)SCR_W : bx + bw;
    int ty1 = by + bh > (int)SCR_H ? (int)SCR_H : by + bh;
    int tw2 = tx1 - tx0, th2 = ty1 - ty0;
    if (tw2 <= 0 || th2 <= 0) return;
    if (tw2 > 1024 || th2 > 64) return;
    for (int row = 0; row < th2; row++)
        memcpy(s_txt_tmp + row * tw2, s_backbuf + (ty0 + row) * SCR_W + tx0, (size_t)tw2 * 4);
    text_raw(s_txt_tmp, tw2, th2, x - tx0, baseline - ty0, size, rgb, str);
    int ix0 = tx0 > cx0 ? tx0 : cx0, iy0 = ty0 > cy0 ? ty0 : cy0;
    int ix1 = tx1 < cx1 ? tx1 : cx1, iy1 = ty1 < cy1 ? ty1 : cy1;
    for (int py = iy0; py < iy1; py++)
        for (int px = ix0; px < ix1; px++)
            s_backbuf[py * SCR_W + px] = s_txt_tmp[(py - ty0) * tw2 + (px - tx0)];
}

void fit_text(char *dst, size_t dst_sz, const char *src, int max_w, int size)
{
    if (!dst || dst_sz == 0) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = strlen(src);
    if (n >= dst_sz) n = dst_sz - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
    if (text_w_sz(dst, size) <= max_w) return;
    while (n > 1 && text_w_sz(dst, size) + text_w_sz("..", size) > max_w) dst[--n] = 0;
    if (n + 3 < dst_sz) { dst[n] = '.'; dst[n + 1] = '.'; dst[n + 2] = 0; }
}

img_t *img_load_png(const char *path, int tw, int th)
{
    int iw = 0, ih = 0, comp = 0;
    uint8_t *rgba = stbi_load(path, &iw, &ih, &comp, 4);
    if (!rgba || iw <= 0 || ih <= 0) { if (rgba) stbi_image_free(rgba); return NULL; }
    img_t *im = (img_t *)malloc(sizeof(*im));
    uint32_t *px = (uint32_t *)malloc((size_t)tw * th * 4);
    if (!im || !px) { free(im); free(px); stbi_image_free(rgba); return NULL; }
    for (int dy = 0; dy < th; dy++) {
        int sy0 = dy * ih / th, sy1 = (dy + 1) * ih / th;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int dx = 0; dx < tw; dx++) {
            int sx0 = dx * iw / tw, sx1 = (dx + 1) * iw / tw;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            uint32_t ar = 0, ag = 0, ab = 0, aa = 0, cnt = 0;
            for (int sy = sy0; sy < sy1 && sy < ih; sy++) {
                const uint8_t *row = rgba + ((size_t)sy * iw) * 4;
                for (int sx = sx0; sx < sx1 && sx < iw; sx++) {
                    const uint8_t *p = row + sx * 4;
                    uint32_t a = p[3];
                    ar += p[0] * a; ag += p[1] * a; ab += p[2] * a; aa += a; cnt++;
                }
            }
            if (!cnt) cnt = 1;
            uint32_t a = aa / cnt;
            uint32_t r = (ar / cnt) / 255, g = (ag / cnt) / 255, b = (ab / cnt) / 255;
            px[dy * tw + dx] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    stbi_image_free(rgba);
    im->w = tw; im->h = th; im->px = px;
    return im;
}

void img_free(img_t *im)
{
    if (!im) return;
    free(im->px);
    free(im);
}

static inline uint32_t lerp4(uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11, uint32_t fx, uint32_t fy, int sh)
{
    uint32_t a = ((p00 >> sh) & 0xFF) * (256 - fx) + ((p10 >> sh) & 0xFF) * fx;
    uint32_t b = ((p01 >> sh) & 0xFF) * (256 - fx) + ((p11 >> sh) & 0xFF) * fx;
    return ((a >> 8) * (256 - fy) + (b >> 8) * fy) >> 8;
}

static inline uint32_t img_sample(const img_t *im, int dx, int dy, int size)
{
    if (size == im->w && size == im->h) return im->px[dy * im->w + dx];
    int fxp = ((dx * 2 + 1) * im->w * 128) / size - 128;
    int fyp = ((dy * 2 + 1) * im->h * 128) / size - 128;
    if (fxp < 0) fxp = 0;
    if (fyp < 0) fyp = 0;
    int x0 = fxp >> 8, y0 = fyp >> 8;
    uint32_t fx = (uint32_t)(fxp & 255), fy = (uint32_t)(fyp & 255);
    int x1 = x0 + 1 < im->w ? x0 + 1 : im->w - 1;
    int y1 = y0 + 1 < im->h ? y0 + 1 : im->h - 1;
    if (x0 >= im->w) x0 = im->w - 1;
    if (y0 >= im->h) y0 = im->h - 1;
    uint32_t p00 = im->px[y0 * im->w + x0], p10 = im->px[y0 * im->w + x1];
    uint32_t p01 = im->px[y1 * im->w + x0], p11 = im->px[y1 * im->w + x1];
    return (lerp4(p00, p10, p01, p11, fx, fy, 24) << 24) | (lerp4(p00, p10, p01, p11, fx, fy, 16) << 16) |
           (lerp4(p00, p10, p01, p11, fx, fy, 8) << 8) | lerp4(p00, p10, p01, p11, fx, fy, 0);
}

void img_blit(const img_t *im, int x, int y, int size, uint32_t alpha)
{
    if (!im || size <= 0) return;
    alpha = eff_alpha(alpha);
    if (!clip_hit(x, y, size, size)) return;
    int y0 = y < cy0 ? cy0 : y, y1 = y + size > cy1 ? cy1 : y + size;
    int x0 = x < cx0 ? cx0 : x, x1 = x + size > cx1 ? cx1 : x + size;
    for (int py = y0; py < y1; py++) {
        uint32_t *d = s_backbuf + py * SCR_W;
        for (int px = x0; px < x1; px++) {
            uint32_t s = img_sample(im, px - x, py - y, size);
            uint32_t sa = s >> 24;
            if (!sa) continue;
            if (alpha < 255) {
                uint32_t rb = ((s & 0x00FF00FFu) * alpha + 0x00800080u) >> 8 & 0x00FF00FFu;
                uint32_t g  = ((s & 0x0000FF00u) * alpha + 0x00008000u) >> 8 & 0x0000FF00u;
                sa = (sa * alpha + 127) / 255;
                s = (sa << 24) | rb | g;
            }
            if (sa >= 255) { d[px] = 0xFF000000u | (s & 0xFFFFFFu); continue; }
            uint32_t dst = d[px], ia = 255 - sa;
            uint32_t rb = ((dst & 0x00FF00FFu) * ia + 0x00800080u);
            uint32_t g  = ((dst & 0x0000FF00u) * ia + 0x00008000u);
            rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
            g  = ((g  + ((g  >> 8) & 0x0000FF00u)) >> 8) & 0x0000FF00u;
            uint32_t orb = (rb + (s & 0x00FF00FFu)) & 0x00FF00FFu;
            uint32_t og  = (g  + (s & 0x0000FF00u)) & 0x0000FF00u;
            d[px] = 0xFF000000u | orb | og;
        }
    }
}

void img_blit_mask(const img_t *im, int x, int y, int size, uint32_t rgb, uint32_t alpha)
{
    if (!im || size <= 0) return;
    alpha = eff_alpha(alpha);
    if (!clip_hit(x, y, size, size)) return;
    int y0 = y < cy0 ? cy0 : y, y1 = y + size > cy1 ? cy1 : y + size;
    int x0 = x < cx0 ? cx0 : x, x1 = x + size > cx1 ? cx1 : x + size;
    for (int py = y0; py < y1; py++) {
        uint32_t *d = s_backbuf + py * SCR_W;
        for (int px = x0; px < x1; px++) {
            uint32_t s = img_sample(im, px - x, py - y, size);
            uint32_t a = ((s >> 24) * alpha + 127) / 255;
            if (a) d[px] = blend_rgb(d[px], rgb, a);
        }
    }
}

void draw_zicon(const char *name, int x, int y, int size, uint32_t rgb, uint32_t alpha)
{
    const zicon_t *ic = zicon_get(name, size, ZICON_DEFAULT);
    if (!ic)
        return;
    img_t view = { ic->w, ic->h, ic->px };
    img_blit_mask(&view, x, y, size, rgb, alpha);
}

#define ISH_MAX 128
static uint8_t ish_a[ISH_MAX * ISH_MAX];
static uint8_t ish_b[ISH_MAX * ISH_MAX];

static void ish_pass(const uint8_t *src, uint8_t *dst, int n, int r, int vertical)
{
    int win = r * 2 + 1;
    for (int k = 0; k < n; k++) {
        for (int i = 0; i < n; i++) {
            int sum = 0;
            for (int d = -r; d <= r; d++) {
                int j = i + d;
                if (j < 0 || j >= n) continue;
                sum += vertical ? src[j * n + k] : src[k * n + j];
            }
            uint8_t v = (uint8_t)(sum / win);
            if (vertical) dst[i * n + k] = v; else dst[k * n + i] = v;
        }
    }
}

void img_shadow(const img_t *im, int x, int y, int size, int dx, int dy, int blur, uint32_t alpha)
{
    if (!im || size <= 0 || blur < 1) return;
    int pad = blur + 1;
    int n = size + pad * 2;
    if (n > ISH_MAX) return;
    int ox = x + dx - pad, oy = y + dy - pad;
    if (!clip_hit(ox, oy, n, n)) return;
    memset(ish_a, 0, (size_t)n * n);
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++)
            ish_a[(j + pad) * n + (i + pad)] = (uint8_t)(img_sample(im, i, j, size) >> 24);
    int r = blur / 2;
    if (r < 1) r = 1;
    ish_pass(ish_a, ish_b, n, r, 0);
    ish_pass(ish_b, ish_a, n, r, 1);
    ish_pass(ish_a, ish_b, n, r, 0);
    ish_pass(ish_b, ish_a, n, r, 1);
    int y0 = oy < cy0 ? cy0 : oy, y1 = oy + n > cy1 ? cy1 : oy + n;
    int x0 = ox < cx0 ? cx0 : ox, x1 = ox + n > cx1 ? cx1 : ox + n;
    for (int py = y0; py < y1; py++) {
        uint32_t *d = s_backbuf + py * SCR_W;
        for (int px = x0; px < x1; px++) {
            uint32_t m = ish_a[(py - oy) * n + (px - ox)];
            if (!m) continue;
            uint32_t a = eff_alpha((alpha * m + 127) / 255);
            if (a) d[px] = blend_rgb(d[px], 0x000000u, a);
        }
    }
}

static inline int text_len_px(const char *s, int size) { return text_w_sz(s, size); }

void draw_window_t(const window_t *w, int focused)
{
    int fx = w->x + w->ax, fy = w->y + w->ay;
    int fw = w->w, fh = w->h + TITLEBAR_H;
    if (fw <= 0 || w->h <= 0) return;
    if (!clip_hit(fx - SHADOW_WIN, fy - SHADOW_WIN, fw + SHADOW_WIN * 2, fh + SHADOW_WIN * 2 + 12)) return;
    bb_shadow(fx, fy, fw, fh, WIN_R, SHADOW_WIN, focused ? 9 : 6, focused ? 170 : 105);
    uint32_t under_l[WIN_R * WIN_R], under_r[WIN_R * WIN_R];
    int by = fy + TITLEBAR_H + w->h - WIN_R;
    for (int j = 0; j < WIN_R; j++)
        for (int i = 0; i < WIN_R; i++) {
            int ly = by + j, lx = fx + i, rx = fx + fw - 1 - i;
            under_l[j * WIN_R + i] = (ly >= 0 && ly < (int)SCR_H && lx >= 0 && lx < (int)SCR_W) ? s_backbuf[ly * SCR_W + lx] : 0;
            under_r[j * WIN_R + i] = (ly >= 0 && ly < (int)SCR_H && rx >= 0 && rx < (int)SCR_W) ? s_backbuf[ly * SCR_W + rx] : 0;
        }
    uint32_t tcol = focused ? C_TITLEBAR_F : C_TITLEBAR;
    bb_rrect_a(fx, fy, fw, TITLEBAR_H + WIN_R, WIN_R, 0xFF000000u | tcol, ROUND_TOP);
    int cy_top = fy + TITLEBAR_H, cy_bot = fy + TITLEBAR_H + w->h;
    int py0 = cy_top < cy0 ? cy0 : cy_top, py1 = cy_bot > cy1 ? cy1 : cy_bot;
    int px0 = fx < cx0 ? cx0 : fx, px1 = fx + fw > cx1 ? cx1 : fx + fw;
    if (px0 < px1 && py0 < py1) {
        if (w->shmbuf) {
            const uint32_t *src = (const uint32_t *)w->shmbuf + (size_t)w->read_index * (size_t)w->w * (size_t)w->h;
            for (int py = py0; py < py1; py++)
                memcpy(s_backbuf + py * SCR_W + px0, src + (size_t)(py - cy_top) * w->w + (px0 - fx), (size_t)(px1 - px0) * 4);
        } else {
            for (int py = py0; py < py1; py++)
                for (int px = px0; px < px1; px++) s_backbuf[py * SCR_W + px] = 0xFF0D0D0Du;
        }
    }
    const uint8_t *lut = cov_for(WIN_R);
    if (lut) {
        for (int j = 0; j < WIN_R; j++)
            for (int i = 0; i < WIN_R; i++) {
                uint32_t c = lut[(WIN_R - 1 - j) * WIN_R + i];
                if (c == 255) continue;
                int ly = by + j;
                if (ly < cy0 || ly >= cy1) continue;
                int lx = fx + i, rx = fx + fw - 1 - i;
                if (lx >= cx0 && lx < cx1) {
                    uint32_t cur = s_backbuf[ly * SCR_W + lx];
                    s_backbuf[ly * SCR_W + lx] = blend_rgb(under_l[j * WIN_R + i], cur, c);
                }
                if (rx >= cx0 && rx < cx1) {
                    uint32_t cur = s_backbuf[ly * SCR_W + rx];
                    s_backbuf[ly * SCR_W + rx] = blend_rgb(under_r[j * WIN_R + i], cur, c);
                }
            }
    }
    bb_rect_a(fx + WIN_R, fy, fw - WIN_R * 2, 1, 0x1CFFFFFFu);
    bb_rrect_ring(fx, fy, fw, fh, WIN_R, 0x22FFFFFFu);
    char lbl[48];
    fit_text(lbl, sizeof(lbl), w->title, fw - 120, TITLE_FONT);
    int tw = text_w_sz(lbl, TITLE_FONT);
    int lx = fx + (fw - tw) / 2;
    if (lx < fx + 14) lx = fx + 14;
    bb_text_at(lx, text_baseline(fy, TITLEBAR_H, TITLE_FONT), TITLE_FONT, focused ? C_TITLE_ACT : C_TITLE_DIM, lbl);
    int bcx = fx + fw - 5 - 7 - 3, bcy = fy + TITLEBAR_H / 2;
    bb_circle_a((float)bcx, (float)bcy, 8.0f, focused ? 0xFFE5484Du : 0xFF4A3033u);
    if (focused) {
        bb_line_a(bcx - 3.0f, bcy - 3.0f, bcx + 3.0f, bcy + 3.0f, 1.6f, 0xE0FFFFFFu);
        bb_line_a(bcx - 3.0f, bcy + 3.0f, bcx + 3.0f, bcy - 3.0f, 1.6f, 0xE0FFFFFFu);
    }
    int mcx = bcx - 22;
    bb_circle_a((float)mcx, (float)bcy, 8.0f, focused ? 0xFFF5A524u : 0xFF4A4333u);
    if (focused) bb_line_a(mcx - 3.0f, (float)bcy, mcx + 3.0f, (float)bcy, 1.6f, 0xE0FFFFFFu);
}

static void dash_panel(int x, int y, int w, int h)
{
    bb_shadow(x, y, w, h, DASH_R, 14, 6, 120);
    bb_rrect_backdrop(x, y, w, h, DASH_R);
    bb_rrect_a(x, y, w, h, DASH_R, 0x96000000u | C_PANEL, ROUND_ALL);
    bb_rrect_ring(x, y, w, h, DASH_R, 0x26FFFFFFu);
}

static int running_for_app(int app)
{
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].active && app_for_title(windows[i].title) == app) return 1;
    return 0;
}

static void draw_text_tile(int x, int y, int size, uint32_t color, const char *label, const char *symbol)
{
    int r = size * 9 / 40 + 2;
    bb_shadow(x + 1, y + 2, size - 2, size - 2, r, 4, 2, 80);
    bb_rrect_a(x, y, size, size, r, 0xFF000000u | (color & 0xFFFFFF), ROUND_ALL);
    bb_rrect_a(x, y, size, size / 2, r, 0x1CFFFFFFu, ROUND_TOP);
    bb_rrect_ring(x, y, size, size, r, 0x30FFFFFFu);
    if (symbol && symbol[0]) {
        int isz = size >= 50 ? 32 : 24;
        draw_zicon(symbol, x + (size - isz) / 2, y + (size - isz) / 2, isz, 0xFFFFFF, 255);
        return;
    }
    char lbl[4];
    strncpy(lbl, label, 3);
    lbl[3] = 0;
    int fs = 14;
    int ltw = text_w_sz(lbl, fs);
    while (lbl[1] && ltw > size - 6) { lbl[strlen(lbl) - 1] = 0; ltw = text_w_sz(lbl, fs); }
    bb_text_at(x + (size - ltw) / 2, text_baseline(y, size, fs), fs, 0xFFFFFF, lbl);
}

static void draw_plus_glyph(int x, int y, int sz)
{
    int r = sz * 9 / 40 + 2;
    bb_rrect_a(x, y, sz, sz, r, 0xE0202328u, ROUND_ALL);
    bb_rrect_ring(x, y, sz, sz, r, 0x30FFFFFFu);
    int isz = sz >= 50 ? 32 : 24;
    draw_zicon("camera", x + (sz - isz) / 2, y + (sz - isz) / 2, isz, 0xFFFFFF, 255);
}

static void draw_start_glyph(int x, int y, int sz, float hover)
{
    int icon = sz + (int)(hover * 5.0f);
    int ix = x - (icon - sz) / 2, iy = y - (int)(hover * 4.0f) - (icon - sz) / 2;
    if (s_ic_start) {
        img_shadow(s_ic_start, ix, iy, icon, 1, 2, 6, 120);
        img_blit(s_ic_start, ix, iy, icon, 255);
        return;
    }
    int r = icon * 9 / 40 + 2;
    bb_rrect_a(ix, iy, icon, icon, r, 0xFF2F6FEDu, ROUND_ALL);
    int g = icon / 5, sp = 3, ox = ix + (icon - g * 2 - sp) / 2, oy = iy + (icon - g * 2 - sp) / 2;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++)
            bb_rrect_a(ox + i * (g + sp), oy + j * (g + sp), g, g, 3, 0xFFFFFFFFu, ROUND_ALL);
}

void draw_dash(void)
{
    int dt = dash_area_top();
    if (!clip_hit(0, dt - 14, (int)SCR_W, DASH_H + DASH_MARGIN + 40)) return;
    int x = 0, y = 0, w = 0;
    if (clock_dash_layout(&x, &y, &w)) {
        dash_panel(x, y, w, DASH_H);
        struct timeval tv;
        gettimeofday(&tv, NULL);
        int sec = (int)(tv.tv_sec % 86400);
        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", sec / 3600, (sec % 3600) / 60, sec % 60);
        int tw = text_w_sz(tbuf, 16);
        bb_text_at(x + (w - tw) / 2, text_baseline(y, DASH_H, 16), 16, 0xDADDE1, tbuf);
    }
    if (screenshot_dash_layout(&x, &y, &w)) {
        dash_panel(x, y, w, DASH_H);
        draw_plus_glyph(x + LAUNCH_PAD, y + (DASH_H - LAUNCH_ICON) / 2, LAUNCH_ICON);
    }
    if (launcher_dash_layout(&x, &y, &w)) {
        dash_panel(x, y, w, DASH_H);
        int ix = x + LAUNCH_PAD, iy = y + (DASH_H - LAUNCH_ICON) / 2;
        for (int k = 0; k < dock_count; k++) {
            int ai = dock_idx[k];
            launcher_app_t *app = &launcher_apps[ai];
            float hv = anim_hover_value(k);
            if (app->icon_dock) {
                int sz = LAUNCH_ICON + (int)(hv * 6.0f);
                int ox = ix - (sz - LAUNCH_ICON) / 2, oy = iy - (int)(hv * 5.0f) - (sz - LAUNCH_ICON) / 2;
                img_shadow((const img_t *)app->icon_dock, ox, oy, sz, 1, 2 + (int)(hv * 2.0f), 6, 120);
                img_blit((const img_t *)app->icon_dock, ox, oy, sz, 255);
            } else {
                int sz = LAUNCH_ICON;
                draw_text_tile(ix, iy - (int)(hv * 4.0f), sz, app->color, app->label, app->symbol);
            }
            if (running_for_app(ai))
                bb_circle_a(ix + LAUNCH_ICON / 2.0f, (float)(y + DASH_H - 4), 1.8f, 0xE6FFFFFFu);
            ix += LAUNCH_ICON + LAUNCH_GAP;
        }
    }
    int visible = 0;
    if (running_dash_layout(&x, &y, &w, &visible)) {
        dash_panel(x, y, w, DASH_H);
        int bx = x + DASH_PAD, shown = 0, top = z_top();
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if (!windows[i].active) continue;
            if (shown >= visible) break;
            if (bx + BTN_W > x + w - DASH_PAD) break;
            int is_top = (i == top && !windows[i].minimized);
            int by = y + (DASH_H - BTN_H) / 2;
            bb_rrect_a(bx, by, BTN_W, BTN_H, BTN_R, is_top ? 0x40FFFFFFu : 0x1AFFFFFFu, ROUND_ALL);
            if (is_top) bb_rrect_ring(bx, by, BTN_W, BTN_H, BTN_R, 0x30FFFFFFu);
            int ai = app_for_title(windows[i].title);
            int tx = bx + 10, avail = BTN_W - 20;
            if (ai >= 0 && launcher_apps[ai].icon_dock) {
                img_blit((const img_t *)launcher_apps[ai].icon_dock, bx + 6, by + (BTN_H - 24) / 2, 24, windows[i].minimized ? 150 : 255);
                tx = bx + 36;
                avail = BTN_W - 44;
            }
            char lbl[64];
            fit_text(lbl, sizeof(lbl), windows[i].title, avail, 13);
            bb_text_at(tx, text_baseline(by, BTN_H, 13), 13, is_top ? 0xF2F4F6 : 0x8C9199, lbl);
            bx += BTN_W + 6;
            shown++;
        }
    }
    if (start_dash_layout(&x, &y, &w)) {
        dash_panel(x, y, w, DASH_H);
        draw_start_glyph(x + LAUNCH_PAD, y + (DASH_H - LAUNCH_ICON) / 2, LAUNCH_ICON, anim_hover_value(MAX_LAUNCH_APPS));
    }
}

static void desktop_fill(void)
{
    int x0 = cx0, x1 = cx1;
    if (x0 >= x1) return;
    for (int y = cy0; y < cy1; y++) {
        if (s_bgbuf) memcpy(s_backbuf + y * SCR_W + x0, s_bgbuf + y * SCR_W + x0, (size_t)(x1 - x0) * 4);
        else for (int x = x0; x < x1; x++) s_backbuf[y * SCR_W + x] = 0xFF0E0E0Eu;
    }
}

void damage_all(void)
{
    dmg_n = 1;
    dmg[0].x = 0; dmg[0].y = 0; dmg[0].w = (int)SCR_W; dmg[0].h = (int)SCR_H;
}

static int rects_touch(const rect_t *a, const rect_t *b)
{
    return a->x <= b->x + b->w && b->x <= a->x + a->w && a->y <= b->y + b->h && b->y <= a->y + a->h;
}

static void rect_union(rect_t *a, const rect_t *b)
{
    int x0 = a->x < b->x ? a->x : b->x, y0 = a->y < b->y ? a->y : b->y;
    int x1 = a->x + a->w > b->x + b->w ? a->x + a->w : b->x + b->w;
    int y1 = a->y + a->h > b->y + b->h ? a->y + a->h : b->y + b->h;
    a->x = x0; a->y = y0; a->w = x1 - x0; a->h = y1 - y0;
}

void damage_rect(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    rect_t r;
    r.x = x < 0 ? 0 : x;
    r.y = y < 0 ? 0 : y;
    int x1 = x + w > (int)SCR_W ? (int)SCR_W : x + w;
    int y1 = y + h > (int)SCR_H ? (int)SCR_H : y + h;
    r.w = x1 - r.x; r.h = y1 - r.y;
    if (r.w <= 0 || r.h <= 0) return;
    for (int i = 0; i < dmg_n; i++) {
        if (rects_touch(&dmg[i], &r)) {
            rect_union(&dmg[i], &r);
            for (int j = 0; j < dmg_n; j++) {
                if (j == i) continue;
                if (rects_touch(&dmg[i], &dmg[j])) {
                    rect_union(&dmg[i], &dmg[j]);
                    dmg[j] = dmg[dmg_n - 1];
                    dmg_n--;
                    j = -1;
                    if (i >= dmg_n) i = dmg_n - 1;
                }
            }
            return;
        }
    }
    if (dmg_n == MAX_DMG) {
        for (int i = 1; i < dmg_n; i++) rect_union(&dmg[0], &dmg[i]);
        dmg_n = 1;
        rect_union(&dmg[0], &r);
        return;
    }
    dmg[dmg_n++] = r;
}

int damage_pending(void) { return dmg_n > 0; }

static void compose_rect(const rect_t *r)
{
    draw_set_clip(r->x, r->y, r->w, r->h);
    draw_set_alpha(255);
    desktop_fill();
    desktop_draw();
    draw_set_alpha(255);
    for (int i = 0; i < zcount; i++) {
        int idx = zstack[i];
        if (!window_visible(&windows[idx])) continue;
        draw_window_t(&windows[idx], idx == focused_win);
    }
    ghosts_draw();
    draw_set_alpha(255);
    menu_draw();
    draw_set_alpha(255);
    draw_dash();
    draw_set_alpha(255);
    ctx_draw();
    dirty_mark(r->x, r->y, r->w, r->h);
    draw_reset_clip();
}

void compose_pending(void)
{
    rect_t list[MAX_DMG];
    int n = dmg_n;
    memcpy(list, dmg, sizeof(rect_t) * (size_t)n);
    dmg_n = 0;
    for (int i = 0; i < n; i++) compose_rect(&list[i]);
}

#define CUR_W 12
#define CUR_H 19
static const uint8_t cursor_shape[CUR_H][CUR_W] = {
    {1,0,0,0,0,0,0,0,0,0,0,0},{1,1,0,0,0,0,0,0,0,0,0,0},{1,2,1,0,0,0,0,0,0,0,0,0},
    {1,2,2,1,0,0,0,0,0,0,0,0},{1,2,2,2,1,0,0,0,0,0,0,0},{1,2,2,2,2,1,0,0,0,0,0,0},
    {1,2,2,2,2,2,1,0,0,0,0,0},{1,2,2,2,2,2,2,1,0,0,0,0},{1,2,2,2,2,2,2,2,1,0,0,0},
    {1,2,2,2,2,2,2,2,2,1,0,0},{1,2,2,2,2,2,2,2,2,2,1,0},{1,2,2,2,2,2,2,1,1,1,1,1},
    {1,2,2,2,1,2,2,1,0,0,0,0},{1,2,2,1,0,1,2,2,1,0,0,0},{1,2,1,0,0,1,2,2,1,0,0,0},
    {1,1,0,0,0,0,1,2,2,1,0,0},{1,0,0,0,0,0,1,2,2,1,0,0},{0,0,0,0,0,0,0,1,2,1,0,0},
    {0,0,0,0,0,0,0,0,1,1,0,0},
};
int cursor_kind = 0;

typedef struct { int w, h, hx, hy; const uint8_t *px; } cursor_t;
static uint8_t cur_px[4][17 * 17];
static cursor_t cursors[5];
static int cursors_ready = 0;
static int prev_cur_x = -1000000, prev_cur_y = -1000000, prev_cur_w = CUR_W, prev_cur_h = CUR_H, prev_kind = 0;

static int cursor_inside(int kind, int x, int y, int w)
{
    int c = w / 2;
    if (kind == 1 || kind == 2) {
        int dx = x - c;
        int dy = y - 5;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx >= 4) return dy <= c - dx;
        return dy <= 1;
    }
    if (kind == 4) x = w - 1 - x;
    int a = (x - c) + (y - c), b = (x - c) - (y - c);
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    if (a >= 8) return b <= 2 * c - a;
    return b <= 2;
}

static void cursors_init(void)
{
    if (cursors_ready) return;
    cursors_ready = 1;
    static uint8_t arrow[CUR_W * CUR_H];
    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
            arrow[y * CUR_W + x] = cursor_shape[y][x];
    cursors[0] = (cursor_t){CUR_W, CUR_H, 0, 0, arrow};
    for (int k = 1; k <= 4; k++) {
        int w = (k == 1 || k == 2) ? 17 : 15;
        int h = k == 1 ? 11 : (k == 2 ? 17 : 15);
        if (k == 1) w = 17;
        if (k == 2) { w = 11; h = 17; }
        uint8_t *dst = cur_px[k - 1];
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                int in = 0;
                if (k == 1) in = cursor_inside(1, x, y, 17);
                else if (k == 2) in = cursor_inside(2, y, x, 17);
                else in = cursor_inside(k, x, y, 15);
                dst[y * w + x] = in ? 2 : 0;
            }
        }
        uint8_t out[17 * 17];
        memcpy(out, dst, sizeof(out));
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (dst[y * w + x]) continue;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && ny >= 0 && nx < w && ny < h && dst[ny * w + nx] == 2)
                            out[y * w + x] = 1;
                    }
            }
        memcpy(dst, out, sizeof(out));
        cursors[k] = (cursor_t){w, h, w / 2, h / 2, dst};
    }
}

static void cursor_stamp(uint32_t *fb_addr, int ox, int oy, const cursor_t *c, uint32_t pitch)
{
    for (int cy = 0; cy < c->h; cy++) {
        int fy = oy + cy;
        if (fy < 0 || (uint32_t)fy >= SCR_H) continue;
        for (int cx = 0; cx < c->w; cx++) {
            int fx = ox + cx;
            if (fx < 0 || (uint32_t)fx >= SCR_W) continue;
            uint8_t s = c->px[cy * c->w + cx];
            if (!s) continue;
            *((uint32_t *)((uint8_t *)fb_addr + fy * pitch) + fx) = (s == 1) ? 0xFF000000u : 0xFFFFFFFFu;
        }
    }
}

static void blit_region(uint32_t *fb_addr, uint32_t pitch, int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)SCR_W) w = (int)SCR_W - x;
    if (y + h > (int)SCR_H) h = (int)SCR_H - y;
    if (w <= 0 || h <= 0) return;
    for (int row = 0; row < h; row++) {
        int fy = y + row;
        memcpy((uint8_t *)fb_addr + fy * pitch + x * 4, s_backbuf + fy * SCR_W + x, (size_t)w * 4);
    }
}

static int dirty_overlaps_rect(int x, int y, int w, int h)
{
    if (dirty_full) return 1;
    int tx0 = x / DTILE; if (tx0 < 0) tx0 = 0;
    int ty0 = y / DTILE; if (ty0 < 0) ty0 = 0;
    int tx1 = (x + w - 1) / DTILE; if (tx1 >= dtx_count) tx1 = dtx_count - 1;
    int ty1 = (y + h - 1) / DTILE; if (ty1 >= dty_count) ty1 = dty_count - 1;
    for (int ty = ty0; ty <= ty1; ty++)
        for (int tx = tx0; tx <= tx1; tx++)
            if (dirty[ty][tx]) return 1;
    return 0;
}

void push_to_fb(uint32_t *fb_addr, uint32_t ptr_x, uint32_t ptr_y, uint32_t pitch)
{
    cursors_init();
    int kind = cursor_kind;
    if (kind < 0 || kind > 4) kind = 0;
    const cursor_t *cu = &cursors[kind];
    int ncx = (int)ptr_x - cu->hx, ncy = (int)ptr_y - cu->hy;
    int moved = (prev_cur_x != ncx || prev_cur_y != ncy || prev_kind != kind);
    int cursor_hit = dirty_overlaps_rect(ncx, ncy, cu->w, cu->h);
    if (dirty_full) {
        for (int y = 0; y < (int)SCR_H; y++)
            memcpy((uint8_t *)fb_addr + y * pitch, s_backbuf + y * SCR_W, (size_t)SCR_W * 4);
        dirty_full = 0;
        memset(dirty, 0, sizeof(dirty));
        prev_cur_x = ncx; prev_cur_y = ncy; prev_cur_w = cu->w; prev_cur_h = cu->h; prev_kind = kind;
        cursor_stamp(fb_addr, ncx, ncy, cu, pitch);
        return;
    }
    if (moved && prev_cur_x != -1000000) blit_region(fb_addr, pitch, prev_cur_x, prev_cur_y, prev_cur_w, prev_cur_h);
    for (int ty = 0; ty < dty_count; ty++) {
        for (int tx = 0; tx < dtx_count; tx++) {
            if (!dirty[ty][tx]) continue;
            dirty[ty][tx] = 0;
            int px = tx * DTILE, py = ty * DTILE;
            int pw = px + DTILE > (int)SCR_W ? (int)SCR_W - px : DTILE;
            int ph = py + DTILE > (int)SCR_H ? (int)SCR_H - py : DTILE;
            for (int row = 0; row < ph; row++) {
                int y = py + row;
                memcpy((uint8_t *)fb_addr + y * pitch + px * 4, s_backbuf + y * SCR_W + px, (size_t)pw * 4);
            }
        }
    }
    if (moved || prev_cur_x == -1000000 || cursor_hit) cursor_stamp(fb_addr, ncx, ncy, cu, pitch);
    prev_cur_x = ncx; prev_cur_y = ncy; prev_cur_w = cu->w; prev_cur_h = cu->h; prev_kind = kind;
}

void present_scaled(uint32_t *fb_addr, uint32_t pitch, int scale_q8, int alpha)
{
    int W = (int)SCR_W, H = (int)SCR_H;
    int dw = (W * scale_q8) >> 8, dh = (H * scale_q8) >> 8;
    if (dw < 2) dw = 2;
    if (dh < 2) dh = 2;
    int ox = (W - dw) / 2, oy = (H - dh) / 2;
    int sx0 = ox < 0 ? -ox : 0;
    int dx0 = ox < 0 ? 0 : ox;
    int cw = dw - sx0;
    if (dx0 + cw > W) cw = W - dx0;
    if (cw <= 0) return;
    uint16_t *xmap = (uint16_t *)malloc((size_t)cw * 2);
    if (!xmap) return;
    for (int x = 0; x < cw; x++) xmap[x] = (uint16_t)((sx0 + x) * W / dw);
    uint32_t a = alpha < 0 ? 0 : (alpha > 256 ? 256 : (uint32_t)alpha);
    for (int y = 0; y < H; y++) {
        uint32_t *row = (uint32_t *)((uint8_t *)fb_addr + y * pitch);
        if (y < oy || y >= oy + dh) { memset(row, 0, (size_t)W * 4); continue; }
        const uint32_t *src = s_backbuf + ((y - oy) * H / dh) * W;
        if (dx0 > 0) memset(row, 0, (size_t)dx0 * 4);
        for (int x = 0; x < cw; x++) {
            uint32_t p = src[xmap[x]];
            uint32_t rb = (((p & 0x00FF00FFu) * a) >> 8) & 0x00FF00FFu;
            uint32_t g = (((p & 0x0000FF00u) * a) >> 8) & 0x0000FF00u;
            row[dx0 + x] = 0xFF000000u | rb | g;
        }
        if (dx0 + cw < W) memset(row + dx0 + cw, 0, (size_t)(W - dx0 - cw) * 4);
    }
    free(xmap);
}
