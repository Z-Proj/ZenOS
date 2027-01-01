#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <zauth.h>
#include <zrun.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define UAC_W 440
#define UAC_H_ADMIN 312
#define UAC_H_OTHER 368
#define CMD_COLS 40

static int is_admin(void)
{
    struct passwd *pw = getpwuid(getuid());
    struct group *g = getgrnam("wheel");
    if (!pw || !g)
        return 0;
    if (g->gr_gid == pw->pw_gid)
        return 1;
    for (char **m = g->gr_mem; *m; m++)
        if (!strcmp(*m, pw->pw_name))
            return 1;
    return 0;
}

static void password_field(struct nk_context *ctx, char *pass, int *len, int max, int *submit)
{
    char mask[256];
    int old = *len, n = *len;
    memset(mask, '*', (size_t)n);
    nk_flags f = nk_edit_string(ctx, NK_EDIT_SIMPLE | NK_EDIT_SIG_ENTER, mask, &n, max, nk_filter_default);
    if (n > old)
        memcpy(pass + old, mask + old, (size_t)(n - old));
    *len = n;
    if (f & NK_EDIT_COMMITED)
        *submit = 1;
}

static void place(struct nk_context *ctx, float x, float y, float w, float h)
{
    nk_layout_space_push(ctx, nk_rect(x, y, w, h));
}

