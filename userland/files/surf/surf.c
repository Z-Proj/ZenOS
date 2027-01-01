#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/resource.h>
#include <glib/gstdio.h>
#include <wpe/webkit.h>
#include <wpe/headless/wpe-headless.h>
#include <sqlite3.h>
#include <unistd.h>

#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"
#include "qtfm_dialog.h"

#define WIN_W 900
#define WIN_H 600
#define BAR_H 44
#define FIND_H 36
#define SIDE_W 220
#define MAX_TABS 16
#define MAX_MARKS 32
#define MAX_CLOSED 8
#define HOME "https://google.com/"
#define SEARCH "https://google.com/search?q="

static nk_harp_t *nh;
typedef struct
{
    WebKitWebView *web;
    WPEView *view;
    uint32_t *page;
    int w, h;
} tab_t;

static tab_t tabs[MAX_TABS];
static int ntabs, cur, typing, buttons, focus_req, fresh;
static int side_open = 1, find_open, ui_dirty = 2;
static char find_text[256];
static int find_len;
static char *marks_path;
static struct { char url[1024], title[96]; } marks[MAX_MARKS];
static int nmarks;
static char *closed[MAX_CLOSED];
static int nclosed;
static WebKitWebView *web;
static WPEView *view;
static WPEDisplay *display;
static WebKitNetworkSession *session;
static qtfm_dialog_t dialog;
static WebKitDownload *ask_download, *active_download;
static WebKitFileChooserRequest *ask_files;
static char url[1024] = HOME;
static int url_len = sizeof(HOME) - 1;

enum { EDIT_NONE, EDIT_URL, EDIT_FIND };

static int page_x(void) { return side_open ? SIDE_W : 0; }
static int page_y(void) { return find_open ? BAR_H + FIND_H : BAR_H; }
static int in_page(int x, int y) { return x >= page_x() && y >= page_y(); }

static guint32 now_ms(void)
{
    return (guint32)(g_get_monotonic_time() / 1000);
}

static void send_event(WPEEvent *e)
{
    wpe_view_event(view, e);
    wpe_event_unref(e);
}

static tab_t *tab_for(WPEView *v)
{
    for (int i = 0; i < ntabs; i++)
        if (tabs[i].view == v)
            return &tabs[i];
    return NULL;
}

static void on_frame(WPEView *v, WPEBuffer *buf, gpointer data)
{
    tab_t *t = tab_for(v);
    if (!t)
        return;
    GError *err = NULL;
    GBytes *bytes = wpe_buffer_import_to_pixels(buf, &err);
    if (!bytes)
    {
        fprintf(stderr, "surf: %s\n", err ? err->message : "no pixels");
        g_clear_error(&err);
        return;
    }
    int w = wpe_buffer_get_width(buf), h = wpe_buffer_get_height(buf);
    size_t stride = WPE_IS_BUFFER_SHM(buf) ? wpe_buffer_shm_get_stride(WPE_BUFFER_SHM(buf)) : (size_t)w * 4;
    const uint8_t *src = g_bytes_get_data(bytes, NULL);
    if (w != t->w || h != t->h)
    {
        uint32_t *next = realloc(t->page, (size_t)w * h * 4);
        if (!next)
            return;
        t->page = next;
        t->w = w;
        t->h = h;
    }
    for (int y = 0; y < h; y++)
        memcpy(t->page + (size_t)y * w, src + y * stride, (size_t)w * 4);
    if (v == view)
    {
        fresh = 1;
    }
}

static void on_uri(void);
static void on_progress(void);

static void on_load_changed(WebKitWebView *v, WebKitLoadEvent event, gpointer data)
{
    static const char *names[] = {"started", "redirected", "committed", "finished"};
    fprintf(stderr, "surf: load %s %s\n", names[event], webkit_web_view_get_uri(v));
}

static gboolean on_load_failed(WebKitWebView *v, WebKitLoadEvent event, const char *uri, GError *err, gpointer data)
{
    fprintf(stderr, "surf: load failed %s: %s\n", uri, err->message);
    return FALSE;
}

static gboolean on_tls_failed(WebKitWebView *v, const char *uri, GTlsCertificate *cert, GTlsCertificateFlags errors, gpointer data)
{
    fprintf(stderr, "surf: TLS error %s flags=0x%x\n", uri, (unsigned)errors);
    return FALSE;
}

static void on_terminated(WebKitWebView *v, WebKitWebProcessTerminationReason reason, gpointer data)
{
    fprintf(stderr, "surf: web process terminated, reason=%d\n", (int)reason);
    const char *u = webkit_web_view_get_uri(v);
    webkit_web_view_load_alternate_html(v,
        "<body style='background:#16181d;color:#e6e8eb;font-family:sans-serif;text-align:center;padding-top:20vh'>"
        "<h2>This page crashed</h2><p>Press reload to try again.</p></body>",
        u ? u : "about:blank", NULL);
}

