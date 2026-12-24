#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <wpe/webkit.h>
#include <wpe/headless/wpe-headless.h>

#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W 900
#define WIN_H 600
#define BAR_H 44
#define HOME "https://example.com"

static nk_harp_t *nh;
static WebKitWebView *web;
static WPEView *view;
static uint32_t *page;
static int page_w, page_h, typing, buttons;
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

static void on_frame(WPEView *v, WPEBuffer *buf, gpointer data)
{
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
    uint32_t *next = realloc(page, (size_t)w * h * 4);
    if (!next)
        return;
    page = next;
    page_w = w;
    page_h = h;
    for (int y = 0; y < h; y++)
        memcpy(page + (size_t)y * w, src + y * stride, (size_t)w * 4);
    static int first = 1;
    if (first)
    {
        fprintf(stderr, "surf: first frame %dx%d\n", w, h);
        first = 0;
    }
    nk_harp_request_redraw(nh);
}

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
    char full[1100];
    url[url_len] = 0;
    if (!url_len)
        return;
    snprintf(full, sizeof(full), "%s%s", strstr(url, ":") ? "" : "https://", url);
    typing = 0;
    webkit_web_view_load_uri(web, full);
}

static void resize_page(void)
{
    WPEToplevel *top = wpe_view_get_toplevel(view);
    if (top)
        wpe_toplevel_resize(top, nh->win->w, nh->win->h - BAR_H);
    else
        wpe_view_resized(view, nh->win->w, nh->win->h - BAR_H);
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

static void feed_events(void)
{
    static int mx, my;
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
            if (my >= BAR_H)
                send_event(wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, view,
                    WPE_INPUT_SOURCE_MOUSE, now_ms(), buttons, mx, my - BAR_H, 0, 0));
        }
        else if (ev.type == HARP_EVENT_MOUSE_WHEEL)
        {
            if (my >= BAR_H)
                send_event(wpe_event_scroll_new(view, WPE_INPUT_SOURCE_MOUSE, now_ms(), 0,
                    0, ev.value, FALSE, FALSE, mx, my - BAR_H));
        }
        else if (ev.type == HARP_EVENT_MOUSE_BUTTON)
        {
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
            guint kv = keyval(ev.key);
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
                    WPE_INPUT_SOURCE_KEYBOARD, now_ms(), 0, 0, kv));
        }
    }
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

    if (!typing)
        nk_edit_unfocus(ctx);
    nk_flags f = nk_edit_string(ctx, NK_EDIT_FIELD | NK_EDIT_SIG_ENTER, url, &url_len,
                                sizeof(url) - 1, nk_filter_default);
    if (f & NK_EDIT_ACTIVATED)
        typing = 1;
    if (f & NK_EDIT_COMMITED)
        navigate();
}

static void blit_page(void)
{
    int w = page_w < nh->win->w ? page_w : nh->win->w;
    int h = page_h < nh->win->h - BAR_H ? page_h : nh->win->h - BAR_H;
    for (int y = 0; y < h; y++)
        memcpy(nh->win->buf + (size_t)(y + BAR_H) * nh->win->w, page + (size_t)y * page_w, (size_t)w * 4);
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

    WPEDisplay *display = wpe_display_headless_new();
    GError *err = NULL;
    if (!wpe_display_connect(display, &err))
    {
        fprintf(stderr, "surf: %s\n", err->message);
        return 1;
    }
    web = g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, NULL);
    view = webkit_web_view_get_wpe_view(web);
    g_signal_connect(view, "buffer-rendered", G_CALLBACK(on_frame), NULL);
    g_signal_connect(web, "notify::uri", G_CALLBACK(on_uri), NULL);
    g_signal_connect(web, "notify::is-loading", G_CALLBACK(on_uri), NULL);
    g_signal_connect(web, "load-changed", G_CALLBACK(on_load_changed), NULL);
    g_signal_connect(web, "load-failed", G_CALLBACK(on_load_failed), NULL);
    g_signal_connect(web, "load-failed-with-tls-errors", G_CALLBACK(on_tls_failed), NULL);
    g_signal_connect(web, "web-process-terminated", G_CALLBACK(on_terminated), NULL);
    fprintf(stderr, "surf: TLS support=%d\n", g_tls_backend_supports_tls(g_tls_backend_get_default()));
    resize_page();
    wpe_view_map(view);
    wpe_view_focus_in(view);
    webkit_web_view_load_uri(web, HOME);

    while (!nh->close_req)
    {
        feed_events();
        for (int i = 0; i < 64 && g_main_context_iteration(NULL, FALSE); i++)
            ;
        if (nk_begin(&nh->ctx, "Surf", nk_rect(0, 0, nh->win->w, nh->win->h),
                     NK_WINDOW_NO_SCROLLBAR))
            toolbar();
        nk_end(&nh->ctx);
        nk_harp_render(nh);
        if (nh->need_flush && page)
            blit_page();
        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }

    g_object_unref(web);
    g_object_unref(display);
    free(page);
    nk_harp_free(nh);
    return 0;
}
