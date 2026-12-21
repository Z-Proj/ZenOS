#include <stdarg.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>
#include <string.h>
#include "puzzles.h"
#include "stb_truetype.h"
#include "../../../include/harp_api.h"

#define WIN_W 760
#define WIN_H 660
#define BAR_H 64
#define STAT_H 40
#define COLS 4

static int cur_w = WIN_W;
static int cur_h = WIN_H;

#define BG 0xFFF5F5F7u
#define SURFACE 0xFFF7F7F7u
#define SURFACE_HOVER 0xFFEAF2FFu
#define TEXT 0xFF202124u
#define SECONDARY 0xFF74777Fu
#define BORDER 0xFFE3E5E9u
#define ACCENT 0xFF1677F2u
#define SHADOW 0xFFDEE1E7u
#define PUZZLE_BG 0xFFF8F9FBu

struct frontend {
    harp_window_t *win;
    midend *me;
    const game *g;
    drawing *dr;
    uint32_t *canvas;
    uint32_t *pal;
    int cw, ch, ox, oy;
    int cx0, cy0, cx1, cy1;
    int timer, dirty, sel, hover;
    char status[256];
};

struct blitter {
    int w, h, x, y;
    uint32_t *px;
};

static stbtt_fontinfo font;
static unsigned char *fontdata;

static const char *buttons[] = {
    "Games", "New", "Restart", "Undo", "Redo", "Solve", "Type"
};

void fatal(char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

void get_random_seed(void **seed, int *size)
{
    struct timeval *tv = snew(struct timeval);
    gettimeofday(tv, NULL);
    *seed = tv;
    *size = sizeof(*tv);
}

void frontend_default_colour(frontend *fe, float *out)
{
    out[0] = out[1] = out[2] = 0.97f;
}

void activate_timer(frontend *fe)
{
    fe->timer = 1;
}

void deactivate_timer(frontend *fe)
{
    fe->timer = 0;
}

static void plot(frontend *fe, int x, int y, uint32_t c, int a)
{
    if (x < fe->cx0 || y < fe->cy0 || x >= fe->cx1 || y >= fe->cy1 || a <= 0)
        return;

    uint32_t *d = &fe->canvas[y * fe->cw + x];

    if (a >= 255) {
        *d = c;
        return;
    }

    uint32_t rb = ((c & 0xFF00FFu) * a + (*d & 0xFF00FFu) * (255 - a)) >> 8;
    uint32_t g = ((c & 0x00FF00u) * a + (*d & 0x00FF00u) * (255 - a)) >> 8;
    *d = 0xFF000000u | (rb & 0xFF00FFu) | (g & 0x00FF00u);
}

static void fill(frontend *fe, int x, int y, int w, int h, uint32_t c)
{
    int x0 = max(x, fe->cx0);
    int y0 = max(y, fe->cy0);
    int x1 = min(x + w, fe->cx1);
    int y1 = min(y + h, fe->cy1);

    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++)
            fe->canvas[j * fe->cw + i] = c;
}

static float rounded_distance(float px, float py, int x, int y, int w, int h, float r)
{
    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float qx = fabsf(px - cx) - (w * 0.5f - r);
    float qy = fabsf(py - cy) - (h * 0.5f - r);
    float ax = fmaxf(qx, 0.0f);
    float ay = fmaxf(qy, 0.0f);

    return sqrtf(ax * ax + ay * ay) + fminf(fmaxf(qx, qy), 0.0f) - r;
}

static void rounded(frontend *fe, int x, int y, int w, int h, int radius, uint32_t c)
{
    if (w <= 0 || h <= 0)
        return;

    float r = fminf((float)radius, fminf(w, h) * 0.5f);
    int x0 = max(x - 1, fe->cx0);
    int y0 = max(y - 1, fe->cy0);
    int x1 = min(x + w + 1, fe->cx1);
    int y1 = min(y + h + 1, fe->cy1);

    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++) {
            float d = rounded_distance(px + 0.5f, py + 0.5f, x, y, w, h, r);
            int a = (int)(255.0f * fminf(fmaxf(0.5f - d, 0.0f), 1.0f));
            plot(fe, px, py, c, a);
        }
}