static void on_uri(void)
{
    const char *u = webkit_web_view_get_uri(web);
    if (u && *u && !typing)
        url_len = snprintf(url, sizeof(url), "%s", u);
    if (url_len >= (int)sizeof(url))
        url_len = sizeof(url) - 1;
    ui_dirty = 2;
}

static void navigate(void)
{
    url[url_len] = 0;
    if (!url_len)
        return;
    typing = EDIT_NONE;
    int scheme = strstr(url, "://") || !strncmp(url, "about:", 6) || !strncmp(url, "data:", 5);
    int host = !strchr(url, ' ') && (strchr(url, '.') || !strncmp(url, "localhost", 9));
    char *q = scheme || host ? NULL : g_uri_escape_string(url, NULL, FALSE);
    char *full = g_strconcat(q ? SEARCH : scheme ? "" : "https://", q ? q : url, NULL);
    webkit_web_view_load_uri(web, full);
    g_free(full);
    g_free(q);
}

static void resize_page(void)
{
    int w = nh->win->w - page_x(), h = nh->win->h - page_y();
    WPEToplevel *top = wpe_view_get_toplevel(view);
    if (top)
        wpe_toplevel_resize(top, w, h);
    if (wpe_view_get_width(view) != w || wpe_view_get_height(view) != h)
        wpe_view_resized(view, w, h);
    ui_dirty = 2;
}

static void select_tab(int i)
{
    if (view && tab_for(view) && view != tabs[i].view)
    {
        wpe_view_focus_out(view);
        wpe_view_unmap(view);
    }
    cur = i;
    web = tabs[i].web;
    view = tabs[i].view;
    buttons = 0;
    typing = EDIT_NONE;
    fresh = 1;
    resize_page();
    wpe_view_map(view);
    wpe_view_focus_in(view);
    on_uri();
}

static WebKitWebView *new_tab(const char *uri, WebKitWebView *related);

static void on_progress(void)
{
    fresh = 1;
}

static void redraw(void)
{
    fresh = 1;
    ui_dirty = 2;
}

static void download_done(WebKitDownload *d, gpointer data)
{
    if (d == active_download)
        g_clear_object(&active_download);
    redraw();
}

static gboolean on_destination(WebKitDownload *d, const char *name, gpointer data)
{
    if (ask_download || ask_files)
        return FALSE;
    if (qtfm_dialog_start(&dialog, "--save", "Save file", "/", NULL, name, NULL))
        return FALSE;
    ask_download = g_object_ref(d);
    return TRUE;
}

static void on_download(WebKitNetworkSession *s, WebKitDownload *d, gpointer data)
{
    g_set_object(&active_download, d);
    webkit_download_set_allow_overwrite(d, TRUE);
    g_signal_connect(d, "decide-destination", G_CALLBACK(on_destination), NULL);
    g_signal_connect(d, "notify::estimated-progress", G_CALLBACK(on_progress), NULL);
    g_signal_connect(d, "finished", G_CALLBACK(download_done), NULL);
}

static gboolean on_policy(WebKitWebView *v, WebKitPolicyDecision *decision, WebKitPolicyDecisionType type, gpointer data)
{
    if (type != WEBKIT_POLICY_DECISION_TYPE_RESPONSE ||
        webkit_response_policy_decision_is_mime_type_supported(WEBKIT_RESPONSE_POLICY_DECISION(decision)))
        return FALSE;
    webkit_policy_decision_download(decision);
    return TRUE;
}

static gboolean on_file_chooser(WebKitWebView *v, WebKitFileChooserRequest *request, gpointer data)
{
    if (ask_download || ask_files || qtfm_dialog_start(&dialog, "--open", "Choose file", "/", NULL, NULL, NULL))
        webkit_file_chooser_request_cancel(request);
    else
        ask_files = g_object_ref(request);
    return TRUE;
}

static void poll_dialog(void)
{
    char path[QTFM_PATH_MAX] = "";
    if (!ask_download && !ask_files)
        return;
    int r = qtfm_dialog_poll(&dialog, path, sizeof(path));
    if (r < 0)
        return;
    path[strcspn(path, "\r\n")] = 0;
    int ok = r > 0 && path[0];
    if (ask_download)
    {
        if (ok) webkit_download_set_destination(ask_download, path);
        else webkit_download_cancel(ask_download);
        g_clear_object(&ask_download);
    }
    else
    {
        const char *files[] = {path, NULL};
        if (ok) webkit_file_chooser_request_select_files(ask_files, files);
        else webkit_file_chooser_request_cancel(ask_files);
        g_clear_object(&ask_files);
    }
    redraw();
}

