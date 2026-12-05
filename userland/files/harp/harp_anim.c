/**
 * 
 * @file : harp_anim.c
 * @brief : Harp animation engine - window slides, ghosts, dock hover and easing.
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
#include <stdlib.h>
#include <time.h>

#include "harp_anim.h"
#include "harp_draw.h"
#include "harp_menu.h"

typedef struct {
    int active;
    window_t win;
    uint32_t *buf;
    uint32_t t0;
} ghost_t;

static ghost_t ghosts[MAX_GHOSTS];
static float hv_cur[MAX_LAUNCH_APPS + 2];
static float hv_tgt[MAX_LAUNCH_APPS + 2];
static uint32_t last_step = 0;
static int s_active = 0;

uint32_t anim_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

float anim_clamp01(float t) { return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t); }

float ease_out_cubic(float t)
{
    t = anim_clamp01(t);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

float ease_in_cubic(float t)
{
    t = anim_clamp01(t);
    return t * t * t;
}

float ease_in_out(float t)
{
    t = anim_clamp01(t);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - ((-2.0f * t + 2.0f) * (-2.0f * t + 2.0f) * (-2.0f * t + 2.0f)) / 2.0f;
}

void anim_window_rect(const window_t *w, int *x, int *y, int *wd, int *ht)
{
    *x = w->x + w->ax - SHADOW_WIN - 2;
    *y = w->y + w->ay - SHADOW_WIN - 2;
    *wd = w->w + SHADOW_WIN * 2 + 4;
    *ht = w->h + TITLEBAR_H + SHADOW_WIN * 2 + 16;
}

static void damage_window(const window_t *w)
{
    int x, y, wd, ht;
    anim_window_rect(w, &x, &y, &wd, &ht);
    damage_rect(x, y, wd, ht);
}

static void window_offsets(window_t *w, uint32_t now)
{
    float t = (float)(now - w->anim_t0) / (float)ANIM_WIN_MS;
    float travel = (float)((int)SCR_W - w->x);
    if (w->anim_kind == ANIM_OPEN || w->anim_kind == ANIM_UNMIN) {
        w->ax = (int)(travel * (1.0f - ease_out_cubic(t)));
        w->ay = 0;
    } else if (w->anim_kind == ANIM_MIN) {
        w->ax = (int)(travel * ease_in_cubic(t));
        w->ay = 0;
    }
}

void anim_window_start(int idx, int kind)
{
    if (idx < 0 || idx >= MAX_WINDOWS) return;
    window_t *w = &windows[idx];
    damage_window(w);
    w->anim_kind = kind;
    w->anim_t0 = anim_now();
    window_offsets(w, w->anim_t0);
    damage_window(w);
}

void anim_ghost_spawn(const window_t *w)
{
    if (!w->active || w->minimized || w->w <= 0 || w->h <= 0) return;
    int slot = -1;
    for (int i = 0; i < MAX_GHOSTS; i++)
        if (!ghosts[i].active) { slot = i; break; }
    if (slot < 0) return;
    ghost_t *g = &ghosts[slot];
    memset(g, 0, sizeof(*g));
    size_t px = (size_t)w->w * (size_t)w->h;
    if (w->shmbuf) {
        g->buf = (uint32_t *)malloc(px * 4);
        if (g->buf) memcpy(g->buf, (const uint32_t *)w->shmbuf + (size_t)w->read_index * px, px * 4);
    }
    g->win = *w;
    g->win.shmbuf = (uint8_t *)g->buf;
    g->win.read_index = 0;
    g->win.evsock = NULL;
    g->win.ax = 0;
    g->win.ay = 0;
    g->win.anim_kind = ANIM_CLOSE;
    g->t0 = anim_now();
    g->active = 1;
    damage_window(&g->win);
}

void ghosts_draw(void)
{
    for (int i = 0; i < MAX_GHOSTS; i++) {
        if (!ghosts[i].active) continue;
        draw_window_t(&ghosts[i].win, 0);
    }
}

void anim_hover_target(int slot, int on)
{
    if (slot < 0 || slot >= MAX_LAUNCH_APPS + 2) return;
    hv_tgt[slot] = on ? 1.0f : 0.0f;
}

float anim_hover_value(int slot)
{
    if (slot < 0 || slot >= MAX_LAUNCH_APPS + 2) return 0.0f;
    return hv_cur[slot];
}

int anim_active(void) { return s_active; }

int anim_step(uint32_t now)
{
    int active = 0;
    uint32_t dt = last_step ? now - last_step : 16;
    if (dt > 100) dt = 100;
    last_step = now;

    for (int i = 0; i < MAX_WINDOWS; i++) {
        window_t *w = &windows[i];
        if (!w->active || !w->anim_kind) continue;
        damage_window(w);
        if (now - w->anim_t0 >= ANIM_WIN_MS) {
            int was = w->anim_kind;
            w->anim_kind = ANIM_NONE;
            w->ax = 0;
            w->ay = 0;
            (void)was;
        } else {
            window_offsets(w, now);
            active = 1;
        }
        damage_window(w);
    }

    for (int i = 0; i < MAX_GHOSTS; i++) {
        ghost_t *g = &ghosts[i];
        if (!g->active) continue;
        damage_window(&g->win);
        if (now - g->t0 >= ANIM_WIN_MS) {
            free(g->buf);
            g->buf = NULL;
            g->active = 0;
            continue;
        }
        float t = (float)(now - g->t0) / (float)ANIM_WIN_MS;
        g->win.ay = (int)((float)((int)SCR_H - g->win.y) * ease_in_cubic(t));
        damage_window(&g->win);
        active = 1;
    }

    int hv_changed = 0;
    float k = (float)dt / 90.0f;
    if (k > 1.0f) k = 1.0f;
    for (int i = 0; i < MAX_LAUNCH_APPS + 2; i++) {
        float d = hv_tgt[i] - hv_cur[i];
        if (d == 0.0f) continue;
        if (d < 0.01f && d > -0.01f) hv_cur[i] = hv_tgt[i];
        else hv_cur[i] += d * k;
        hv_changed = 1;
        if (hv_cur[i] != hv_tgt[i]) active = 1;
    }
    if (hv_changed) damage_rect(0, dash_area_top() - 20, (int)SCR_W, DASH_H + DASH_MARGIN + 28);

    if (menu_step(now)) active = 1;
    s_active = active;
    return active;
}
