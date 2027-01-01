#pragma once

#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <math.h>

#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_STANDARD_VARARGS
#include "nuklear.h"

#include "harp_api.h"
#include "libfont.h"
#include "zicon.h"
#include "nk_tip.h"

#define NK_FONT_SIZE 14
#define NK_BASELINE(top) ((top) + NK_FONT_SIZE)
#define NK_HARP_FADES 256
#define NK_HARP_FADE_MS 140

typedef struct
{
    short x, y, w, h;
    uint32_t from, to;
    uint32_t t0, frame;
} nk_harp_fade_t;

typedef struct
{
    harp_window_t *win;
    uint32_t *backbuf;
    font_face_t *font;
    int font_size;
    struct nk_user_font nk_font;
    struct nk_context ctx;
    int close_req;
    int backbuf_cleared;
    int scx, scy, scw, sch;
    int had_event;
    int first_frame;
    int force_redraw;
    int sync_countdown;
    int need_flush;
    uint32_t frame;
    int animating;
    nk_harp_fade_t fades[NK_HARP_FADES];
} nk_harp_t;

#ifdef ZUI_IMPL

static nk_harp_t *g_nh = NULL;

static inline uint32_t nk_harp_blend_px(uint32_t dst, uint32_t src)
{
    uint32_t a = src >> 24;
    if (a == 0)
        return dst;
    if (a == 255)
        return src;
    uint32_t sr = (src >> 16) & 0xFF, sg = (src >> 8) & 0xFF, sb = src & 0xFF;
    uint32_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
    uint32_t ia = 255 - a;
    return 0xFF000000 | (((sr * a + dr * ia) / 255) << 16) | (((sg * a + dg * ia) / 255) << 8) | ((sb * a + db * ia) / 255);
}

static float nk_harp_text_width(nk_handle handle, float height, const char *text, int len)
{
    (void)handle;
    nk_harp_t *nh = g_nh;
    if (!nh || !text || len <= 0)
        return 0;
    int sz = (int)height;
    if (sz < 8)
        sz = 8;
    char tmp[512];
    int copy = len < 511 ? len : 511;
    memcpy(tmp, text, copy);
    tmp[copy] = '\0';
    return (float)font_measure(nh->font, sz, tmp);
}

static void nk_harp_fill_rect(nk_harp_t *nh, int x, int y, int w, int h, uint32_t col)
{
    if (w <= 0 || h <= 0)
        return;
    int x1 = x < 0 ? 0 : x;
    int y1 = y < 0 ? 0 : y;
    int x2 = x + w > nh->win->w ? nh->win->w : x + w;
    int y2 = y + h > nh->win->h ? nh->win->h : y + h;
    if (x1 < nh->scx)
        x1 = nh->scx;
    if (y1 < nh->scy)
        y1 = nh->scy;
    if (x2 > nh->scx + nh->scw)
        x2 = nh->scx + nh->scw;
    if (y2 > nh->scy + nh->sch)
        y2 = nh->scy + nh->sch;
    if (x1 >= x2 || y1 >= y2)
        return;
    uint8_t a = (col >> 24) & 0xFF;
    for (int row = y1; row < y2; row++)
    {
        uint32_t *line = nh->backbuf + row * nh->win->w + x1;
        if (a == 255)
        {
            for (int i = 0; i < x2 - x1; i++)
                line[i] = col;
        }
        else
        {
            for (int i = 0; i < x2 - x1; i++)
                line[i] = nk_harp_blend_px(line[i], col);
        }
    }
}

static inline uint32_t nk_harp_cov(uint32_t col, float cov)
{
    if (cov <= 0.0f)
        return 0;
    if (cov >= 1.0f)
        return col;
    return (col & 0x00FFFFFFu) | ((uint32_t)((col >> 24) * cov + 0.5f) << 24);
}

static inline void nk_harp_plot(nk_harp_t *nh, int x, int y, uint32_t col, float cov)
{
    if (x < nh->scx || y < nh->scy || x >= nh->scx + nh->scw || y >= nh->scy + nh->sch)
        return;
    uint32_t src = nk_harp_cov(col, cov);
    uint32_t *d = nh->backbuf + y * nh->win->w + x;
    *d = nk_harp_blend_px(*d, src);
}

static inline float nk_harp_clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static inline int nk_harp_clamp_radius(int r, int w, int h)
{
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    return r < 0 ? 0 : r;
}

static inline float nk_harp_corner_cov(int px, int py, int w, int h, int r)
{
    if (px < 0 || py < 0 || px >= w || py >= h)
        return 0.0f;
    float fx = px + 0.5f, fy = py + 0.5f;
    float dx = fx < r ? r - fx : (fx > w - r ? fx - (w - r) : 0.0f);
    float dy = fy < r ? r - fy : (fy > h - r ? fy - (h - r) : 0.0f);
    if (dx <= 0.0f || dy <= 0.0f)
        return 1.0f;
    return nk_harp_clamp01(r + 0.5f - sqrtf(dx * dx + dy * dy));
}

