#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define ZEN_ACCENT nk_rgb(47, 111, 237)
#define ZEN_ACCENT_HI nk_rgb(76, 137, 255)
#define ZEN_BG nk_rgb(12, 13, 16)
#define ZEN_SURFACE nk_rgb(20, 22, 26)
#define ZEN_SURFACE_3 nk_rgb(48, 52, 60)
#define ZEN_TEXT nk_rgb(230, 232, 235)
#define ZEN_TEXT_DIM nk_rgb(140, 145, 153)
#define ZEN_TEXT_HI nk_rgb(255, 255, 255)

static const char *notes_path(void)
{
    static char path[256];
    const char *home = getenv("HOME");
    snprintf(path, sizeof(path), "%s/calendar.txt", home && home[0] && home[1] ? home : "");
    return path;
}
#define MAX_NOTES 512
#define NOTE_CAP 128

typedef struct { int key; char text[NOTE_CAP]; } note_t;

static note_t notes[MAX_NOTES];
static int note_count;
static char edit[NOTE_CAP];
static int edit_len;
static char status[48];

static int make_key(int y, int m, int d) { return y * 10000 + (m + 1) * 100 + d; }

static int find_note(int key)
{
    for (int i = 0; i < note_count; i++)
        if (notes[i].key == key) return i;
    return -1;
}

static void load_notes(void)
{
    FILE *f = fopen(notes_path(), "r");
    if (!f) return;
    char line[NOTE_CAP + 32];
    while (note_count < MAX_NOTES && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = '\0';
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        notes[note_count].key = atoi(line);
        snprintf(notes[note_count].text, NOTE_CAP, "%s", tab + 1);
        note_count++;
    }
    fclose(f);
}

static void save_notes(void)
{
    FILE *f = fopen(notes_path(), "w");
    if (!f) { snprintf(status, sizeof(status), "Save failed."); return; }
    for (int i = 0; i < note_count; i++)
        fprintf(f, "%d\t%s\n", notes[i].key, notes[i].text);
    snprintf(status, sizeof(status), fclose(f) ? "Save failed." : "Saved.");
}

static void commit(int key)
{
    edit[edit_len] = '\0';
    int i = find_note(key);
    if (i < 0 && !edit_len) return;
    if (i >= 0 && !strcmp(notes[i].text, edit)) return;
    if (!edit_len) {
        notes[i] = notes[--note_count];
    } else {
        if (i < 0) {
            if (note_count == MAX_NOTES) { snprintf(status, sizeof(status), "Note limit reached."); return; }
            i = note_count++;
            notes[i].key = key;
        }
        snprintf(notes[i].text, NOTE_CAP, "%s", edit);
    }
    save_notes();
}

static void select_note(int key)
{
    int i = find_note(key);
    snprintf(edit, NOTE_CAP, "%s", i < 0 ? "" : notes[i].text);
    edit_len = (int)strlen(edit);
    status[0] = '\0';
}

