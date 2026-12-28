/**
 *
 * @file : harp_main.c
 * @brief : Harp - Modern, sleek compositor and window manager.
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
 * The above licensing applies to all other parts of the software (Harp).
 *
 * @author : Rishies2010
 * @copyright (c) 2026
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <linux/input.h>

#include "../../userlib.h"
#include "harp_lock.h"
#include <dirent.h>
#include <signal.h>
#include "harp_proto.h"
#include "harp_wm.h"
#include "libfont.h"
#include "harp_draw.h"
#include "harp_input.h"
#include "harp_anim.h"
#include "harp_menu.h"
#include "stb_image.h"
#include "zicon.h"
#include "stb_image_write.h"
#include "harp_desktop.h"
#include "harp_ctx.h"

#define FONT_SIZE 14
#define BASELINE(top) ((top) + FONT_SIZE)

#define BLUR_R 9
#define DARKEN_PCT 255
#define DASH_H 46
#define DASH_MARGIN 8
#define TITLEBAR_H 28

static font_face_t *s_font;
static uint32_t *backbuf = NULL;
static uint32_t *bgbuf = NULL;
static uint32_t *bgblur = NULL;
static fb_info_t fb;
static socket_file_t *ev_sock = NULL;
static char bg_path[128];
static char bg_cfg_path[80];
static char drive_root[32];
static char launcher_cfg_path[64];
static char font_path[64];
static char screenshot_dir[80];

#define TASK_SNAPSHOT_MAX 128

static void request_full_redraw(void);
static void damage_dash_row(void);
static void damage_window_idx(int idx);
static void reload_wallpaper(void);
static void load_launcher_cfg(void);

static const char *path_basename(const char *path)
{
    const char *base = path;
    while (*path)
    {
        if (*path == '/' || *path == '\\')
            base = path + 1;
        path++;
    }
    return base;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static char upper_ascii(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static char *trim_ws(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = 0;
    return s;
}

static void set_launcher_label(char out[4], const char *src)
{
    int j = 0;
    while (src && *src && j < 3)
    {
        char c = *src++;
        if (c == ' ' || c == '\t')
            continue;
        out[j++] = upper_ascii(c);
    }
    if (j == 0)
    {
        out[0] = '?';
        j = 1;
    }
    out[j] = 0;
}

static uint32_t fallback_launcher_color(const char *seed)
{
    uint32_t h = 2166136261u;
    while (seed && *seed)
    {
        h ^= (uint8_t)*seed++;
        h *= 16777619u;
    }
    uint32_t r = 32 + ((h >> 0) & 0x3F);
    uint32_t g = 32 + ((h >> 8) & 0x3F);
    uint32_t b = 32 + ((h >> 16) & 0x3F);
    return 0xFF000000U | (r << 16) | (g << 8) | b;
}

static int parse_launcher_color(const char *s, uint32_t *out)
{
    if (!s || !*s)
        return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    if (*s == '#')
        s++;
    uint32_t value = 0;
    int digits = 0;
    while (*s)
    {
        int v = hex_nibble(*s++);
        if (v < 0)
            return 0;
        value = (value << 4) | (uint32_t)v;
        digits++;
    }
    if (digits == 6)
    {
        *out = 0xFF000000U | value;
        return 1;
    }
    if (digits == 8)
    {
        *out = value;
        return 1;
    }
    return 0;
}

static void get_drive_root_from_cwd(void)
{
    char cwd[256];

    if (!getcwd(cwd, sizeof(cwd)))
    {
        strcpy(drive_root, "");
        return;
    }

    if (strncmp(cwd, "/mnt/drv", 8) != 0 ||
        (cwd[8] != '/' && cwd[8] != '\0'))
    {
        strcpy(drive_root, "");
        return;
    }

    char *slash = cwd + 8;

    while (*slash && *slash != '/')
        slash++;

    size_t len = (size_t)(slash - cwd);

    if (len >= sizeof(drive_root))
    {
        strcpy(drive_root, "");
        return;
    }

    memcpy(drive_root, cwd, len);
    drive_root[len] = '\0';
}

static void build_font_path(void)
{
    snprintf(font_path, sizeof(font_path), "%s/lib/fonts/default.ttf", drive_root);
}

static void build_bg_cfg_path(void)
{
    snprintf(bg_cfg_path, sizeof(bg_cfg_path), "%s/lib/harp/wallpaper.cfg", drive_root);
}

static int sfx_enabled = 1;

static void load_sound_cfg(void)
{
    char path[96];
    snprintf(path, sizeof(path), "%s/lib/harp/sound.cfg", drive_root);
    FILE *fp = fopen(path, "r");
    if (!fp)
        return;
    char line[64];
    int vol = -1;
    while (fgets(line, sizeof(line), fp))
    {
        int v;
        if (sscanf(line, "volume=%d", &v) == 1)
            vol = v;
        else if (sscanf(line, "sfx=%d", &v) == 1)
            sfx_enabled = v != 0;
    }
    fclose(fp);
    if (vol < 0 || vol > 100)
        return;
    int dev = open("/dev/dsp", O_WRONLY);
    if (dev < 0)
        return;
    uint32_t pct = (uint32_t)vol;
    zen_ioctl(dev, 0x4103, &pct);
    close(dev);
}

static void refresh_sfx_enabled(void)
{
    char path[96];
    snprintf(path, sizeof(path), "%s/lib/harp/sound.cfg", drive_root);
    FILE *fp = fopen(path, "r");
    if (!fp)
        return;
    char line[64];
    int v;
    while (fgets(line, sizeof(line), fp))
        if (sscanf(line, "sfx=%d", &v) == 1)
            sfx_enabled = v != 0;
    fclose(fp);
}

static void play_sfx(const char *name)
{
    refresh_sfx_enabled();
    if (!sfx_enabled)
        return;
    char path[64];
    snprintf(path, sizeof(path), "%s/bin/sfx", drive_root);
    char *argv[3] = {path, (char *)name, NULL};
    zen_spawn(path, argv);
}

static void load_bg_path(void)
{
    snprintf(bg_path, sizeof(bg_path), "%s/lib/harp/bg1.jpg", drive_root);

    FILE *fp = fopen(bg_cfg_path, "r");
    if (!fp)
        return;

    char line[128];
    if (fgets(line, sizeof(line), fp))
    {
        char *p = trim_ws(line);
        if (*p)
        {
            strncpy(bg_path, p, sizeof(bg_path) - 1);
            bg_path[sizeof(bg_path) - 1] = '\0';
        }
    }
    fclose(fp);
}

static void save_bg_path(const char *path)
{
    char lib_dir[48];
    char harp_dir[64];
    snprintf(lib_dir, sizeof(lib_dir), "%s/lib", drive_root);
    snprintf(harp_dir, sizeof(harp_dir), "%s/lib/harp", drive_root);
    mkdir(lib_dir, 0755);
    mkdir(harp_dir, 0755);

    FILE *fp = fopen(bg_cfg_path, "w");
    if (!fp)
        return;
    fprintf(fp, "%s\n", path);
    fclose(fp);
}

static void build_screenshot_dir(void)
{
    snprintf(screenshot_dir, sizeof(screenshot_dir), "%s/lib/harp/scrshot", drive_root);
}

static void ensure_screenshot_dir(void)
{
    char lib_dir[48];
    char harp_dir[64];
    snprintf(lib_dir, sizeof(lib_dir), "%s/lib", drive_root);
    snprintf(harp_dir, sizeof(harp_dir), "%s/lib/harp", drive_root);
    mkdir(lib_dir, 0755);
    mkdir(harp_dir, 0755);
    mkdir(screenshot_dir, 0755);
}

static int save_screenshot(void)
{
    ensure_screenshot_dir();

    char path[112];
    struct stat st;
    int slot = 1;
    do
    {
        snprintf(path, sizeof(path), "%s/scrshot%d.png", screenshot_dir, slot++);
    } while (slot < 100000 && stat(path, &st) == 0);

    uint8_t *rgba = (uint8_t *)malloc((size_t)fb.width * (size_t)fb.height * 4);
    if (!rgba)
        return 0;

    for (uint32_t y = 0; y < fb.height; y++)
    {
        const uint32_t *src = (const uint32_t *)((const uint8_t *)(uintptr_t)fb.addr + (size_t)y * fb.pitch);
        uint8_t *dst = rgba + (size_t)y * (size_t)fb.width * 4;
        for (uint32_t x = 0; x < fb.width; x++)
        {
            uint32_t p = src[x];
            dst[x * 4 + 0] = (uint8_t)((p >> 16) & 0xFF);
            dst[x * 4 + 1] = (uint8_t)((p >> 8) & 0xFF);
            dst[x * 4 + 2] = (uint8_t)(p & 0xFF);
            dst[x * 4 + 3] = (uint8_t)((p >> 24) & 0xFF);
        }
    }

    int ok = stbi_write_png(path, (int)fb.width, (int)fb.height, 4, rgba, (int)fb.width * 4);
    free(rgba);
    return ok;
}

static int split_args(char *line, char *argv[], int max)
{
    int argc = 0;
    while (*line && argc < max - 1)
    {
        while (*line == ' ' || *line == '\t')
            line++;
        if (!*line)
            break;
        if (*line == '"')
        {
            line++;
            argv[argc++] = line;
            while (*line && *line != '"')
                line++;
            if (*line)
                *line++ = '\0';
        }
        else
        {
            argv[argc++] = line;
            while (*line && *line != ' ' && *line != '\t')
                line++;
            if (*line)
                *line++ = '\0';
        }
    }
    argv[argc] = NULL;
    return argc;
}

static void launch_launcher_app(int idx)
{
    fprintf(stderr, "[Harp] launch requested: idx=%d\n", idx);

    if (idx < 0 || idx >= launcher_app_count)
    {
        fprintf(stderr, "[Harp] Invalid app index\n");
        return;
    }

    launcher_app_t *app = &launcher_apps[idx];

    fprintf(stderr, "[Harp] active=%d\n", app->active);
    fprintf(stderr, "[Harp] path='%s'\n", app->path);
    fprintf(stderr, "[Harp] args='%s'\n", app->args);

    if (!app->active)
        return;

    char argsbuf[96];
    snprintf(argsbuf, sizeof(argsbuf), "%s", app->args);

    char *argv[18];
    int argc = 0;

    argv[argc++] = app->path;
    argc += split_args(argsbuf, argv + argc, 18 - argc);
    argv[argc] = NULL;

    for (int i = 0; i < argc; i++)
        fprintf(stderr, "[Harp] argv[%d]='%s'\n", i, argv[i]);

    fprintf(stderr, "[Harp] Calling zen_spawn...\n");

    int pid = zen_spawn(app->path, argv);

    fprintf(stderr, "[Harp] zen_spawn returned %d\n", pid);

    if (pid < 0)
        return;

    zen_set_focus(pid);
    play_sfx("launch");
}

static void box_blur_h(uint32_t *src, uint32_t *dst, int w, int h, int r)
{
    int diam = 2 * r + 1;
    for (int y = 0; y < h; y++)
    {
        uint32_t *s = src + y * w, *d = dst + y * w;
        uint32_t sr = 0, sg = 0, sb = 0;
        for (int x = -r; x <= r; x++)
        {
            int sx = x < 0 ? 0 : (x >= w ? w - 1 : x);
            uint32_t p = s[sx];
            sr += (p >> 16) & 0xFF;
            sg += (p >> 8) & 0xFF;
            sb += p & 0xFF;
        }
        for (int x = 0; x < w; x++)
        {
            d[x] = 0xFF000000 | ((sr / diam) << 16) | ((sg / diam) << 8) | (sb / diam);
            int xl = x - r;
            if (xl < 0)
                xl = 0;
            int xr = x + r + 1;
            if (xr >= w)
                xr = w - 1;
            uint32_t pl = s[xl], pr = s[xr];
            sr += ((pr >> 16) & 0xFF) - ((pl >> 16) & 0xFF);
            sg += ((pr >> 8) & 0xFF) - ((pl >> 8) & 0xFF);
            sb += (pr & 0xFF) - (pl & 0xFF);
        }
    }
}

static void box_blur_v(uint32_t *src, uint32_t *dst, int w, int h, int r)
{
    int diam = 2 * r + 1;
    for (int x = 0; x < w; x++)
    {
        uint32_t sr = 0, sg = 0, sb = 0;
        for (int y = -r; y <= r; y++)
        {
            int sy = y < 0 ? 0 : (y >= h ? h - 1 : y);
            uint32_t p = src[sy * w + x];
            sr += (p >> 16) & 0xFF;
            sg += (p >> 8) & 0xFF;
            sb += p & 0xFF;
        }
        for (int y = 0; y < h; y++)
        {
            dst[y * w + x] = 0xFF000000 | ((sr / diam) << 16) | ((sg / diam) << 8) | (sb / diam);
            int yt = y - r;
            if (yt < 0)
                yt = 0;
            int yb = y + r + 1;
            if (yb >= h)
                yb = h - 1;
            uint32_t pt = src[yt * w + x], pb = src[yb * w + x];
            sr += ((pb >> 16) & 0xFF) - ((pt >> 16) & 0xFF);
            sg += ((pb >> 8) & 0xFF) - ((pt >> 8) & 0xFF);
            sb += (pb & 0xFF) - (pt & 0xFF);
        }
    }
}

#pragma pack(push, 1)
typedef struct
{
    uint8_t id_len;
    uint8_t cmap_type;
    uint8_t data_type;
    uint16_t cmap_origin;
    uint16_t cmap_length;
    uint8_t cmap_depth;
    uint16_t x_origin;
    uint16_t y_origin;
    uint16_t width;
    uint16_t height;
    uint8_t bpp;
    uint8_t descriptor;
} tga_hdr_t;
#pragma pack(pop)

static inline uint32_t tga_decode_pixel(const uint8_t *p, int bpp)
{
    if (bpp == 1)
    {
        uint8_t v = p[0];
        return 0xFF000000 | ((uint32_t)v << 16) | ((uint32_t)v << 8) | v;
    }
    uint8_t b = p[0], g = p[1], r = p[2];
    uint8_t a = (bpp == 4) ? p[3] : 0xFF;
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static uint32_t *tga_load(const char *path, int *out_w, int *out_h)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;

    tga_hdr_t h;
    if (fread(&h, sizeof(h), 1, f) != 1)
    {
        fclose(f);
        return NULL;
    }
    if (h.id_len)
        fseek(f, h.id_len, SEEK_CUR);

    uint32_t *cmap = NULL;
    if (h.cmap_type && h.cmap_length > 0)
    {
        int ce = h.cmap_depth >> 3;
        cmap = (uint32_t *)malloc(h.cmap_length * 4);
        if (cmap)
        {
            uint8_t ce_buf[4];
            for (int i = 0; i < h.cmap_length; i++)
            {
                fread(ce_buf, ce, 1, f);
                cmap[i] = tga_decode_pixel(ce_buf, ce);
            }
        }
        else
        {
            fseek(f, (long)h.cmap_length * (h.cmap_depth >> 3), SEEK_CUR);
        }
    }

    int iw = (int)h.width, ih = (int)h.height;

    int is_cmap = (h.data_type == 1 || h.data_type == 9);
    int img_bpp = is_cmap ? 1 : (h.bpp >> 3);
    if (iw <= 0 || ih <= 0 || (img_bpp != 1 && img_bpp != 3 && img_bpp != 4))
    {
        if (cmap)
            free(cmap);
        fclose(f);
        return NULL;
    }

    int flip_v = !(h.descriptor & 0x20);
    int sw = (int)SCR_W, sh = (int)SCR_H;
    int crop_w = iw < sw ? iw : sw;
    int crop_h = ih < sh ? ih : sh;
    int src_x0 = (iw - crop_w) / 2;
    int src_y0 = (ih - crop_h) / 2;
    int src_y1 = src_y0 + crop_h - 1;

    uint32_t *px = (uint32_t *)malloc(crop_w * crop_h * 4);
    uint8_t *row = (uint8_t *)malloc(iw * img_bpp);
    if (!px || !row)
    {
        free(px);
        free(row);
        if (cmap)
            free(cmap);
        fclose(f);
        return NULL;
    }

    if (h.data_type == 1 || h.data_type == 2 || h.data_type == 3)
    {
        long row_bytes = (long)iw * img_bpp;
        for (int y = 0; y < ih; y++)
        {
            int src_y = flip_v ? (ih - 1 - y) : y;
            if (src_y < src_y0 || src_y > src_y1)
            {
                fseek(f, row_bytes, SEEK_CUR);
                continue;
            }
            fread(row, img_bpp, iw, f);
            int dst_y = src_y - src_y0;
            for (int x = 0; x < crop_w; x++)
            {
                uint8_t *p = row + (src_x0 + x) * img_bpp;
                uint32_t c = (is_cmap && cmap) ? cmap[p[0] < h.cmap_length ? p[0] : 0]
                                               : tga_decode_pixel(p, img_bpp);
                px[dst_y * crop_w + x] = c;
            }
        }
    }
    else if (h.data_type == 9 || h.data_type == 10 || h.data_type == 11)
    {
        uint32_t *full = (uint32_t *)malloc(iw * ih * 4);
        if (!full)
        {
            free(px);
            free(row);
            if (cmap)
                free(cmap);
            fclose(f);
            return NULL;
        }
        int total = iw * ih, i = 0;
        uint8_t tmp[5];
        while (i < total)
        {
            fread(tmp, 1, 1, f);
            int rep = (tmp[0] & 0x7F) + 1;
            if (tmp[0] & 0x80)
            {
                fread(tmp + 1, img_bpp, 1, f);
                uint32_t c = (is_cmap && cmap) ? cmap[tmp[1] < h.cmap_length ? tmp[1] : 0]
                                               : tga_decode_pixel(tmp + 1, img_bpp);
                for (int k = 0; k < rep && i < total; k++, i++)
                {
                    int fy = flip_v ? (ih - 1 - i / iw) : i / iw;
                    full[fy * iw + (i % iw)] = c;
                }
            }
            else
            {
                for (int k = 0; k < rep && i < total; k++, i++)
                {
                    fread(tmp + 1, img_bpp, 1, f);
                    uint32_t c = (is_cmap && cmap) ? cmap[tmp[1] < h.cmap_length ? tmp[1] : 0]
                                                   : tga_decode_pixel(tmp + 1, img_bpp);
                    int fy = flip_v ? (ih - 1 - i / iw) : i / iw;
                    full[fy * iw + (i % iw)] = c;
                }
            }
        }
        for (int dy = 0; dy < crop_h; dy++)
            for (int dx = 0; dx < crop_w; dx++)
                px[dy * crop_w + dx] = full[(src_y0 + dy) * iw + (src_x0 + dx)];
        free(full);
    }
    else
    {
        free(px);
        free(row);
        if (cmap)
            free(cmap);
        fclose(f);
        return NULL;
    }

    free(row);
    if (cmap)
        free(cmap);
    fclose(f);
    *out_w = crop_w;
    *out_h = crop_h;
    return px;
}

static uint32_t *image_load(const char *path, int *out_w, int *out_h)
{
    const char *ext = strrchr(path, '.');
    if (ext && (!strcmp(ext, ".tga") || !strcmp(ext, ".TGA")))
        return tga_load(path, out_w, out_h);

    int iw = 0;
    int ih = 0;
    int comp = 0;
    uint8_t *rgba = stbi_load(path, &iw, &ih, &comp, 4);
    if (!rgba)
        return NULL;

    int sw = (int)SCR_W;
    int sh = (int)SCR_H;
    int crop_w = iw < sw ? iw : sw;
    int crop_h = ih < sh ? ih : sh;
    int src_x0 = (iw - crop_w) / 2;
    int src_y0 = (ih - crop_h) / 2;

    uint32_t *px = (uint32_t *)malloc(crop_w * crop_h * 4);
    if (!px)
    {
        stbi_image_free(rgba);
        return NULL;
    }

    for (int y = 0; y < crop_h; y++)
    {
        const uint8_t *src = rgba + ((size_t)(src_y0 + y) * (size_t)iw + (size_t)src_x0) * 4;
        uint32_t *dst = px + (size_t)y * (size_t)crop_w;
        for (int x = 0; x < crop_w; x++)
        {
            const uint8_t *p = src + (size_t)x * 4;
            uint32_t a = p[3];
            uint32_t r = p[0];
            uint32_t g = p[1];
            uint32_t b = p[2];
            if (a != 255)
            {
                r = (r * a) / 255;
                g = (g * a) / 255;
                b = (b * a) / 255;
            }
            dst[x] = 0xFF000000U | (r << 16) | (g << 8) | b;
        }
    }

    stbi_image_free(rgba);
    *out_w = crop_w;
    *out_h = crop_h;
    return px;
}

static void bake_bgbuf(void)
{
    int bw = 0, bh = 0;
    uint32_t *img = image_load(bg_path, &bw, &bh);
    bgbuf = (uint32_t *)malloc(SCR_W * SCR_H * 4);
    if (!bgbuf)
    {
        if (img)
            free(img);
        return;
    }
    for (uint32_t i = 0; i < SCR_W * SCR_H; i++)
        bgbuf[i] = 0xFF0E0E0E;
    if (img)
    {
        int ox = ((int)SCR_W - bw) / 2, oy = ((int)SCR_H - bh) / 2;
        for (int y = 0; y < bh; y++)
        {
            int dy = oy + y;
            if (dy < 0 || (uint32_t)dy >= SCR_H)
                continue;
            for (int x = 0; x < bw; x++)
            {
                int dx = ox + x;
                if (dx < 0 || (uint32_t)dx >= SCR_W)
                    continue;
                bgbuf[dy * SCR_W + dx] = img[y * bw + x] | 0xFF000000;
            }
        }
        free(img);
    }
}

static void poll_ipc(void)
{
    if (!ev_sock)
        return;
    wm_msg_t msg;
    uint32_t got = 0;
    while (socket_available(ev_sock) >= sizeof(msg))
    {
        socket_read(ev_sock, &msg, sizeof(msg), &got);
        if (got < sizeof(msg))
            break;

        if (msg.type == WM_MSG_REGISTER)
        {
            if (msg.w <= 0 || msg.h <= 0)
                continue;
            int slot = -1;
            for (int i = 0; i < MAX_WINDOWS; i++)
                if (!windows[i].active)
                {
                    slot = i;
                    break;
                }
            if (slot < 0)
                continue;
            window_t *w = &windows[slot];
            memset(w, 0, sizeof(*w));
            w->active = 1;
            w->pid = msg.pid;
            w->x = msg.x;
            w->y = msg.y;
            w->w = msg.w;
            w->h = msg.h;
            strncpy(w->title, msg.title, 63);
            w->title[63] = 0;
            snprintf(w->shmname, sizeof(w->shmname), "wm:shm_%u", msg.pid);
            snprintf(w->evname, sizeof(w->evname), "wm:ev_%u", msg.pid);
            shm_info_t si;

            if (zen_shm_open(w->shmname, &si) == 0 && si.addr &&
                si.size >= (uint64_t)(msg.w * msg.h * 4) * 2)
                w->shmbuf = (uint8_t *)si.addr;
            w->read_index = 0;
            socket_open(w->evname, &w->evsock);
            w->dirty_valid = 0;
            clamp_window(w);
            z_raise(slot);
            set_focused_window(slot);
            anim_window_start(slot, ANIM_OPEN);
            damage_all();
        }
        else if (msg.type == WM_MSG_DIRTY)
        {
            for (int i = 0; i < MAX_WINDOWS; i++)
            {
                if (!windows[i].active || windows[i].pid != msg.pid)
                    continue;
                windows[i].read_index = msg.buf_index;
                damage_rect(windows[i].x + windows[i].ax + msg.x,
                            windows[i].y + windows[i].ay + TITLEBAR_H + msg.y, msg.w, msg.h);
                break;
            }
        }
        else if (msg.type == WM_MSG_SET_FLAGS)
        {
            for (int i = 0; i < MAX_WINDOWS; i++)
            {
                if (!windows[i].active || windows[i].pid != msg.pid)
                    continue;
                windows[i].resizable = msg.buf_index & 1;
                windows[i].min_w = msg.x > 0 ? msg.x : 0;
                windows[i].min_h = msg.y > 0 ? msg.y : 0;
                break;
            }
        }
        else if (msg.type == WM_MSG_RESIZE_REQ)
        {
            for (int i = 0; i < MAX_WINDOWS; i++)
            {
                if (!windows[i].active || windows[i].pid != msg.pid)
                    continue;
                window_t *w = &windows[i];
                int nw = msg.w, nh = msg.h;
                if (nw <= 0 || nh <= 0 || nw > (int)SCR_W || nh > (int)SCR_H)
                    break;
                char nm[32];
                if (msg.buf_index == 0)
                    snprintf(nm, sizeof(nm), "wm:shm_%u", msg.pid);
                else
                    snprintf(nm, sizeof(nm), "wm:shm_%u_%u", msg.pid, (unsigned)msg.buf_index);
                if (strcmp(nm, w->shmname) == 0)
                    break;
                shm_info_t si;
                if (zen_shm_open(nm, &si) != 0 || !si.addr)
                    break;
                if (si.size < (uint64_t)nw * (uint64_t)nh * 8)
                {
                    zen_shm_close(nm);
                    break;
                }
                char old[32];
                strncpy(old, w->shmname, sizeof(old) - 1);
                old[sizeof(old) - 1] = 0;
                damage_window_idx(i);
                if (resize_win == i)
                {
                    if (resize_edges & RESIZE_L)
                        w->x += w->w - nw;
                    if (resize_edges & RESIZE_T)
                        w->y += w->h - nh;
                }
                w->shmbuf = (uint8_t *)si.addr;
                strncpy(w->shmname, nm, sizeof(w->shmname) - 1);
                w->shmname[sizeof(w->shmname) - 1] = 0;
                w->w = nw;
                w->h = nh;
                w->read_index = 0;
                w->rq_w = 0;
                zen_shm_close(old);
                clamp_window(w);
                damage_window_idx(i);
                break;
            }
        }
        else if (msg.type == WM_MSG_RETITLE)
        {
            for (int i = 0; i < MAX_WINDOWS; i++)
            {
                if (!windows[i].active || windows[i].pid != msg.pid)
                    continue;
                strncpy(windows[i].title, msg.title, 63);
                windows[i].title[63] = 0;
                damage_window_idx(i);
                damage_dash_row();
                break;
            }
        }
        else if (msg.type == WM_MSG_UNREGISTER)
        {
            for (int i = 0; i < MAX_WINDOWS; i++)
            {
                if (!windows[i].active || windows[i].pid != msg.pid)
                    continue;
                wm_close_window(i);
                play_sfx("close");
                damage_dash_row();
                break;
            }
        }
        else if (msg.type == WM_MSG_CAPTURE)
        {
            for (int i = 0; i < MAX_WINDOWS; i++)
            {
                if (!windows[i].active || windows[i].pid != msg.pid)
                    continue;
                if (msg.x && focused_win == i)
                {
                    captured_win = i;
                }
                else if (captured_win == i)
                {
                    captured_win = -1;
                }
                break;
            }
        }
        else if (msg.type == WM_MSG_RELOAD_BG)
        {
            reload_wallpaper();
        }
        else if (msg.type == WM_MSG_RELOAD_DOCK)
        {
            load_launcher_cfg();
            damage_all();
        }
    }
}

static void update_resize(int mx, int my)
{
    if (resize_win < 0 || !windows[resize_win].active)
    {
        resize_win = -1;
        resize_edges = 0;
        return;
    }
    window_t *w = &windows[resize_win];
    int dx = mx - resize_start_x, dy = my - resize_start_y;
    int nw = resize_base_w, nh = resize_base_h;
    if (resize_edges & RESIZE_R) nw += dx;
    if (resize_edges & RESIZE_L) nw -= dx;
    if (resize_edges & RESIZE_B) nh += dy;
    if (resize_edges & RESIZE_T) nh -= dy;
    int mnw = w->min_w > 0 ? w->min_w : 64;
    int mnh = w->min_h > 0 ? w->min_h : 64;
    int maxw = (int)SCR_W;
    int maxh = (int)SCR_H - TITLEBAR_H;
    if (nw < mnw) nw = mnw;
    if (nh < mnh) nh = mnh;
    if (nw > maxw) nw = maxw;
    if (nh > maxh) nh = maxh;
    if (nw == w->w && nh == w->h)
        return;
    uint32_t now = anim_now();
    if (w->rq_w && now - w->rq_t < 300)
        return;
    harp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = HARP_EVENT_RESIZE;
    ev.w = nw;
    ev.h = nh;
    send_window_event(w, &ev);
    w->rq_w = nw;
    w->rq_h = nh;
    w->rq_t = now;
}

static int task_alive(uint32_t pid)
{
    task_info_t infos[TASK_SNAPSHOT_MAX];
    int count = zen_list_tasks(infos, TASK_SNAPSHOT_MAX);

    if (count <= 0)
        return 0;

    for (int i = 0; i < count; i++)
    {
        if (infos[i].pid == pid)
            return 1;
    }

    return 0;
}

#define CFG_HEADER "#harp-cfg 4"

static void write_default_cfg(FILE *fp)
{
    fprintf(fp, "%s\n", CFG_HEADER);
    fprintf(fp, "# path;color;label;args;icon;dock;name\n");
    fprintf(fp, "%s/bin/console;0x2F6FED;CON;;Console;1;Console\n", drive_root);
    fprintf(fp, "%s/bin/classicube;0x191970;MC;;ClassiCube;1;ClassiCube\n", drive_root);
    fprintf(fp, "%s/bin/netsurf;0x2D7FF9;NET;;Netsurf;0;Netsurf\n", drive_root);
    fprintf(fp, "%s/bin/surf;0x2D7FF9;SRF;;Surf;1;Surf\n", drive_root);
    fprintf(fp, "%s/bin/qtfm;0xE0A030;FM;;Files;1;Files\n", drive_root);
    fprintf(fp, "%s/bin/calculator;0x4A4A52;CAL;;Calculator;1;Calculator\n", drive_root);
    fprintf(fp, "%s/bin/calendar;0x2D6CDF;CAL;;Calendar;1;Calendar\n", drive_root);
    fprintf(fp, "%s/bin/mpv;0x691F69;MPV;;Mpv;1;Media Player\n", drive_root);
    fprintf(fp, "%s/bin/glance;0xE0A030;SHF;;Glance;1;Glance\n", drive_root);
    fprintf(fp, "%s/bin/procman;0x424242;CFG;;Proc Manager;1;Process Manager\n", drive_root);
    fprintf(fp, "%s/bin/settings;0x424242;CFG;;Settings;1;Settings\n", drive_root);
    fprintf(fp, "%s/bin/doom;0xD62828;GUN;;DOOM;0;DOOM\n", drive_root);
    fprintf(fp, "%s/bin/lite-xl;0xD4A017;ED;;LiteXL;1;Lite XL\n", drive_root);
    fprintf(fp, "%s/bin/gltri;0xD62828;TST;;GLTri;0;OpenGL Demo\n", drive_root);
    fprintf(fp, "%s/bin/quake;0x8B4513;QKE;;Quake;1;Quake\n", drive_root);
    fprintf(fp, "%s/bin/typer;0x2E8B57;TYP;;Typer;1;Typer\n", drive_root);
    fprintf(fp, "%s/bin/welcome;0x2F6FED;HI;;Zen;0;Welcome\n", drive_root);
    fprintf(fp, "%s/bin/ink;0x8E44AD;INK;;Ink;0;Ink\n", drive_root);
    fprintf(fp, "%s/bin/vault;0xA0522D;VLT;;Vault;0;Vault\n", drive_root);
    fprintf(fp, "%s/bin/puzzles;0x8A4FBF;PZL;;Puzzles;0;Puzzles\n", drive_root);
    fprintf(fp, "%s/bin/mupdf;0xB03060;PDF;;MuPDF;0;MuPDF\n", drive_root);
    fprintf(fp, "%s/bin/sysinfo;0x1F6F8B;SYS;;System Info;0;System Info\n", drive_root);
    fprintf(fp, "%s/bin/celestia;0x1B2A4A;CEL;;Celestia;0;Celestia\n", drive_root);
    fprintf(fp, "%s/bin/solvespace;0x2E6F6F;CAD;;Solvespace;0;SolveSpace\n", drive_root);
    fprintf(fp, "%s/bin/goxel;0x3F7D3F;VOX;;Goxel;0;Goxel\n", drive_root);
    fprintf(fp, "%s/bin/milkytracker;0x5A4A8A;MOD;;Milky Tracker;0;MilkyTracker\n", drive_root);
    fprintf(fp, "%s/bin/qemu;0xC2621A;VM;;QEMU;0;QEMU\n", drive_root);
    fprintf(fp, "%s/bin/heimer;0x2B579A;MAP;;Heimer;0;Heimer\n", drive_root);
    fprintf(fp, "%s/bin/svgview;0x0F766E;SVG;;SVGView;0;SVG Viewer\n", drive_root);
}

static void ensure_launcher_cfg(void)
{
    snprintf(launcher_cfg_path, sizeof(launcher_cfg_path), "%s/lib/harp/harp.cfg", drive_root);
    FILE *fp = fopen(launcher_cfg_path, "r");
    if (fp)
    {
        char first[64] = "";
        if (fgets(first, sizeof(first), fp))
            trim_ws(first);
        fclose(fp);
        if (strcmp(first, CFG_HEADER) == 0)
            return;
        char bak[80];
        snprintf(bak, sizeof(bak), "%s.bak", launcher_cfg_path);
        remove(bak);
        rename(launcher_cfg_path, bak);
    }
    char sys_dir[48];
    char lib_dir[48];
    char harp_dir[64];
    snprintf(sys_dir, sizeof(sys_dir), "%s/sys", drive_root);
    snprintf(lib_dir, sizeof(lib_dir), "%s/lib", drive_root);
    snprintf(harp_dir, sizeof(harp_dir), "%s/lib/harp", drive_root);
    mkdir(sys_dir, 0755);
    mkdir(lib_dir, 0755);
    mkdir(harp_dir, 0755);
    fp = fopen(launcher_cfg_path, "w");
    if (!fp)
        return;
    write_default_cfg(fp);
    fclose(fp);
}

static void free_launcher_icons(void)
{
    for (int i = 0; i < MAX_LAUNCH_APPS; i++)
    {
        img_free((img_t *)launcher_apps[i].icon_dock);
        img_free((img_t *)launcher_apps[i].icon_menu);
        launcher_apps[i].icon_dock = NULL;
        launcher_apps[i].icon_menu = NULL;
    }
}

static int icon_name_is_none(const char *n)
{
    return !n[0] || !strcmp(n, "-") || !strcmp(n, "none") || !strcmp(n, "text") || !strcmp(n, "NONE");
}

static void resolve_app_symbol(launcher_app_t *app)
{
    app->symbol[0] = 0;
    if (app->icon_dock || !strcmp(app->icon, "text") || !strcmp(app->icon, "none") || !strcmp(app->icon, "NONE"))
        return;
    const char *cand[3] = {
        !strncmp(app->icon, "ui:", 3) ? app->icon + 3 : "",
        app->name,
        path_basename(app->path),
    };
    for (int i = 0; i < 3; i++)
    {
        if (!cand[i][0])
            continue;
        const char *r = zicon_resolve(cand[i]);
        if (r)
        {
            snprintf(app->symbol, sizeof(app->symbol), "%s", r);
            return;
        }
    }
}

static void load_app_icons(launcher_app_t *app)
{
    if (icon_name_is_none(app->icon) || !strncmp(app->icon, "ui:", 3))
        return;
    char file[40];
    size_t j = 0;
    for (const char *p = app->icon; *p && j < sizeof(file) - 1; p++)
        file[j++] = (*p == ' ') ? '_' : *p;
    file[j] = 0;
    char path[128];
    snprintf(path, sizeof(path), "%s/lib/harp/icons/%s.png", drive_root, file);
    app->icon_dock = img_load_png(path, 48, 48);
    app->icon_menu = img_load_png(path, 72, 72);
    if (!app->icon_dock || !app->icon_menu)
    {
        img_free((img_t *)app->icon_dock);
        img_free((img_t *)app->icon_menu);
        app->icon_dock = NULL;
        app->icon_menu = NULL;
    }
}

static img_t theme_views[3];

static img_t *theme_view(int slot, const char *name, img_t *fallback)
{
    const zicon_t *ic = zicon_get(name, 48, ZICON_DEFAULT);
    if (!ic)
        return fallback;
    img_free(fallback);
    theme_views[slot].w = ic->w;
    theme_views[slot].h = ic->h;
    theme_views[slot].px = ic->px;
    return &theme_views[slot];
}

static void load_system_icons(void)
{
    char path[128];
    snprintf(path, sizeof(path), "%s/lib/harp/other/power.png", drive_root);
    img_t *power = img_load_png(path, 64, 64);
    snprintf(path, sizeof(path), "%s/lib/harp/other/restart.png", drive_root);
    img_t *restart = img_load_png(path, 64, 64);
    snprintf(path, sizeof(path), "%s/lib/harp/other/network.png", drive_root);
    img_t *network = img_load_png(path, 64, 64);
    snprintf(path, sizeof(path), "%s/lib/harp/icons/Start_Menu.png", drive_root);
    img_t *start = img_load_png(path, 48, 48);
    power = theme_view(0, "power", power);
    restart = theme_view(1, "sync", restart);
    network = theme_view(2, "network", network);
    draw_set_other_icons(power, restart, network, start);
}

static void load_launcher_cfg(void)
{
    free_launcher_icons();
    launcher_app_count = 0;
    dock_count = 0;
    memset(launcher_apps, 0, sizeof(launcher_apps));
    FILE *fp = fopen(launcher_cfg_path, "r");
    if (!fp)
        return;
    char line[320];
    while (launcher_app_count < MAX_LAUNCH_APPS && fgets(line, sizeof(line), fp))
    {
        char *p = trim_ws(line);
        if (*p == 0 || *p == '#')
            continue;
        char *f[7] = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
        int n = 0;
        char *cur = p;
        while (n < 7)
        {
            f[n++] = cur;
            char *sep = strchr(cur, ';');
            if (!sep || n == 7)
                break;
            *sep = 0;
            cur = sep + 1;
        }
        if (n < 3)
            continue;
        char *path = trim_ws(f[0]);
        char *color = trim_ws(f[1]);
        char *label = trim_ws(f[2]);
        char *args = n > 3 ? trim_ws(f[3]) : "";
        char *icon = n > 4 ? trim_ws(f[4]) : "";
        char *dock = n > 5 ? trim_ws(f[5]) : "1";
        char *name = n > 6 ? trim_ws(f[6]) : "";
        if (*path == 0)
            continue;
        while (path[0] == '/' && path[1] == '/')
            path++;
        launcher_app_t *app = &launcher_apps[launcher_app_count];
        memset(app, 0, sizeof(*app));
        strncpy(app->path, path, sizeof(app->path) - 1);
        if (!parse_launcher_color(color, &app->color))
            app->color = fallback_launcher_color(app->path);
        if (*label)
            set_launcher_label(app->label, label);
        else
            set_launcher_label(app->label, path_basename(app->path));
        strncpy(app->args, args, sizeof(app->args) - 1);
        strncpy(app->icon, icon, sizeof(app->icon) - 1);
        strncpy(app->name, *name ? name : path_basename(app->path), sizeof(app->name) - 1);
        app->dock = (*dock != '0');
        load_app_icons(app);
        resolve_app_symbol(app);
        app->active = 1;
        if (app->dock)
            dock_idx[dock_count++] = launcher_app_count;
        launcher_app_count++;
    }
    fclose(fp);
}

static void request_full_redraw(void)
{
    damage_all();
}

static void damage_dash_row(void)
{
    damage_rect(0, dash_area_top() - 24, (int)SCR_W, DASH_H + DASH_MARGIN + 32);
}

static void damage_window_idx(int idx)
{
    if (idx < 0 || idx >= MAX_WINDOWS)
        return;
    int x, y, w, h;
    anim_window_rect(&windows[idx], &x, &y, &w, &h);
    damage_rect(x, y, w, h);
}

static void bake_bgblur(void)
{
    if (!bgbuf)
        return;
    int bw = ((int)SCR_W + BLUR_SCALE - 1) / BLUR_SCALE;
    int bh = ((int)SCR_H + BLUR_SCALE - 1) / BLUR_SCALE;
    size_t px = (size_t)bw * bh;
    uint32_t *a = (uint32_t *)malloc(px * 4);
    uint32_t *b = (uint32_t *)malloc(px * 4);
    if (!a || !b)
    {
        free(a);
        free(b);
        return;
    }
    for (int y = 0; y < bh; y++)
    {
        for (int x = 0; x < bw; x++)
        {
            uint32_t r = 0, g = 0, bl = 0, n = 0;
            for (int sy = y * BLUR_SCALE; sy < (y + 1) * BLUR_SCALE && sy < (int)SCR_H; sy++)
            {
                for (int sx = x * BLUR_SCALE; sx < (x + 1) * BLUR_SCALE && sx < (int)SCR_W; sx++)
                {
                    uint32_t c = bgbuf[(size_t)sy * SCR_W + sx];
                    r += (c >> 16) & 0xFF;
                    g += (c >> 8) & 0xFF;
                    bl += c & 0xFF;
                    n++;
                }
            }
            a[(size_t)y * bw + x] = 0xFF000000U | ((r / n) << 16) | ((g / n) << 8) | (bl / n);
        }
    }
    int radius = BLUR_R / BLUR_SCALE > 0 ? BLUR_R / BLUR_SCALE : 1;
    for (int pass = 0; pass < 2; pass++)
    {
        box_blur_h(a, b, bw, bh, radius);
        box_blur_v(b, a, bw, bh, radius);
    }
    free(b);
    bgblur = a;
}

static void reload_wallpaper(void)
{
    load_bg_path();
    if (bgbuf)
    {
        free(bgbuf);
        bgbuf = NULL;
    }
    if (bgblur)
    {
        free(bgblur);
        bgblur = NULL;
    }
    bake_bgbuf();
    bake_bgblur();
    draw_init(backbuf, bgbuf, bgblur, s_font);
    request_full_redraw();
}

static void reap_dead_windows(void)
{
    int changed = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
    {
        if (!windows[i].active)
            continue;
        if (task_alive(windows[i].pid & 0xFFFFFFu))
            continue;
        wm_close_window(i);
        changed = 1;
        play_sfx("close");
    }
    if (changed)
        damage_dash_row();
}

static void fade_out_and_power(int restart)
{
    uint32_t t0 = anim_now();
    for (;;)
    {
        uint32_t n = anim_now() - t0;
        if (n >= 500)
            break;
        float e = ease_in_cubic((float)n / 500.0f);
        present_scaled((uint32_t *)(uintptr_t)fb.addr, fb.pitch, (int)((1.0f - 0.1f * e) * 256.0f), (int)((1.0f - e) * 256.0f));
    }
    present_scaled((uint32_t *)(uintptr_t)fb.addr, fb.pitch, 230, 0);
    if (zen_power(restart) == 0)
        for (;;)
            zen_sleep_ms(1000);
    if (restart)
        zen_reboot();
    else
        zen_shutdown();
}

static void lock_session(void)
{
    char who[64];
    ctx_close();
    if (menu_is_open())
        menu_close();
    drag_win = -1;
    dragging = 0;
    resize_win = -1;
    lock_run((uint32_t *)(uintptr_t)fb.addr, fb.pitch, backbuf, 0, who, sizeof(who));
    damage_all();
    compose_pending();
    dirty_all();
    push_to_fb((uint32_t *)(uintptr_t)fb.addr, input_ptr_x(), input_ptr_y(), fb.pitch);
}

static int parent_of(int pid)
{
    char path[32], buf[256];
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    int n = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    char *p = strrchr(buf, ')');
    int ppid = 0;
    if (!p || sscanf(p + 1, " %*c %d", &ppid) != 1)
        return 0;
    return ppid;
}

static void kill_apps(void)
{
    int pids[TASK_SNAPSHOT_MAX];
    int n = 0, self = (int)getpid();
    for (int i = 0; i < MAX_WINDOWS && n < TASK_SNAPSHOT_MAX; i++)
        if (windows[i].active)
        {
            int pid = (int)(windows[i].pid & 0xFFFFFFu);
            if (pid > 1 && pid != self)
                pids[n++] = pid;
        }
    for (int grew = 1; grew;)
    {
        grew = 0;
        DIR *d = opendir("/proc");
        if (!d)
            break;
        struct dirent *e;
        while ((e = readdir(d)) && n < TASK_SNAPSHOT_MAX)
        {
            int pid = atoi(e->d_name), known = 0;
            if (pid <= 1 || pid == self)
                continue;
            for (int i = 0; i < n; i++)
                known |= pids[i] == pid;
            if (known)
                continue;
            int parent = parent_of(pid), child = parent == self;
            for (int i = 0; i < n; i++)
                child |= pids[i] == parent;
            if (child)
            {
                pids[n++] = pid;
                grew = 1;
            }
        }
        closedir(d);
    }
    for (int i = 0; i < n; i++)
        zen_kill(pids[i], SIGTERM);
    zen_sleep_ms(300);
    for (int i = 0; i < n; i++)
        zen_kill(pids[i], SIGKILL);
}

static void logout_session(void)
{
    uint32_t t0 = anim_now();
    for (;;)
    {
        uint32_t n = anim_now() - t0;
        if (n >= 500)
            break;
        float e = ease_in_cubic((float)n / 500.0f);
        present_scaled((uint32_t *)(uintptr_t)fb.addr, fb.pitch, (int)((1.0f - 0.1f * e) * 256.0f), (int)((1.0f - e) * 256.0f));
    }
    present_scaled((uint32_t *)(uintptr_t)fb.addr, fb.pitch, 230, 0);
    kill_apps();
    for (int i = 0; i < MAX_WINDOWS; i++)
        wm_close_window(i);
    socket_close(ev_sock);
    socket_delete(WM_SOCK);
    exit(HARP_EXIT_LOGOUT);
}

static void minimize_window(int idx)
{
    windows[idx].minimized = 1;
    anim_window_start(idx, ANIM_MIN);
    set_focused_window(z_top());
    damage_all();
}

static void restore_window(int idx)
{
    windows[idx].minimized = 0;
    z_raise(idx);
    set_focused_window(idx);
    anim_window_start(idx, ANIM_UNMIN);
    damage_all();
}

static void reap_spawned_children(void)
{
    int status = 0;
    while (waitpid(-1, &status, WNOHANG) > 0)
    {
        int code = (status >> 8) & 0xFF;
        if (code == 4 || code == 6 || code == 7 || code == 8 || code == 11)
            play_sfx("crash");
    }
}

int main(int argc, char *argv[])
{
    int greet_fd = -1;
    if (argc == 3 && !strcmp(argv[1], "--greet"))
    {
        greet_fd = atoi(argv[2]);
        argc = 1;
    }
    int unlocked = greet_fd < 0 && getenv("HARP_UNLOCKED");
    unsetenv("HARP_UNLOCKED");
    if (argc > 2)
    {
        printf("Invalid number of arguments passed.\n1 || 2 args expected.");
        return 1;
    }
    get_drive_root_from_cwd();
    build_font_path();
    if (greet_fd >= 0)
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    if (greet_fd >= 0)
        snprintf(bg_path, sizeof(bg_path), "/lib/harp/bg1.jpg");
    else
    {
        build_screenshot_dir();
        build_bg_cfg_path();
        ensure_launcher_cfg();
        load_launcher_cfg();
        desktop_scan(drive_root);
        if (argc == 2)
        {
            strncpy(bg_path, argv[1], sizeof(bg_path) - 1);
            bg_path[sizeof(bg_path) - 1] = '\0';
            save_bg_path(bg_path);
        }
        else
        {
            load_bg_path();
        }
    }
    if (zen_fbinfo(&fb) != 0)
        return 1;
    SCR_W = (uint32_t)fb.width;
    SCR_H = (uint32_t)fb.height;
    if (SCR_W == 0 || SCR_H == 0)
        return 1;

    backbuf = (uint32_t *)malloc(SCR_W * SCR_H * 4);
    if (!backbuf)
        return 1;

    wm_init();

    if (socket_create(WM_SOCK) < 0)
    {
        free(backbuf);
        write(STDERR_FILENO, "Harp is already running.\nMultiple instances cannot be run.", 58);
        return 1;
    }
    if (socket_open(WM_SOCK, &ev_sock) < 0 || !ev_sock)
    {
        socket_delete(WM_SOCK);
        free(backbuf);
        return 1;
    }

    zen_fbclaim();
    bake_bgbuf();
    bake_bgblur();

    s_font = font_load(font_path);
    if (!s_font && strcmp(font_path, "/lib/fonts/default.ttf") != 0)
        s_font = font_load("/lib/fonts/default.ttf");
    if (!s_font)
    {
        fprintf(stderr, "harp: failed to load font: %s\n", font_path);
        socket_close(ev_sock);
        socket_delete(WM_SOCK);
        free(backbuf);
        return 1;
    }
    font_prime_ascii(s_font, 11);
    font_prime_ascii(s_font, 16);

    draw_init(backbuf, bgbuf, bgblur, s_font);
    if (greet_fd < 0)
        load_system_icons();

    int kbd_fd = open("/dev/input/event0", O_RDONLY);
    int mouse_fd = open("/dev/input/event1", O_RDONLY);
    if (kbd_fd < 0 || mouse_fd < 0)
    {
        socket_close(ev_sock);
        socket_delete(WM_SOCK);
        free(backbuf);
        return 1;
    }
    input_init(kbd_fd, mouse_fd, SCR_W / 2, SCR_H / 2);
    if (greet_fd < 0)
        load_sound_cfg();
    if (!unlocked)
    {
        char who[64];
        int ok = lock_run((uint32_t *)(uintptr_t)fb.addr, fb.pitch, backbuf, greet_fd >= 0, who, sizeof(who));
        if (greet_fd >= 0)
        {
            if (ok)
                write(greet_fd, who, strlen(who));
            socket_close(ev_sock);
            socket_delete(WM_SOCK);
            return ok ? 0 : 1;
        }
        if (!ok)
        {
            socket_close(ev_sock);
            socket_delete(WM_SOCK);
            return 1;
        }
    }
    play_sfx("boot");

    damage_all();
    compose_pending();
    {
        uint32_t t0 = anim_now();
        for (;;)
        {
            uint32_t n = anim_now() - t0;
            if (n >= ANIM_STARTUP_MS)
                break;
            float e = ease_out_cubic((float)n / (float)ANIM_STARTUP_MS);
            present_scaled((uint32_t *)(uintptr_t)fb.addr, fb.pitch, (int)((0.86f + 0.14f * e) * 256.0f), (int)(e * 256.0f));
        }
    }
    dirty_all();
    push_to_fb((uint32_t *)(uintptr_t)fb.addr, input_ptr_x(), input_ptr_y(), fb.pitch);
    uint32_t prev_btn = 0;
    int prev_mx = -1, prev_my = -1;
    time_t clock_sec = 0;
    int ctx_swallow = 0;
    int reap_tick = 0;
    int hover_slot = -1;
    while (1)
    {
        reap_spawned_children();
        poll_ipc();
        input_pump_keyboard();
        input_pump_mouse();
        uint32_t mx = input_ptr_x();
        uint32_t my = input_ptr_y();
        {
            int ed = 0;
            if (resize_win >= 0)
                ed = resize_edges;
            else if (!dragging && !menu_is_visible() && !ctx_is_open())
            {
                int hw = win_at((int)mx, (int)my);
                if (hw >= 0 && hw == focused_win)
                    ed = resize_edges_at(hw, (int)mx, (int)my);
            }
            int lr = ed & (RESIZE_L | RESIZE_R), tb = ed & (RESIZE_T | RESIZE_B);
            if (!ed)
                cursor_kind = 0;
            else if (lr && tb)
                cursor_kind = ((lr == RESIZE_L) == (tb == RESIZE_T)) ? 3 : 4;
            else
                cursor_kind = lr ? 1 : 2;
        }
        uint8_t btn = input_ptr_btn();
        uint32_t mods = input_modifiers();
        int moved = ((int)mx != prev_mx || (int)my != prev_my);
        if (input_consume_super())
        {
            ctx_close();
            menu_toggle();
        }
        if (input_consume_lock())
            lock_session();
        input_set_kbd_grab(menu_is_visible() || ctx_is_open());
        if (input_consume_esc())
        {
            ctx_close();
            if (menu_is_open())
                menu_close();
        }
        int wheel = input_consume_wheel();
        if (wheel && menu_is_open())
            menu_scroll_by(wheel);
        if (input_consume_tab())
        {
            int start = -1;
            for (int i = 0; i < zcount; i++)
                if (zstack[i] == focused_win)
                {
                    start = i;
                    break;
                }
            for (int n = 1; n < zcount; n++)
            {
                int i = (start + n) % zcount;
                int idx = zstack[i];
                if (windows[idx].active && !windows[idx].minimized)
                {
                    z_raise(idx);
                    set_focused_window(idx);
                    damage_all();
                    break;
                }
            }
        }
        if (moved)
        {
            int hs = -1;
            int lb = launcher_btn_at((int)mx, (int)my);
            if (lb >= 0)
            {
                for (int k = 0; k < dock_count; k++)
                    if (dock_idx[k] == lb)
                        hs = k;
            }
            else if (start_btn_at((int)mx, (int)my) >= 0)
                hs = MAX_LAUNCH_APPS;
            if (hs != hover_slot)
            {
                if (hover_slot >= 0)
                    anim_hover_target(hover_slot, 0);
                if (hs >= 0)
                    anim_hover_target(hs, 1);
                hover_slot = hs;
            }
            if (menu_is_open())
                menu_hover((int)mx, (int)my);
            if (ctx_is_open())
                ctx_hover((int)mx, (int)my);
        }
        if ((btn & 4) && !(prev_btn & 4) && !menu_is_visible())
        {
            int x = (int)mx, y = (int)my;
            int desktop = win_at(x, y) < 0 && y < dash_area_top() && screenshot_btn_at(x, y) < 0 &&
                          start_btn_at(x, y) < 0 && launcher_btn_at(x, y) < 0 && dash_btn_at(x, y) < 0;
            if (desktop)
            {
                ctx_open(x, y, desktop_context(x, y));
                ctx_swallow = 1;
            }
            else
                ctx_close();
        }
        if ((btn & 1) && !(prev_btn & 1))
        {
            drag_win = -1;
            int consumed = 0;
            if (ctx_is_open())
            {
                int action = ctx_click((int)mx, (int)my);
                if (action == CTX_SCREENSHOT)
                {
                    compose_pending();
                    save_screenshot();
                }
                else if (action != CTX_NONE)
                    desktop_action(action);
                ctx_swallow = 1;
                consumed = 1;
            }
            else if (menu_is_visible())
            {
                int app_idx = -1;
                int res = menu_click((int)mx, (int)my, &app_idx);
                if (res == MENU_LAUNCH)
                {
                    launch_launcher_app(app_idx);
                    menu_close();
                    consumed = 1;
                }
                else if (res == MENU_SHUTDOWN)
                {
                    fade_out_and_power(0);
                    consumed = 1;
                }
                else if (res == MENU_RESTART)
                {
                    fade_out_and_power(1);
                    consumed = 1;
                }
                else if (res == MENU_LOCK)
                {
                    lock_session();
                    consumed = 1;
                }
                else if (res == MENU_LOGOUT)
                {
                    logout_session();
                }
                else if (res == MENU_INSIDE)
                {
                    consumed = 1;
                }
                else if (res == MENU_OUTSIDE)
                {
                    menu_close();
                    if (start_btn_at((int)mx, (int)my) >= 0)
                        consumed = 1;
                }
                else
                {
                    consumed = 1;
                }
            }
            if (!consumed)
            {
                int clicked = win_at((int)mx, (int)my);
                int sb = screenshot_btn_at((int)mx, (int)my);
                int pb = start_btn_at((int)mx, (int)my);
                int lb = launcher_btn_at((int)mx, (int)my);
                int db = dash_btn_at((int)mx, (int)my);
                if (sb >= 0)
                {
                    save_screenshot();
                }
                else if (pb >= 0)
                {
                    menu_toggle();
                }
                else if (lb >= 0)
                {
                    launch_launcher_app(lb);
                }
                else if (db >= 0)
                {
                    if (windows[db].minimized)
                        restore_window(db);
                    else if (db == focused_win)
                        minimize_window(db);
                    else
                    {
                        z_raise(db);
                        set_focused_window(db);
                        damage_all();
                    }
                }
                else if (clicked < 0 && desktop_click((int)mx, (int)my))
                {
                }
                else if (clicked >= 0)
                {
                    int already = (clicked == focused_win);
                    int on_top = (z_top() == clicked);
                    if (!on_top || !already)
                    {
                        z_raise(clicked);
                        set_focused_window(clicked);
                        damage_all();
                    }
                    if (close_btn_at(clicked, (int)mx, (int)my) && already)
                    {
                        send_close_req(clicked);
                    }
                    else if (min_btn_at(clicked, (int)mx, (int)my) && already)
                    {
                        minimize_window(clicked);
                    }
                    else if (already && resize_edges_at(clicked, (int)mx, (int)my))
                    {
                        resize_win = clicked;
                        resize_edges = resize_edges_at(clicked, (int)mx, (int)my);
                        resize_start_x = (int)mx;
                        resize_start_y = (int)my;
                        resize_base_w = windows[clicked].w;
                        resize_base_h = windows[clicked].h;
                        windows[clicked].rq_w = 0;
                        dragging = 1;
                    }
                    else if (titlebar_at(clicked, (int)mx, (int)my) && already)
                    {
                        drag_win = clicked;
                        drag_start_x = (int)mx;
                        drag_start_y = (int)my;
                        drag_base_x = windows[clicked].x;
                        drag_base_y = windows[clicked].y;
                    }
                }
            }
        }
        if ((btn & 1) && drag_win >= 0 && moved)
        {
            int limit_y = dash_area_top() - TITLEBAR_H;
            int nx = drag_base_x + ((int)mx - drag_start_x);
            int ny = drag_base_y + ((int)my - drag_start_y);
            if (ny < 0)
                ny = 0;
            if (ny > limit_y)
                ny = limit_y;
            damage_window_idx(drag_win);
            windows[drag_win].x = nx;
            windows[drag_win].y = ny;
            damage_window_idx(drag_win);
            dragging = 1;
        }
        if ((btn & 1) && resize_win >= 0)
            update_resize((int)mx, (int)my);
        if (!(btn & 1) && (prev_btn & 1))
        {
            if (resize_win >= 0)
            {
                windows[resize_win].rq_w = 0;
                update_resize((int)mx, (int)my);
                resize_win = -1;
                resize_edges = 0;
            }
            if (drag_win >= 0)
            {
                damage_window_idx(drag_win);
                clamp_window(&windows[drag_win]);
                damage_window_idx(drag_win);
            }
            drag_win = -1;
            dragging = 0;
        }
        if (!btn)
            ctx_swallow = 0;
        int ui_block = menu_is_visible() || ctx_is_open() || ctx_swallow;
        int cw = ui_block ? -1
                          : ((captured_win >= 0 && windows[captured_win].active && !windows[captured_win].minimized)
                                 ? captured_win
                                 : client_window_at((int)mx, (int)my));
        if (captured_win >= 0 && cw == captured_win)
        {
            if (!dragging && moved)
            {
                int32_t dx = (int32_t)mx - prev_mx;
                int32_t dy = (int32_t)my - prev_my;
                send_mouse_raw_event(cw, dx, dy, mods);
            }
            if (!dragging)
            {
                uint8_t changed = btn ^ prev_btn;
                if (changed & 1)
                    send_mouse_event(cw, HARP_EVENT_MOUSE_BUTTON, BTN_LEFT, (btn & 1) ? 1 : 0, (int)mx, (int)my, mods);
                if (changed & 2)
                    send_mouse_event(cw, HARP_EVENT_MOUSE_BUTTON, BTN_MIDDLE, (btn & 2) ? 1 : 0, (int)mx, (int)my, mods);
                if (changed & 4)
                    send_mouse_event(cw, HARP_EVENT_MOUSE_BUTTON, BTN_RIGHT, (btn & 4) ? 1 : 0, (int)mx, (int)my, mods);
            }
        }
        else
        {
            if (!dragging && moved && cw >= 0)
                send_mouse_event(cw, HARP_EVENT_MOUSE_MOVE, 0, 0, (int)mx, (int)my, mods);
            if (!dragging && cw >= 0)
            {
                uint8_t changed = btn ^ prev_btn;
                if (changed & 1)
                    send_mouse_event(cw, HARP_EVENT_MOUSE_BUTTON, BTN_LEFT, (btn & 1) ? 1 : 0, (int)mx, (int)my, mods);
                if (changed & 2)
                    send_mouse_event(cw, HARP_EVENT_MOUSE_BUTTON, BTN_MIDDLE, (btn & 2) ? 1 : 0, (int)mx, (int)my, mods);
                if (changed & 4)
                    send_mouse_event(cw, HARP_EVENT_MOUSE_BUTTON, BTN_RIGHT, (btn & 4) ? 1 : 0, (int)mx, (int)my, mods);
            }
        }
        if (wheel && !ui_block && cw >= 0)
            send_mouse_event(cw, HARP_EVENT_MOUSE_WHEEL, 0, wheel, (int)mx, (int)my, mods);
        if (captured_win >= 0 && moved)
        {
            window_t *cwin = &windows[captured_win];
            uint32_t center_x = (uint32_t)(cwin->x + cwin->w / 2);
            uint32_t center_y = (uint32_t)(cwin->y + TITLEBAR_H + cwin->h / 2);
            input_set_ptr_pos(center_x, center_y);
            mx = center_x;
            my = center_y;
        }
        uint32_t now_ms = anim_now();
        struct timeval now;
        gettimeofday(&now, NULL);
        if (now.tv_sec != clock_sec)
        {
            clock_sec = now.tv_sec;
            int cx = 0, cy = 0, cwd = 0;
            clock_dash_layout(&cx, &cy, &cwd);
            damage_rect(cx, cy, cwd, DASH_H);
            menu_tick_second();
            if (!(clock_sec & 1))
                desktop_scan(drive_root);
        }
        anim_step(now_ms);
        if (damage_pending())
        {
            compose_pending();
            push_to_fb((uint32_t *)(uintptr_t)fb.addr, mx, my, fb.pitch);
        }
        else if (moved)
        {
            push_to_fb((uint32_t *)(uintptr_t)fb.addr, mx, my, fb.pitch);
        }
        int idle = !moved && btn == prev_btn;
        prev_btn = btn;
        prev_mx = (int)mx;
        prev_my = (int)my;
        if (++reap_tick >= 64)
        {
            reap_tick = 0;
            reap_dead_windows();
        }
        if (anim_active())
            input_wait(1);
        else if (idle)
            input_wait(4);
    }
    return 0;
}
