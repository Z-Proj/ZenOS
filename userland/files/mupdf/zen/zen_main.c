#include <stdio.h>
#include <string.h>
#include <time.h>
#include "mupdf/fitz.h"
#include "mupdf/pdf.h"
#include "pdfapp.h"
#include "../../../include/harp_api.h"
#include "../../../include/shelf_dialog.h"

#define WIN_W 900
#define WIN_H 680
#define BAR_H 24

static pdfapp_t app;
static harp_window_t *win;
static int dirty = 1, quit;
static char status[600];
static int asking;
static char answer[256];

static void paint(void);
static int next_event(harp_event_t *ev);

void winwarn(pdfapp_t *a, char *s)
{
    snprintf(status, sizeof(status), "%s", s);
    dirty = 1;
}

void winerror(pdfapp_t *a, char *s)
{
    fprintf(stderr, "mupdf: %s\n", s);
    exit(1);
}

void winalert(pdfapp_t *a, pdf_alert_event *alert)
{
    winwarn(a, (char *)alert->message);
}

void wintitle(pdfapp_t *a, char *title)
{
    if (win)
        harp_retitle(win, title);
}

int winisresolutionacceptable(pdfapp_t *a, fz_matrix ctm)
{
    return ctm.a * ctm.a + ctm.b * ctm.b < 64;
}

void winresize(pdfapp_t *a, int w, int h) {}
void winrepaint(pdfapp_t *a) { dirty = 1; }
void winrepaintsearch(pdfapp_t *a) { dirty = 1; }
void winopenuri(pdfapp_t *a, char *s) { winwarn(a, s); }
void wincursor(pdfapp_t *a, int curs) {}
void windocopy(pdfapp_t *a) {}
void windrawstring(pdfapp_t *a, int x, int y, char *s) {}
void winclose(pdfapp_t *a) { quit = 1; }
void winfullscreen(pdfapp_t *a, int state) {}
int winsavequery(pdfapp_t *a) { return DISCARD; }
int winquery(pdfapp_t *a, const char *s) { return QUERY_NO; }
int wingetcertpath(pdfapp_t *a, char *buf, int len) { return 0; }
int wingetsavepath(pdfapp_t *a, char *buf, int len) { return 0; }
void winprint(pdfapp_t *a) {}
void winadvancetimer(pdfapp_t *a, float duration) {}
void winreplacefile(pdfapp_t *a, char *source, char *target) {}
void wincopyfile(pdfapp_t *a, char *source, char *target) {}
void winreloadpage(pdfapp_t *a) { pdfapp_reloadpage(a); }

int winchoiceinput(pdfapp_t *a, int nopts, const char *opts[], int *nvals, const char *vals[])
{
    return 0;
}

void winhelp(pdfapp_t *a)
{
    winwarn(a, "Arrows/Space page  +/- zoom  w/h fit  a/d pan  r rotate  i invert  c gray  / search  q quit");
}

static char *ask(const char *prompt)
{
    harp_event_t ev;
    size_t n = 0;
    answer[0] = 0;
    asking = 1;
    while (asking) {
        snprintf(status, sizeof(status), "%s %zu chars, Enter to confirm", prompt, n);
        paint();
        while (asking && next_event(&ev)) {
            if (ev.type == HARP_EVENT_CLOSE_REQ) {
                quit = 1;
                asking = 0;
            }
            if (ev.type != HARP_EVENT_KEY || !ev.value)
                continue;
            if (ev.code == KEY_ENTER || ev.code == KEY_ESC) {
                asking = 0;
                if (ev.code == KEY_ESC)
                    n = 0;
            } else if (ev.code == KEY_BACKSPACE && n)
                n--;
            else if (ev.key >= 32 && ev.key < 127 && n < sizeof(answer) - 1)
                answer[n++] = ev.key;
            answer[n] = 0;
        }
        zen_sleep_ms(10);
    }
    status[0] = 0;
    dirty = 1;
    return n ? answer : NULL;
}