static void draw_header(struct nk_context *ctx, const struct nk_user_font *big, float w)
{
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    struct nk_color accent = nk_rgb(255, 205, 70);
    nk_fill_rect(cv, nk_rect(0, 0, w, 94), 0, nk_rgba(255, 205, 70, 30));
    nk_fill_rect(cv, nk_rect(0, 94, w, 2), 0, accent);
    nk_fill_circle(cv, nk_rect(16, 19, 56, 56), nk_rgba(255, 205, 70, 55));
    struct nk_image img = zicon_nk_image("shield", 32);
    if (img.handle.ptr)
        nk_draw_image(cv, nk_rect(28, 31, 32, 32), &img, accent);
    nk_draw_text(cv, nk_rect(86, 16, w - 100, big->height + 4), "Permission required", 19,
                 big, nk_rgba(0, 0, 0, 0), nk_rgb(255, 255, 255));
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
    const char *what = "An application wants to make changes to this system.";
    int i = 1;
    if (i + 1 < argc && !strcmp(argv[i], "-d"))
        what = argv[i + 1], i += 2;
    if (i < argc && !strcmp(argv[i], "--"))
        i++;
    if (i >= argc || argc - i > 16)
    {
        fprintf(stderr, "usage: uac [-d description] -- command [args]\n");
        return 2;
    }

    static char data[1024], input[1400];
    ssize_t dlen = 0, k;
    while (!isatty(0) && dlen < (ssize_t)sizeof(data) && (k = read(0, data + dlen, sizeof(data) - (size_t)dlen)) > 0)
        dlen += k;

    char command[1024] = "";
    for (int a = i; a < argc; a++)
    {
        size_t used = strlen(command);
        int w = snprintf(command + used, sizeof(command) - used, "%s%s", a > i ? " " : "", argv[a]);
        if (w < 0 || (size_t)w >= sizeof(command) - used)
        {
            fprintf(stderr, "uac: command too long to display\n");
            return 2;
        }
    }

    int admin = !getuid() || is_admin();

    if (!harp_online())
    {
        fprintf(stderr, "uac: WM unreachable\n");
        return ZRUN_CANCELLED;
    }
    int height = admin ? UAC_H_ADMIN : UAC_H_OTHER;
    fb_info_t fb;
    memset(&fb, 0, sizeof(fb));
    zen_fbinfo(&fb);
    int x = fb.width > UAC_W ? (int)(fb.width - UAC_W) / 2 : 0;
    int y = (int)fb.height > height ? ((int)fb.height - height) / 2 : 0;
        char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Permission required", x, y, UAC_W, height, font_path);
    if (!nh)
        return ZRUN_CANCELLED;
    struct nk_user_font big = nh->nk_font;
    big.height = 22;
    nh->ctx.style.window.padding = nk_vec2(0, 0);

    char name[32] = "", pass[256], status[160] = "", last[160] = "";
    int nlen = 0, plen = 0, result = ZRUN_CANCELLED, done = 0;
    zrun_t run = {0, -1};

    while (!done && (!nh->close_req || run.pid))
    {
        nk_harp_feed_events(nh);
        int submit = 0;

        if (run.pid)
        {
            int rc = zrun_poll(&run, last, sizeof(last));
            if (rc == ZRUN_AUTH_FAILED)
                snprintf(status, sizeof(status), "Authentication failed.");
            else if (rc >= 0)
                result = rc, done = 1;
            if (rc >= 0)
                nk_harp_request_redraw(nh);
        }

        if (nk_begin(&nh->ctx, "uac", nk_rect(0, 0, nh->win->w, nh->win->h), NK_WINDOW_NO_SCROLLBAR))
        {
            struct nk_context *ctx = &nh->ctx;
            float w = nh->win->w, h = nh->win->h, inner = w - 32;
            struct nk_color card = nk_rgb(20, 22, 26), muted = nk_rgb(160, 165, 175);
            draw_header(ctx, &big, w);
            nk_layout_space_begin(ctx, NK_STATIC, h, 10);
            place(ctx, 86, 46, w - 100, 40);
            nk_label_colored_wrap(ctx, what, muted);

            place(ctx, 16, 110, inner, 66);
            nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_color(card));
            if (nk_group_begin(ctx, "command", 0))
            {
                for (size_t o = 0, total = strlen(command); o < total; o += CMD_COLS)
                {
                    nk_layout_row_dynamic(ctx, 16, 1);
                    nk_text(ctx, command + o, total - o < CMD_COLS ? (int)(total - o) : CMD_COLS, NK_TEXT_LEFT);
                }
                nk_group_end(ctx);
            }
            nk_style_pop_style_item(ctx);

            float row = 188;
            if (!admin)
            {
                place(ctx, 16, row, inner, 18);
                nk_label_colored(ctx, "Administrator username", NK_TEXT_LEFT, muted);
                place(ctx, 16, row + 20, inner, 30);
                nk_edit_string(ctx, NK_EDIT_FIELD, name, &nlen, sizeof(name) - 1, nk_filter_default);
                row += 56;
            }
            place(ctx, 16, row, inner, 18);
            nk_label_colored(ctx, admin ? "Your password" : "Administrator password", NK_TEXT_LEFT, muted);
            place(ctx, 16, row + 20, inner, 30);
            password_field(ctx, pass, &plen, sizeof(pass) - 1, &submit);

            place(ctx, 16, h - 72, inner, 18);
            nk_label_colored(ctx, run.pid ? "Working..." : status, NK_TEXT_LEFT,
                             run.pid ? muted : nk_rgb(255, 99, 112));

            place(ctx, w - 252, h - 46, 112, 32);
            if (zicon_nk_button_label(ctx, "x", 16, "Cancel", NK_TEXT_CENTERED) && !run.pid)
                done = 1;
            struct nk_style_button keep = ctx->style.button;
            ctx->style.button.normal = nk_style_item_color(nk_rgb(255, 205, 70));
            ctx->style.button.hover = nk_style_item_color(nk_rgb(255, 218, 115));
            ctx->style.button.active = nk_style_item_color(nk_rgb(225, 178, 50));
            ctx->style.button.text_normal = ctx->style.button.text_hover =
                ctx->style.button.text_active = card;
            place(ctx, w - 128, h - 46, 112, 32);
            if (zicon_nk_button_label(ctx, "check", 16, "Allow", NK_TEXT_CENTERED))
                submit = 1;
            ctx->style.button = keep;
            nk_layout_space_end(ctx);
        }
        nk_end(&nh->ctx);

        if (submit && !run.pid && !done)
        {
            name[nlen] = '\0';
            if (!plen || (!admin && !z_valid_name(name)))
                snprintf(status, sizeof(status), "Enter the required credentials.");
            else
            {
                char *av[24];
                int n = 0;
                av[n++] = "/bin/sudo";
                av[n++] = "-S";
                if (!admin)
                    av[n++] = "-A", av[n++] = name;
                av[n++] = "--";
                for (int a = i; a < argc; a++)
                    av[n++] = argv[a];
                av[n] = NULL;
                memcpy(input, pass, (size_t)plen);
                input[plen] = '\n';
                memcpy(input + plen + 1, data, (size_t)dlen);
                status[0] = '\0';
                if (zrun_start(&run, av, input, (size_t)(plen + 1 + dlen)))
                    snprintf(status, sizeof(status), "Cannot start sudo.");
                memset(input, 0, sizeof(input));
                memset(pass, 0, sizeof(pass));
                plen = 0;
            }
            nk_harp_request_redraw(nh);
        }

        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }

    nk_harp_free(nh);
    if (result && result != ZRUN_CANCELLED)
        fprintf(stderr, "%s\n", last);
    return result;
}