static WebKitWebView *on_create(WebKitWebView *v, WebKitNavigationAction *action, gpointer data)
{
    return new_tab(NULL, v);
}

static void close_tab(int i)
{
    tab_t old = tabs[i];
    const char *u = webkit_web_view_get_uri(old.web);
    if (u && *u)
    {
        if (nclosed == MAX_CLOSED)
        {
            g_free(closed[0]);
            memmove(closed, closed + 1, (MAX_CLOSED - 1) * sizeof(char *));
            nclosed--;
        }
        closed[nclosed++] = g_strdup(u);
    }
    memmove(&tabs[i], &tabs[i + 1], (size_t)(ntabs - i - 1) * sizeof(tab_t));
    ntabs--;
    if (!ntabs)
        nh->close_req = 1;
    else
    {
        int next = i < cur ? cur - 1 : cur;
        select_tab(next < ntabs ? next : ntabs - 1);
    }
    free(old.page);
    g_object_unref(old.web);
}

static void on_close(WebKitWebView *v, gpointer data)
{
    for (int i = 0; i < ntabs; i++)
        if (tabs[i].web == v)
        {
            close_tab(i);
            return;
        }
}

static WebKitWebView *new_tab(const char *uri, WebKitWebView *related)
{
    if (ntabs >= MAX_TABS)
        return NULL;
    WebKitWebView *v = related
        ? g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", related, NULL)
        : g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, "network-session", session, NULL);
    tabs[ntabs] = (tab_t){ .web = v, .view = webkit_web_view_get_wpe_view(v) };
    g_signal_connect(tabs[ntabs].view, "buffer-rendered", G_CALLBACK(on_frame), NULL);
    g_signal_connect(v, "notify::uri", G_CALLBACK(on_uri), NULL);
    g_signal_connect(v, "notify::title", G_CALLBACK(on_uri), NULL);
    g_signal_connect(v, "notify::is-loading", G_CALLBACK(on_uri), NULL);
    g_signal_connect(v, "notify::estimated-load-progress", G_CALLBACK(on_progress), NULL);
    g_signal_connect(v, "load-changed", G_CALLBACK(on_load_changed), NULL);
    g_signal_connect(v, "load-failed", G_CALLBACK(on_load_failed), NULL);
    g_signal_connect(v, "load-failed-with-tls-errors", G_CALLBACK(on_tls_failed), NULL);
    g_signal_connect(v, "web-process-terminated", G_CALLBACK(on_terminated), NULL);
    g_signal_connect(v, "create", G_CALLBACK(on_create), NULL);
    g_signal_connect(v, "decide-policy", G_CALLBACK(on_policy), NULL);
    g_signal_connect(v, "run-file-chooser", G_CALLBACK(on_file_chooser), NULL);
    g_signal_connect(v, "close", G_CALLBACK(on_close), NULL);
    webkit_settings_set_enable_smooth_scrolling(webkit_web_view_get_settings(v), FALSE);
    ntabs++;
    select_tab(ntabs - 1);
    if (uri)
        webkit_web_view_load_uri(v, uri);
    return v;
}

static int find_mark(const char *u)
{
    for (int i = 0; u && i < nmarks; i++)
        if (!strcmp(marks[i].url, u))
            return i;
    return -1;
}

static void save_marks(void)
{
    GString *out = g_string_new(NULL);
    for (int i = 0; i < nmarks; i++)
        g_string_append_printf(out, "%s\t%s\n", marks[i].url, marks[i].title);
    g_file_set_contents(marks_path, out->str, out->len, NULL);
    g_string_free(out, TRUE);
}

static void load_marks(void)
{
    char *text = NULL;
    if (!g_file_get_contents(marks_path, &text, NULL, NULL))
        return;
    char **lines = g_strsplit(text, "\n", -1);
    for (int i = 0; lines[i] && nmarks < MAX_MARKS; i++)
    {
        char *tab = strchr(lines[i], '\t');
        if (!tab)
            continue;
        *tab = 0;
        g_strlcpy(marks[nmarks].url, lines[i], sizeof(marks[0].url));
        g_strlcpy(marks[nmarks].title, tab + 1, sizeof(marks[0].title));
        nmarks++;
    }
    g_strfreev(lines);
    g_free(text);
}

static void remove_mark(int i)
{
    memmove(&marks[i], &marks[i + 1], (size_t)(nmarks - i - 1) * sizeof(marks[0]));
    nmarks--;
    save_marks();
}

