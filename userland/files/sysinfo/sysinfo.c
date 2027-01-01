#include <pwd.h>
#include <cpuid.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"

#define WIN_W 440
#define WIN_H 560
#define ROW 34

static void text_mid(struct nk_context *c, const struct nk_user_font *f, float x, float y, float w,
                     const char *s, struct nk_color fg)
{
    float tw = f->width(f->userdata, f->height, s, (int)strlen(s));
    nk_draw_text(nk_window_get_canvas(c), nk_rect(x + (w - tw) / 2, y, tw + 4, f->height + 4), s,
                 (int)strlen(s), f, nk_rgba(0, 0, 0, 0), fg);
}

static void row(struct nk_context *c, const struct nk_user_font *f, float x, float *y, float w,
                const char *key, const char *value)
{
    struct nk_command_buffer *cv = nk_window_get_canvas(c);
    float vw = f->width(f->userdata, f->height, value, (int)strlen(value));
    if (vw > w - 130)
        vw = w - 130;
    nk_fill_rect(cv, nk_rect(x, *y, w, ROW - 2), 8, nk_rgb(36, 39, 46));
    nk_draw_text(cv, nk_rect(x + 14, *y + 8, 110, f->height + 4), key, (int)strlen(key), f,
                 nk_rgba(0, 0, 0, 0), nk_rgb(154, 160, 168));
    nk_draw_text(cv, nk_rect(x + w - 14 - vw, *y + 8, vw + 2, f->height + 4), value, (int)strlen(value), f,
                 nk_rgba(0, 0, 0, 0), nk_rgb(242, 244, 246));
    *y += ROW;
}

static zicon_t load_logo(const char *path)
{
    zicon_t logo = {0, 0, 0, NULL};
    int w, h, n;
    unsigned char *rgba = stbi_load(path, &w, &h, &n, 4);
    if (!rgba)
        return logo;
    for (int i = 0; i < w * h; i++)
    {
        unsigned char t = rgba[i * 4];
        rgba[i * 4] = rgba[i * 4 + 2];
        rgba[i * 4 + 2] = t;
    }
    logo.w = w;
    logo.h = h;
    logo.px = (uint32_t *)rgba;
    return logo;
}

static void cpu_name(char *out, size_t n)
{
    unsigned int regs[12] = {0};
    for (unsigned int i = 0; i < 3; i++)
        __get_cpuid(0x80000002u + i, &regs[i * 4], &regs[i * 4 + 1], &regs[i * 4 + 2], &regs[i * 4 + 3]);
    char brand[49] = {0};
    memcpy(brand, regs, 48);
    const char *p = brand;
    while (*p == ' ')
        p++;
    snprintf(out, n, "%s", *p ? p : "x86_64");
}

int harp_configured_font_path(char *out, size_t size)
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

int main(void)
{
    if (!harp_online())
    {
        fputs("sysinfo: WM unreachable.\n", stderr);
        return 1;
    }
    utsname_t u;
    memset(&u, 0, sizeof(u));
    uname(&u);
    fb_info_t fb;
    memset(&fb, 0, sizeof(fb));
    zen_fbinfo(&fb);

    char display[48], cpu[64];
    snprintf(display, sizeof(display), "%llu x %llu", (unsigned long long)fb.width, (unsigned long long)fb.height);
    cpu_name(cpu, sizeof(cpu));
    struct passwd *pw = getpwuid(getuid());
    const char *user = pw ? pw->pw_name : "user";
    const char *home = pw ? pw->pw_dir : "/";
    const char *shell = pw ? pw->pw_shell : "/bin/sh";
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");

    nk_harp_t *nh = nk_harp_init("About", 180, 60, WIN_W, WIN_H, font_path);
    if (!nh)
        return 1;
    nk_harp_set_resizable(nh, 380, 540);

    zicon_t logos[2] = {load_logo("/lib/harp/harp1024.png"), load_logo("/lib/harp/zen1024.png")};
    static const char *const tabs[2] = {"ZenOS", "Harp"};
    static const char *const tags[2] = {"About this System", "Compositing System"};
    struct nk_context *c = &nh->ctx;
    struct nk_user_font big = nh->nk_font;
    big.height = 28;
    c->style.window.padding = nk_vec2(0, 0);
    int tab = 0;

    while (!nh->close_req)
    {
        nk_harp_feed_events(nh);
        float w = nh->win->w, h = nh->win->h;
        nk_window_set_bounds(c, "About", nk_rect(0, 0, w, h));
        if (nk_begin(c, "About", nk_rect(0, 0, w, h), NK_WINDOW_NO_SCROLLBAR))
        {
            struct nk_command_buffer *cv = nk_window_get_canvas(c);
            struct nk_rect bar = nk_rect(w / 2 - 110, 14, 220, 32);
            nk_fill_rect(cv, nk_rect(0, 0, w, h), 0, nk_rgb(28, 30, 36));
            nk_fill_rect(cv, bar, 10, nk_rgb(36, 39, 46));
            for (int t = 0; t < 2; t++)
            {
                struct nk_rect b = nk_rect(bar.x + 3 + t * 107, bar.y + 3, 107, 26);
                if (nk_input_is_mouse_click_in_rect(&c->input, NK_BUTTON_LEFT, b))
                    tab = t;
                if (t == tab)
                    nk_fill_rect(cv, b, 8, nk_rgb(10, 132, 255));
                text_mid(c, &nh->nk_font, b.x, b.y + 5, b.w, tabs[t], nk_rgb(242, 244, 246));
            }
            if (logos[tab].px)
            {
                struct nk_image img = nk_image_ptr(&logos[tab]);
                nk_draw_image(cv, nk_rect(w / 2 - 56, 62, 112, 112), &img, nk_rgb(255, 255, 255));
            }
            else
            {
                text_mid(c, &big, 0, 104, w, "(Logo Error)", nk_rgb(10, 132, 255));
            }
            text_mid(c, &big, 0, 184, w, tabs[tab], nk_rgb(255, 255, 255));
            text_mid(c, &nh->nk_font, 0, 220, w, tags[tab], nk_rgb(154, 160, 168));

            float x = 24, y = 254, rw = w - 48;
            const struct nk_user_font *f = &nh->nk_font;
            if (!tab)
            {
                row(c, f, x, &y, rw, "User", user);
                row(c, f, x, &y, rw, "Device name", u.nodename);
                row(c, f, x, &y, rw, "Release", u.release);
                row(c, f, x, &y, rw, "Processor", cpu);
                row(c, f, x, &y, rw, "Architecture", u.machine);
                row(c, f, x, &y, rw, "Display", display);
                row(c, f, x, &y, rw, "Home", home);
                row(c, f, x, &y, rw, "Shell", shell);
            }
            else
            {
                row(c, f, x, &y, rw, "Supports", "SDL2+GLES, Qt, Nuklear, FB");
                row(c, f, x, &y, rw, "Workspaces", "Four");
                row(c, f, x, &y, rw, "Shortcuts", "Super + /");
                row(c, f, x, &y, rw, "Source", "github.com/Rishies2010/Harp");
            }
        }
        nk_end(c);
        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(20);
    }
    nk_harp_free(nh);
    return 0;
}
