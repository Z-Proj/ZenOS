#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <glib/gstdio.h>
#include <wpe/webkit.h>
#include <wpe/headless/wpe-headless.h>

#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"
#include "shelf_dialog.h"

#define WIN_W 900
#define WIN_H 600
#define BAR_H 78
#define MAX_TABS 8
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
static int ntabs, cur, typing, buttons, focus_url, fresh;
static WebKitWebView *web;
static WPEView *view;
static WPEDisplay *display;
static WebKitNetworkSession *session;
static shelf_dialog_t dialog;
static WebKitDownload *ask_download, *active_download;
static WebKitFileChooserRequest *ask_files;
static char url[1024] = HOME;
static int url_len = sizeof(HOME) - 1;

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
        nk_harp_request_redraw(nh);
    }
}

static void on_uri(void);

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
}

static void on_uri(void)
{
    const char *u = webkit_web_view_get_uri(web);
    if (u && *u && !typing)
        url_len = snprintf(url, sizeof(url), "%s", u);
    if (url_len >= (int)sizeof(url))
        url_len = sizeof(url) - 1;
    nk_harp_request_redraw(nh);
}

static void navigate(void)
{
    url[url_len] = 0;
    if (!url_len)
        return;
    typing = 0;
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
    WPEToplevel *top = wpe_view_get_toplevel(view);
    if (top)
        wpe_toplevel_resize(top, nh->win->w, nh->win->h - BAR_H);
    else
        wpe_view_resized(view, nh->win->w, nh->win->h - BAR_H);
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
    typing = 0;
    fresh = 1;
    resize_page();
    wpe_view_map(view);
    wpe_view_focus_in(view);
    on_uri();
}

static WebKitWebView *new_tab(const char *uri, WebKitWebView *related);

static void redraw(void)
{
    fresh = 1;
    nk_harp_request_redraw(nh);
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
    if (shelf_dialog_start(&dialog, "--save", "Save file", "/", NULL, name, NULL))
        return FALSE;
    ask_download = g_object_ref(d);
    return TRUE;
}

static void on_download(WebKitNetworkSession *s, WebKitDownload *d, gpointer data)
{
    g_set_object(&active_download, d);
    webkit_download_set_allow_overwrite(d, TRUE);
    g_signal_connect(d, "decide-destination", G_CALLBACK(on_destination), NULL);
    g_signal_connect(d, "notify::estimated-progress", G_CALLBACK(redraw), NULL);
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
    if (ask_download || ask_files || shelf_dialog_start(&dialog, "--open", "Choose file", "/", NULL, NULL, NULL))
        webkit_file_chooser_request_cancel(request);
    else
        ask_files = g_object_ref(request);
    return TRUE;
}

static void poll_dialog(void)
{
    char path[SHELF_PATH_MAX] = "";
    if (!ask_download && !ask_files)
        return;
    int r = shelf_dialog_poll(&dialog, path, sizeof(path));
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
    WebKitWebView *v = g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display,
        related ? "related-view" : "network-session",
        related ? (gpointer)related : (gpointer)session, NULL);
    tabs[ntabs] = (tab_t){ .web = v, .view = webkit_web_view_get_wpe_view(v) };
    g_signal_connect(tabs[ntabs].view, "buffer-rendered", G_CALLBACK(on_frame), NULL);
    g_signal_connect(v, "notify::uri", G_CALLBACK(on_uri), NULL);
    g_signal_connect(v, "notify::title", G_CALLBACK(on_uri), NULL);
    g_signal_connect(v, "notify::is-loading", G_CALLBACK(on_uri), NULL);
    g_signal_connect(v, "notify::estimated-load-progress", G_CALLBACK(on_uri), NULL);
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