static void toggle_mark(void)
{
    const char *u = webkit_web_view_get_uri(web);
    const char *t = webkit_web_view_get_title(web);
    int i = find_mark(u);
    if (i >= 0)
        remove_mark(i);
    else if (u && *u && nmarks < MAX_MARKS)
    {
        g_strlcpy(marks[nmarks].url, u, sizeof(marks[0].url));
        g_strlcpy(marks[nmarks].title, t && *t ? t : u, sizeof(marks[0].title));
        g_strdelimit(marks[nmarks].title, "\t\n\r", ' ');
        nmarks++;
        save_marks();
    }
    ui_dirty = 2;
}

static void find_run(void)
{
    find_text[find_len] = 0;
    WebKitFindController *fc = webkit_web_view_get_find_controller(web);
    if (find_len)
        webkit_find_controller_search(fc, find_text,
            WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, 1000);
    else
        webkit_find_controller_search_finish(fc);
}

static void set_find(int open)
{
    if (!open)
        webkit_find_controller_search_finish(webkit_web_view_get_find_controller(web));
    find_open = open;
    typing = open ? EDIT_FIND : EDIT_NONE;
    focus_req = typing;
    resize_page();
}

static void toggle_side(void)
{
    side_open = !side_open;
    resize_page();
}

static void reopen_tab(void)
{
    if (!nclosed || ntabs >= MAX_TABS)
        return;
    char *u = closed[--nclosed];
    new_tab(u, NULL);
    g_free(u);
}

static int shortcut(int k, int shift)
{
    double z = webkit_web_view_get_zoom_level(web);
    if (k == 't' || k == 'T') { if (shift) reopen_tab(); else new_tab(HOME, NULL); }
    else if (k == 'w') close_tab(cur);
    else if (k == 'r') webkit_web_view_reload(web);
    else if (k == 's') webkit_web_view_download_uri(web, webkit_web_view_get_uri(web));
    else if (k == 'l') { typing = EDIT_URL; focus_req = EDIT_URL; }
    else if (k == 'b') toggle_side();
    else if (k == 'd') toggle_mark();
    else if (k == 'f') set_find(!find_open);
    else if (k == '\t') select_tab((cur + (shift ? ntabs - 1 : 1)) % ntabs);
    else if (k == '=' || k == '+') webkit_web_view_set_zoom_level(web, z + 0.1);
    else if (k == '-') { if (z > 0.4) webkit_web_view_set_zoom_level(web, z - 0.1); }
    else if (k == '0') webkit_web_view_set_zoom_level(web, 1.0);
    else return 0;
    ui_dirty = 2;
    return 1;
}

static guint keyval(int k)
{
    if (k == '\b') return 0xff08;
    if (k == '\t') return 0xff09;
    if (k == '\n' || k == '\r') return 0xff0d;
    if (k == KEY_ARROW_LEFT) return 0xff51;
    if (k == KEY_ARROW_UP) return 0xff52;
    if (k == KEY_ARROW_RIGHT) return 0xff53;
    if (k == KEY_ARROW_DOWN) return 0xff54;
    return (k >= 0x20 && k < 0x7f) ? (guint)k : 0;
}

static void move_pointer(int x, int y)
{
    send_event(wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, view,
        WPE_INPUT_SOURCE_MOUSE, now_ms(), buttons, x - page_x(), y - page_y(), 0, 0));
}

