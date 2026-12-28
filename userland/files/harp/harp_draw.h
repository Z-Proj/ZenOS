/**
 * 
 * @file : harp_draw.h
 * @brief : Harp renderer interface - primitives, icons and compositor.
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
#pragma once
#include <stdint.h>
#include "harp_wm.h"
#include "libfont.h"

typedef struct {
    int w, h;
    uint32_t *px;
} img_t;

typedef enum {
    ROUND_NONE   = 0x00,
    ROUND_TOP    = 0x03,
    ROUND_BOTTOM = 0x0C,
    ROUND_ALL    = 0x0F,
} round_corners_t;

#define DTILE   32
#define MAX_DTX 128
#define MAX_DTY 96

extern uint8_t dirty[MAX_DTY][MAX_DTX];
extern int dtx_count, dty_count;
extern int dirty_full;

#define BLUR_SCALE 4

void draw_init(uint32_t *backbuf, uint32_t *bgbuf, uint32_t *bgblur, font_face_t *font);
void dirty_mark(int x, int y, int w, int h);
void dirty_all(void);

void damage_rect(int x, int y, int w, int h);
void damage_all(void);
int  damage_pending(void);
void compose_pending(void);

void draw_set_clip(int x, int y, int w, int h);
void draw_reset_clip(void);
void draw_push_clip(int x, int y, int w, int h, int save[4]);
void draw_pop_clip(const int save[4]);
int  clip_hit(int x, int y, int w, int h);
void draw_set_alpha(uint32_t a);
uint32_t draw_get_alpha(void);

void bb_rect_a(int x, int y, int w, int h, uint32_t argb);
void bb_rrect_a(int x, int y, int w, int h, int r, uint32_t argb, round_corners_t corners);
void bb_rrect_backdrop(int x, int y, int w, int h, int r);
void bb_rrect_ring(int x, int y, int w, int h, int r, uint32_t argb);
void bb_shadow(int x, int y, int w, int h, int r, int blur, int dy, uint32_t alpha);
void bb_circle_a(float cx, float cy, float rad, uint32_t argb);
void bb_ring_a(float cx, float cy, float rad, float thick, uint32_t argb);
void bb_line_a(float x0, float y0, float x1, float y1, float thick, uint32_t argb);

void bb_text_at(int x, int baseline, int size, uint32_t rgb, const char *str);
int  text_w_sz(const char *str, int size);
int  text_baseline(int box_y, int box_h, int size);
void fit_text(char *dst, size_t dst_sz, const char *src, int max_w, int size);

img_t *img_load_png(const char *path, int tw, int th);
void img_free(img_t *im);
void img_blit(const img_t *im, int x, int y, int size, uint32_t alpha);
void img_shadow(const img_t *im, int x, int y, int size, int dx, int dy, int blur, uint32_t alpha);
void img_blit_mask(const img_t *im, int x, int y, int size, uint32_t rgb, uint32_t alpha);
void draw_zicon(const char *name, int x, int y, int size, uint32_t rgb, uint32_t alpha);

void draw_window_t(const window_t *w, int focused);
void draw_dash(void);
const uint32_t *draw_wallpaper(void);
void present_scaled(uint32_t *fb_addr, uint32_t pitch, int scale_q8, int alpha);
extern int cursor_kind;
void push_to_fb(uint32_t *fb_addr, uint32_t ptr_x, uint32_t ptr_y, uint32_t pitch);
void draw_set_other_icons(img_t *power, img_t *restart, img_t *network, img_t *start);
img_t *draw_icon_power(void);
img_t *draw_icon_restart(void);
img_t *draw_icon_network(void);
img_t *draw_icon_start(void);
