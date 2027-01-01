#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W 600
#define WIN_H 520
#define BUF_CAP (256 * 1024)
#define PATH_CAP 512

static char text[BUF_CAP];
static int  text_len = 0;

static char path[PATH_CAP] = "/notepad.txt";
static int  path_len = 12;

static char status[64] = "";
static int  truncated = 0;
static char loaded_path[PATH_CAP] = "";

static void do_save(void)
{
    if (path_len <= 0) { snprintf(status, sizeof(status), "No path set."); return; }
    path[path_len] = '\0';
    if (truncated && !strcmp(path, loaded_path)) { snprintf(status, sizeof(status), "Too big to save over. Change the path."); return; }
    FILE *f = fopen(path, "w");
    if (!f) { snprintf(status, sizeof(status), "Save failed: %s", path); return; }
    size_t put = fwrite(text, 1, (size_t)text_len, f);
    if (fclose(f) || put != (size_t)text_len) { snprintf(status, sizeof(status), "Save failed."); return; }
    snprintf(status, sizeof(status), "Saved.");
}

static void do_load(void)
{
    if (path_len <= 0) { snprintf(status, sizeof(status), "No path set."); return; }
    path[path_len] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(status, sizeof(status), "File not found: %s", path); return; }
    text_len = (int)fread(text, 1, BUF_CAP - 1, f);
    if (text_len < 0) text_len = 0;
    text[text_len] = '\0';
    truncated = fgetc(f) != EOF;
    fclose(f);
    strcpy(loaded_path, path);
    snprintf(status, sizeof(status), truncated ? "Too big: showing the first 256 KB." : "Loaded.");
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
	if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
		return -1;
	}
    memset(text, 0, sizeof(text));
    if (argc > 1) {
        if (strlen(argv[1]) < PATH_CAP) {
            strcpy(path, argv[1]);
            path_len = (int)strlen(path);
            if (access(path, F_OK))
                snprintf(status, sizeof(status), "New file.");
            else
                do_load();
        } else {
            path_len = 0;
            snprintf(status, sizeof(status), "Path is too long.");
        }
    }
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Typer", 120, 80, WIN_W, WIN_H,
                                  font_path);
    if (!nh) return 1;
    nh->ctx.style.edit.line_cursor = 1;
    nk_harp_set_resizable(nh, 260, 200);

    while (!nh->close_req) {
        nk_harp_feed_events(nh);

        if (nk_begin(&nh->ctx, "Typer",
            nk_rect(0, 0, nh->win->w, nh->win->h),
            NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {

            nk_layout_row_begin(&nh->ctx, NK_STATIC, 26, 4);
            nk_layout_row_push(&nh->ctx, 36);
            if (zicon_nk_button_tip(&nh->ctx, "file-plus", ZICON_NK_SMALL, "New")) {
                text_len = 0; text[0] = '\0';
                truncated = 0;
                snprintf(status, sizeof(status), "New file opened.");
            }
            nk_layout_row_push(&nh->ctx, nh->win->w - 36 - 36 - 36 - 40);
            nk_edit_string(&nh->ctx, NK_EDIT_FIELD, path, &path_len,
                           PATH_CAP - 1, nk_filter_default);
            nk_layout_row_push(&nh->ctx, 36);
            if (zicon_nk_button_tip(&nh->ctx, "floppy-disk", ZICON_NK_SMALL, "Save")) do_save();
            nk_layout_row_push(&nh->ctx, 36);
            if (zicon_nk_button_tip(&nh->ctx, "folder-open", ZICON_NK_SMALL, "Load")) do_load();
            nk_layout_row_end(&nh->ctx);

            nk_layout_row_dynamic(&nh->ctx, 16, 1);
            nk_label(&nh->ctx, status, NK_TEXT_LEFT);

            nk_layout_row_dynamic(&nh->ctx, 4, 1);
            nk_spacing(&nh->ctx, 1);

            nk_layout_row_dynamic(&nh->ctx, nh->win->h - 130 > 40 ? nh->win->h - 130 : 40, 1);
            nk_edit_string(&nh->ctx, NK_EDIT_BOX, text, &text_len,
                           BUF_CAP - 1, nk_filter_default);
        }
        nk_end(&nh->ctx);

        nk_harp_render(nh);
        nk_harp_flush(nh);
    }
    nk_harp_free(nh);
    return 0;
}