static void feed_events(void)
{
    static int mx, my;
    int moved = 0;
    harp_event_t ev;
    nk_input_begin(&nh->ctx);
    nh->had_event = 0;
    while (harp_poll_event(nh->win, &ev))
    {
        nh->had_event = 1;
        if (ev.type == HARP_EVENT_CLOSE_REQ)
            nh->close_req = 1;
        else if (ev.type == HARP_EVENT_RESIZE)
        {
            nk_harp_apply_resize(nh, ev.w, ev.h);
            resize_page();
            nk_window_set_bounds(&nh->ctx, "Surf", nk_rect(0, 0, nh->win->w, nh->win->h));
        }
        else if (ev.type == HARP_EVENT_MOUSE_MOVE)
        {
            mx = ev.x;
            my = ev.y;
            static int was_chrome;
            int chrome = !in_page(mx, my);
            nk_input_motion(&nh->ctx, mx, my);
            if (chrome || was_chrome)
                ui_dirty = 2;
            was_chrome = chrome;
            moved = !chrome || buttons;
        }
        else if (ev.type == HARP_EVENT_MOUSE_WHEEL)
        {
            if (!in_page(mx, my))
            {
                nk_input_scroll(&nh->ctx, nk_vec2(0, ev.value));
                ui_dirty = 2;
            }
            else
                send_event(wpe_event_scroll_new(view, WPE_INPUT_SOURCE_MOUSE, now_ms(), 0,
                    0, ev.value, FALSE, FALSE, mx - page_x(), my - page_y()));
        }
        else if (ev.type == HARP_EVENT_MOUSE_BUTTON)
        {
            if (moved)
            {
                move_pointer(mx, my);
                moved = 0;
            }
            int down = ev.value != 0;
            guint b = ev.code == BTN_LEFT ? 1 : ev.code == BTN_MIDDLE ? 2 : 3;
            if (!in_page(ev.x, ev.y))
                ui_dirty = 2;
            if (b == 1)
                nk_input_button(&nh->ctx, NK_BUTTON_LEFT, ev.x, ev.y, down);
            if (in_page(ev.x, ev.y) || (!down && buttons))
            {
                if (down)
                {
                    if (typing)
                        ui_dirty = 2;
                    typing = EDIT_NONE;
                    if (b == 1) buttons |= WPE_MODIFIER_POINTER_BUTTON1;
                }
                else if (b == 1)
                    buttons &= ~WPE_MODIFIER_POINTER_BUTTON1;
                send_event(wpe_event_pointer_button_new(
                    down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, view,
                    WPE_INPUT_SOURCE_MOUSE, now_ms(), buttons, b, ev.x - page_x(), ev.y - page_y(), down ? 1 : 0));
            }
        }
        else if (ev.type == HARP_EVENT_KEY && ev.key)
        {
            int k = ev.key;
            guint mods = 0;
            if (ev.modifiers & HARP_MOD_SHIFT) mods |= WPE_MODIFIER_KEYBOARD_SHIFT;
            if (ev.modifiers & HARP_MOD_ALT) mods |= WPE_MODIFIER_KEYBOARD_ALT;
            if (ev.modifiers & HARP_MOD_CTRL)
            {
                mods |= WPE_MODIFIER_KEYBOARD_CONTROL;
                if (k >= 1 && k <= 26 && k != '\b' && k != '\t' && k != '\n' && k != '\r')
                    k += 'a' - 1;
                if (ev.value && shortcut(k, ev.modifiers & HARP_MOD_SHIFT))
                    continue;
            }
            guint kv = keyval(k);
            if (typing)
            {
                if (!ev.value) continue;
                ui_dirty = 2;
                if (k == 27)
                {
                    if (typing == EDIT_FIND) set_find(0);
                    typing = EDIT_NONE;
                }
                else if (kv == 0xff08) nk_input_key(&nh->ctx, NK_KEY_BACKSPACE, 1);
                else if (kv == 0xff0d) nk_input_key(&nh->ctx, NK_KEY_ENTER, 1);
                else if (kv == 0xff51) nk_input_key(&nh->ctx, NK_KEY_LEFT, 1);
                else if (kv == 0xff53) nk_input_key(&nh->ctx, NK_KEY_RIGHT, 1);
                else if (kv >= 0x20 && kv < 0x7f) nk_input_char(&nh->ctx, (char)kv);
            }
            else if (kv)
                send_event(wpe_event_keyboard_new(
                    ev.value ? WPE_EVENT_KEYBOARD_KEY_DOWN : WPE_EVENT_KEYBOARD_KEY_UP, view,
                    WPE_INPUT_SOURCE_KEYBOARD, now_ms(), mods, 0, kv));
        }
    }
    if (moved)
        move_pointer(mx, my);
    nk_input_end(&nh->ctx);
}

static void style_ui(void)
{
    struct nk_style *st = &nh->ctx.style;
    st->window.fixed_background = nk_style_item_color(nk_rgb(22, 24, 29));
    st->window.background = nk_rgb(22, 24, 29);
    st->window.padding = nk_vec2(6, 6);
    st->window.group_padding = nk_vec2(4, 4);
    st->window.spacing = nk_vec2(4, 4);
    st->button.normal = nk_style_item_color(nk_rgba(0, 0, 0, 0));
    st->button.hover = nk_style_item_color(nk_rgb(46, 50, 60));
    st->button.active = nk_style_item_color(nk_rgb(59, 130, 246));
    st->button.border = 0;
    st->button.rounding = 8;
    st->button.text_normal = st->button.text_hover = st->button.text_active = nk_rgb(230, 232, 235);
    st->selectable.rounding = 8;
    st->selectable.hover = nk_style_item_color(nk_rgb(36, 40, 48));
    st->selectable.normal_active = st->selectable.hover_active = nk_style_item_color(nk_rgb(46, 50, 62));
    st->selectable.text_normal = st->selectable.text_hover = nk_rgb(180, 186, 196);
    st->selectable.text_normal_active = st->selectable.text_hover_active = nk_rgb(255, 255, 255);
    st->edit.normal = st->edit.hover = st->edit.active = nk_style_item_color(nk_rgb(36, 40, 48));
    st->edit.rounding = 10;
    st->edit.border = 1;
    st->edit.border_color = nk_rgb(58, 63, 76);
}

