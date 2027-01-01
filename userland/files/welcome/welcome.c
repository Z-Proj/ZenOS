#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W 620
#define WIN_H 400
#define SIDE 56
#define PAGES 7
#define TIPS 4

typedef struct
{
    const char *icon;
    const char *text;
} tip_t;

typedef struct
{
    const char *icon, *title, *sub;
    unsigned char r, g, b;
    tip_t tips[TIPS];
    const char *app_icon, *app_label, *app_path;
} page_t;

static const page_t pages[PAGES] = {
    {"sparkles", "Welcome to Zen", "A self-hosting 64-bit OS, written in C and ASM", 76, 137, 255,
     {{"bolt", "SMP with a preemptive scheduler"},
      {"layout", "Harp, its own desktop and compositor"},
      {"code", "Build software right on the machine"},
      {"gauge", "Daily tools, kept light and quick"}},
     "info", "System info", "/bin/sysinfo"},
    {"compass", "Getting around", "Harp is fast, simple and yours to tweak", 168, 120, 255,
     {{"search", "Press Super Key to open the menu"},
      {"window", "Open, minimize and close apps from the dock"},
      {"toolbar", "Arrange dock and menu apps in Settings"},
      {"play", "Choose what launches at boot in Startup Apps"}},
     "gears", "Open Settings", "/bin/settings"},
    {"download", "Install Zen to disk", "Boot from the ISO to get started", 255, 159, 67,
     {{"terminal", "Run install_zen in the Console"},
      {"database", "Pick a target disk of at least 512 MB"},
      {"folder", "Choose MBR or GPT, then ext4 or FAT32"},
      {"alert-triangle", "The target disk gets completely erased"}},
     "terminal", "Open Console", "/bin/console"},
    {"package", "Install apps", "The zen package manager does the heavy lifting", 46, 204, 137,
     {{"refresh", "zen update  fetches the package lists"},
      {"search", "zen search <term>  finds packages"},
      {"plus-circle", "zen install <pkg>  installs one"},
      {"trash", "zen remove <pkg>  removes it"}},
     "terminal", "Open Console", "/bin/console"},
    {"globe", "Zen, online", "(Only for systems with E1000)", 38, 198, 218,
     {{"network", "Wired networking as of current"},
      {"browser", "Browse the web with Surf or NetSurf"},
      {"download", "You can also use curl / wget"},
      {"signal", "ping checks whether you are connected"}},
     "browser", "Open Surf", "/bin/surf"},
    {"wrench", "Troubleshooting", "Quick fixes for the usual suspects", 255, 99, 112,
     {{"x-circle", "App stuck? End it from Process Manager"},
      {"network", "VBox / QEMU network: Intel PRO/1000 MT"},
      {"volume", "VBox / QEMU audio: SoundBlaster 16 or AC'97"},
      {"hand-pointer", "Pointer: PS/2, USB Mouse / tablet"}},
     "gauge", "Process Manager", "/bin/procman"},
    {"award", "You're all set", "Go build something cool", 255, 205, 70,
     {{"brush", "Make it yours with wallpapers and icon styles"},
      {"gamepad", "Try the games demos, and Settings"},
      {"code", "Write and compile your own programs"},
      {"heart", "Thanks for running Zen!"}},
     "brush", "Personalize", "/bin/settings"},
};

static void text(struct nk_context *c, const struct nk_user_font *f, float x, float y,
                 float w, const char *s, struct nk_color fg)
{
    nk_draw_text(nk_window_get_canvas(c), nk_rect(x, y, w, f->height + 4), s,
                 (int)strlen(s), f, nk_rgba(0, 0, 0, 0), fg);
}

