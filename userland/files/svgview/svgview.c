#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../include/harp_api.h"

#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"

#define INIT_W 800
#define INIT_H 600
#define MIN_W 240
#define MIN_H 180
#define MIN_SCALE 0.05f
#define MAX_SCALE 64.0f
#define CHECK_SIZE 16

static const char *default_svg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 256 256\" width=\"256\" height=\"256\">"
    "<defs>"
    "<linearGradient id=\"bg\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\">"
    "<stop offset=\"0%\" stop-color=\"#1e3a8a\"/>"
    "<stop offset=\"100%\" stop-color=\"#0f766e\"/>"
    "</linearGradient>"
    "<linearGradient id=\"ring\" x1=\"0\" y1=\"1\" x2=\"1\" y2=\"0\">"
    "<stop offset=\"0%\" stop-color=\"#38bdf8\"/>"
    "<stop offset=\"100%\" stop-color=\"#facc15\"/>"
    "</linearGradient>"
    "</defs>"
    "<rect x=\"12\" y=\"12\" width=\"232\" height=\"232\" rx=\"44\" fill=\"url(#bg)\"/>"
    "<circle cx=\"128\" cy=\"128\" r=\"74\" fill=\"none\" stroke=\"url(#ring)\" stroke-width=\"16\"/>"
    "<path d=\"M86 92 H170 L98 164 H170\" fill=\"none\" stroke=\"#f8fafc\" stroke-width=\"18\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"
    "</svg>";

typedef struct {
    harp_window_t *win;
    NSVGimage *img;
    NSVGrasterizer *rast;
    unsigned char *rgba;
    int buf_w;
    int buf_h;
    const char *path;
    char label[48];
    float scale;
    float pan_x;
    float pan_y;
    int bg_mode;
    int dragging;
    int drag_x;
    int drag_y;
    int dirty;
    int running;
} viewer_t;

static void update_title(viewer_t *v)
{
    char title[64];
    int pct = (int)(v->scale * 100.0f + 0.5f);
    snprintf(title, sizeof(title), "SVG - %s (%d%%)", v->label, pct);
    harp_retitle(v->win, title);
}

static void fit_view(viewer_t *v)
{
    float iw = v->img->width > 0.0f ? v->img->width : 1.0f;
    float ih = v->img->height > 0.0f ? v->img->height : 1.0f;
    float sx = (float)v->win->w / iw;
    float sy = (float)v->win->h / ih;
    float s = sx < sy ? sx : sy;
    s *= 0.9f;
    if (s < MIN_SCALE)
        s = MIN_SCALE;
    if (s > MAX_SCALE)
        s = MAX_SCALE;
    v->scale = s;
    v->pan_x = ((float)v->win->w - iw * s) * 0.5f;
    v->pan_y = ((float)v->win->h - ih * s) * 0.5f;
    v->dirty = 1;
    update_title(v);
}

static void set_scale_at(viewer_t *v, float next, float cx, float cy)
{
    if (next < MIN_SCALE)
        next = MIN_SCALE;
    if (next > MAX_SCALE)
        next = MAX_SCALE;
    if (fabsf(next - v->scale) < 0.0001f)
        return;
    float ratio = next / v->scale;
    v->pan_x = cx - (cx - v->pan_x) * ratio;
    v->pan_y = cy - (cy - v->pan_y) * ratio;
    v->scale = next;
    v->dirty = 1;
    update_title(v);
}

static void center_actual(viewer_t *v)
{
    float iw = v->img->width > 0.0f ? v->img->width : 1.0f;
    float ih = v->img->height > 0.0f ? v->img->height : 1.0f;
    v->scale = 1.0f;
    v->pan_x = ((float)v->win->w - iw) * 0.5f;
    v->pan_y = ((float)v->win->h - ih) * 0.5f;
    v->dirty = 1;
    update_title(v);
}

static int ensure_rgba(viewer_t *v, int w, int h)
{
    if (v->rgba && v->buf_w == w && v->buf_h == h)
        return 0;
    unsigned char *nb = realloc(v->rgba, (size_t)w * (size_t)h * 4);
    if (!nb)
        return -1;
    v->rgba = nb;
    v->buf_w = w;
    v->buf_h = h;
    return 0;
}

static NSVGimage *load_svg(const char *path)
{
    if (path)
        return nsvgParseFromFile(path, "px", 96.0f);
    size_t len = strlen(default_svg);
    char *copy = malloc(len + 1);
    if (!copy)
        return NULL;
    memcpy(copy, default_svg, len + 1);
    NSVGimage *img = nsvgParse(copy, "px", 96.0f);
    free(copy);
    return img;
}

static void reload_svg(viewer_t *v)
{
    NSVGimage *ni = load_svg(v->path);
    if (!ni)
        return;
    nsvgDelete(v->img);
    v->img = ni;
    fit_view(v);
}