static void edit_box(int id, char *text, int *len, int max)
{
    struct nk_context *ctx = &nh->ctx;
    if (focus_req == id)
    {
        nk_edit_focus(ctx, NK_EDIT_ALWAYS_INSERT_MODE);
        focus_req = EDIT_NONE;
    }
    int before = *len;
    nk_flags f = nk_edit_string(ctx, NK_EDIT_FIELD | NK_EDIT_SIG_ENTER, text, len, max, nk_filter_default);
    if (f & NK_EDIT_ACTIVATED)
        typing = id;
    if (id == EDIT_FIND && *len != before)
        find_run();
    if (f & NK_EDIT_COMMITED)
    {
        if (id == EDIT_URL)
            navigate();
        else
        {
            webkit_find_controller_search_next(webkit_web_view_get_find_controller(web));
            focus_req = EDIT_FIND;
            ui_dirty = 2;
        }
    }
}

static void toolbar(void)
{
    struct nk_context *ctx = &nh->ctx;
    int loading = webkit_web_view_is_loading(web);
    const char *u = webkit_web_view_get_uri(web);
    nk_layout_row_template_begin(ctx, 32);
    for (int i = 0; i < 5; i++)
        nk_layout_row_template_push_static(ctx, 32);
    nk_layout_row_template_push_static(ctx, 20);
    nk_layout_row_template_push_dynamic(ctx);
    for (int i = 0; i < 3; i++)
        nk_layout_row_template_push_static(ctx, 32);
    nk_layout_row_template_end(ctx);

    if (zicon_nk_button_tip(ctx, "layout", ZICON_NK_SMALL, "Sidebar"))
        toggle_side();
    if (zicon_nk_button_tip(ctx, "chevron-left", ZICON_NK_SMALL, "Back"))
        webkit_web_view_go_back(web);
    if (zicon_nk_button_tip(ctx, "chevron-right", ZICON_NK_SMALL, "Forward"))
        webkit_web_view_go_forward(web);
    if (zicon_nk_button_tip(ctx, loading ? "x" : "rotate-cw", ZICON_NK_SMALL, loading ? "Stop" : "Reload"))
    {
        if (loading) webkit_web_view_stop_loading(web);
        else webkit_web_view_reload(web);
    }
    if (zicon_nk_button_tip(ctx, "home", ZICON_NK_SMALL, "Home"))
        webkit_web_view_load_uri(web, HOME);

    int secure = u && !strncmp(u, "https:", 6);
    zicon_nk_icon(ctx, secure ? "lock" : "globe", ZICON_NK_SMALL,
                  secure ? nk_rgb(74, 222, 128) : nk_rgb(150, 156, 168));
    if (!typing)
        nk_edit_unfocus(ctx);
    edit_box(EDIT_URL, url, &url_len, sizeof(url) - 1);

    nk_bool marked = find_mark(u) >= 0;
    if (zicon_nk_selectable_tip(ctx, "star", ZICON_NK_SMALL, "Bookmark", &marked))
        toggle_mark();
    if (zicon_nk_button_tip(ctx, "search", ZICON_NK_SMALL, "Find in page"))
        set_find(!find_open);
    if (zicon_nk_button_tip(ctx, "plus", ZICON_NK_SMALL, "New tab"))
        new_tab(HOME, NULL);

    if (find_open)
    {
        nk_layout_row_template_begin(ctx, 30);
        nk_layout_row_template_push_dynamic(ctx);
        for (int i = 0; i < 3; i++)
            nk_layout_row_template_push_static(ctx, 32);
        nk_layout_row_template_end(ctx);
        edit_box(EDIT_FIND, find_text, &find_len, sizeof(find_text) - 1);
        if (zicon_nk_button_tip(ctx, "chevron-up", ZICON_NK_SMALL, "Previous"))
            webkit_find_controller_search_previous(webkit_web_view_get_find_controller(web));
        if (zicon_nk_button_tip(ctx, "chevron-down", ZICON_NK_SMALL, "Next"))
            webkit_find_controller_search_next(webkit_web_view_get_find_controller(web));
        if (zicon_nk_button_tip(ctx, "x", ZICON_NK_SMALL, "Close"))
            set_find(0);
    }
}

static int side_row(const char *icon, const char *text, nk_bool on, int *closed_row)
{
    struct nk_context *ctx = &nh->ctx;
    nk_layout_row_template_begin(ctx, 30);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, 28);
    nk_layout_row_template_end(ctx);
    nk_bool sel = on;
    int hit = zicon_nk_selectable(ctx, icon, ZICON_NK_SMALL, text, NK_TEXT_LEFT, &sel);
    *closed_row = zicon_nk_button_tip(ctx, "x", ZICON_NK_SMALL, "Remove");
    return hit;
}