static void nk_harp_rrect_row(nk_harp_t *nh, int x, int y, int w, int h, int r, int row, uint32_t col)
{
    if (r < 1 || (row >= r && row < h - r))
    {
        nk_harp_fill_rect(nh, x, y + row, w, 1, col);
        return;
    }
    for (int i = 0; i < r; i++)
    {
        float cov = nk_harp_corner_cov(i, row, w, h, r);
        nk_harp_plot(nh, x + i, y + row, col, cov);
        nk_harp_plot(nh, x + w - 1 - i, y + row, col, cov);
    }
    nk_harp_fill_rect(nh, x + r, y + row, w - r * 2, 1, col);
}

static void nk_harp_fill_rrect(nk_harp_t *nh, int x, int y, int w, int h, int r, uint32_t col)
{
    if (w <= 0 || h <= 0 || !(col >> 24))
        return;
    r = nk_harp_clamp_radius(r, w, h);
    for (int row = 0; row < h; row++)
        nk_harp_rrect_row(nh, x, y, w, h, r, row, col);
}

static void nk_harp_stroke_rrect(nk_harp_t *nh, int x, int y, int w, int h, int r, int t, uint32_t col)
{
    if (w <= 0 || h <= 0 || t <= 0 || !(col >> 24))
        return;
    r = nk_harp_clamp_radius(r, w, h);
    int ir = r > t ? r - t : 0;
    for (int row = 0; row < h; row++)
    {
        int edge = row < t || row >= h - t || row < r || row >= h - r;
        for (int i = 0; i < w; i++)
        {
            if (!edge && i == t && w > t * 2)
                i = w - t;
            float cov = nk_harp_corner_cov(i, row, w, h, r) -
                        nk_harp_corner_cov(i - t, row - t, w - t * 2, h - t * 2, ir);
            nk_harp_plot(nh, x + i, y + row, col, cov);
        }
    }
}

static void nk_harp_stroke_circle(nk_harp_t *nh, int x, int y, int w, int h, int t, uint32_t col)
{
    nk_harp_stroke_rrect(nh, x, y, w, h, (w < h ? w : h) / 2, t, col);
}

static void nk_harp_stroke_line(nk_harp_t *nh, int x0, int y0, int x1, int y1, int t, uint32_t col)
{
    float half = (t < 1 ? 1 : t) * 0.5f;
    float dx = (float)(x1 - x0), dy = (float)(y1 - y0);
    float len2 = dx * dx + dy * dy;
    int pad = (int)half + 1;
    int lx = (x0 < x1 ? x0 : x1) - pad, hx = (x0 > x1 ? x0 : x1) + pad;
    int ly = (y0 < y1 ? y0 : y1) - pad, hy = (y0 > y1 ? y0 : y1) + pad;
    if (lx < nh->scx)
        lx = nh->scx;
    if (ly < nh->scy)
        ly = nh->scy;
    if (hx >= nh->scx + nh->scw)
        hx = nh->scx + nh->scw - 1;
    if (hy >= nh->scy + nh->sch)
        hy = nh->scy + nh->sch - 1;
    for (int y = ly; y <= hy; y++)
        for (int x = lx; x <= hx; x++)
        {
            float u = len2 > 0.0f ? nk_harp_clamp01(((x - x0) * dx + (y - y0) * dy) / len2) : 0.0f;
            float ex = x - x0 - u * dx, ey = y - y0 - u * dy;
            nk_harp_plot(nh, x, y, col, nk_harp_clamp01(half + 0.5f - sqrtf(ex * ex + ey * ey)));
        }
}

static void nk_harp_fill_triangle(nk_harp_t *nh,
                                  int ax, int ay, int bx, int by, int cx, int cy, uint32_t col)
{
    int lx = ax < bx ? ax : bx, hx = ax > bx ? ax : bx;
    int ly = ay < by ? ay : by, hy = ay > by ? ay : by;
    lx = cx < lx ? cx : lx;
    hx = cx > hx ? cx : hx;
    ly = cy < ly ? cy : ly;
    hy = cy > hy ? cy : hy;
    for (int y = ly; y <= hy; y++)
        for (int x = lx; x <= hx; x++)
        {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                {
                    float px = x + (sx + 0.5f) / 4.0f, py = y + (sy + 0.5f) / 4.0f;
                    float e0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
                    float e1 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
                    float e2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
                    if ((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0))
                        hits++;
                }
            nk_harp_plot(nh, x, y, col, hits / 16.0f);
        }
}