static void panel(frontend *fe, int x, int y, int w, int h, int radius)
{
    rounded(fe, x, y + 4, w, h, radius, SHADOW);
    rounded(fe, x, y, w, h, radius, BORDER);
    rounded(fe, x + 1, y + 1, w - 2, h - 2, radius - 1, SURFACE);
}

static int next_codepoint(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    int cp;

    if (*p < 0x80) {
        cp = *p++;
    } else if ((*p & 0xE0) == 0xC0 && p[1]) {
        cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        p += 2;
    } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
        cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        p += 3;
    } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
        cp = ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) |
             ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        p += 4;
    } else {
        cp = '?';
        p++;
    }

    *s = (const char *)p;
    return cp;
}

static int text_width(const char *s, float scale)
{
    float w = 0;

    while (*s) {
        int adv, lsb;
        int cp = next_codepoint(&s);
        stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
        w += adv * scale;
    }

    return (int)w;
}

static void text(frontend *fe, int x, int y, int size, int align, uint32_t c, const char *s)
{
    float scale = stbtt_ScaleForPixelHeight(&font, size);
    int asc, desc, gap;

    stbtt_GetFontVMetrics(&font, &asc, &desc, &gap);

    if (align & ALIGN_HCENTRE)
        x -= text_width(s, scale) / 2;
    else if (align & ALIGN_HRIGHT)
        x -= text_width(s, scale);

    if (align & ALIGN_VCENTRE)
        y += (int)((asc + desc) * scale / 2);

    float pen = x;

    while (*s) {
        int cp = next_codepoint(&s);
        int w, h, xo, yo, adv, lsb;
        unsigned char *bm = stbtt_GetCodepointBitmap(&font, 0, scale, cp, &w, &h, &xo, &yo);

        for (int j = 0; bm && j < h; j++)
            for (int i = 0; i < w; i++)
                if (bm[j * w + i])
                    plot(fe, (int)pen + xo + i, y + yo + j, c, bm[j * w + i]);

        stbtt_FreeBitmap(bm, NULL);
        stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
        pen += adv * scale;
    }
}

static void d_text(void *h, int x, int y, int type, int size, int align, int col, char *s)
{
    frontend *fe = h;
    text(fe, x, y, size, align, fe->pal[col], s);
}

static void d_rect(void *h, int x, int y, int w, int ht, int col)
{
    frontend *fe = h;
    fill(fe, x, y, w, ht, fe->pal[col]);
}

static void d_thick(void *h, float t, float x1, float y1, float x2, float y2, int col)
{
    frontend *fe = h;
    float dx = x2 - x1, dy = y2 - y1, len2 = dx * dx + dy * dy;
    float r = t / 2 < 0.5f ? 0.5f : t / 2;
    int ax = (int)floorf(fminf(x1, x2) - r - 1);
    int bx = (int)ceilf(fmaxf(x1, x2) + r + 1);
    int ay = (int)floorf(fminf(y1, y2) - r - 1);
    int by = (int)ceilf(fmaxf(y1, y2) + r + 1);

    for (int y = ay; y <= by; y++)
        for (int x = ax; x <= bx; x++) {
            float u = len2 > 0 ? ((x + 0.5f - x1) * dx + (y + 0.5f - y1) * dy) / len2 : 0;
            u = u < 0 ? 0 : u > 1 ? 1 : u;
            float ex = x + 0.5f - x1 - u * dx;
            float ey = y + 0.5f - y1 - u * dy;
            float d = sqrtf(ex * ex + ey * ey) - r;
            int a = (int)(255.0f * fminf(fmaxf(0.5f - d, 0.0f), 1.0f));
            plot(fe, x, y, fe->pal[col], a);
        }
}

static void d_line(void *h, int x1, int y1, int x2, int y2, int col)
{
    d_thick(h, 1.0f, x1, y1, x2, y2, col);
}