static void sidebar(void)
{
    struct nk_context *ctx = &nh->ctx;
    nk_layout_space_begin(ctx, NK_STATIC, nh->win->h - page_y() - 8, 1);
    nk_layout_space_push(ctx, nk_rect(0, 0, SIDE_W - 12, nh->win->h - page_y() - 8));
    if (nk_group_begin(ctx, "side", 0))
    {
        int pick = -1, drop = -1, mark = -1, unmark = -1, x;
        for (int i = 0; i < ntabs; i++)
        {
            const char *t = webkit_web_view_get_title(tabs[i].web);
            if (side_row(webkit_web_view_is_loading(tabs[i].web) ? "loader" : "globe",
                         t && *t ? t : "New Tab", i == cur, &x))
                pick = i;
            if (x)
                drop = i;
        }
        nk_layout_row_dynamic(ctx, 30, 1);
        if (zicon_nk_button_label(ctx, "plus", ZICON_NK_SMALL, "New tab", NK_TEXT_LEFT))
            new_tab(HOME, NULL);
        if (nmarks)
        {
            nk_layout_row_dynamic(ctx, 24, 1);
            zicon_nk_label(ctx, "bookmark", ZICON_NK_SMALL, "Bookmarks", NK_TEXT_LEFT, nk_rgb(150, 156, 168));
        }
        for (int i = 0; i < nmarks; i++)
        {
            if (side_row("star", marks[i].title, 0, &x))
                mark = i;
            if (x)
                unmark = i;
        }
        nk_group_end(ctx);
        if (drop >= 0)
            close_tab(drop);
        else if (pick >= 0 && pick != cur)
            select_tab(pick);
        if (unmark >= 0)
        {
            remove_mark(unmark);
            ui_dirty = 2;
        }
        else if (mark >= 0)
            webkit_web_view_load_uri(web, marks[mark].url);
    }
    nk_layout_space_end(ctx);
}

static void fill(int x, int y, int w, int h, uint32_t color)
{
    for (int j = y; j < y + h && j < nh->win->h; j++)
        for (int i = x; i < x + w && i < nh->win->w; i++)
            nh->win->buf[(size_t)j * nh->win->w + i] = color;
}

static void present(void)
{
    tab_t *t = &tabs[cur];
    int W = nh->win->w, H = nh->win->h, px = page_x(), py = page_y();
    int pw = W - px, ph = H - py;
    int w = t->w < pw ? t->w : pw;
    int h = t->h < ph ? t->h : ph;
    if (!t->page)
        w = h = 0;
    for (int y = 0; y < H; y++)
    {
        uint32_t *dst = nh->win->buf + (size_t)y * W;
        uint32_t *ui = nh->backbuf + (size_t)y * W;
        if (y < py)
        {
            memcpy(dst, ui, (size_t)W * 4);
            continue;
        }
        memcpy(dst, ui, (size_t)px * 4);
        int copy = y - py < h ? w : 0;
        if (copy)
            memcpy(dst + px, t->page + (size_t)(y - py) * t->w, (size_t)copy * 4);
        for (int x = px + copy; x < W; x++)
            dst[x] = 0xff16181d;
    }
    if (webkit_web_view_is_loading(web))
        fill(px, py, (int)(webkit_web_view_get_estimated_load_progress(web) * pw), 3, 0xff3b82f6);
    if (active_download)
        fill(px, H - 4, (int)(webkit_download_get_estimated_progress(active_download) * pw), 4, 0xff22c55e);
    harp_flush(nh->win);
}

static int db_corrupt(const char *path)
{
    if (!g_str_has_suffix(path, ".sqlite") && !g_str_has_suffix(path, ".sqlite3") &&
        !g_str_has_suffix(path, ".db"))
        return 0;
    sqlite3 *db = NULL;
    sqlite3_stmt *st = NULL;
    int bad = 0;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK)
    {
        int rc = sqlite3_prepare_v2(db, "PRAGMA quick_check(1)", -1, &st, NULL);
        if (rc == SQLITE_OK)
            rc = sqlite3_step(st);
        if (rc == SQLITE_ROW)
        {
            const char *res = (const char *)sqlite3_column_text(st, 0);
            bad = res && strcmp(res, "ok");
        }
        else
            bad = rc == SQLITE_CORRUPT || rc == SQLITE_NOTADB;
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    if (bad)
        fprintf(stderr, "surf: corrupt database %s\n", path);
    return bad;
}