static int month_days(int y, int m)
{
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[m] + (m == 1 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
}

static int first_weekday(int y, int m)
{
    static const int offset[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 2) y--;
    return (y + y / 4 - y / 100 + y / 400 + offset[m] + 1) % 7;
}

static void draw_day(nk_harp_t *nh, int n, int in_month, int weekend, int is_today, int selected, int noted, int *clicked)
{
    struct nk_context *c = &nh->ctx;
    struct nk_style_button st = c->style.button;
    struct nk_rect b = nk_widget_bounds(c);
    char num[4];
    snprintf(num, sizeof(num), "%d", n);
    st.rounding = 8;
    st.border = selected ? 2 : 0;
    st.border_color = ZEN_ACCENT_HI;
    st.normal = nk_style_item_color(in_month ? ZEN_SURFACE : ZEN_BG);
    st.hover = nk_style_item_color(ZEN_SURFACE_3);
    st.text_normal = !in_month ? nk_rgb(80, 84, 92) : weekend ? ZEN_TEXT_DIM : ZEN_TEXT;
    if (is_today) {
        st.normal = nk_style_item_color(ZEN_ACCENT);
        st.hover = nk_style_item_color(ZEN_ACCENT_HI);
        st.text_normal = st.text_hover = ZEN_TEXT_HI;
        st.border_color = ZEN_TEXT_HI;
    }
    if (nk_button_label_styled(c, &st, num)) *clicked = 1;
    if (noted)
        nk_fill_circle(nk_window_get_canvas(c), nk_rect(b.x + b.w - 11, b.y + 5, 6, 6),
                       is_today ? ZEN_TEXT_HI : ZEN_ACCENT_HI);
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
    if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return -1;
    }
    static const char *names[12] = {"January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"};
    static const char *week[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

    time_t now = time(NULL);
    struct tm today = *localtime(&now);
    int year = today.tm_year + 1900, month = today.tm_mon, day = today.tm_mday;

    load_notes();
    select_note(make_key(year, month, day));
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Calendar", 140, 90, 440, 440, font_path);
    if (!nh) return 1;
    nh->ctx.style.edit.line_cursor = 1;
    nk_harp_set_resizable(nh, 360, 320);

    while (!nh->close_req) {
        nk_harp_feed_events(nh);
        int y = year, m = month, d = day;

        if (nk_begin(&nh->ctx, "Calendar", nk_rect(0, 0, nh->win->w, nh->win->h),
                     NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
            char label[64];
            struct nk_context *c = &nh->ctx;

            nk_layout_row_template_begin(c, 32);
            nk_layout_row_template_push_static(c, 36);
            nk_layout_row_template_push_dynamic(c);
            nk_layout_row_template_push_static(c, 64);
            nk_layout_row_template_push_static(c, 36);
            nk_layout_row_template_end(c);
            if (zicon_nk_button_tip(c, "arrow-left", ZICON_NK_SMALL, "Previous month") && --m < 0) { m = 11; y--; }
            snprintf(label, sizeof(label), "%s %d", names[month], year);
            nk_label(c, label, NK_TEXT_CENTERED);
            if (nk_button_label(c, "Today")) {
                y = today.tm_year + 1900; m = today.tm_mon; d = today.tm_mday;
            }
            if (zicon_nk_button_tip(c, "arrow-right", ZICON_NK_SMALL, "Next month") && ++m > 11) { m = 0; y++; }

            nk_layout_row_dynamic(c, 18, 7);
            for (int i = 0; i < 7; i++)
                nk_label_colored(c, week[i], NK_TEXT_CENTERED, ZEN_TEXT_DIM);

            int lead = first_weekday(year, month), total = month_days(year, month);
            int prev_total = month_days(month ? year : year - 1, month ? month - 1 : 11);
            int cell = (nh->win->h - 2 * 8 - (32 + 18 + 18 + 30) - 10 * 6) / 6;
            nk_layout_row_dynamic(c, cell > 20 ? cell : 20, 7);
            for (int i = 0; i < 42; i++) {
                int n = i - lead + 1, shift = 0;
                if (n < 1) { n += prev_total; shift = -1; }
                else if (n > total) { n -= total; shift = 1; }
                int cm = month + shift, cy = year;
                if (cm < 0) { cm = 11; cy--; }
                if (cm > 11) { cm = 0; cy++; }
                int clicked = 0;
                draw_day(nh, n, !shift, i % 7 == 0 || i % 7 == 6,
                         n == today.tm_mday && cm == today.tm_mon && cy == today.tm_year + 1900,
                         !shift && n == day, find_note(make_key(cy, cm, n)) >= 0, &clicked);
                if (clicked) { y = cy; m = cm; d = n; }
            }

            nk_layout_row_dynamic(c, 18, 1);
            snprintf(label, sizeof(label), "%d %s %d  %s", day, names[month], year, status);
            nk_label_colored(c, label, NK_TEXT_LEFT, ZEN_TEXT_DIM);
            nk_layout_row_template_begin(c, 30);
            nk_layout_row_template_push_dynamic(c);
            nk_layout_row_template_push_static(c, 36);
            nk_layout_row_template_push_static(c, 36);
            nk_layout_row_template_end(c);
            nk_edit_string(c, NK_EDIT_FIELD, edit, &edit_len, NOTE_CAP - 1, nk_filter_default);
            if (zicon_nk_button_tip(c, "floppy-disk", ZICON_NK_SMALL, "Save note")) commit(make_key(year, month, day));
            if (zicon_nk_button_tip(c, "trash", ZICON_NK_SMALL, "Delete note")) { edit_len = 0; commit(make_key(year, month, day)); }
        }
        nk_end(&nh->ctx);

        if (y != year || m != month || d != day) {
            commit(make_key(year, month, day));
            year = y; month = m;
            day = d > month_days(y, m) ? month_days(y, m) : d;
            select_note(make_key(year, month, day));
        }

        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }
    commit(make_key(year, month, day));
    nk_harp_free(nh);
    return 0;
}