static void d_poly(void *h, int *p, int n, int fc, int oc)
{
    frontend *fe = h;

    if (n < 2)
        return;

    if (fc >= 0) {
        int lo = p[1], hi = p[1];
        float xs[n];

        for (int i = 1; i < n; i++) {
            lo = min(lo, p[i * 2 + 1]);
            hi = max(hi, p[i * 2 + 1]);
        }

        for (int y = lo; y <= hi; y++) {
            int k = 0;

            for (int i = 0, j = n - 1; i < n; j = i++) {
                int yi = p[i * 2 + 1], yj = p[j * 2 + 1];

                if ((yi <= y && yj > y) || (yj <= y && yi > y))
                    xs[k++] = p[i * 2] +
                              (float)(y - yi) * (p[j * 2] - p[i * 2]) / (yj - yi);
            }

            for (int i = 1; i < k; i++)
                for (int j = i; j > 0 && xs[j] < xs[j - 1]; j--) {
                    float v = xs[j];
                    xs[j] = xs[j - 1];
                    xs[j - 1] = v;
                }

            for (int i = 0; i + 1 < k; i += 2)
                for (int x = (int)ceilf(xs[i]); x <= (int)xs[i + 1]; x++)
                    plot(fe, x, y, fe->pal[fc], 255);
        }
    }

    if (oc >= 0)
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            d_line(h, p[i * 2], p[i * 2 + 1],
                   p[j * 2], p[j * 2 + 1], oc);
        }
}

static void d_circle(void *h, int cx, int cy, int r, int fc, int oc)
{
    frontend *fe = h;
    float outer = r + 0.5f;
    float inner = r - 0.5f;

    for (int y = -r - 1; y <= r + 1; y++)
        for (int x = -r - 1; x <= r + 1; x++) {
            float d = sqrtf((float)x * x + (float)y * y);

            if (fc >= 0 && d <= inner + 0.5f) {
                int a = (int)(255.0f * fminf(fmaxf(inner + 0.5f - d, 0.0f), 1.0f));
                plot(fe, cx + x, cy + y, fe->pal[fc], a);
            }

            if (oc >= 0 && d >= inner - 0.5f && d <= outer + 0.5f) {
                float a0 = fminf(fmaxf(d - inner + 0.5f, 0.0f), 1.0f);
                float a1 = fminf(fmaxf(outer + 0.5f - d, 0.0f), 1.0f);
                plot(fe, cx + x, cy + y, fe->pal[oc], (int)(255.0f * a0 * a1));
            }
        }
}

static void d_update(void *h, int x, int y, int w, int ht)
{
    ((frontend *)h)->dirty = 1;
}

static void d_unclip(void *h)
{
    frontend *fe = h;
    fe->cx0 = fe->cy0 = 0;
    fe->cx1 = fe->cw;
    fe->cy1 = fe->ch;
}

static void d_clip(void *h, int x, int y, int w, int ht)
{
    frontend *fe = h;
    fe->cx0 = max(x, 0);
    fe->cy0 = max(y, 0);
    fe->cx1 = min(x + w, fe->cw);
    fe->cy1 = min(y + ht, fe->ch);
}

static void d_start(void *h)
{
}

static void d_end(void *h)
{
    ((frontend *)h)->dirty = 1;
}

static void d_status(void *h, char *s)
{
    frontend *fe = h;
    snprintf(fe->status, sizeof(fe->status), "%s", s);
    fe->dirty = 1;
}

static blitter *d_bnew(void *h, int w, int ht)
{
    blitter *b = snew(blitter);
    b->w = w;
    b->h = ht;
    b->x = b->y = 0;
    b->px = snewn(w * ht, uint32_t);
    return b;
}

static void d_bfree(void *h, blitter *b)
{
    sfree(b->px);
    sfree(b);
}

static void d_bsave(void *h, blitter *b, int x, int y)
{
    frontend *fe = h;
    b->x = x;
    b->y = y;

    for (int j = 0; j < b->h; j++)
        for (int i = 0; i < b->w; i++)
            if (x + i >= 0 && y + j >= 0 &&
                x + i < fe->cw && y + j < fe->ch)
                b->px[j * b->w + i] = fe->canvas[(y + j) * fe->cw + x + i];
}