static int tree_corrupt(const char *path)
{
    if (g_file_test(path, G_FILE_TEST_IS_SYMLINK))
        return 0;
    if (!g_file_test(path, G_FILE_TEST_IS_DIR))
        return db_corrupt(path);
    GDir *dir = g_dir_open(path, 0, NULL);
    if (!dir)
        return 0;
    int bad = 0;
    const char *name;
    while (!bad && (name = g_dir_read_name(dir)))
    {
        char *child = g_build_filename(path, name, NULL);
        bad = tree_corrupt(child);
        g_free(child);
    }
    g_dir_close(dir);
    return bad;
}

static void tree_remove(const char *path)
{
    if (!g_file_test(path, G_FILE_TEST_IS_SYMLINK) && g_file_test(path, G_FILE_TEST_IS_DIR))
    {
        GDir *dir = g_dir_open(path, 0, NULL);
        if (dir)
        {
            const char *name;
            GPtrArray *children = g_ptr_array_new_with_free_func(g_free);
            while ((name = g_dir_read_name(dir)))
                g_ptr_array_add(children, g_build_filename(path, name, NULL));
            g_dir_close(dir);
            for (guint i = 0; i < children->len; i++)
                tree_remove(g_ptr_array_index(children, i));
            g_ptr_array_free(children, TRUE);
        }
        rmdir(path);
    }
    else
        unlink(path);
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

int main(void)
{
    if (!harp_online())
    {
        fprintf(stderr, "surf: WM unreachable.\n");
        return 1;
    }
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nh = nk_harp_init("Surf", 60, 40, WIN_W, WIN_H, font_path);
    if (!nh)
        return 1;
    nk_harp_set_resizable(nh, 420, 300);
    setpriority(PRIO_PROCESS, 0, 5);

    setenv("WEBKIT_SKIA_CPU_PAINTING_THREADS", "2", 0);
    setenv("LP_NUM_THREADS", "2", 0);
    setenv("GST_PLUGIN_SYSTEM_PATH_1_0", "/usr/lib/gstreamer-1.0", 0);
    setenv("GST_REGISTRY_FORK", "no", 0);
    setenv("JSC_usePollingTraps", "1", 0);
    setenv("JSC_useWasmFastMemory", "0", 0);
    display = wpe_display_headless_new();
    GError *err = NULL;
    if (!wpe_display_connect(display, &err))
    {
        fprintf(stderr, "surf: %s\n", err->message);
        return 1;
    }
    char *data = g_build_filename(g_get_user_data_dir(), "surf", NULL);
    char *cache = g_build_filename(g_get_user_cache_dir(), "surf", NULL);
    char *cookies = g_build_filename(data, "cookies.sqlite", NULL);
    if (tree_corrupt(data) || tree_corrupt(cache))
    {
        fprintf(stderr, "surf: wiping browser data\n");
        tree_remove(data);
        tree_remove(cache);
    }
    g_mkdir_with_parents(data, 0700);
    session = webkit_network_session_new(data, cache);
    webkit_cookie_manager_set_persistent_storage(webkit_network_session_get_cookie_manager(session),
        cookies, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    marks_path = g_build_filename(data, "bookmarks", NULL);
    load_marks();
    g_free(data);
    g_free(cache);
    g_free(cookies);
    g_signal_connect(session, "download-started", G_CALLBACK(on_download), NULL);
    fprintf(stderr, "surf: TLS support=%d\n", g_tls_backend_supports_tls(g_tls_backend_get_default()));
    style_ui();
    new_tab(HOME, NULL);

    while (!nh->close_req)
    {
        feed_events();
        for (int i = 0; i < 64 && g_main_context_iteration(NULL, FALSE); i++)
            ;
        if (!ntabs)
            break;
        poll_dialog();
        int busy = fresh || nh->had_event;
        if (ui_dirty)
        {
            ui_dirty--;
            if (nk_begin(&nh->ctx, "Surf", nk_rect(0, 0, nh->win->w, nh->win->h),
                         NK_WINDOW_NO_SCROLLBAR))
            {
                toolbar();
                if (side_open && ntabs)
                    sidebar();
            }
            nk_end(&nh->ctx);
            if (!ntabs)
                break;
            nk_harp_request_redraw(nh);
            nk_harp_render(nh);
            fresh = 1;
        }
        static guint32 shown;
        if (fresh && now_ms() - shown >= 16)
        {
            present();
            shown = now_ms();
            fresh = 0;
        }
        zen_sleep_ms(busy ? 4 : 8);
    }

    for (int i = 0; i < ntabs; i++)
    {
        free(tabs[i].page);
        g_object_unref(tabs[i].web);
    }
    g_object_unref(session);
    g_object_unref(display);
    nk_harp_free(nh);
    return 0;
}