static void nk_harp_draw_text(nk_harp_t *nh,
                              int x, int y, int w, int h,
                              const char *text, int len,
                              float font_height,
                              uint32_t fg, uint32_t bg)
{
    (void)w;
    (void)h;
    if (!text || len <= 0)
        return;
    int sz = (int)font_height;
    if (sz < 8)
        sz = 8;
    if (y + sz + 2 <= nh->scy || y >= nh->scy + nh->sch)
        return;
    char tmp[512];
    int copy = len < 511 ? len : 511;
    memcpy(tmp, text, copy);
    tmp[copy] = '\0';
    int avail = nh->scx + nh->scw - x;
    if (avail <= 0)
        return;
    while (tmp[0] && font_measure(nh->font, sz, tmp) > avail)
    {
        int n = (int)strlen(tmp);
        if (n <= 1)
        {
            tmp[0] = '\0';
            break;
        }
        tmp[n - 1] = '\0';
    }
    if (!tmp[0])
        return;
    font_draw(nh->font, nh->backbuf, nh->win->w, nh->win->h,
              x, y + sz, sz,
              fg | 0xFF000000, bg,
              tmp);
}

static void nk_harp_set_scissor(nk_harp_t *nh, int x, int y, int w, int h)
{
    if (x < 0)
    {
        w += x;
        x = 0;
    }
    if (y < 0)
    {
        h += y;
        y = 0;
    }
    if (x + w > nh->win->w)
        w = nh->win->w - x;
    if (y + h > nh->win->h)
        h = nh->win->h - y;
    if (w < 0)
        w = 0;
    if (h < 0)
        h = 0;
    nh->scx = x;
    nh->scy = y;
    nh->scw = w;
    nh->sch = h;
}

static inline uint32_t nk_color_to_u32(struct nk_color c)
{
    return ((uint32_t)c.a << 24) | ((uint32_t)c.r << 16) |
           ((uint32_t)c.g << 8) | (uint32_t)c.b;
}

static inline uint32_t nk_harp_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

static inline uint32_t nk_harp_mix(uint32_t a, uint32_t b, float t)
{
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8)
    {
        float ca = (float)((a >> sh) & 0xFF), cb = (float)((b >> sh) & 0xFF);
        out |= (uint32_t)(ca + (cb - ca) * t + 0.5f) << sh;
    }
    return out;
}