static void d_bload(void *h, blitter *b, int x, int y)
{
    frontend *fe = h;

    if (x == BLITTER_FROMSAVED && y == BLITTER_FROMSAVED) {
        x = b->x;
        y = b->y;
    }

    for (int j = 0; j < b->h; j++)
        for (int i = 0; i < b->w; i++)
            plot(fe, x + i, y + j, b->px[j * b->w + i], 255);
}

static char *d_fallback(void *h, const char *const *s, int n)
{
    return dupstr(s[0]);
}

static const struct drawing_api api = {
    .draw_text = d_text,
    .draw_rect = d_rect,
    .draw_line = d_line,
    .draw_polygon = d_poly,
    .draw_circle = d_circle,
    .draw_update = d_update,
    .clip = d_clip,
    .unclip = d_unclip,
    .start_draw = d_start,
    .end_draw = d_end,
    .status_bar = d_status,
    .blitter_new = d_bnew,
    .blitter_free = d_bfree,
    .blitter_save = d_bsave,
    .blitter_load = d_bload,
    .text_fallback = d_fallback,
    .draw_thick_line = d_thick,
};

static int game_at(int x, int y)
{
    if (x < 16 || x >= cur_w - 16 || y < 86)
        return -1;

    int col = (x - 16) / 184;
    int row = (y - 86) / 62;

    if (col < 0 || col >= COLS || (x - 16) % 184 >= 176 ||
        (y - 86) % 62 >= 54)
        return -1;

    int i = row * COLS + col;
    return i < gamecount ? i : -1;
}

static int toolbar_at(int x, int y)
{
    if (x < 16 || x >= 646 || y < 14 || y >= 50)
        return -1;

    int i = (x - 16) / 90;
    return (x - 16) % 90 < 84 && i < 7 ? i : -1;
}

static void present(frontend *fe)
{
    uint32_t *saved = fe->canvas;
    int cw = fe->cw, ch = fe->ch;

    fe->canvas = fe->win->buf;
    fe->cw = cur_w;
    fe->ch = cur_h;
    d_unclip(fe);

    fill(fe, 0, 0, cur_w, cur_h, BG);

    if (!fe->me) {
        text(fe, 20, 32, 27, 0, TEXT, "Puzzles");
        text(fe, 20, 61, 15, 0, SECONDARY, "Choose a game");

        for (int i = 0; i < gamecount; i++) {
            int x = 16 + i % COLS * 184;
            int y = 86 + i / COLS * 62;

            if (y + 54 > cur_h - 12)
                break;

            panel(fe, x, y, 176, 54, 14);

            if (i == fe->sel)
                rounded(fe, x + 1, y + 1, 174, 52, 13, SURFACE_HOVER);

            text(fe, x + 16, y + 27, 17,
                 ALIGN_VCENTRE, i == fe->sel ? ACCENT : TEXT,
                 gamelist[i]->name);
        }
    } else {
        for (int i = 0; i < 7; i++) {
            int x = 16 + i * 90;
            uint32_t color = i == fe->hover ? SURFACE_HOVER : SURFACE;

            rounded(fe, x, 14, 84, 36, 12, BORDER);
            rounded(fe, x + 1, 15, 82, 34, 11, color);
            text(fe, x + 42, 32, 15,
                 ALIGN_HCENTRE | ALIGN_VCENTRE,
                 i == fe->hover ? ACCENT : TEXT, buttons[i]);
        }

        text(fe, cur_w - 18, 32, 15,
             ALIGN_HRIGHT | ALIGN_VCENTRE,
             midend_status(fe->me) > 0 ? ACCENT : SECONDARY,
             midend_status(fe->me) > 0 ? "Solved" : fe->g->name);

        panel(fe, 16, BAR_H, cur_w - 32, cur_h - BAR_H - STAT_H - 8, 20);

        if (saved && cw > 0 && ch > 0)
            for (int y = 0; y < ch; y++)
                memcpy(fe->win->buf + (fe->oy + y) * cur_w + fe->ox,
                       saved + y * cw, (size_t)cw * sizeof(uint32_t));

        text(fe, 20, cur_h - 19, 15,
             ALIGN_VCENTRE, SECONDARY, fe->status);
    }

    fe->canvas = saved;
    fe->cw = cw;
    fe->ch = ch;
    d_unclip(fe);
    harp_flush(fe->win);
    fe->dirty = 0;
}

