/**
 * 
 * @file : harp_menu.c
 * @brief : Harp app menu - custom frosted panel with app grid, analog clock and power controls.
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
#include <stdio.h>
#include <math.h>
#include <sys/time.h>

#include "harp_menu.h"
#include "harp_draw.h"
#include "harp_anim.h"
#include "harp_wm.h"
#include "../../userlib.h"

#define MN_PAD     18
#define MN_COLS     3
#define MN_CELL_H  98
#define MN_ICON    54
#define MN_R       22
#define PI_F       3.14159265f

#define ST_CLOSED   0
#define ST_OPENING  1
#define ST_OPEN     2
#define ST_CLOSING  3

static int m_state = ST_CLOSED;
static uint32_t m_t0;
static float m_start_p = 0.0f;
static float m_p = 0.0f;
static int m_last_off = 0;
static float s_cur = 0.0f, s_tgt = 0.0f;
static int hover_cell = -1, hover_btn = 0;
static zen_powerinfo_t pinfo;
static uint32_t last_poll = 0;
static int have_power = 0;

typedef struct {
    int px, py, pw, ph;
    int lw;
    int gx, gy, gw, gh;
    int rx, rw;
    int clk_y, clk_h;
    int card_y, card_h;
} layout_t;

static void build_layout(layout_t *L, int yoff)
{
    int w = (int)SCR_W - 40;
    if (w > 780) w = 780;
    int bottom = dash_area_top() - 20;
    int h = bottom - 24;
    if (h > 500) h = 500;
    if (h < 300) h = 300;
    L->pw = w;
    L->ph = h;
    L->px = ((int)SCR_W - w) / 2;
    L->py = bottom - h + yoff;
    L->lw = w * 60 / 100;
    L->gx = L->px + MN_PAD;
    L->gy = L->py + MN_PAD + 30;
    L->gw = L->lw - MN_PAD * 2;
    L->gh = h - MN_PAD * 2 - 30;
    L->rx = L->px + L->lw + MN_PAD;
    L->rw = w - L->lw - MN_PAD * 2;
    int inner = h - MN_PAD * 2;
    L->clk_y = L->py + MN_PAD;
    L->clk_h = inner * 58 / 100;
    L->card_y = L->clk_y + L->clk_h + 10;
    L->card_h = inner - L->clk_h - 10;
}

static int slide_offset(void)
{
    layout_t L;
    build_layout(&L, 0);
    return (int)((1.0f - m_p) * (float)((int)SCR_H - L.py));
}

static float max_scroll(const layout_t *L)
{
    int rows = (launcher_app_count + MN_COLS - 1) / MN_COLS;
    float m = (float)(rows * MN_CELL_H - L->gh);
    return m < 0.0f ? 0.0f : m;
}

static void damage_menu(int yoff)
{
    layout_t L;
    build_layout(&L, yoff);
    damage_rect(L.px - 46, L.py - 36, L.pw + 92, L.ph + 84);
}

int menu_is_open(void) { return m_state == ST_OPENING || m_state == ST_OPEN; }
int menu_is_visible(void) { return m_state != ST_CLOSED; }

static void poll_power(uint32_t now)
{
    memset(&pinfo, 0, sizeof(pinfo));
    pinfo.percent = -1;
    have_power = (zen_powerinfo(&pinfo) == 0);
    last_poll = now;
}

void menu_open(void)
{
    if (menu_is_open()) return;
    m_start_p = m_p;
    m_t0 = anim_now();
    m_state = ST_OPENING;
    s_cur = s_tgt = 0.0f;
    hover_cell = -1;
    hover_btn = 0;
    poll_power(m_t0);
    damage_menu(slide_offset());
}

void menu_close(void)
{
    if (!menu_is_open()) return;
    m_start_p = m_p;
    m_t0 = anim_now();
    m_state = ST_CLOSING;
    damage_menu(slide_offset());
}

void menu_toggle(void)
{
    if (menu_is_open()) menu_close();
    else menu_open();
}

void menu_scroll_by(int notches)
{
    if (!menu_is_open()) return;
    layout_t L;
    build_layout(&L, 0);
    s_tgt -= (float)(notches * 48);
    float m = max_scroll(&L);
    if (s_tgt < 0.0f) s_tgt = 0.0f;
    if (s_tgt > m) s_tgt = m;
}

void menu_rect(int *x, int *y, int *w, int *h)
{
    layout_t L;
    build_layout(&L, slide_offset());
    *x = L.px; *y = L.py; *w = L.pw; *h = L.ph;
}

static int cell_at(const layout_t *L, int mx, int my)
{
    if (mx < L->gx || mx >= L->gx + L->gw || my < L->gy || my >= L->gy + L->gh) return -1;
    int cw = L->gw / MN_COLS;
    int col = (mx - L->gx) / cw;
    if (col >= MN_COLS) return -1;
    int row = (my - L->gy + (int)s_cur) / MN_CELL_H;
    int idx = row * MN_COLS + col;
    return idx < launcher_app_count ? idx : -1;
}

static int btn_x(const layout_t *L, int i)
{
    int col = L->rw / 4;
    return L->rx + col * i + col / 2 - 22;
}

static int btn_y(const layout_t *L)
{
    return L->card_y + L->card_h - 78;
}

static int btn_at(const layout_t *L, int mx, int my)
{
    int by = btn_y(L);
    if (my >= by && my < by + 44)
        for (int i = 0; i < 4; i++)
            if (mx >= btn_x(L, i) && mx < btn_x(L, i) + 44) return i + 1;
    return 0;
}

void menu_hover(int mx, int my)
{
    if (!menu_is_open()) return;
    layout_t L;
    build_layout(&L, slide_offset());
    int c = cell_at(&L, mx, my);
    int b = btn_at(&L, mx, my);
    if (c != hover_cell || b != hover_btn) {
        hover_cell = c;
        hover_btn = b;
        damage_menu(slide_offset());
    }
}

int menu_click(int mx, int my, int *app_idx)
{
    if (!menu_is_open()) return MENU_NONE;
    layout_t L;
    build_layout(&L, slide_offset());
    if (mx < L.px || mx >= L.px + L.pw || my < L.py || my >= L.py + L.ph) return MENU_OUTSIDE;
    int c = cell_at(&L, mx, my);
    if (c >= 0) { if (app_idx) *app_idx = c; return MENU_LAUNCH; }
    int b = btn_at(&L, mx, my);
    if (b == 1) return MENU_LOCK;
    if (b == 2) return MENU_LOGOUT;
    if (b == 3) return MENU_RESTART;
    if (b == 4) return MENU_SHUTDOWN;
    return MENU_INSIDE;
}

void menu_tick_second(void)
{
    if (!menu_is_visible()) return;
    layout_t L;
    build_layout(&L, slide_offset());
    damage_rect(L.rx - 4, L.clk_y - 4, L.rw + 8, L.clk_h + 8);
}

int menu_step(uint32_t now)
{
    int active = 0;
    if (m_state == ST_OPENING || m_state == ST_CLOSING) {
        float t = (float)(now - m_t0) / (float)ANIM_MENU_MS;
        float p;
        damage_menu(m_last_off);
        if (m_state == ST_OPENING) p = m_start_p + (1.0f - m_start_p) * ease_out_cubic(t);
        else p = m_start_p * (1.0f - ease_in_cubic(t));
        m_p = anim_clamp01(p);
        if (t >= 1.0f) {
            if (m_state == ST_OPENING) { m_state = ST_OPEN; m_p = 1.0f; }
            else { m_state = ST_CLOSED; m_p = 0.0f; }
        } else active = 1;
        m_last_off = slide_offset();
        damage_menu(m_last_off);
    }
    if (m_state == ST_OPEN) {
        if (now - last_poll > 3000) {
            poll_power(now);
            layout_t L;
            build_layout(&L, 0);
            damage_rect(L.rx, L.card_y, L.rw, L.card_h);
        }
        float d = s_tgt - s_cur;
        if (d > 0.5f || d < -0.5f) {
            s_cur += d * 0.28f;
            layout_t L;
            build_layout(&L, 0);
            damage_rect(L.gx - 8, L.gy - 4, L.gw + 16, L.gh + 8);
            active = 1;
        } else if (d != 0.0f) {
            s_cur = s_tgt;
            layout_t L;
            build_layout(&L, 0);
            damage_rect(L.gx - 8, L.gy - 4, L.gw + 16, L.gh + 8);
        }
    }
    return active;
}

static void draw_battery(int x, int y, int pct, int charging)
{
    bb_rrect_ring(x, y, 28, 14, 4, 0xB0FFFFFFu);
    bb_rrect_a(x + 28, y + 4, 3, 6, 1, 0xB0FFFFFFu, ROUND_ALL);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int fw = (22 * pct) / 100;
    uint32_t col = pct > 30 ? 0xFF3DD68Cu : (pct > 15 ? 0xFFF5A524u : 0xFFE5484Du);
    if (fw > 0) bb_rrect_a(x + 3, y + 3, fw, 8, 2, col, ROUND_ALL);
    if (charging) {
        bb_line_a(x + 15.0f, y + 2.0f, x + 11.0f, y + 8.0f, 1.6f, 0xFFFFFFFFu);
        bb_line_a(x + 11.0f, y + 8.0f, x + 16.0f, y + 8.0f, 1.6f, 0xFFFFFFFFu);
        bb_line_a(x + 16.0f, y + 8.0f, x + 12.0f, y + 13.0f, 1.6f, 0xFFFFFFFFu);
    }
}

static void draw_glyph_btn(int x, int y, const img_t *ic, int hover, int danger, int is_power)
{
    uint32_t fill = hover ? (danger ? 0x70E5484Du : 0x44FFFFFFu) : 0x24FFFFFFu;
    bb_shadow(x, y, 44, 44, 14, 8, 3, hover ? 110 : 70);
    bb_rrect_a(x, y, 44, 44, 14, fill, ROUND_ALL);
    bb_rrect_ring(x, y, 44, 44, 14, 0x30FFFFFFu);
    if (ic) {
        img_blit_mask(ic, x + 10, y + 10, 24, 0xFFFFFF, 255);
        return;
    }
    if (is_power < 0) return;
    float cx = x + 22.0f, cy = y + 22.0f;
    bb_ring_a(cx, cy, 9.0f, 2.0f, 0xFFFFFFFFu);
    if (is_power) bb_line_a(cx, cy - 11.0f, cx, cy - 2.0f, 2.2f, 0xFFFFFFFFu);
}

static void draw_clock_face(const layout_t *L)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int sec = (int)(tv.tv_sec % 86400);
    int hh = sec / 3600, mm = (sec % 3600) / 60, ss = sec % 60;
    int avail_h = L->clk_h - 46;
    int R = (L->rw < avail_h ? L->rw : avail_h) / 2 - 4;
    if (R > 84) R = 84;
    if (R < 30) R = 30;
    float cx = L->rx + L->rw * 0.5f, cy = L->clk_y + R + 6.0f;
    bb_circle_a(cx, cy, (float)R, 0x38000000u);
    bb_circle_a(cx, cy, (float)R, 0x18FFFFFFu);
    bb_ring_a(cx, cy, (float)R, 1.6f, 0x58FFFFFFu);
    for (int i = 0; i < 12; i++) {
        float a = (float)i * PI_F / 6.0f;
        float s = sinf(a), c = -cosf(a);
        int major = (i % 3) == 0;
        float r0 = (float)R - (major ? 12.0f : 8.0f), r1 = (float)R - 4.0f;
        bb_line_a(cx + s * r0, cy + c * r0, cx + s * r1, cy + c * r1, major ? 2.4f : 1.4f, major ? 0xE6FFFFFFu : 0x90FFFFFFu);
    }
    float ah = ((float)(hh % 12) + (float)mm / 60.0f) * PI_F / 6.0f;
    float am = ((float)mm + (float)ss / 60.0f) * PI_F / 30.0f;
    float as = (float)ss * PI_F / 30.0f;
    bb_line_a(cx, cy, cx + sinf(ah) * R * 0.5f, cy - cosf(ah) * R * 0.5f, 4.0f, 0xFFF2F4F6u);
    bb_line_a(cx, cy, cx + sinf(am) * R * 0.76f, cy - cosf(am) * R * 0.76f, 2.8f, 0xFFF2F4F6u);
    bb_line_a(cx - sinf(as) * R * 0.14f, cy + cosf(as) * R * 0.14f, cx + sinf(as) * R * 0.86f, cy - cosf(as) * R * 0.86f, 1.4f, 0xFFE5484Du);
    bb_circle_a(cx, cy, 4.2f, 0xFFE5484Du);
    bb_circle_a(cx, cy, 1.6f, 0xFF1A1C20u);
    char tb[24];
    snprintf(tb, sizeof(tb), "%02d:%02d:%02d", hh, mm, ss);
    int tw = text_w_sz(tb, 18);
    int ty = (int)(cy + R) + 10;
    bb_text_at((int)(cx - tw / 2), text_baseline(ty, 20, 18), 18, 0xF2F4F6, tb);
    static const char *dn[] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
    long days = (long)(tv.tv_sec / 86400);
    long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    static const char *mn[] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };
    char db[40];
    snprintf(db, sizeof(db), "%s, %02ld %s %ld", dn[days % 7], d, mn[m - 1], y);
    int dw = text_w_sz(db, 12);
    bb_text_at((int)(cx - dw / 2), text_baseline(ty + 22, 14, 12), 12, 0x9AA0A8, db);
}

static void draw_status_card(const layout_t *L)
{
    int x = L->rx, y = L->card_y, w = L->rw, h = L->card_h;
    bb_rrect_a(x, y, w, h, 16, 0x1CFFFFFFu, ROUND_ALL);
    bb_rrect_ring(x, y, w, h, 16, 0x22FFFFFFu);
    int net_up = have_power && (pinfo.flags & ZEN_POWER_NET);
    int ry = y + 14;
    const img_t *ni = draw_icon_network();
    if (ni) img_blit_mask(ni, x + 14, ry, 22, net_up ? 0x3DD68C : 0x8C9199, 255);
    else bb_circle_a(x + 25.0f, ry + 11.0f, 6.0f, net_up ? 0xFF3DD68Cu : 0xFF8C9199u);
    bb_text_at(x + 46, text_baseline(ry, 22, 14), 14, net_up ? 0xF2F4F6 : 0x9AA0A8, net_up ? "Online" : "Offline");
    int by = ry + 32;
    char buf[48];
    if (have_power && (pinfo.flags & ZEN_POWER_BATTERY) && pinfo.percent >= 0) {
        draw_battery(x + 16, by + 4, pinfo.percent, (pinfo.flags & ZEN_POWER_CHARGING) != 0);
        snprintf(buf, sizeof(buf), "%d%%%s", pinfo.percent,
                 (pinfo.flags & ZEN_POWER_CHARGING) ? "  Charging" : ((pinfo.flags & ZEN_POWER_AC) ? "  Plugged in" : ""));
    } else {
        bb_circle_a(x + 25.0f, by + 11.0f, 6.0f, 0xFFF5C542u);
        snprintf(buf, sizeof(buf), "AC power");
    }
    char fitb[48];
    int tx = (have_power && (pinfo.flags & ZEN_POWER_BATTERY) && pinfo.percent >= 0) ? 56 : 46;
    fit_text(fitb, sizeof(fitb), buf, w - tx - 16, 14);
    bb_text_at(x + tx, text_baseline(by, 22, 14), 14, 0xF2F4F6, fitb);
    static const char *names[4] = {"Lock", "Log out", "Restart", "Shut down"};
    int bty = btn_y(L);
    for (int i = 0; i < 4; i++) {
        int bx = btn_x(L, i);
        if (i < 2) {
            draw_glyph_btn(bx, bty, NULL, hover_btn == i + 1, 0, -1);
            draw_zicon(i ? "logout" : "lock", bx + 10, bty + 10, 24, 0xFFFFFF, 255);
        } else
            draw_glyph_btn(bx, bty, i == 3 ? draw_icon_power() : draw_icon_restart(), hover_btn == i + 1, i == 3, i == 3);
        int tw = text_w_sz(names[i], 12);
        bb_text_at(bx + 22 - tw / 2, text_baseline(bty + 48, 16, 12), 12, 0x9AA0A8, names[i]);
    }
}

static void draw_app_grid(const layout_t *L)
{
    int save[4];
    draw_push_clip(L->gx - 6, L->gy, L->gw + 12, L->gh, save);
    int cw = L->gw / MN_COLS;
    int sc = (int)s_cur;
    for (int i = 0; i < launcher_app_count; i++) {
        int col = i % MN_COLS, row = i / MN_COLS;
        int cx = L->gx + col * cw, cy = L->gy + row * MN_CELL_H - sc;
        if (cy + MN_CELL_H < L->gy || cy > L->gy + L->gh) continue;
        launcher_app_t *app = &launcher_apps[i];
        if (i == hover_cell) bb_rrect_a(cx + 2, cy + 2, cw - 4, MN_CELL_H - 4, 14, 0x2CFFFFFFu, ROUND_ALL);
        int ix = cx + (cw - MN_ICON) / 2, iy = cy + 10;
        if (app->icon_menu) {
            img_shadow((const img_t *)app->icon_menu, ix, iy, MN_ICON, 2, 4, 8, 130);
            img_blit((const img_t *)app->icon_menu, ix, iy, MN_ICON, 255);
        } else {
            int r = MN_ICON * 9 / 40 + 2;
            bb_shadow(ix + 2, iy + 3, MN_ICON - 4, MN_ICON - 4, r, 6, 3, 100);
            bb_rrect_a(ix, iy, MN_ICON, MN_ICON, r, 0xFF000000u | (app->color & 0xFFFFFF), ROUND_ALL);
            bb_rrect_a(ix, iy, MN_ICON, MN_ICON / 2, r, 0x1CFFFFFFu, ROUND_TOP);
            if (app->symbol[0]) {
                draw_zicon(app->symbol, ix + (MN_ICON - 32) / 2, iy + (MN_ICON - 32) / 2, 32, 0xFFFFFF, 255);
            } else {
                int lw = text_w_sz(app->label, 16);
                bb_text_at(ix + (MN_ICON - lw) / 2, text_baseline(iy, MN_ICON, 16), 16, 0xFFFFFF, app->label);
            }
        }
        char nm[40];
        fit_text(nm, sizeof(nm), app->name[0] ? app->name : app->label, cw - 10, 13);
        int nw = text_w_sz(nm, 13);
        bb_text_at(cx + (cw - nw) / 2, text_baseline(iy + MN_ICON + 6, 20, 13), 13, 0xE6E8EB, nm);
    }
    float ms = max_scroll(L);
    if (ms > 0.0f) {
        float frac = (float)L->gh / (float)L->gh + ms / (float)L->gh;
        int bh = (int)((float)L->gh / frac);
        if (bh < 24) bh = 24;
        int by = L->gy + (int)((float)(L->gh - bh) * (s_cur / ms));
        bb_rrect_a(L->gx + L->gw + 2, by, 4, bh, 2, 0x70FFFFFFu, ROUND_ALL);
    }
    draw_pop_clip(save);
}

void menu_draw(void)
{
    if (m_state == ST_CLOSED) return;
    layout_t L;
    build_layout(&L, slide_offset());
    if (!clip_hit(L.px - 46, L.py - 36, L.pw + 92, L.ph + 84)) return;
    float a = anim_clamp01(m_p * 1.5f);
    draw_set_alpha((uint32_t)(a * 255.0f));
    bb_shadow(L.px, L.py, L.pw, L.ph, MN_R, 30, 12, 150);
    bb_rrect_backdrop(L.px, L.py, L.pw, L.ph, MN_R);
    bb_rrect_a(L.px, L.py, L.pw, L.ph, MN_R, 0xA6101216u, ROUND_ALL);
    bb_rrect_ring(L.px, L.py, L.pw, L.ph, MN_R, 0x2EFFFFFFu);
    bb_rect_a(L.px + L.lw, L.py + MN_PAD, 1, L.ph - MN_PAD * 2, 0x22FFFFFFu);
    bb_text_at(L.gx + 6, text_baseline(L.py + MN_PAD, 22, 15), 15, 0xF2F4F6, "Apps");
    draw_app_grid(&L);
    draw_clock_face(&L);
    draw_status_card(&L);
    draw_set_alpha(255);
}