char *winpassword(pdfapp_t *a, char *filename) { return ask("Password:"); }
char *wintextinput(pdfapp_t *a, char *init, int retry) { return ask("Input:"); }

static int next_event(harp_event_t *ev)
{
    return harp_poll_event(win, ev);
}

static void label(const char *s)
{
    fz_context *ctx = app.ctx;
    fz_pixmap *pix = fz_new_pixmap_with_data(ctx, fz_device_bgr(ctx), win->w, BAR_H, NULL, 1,
                                             win->w * 4, (unsigned char *)win->buf);
    fz_device *dev = fz_new_draw_device(ctx, fz_identity, pix);
    fz_font *font = fz_new_base14_font(ctx, "Helvetica");
    fz_text *text = fz_new_text(ctx);
    float white[3] = {1, 1, 1};
    fz_show_string(ctx, text, font, fz_make_matrix(14, 0, 0, -14, 8, 17), s, 0, 0,
                   FZ_BIDI_LTR, FZ_LANG_UNSET);
    fz_fill_text(ctx, dev, text, fz_identity, fz_device_rgb(ctx), white, 1, fz_default_color_params);
    fz_close_device(ctx, dev);
    fz_drop_text(ctx, text);
    fz_drop_font(ctx, font);
    fz_drop_device(ctx, dev);
    fz_drop_pixmap(ctx, pix);
}

static void paint(void)
{
    char line[700];
    for (int i = 0; i < win->w * win->h; i++)
        win->buf[i] = 0xFF2A2036;
    if (app.image) {
        int w = fz_pixmap_width(app.ctx, app.image);
        int h = fz_pixmap_height(app.ctx, app.image);
        int n = fz_pixmap_components(app.ctx, app.image);
        unsigned char *s = fz_pixmap_samples(app.ctx, app.image);
        pdfapp_inverthit(&app);
        for (int y = 0; y < h; y++) {
            int dy = y + app.pany + BAR_H;
            if (dy < BAR_H || dy >= win->h)
                continue;
            for (int x = 0; x < w; x++) {
                int dx = x + app.panx;
                unsigned char *p = s + ((size_t)y * w + x) * n;
                if (dx < 0 || dx >= win->w)
                    continue;
                win->buf[dy * win->w + dx] = n >= 3
                    ? 0xFF000000u | p[2] << 16 | p[1] << 8 | p[0]
                    : 0xFF000000u | p[0] * 0x010101u;
            }
        }
        pdfapp_inverthit(&app);
    }
    for (int i = 0; i < win->w * BAR_H; i++)
        win->buf[i] = 0xFF012622;
    if (app.issearching)
        snprintf(line, sizeof(line), "Search: %s", app.search);
    else
        snprintf(line, sizeof(line), "Page %d/%d  %s", app.pageno, app.pagecount,
                 status[0] ? status : "| F1: Help | F2: Open");
    label(line);
    harp_flush(win);
    dirty = 0;
}

static int translate(const harp_event_t *ev)
{
    int typing = app.issearching;
    switch (ev->code) {
    case KEY_LEFT:
    case KEY_PAGEUP: return typing ? 0 : ',';
    case KEY_RIGHT:
    case KEY_PAGEDOWN: return typing ? 0 : '.';
    case KEY_UP: return typing ? 0 : 'k';
    case KEY_DOWN: return typing ? 0 : 'j';
    case KEY_ENTER: return '\r';
    case KEY_BACKSPACE: return '\b';
    case KEY_ESC: return 27;
    }
    if (ev->key <= 0 || ev->key >= 127)
        return 0;
    if (!typing) {
        switch (ev->key) {
        case ' ': return '.';
        case 'r': return ']';
        case 'R': return '[';
        case 'i': return 'I';
        case 'w': return 'W';
        case 'H': return 'h';
        case 'h': return 'H';
        case 'a': return 'h';
        case 'd': return 'l';
        }
    }
    return ev->key;
}