static int shortcut(int k)
{
    double z = webkit_web_view_get_zoom_level(web);
    if (k == 't') new_tab(HOME, NULL);
    else if (k == 'w') close_tab(cur);
    else if (k == 'r') webkit_web_view_reload(web);
    else if (k == 's') webkit_web_view_download_uri(web, webkit_web_view_get_uri(web));
    else if (k == 'l') { typing = 1; focus_url = 1; }
    else if (k == '=' || k == '+') webkit_web_view_set_zoom_level(web, z + 0.1);
    else if (k == '-' && z > 0.4) webkit_web_view_set_zoom_level(web, z - 0.1);
    else if (k == '0') webkit_web_view_set_zoom_level(web, 1.0);
    else return 0;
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
        WPE_INPUT_SOURCE_MOUSE, now_ms(), buttons, x, y - BAR_H, 0, 0));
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
        }
        else if (ev.type == HARP_EVENT_MOUSE_MOVE)
        {
            mx = ev.x;
            my = ev.y;
            nk_input_motion(&nh->ctx, mx, my);
            moved = my >= BAR_H;
        }
        else if (ev.type == HARP_EVENT_MOUSE_WHEEL)
        {
            if (my >= BAR_H)
                send_event(wpe_event_scroll_new(view, WPE_INPUT_SOURCE_MOUSE, now_ms(), 0,
                    0, ev.value, FALSE, FALSE, mx, my - BAR_H));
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
            if (b == 1)
                nk_input_button(&nh->ctx, NK_BUTTON_LEFT, ev.x, ev.y, down);
            if (ev.y >= BAR_H || (!down && buttons))
            {
                if (down)
                {
                    typing = 0;
                    if (b == 1) buttons |= WPE_MODIFIER_POINTER_BUTTON1;
                }
                else if (b == 1)
                    buttons &= ~WPE_MODIFIER_POINTER_BUTTON1;
                send_event(wpe_event_pointer_button_new(
                    down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, view,
                    WPE_INPUT_SOURCE_MOUSE, now_ms(), buttons, b, ev.x, ev.y - BAR_H, down ? 1 : 0));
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
                if (ev.value && shortcut(k))
                    continue;
            }
            guint kv = keyval(k);
            if (typing)
            {
                if (!ev.value) continue;
                if (kv == 0xff08) nk_input_key(&nh->ctx, NK_KEY_BACKSPACE, 1);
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

static void toolbar(void)
{
    struct nk_context *ctx = &nh->ctx;
    int loading = webkit_web_view_is_loading(web);
    nk_layout_row_template_begin(ctx, 30);
    for (int i = 0; i < 4; i++)
        nk_layout_row_template_push_static(ctx, 32);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);

    if (zicon_nk_button_tip(ctx, "chevron-left", ZICON_NK_SMALL, "Back"))
        webkit_web_view_go_back(web);
    if (zicon_nk_button_tip(ctx, "chevron-right", ZICON_NK_SMALL, "Forward"))
        webkit_web_view_go_forward(web);
    if (zicon_nk_button_tip(ctx, loading ? "x" : "sync", ZICON_NK_SMALL, loading ? "Stop" : "Reload"))
    {
        if (loading) webkit_web_view_stop_loading(web);
        else webkit_web_view_reload(web);
    }
    if (zicon_nk_button_tip(ctx, "home", ZICON_NK_SMALL, "Home"))
        webkit_web_view_load_uri(web, HOME);

    if (focus_url)
    {
        nk_edit_focus(ctx, NK_EDIT_ALWAYS_INSERT_MODE);
        focus_url = 0;
    }
    else if (!typing)
        nk_edit_unfocus(ctx);
    nk_flags f = nk_edit_string(ctx, NK_EDIT_FIELD | NK_EDIT_SIG_ENTER, url, &url_len,
                                sizeof(url) - 1, nk_filter_default);
    if (f & NK_EDIT_ACTIVATED)
        typing = 1;
    if (f & NK_EDIT_COMMITED)
        navigate();

    nk_layout_row_template_begin(ctx, 26);
    for (int i = 0; i < ntabs; i++)
        nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, 28);
    nk_layout_row_template_push_static(ctx, 28);
    nk_layout_row_template_end(ctx);
    for (int i = 0; i < ntabs; i++)
    {
        const char *t = webkit_web_view_get_title(tabs[i].web);
        char label[24];
        snprintf(label, sizeof(label), "%s%.18s", i == cur ? "> " : "", t && *t ? t : "New Tab");
        if (nk_button_label(ctx, label) && i != cur)
            select_tab(i);
    }
    if (nk_button_label(ctx, "+"))
        new_tab(HOME, NULL);
    if (nk_button_label(ctx, "x"))
        close_tab(cur);
}

static void blit_page(void)
{
    tab_t *t = &tabs[cur];
    if (!t->page)
        return;
    int w = t->w < nh->win->w ? t->w : nh->win->w;
    int h = t->h < nh->win->h - BAR_H ? t->h : nh->win->h - BAR_H;
    for (int y = 0; y < h; y++)
        memcpy(nh->win->buf + (size_t)(y + BAR_H) * nh->win->w, t->page + (size_t)y * t->w, (size_t)w * 4);
    if (webkit_web_view_is_loading(web))
    {
        int p = (int)(webkit_web_view_get_estimated_load_progress(web) * nh->win->w);
        for (int y = BAR_H; y < BAR_H + 3; y++)
            for (int x = 0; x < p; x++)
                nh->win->buf[(size_t)y * nh->win->w + x] = 0xff3b82f6;
    }
    if (active_download)
    {
        int p = (int)(webkit_download_get_estimated_progress(active_download) * nh->win->w);
        for (int y = nh->win->h - 4; y < nh->win->h; y++)
            for (int x = 0; x < p; x++)
                nh->win->buf[(size_t)y * nh->win->w + x] = 0xff22c55e;
    }
}

int main(void)
{
    if (!harp_online())
    {
        fprintf(stderr, "surf: WM unreachable.\n");
        return 1;
    }
    nh = nk_harp_init("Surf", 60, 40, WIN_W, WIN_H, "/lib/fonts/default.ttf");
    if (!nh)
        return 1;
    nk_harp_set_resizable(nh, 420, 300);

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
    g_mkdir_with_parents(data, 0700);
    session = webkit_network_session_new(data, cache);
    webkit_cookie_manager_set_persistent_storage(webkit_network_session_get_cookie_manager(session),
        cookies, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    g_free(data);
    g_free(cache);
    g_free(cookies);
    g_signal_connect(session, "download-started", G_CALLBACK(on_download), NULL);
    fprintf(stderr, "surf: TLS support=%d\n", g_tls_backend_supports_tls(g_tls_backend_get_default()));
    new_tab(HOME, NULL);

    while (!nh->close_req)
    {
        feed_events();
        for (int i = 0; i < 64 && g_main_context_iteration(NULL, FALSE); i++)
            ;
        if (nk_begin(&nh->ctx, "Surf", nk_rect(0, 0, nh->win->w, nh->win->h),
                     NK_WINDOW_NO_SCROLLBAR))
            toolbar();
        nk_end(&nh->ctx);
        if (!ntabs)
            break;
        poll_dialog();
        nk_harp_render(nh);
        if (nh->need_flush)
            blit_page();
        nk_harp_flush(nh);
        zen_sleep_ms(fresh || nh->had_event ? 1 : 10);
        fresh = 0;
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
