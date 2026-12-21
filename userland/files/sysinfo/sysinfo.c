#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W 270
#define WIN_H 200

static void info_row(struct nk_context *ctx, const char *icon, const char *key, const char *val)
{
    nk_layout_row_template_begin(ctx, 24);
    nk_layout_row_template_push_static(ctx, 30);
    nk_layout_row_template_push_static(ctx, 100);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    zicon_nk_icon(ctx, icon, ZICON_NK_SMALL, nk_rgb(140, 145, 153));
    nk_label(ctx, key, NK_TEXT_LEFT);
    nk_label(ctx, val, NK_TEXT_LEFT);
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
	if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
		return -1;
	}
    utsname_t u;
    memset(&u, 0, sizeof(u));
    uname(&u);

    fb_info_t fb;
    memset(&fb, 0, sizeof(fb));
    zen_fbinfo(&fb);

    char line_res[64];
    snprintf(line_res, sizeof(line_res), "%llux%llux%u",
             (unsigned long long)fb.width, (unsigned long long)fb.height, fb.bpp);

    nk_harp_t *nh = nk_harp_init("System Info", 140, 90, WIN_W, WIN_H,
                                  "/lib/fonts/default.ttf");
    if (!nh) return 1;
    nk_harp_set_resizable(nh, 200, 160);

    while (!nh->close_req) {
        nk_harp_feed_events(nh);

        if (nk_begin(&nh->ctx, "System Info",
            nk_rect(0, 0, nh->win->w, nh->win->h),
            NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {

            info_row(&nh->ctx, "gears", "System", u.sysname);

            info_row(&nh->ctx, "id-card", "Host name", u.nodename);

            info_row(&nh->ctx, "tag", "Release", u.release);

            info_row(&nh->ctx, "tags", "Version", u.version);

            info_row(&nh->ctx, "devices", "Machine", u.machine);

            info_row(&nh->ctx, "monitor", "Display", line_res);
        }
        nk_end(&nh->ctx);

        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(20);
    }
    nk_harp_free(nh);
    return 0;
}