static int pick(char *path, size_t cap)
{
    shelf_dialog_t dlg = {0};
    if (shelf_dialog_start(&dlg, "--open", "Open document", "/",
                           ".pdf;.epub;.xps;.cbz;.fb2;.html;.svg;.png;.jpg", NULL, NULL))
        return 0;
    if (!shelf_dialog_wait(&dlg, path, cap))
        return 0;
    path[strcspn(path, "\r\n")] = 0;
    return path[0] != 0;
}

static int load(char *path)
{
    fz_context *ctx = app.ctx;
    fz_document *probe = NULL;
    fz_var(probe);
    fz_try(ctx)
        probe = fz_open_document(ctx, path);
    fz_catch(ctx) {
        snprintf(status, sizeof(status), "cannot open %s", path);
        dirty = 1;
        return 0;
    }
    fz_drop_document(ctx, probe);
    if (app.doc)
        pdfapp_close(&app);
    pdfapp_init(ctx, &app);
    app.colorspace = fz_device_bgr(ctx);
    app.scrw = app.winw = win->w;
    app.scrh = app.winh = win->h - BAR_H;
    status[0] = 0;
    pdfapp_open(&app, path, 0);
    pdfapp_onkey(&app, 'W', 0);
    return 1;
}

int main(int argc, char **argv)
{
    static char path[SHELF_PATH_MAX];
    fz_context *ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!ctx)
        return 1;
    fz_register_document_handlers(ctx);
    if (argc > 1)
        snprintf(path, sizeof(path), "%s", argv[1]);
    else if (!pick(path, sizeof(path)))
        return 0;
    if (!harp_online() || !(win = harp_open("MuPDF", 40, 30, WIN_W, WIN_H)))
        return 1;
    harp_set_resizable(win, 320, 240);
    pdfapp_init(ctx, &app);
    if (!load(path)) {
        fprintf(stderr, "mupdf: %s\n", status);
        harp_close(win);
        return 1;
    }
    while (!quit) {
        harp_event_t ev;
        while (!quit && next_event(&ev)) {
            int down = ev.value != 0;
            switch (ev.type) {
            case HARP_EVENT_CLOSE_REQ:
                quit = 1;
                break;
            case HARP_EVENT_RESIZE:
                if (harp_resize(win, ev.w, ev.h) == 0) {
                    app.scrw = win->w;
                    app.scrh = win->h - BAR_H;
                    pdfapp_onresize(&app, win->w, win->h - BAR_H);
                }
                dirty = 1;
                break;
            case HARP_EVENT_FOCUS:
            case HARP_EVENT_EXPOSE:
                dirty = 1;
                break;
            case HARP_EVENT_KEY:
                if (!down)
                    break;
                status[0] = 0;
                if (ev.code == KEY_F1)
                    winhelp(&app);
                else if (ev.code == KEY_F2) {
                    if (pick(path, sizeof(path)))
                        load(path);
                } else if (translate(&ev))
                    pdfapp_onkey(&app, translate(&ev), 0);
                dirty = 1;
                break;
            case HARP_EVENT_MOUSE_BUTTON: {
                int b = ev.code == BTN_LEFT ? 1 : ev.code == BTN_MIDDLE ? 2 : ev.code == BTN_RIGHT ? 3 : 0;
                if (b)
                    pdfapp_onmouse(&app, ev.x, ev.y - BAR_H, b, 0, down ? 1 : -1);
                break;
            }
            case HARP_EVENT_MOUSE_MOVE:
                pdfapp_onmouse(&app, ev.x, ev.y - BAR_H, 0, 0, 0);
                break;
            case HARP_EVENT_MOUSE_WHEEL:
                pdfapp_onmouse(&app, app.winw / 2, app.winh / 2, ev.value > 0 ? 4 : 5,
                               ev.modifiers & HARP_MOD_CTRL ? (1 << 2) : 0, 1);
                break;
            }
        }
        if (dirty && !quit)
            paint();
        zen_sleep_ms(10);
    }
    pdfapp_close(&app);
    harp_close(win);
    fz_drop_context(ctx);
    return 0;
}