static uint32_t nk_harp_fade(nk_harp_t *nh, int x, int y, int w, int h, uint32_t col, uint32_t now)
{
    unsigned slot = ((unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^
                     (unsigned)w * 83492791u ^ (unsigned)h) % NK_HARP_FADES;
    nk_harp_fade_t *f = &nh->fades[slot];
    int same = f->x == x && f->y == y && f->w == w && f->h == h;
    if (same && f->frame == nh->frame)
        return col;
    if (!same || nh->frame - f->frame > 1)
    {
        *f = (nk_harp_fade_t){(short)x, (short)y, (short)w, (short)h, col, col,
                              now - NK_HARP_FADE_MS, nh->frame};
        return col;
    }
    f->frame = nh->frame;
    float t = nk_harp_clamp01((float)(now - f->t0) / NK_HARP_FADE_MS);
    float u = 1.0f - t;
    uint32_t cur = nk_harp_mix(f->from, f->to, 1.0f - u * u * u);
    if (col != f->to)
    {
        f->from = cur;
        f->to = col;
        f->t0 = now;
        t = 0.0f;
    }
    if (t < 1.0f && f->from != f->to)
        nh->animating = 1;
    return cur;
}

static void nk_harp_draw_tip(nk_harp_t *nh)
{
    if (!nk_tip_text[0])
        return;
    char lines[6][192];
    int count = 0, widest = 0;
    int max_w = nh->win->w - 28;
    const char *s = nk_tip_text;
    while (*s && count < 6)
    {
        int len = 0, brk = 0;
        char *line = lines[count];
        while (s[len] && s[len] != '\n')
        {
            line[len] = s[len];
            line[len + 1] = '\0';
            if (len > 0 && font_measure(nh->font, NK_FONT_SIZE, line) > max_w)
                break;
            if (s[len] == ' ')
                brk = len;
            len++;
        }
        if (s[len] && s[len] != '\n' && brk)
            len = brk;
        line[len] = '\0';
        int lw = font_measure(nh->font, NK_FONT_SIZE, line);
        if (lw > widest)
            widest = lw;
        count++;
        s += len;
        if (*s == ' ' || *s == '\n')
            s++;
    }

    int lh = NK_FONT_SIZE + 4;
    int w = widest + 20, h = count * lh + 10;
    int mx = (int)nh->ctx.input.mouse.pos.x, my = (int)nh->ctx.input.mouse.pos.y;
    int x = mx + 12, y = my + 18;
    if (x + w > nh->win->w - 4)
        x = nh->win->w - 4 - w;
    if (y + h > nh->win->h - 4)
        y = my - h - 8;
    if (x < 4)
        x = 4;
    if (y < 4)
        y = 4;

    nk_harp_set_scissor(nh, 0, 0, nh->win->w, nh->win->h);
    nk_harp_fill_rrect(nh, x, y, w, h, 8, 0xFF41454E);
    nk_harp_fill_rrect(nh, x + 1, y + 1, w - 2, h - 2, 7, 0xFF20232A);
    for (int i = 0; i < count; i++)
        nk_harp_draw_text(nh, x + 10, y + 5 + i * lh, w - 20, lh, lines[i], (int)strlen(lines[i]),
                          NK_FONT_SIZE, 0xFFE6E8EB, 0xFF20232A);
}

static void nk_harp_clip_paste(nk_handle unused, struct nk_text_edit *edit)
{
    static char text[16384];
    (void)unused;
    size_t n = harp_paste(text, sizeof(text));
    if (n)
        nk_textedit_paste(edit, text, (int)n);
}

static void nk_harp_clip_copy(nk_handle unused, const char *text, int len)
{
    (void)unused;
    if (len <= 0)
        return;
    char *copy = strndup(text, (size_t)len);
    if (copy)
        harp_copy(copy);
    free(copy);
}

static void nk_harp_render_ex(nk_harp_t *nh, int full_clear)
{
    nh->need_flush = 0;
    int need_raster = full_clear || nh->first_frame || nh->had_event || nh->force_redraw;
    nh->first_frame = 0;
    nh->force_redraw = 0;

    if (need_raster)
    {
        uint32_t now = nk_harp_now();
        nh->frame++;
        nh->animating = 0;
        if (full_clear)
        {
            memset(nh->backbuf, 0, (size_t)nh->win->w * nh->win->h * sizeof(uint32_t));
            nh->backbuf_cleared = 1;
        }
        nh->scx = 0;
        nh->scy = 0;
        nh->scw = nh->win->w;
        nh->sch = nh->win->h;

        const struct nk_command *cmd;
        nk_foreach(cmd, &nh->ctx)
        {
            switch (cmd->type)
            {
            case NK_COMMAND_NOP:
                break;

            case NK_COMMAND_SCISSOR:
            {
                const struct nk_command_scissor *s = (const struct nk_command_scissor *)cmd;
                nk_harp_set_scissor(nh, s->x, s->y, s->w, s->h);
            }
            break;

            case NK_COMMAND_LINE:
            {
                const struct nk_command_line *l = (const struct nk_command_line *)cmd;
                nk_harp_stroke_line(nh, l->begin.x, l->begin.y, l->end.x, l->end.y,
                                    l->line_thickness, nk_color_to_u32(l->color));
            }
            break;

            case NK_COMMAND_RECT:
            {
                const struct nk_command_rect *r = (const struct nk_command_rect *)cmd;
                nk_harp_stroke_rrect(nh, r->x, r->y, r->w, r->h, r->rounding,
                                     r->line_thickness, nk_color_to_u32(r->color));
            }
            break;

            case NK_COMMAND_RECT_FILLED:
            {
                const struct nk_command_rect_filled *r = (const struct nk_command_rect_filled *)cmd;
                uint32_t col = nk_color_to_u32(r->color);
                int widget = r->h >= 6 && r->h <= 56;
                if (widget)
                    col = nk_harp_fade(nh, r->x, r->y, r->w, r->h, col, now);
                int rad = r->rounding;
                if (!rad && r->w == r->h && r->w >= 8 && r->w <= 24)
                    rad = r->w / 3;
                nk_harp_fill_rrect(nh, r->x, r->y, r->w, r->h, rad, col);
            }
            break;

            case NK_COMMAND_RECT_MULTI_COLOR:
            {
                const struct nk_command_rect_multi_color *m = (const struct nk_command_rect_multi_color *)cmd;
                uint32_t tl = nk_color_to_u32(m->left), tr = nk_color_to_u32(m->top);
                uint32_t br = nk_color_to_u32(m->right), bl = nk_color_to_u32(m->bottom);
                for (int j = 0; j < m->h; j++)
                {
                    float v = m->h > 1 ? (float)j / (m->h - 1) : 0.0f;
                    uint32_t a = nk_harp_mix(tl, bl, v), b = nk_harp_mix(tr, br, v);
                    for (int i = 0; i < m->w; i++)
                        nk_harp_plot(nh, m->x + i, m->y + j,
                                     nk_harp_mix(a, b, m->w > 1 ? (float)i / (m->w - 1) : 0.0f), 1.0f);
                }
            }
            break;

            case NK_COMMAND_CIRCLE_FILLED:
            {
                const struct nk_command_circle_filled *c = (const struct nk_command_circle_filled *)cmd;
                nk_harp_fill_rrect(nh, c->x, c->y, c->w, c->h,
                                   (c->w < c->h ? c->w : c->h) / 2, nk_color_to_u32(c->color));
            }
            break;

            case NK_COMMAND_CIRCLE:
            {
                const struct nk_command_circle *c = (const struct nk_command_circle *)cmd;
                nk_harp_stroke_circle(nh, c->x, c->y, c->w, c->h,
                                      c->line_thickness, nk_color_to_u32(c->color));
            }
            break;

            case NK_COMMAND_TRIANGLE_FILLED:
            {
                const struct nk_command_triangle_filled *t = (const struct nk_command_triangle_filled *)cmd;
                nk_harp_fill_triangle(nh,
                                      t->a.x, t->a.y, t->b.x, t->b.y, t->c.x, t->c.y,
                                      nk_color_to_u32(t->color));
            }
            break;

            case NK_COMMAND_TRIANGLE:
            {
                const struct nk_command_triangle *t = (const struct nk_command_triangle *)cmd;
                uint32_t col = nk_color_to_u32(t->color);
                int th = t->line_thickness;
                nk_harp_stroke_line(nh, t->a.x, t->a.y, t->b.x, t->b.y, th, col);
                nk_harp_stroke_line(nh, t->b.x, t->b.y, t->c.x, t->c.y, th, col);
                nk_harp_stroke_line(nh, t->c.x, t->c.y, t->a.x, t->a.y, th, col);
            }
            break;

            case NK_COMMAND_IMAGE:
            {
                const struct nk_command_image *im = (const struct nk_command_image *)cmd;
                const zicon_t *ic = (const zicon_t *)im->img.handle.ptr;
                if (ic && ic->px)
                    zicon_blit(nh->backbuf, nh->win->w, nh->win->h, nh->win->w,
                               im->x, im->y, im->w, im->h, ic, nk_color_to_u32(im->col),
                               nh->scx, nh->scy, nh->scw, nh->sch);
            }
            break;

            case NK_COMMAND_TEXT:
            {
                const struct nk_command_text *t = (const struct nk_command_text *)cmd;
                nk_harp_draw_text(nh, t->x, t->y, t->w, t->h,
                                  t->string, t->length, t->height,
                                  nk_color_to_u32(t->foreground),
                                  nk_color_to_u32(t->background));
            }
            break;

            default:
                break;
            }
        }
        nk_harp_draw_tip(nh);
        nh->sync_countdown = 2;
        if (nh->animating)
            nh->force_redraw = 1;
    }

    nk_clear(&nh->ctx);

    if (nh->sync_countdown > 0)
    {
        memcpy(nh->win->buf, nh->backbuf, (size_t)nh->win->w * nh->win->h * sizeof(uint32_t));
        nh->sync_countdown--;
        nh->need_flush = 1;
    }
}

void nk_harp_flush(nk_harp_t *nh)
{
    if (nh->need_flush)
        harp_flush(nh->win);
}

void nk_harp_render(nk_harp_t *nh)
{
    nk_harp_render_ex(nh, 0);
}

void nk_harp_render_full(nk_harp_t *nh)
{
    nk_harp_render_ex(nh, 1);
}

nk_harp_t *nk_harp_init(const char *title, int x, int y, int w, int h,
                               const char *font_path)
{
    nk_harp_t *nh = (nk_harp_t *)calloc(1, sizeof(nk_harp_t));
    if (!nh)
        return NULL;

    nh->win = harp_open(title, x, y, w, h);
    if (!nh->win)
    {
        free(nh);
        return NULL;
    }

    nh->backbuf = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    if (!nh->backbuf)
    {
        harp_close(nh->win);
        free(nh);
        return NULL;
    }
    nh->backbuf_cleared = 0;

    nh->font = font_load(font_path);
    if (!nh->font)
    {
        harp_close(nh->win);
        free(nh);
        return NULL;
    }

    nh->font_size = NK_FONT_SIZE;
    g_nh = nh;

    nh->nk_font.userdata = nk_handle_ptr(nh);
    nh->nk_font.height = (float)NK_FONT_SIZE;
    nh->nk_font.width = nk_harp_text_width;

    nk_init_default(&nh->ctx, &nh->nk_font);
    nh->ctx.clip.paste = nk_harp_clip_paste;
    nh->ctx.clip.copy = nk_harp_clip_copy;
    nk_style_default(&nh->ctx);

    struct nk_style *s = &nh->ctx.style;

#define ZEN_BG nk_rgb(12, 13, 16)
#define ZEN_BG_SOLID nk_rgb(12, 13, 16)
#define ZEN_SURFACE nk_rgb(20, 22, 26)
#define ZEN_SURFACE_2 nk_rgb(32, 35, 40)
#define ZEN_SURFACE_3 nk_rgb(48, 52, 60)
#define ZEN_BORDER nk_rgba(255, 255, 255, 34)
#define ZEN_ACCENT nk_rgb(47, 111, 237)
#define ZEN_ACCENT_HI nk_rgb(76, 137, 255)
#define ZEN_ACCENT_LO nk_rgb(36, 87, 190)
#define ZEN_TEXT nk_rgb(230, 232, 235)
#define ZEN_TEXT_HI nk_rgb(255, 255, 255)
#define ZEN_TEXT_DIM nk_rgb(140, 145, 153)

    s->window.background = ZEN_BG_SOLID;
    s->window.fixed_background = nk_style_item_color(ZEN_BG);
    s->window.border_color = ZEN_BORDER;
    s->window.border = 0.0f;
    s->window.rounding = 0.0f;
    s->window.padding = nk_vec2(8, 8);
    s->window.spacing = nk_vec2(6, 6);
    s->window.combo_border_color = ZEN_BORDER;
    s->window.contextual_border_color = ZEN_BORDER;
    s->window.menu_border_color = ZEN_BORDER;
    s->window.group_border_color = ZEN_BORDER;
    s->window.tooltip_border_color = ZEN_BORDER;
    s->window.popup_border_color = ZEN_BORDER;
    s->window.group_padding = nk_vec2(6, 6);

    s->text.color = ZEN_TEXT;

    s->button.normal = nk_style_item_color(ZEN_SURFACE_2);
    s->button.hover = nk_style_item_color(ZEN_SURFACE_3);
    s->button.active = nk_style_item_color(ZEN_ACCENT_LO);
    s->button.border_color = ZEN_BORDER;
    s->button.text_normal = ZEN_TEXT;
    s->button.text_hover = ZEN_TEXT_HI;
    s->button.text_active = ZEN_TEXT_HI;
    s->button.rounding = 12.0f;
    s->button.border = 1.0f;
    s->button.padding = nk_vec2(2, 2);

    s->slider.bar_normal = ZEN_SURFACE_2;
    s->slider.bar_hover = ZEN_SURFACE_2;
    s->slider.bar_active = ZEN_ACCENT;
    s->slider.bar_filled = ZEN_ACCENT;
    s->slider.cursor_normal = nk_style_item_color(ZEN_TEXT_HI);
    s->slider.cursor_hover = nk_style_item_color(ZEN_TEXT_HI);
    s->slider.cursor_active = nk_style_item_color(ZEN_TEXT_HI);
    s->slider.rounding = 8.0f;

    s->progress.normal = nk_style_item_color(ZEN_SURFACE_2);
    s->progress.cursor_normal = nk_style_item_color(ZEN_ACCENT);
    s->progress.cursor_hover = nk_style_item_color(ZEN_ACCENT_HI);
    s->progress.cursor_active = nk_style_item_color(ZEN_ACCENT_LO);
    s->progress.rounding = 8.0f;
    s->progress.cursor_rounding = 8.0f;

    s->checkbox.normal = nk_style_item_color(ZEN_SURFACE_2);
    s->checkbox.hover = nk_style_item_color(ZEN_SURFACE_3);
    s->checkbox.active = nk_style_item_color(ZEN_SURFACE_3);
    s->checkbox.border_color = ZEN_BORDER;
    s->checkbox.cursor_normal = nk_style_item_color(ZEN_ACCENT);
    s->checkbox.cursor_hover = nk_style_item_color(ZEN_ACCENT_HI);
    s->checkbox.text_normal = ZEN_TEXT;
    s->checkbox.text_hover = ZEN_TEXT_HI;
    s->checkbox.padding = nk_vec2(2, 2);

    s->option.normal = nk_style_item_color(ZEN_SURFACE_2);
    s->option.hover = nk_style_item_color(ZEN_SURFACE_3);
    s->option.active = nk_style_item_color(ZEN_SURFACE_3);
    s->option.border_color = ZEN_BORDER;
    s->option.cursor_normal = nk_style_item_color(ZEN_ACCENT);
    s->option.cursor_hover = nk_style_item_color(ZEN_ACCENT_HI);
    s->option.text_normal = ZEN_TEXT;
    s->option.text_hover = ZEN_TEXT_HI;
    s->option.padding = nk_vec2(3, 3);

    s->edit.normal = nk_style_item_color(ZEN_SURFACE);
    s->edit.hover = nk_style_item_color(ZEN_SURFACE);
    s->edit.active = nk_style_item_color(ZEN_SURFACE);
    s->edit.border_color = ZEN_BORDER;
    s->edit.rounding = 10.0f;
    s->edit.padding = nk_vec2(6, 4);
    s->edit.text_normal = ZEN_TEXT;
    s->edit.text_hover = ZEN_TEXT;
    s->edit.text_active = ZEN_TEXT_HI;
    s->edit.selected_normal = ZEN_ACCENT_LO;
    s->edit.selected_hover = ZEN_ACCENT_LO;
    s->edit.selected_text_normal = ZEN_TEXT_HI;
    s->edit.selected_text_hover = ZEN_TEXT_HI;
    s->edit.cursor_normal = ZEN_ACCENT_HI;
    s->edit.cursor_hover = ZEN_ACCENT_HI;

    s->selectable.normal = nk_style_item_color(ZEN_BG_SOLID);
    s->selectable.hover = nk_style_item_color(ZEN_SURFACE_2);
    s->selectable.pressed = nk_style_item_color(ZEN_SURFACE_3);
    s->selectable.normal_active = nk_style_item_color(ZEN_ACCENT_LO);
    s->selectable.hover_active = nk_style_item_color(ZEN_ACCENT);
    s->selectable.pressed_active = nk_style_item_color(ZEN_ACCENT);
    s->selectable.rounding = 10.0f;
    s->selectable.text_normal = ZEN_TEXT_DIM;
    s->selectable.text_hover = ZEN_TEXT;
    s->selectable.text_pressed = ZEN_TEXT_HI;
    s->selectable.text_normal_active = ZEN_TEXT_HI;
    s->selectable.text_hover_active = ZEN_TEXT_HI;
    s->selectable.text_pressed_active = ZEN_TEXT_HI;

    s->combo.normal = nk_style_item_color(ZEN_SURFACE_2);
    s->combo.hover = nk_style_item_color(ZEN_SURFACE_3);
    s->combo.active = nk_style_item_color(ZEN_SURFACE_3);
    s->combo.border_color = ZEN_BORDER;
    s->combo.rounding = 12.0f;
    s->combo.content_padding = nk_vec2(6, 4);
    s->combo.label_normal = ZEN_TEXT;
    s->combo.label_hover = ZEN_TEXT_HI;
    s->combo.label_active = ZEN_TEXT_HI;
    s->combo.button = s->button;

    s->scrollh.normal = nk_style_item_hide();
    s->scrollh.hover = nk_style_item_hide();
    s->scrollh.active = nk_style_item_hide();
    s->scrollh.cursor_normal = nk_style_item_color(nk_rgba(255, 255, 255, 60));
    s->scrollh.cursor_hover = nk_style_item_color(nk_rgba(255, 255, 255, 110));
    s->scrollh.cursor_active = nk_style_item_color(nk_rgba(255, 255, 255, 140));
    s->scrollh.rounding = 6.0f;
    s->scrollh.rounding_cursor = 6.0f;
    s->scrollh.border = 0.0f;
    s->scrollh.padding = nk_vec2(2, 2);
    s->scrollv = s->scrollh;

    s->combo.symbol_normal = ZEN_TEXT_DIM;
    s->combo.symbol_hover = ZEN_TEXT;
    s->combo.symbol_active = ZEN_TEXT_HI;

    s->window.group_padding = nk_vec2(6, 6);
    s->window.group_border = 1.0f;
    s->window.group_border_color = ZEN_BORDER;

    s->window.popup_padding = nk_vec2(6, 6);
    s->window.popup_border = 1.0f;
    s->window.combo_padding = nk_vec2(6, 4);
    s->window.combo_border = 1.0f;
    s->window.contextual_padding = nk_vec2(4, 4);
    s->window.contextual_border = 1.0f;
    s->window.menu_padding = nk_vec2(4, 4);
    s->window.menu_border = 1.0f;
    s->window.tooltip_padding = nk_vec2(6, 4);
    s->window.tooltip_border = 1.0f;
    s->window.scrollbar_size = nk_vec2(9, 9);
    s->window.min_row_height_padding = 6.0f;
    s->property.normal = nk_style_item_color(ZEN_SURFACE_2);
    s->property.hover = nk_style_item_color(ZEN_SURFACE_3);
    s->property.active = nk_style_item_color(ZEN_SURFACE_3);
    s->property.border_color = ZEN_BORDER;
    s->property.rounding = 10.0f;
    s->property.edit.normal = nk_style_item_color(nk_rgba(0, 0, 0, 0));
    s->property.edit.hover = nk_style_item_color(nk_rgba(0, 0, 0, 0));
    s->property.edit.active = nk_style_item_color(nk_rgba(0, 0, 0, 0));
    s->selectable.padding = nk_vec2(8, 2);

    s->window.header.normal = nk_style_item_color(ZEN_SURFACE);
    s->window.header.hover = nk_style_item_color(ZEN_SURFACE);
    s->window.header.active = nk_style_item_color(ZEN_SURFACE);
    s->window.header.label_normal = ZEN_TEXT;
    s->window.header.label_hover = ZEN_TEXT_HI;
    s->window.header.label_active = ZEN_TEXT_HI;
    s->window.header.padding = nk_vec2(8, 6);
    s->window.header.label_padding = nk_vec2(4, 2);
    s->window.header.close_button = s->button;
    s->window.header.minimize_button = s->button;

    s->contextual_button.normal = nk_style_item_color(ZEN_SURFACE);
    s->contextual_button.hover = nk_style_item_color(ZEN_SURFACE_2);
    s->contextual_button.active = nk_style_item_color(ZEN_ACCENT_LO);
    s->contextual_button.border_color = ZEN_BORDER;
    s->contextual_button.text_normal = ZEN_TEXT;
    s->contextual_button.text_hover = ZEN_TEXT_HI;
    s->contextual_button.text_active = ZEN_TEXT_HI;
    s->contextual_button.rounding = 10.0f;
    s->contextual_button.border = 0.0f;
    s->contextual_button.padding = nk_vec2(6, 4);

    s->menu_button = s->contextual_button;

#undef ZEN_BG
#undef ZEN_BG_SOLID
#undef ZEN_SURFACE
#undef ZEN_SURFACE_2
#undef ZEN_SURFACE_3
#undef ZEN_BORDER
#undef ZEN_ACCENT
#undef ZEN_ACCENT_HI
#undef ZEN_ACCENT_LO
#undef ZEN_TEXT
#undef ZEN_TEXT_HI
#undef ZEN_TEXT_DIM

    nh->close_req = 0;
    nh->first_frame = 1;
    return nh;
}

void nk_harp_set_resizable(nk_harp_t *nh, int min_w, int min_h)
{
    if (nh && nh->win)
        harp_set_resizable(nh->win, min_w, min_h);
}

void nk_harp_apply_resize(nk_harp_t *nh, int w, int h)
{
    if (w <= 0 || h <= 0 || (w == nh->win->w && h == nh->win->h))
        return;
    uint32_t *nb = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    if (!nb)
        return;
    if (harp_resize(nh->win, w, h) < 0)
    {
        free(nb);
        return;
    }
    free(nh->backbuf);
    nh->backbuf = nb;
    nh->backbuf_cleared = 0;
    nh->scx = 0;
    nh->scy = 0;
    nh->scw = w;
    nh->sch = h;
    nh->force_redraw = 1;
    nh->sync_countdown = 2;
    nh->need_flush = 1;
}

void nk_harp_feed_events(nk_harp_t *nh)
{
    nk_tip_text[0] = '\0';
    nk_input_begin(&nh->ctx);
    nh->had_event = 0;
    harp_event_t ev;
    while (harp_poll_event(nh->win, &ev))
    {
        nh->had_event = 1;
        if (ev.type == HARP_EVENT_CLOSE_REQ)
        {
            nh->close_req = 1;
        }
        else if (ev.type == HARP_EVENT_RESIZE)
        {
            nk_harp_apply_resize(nh, ev.w, ev.h);
        }
        else if (ev.type == HARP_EVENT_MOUSE_MOVE)
        {
            nk_input_motion(&nh->ctx, ev.x, ev.y);
        }
        else if (ev.type == HARP_EVENT_MOUSE_WHEEL)
        {
            nk_input_scroll(&nh->ctx, nk_vec2(0.0f, (float)ev.value));
        }
        else if (ev.type == HARP_EVENT_MOUSE_BUTTON)
        {
            int down = (ev.value != 0);
            if (ev.code == BTN_LEFT)
                nk_input_button(&nh->ctx, NK_BUTTON_LEFT, ev.x, ev.y, down);
            else if (ev.code == BTN_RIGHT)
                nk_input_button(&nh->ctx, NK_BUTTON_RIGHT, ev.x, ev.y, down);
            else if (ev.code == BTN_MIDDLE)
                nk_input_button(&nh->ctx, NK_BUTTON_MIDDLE, ev.x, ev.y, down);
        }
        else if (ev.type == HARP_EVENT_KEY && ev.value != 0 && ev.key != 0)
        {
            int k = ev.key;
            if (ev.modifiers & HARP_MOD_CTRL)
            {
                if (ev.code == KEY_C)
                    nk_input_key(&nh->ctx, NK_KEY_COPY, 1);
                else if (ev.code == KEY_V)
                    nk_input_key(&nh->ctx, NK_KEY_PASTE, 1);
                else if (ev.code == KEY_X)
                    nk_input_key(&nh->ctx, NK_KEY_CUT, 1);
                else if (ev.code == KEY_A)
                    nk_input_key(&nh->ctx, NK_KEY_TEXT_SELECT_ALL, 1);
            }
            else if (k == '\b')
                nk_input_key(&nh->ctx, NK_KEY_BACKSPACE, 1);
            else if (k == '\n' || k == '\r')
                nk_input_key(&nh->ctx, NK_KEY_ENTER, 1);
            else if (k == KEY_ARROW_LEFT)
                nk_input_key(&nh->ctx, NK_KEY_LEFT, 1);
            else if (k == KEY_ARROW_RIGHT)
                nk_input_key(&nh->ctx, NK_KEY_RIGHT, 1);
            else if (k == KEY_ARROW_UP)
                nk_input_key(&nh->ctx, NK_KEY_UP, 1);
            else if (k == KEY_ARROW_DOWN)
                nk_input_key(&nh->ctx, NK_KEY_DOWN, 1);
            else if (k >= 0x20 && k < 0x7F)
                nk_input_char(&nh->ctx, (char)k);
        }
    }
    nk_input_end(&nh->ctx);

    if (!nh->had_event)
    {
        struct timespec idle_ts = {0, 8000000};
        nanosleep(&idle_ts, NULL);
    }
}

void nk_harp_request_redraw(nk_harp_t *nh)
{
    if (nh)
        nh->force_redraw = 1;
}

void nk_harp_free(nk_harp_t *nh)
{
    if (!nh)
        return;
    nk_free(&nh->ctx);
    font_free(nh->font);
    harp_close(nh->win);
    free(nh->backbuf);
    free(nh);
    g_nh = NULL;
}

#else

void nk_harp_flush(nk_harp_t *nh);
void nk_harp_render(nk_harp_t *nh);
void nk_harp_render_full(nk_harp_t *nh);
nk_harp_t *nk_harp_init(const char *title, int x, int y, int w, int h,
                               const char *font_path);
void nk_harp_set_resizable(nk_harp_t *nh, int min_w, int min_h);
void nk_harp_apply_resize(nk_harp_t *nh, int w, int h);
void nk_harp_feed_events(nk_harp_t *nh);
void nk_harp_request_redraw(nk_harp_t *nh);
void nk_harp_free(nk_harp_t *nh);

#endif