static void layout(frontend *fe)
{
    int max_w = cur_w - 64;
    int max_h = cur_h - BAR_H - STAT_H - 40;
    int w = max_w, h = max_h;

    midend_size(fe->me, &w, &h, TRUE);

    fe->cw = min(w, max_w);
    fe->ch = min(h, max_h);
    fe->ox = (cur_w - fe->cw) / 2;
    fe->oy = BAR_H + (cur_h - BAR_H - STAT_H - 8 - fe->ch) / 2;
    fe->canvas = sresize(fe->canvas, fe->cw * fe->ch, uint32_t);

    d_unclip(fe);
    fill(fe, 0, 0, fe->cw, fe->ch, PUZZLE_BG);
    midend_force_redraw(fe->me);
    fe->dirty = 1;
}

static void open_game(frontend *fe, int n)
{
    int count;

    fe->g = gamelist[n];
    fe->status[0] = 0;
    fe->hover = -1;
    fe->me = midend_new(fe, fe->g, &api, fe);

    float *cols = midend_colours(fe->me, &count);
    fe->pal = snewn(count, uint32_t);

    for (int i = 0; i < count; i++)
        fe->pal[i] = 0xFF000000u |
                     (uint32_t)(cols[i * 3] * 255) << 16 |
                     (uint32_t)(cols[i * 3 + 1] * 255) << 8 |
                     (uint32_t)(cols[i * 3 + 2] * 255);

    sfree(cols);
    midend_new_game(fe->me);
    layout(fe);
    harp_retitle(fe->win, fe->g->name);
}

static void close_game(frontend *fe)
{
    midend_free(fe->me);
    fe->me = NULL;
    fe->g = NULL;
    fe->timer = 0;
    fe->hover = -1;
    sfree(fe->pal);
    fe->pal = NULL;
    sfree(fe->canvas);
    fe->canvas = NULL;
    fe->cw = fe->ch = 0;
    fe->dirty = 1;
    harp_retitle(fe->win, "Puzzles");
}

static void next_preset(frontend *fe)
{
    int n = midend_num_presets(fe->me);

    if (!n)
        return;

    char *name;
    game_params *params;

    midend_fetch_preset(fe->me, (midend_which_preset(fe->me) + 1) % n,
                        &name, &params);
    midend_set_params(fe->me, params);
    midend_new_game(fe->me);
    layout(fe);
    snprintf(fe->status, sizeof(fe->status), "Type: %s", name);
}

static void toolbar(frontend *fe, int b)
{
    switch (b) {
    case 0:
        close_game(fe);
        return;
    case 1:
        midend_new_game(fe->me);
        layout(fe);
        break;
    case 2:
        midend_restart_game(fe->me);
        break;
    case 3:
        midend_process_key(fe->me, 0, 0, 'u');
        break;
    case 4:
        midend_process_key(fe->me, 0, 0, 'r' & 0x1F);
        break;
    case 5: {
        char *err = midend_solve(fe->me);
        if (err)
            snprintf(fe->status, sizeof(fe->status), "%s", err);
        break;
    }
    case 6:
        next_preset(fe);
        break;
    }

    fe->dirty = 1;
}

static void on_button(frontend *fe, const harp_event_t *ev, int *held)
{
    int down = ev->value != 0;
    int b = ev->code == BTN_LEFT ? 0 :
            ev->code == BTN_MIDDLE ? 1 :
            ev->code == BTN_RIGHT ? 2 : -1;

    if (b < 0)
        return;

    if (!fe->me) {
        if (down && b == 0) {
            int i = game_at(ev->x, ev->y);
            if (i >= 0)
                open_game(fe, i);
        }
        return;
    }

    if (down && b == 0) {
        int i = toolbar_at(ev->x, ev->y);
        if (i >= 0) {
            toolbar(fe, i);
            return;
        }
    }

    if (down) {
        if (ev->x < fe->ox || ev->x >= fe->ox + fe->cw ||
            ev->y < fe->oy || ev->y >= fe->oy + fe->ch)
            return;
        *held = b;
    } else if (*held != b) {
        return;
    } else {
        *held = -1;
    }

    midend_process_key(fe->me, ev->x - fe->ox, ev->y - fe->oy,
                       (down ? LEFT_BUTTON : LEFT_RELEASE) + b);
}

