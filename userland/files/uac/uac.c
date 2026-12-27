#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <zauth.h>
#include <zrun.h>
#include "../../userlib.h"
#include "nk_harp.h"

#define UAC_W 440
#define UAC_H 340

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
    nk_harp_t *nh = nk_harp_init("Permission required", 200, 140, UAC_W, UAC_H, "/lib/fonts/default.ttf");
    if (!nh)
        return ZRUN_CANCELLED;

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
            nk_layout_row_dynamic(ctx, 24, 1);
            nk_label(ctx, "Do you want to allow this action?", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 34, 1);
            nk_label_wrap(ctx, what);
            nk_layout_row_dynamic(ctx, 74, 1);
            if (nk_group_begin(ctx, "command", NK_WINDOW_BORDER))
            {
                for (size_t o = 0, total = strlen(command); o < total; o += 44)
                {
                    nk_layout_row_dynamic(ctx, 16, 1);
                    nk_text(ctx, command + o, total - o < 44 ? (int)(total - o) : 44, NK_TEXT_LEFT);
                }
                nk_group_end(ctx);
            }
            if (!admin)
            {
                nk_layout_row_dynamic(ctx, 18, 1);
                nk_label(ctx, "Administrator username", NK_TEXT_LEFT);
                nk_layout_row_dynamic(ctx, 26, 1);
                nk_edit_string(ctx, NK_EDIT_FIELD, name, &nlen, sizeof(name) - 1, nk_filter_default);
            }
            nk_layout_row_dynamic(ctx, 18, 1);
            nk_label(ctx, admin ? "Your password" : "Administrator password", NK_TEXT_LEFT);
            nk_layout_row_dynamic(ctx, 26, 1);
            password_field(ctx, pass, &plen, sizeof(pass) - 1, &submit);
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label_colored(ctx, run.pid ? "Working..." : status, NK_TEXT_LEFT, nk_rgb(230, 140, 140));
            nk_layout_row_dynamic(ctx, 30, 2);
            if (nk_button_label(ctx, "Yes"))
                submit = 1;
            if (nk_button_label(ctx, "No") && !run.pid)
                done = 1;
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
