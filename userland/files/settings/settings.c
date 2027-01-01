/**
 *
 * @file : settings.c
 * @brief : ZenOS Settings - Nuklear app
 *          for managing boot apps, the Harp wallpaper + dock, power, and
 *          basic system info.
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

#include "../../userlib.h"
#include <dirent.h>
#include "nk_harp.h"
#include "zicon_nk.h"
#include "stb_image.h"
#include "stb_image_resize2.h"

#define WIN_W 800
#define WIN_H 600
#define NAV_W 52

#define DRIVE_ROOT ""
#define BOOT_PATH DRIVE_ROOT "/sys/init.run"
#define HARP_BG_DEFAULT DRIVE_ROOT "/lib/harp/bg1.jpg"

#define MAX_BOOT 40
#define MAX_DOCK 48
#define THUMB_W 240
#define THUMB_H 135

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                     s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    return s;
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

static int parse_hex_color(const char *s, uint32_t *out)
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
        *out = 0xFF000000u | value;
        return 1;
    }
    if (digits == 8)
    {
        *out = value;
        return 1;
    }
    return 0;
}

static struct nk_color u32_to_nkcolor(uint32_t c)
{
    return nk_rgb((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static const char *user_cfg(const char *user, const char *sys, int write)
{
    static char path[640];
    const char *home = getenv("HOME");
    if (home && home[0])
    {
        snprintf(path, sizeof(path), "%s/.harp-%s", home, user);
        if (write || !access(path, R_OK))
            return path;
    }
    snprintf(path, sizeof(path), "%s/lib/harp/%s", DRIVE_ROOT, sys);
    return path;
}

static void ensure_lib_harp_dir(void)
{
    mkdir(DRIVE_ROOT "/lib", 0755);
    mkdir(DRIVE_ROOT "/lib/harp", 0755);
}

static void clamp_text_len(char *s, int *len, size_t cap)
{
    if (!s || !len || cap == 0)
        return;
    if (*len < 0)
        *len = 0;
    if ((size_t)*len >= cap)
        *len = (int)cap - 1;
    s[*len] = 0;
    *len = (int)strlen(s);
}

static void clean_cfg_field(char *s, int *len, size_t cap, int allow_semicolon)
{
    clamp_text_len(s, len, cap);
    for (int i = 0; s[i]; i++)
    {
        if (s[i] == '\r' || s[i] == '\n' || (!allow_semicolon && s[i] == ';'))
            s[i] = ' ';
    }
    char *p = trim(s);
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    *len = (int)strlen(s);
}

enum
{
    PAGE_BOOT = 0,
    PAGE_WALLPAPER,
    PAGE_DOCK,
    PAGE_DESKTOP,
    PAGE_SOUND,
    PAGE_APPEARANCE,
    PAGE_POWER,
    PAGE_ABOUT,
    PAGE_USERS,
    PAGE_COUNT
};

static const char *page_names[PAGE_COUNT] = {
    "Boot Apps", "Wallpaper", "Dock", "Desktop", "Sound", "Appearance", "Power", "About PC", "Users"};

static const char *page_icons[PAGE_COUNT] = {
    "play", "image", "toolbar", "monitor", "volume", "brush", "power", "info", "user"};

static char appearance_status[96];

static int page = PAGE_BOOT;
static int about_redraw_tick = 0;

typedef struct
{
    char text[220];
    int len;
    int enabled;
    int is_comment;
} boot_entry_t;

static boot_entry_t boot_entries[MAX_BOOT];
static int boot_count = 0;
static char boot_status[80] = "";

static void load_boot(void)
{
    boot_count = 0;
    FILE *fp = fopen(BOOT_PATH, "r");
    if (!fp)
    {
        snprintf(boot_status, sizeof(boot_status), "No init.run found yet.");
        return;
    }

    char line[256];
    while (boot_count < MAX_BOOT && fgets(line, sizeof(line), fp))
    {
        char *p = trim(line);
        if (!*p)
            continue;

        boot_entry_t *e = &boot_entries[boot_count];
        memset(e, 0, sizeof(*e));

        if (*p == '#')
        {
            p++;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == '/' || *p == '!')
            {
                e->enabled = 0;
                e->is_comment = 0;
                strncpy(e->text, p, sizeof(e->text) - 1);
            }
            else
            {
                e->enabled = 1;
                e->is_comment = 1;
                strncpy(e->text, p, sizeof(e->text) - 1);
            }
        }
        else
        {
            e->enabled = 1;
            e->is_comment = 0;
            strncpy(e->text, p, sizeof(e->text) - 1);
        }
        e->len = (int)strlen(e->text);
        boot_count++;
    }
    fclose(fp);
    snprintf(boot_status, sizeof(boot_status), "Loaded %d entries.", boot_count);
}

#include "users_page.h"

static void save_boot(void)
{
    if (users_job.pid)
        return;
    strcpy(users_tmp, "/tmp/initrun.XXXXXX");
    int fd = mkstemp(users_tmp);
    FILE *fp = fd < 0 ? NULL : fdopen(fd, "w");
    if (!fp)
    {
        users_tmp[0] = '\0';
        snprintf(boot_status, sizeof(boot_status), "Save failed.");
        return;
    }
    for (int i = 0; i < boot_count; i++)
    {
        boot_entry_t *e = &boot_entries[i];
        e->text[e->len] = 0;
        if (e->is_comment)
            fprintf(fp, "# %s\n", e->text);
        else if (e->enabled)
            fprintf(fp, "%s\n", e->text);
        else
            fprintf(fp, "# %s\n", e->text);
    }
    fclose(fp);
    users_admin_run("Change startup applications", "/bin/cp", users_tmp, BOOT_PATH, NULL, "", "Saved. Applies on reboot.");
}

static void render_boot(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;

    zicon_nk_label(ctx, "play", ZICON_NK_SMALL, "Startup Applications (/sys/init.run)", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 16, 1);
    nk_label_colored(ctx, "Order matters. Unchecked entries are saved disabled.",
                     NK_TEXT_LEFT, nk_rgb(150, 150, 165));

    nk_layout_row_dynamic(ctx, 4, 1);
    nk_spacing(ctx, 1);

    int act_up = -1, act_down = -1, act_remove = -1;

    nk_layout_row_dynamic(ctx, 230, 1);
    if (nk_group_begin(ctx, "boot_list", NK_WINDOW_BORDER))
    {
        for (int i = 0; i < boot_count; i++)
        {
            boot_entry_t *e = &boot_entries[i];
            nk_layout_row_template_begin(ctx, 26);
            nk_layout_row_template_push_static(ctx, 22);
            nk_layout_row_template_push_static(ctx, 22);
            nk_layout_row_template_push_static(ctx, 22);
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, 22);
            nk_layout_row_template_end(ctx);

            if (zicon_nk_button(ctx, "chevron-up", ZICON_NK_SMALL) && i > 0)
                act_up = i;
            if (zicon_nk_button(ctx, "chevron-down", ZICON_NK_SMALL) && i < boot_count - 1)
                act_down = i;
            if (e->is_comment)
                nk_label(ctx, "#", NK_TEXT_CENTERED);
            else
                nk_checkbox_label(ctx, "", &e->enabled);
            nk_edit_string(ctx, NK_EDIT_FIELD, e->text, &e->len,
                           (int)sizeof(e->text) - 1, nk_filter_default);
            if (zicon_nk_button(ctx, "x", ZICON_NK_SMALL))
                act_remove = i;
        }
        nk_group_end(ctx);
    }

    if (act_up >= 0)
    {
        boot_entry_t tmp = boot_entries[act_up];
        boot_entries[act_up] = boot_entries[act_up - 1];
        boot_entries[act_up - 1] = tmp;
    }
    else if (act_down >= 0)
    {
        boot_entry_t tmp = boot_entries[act_down];
        boot_entries[act_down] = boot_entries[act_down + 1];
        boot_entries[act_down + 1] = tmp;
    }
    else if (act_remove >= 0)
    {
        for (int i = act_remove; i < boot_count - 1; i++)
            boot_entries[i] = boot_entries[i + 1];
        boot_count--;
    }

    nk_layout_row_dynamic(ctx, 4, 1);
    nk_spacing(ctx, 1);

    nk_layout_row_template_begin(ctx, 26);
    nk_layout_row_template_push_static(ctx, 36);
    nk_layout_row_template_push_static(ctx, 36);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);

    if (zicon_nk_button_tip(ctx, "plus", ZICON_NK_SMALL, "Add entry") && boot_count < MAX_BOOT)
    {
        boot_entry_t *e = &boot_entries[boot_count];
        memset(e, 0, sizeof(*e));
        strncpy(e->text, DRIVE_ROOT "/bin/", sizeof(e->text) - 1);
        e->len = (int)strlen(e->text);
        e->enabled = 1;
        boot_count++;
    }
    if (zicon_nk_button_tip(ctx, "floppy-disk", ZICON_NK_SMALL, "Save"))
        save_boot();
    nk_label(ctx, users_status[0] ? users_status : boot_status, NK_TEXT_LEFT);
}

static char wall_path[128] = HARP_BG_DEFAULT;
static int wall_path_len = (int)sizeof(HARP_BG_DEFAULT) - 1;
static char wall_status[100] = "";

static uint32_t thumb_pixels[THUMB_W * THUMB_H];
static int thumb_valid = 0;

static struct nk_rect g_preview_rect;
static int g_preview_show = 0;

static void generate_thumbnail(const char *path)
{
    thumb_valid = 0;
    int iw = 0, ih = 0, comp = 0;
    uint8_t *img = stbi_load(path, &iw, &ih, &comp, 4);
    if (!img)
        return;

    uint8_t *resized = (uint8_t *)malloc((size_t)THUMB_W * THUMB_H * 4);
    if (!resized)
    {
        stbi_image_free(img);
        return;
    }

    if (!stbir_resize_uint8_linear(img, iw, ih, 0, resized, THUMB_W, THUMB_H, 0, STBIR_RGBA))
    {
        stbi_image_free(img);
        free(resized);
        return;
    }
    stbi_image_free(img);

    for (int i = 0; i < THUMB_W * THUMB_H; i++)
    {
        uint8_t *p = resized + (size_t)i * 4;
        thumb_pixels[i] = 0xFF000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
    }
    free(resized);
    thumb_valid = 1;
}

static void load_wall(void)
{
    strncpy(wall_path, HARP_BG_DEFAULT, sizeof(wall_path) - 1);
    FILE *fp = fopen(user_cfg("wallpaper.cfg", "wallpaper.cfg", 0), "r");
    if (fp)
    {
        char line[128];
        if (fgets(line, sizeof(line), fp))
        {
            char *p = trim(line);
            if (*p)
                strncpy(wall_path, p, sizeof(wall_path) - 1);
        }
        fclose(fp);
    }
    wall_path[sizeof(wall_path) - 1] = 0;
    wall_path_len = (int)strlen(wall_path);
}

static void apply_wallpaper(nk_harp_t *nh)
{
    wall_path[wall_path_len] = 0;
    ensure_lib_harp_dir();
    FILE *fp = fopen(user_cfg("wallpaper.cfg", "wallpaper.cfg", 1), "w");
    if (!fp)
    {
        snprintf(wall_status, sizeof(wall_status), "Failed to save wallpaper config.");
        return;
    }
    fprintf(fp, "%s\n", wall_path);
    fclose(fp);

    generate_thumbnail(wall_path);
    harp_reload_wallpaper(nh->win);

    if (thumb_valid)
        snprintf(wall_status, sizeof(wall_status), "Applied.");
    else
        snprintf(wall_status, sizeof(wall_status),
                 "Image couldn't be read. Applied fallback background.");
}

static void render_wallpaper(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;

    zicon_nk_label(ctx, "image", ZICON_NK_SMALL, "Desktop Wallpaper", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 4, 1);
    nk_spacing(ctx, 1);

    nk_layout_row_template_begin(ctx, 26);
    nk_layout_row_template_push_static(ctx, 50);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    nk_label(ctx, "Path", NK_TEXT_LEFT);
    nk_edit_string(ctx, NK_EDIT_FIELD, wall_path, &wall_path_len,
                   (int)sizeof(wall_path) - 1, nk_filter_default);

    nk_layout_row_dynamic(ctx, 6, 1);
    nk_spacing(ctx, 1);

    nk_layout_row_template_begin(ctx, 26);
    nk_layout_row_template_push_static(ctx, 36);
    nk_layout_row_template_push_static(ctx, 170);
    nk_layout_row_template_end(ctx);
    if (zicon_nk_button_tip(ctx, "eye", ZICON_NK_SMALL, "Preview"))
    {
        wall_path[wall_path_len] = 0;
        generate_thumbnail(wall_path);
        if (!thumb_valid)
            snprintf(wall_status, sizeof(wall_status), "Couldn't read image - check the path.");
        else
            snprintf(wall_status, sizeof(wall_status), "Preview updated.");
    }
    if (zicon_nk_button_label(ctx, "check", ZICON_NK_SMALL, "Apply & Reload", NK_TEXT_CENTERED))
        apply_wallpaper(nh);

    nk_layout_row_dynamic(ctx, 4, 1);
    nk_spacing(ctx, 1);
    nk_layout_row_dynamic(ctx, 16, 1);
    nk_label_colored(ctx, wall_status, NK_TEXT_LEFT, nk_rgb(150, 200, 150));

    nk_layout_row_dynamic(ctx, 6, 1);
    nk_spacing(ctx, 1);

    if (thumb_valid)
    {
        nk_layout_row_static(ctx, THUMB_H, THUMB_W, 1);
        struct nk_rect b;
        if (nk_widget(&b, ctx) != NK_WIDGET_INVALID)
        {
            g_preview_rect = b;
            g_preview_show = 1;
        }
    }
    else
    {
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, "No preview available for this path.", NK_TEXT_LEFT, nk_rgb(200, 140, 140));
    }
}

typedef struct
{
    char path[128];
    int path_len;
    char color[16];
    int color_len;
    char label[8];
    int label_len;
    char args[96];
    int args_len;
    char name[32];
    int name_len;
    char icon[32];
    int icon_len;
    int dock;
} dock_entry_t;

static dock_entry_t dock_entries[MAX_DOCK];
static int dock_count = 0;
static char dock_status[96] = "";

static void load_dock(void)
{
    dock_count = 0;
    FILE *fp = fopen(user_cfg("dock.cfg", "harp.cfg", 0), "r");
    if (!fp)
    {
        snprintf(dock_status, sizeof(dock_status), "No dock config found yet.");
        return;
    }
    char line[320];
    while (dock_count < MAX_DOCK && fgets(line, sizeof(line), fp))
    {
        char *p = trim(line);
        if (!*p || *p == '#')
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

        char *path = trim(f[0]);
        if (!*path)
            continue;

        dock_entry_t *e = &dock_entries[dock_count];
        memset(e, 0, sizeof(*e));
        strncpy(e->path, path, sizeof(e->path) - 1);
        strncpy(e->color, trim(f[1]), sizeof(e->color) - 1);
        strncpy(e->label, trim(f[2]), sizeof(e->label) - 1);
        if (n > 3)
            strncpy(e->args, trim(f[3]), sizeof(e->args) - 1);
        if (n > 4)
            strncpy(e->icon, trim(f[4]), sizeof(e->icon) - 1);
        e->dock = (n > 5) ? (*trim(f[5]) != '0') : 1;
        if (n > 6)
            strncpy(e->name, trim(f[6]), sizeof(e->name) - 1);
        e->path_len = (int)strlen(e->path);
        e->color_len = (int)strlen(e->color);
        e->label_len = (int)strlen(e->label);
        e->args_len = (int)strlen(e->args);
        e->name_len = (int)strlen(e->name);
        e->icon_len = (int)strlen(e->icon);
        dock_count++;
    }
    fclose(fp);
    snprintf(dock_status, sizeof(dock_status), "Loaded %d app(s).", dock_count);
}

static void save_dock(nk_harp_t *nh)
{
    ensure_lib_harp_dir();
    FILE *fp = fopen(user_cfg("dock.cfg", "harp.cfg", 1), "w");
    if (!fp)
    {
        snprintf(dock_status, sizeof(dock_status), "Save failed.");
        return;
    }
    fprintf(fp, "#harp-cfg 4\n");
    fprintf(fp, "# path;color;label;args;icon;dock;name\n");
    fprintf(fp, "# icon : file name in /lib/harp/icons without .png (spaces become _), ui:name for a symbol from the icon theme, or - for auto\n");
    fprintf(fp, "# dock : 1 = pinned in the dock and listed in the app menu, 0 = app menu only\n");
    for (int i = 0; i < dock_count; i++)
    {
        dock_entry_t *e = &dock_entries[i];
        clean_cfg_field(e->path, &e->path_len, sizeof(e->path), 0);
        clean_cfg_field(e->color, &e->color_len, sizeof(e->color), 0);
        clean_cfg_field(e->label, &e->label_len, sizeof(e->label), 0);
        clean_cfg_field(e->args, &e->args_len, sizeof(e->args), 0);
        if (e->label_len > 3)
        {
            e->label_len = 3;
            e->label[3] = 0;
        }
        if (!*e->color)
            strncpy(e->color, "0x3C3C50", sizeof(e->color) - 1);
        if (!*e->label)
            strncpy(e->label, "APP", sizeof(e->label) - 1);
        e->color_len = (int)strlen(e->color);
        e->label_len = (int)strlen(e->label);
        clean_cfg_field(e->name, &e->name_len, sizeof(e->name), 0);
        clean_cfg_field(e->icon, &e->icon_len, sizeof(e->icon), 0);
        if (!*e->icon)
            strncpy(e->icon, "-", sizeof(e->icon) - 1);
        e->icon_len = (int)strlen(e->icon);
        fprintf(fp, "%s;%s;%s;%s;%s;%d;%s\n", e->path, e->color, e->label, e->args,
                e->icon, e->dock ? 1 : 0, e->name);
    }
    fclose(fp);
    harp_reload_dock(nh->win);
    snprintf(dock_status, sizeof(dock_status), "Saved.");
}

static void render_dock(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;

    zicon_nk_label(ctx, "toolbar", ZICON_NK_SMALL, "Harp Dock", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 16, 1);
    nk_label_colored(ctx, "Up to 24 apps. Icon = name in /lib/harp/icons, ui:name for a symbol, - for auto. Dock pins it.",
                     NK_TEXT_LEFT, nk_rgb(150, 150, 165));

    nk_layout_row_dynamic(ctx, 4, 1);
    nk_spacing(ctx, 1);

    int act_up = -1, act_down = -1, act_remove = -1;

    nk_layout_row_dynamic(ctx, 350, 1);
    if (nk_group_begin(ctx, "dock_list", NK_WINDOW_BORDER))
    {
        if (dock_count == 0)
        {
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label(ctx, "No dock apps configured.", NK_TEXT_LEFT);
        }
        for (int i = 0; i < dock_count; i++)
        {
            dock_entry_t *e = &dock_entries[i];
            nk_layout_row_template_begin(ctx, 24);
            nk_layout_row_template_push_static(ctx, 20);
            nk_layout_row_template_push_static(ctx, 20);
            nk_layout_row_template_push_static(ctx, 20);
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, 82);
            nk_layout_row_template_push_static(ctx, 44);
            nk_layout_row_template_push_static(ctx, 20);
            nk_layout_row_template_end(ctx);

            if (zicon_nk_button(ctx, "chevron-up", ZICON_NK_SMALL) && i > 0)
                act_up = i;
            if (zicon_nk_button(ctx, "chevron-down", ZICON_NK_SMALL) && i < dock_count - 1)
                act_down = i;

            clamp_text_len(e->color, &e->color_len, sizeof(e->color));
            e->color[e->color_len] = 0;
            uint32_t swatch;
            if (!parse_hex_color(e->color, &swatch))
                swatch = 0xFF3C3C50u;
            nk_button_color(ctx, u32_to_nkcolor(swatch));

            nk_edit_string(ctx, NK_EDIT_FIELD, e->path, &e->path_len,
                           (int)sizeof(e->path) - 1, nk_filter_default);
            nk_edit_string(ctx, NK_EDIT_FIELD, e->color, &e->color_len,
                           (int)sizeof(e->color) - 1, nk_filter_default);
            if (e->label_len > 3)
                e->label_len = 3;
            nk_edit_string(ctx, NK_EDIT_FIELD, e->label, &e->label_len,
                           4, nk_filter_default);

            if (zicon_nk_button(ctx, "x", ZICON_NK_SMALL))
                act_remove = i;

            nk_layout_row_template_begin(ctx, 24);
            nk_layout_row_template_push_static(ctx, 60);
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_end(ctx);
            nk_label(ctx, "Args", NK_TEXT_RIGHT);
            nk_edit_string(ctx, NK_EDIT_FIELD, e->args, &e->args_len,
                           (int)sizeof(e->args) - 1, nk_filter_default);

            nk_layout_row_template_begin(ctx, 24);
            nk_layout_row_template_push_static(ctx, 60);
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, 40);
            nk_layout_row_template_push_dynamic(ctx);
            nk_layout_row_template_push_static(ctx, 64);
            nk_layout_row_template_end(ctx);
            nk_label(ctx, "Name", NK_TEXT_RIGHT);
            nk_edit_string(ctx, NK_EDIT_FIELD, e->name, &e->name_len,
                           (int)sizeof(e->name) - 1, nk_filter_default);
            nk_label(ctx, "Icon", NK_TEXT_RIGHT);
            nk_edit_string(ctx, NK_EDIT_FIELD, e->icon, &e->icon_len,
                           (int)sizeof(e->icon) - 1, nk_filter_default);
            nk_bool dock_on = e->dock ? 1 : 0;
            nk_checkbox_label(ctx, "Dock", &dock_on);
            e->dock = dock_on ? 1 : 0;
        }
        nk_group_end(ctx);
    }

    if (act_up >= 0)
    {
        dock_entry_t tmp = dock_entries[act_up];
        dock_entries[act_up] = dock_entries[act_up - 1];
        dock_entries[act_up - 1] = tmp;
    }
    else if (act_down >= 0)
    {
        dock_entry_t tmp = dock_entries[act_down];
        dock_entries[act_down] = dock_entries[act_down + 1];
        dock_entries[act_down + 1] = tmp;
    }
    else if (act_remove >= 0)
    {
        for (int i = act_remove; i < dock_count - 1; i++)
            dock_entries[i] = dock_entries[i + 1];
        dock_count--;
    }

    nk_layout_row_dynamic(ctx, 4, 1);
    nk_spacing(ctx, 1);

    nk_layout_row_template_begin(ctx, 26);
    nk_layout_row_template_push_static(ctx, 36);
    nk_layout_row_template_push_static(ctx, 200);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);

    if (zicon_nk_button_tip(ctx, "plus", ZICON_NK_SMALL, "Add app") && dock_count < MAX_DOCK)
    {
        dock_entry_t *e = &dock_entries[dock_count];
        memset(e, 0, sizeof(*e));
        strncpy(e->path, DRIVE_ROOT "/bin/", sizeof(e->path) - 1);
        strncpy(e->color, "0x3C3C50", sizeof(e->color) - 1);
        strncpy(e->label, "APP", sizeof(e->label) - 1);
        strncpy(e->name, "App", sizeof(e->name) - 1);
        strncpy(e->icon, "-", sizeof(e->icon) - 1);
        e->dock = 1;
        e->name_len = (int)strlen(e->name);
        e->icon_len = (int)strlen(e->icon);
        e->path_len = (int)strlen(e->path);
        e->color_len = (int)strlen(e->color);
        e->label_len = (int)strlen(e->label);
        dock_count++;
    }
    if (zicon_nk_button_label(ctx, "floppy-disk", ZICON_NK_SMALL, "Save & Reload Dock", NK_TEXT_CENTERED))
        save_dock(nh);
    nk_label(ctx, dock_status, NK_TEXT_LEFT);
}

static int power_confirm = 0;

static int snd_volume = 100;
static int snd_sfx = 1;
static int snd_loaded = 0;
static int snd_dirty = 0;
static char snd_status[64] = "";

static int snd_dev_ioctl(unsigned long req, uint32_t *val)
{
    int dev = open("/dev/dsp", O_WRONLY);
    if (dev < 0)
        return -1;
    int rc = zen_ioctl(dev, req, val);
    close(dev);
    return rc;
}

static void load_sound(void)
{
    snd_loaded = 1;
    uint32_t cur = 0;
    if (snd_dev_ioctl(0x4104, &cur) == 0)
        snd_volume = (int)cur;
    else
        snprintf(snd_status, sizeof(snd_status), "No sound device found");
    FILE *fp = fopen(user_cfg("sound.cfg", "sound.cfg", 0), "r");
    if (!fp)
        return;
    char line[64];
    while (fgets(line, sizeof(line), fp))
    {
        int v;
        if (sscanf(line, "sfx=%d", &v) == 1)
            snd_sfx = v != 0;
    }
    fclose(fp);
}

static void save_sound(void)
{
    ensure_lib_harp_dir();
    FILE *fp = fopen(user_cfg("sound.cfg", "sound.cfg", 1), "w");
    if (!fp)
    {
        snprintf(snd_status, sizeof(snd_status), "Could not save settings");
        return;
    }
    fprintf(fp, "volume=%d\nsfx=%d\n", snd_volume, snd_sfx);
    fclose(fp);
}

static void play_test_sound(void)
{
    char *argv[3] = {"/bin/sfx", "notify", NULL};
    zen_spawn("/bin/sfx", argv);
}

static void render_sound(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    if (!snd_loaded)
        load_sound();
    while (waitpid(-1, NULL, WNOHANG) > 0)
    {
    }

    zicon_nk_label(ctx, "volume", ZICON_NK_SMALL, "Sound", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 16, 1);
    nk_spacing(ctx, 1);

    char buf[32];
    snprintf(buf, sizeof(buf), "Volume: %d%%", snd_volume);
    nk_layout_row_dynamic(ctx, 20, 1);
    nk_label(ctx, buf, NK_TEXT_LEFT);
    nk_layout_row_dynamic(ctx, 28, 1);
    int before = snd_volume;
    nk_slider_int(ctx, 0, &snd_volume, 100, 1);
    if (snd_volume != before)
    {
        uint32_t v = (uint32_t)snd_volume;
        snd_dev_ioctl(0x4103, &v);
        snd_dirty = 1;
    }
    else if (snd_dirty)
    {
        save_sound();
        snd_dirty = 0;
    }

    nk_layout_row_dynamic(ctx, 10, 1);
    nk_spacing(ctx, 1);
    nk_layout_row_dynamic(ctx, 26, 1);
    int sfx_before = snd_sfx;
    nk_checkbox_label(ctx, "Play system sounds (launch, close, crash)", &snd_sfx);
    if (snd_sfx != sfx_before)
        save_sound();

    nk_layout_row_dynamic(ctx, 10, 1);
    nk_spacing(ctx, 1);
    nk_layout_row_static(ctx, 34, 160, 1);
    if (zicon_nk_button_label(ctx, "play", ZICON_NK_SMALL, "Play test sound", NK_TEXT_CENTERED))
        play_test_sound();

    if (snd_status[0])
    {
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, snd_status, NK_TEXT_LEFT);
    }
}

static void render_power(nk_harp_t *nh)
{
    (void)nh;
    struct nk_context *ctx = &nh->ctx;

    zicon_nk_label(ctx, "power", ZICON_NK_SMALL, "Power", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 16, 1);
    nk_spacing(ctx, 1);

    if (power_confirm == 0)
    {
        nk_layout_row_static(ctx, 34, 160, 2);
        if (zicon_nk_button_label(ctx, "power", ZICON_NK_SMALL, "Shut Down", NK_TEXT_CENTERED))
            power_confirm = 1;
        if (zicon_nk_button_label(ctx, "sync", ZICON_NK_SMALL, "Reboot", NK_TEXT_CENTERED))
            power_confirm = 2;
    }
    else
    {
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label(ctx, power_confirm == 1 ? "Shut down ZenOS now?" : "Reboot ZenOS now?", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 6, 1);
        nk_spacing(ctx, 1);
        nk_layout_row_static(ctx, 30, 120, 2);
        if (zicon_nk_button_label(ctx, "check", ZICON_NK_SMALL, "Confirm", NK_TEXT_CENTERED))
        {
            if (power_confirm == 1)
                zen_shutdown();
            else
                zen_reboot();
        }
        if (zicon_nk_button_label(ctx, "x", ZICON_NK_SMALL, "Cancel", NK_TEXT_CENTERED))
            power_confirm = 0;
    }
}

static void about_row(struct nk_context *ctx, const char *k, const char *v)
{
    nk_layout_row_static(ctx, 22, 160, 2);
    nk_label(ctx, k, NK_TEXT_LEFT);
    nk_label(ctx, v, NK_TEXT_LEFT);
}

static void render_about(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;

    utsname_t u;
    memset(&u, 0, sizeof(u));
    uname(&u);
    fb_info_t fb;
    memset(&fb, 0, sizeof(fb));
    zen_fbinfo(&fb);
    struct sysinfo si;
    memset(&si, 0, sizeof(si));
    sysinfo(&si);
    zen_cpustat_t cs;
    memset(&cs, 0, sizeof(cs));
    int ncpu = zen_cpustat(&cs) == 0 && cs.ncpu > 0 ? (int)cs.ncpu : get_nprocs();
    if (ncpu > 16)
        ncpu = 16;

    char line_res[64];
    snprintf(line_res, sizeof(line_res), "%llu x %llu, %u bpp",
             (unsigned long long)fb.width, (unsigned long long)fb.height, fb.bpp);

    long up = (long)si.uptime;
    char line_up[48];
    snprintf(line_up, sizeof(line_up), "%ldh %ldm %lds",
             up / 3600, (up % 3600) / 60, up % 60);

    unsigned long total_mb = si.totalram / 1024 / 1024;
    unsigned long free_mb = si.freeram / 1024 / 1024;
    unsigned long used_mb = total_mb > free_mb ? total_mb - free_mb : 0;

    char line_ram[64];
    snprintf(line_ram, sizeof(line_ram), "%lu MB / %lu MB", used_mb, total_mb);
    char line_cpu[24];
    snprintf(line_cpu, sizeof(line_cpu), "%d", ncpu);
    char line_procs[24];
    snprintf(line_procs, sizeof(line_procs), "%u", si.procs);
    char line_load[64];
    {
        unsigned long l[3];
        for (int i = 0; i < 3; i++)
            l[i] = (unsigned long)(((si.loads[i] & 0xFFFFUL) * 100UL) >> 16);
        snprintf(line_load, sizeof(line_load), "%lu.%02lu, %lu.%02lu, %lu.%02lu",
                 (unsigned long)(si.loads[0] >> 16), l[0],
                 (unsigned long)(si.loads[1] >> 16), l[1],
                 (unsigned long)(si.loads[2] >> 16), l[2]);
    }

    zicon_nk_label(ctx, "info", ZICON_NK_SMALL, "About This PC", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 6, 1);
    nk_spacing(ctx, 1);

    nk_layout_row_dynamic(ctx, 400, 1);
    if (nk_group_begin(ctx, "about_group", NK_WINDOW_BORDER))
    {
        about_row(ctx, "System", u.sysname);
        about_row(ctx, "Host name", u.nodename);
        about_row(ctx, "Release", u.release);
        about_row(ctx, "Version", u.version);
        about_row(ctx, "Machine", u.machine);
        about_row(ctx, "Display", line_res);
        about_row(ctx, "CPUs", line_cpu);
        about_row(ctx, "Memory", line_ram);
        about_row(ctx, "Uptime", line_up);
        about_row(ctx, "Processes", line_procs);
        about_row(ctx, "Load average", line_load);
        nk_layout_row_dynamic(ctx, 22, 1);
        nk_label(ctx, "CPU busy", NK_TEXT_LEFT);
        for (int i = 0; i < ncpu; i += 2)
        {
            nk_layout_row_dynamic(ctx, 22, 2);
            for (int j = i; j < i + 2; j++)
            {
                if (j < ncpu)
                {
                    char cell[32];
                    snprintf(cell, sizeof(cell), "CPU %d: %u%%", j, cs.busy_pct[j]);
                    nk_label(ctx, cell, NK_TEXT_LEFT);
                }
                else
                    nk_spacing(ctx, 1);
            }
        }
        nk_group_end(ctx);
    }
}

#include "desktop_page.h"

static void render_nav(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    nk_layout_row_dynamic(ctx, 36, 1);
    for (int i = 0; i < PAGE_COUNT; i++)
    {
        nk_bool sel = page == i;
        if (zicon_nk_selectable_tip(ctx, page_icons[i], ZICON_NK_MEDIUM, page_names[i], &sel))
            page = i;
    }
}

#define MAX_FONTS 32

static char fonts[MAX_FONTS][128];
static int font_count;
static char look_font[128] = "default.ttf";
static int look_blur = 1;
static int look_loaded;

static void load_look(void)
{
    look_loaded = 1;
    DIR *dir = opendir(DRIVE_ROOT "/lib/fonts");
    struct dirent *e;
    while (dir && font_count < MAX_FONTS && (e = readdir(dir)))
    {
        const char *ext = strrchr(e->d_name, '.');
        if (ext && !strcmp(ext, ".ttf") && strlen(e->d_name) < sizeof(fonts[0]))
            strcpy(fonts[font_count++], e->d_name);
    }
    if (dir)
        closedir(dir);
    FILE *fp = fopen(user_cfg("appearance.cfg", "appearance.cfg", 0), "r");
    if (!fp)
        return;
    char line[320];
    while (fgets(line, sizeof(line), fp))
    {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strncmp(line, "font=", 5) && line[5])
            snprintf(look_font, sizeof(look_font), "%s", line + 5);
        else if (!strncmp(line, "blur=", 5))
            look_blur = atoi(line + 5) != 0;
    }
    fclose(fp);
}

static void save_look(nk_harp_t *nh)
{
    ensure_lib_harp_dir();
    FILE *fp = fopen(user_cfg("appearance.cfg", "appearance.cfg", 1), "w");
    if (!fp)
    {
        snprintf(appearance_status, sizeof(appearance_status), "Could not save settings");
        return;
    }
    fprintf(fp, "font=%s\nblur=%d\n", look_font, look_blur);
    fclose(fp);
    harp_reload_wallpaper(nh->win);
    snprintf(appearance_status, sizeof(appearance_status), "Applied.");
}

static void render_look(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    if (!look_loaded)
        load_look();

    nk_layout_row_dynamic(ctx, 26, 1);
    int before = look_blur;
    nk_checkbox_label(ctx, "Blur effects (turn off for opaque panels and less CPU use)", &look_blur);
    if (look_blur != before)
        save_look(nh);

    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label(ctx, "Desktop font", NK_TEXT_LEFT);
    if (font_count)
    {
        const char *items[MAX_FONTS];
        int sel = 0;
        for (int i = 0; i < font_count; i++)
        {
            items[i] = fonts[i];
            if (!strcmp(look_font, fonts[i]))
                sel = i;
        }
        nk_layout_row_static(ctx, 28, 260, 1);
        int now = nk_combo(ctx, items, font_count, sel, 24, nk_vec2(260, 220));
        if (now != sel)
        {
            snprintf(look_font, sizeof(look_font), "%s", fonts[now]);
            save_look(nh);
        }
    }
    nk_layout_row_dynamic(ctx, 8, 1);
    nk_spacing(ctx, 1);
}

static void render_appearance(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    static const char *sample[] = {"folder", "file-text", "image", "settings", "terminal", "globe",
                                   "gamepad", "calculator", "clock", "volume", "wifi", "power"};

    render_look(nh);

    zicon_nk_label(ctx, "brush", ZICON_NK_SMALL, "Icon Style", NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    nk_layout_row_dynamic(ctx, 16, 1);
    nk_label_colored(ctx, "Used by every app that draws ZenOS icons. Running apps pick it up on next launch.",
                     NK_TEXT_LEFT, nk_rgb(150, 150, 165));
    nk_layout_row_dynamic(ctx, 8, 1);
    nk_spacing(ctx, 1);

    zicon_style_t cur = zicon_get_style();
    for (int st = 0; st < 2; st++)
    {
        zicon_style_t style = st ? ZICON_SOLID : ZICON_LINE;
        nk_layout_row_dynamic(ctx, 26, 1);
        if (nk_option_label(ctx, st ? "Solid" : "Line", cur == style) && cur != style)
        {
            zicon_set_style(style);
            snprintf(appearance_status, sizeof(appearance_status),
                     zicon_save_style(style) == 0 ? "Saved to /sys/icons.conf." : "Applied, but /sys/icons.conf could not be written.");
        }
        nk_layout_row_static(ctx, 32, 32, 12);
        for (int i = 0; i < 12; i++)
            nk_image(ctx, zicon_nk_image_styled(sample[i], 32, style));
        nk_layout_row_dynamic(ctx, 8, 1);
        nk_spacing(ctx, 1);
    }

    if (appearance_status[0])
    {
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, appearance_status, NK_TEXT_LEFT, nk_rgb(150, 200, 150));
    }
}

static void blit_thumbnail(nk_harp_t *nh, struct nk_rect b)
{
    int x0 = (int)b.x, y0 = (int)b.y;
    int ww = nh->win->w, wh = nh->win->h;
    for (int y = 0; y < THUMB_H; y++)
    {
        int dy = y0 + y;
        if (dy < 0 || dy >= wh)
            continue;
        uint32_t *dst = nh->win->buf + (size_t)dy * ww;
        const uint32_t *src = thumb_pixels + (size_t)y * THUMB_W;
        for (int x = 0; x < THUMB_W; x++)
        {
            int dx = x0 + x;
            if (dx < 0 || dx >= ww)
                continue;
            dst[dx] = src[x];
        }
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
    load_wall();
    generate_thumbnail(wall_path);
    load_boot();
    load_dock();
    load_desktop();
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Settings", 90, 50, WIN_W, WIN_H,
                                 font_path);
    if (!nh)
        return 1;
    nk_harp_set_resizable(nh, 560, 400);

    while (!nh->close_req)
    {
        nk_harp_feed_events(nh);
        g_preview_show = 0;
        if (users_poll())
            nk_harp_request_redraw(nh);

        if (page == PAGE_ABOUT)
        {
            if (++about_redraw_tick >= 50)
            {
                about_redraw_tick = 0;
                nk_harp_request_redraw(nh);
            }
        }
        else
        {
            about_redraw_tick = 0;
        }

        if (nk_begin(&nh->ctx, "Settings",
                     nk_rect(0, 0, nh->win->w, nh->win->h),
                     NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR))
        {

            nk_layout_row_template_begin(&nh->ctx, nh->win->h - 16);
            nk_layout_row_template_push_static(&nh->ctx, NAV_W);
            nk_layout_row_template_push_dynamic(&nh->ctx);
            nk_layout_row_template_end(&nh->ctx);

            if (nk_group_begin(&nh->ctx, "nav", NK_WINDOW_BORDER))
            {
                render_nav(nh);
                nk_group_end(&nh->ctx);
            }

            if (nk_group_begin(&nh->ctx, "content", NK_WINDOW_BORDER))
            {
                switch (page)
                {
                case PAGE_BOOT:
                    render_boot(nh);
                    break;
                case PAGE_WALLPAPER:
                    render_wallpaper(nh);
                    break;
                case PAGE_DOCK:
                    render_dock(nh);
                    break;
                case PAGE_DESKTOP:
                    render_desktop(nh);
                    break;
                case PAGE_SOUND:
                    render_sound(nh);
                    break;
                case PAGE_APPEARANCE:
                    render_appearance(nh);
                    break;
                case PAGE_POWER:
                    render_power(nh);
                    break;
                case PAGE_ABOUT:
                    render_about(nh);
                    break;
                case PAGE_USERS:
                    render_users(nh);
                    break;
                }
                nk_group_end(&nh->ctx);
            }
        }
        nk_end(&nh->ctx);

        nk_harp_render(nh);

        if (nh->need_flush && page == PAGE_WALLPAPER && g_preview_show && thumb_valid)
            blit_thumbnail(nh, g_preview_rect);

        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }

    nk_harp_free(nh);
    return 0;
}