static void on_key(frontend *fe, const harp_event_t *ev)
{
    if (!fe->me || !ev->value)
        return;

    int k = 0;

    switch (ev->code) {
    case KEY_ESC: close_game(fe); return;
    case KEY_UP: k = CURSOR_UP; break;
    case KEY_DOWN: k = CURSOR_DOWN; break;
    case KEY_LEFT: k = CURSOR_LEFT; break;
    case KEY_RIGHT: k = CURSOR_RIGHT; break;
    case KEY_ENTER: k = CURSOR_SELECT; break;
    case KEY_SPACE: k = CURSOR_SELECT2; break;
    case KEY_BACKSPACE: k = '\b'; break;
    default:
        if (ev->key > 0 && ev->key < 127)
            k = ev->key;
    }

    if (k)
        midend_process_key(fe->me, 0, 0, k);

    fe->dirty = 1;
}

static float now(void)
{
    static time_t base;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);

    if (!base)
        base = ts.tv_sec;

    return (ts.tv_sec - base) + ts.tv_nsec / 1e9f;
}

static void load_font(void)
{
    FILE *f = fopen("/lib/puzzles/font.ttf", "rb");

    if (!f)
        fatal("puzzles: cannot open font");

    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);

    fontdata = snewn(n, unsigned char);

    if (fread(fontdata, 1, n, f) != (size_t)n ||
        !stbtt_InitFont(&font, fontdata, 0))
        fatal("puzzles: bad font");

    fclose(f);
}

int main(void)
{
    static frontend fe;
    int held = -1;

    load_font();

    if (!harp_online())
        fatal("puzzles: WM unreachable");

    fe.win = harp_open("Puzzles", 40, 30, WIN_W, WIN_H);

    if (!fe.win)
        fatal("puzzles: cannot open window");

    harp_set_resizable(fe.win, 480, 420);
    fe.sel = -1;
    fe.hover = -1;
    fe.dirty = 1;

    float last = now();

    for (;;) {
        harp_event_t ev;

        while (harp_poll_event(fe.win, &ev)) {
            if (ev.type == HARP_EVENT_CLOSE_REQ) {
                if (fe.me)
                    close_game(&fe);
                harp_close(fe.win);
                return 0;
            }

            if (ev.type == HARP_EVENT_RESIZE) {
                if (harp_resize(fe.win, ev.w, ev.h) == 0) {
                    cur_w = fe.win->w;
                    cur_h = fe.win->h;
                    if (fe.me)
                        layout(&fe);
                    fe.dirty = 1;
                }
            } else if (ev.type == HARP_EVENT_FOCUS || ev.type == HARP_EVENT_EXPOSE)
                fe.dirty = 1;
            else if (ev.type == HARP_EVENT_KEY)
                on_key(&fe, &ev);
            else if (ev.type == HARP_EVENT_MOUSE_BUTTON)
                on_button(&fe, &ev, &held);
            else if (ev.type == HARP_EVENT_MOUSE_MOVE) {
                if (!fe.me) {
                    int i = game_at(ev.x, ev.y);
                    if (i != fe.sel) {
                        fe.sel = i;
                        fe.dirty = 1;
                    }
                } else {
                    int i = toolbar_at(ev.x, ev.y);
                    if (i != fe.hover) {
                        fe.hover = i;
                        fe.dirty = 1;
                    }

                    if (held >= 0)
                        midend_process_key(fe.me, ev.x - fe.ox, ev.y - fe.oy,
                                           LEFT_DRAG + held);
                }
            }
        }

        float t = now();

        if (fe.me && fe.timer)
            midend_timer(fe.me, t - last);

        last = t;

        if (fe.dirty)
            present(&fe);

        zen_sleep_ms(fe.timer ? 16 : 10);
    }
}