static void render(viewer_t *v)
{
    int w = v->win->w;
    int h = v->win->h;
    if (w <= 0 || h <= 0)
        return;
    if (ensure_rgba(v, w, h) < 0)
        return;
    nsvgRasterize(v->rast, v->img, v->pan_x, v->pan_y, v->scale, v->rgba, w, h, w * 4);
    uint32_t *dst = v->win->buf;
    const unsigned char *src = v->rgba;
    for (int y = 0; y < h; y++) {
        int cy = (y / CHECK_SIZE) & 1;
        for (int x = 0; x < w; x++) {
            unsigned br, bg, bb;
            if (v->bg_mode == 0) {
                unsigned c = (((x / CHECK_SIZE) & 1) ^ cy) ? 0xD8u : 0xF4u;
                br = bg = bb = c;
            } else if (v->bg_mode == 1) {
                br = bg = bb = 0xFFu;
            } else if (v->bg_mode == 2) {
                br = bg = bb = 0x1Eu;
            } else {
                br = bg = bb = 0x80u;
            }
            unsigned sr = src[0];
            unsigned sg = src[1];
            unsigned sb = src[2];
            unsigned sa = src[3];
            unsigned ia = 255u - sa;
            unsigned r = sr + (br * ia + 127u) / 255u;
            unsigned g = sg + (bg * ia + 127u) / 255u;
            unsigned b = sb + (bb * ia + 127u) / 255u;
            if (r > 255u) r = 255u;
            if (g > 255u) g = 255u;
            if (b > 255u) b = 255u;
            *dst++ = 0xFF000000u | (r << 16) | (g << 8) | b;
            src += 4;
        }
    }
    harp_flush(v->win);
    v->dirty = 0;
}

static void handle_event(viewer_t *v, const harp_event_t *ev)
{
    switch (ev->type) {
    case HARP_EVENT_CLOSE_REQ:
        v->running = 0;
        break;
    case HARP_EVENT_EXPOSE:
        v->dirty = 1;
        break;
    case HARP_EVENT_BLUR:
        v->dragging = 0;
        break;
    case HARP_EVENT_RESIZE:
        if (ev->w >= MIN_W && ev->h >= MIN_H) {
            if (harp_resize(v->win, ev->w, ev->h) == 0)
                v->dirty = 1;
        }
        break;
    case HARP_EVENT_MOUSE_BUTTON:
        if (ev->code == BTN_LEFT) {
            v->dragging = ev->value ? 1 : 0;
            v->drag_x = ev->x;
            v->drag_y = ev->y;
        }
        break;
    case HARP_EVENT_MOUSE_MOVE:
        if (v->dragging) {
            v->pan_x += (float)(ev->x - v->drag_x);
            v->pan_y += (float)(ev->y - v->drag_y);
            v->drag_x = ev->x;
            v->drag_y = ev->y;
            v->dirty = 1;
        }
        break;
    case HARP_EVENT_MOUSE_WHEEL:
        if (ev->value != 0) {
            float factor = ev->value > 0 ? 1.15f : (1.0f / 1.15f);
            set_scale_at(v, v->scale * factor, (float)ev->x, (float)ev->y);
        }
        break;
    case HARP_EVENT_KEY:
        if (!ev->value)
            break;
        switch (ev->code) {
        case KEY_ESC:
        case KEY_Q:
            v->running = 0;
            break;
        case KEY_0:
            fit_view(v);
            break;
        case KEY_1:
            center_actual(v);
            break;
        case KEY_EQUAL:
        case KEY_KPPLUS:
            set_scale_at(v, v->scale * 1.25f, (float)v->win->w * 0.5f, (float)v->win->h * 0.5f);
            break;
        case KEY_MINUS:
        case KEY_KPMINUS:
            set_scale_at(v, v->scale / 1.25f, (float)v->win->w * 0.5f, (float)v->win->h * 0.5f);
            break;
        case KEY_B:
            v->bg_mode = (v->bg_mode + 1) & 3;
            v->dirty = 1;
            break;
        case KEY_R:
            reload_svg(v);
            break;
        case KEY_LEFT:
            v->pan_x += 32.0f;
            v->dirty = 1;
            break;
        case KEY_RIGHT:
            v->pan_x -= 32.0f;
            v->dirty = 1;
            break;
        case KEY_UP:
            v->pan_y += 32.0f;
            v->dirty = 1;
            break;
        case KEY_DOWN:
            v->pan_y -= 32.0f;
            v->dirty = 1;
            break;
        }
        break;
    }
}

int main(int argc, char **argv)
{
    viewer_t v;
    memset(&v, 0, sizeof(v));
    if (argc >= 2 && argv[1][0]) {
        v.path = argv[1];
        const char *base = strrchr(v.path, '/');
        base = base ? base + 1 : v.path;
        snprintf(v.label, sizeof(v.label), "%s", base);
    } else {
        snprintf(v.label, sizeof(v.label), "Sample");
    }

    v.img = load_svg(v.path);
    if (!v.img) {
        fprintf(stderr, "%s: failed to load %s\n", argv[0], v.path ? v.path : "sample");
        return 1;
    }
    v.rast = nsvgCreateRasterizer();
    if (!v.rast) {
        nsvgDelete(v.img);
        fprintf(stderr, "%s: failed to create rasterizer\n", argv[0]);
        return 1;
    }
    if (!harp_online()) {
        nsvgDeleteRasterizer(v.rast);
        nsvgDelete(v.img);
        fprintf(stderr, "%s: WM unreachable\n", argv[0]);
        return 1;
    }

    v.win = harp_open("SVG", 80, 50, INIT_W, INIT_H);
    if (!v.win) {
        nsvgDeleteRasterizer(v.rast);
        nsvgDelete(v.img);
        fprintf(stderr, "%s: harp_open failed\n", argv[0]);
        return 1;
    }
    harp_set_resizable(v.win, MIN_W, MIN_H);
    v.running = 1;
    fit_view(&v);

    while (v.running) {
        harp_event_t ev;
        while (harp_poll_event(v.win, &ev))
            handle_event(&v, &ev);
        if (!v.running)
            break;
        if (v.dirty)
            render(&v);
        else
            zen_sleep_ms(16);
    }

    harp_close(v.win);
    free(v.rgba);
    nsvgDeleteRasterizer(v.rast);
    nsvgDelete(v.img);
    return 0;
}
