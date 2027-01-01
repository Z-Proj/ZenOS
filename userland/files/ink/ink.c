#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W     640
#define WIN_H     520
#define CANVAS_X  10
#define CANVAS_Y  70
#define CANVAS_W  620
#define CANVAS_H  440

static uint32_t *canvas;
static int canvas_w = CANVAS_W;
static int canvas_h = CANVAS_H;
static uint32_t cur_color = 0xFFFFFF;
static float    brush = 4.0f;

static const uint32_t palette[8] = {
    0xFFFFFF, 0x000000, 0xE33E3E, 0x3EA0E3,
    0x3EE35C, 0xE3D33E, 0xA23EE3, 0xE38A3E
};

static inline uint32_t blend_rgb(uint32_t dst, uint32_t src_rgb, int a)
{
    if (a <= 0) return dst;
    if (a >= 255) return 0xFF000000u | src_rgb;
    uint32_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
    uint32_t sr = (src_rgb >> 16) & 0xFF, sg = (src_rgb >> 8) & 0xFF, sb = src_rgb & 0xFF;
    uint32_t r = (sr * (uint32_t)a + dr * (uint32_t)(255 - a)) / 255;
    uint32_t g = (sg * (uint32_t)a + dg * (uint32_t)(255 - a)) / 255;
    uint32_t b = (sb * (uint32_t)a + db * (uint32_t)(255 - a)) / 255;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void paint_dab(float cx, float cy)
{
    float edge0 = brush - 1.0f;
    float edge1 = brush + 0.75f;
    int ix0 = (int)(cx - edge1) - 1, ix1 = (int)(cx + edge1) + 1;
    int iy0 = (int)(cy - edge1) - 1, iy1 = (int)(cy + edge1) + 1;
    for (int y = iy0; y <= iy1; y++) {
        if (y < 0 || y >= canvas_h) continue;
        for (int x = ix0; x <= ix1; x++) {
            if (x < 0 || x >= canvas_w) continue;
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            if (d >= edge1) continue;
            float t = d <= edge0 ? 1.0f : 1.0f - (d - edge0) / (edge1 - edge0);
            t = t * t * (3.0f - 2.0f * t);
            canvas[y * canvas_w + x] = blend_rgb(canvas[y * canvas_w + x], cur_color, (int)(t * 255.0f));
        }
    }
}

static void paint_stroke(float x0, float y0, float x1, float y1)
{
    float dx = x1 - x0, dy = y1 - y0;
    float dist = sqrtf(dx * dx + dy * dy);
    int steps = (int)(dist / (brush * 0.33f)) + 1;
    for (int i = 0; i <= steps; i++) {
        float t = (float)i / (float)steps;
        paint_dab(x0 + dx * t, y0 + dy * t);
    }
}int harp_configured_font_path(char *out, size_t size)
{
    if (!out || size == 0)
        return 0;
    out[0] = '\0';
    char drive_root[512] = "";
    if (drive_root[0] == '\0')
    {
        char cwd[256];
        if (getcwd(cwd, sizeof(cwd)) && strncmp(cwd, "/mnt/drv", 8) == 0 &&
            (cwd[8] == '/' || cwd[8] == '\0'))
        {
            char *slash = cwd + 8;
            while (*slash && *slash != '/')
                slash++;
            size_t len = (size_t)(slash - cwd);
            if (len < sizeof(drive_root))
            {
                memcpy(drive_root, cwd, len);
                drive_root[len] = '\0';
            }
        }
    }
    char cfg_path[640] = "";
    const char *home = getenv("HOME");
    if (home && home[0])
    {
        snprintf(cfg_path, sizeof(cfg_path), "%s/.harp-appearance.cfg", home);
        if (access(cfg_path, R_OK) != 0)
            cfg_path[0] = '\0';
    }
    char name[256] = "";
    FILE *fp = fopen(cfg_path, "r");
    if (fp)
    {
        char line[320];
        while (fgets(line, sizeof(line), fp))
        {
            line[strcspn(line, "\r\n")] = '\0';
            if (!strncmp(line, "font=", 5))
            {
                snprintf(name, sizeof(name), "%s", line + 5);
                break;
            }
        }
        fclose(fp);
    }
    const char *font = name[0] ? name : "default.ttf";
    if (strchr(font, '/'))
        snprintf(out, size, "%s", font);
    else
        snprintf(out, size, "%s/lib/fonts/%s", drive_root, font);
    return 1;
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
	if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
		return -1;
	}

    float prev_x = 0, prev_y = 0;
    int   was_down = 0;
    uint32_t bg_col = 0;
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Ink", 90, 60, WIN_W, WIN_H,
                                  font_path);
    if (!nh) return 1;

    nk_harp_set_resizable(nh, 320, 220);
    bg_col = nk_color_u32(nh->ctx.style.window.background);
    canvas = (uint32_t *)malloc((size_t)canvas_w * canvas_h * sizeof(uint32_t));
    if (!canvas) return 1;
    for (int i = 0; i < canvas_w * canvas_h; i++)
        canvas[i] = bg_col;

    while (!nh->close_req) {
        nk_harp_feed_events(nh);

        int want_w = nh->win->w - 2 * CANVAS_X;
        int want_h = nh->win->h - CANVAS_Y - 10;
        if (want_w < 1) want_w = 1;
        if (want_h < 1) want_h = 1;
        if (want_w != canvas_w || want_h != canvas_h) {
            uint32_t *nc = (uint32_t *)malloc((size_t)want_w * want_h * sizeof(uint32_t));
            if (nc) {
                for (int i = 0; i < want_w * want_h; i++)
                    nc[i] = bg_col;
                int cw = want_w < canvas_w ? want_w : canvas_w;
                int ch = want_h < canvas_h ? want_h : canvas_h;
                for (int y = 0; y < ch; y++)
                    memcpy(nc + (size_t)y * want_w, canvas + (size_t)y * canvas_w, (size_t)cw * sizeof(uint32_t));
                free(canvas);
                canvas = nc;
                canvas_w = want_w;
                canvas_h = want_h;
            }
        }

        if (nk_begin(&nh->ctx, "Ink",
            nk_rect(0, 0, nh->win->w, nh->win->h),
            NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {

            nk_layout_row_begin(&nh->ctx, NK_STATIC, 26, 9);
            for (int i = 0; i < 8; i++) {
                nk_layout_row_push(&nh->ctx, 26);
                struct nk_color c;
                c.a = 255;
                c.r = (palette[i] >> 16) & 0xFF;
                c.g = (palette[i] >> 8) & 0xFF;
                c.b = palette[i] & 0xFF;
                if (nk_button_color(&nh->ctx, c))
                    cur_color = palette[i];
            }
            nk_layout_row_push(&nh->ctx, 36);
            if (zicon_nk_button_tip(&nh->ctx, "trash", ZICON_NK_SMALL, "Clear canvas")) {
                for (int i = 0; i < canvas_w * canvas_h; i++)
                    canvas[i] = bg_col;
            }
            nk_layout_row_end(&nh->ctx);

            nk_layout_row_dynamic(&nh->ctx, 24, 3);
            if (nk_option_label(&nh->ctx, "Small", brush == 2.5f))  brush = 2.5f;
            if (nk_option_label(&nh->ctx, "Medium", brush == 5.0f)) brush = 5.0f;
            if (nk_option_label(&nh->ctx, "Large", brush == 9.0f))  brush = 9.0f;

            nk_layout_row_dynamic(&nh->ctx, 4, 1);
            nk_spacing(&nh->ctx, 1);

            nk_layout_row_static(&nh->ctx, canvas_h, canvas_w, 1);
            nk_spacing(&nh->ctx, 1);
        }
        nk_end(&nh->ctx);

        if (nk_input_is_mouse_down(&nh->ctx.input, NK_BUTTON_LEFT)) {
            float mx = nh->ctx.input.mouse.pos.x - CANVAS_X;
            float my = nh->ctx.input.mouse.pos.y - CANVAS_Y;
            if (mx >= -brush && my >= -brush && mx < canvas_w + brush && my < canvas_h + brush) {
                if (was_down)
                    paint_stroke(prev_x, prev_y, mx, my);
                else
                    paint_dab(mx, my);
                prev_x = mx; prev_y = my;
                was_down = 1;
            } else {
                was_down = 0;
            }
        } else {
            was_down = 0;
        }

        nk_harp_render(nh);

        for (int y = 0; y < canvas_h; y++) {
            uint32_t *dst = nh->win->buf + (CANVAS_Y + y) * nh->win->w + CANVAS_X;
            memcpy(dst, canvas + (size_t)y * canvas_w, (size_t)canvas_w * sizeof(uint32_t));
        }

        nk_harp_flush(nh);
    }
    nk_harp_free(nh);
    return 0;
}