static void icon(struct nk_context *c, const char *name, int size, float x, float y, struct nk_color tint)
{
    struct nk_image img = zicon_nk_image(name, size);
    if (img.handle.ptr)
        nk_draw_image(nk_window_get_canvas(c), nk_rect(x, y, size, size), &img, tint);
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
    (void)argc;
    int i = 0;
    while (!harp_online()){
        sleep(1);
        i++; if (i > 3) {
            fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
            return -1;
        }
    }

    fb_info_t fb;
    memset(&fb, 0, sizeof(fb));
    zen_fbinfo(&fb);
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Welcome", (fb.width - WIN_W) / 2, (fb.height - WIN_H) / 2, WIN_W, WIN_H, font_path);
    if (!nh) return 1;
    nk_harp_set_resizable(nh, 560, 380);

    struct nk_context *c = &nh->ctx;
    struct nk_user_font big = nh->nk_font;
    big.height = 24;
    c->style.window.padding = nk_vec2(0, 0);
    c->style.selectable.normal = nk_style_item_color(nk_rgba(0, 0, 0, 0));

    int page = 0, done = 0, failed = 0;
    while (!nh->close_req && !done) {
        nk_harp_feed_events(nh);
        int next = page;
        float w = nh->win->w, h = nh->win->h;
        const page_t *p = &pages[page];
        struct nk_color accent = nk_rgb(p->r, p->g, p->b);

        if (nk_input_is_key_pressed(&c->input, NK_KEY_LEFT) && next > 0) next--;
        if (nk_input_is_key_pressed(&c->input, NK_KEY_RIGHT) && next < PAGES - 1) next++;
        nk_input_key(c, NK_KEY_LEFT, 0);
        nk_input_key(c, NK_KEY_RIGHT, 0);

        nk_window_set_bounds(c, "Welcome", nk_rect(0, 0, w, h));
        if (nk_begin(c, "Welcome", nk_rect(0, 0, w, h), NK_WINDOW_NO_SCROLLBAR)) {
            struct nk_command_buffer *cv = nk_window_get_canvas(c);
            nk_fill_rect(cv, nk_rect(0, 0, SIDE, h), 0, nk_rgb(20, 22, 26));
            nk_fill_rect(cv, nk_rect(SIDE, 0, w - SIDE, 96), 0, nk_rgba(p->r, p->g, p->b, 30));
            nk_fill_rect(cv, nk_rect(SIDE, 94, w - SIDE, 2), 0, accent);
            nk_fill_circle(cv, nk_rect(SIDE + 20, 14, 68, 68), nk_rgba(p->r, p->g, p->b, 55));
            icon(c, p->icon, 48, SIDE + 30, 24, accent);
            text(c, &big, SIDE + 104, 24, w - SIDE - 112, p->title, nk_rgb(255, 255, 255));
            text(c, &nh->nk_font, SIDE + 104, 58, w - SIDE - 112, p->sub, nk_rgb(160, 165, 175));

            for (int t = 0; t < TIPS; t++) {
                float y = 112 + t * 38;
                nk_fill_rect(cv, nk_rect(SIDE + 20, y, w - SIDE - 40, 32), 10, nk_rgb(20, 22, 26));
                icon(c, p->tips[t].icon, 16, SIDE + 32, y + 8, accent);
                text(c, &nh->nk_font, SIDE + 60, y + 8, w - SIDE - 92, p->tips[t].text, nk_rgb(230, 232, 235));
            }

            float dots = PAGES * 16 + 8;
            float dx = SIDE + (w - SIDE - dots) / 2;
            for (int d = 0; d < PAGES; d++) {
                float dw = d == page ? 16 : 8;
                nk_fill_rect(cv, nk_rect(dx, h - 30, dw, 8), 4, d == page ? accent : nk_rgb(48, 52, 60));
                dx += dw + 8;
            }

            if (failed)
                text(c, &nh->nk_font, SIDE + 200, h - 75, w - SIDE - 220, "Couldn't open that app", nk_rgb(255, 99, 112));

            nk_layout_space_begin(c, NK_STATIC, h, PAGES + 3);
            for (int n = 0; n < PAGES; n++) {
                nk_bool on = n == page;
                nk_layout_space_push(c, nk_rect(8, 12 + n * 46, 40, 40));
                if (zicon_nk_selectable_tip(c, pages[n].icon, 16, pages[n].title, &on))
                    next = n;
            }

            nk_layout_space_push(c, nk_rect(SIDE + 20, h - 84, 170, 32));
            if (zicon_nk_button_label(c, p->app_icon, 16, p->app_label, NK_TEXT_CENTERED)) {
                char *args[2] = {(char *)p->app_path, NULL};
                failed = zen_spawn(p->app_path, args) < 0;
                nk_harp_request_redraw(nh);
            }

            nk_layout_space_push(c, nk_rect(SIDE + 20, h - 42, 100, 32));
            if (page > 0 && zicon_nk_button_label(c, "arrow-left", 16, "Back", NK_TEXT_CENTERED))
                next = page - 1;

            struct nk_style_button keep = c->style.button;
            c->style.button.normal = nk_style_item_color(accent);
            c->style.button.hover = nk_style_item_color(nk_rgb((p->r + 255) / 2, (p->g + 255) / 2, (p->b + 255) / 2));
            c->style.button.text_normal = c->style.button.text_hover = nk_rgb(12, 13, 16);
            nk_layout_space_push(c, nk_rect(w - 120, h - 42, 100, 32));
            int last = page == PAGES - 1;
            if (zicon_nk_button_label(c, last ? "check" : "arrow-right", 16, last ? "Finish" : "Next", NK_TEXT_CENTERED)) {
                if (last) done = 1;
                else next = page + 1;
            }
            c->style.button = keep;
            nk_layout_space_end(c);
        }
        nk_end(c);

        if (next != page) {
            page = next;
            failed = 0;
            nk_harp_request_redraw(nh);
        }

        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }
    nk_harp_free(nh);
    return 0;
}
