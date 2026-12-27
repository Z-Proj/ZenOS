#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W 460
#define WIN_H 320
#define PAGES 6
#define LINES 6

static const char *titles[PAGES] = {"Welcome App 1", "Page 2", "Page 3", "Page 4", "Page 5", "Page 6"};

static const char *body[PAGES][LINES] = {
    {"1",
     "",
     "",
     "",
     "",
     ""},
    {"",
     "2",
     "",
     "",
     "",
     ""},
    {"",
     "",
     "3",
     "",
     "",
     ""},
    {"",
     "",
     "",
     "4",
     "",
     ""},
    {"",
     "",
     "",
     "",
     "5",
     ""},
    {"",
     "",
     "",
     "",
     "",
     "6"},
};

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

    nk_harp_t *nh = nk_harp_init("Welcome", (fb.width - WIN_W)/ 2, (fb.height - WIN_H) / 2, WIN_W, WIN_H, "/lib/fonts/default.ttf");
    if (!nh) return 1;
    nk_harp_set_resizable(nh, 380, 300);

    int page = 0, done = 0;
    while (!nh->close_req && !done) {
        nk_harp_feed_events(nh);
        int next = page;
        struct nk_context *c = &nh->ctx;

        if (nk_begin(c, "Welcome", nk_rect(0, 0, nh->win->w, nh->win->h),
                     NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
            nk_layout_row_dynamic(c, 40, 1);
            nk_label_colored(c, titles[page], NK_TEXT_CENTERED, nk_rgb(76, 137, 255));

            nk_layout_row_dynamic(c, 22, 1);
            for (int i = 0; i < LINES; i++)
                nk_label(c, body[page][i], NK_TEXT_LEFT);

            int gap = nh->win->h - 2 * 8 - 40 - LINES * 22 - 32 - 8 * 6 - 4;
            nk_layout_row_dynamic(c, gap > 1 ? gap : 1, 1);
            nk_label(c, "", NK_TEXT_LEFT);

            nk_layout_row_template_begin(c, 32);
            nk_layout_row_template_push_static(c, 90);
            nk_layout_row_template_push_dynamic(c);
            nk_layout_row_template_push_static(c, 90);
            nk_layout_row_template_end(c);
            if (page == 0) nk_spacing(c, 1);
            else if (nk_button_label(c, "Back")) next--;
            char count[16];
            snprintf(count, sizeof(count), "%d / %d", page + 1, PAGES);
            nk_label(c, count, NK_TEXT_CENTERED);
            if (nk_button_label(c, page == PAGES - 1 ? "Finish" : "Next")) {
                if (page == PAGES - 1) done = 1;
                else next++;
            }
        }
        nk_end(c);
        page = next;

        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }
    nk_harp_free(nh);
    return 0;
}
