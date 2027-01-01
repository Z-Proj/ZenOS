#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <linux/input.h>
#include "../userlib.h"

#define WM_SOCK "wm:events"

#define WM_MSG_REGISTER 1
#define WM_MSG_DIRTY 2
#define WM_MSG_UNREGISTER 3
#define WM_MSG_RETITLE 4
#define WM_MSG_RESIZE_REQ 5
#define WM_MSG_CAPTURE 6
#define WM_MSG_RELOAD_BG 7
#define WM_MSG_RELOAD_DOCK 8
#define WM_MSG_SET_FLAGS   9

#define HARP_EVENT_FOCUS 1
#define HARP_EVENT_BLUR 2
#define HARP_EVENT_MOUSE_MOVE 3
#define HARP_EVENT_MOUSE_BUTTON 4
#define HARP_EVENT_KEY 5
#define HARP_EVENT_RESIZE 6
#define HARP_EVENT_CLOSE_REQ 7
#define HARP_EVENT_EXPOSE 8
#define HARP_EVENT_MOUSE_RAW_MOVE 9
#define HARP_EVENT_MOUSE_WHEEL 10

#define HARP_MOD_SHIFT 0x01
#define HARP_MOD_CTRL 0x02
#define HARP_MOD_ALT 0x04
#define HARP_MOD_CAPS 0x08

#pragma pack(push, 1)
typedef struct
{
    uint8_t type;
    uint32_t pid;
    int32_t x, y, w, h;
    uint8_t buf_index;
    char title[64];
} wm_msg_t;

typedef struct
{
    uint16_t type;
    uint16_t code;
    int32_t value;
    int32_t x, y;
    uint32_t modifiers;
    int32_t key;
    int32_t w, h;
} harp_event_t;
#pragma pack(pop)

typedef struct
{
    int32_t x, y, w, h;
    uint32_t *buf;
    uint32_t *buf_base;
    int cur_index;
    uint32_t pid;
    char shmname[32];
    char evname[32];
    socket_file_t *sock;
    socket_file_t *event_sock;
    int focused;
    int shm_gen;
} harp_window_t;

__attribute__((weak)) uint32_t harp_window_seq;
__attribute__((weak)) uint8_t harp_window_used[256];

static inline void harp_flush_rect(harp_window_t *gw, int x, int y, int w, int h);

static inline bool harp_online(void)
{
    for (int retry = 0; retry < 10; retry++)
    {
        if (socket_exists(WM_SOCK))
            break;
        zen_sleep_ms(10);
        if (retry == 9)
            return false;
    }
    return true;
}

static inline harp_window_t *harp_open(const char *title, int x, int y, int w, int h)
{
    wm_msg_t msg;
    harp_window_t *gw;
    for (int retry = 0; retry < 3000; retry++)
    {
        if (socket_exists(WM_SOCK))
            break;
        zen_sleep_ms(10);
        if (retry == 2999)
            return NULL;
    }

    gw = (harp_window_t *)malloc(sizeof(harp_window_t));
    if (!gw)
        return NULL;
    memset(gw, 0, sizeof(*gw));
    gw->x = x;
    gw->y = y;
    gw->w = w;
    gw->h = h;
    uint32_t slot = 0;
    int claimed = 0;
    for (int tries = 0; tries < 256 && !claimed; tries++)
    {
        slot = __atomic_fetch_add(&harp_window_seq, 1, __ATOMIC_RELAXED) & 0xFFu;
        claimed = !__atomic_exchange_n(&harp_window_used[slot], 1, __ATOMIC_ACQ_REL);
    }
    if (!claimed)
    {
        free(gw);
        return NULL;
    }
    gw->pid = ((uint32_t)getpid() & 0xFFFFFFu) | (slot << 24);

    snprintf(gw->shmname, sizeof(gw->shmname), "wm:shm_%u", gw->pid);
    snprintf(gw->evname, sizeof(gw->evname), "wm:ev_%u", gw->pid);

    shm_info_t si;

    if (zen_shm_create(gw->shmname, (size_t)(w * h * 4) * 2, &si) < 0)
    {
        harp_window_used[slot] = 0;
        free(gw);
        return NULL;
    }
    gw->buf_base = (uint32_t *)si.addr;
    gw->cur_index = 0;
    gw->buf = gw->buf_base;
    memset(gw->buf_base, 0, (size_t)(w * h * 4) * 2);

    socket_delete(gw->evname);
    if (socket_create(gw->evname) < 0)
    {
        zen_shm_close(gw->shmname);
        harp_window_used[slot] = 0;
        free(gw);
        return NULL;
    }
    if (socket_open(gw->evname, &gw->event_sock) < 0 || !gw->event_sock)
    {
        socket_delete(gw->evname);
        zen_shm_close(gw->shmname);
        harp_window_used[slot] = 0;
        free(gw);
        return NULL;
    }

    for (int retry = 0; retry < 3000; retry++)
    {
        if (socket_open(WM_SOCK, &gw->sock) == 0 && gw->sock)
            break;
        zen_sleep_ms(10);
        if (retry == 2999)
        {
            socket_close(gw->event_sock);
            socket_delete(gw->evname);
            zen_shm_close(gw->shmname);
            harp_window_used[slot] = 0;
            free(gw);
            return NULL;
        }
    }

    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_REGISTER;
    msg.pid = gw->pid;
    msg.x = x;
    msg.y = y;
    msg.w = w;
    msg.h = h;
    strncpy(msg.title, title, sizeof(msg.title) - 1);
    socket_write(gw->sock, &msg, sizeof(msg));

    return gw;
}

static inline int harp_poll_event(harp_window_t *gw, harp_event_t *ev)
{
    uint32_t got;
    if (!gw || !gw->event_sock || !ev)
        return 0;
    if (socket_available(gw->event_sock) < sizeof(*ev))
        return 0;
    got = 0;
    if (socket_read(gw->event_sock, ev, sizeof(*ev), &got) < 0 || got < sizeof(*ev))
        return 0;
    if (ev->type == HARP_EVENT_FOCUS)
        gw->focused = 1;
    else if (ev->type == HARP_EVENT_BLUR)
        gw->focused = 0;
    return 1;
}

static inline void harp_flush(harp_window_t *gw)
{
    if (!gw)
        return;
    harp_flush_rect(gw, 0, 0, gw->w, gw->h);
    gw->cur_index ^= 1;
    gw->buf = gw->buf_base + (size_t)gw->cur_index * (size_t)gw->w * (size_t)gw->h;
}

static inline void harp_flush_rect(harp_window_t *gw, int x, int y, int w, int h)
{
    wm_msg_t msg;
    if (!gw || !gw->sock)
        return;
    if (w <= 0 || h <= 0)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_DIRTY;
    msg.pid = gw->pid;
    msg.x = x;
    msg.y = y;
    msg.w = w;
    msg.h = h;
    msg.buf_index = (uint8_t)gw->cur_index;
    socket_write(gw->sock, &msg, sizeof(msg));
}

static inline void harp_set_resizable(harp_window_t *gw, int min_w, int min_h)
{
    wm_msg_t msg;
    if (!gw || !gw->sock)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_SET_FLAGS;
    msg.pid = gw->pid;
    msg.x = min_w;
    msg.y = min_h;
    msg.buf_index = 1;
    socket_write(gw->sock, &msg, sizeof(msg));
}

static inline int harp_resize(harp_window_t *gw, int w, int h)
{
    if (!gw || !gw->sock || w <= 0 || h <= 0)
        return -1;
    if (w == gw->w && h == gw->h)
        return 0;
    int gen = gw->shm_gen % 255 + 1;
    char nm[32];
    snprintf(nm, sizeof(nm), "wm:shm_%u_%u", gw->pid, (unsigned)gen);
    size_t half = (size_t)w * (size_t)h;
    shm_info_t si;
    if (zen_shm_create(nm, half * 4 * 2, &si) < 0)
        return -1;
    uint32_t *nb = (uint32_t *)si.addr;
    memset(nb, 0, half * 4 * 2);
    int cw = gw->w < w ? gw->w : w;
    int ch = gw->h < h ? gw->h : h;
    const uint32_t *front = gw->buf_base + (size_t)(gw->cur_index ^ 1) * (size_t)gw->w * (size_t)gw->h;
    for (int y = 0; y < ch; y++)
    {
        memcpy(nb + (size_t)y * w, front + (size_t)y * gw->w, (size_t)cw * 4);
        memcpy(nb + half + (size_t)y * w, front + (size_t)y * gw->w, (size_t)cw * 4);
    }
    wm_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_RESIZE_REQ;
    msg.pid = gw->pid;
    msg.w = w;
    msg.h = h;
    msg.buf_index = (uint8_t)gen;
    socket_write(gw->sock, &msg, sizeof(msg));
    zen_shm_close(gw->shmname);
    strncpy(gw->shmname, nm, sizeof(gw->shmname) - 1);
    gw->shmname[sizeof(gw->shmname) - 1] = 0;
    gw->shm_gen = gen;
    gw->buf_base = nb;
    gw->w = w;
    gw->h = h;
    gw->cur_index = 1;
    gw->buf = nb + half;
    return 0;
}

static inline void harp_retitle(harp_window_t *gw, const char *title)
{
    wm_msg_t msg;
    if (!gw || !gw->sock)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_RETITLE;
    msg.pid = gw->pid;
    strncpy(msg.title, title, sizeof(msg.title) - 1);
    socket_write(gw->sock, &msg, sizeof(msg));
}

static inline void harp_reload_wallpaper(harp_window_t *gw)
{
    wm_msg_t msg;
    if (!gw || !gw->sock)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_RELOAD_BG;
    msg.pid = gw->pid;
    socket_write(gw->sock, &msg, sizeof(msg));
}

static inline void harp_reload_dock(harp_window_t *gw)
{
    wm_msg_t msg;
    if (!gw || !gw->sock)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_RELOAD_DOCK;
    msg.pid = gw->pid;
    socket_write(gw->sock, &msg, sizeof(msg));
}

static inline void harp_set_mouse_capture(harp_window_t *gw, int captured)
{
    wm_msg_t msg;
    if (!gw || !gw->sock)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = WM_MSG_CAPTURE;
    msg.pid = gw->pid;
    msg.x = captured ? 1 : 0;
    socket_write(gw->sock, &msg, sizeof(msg));
}

static inline void harp_close(harp_window_t *gw)
{
    if (!gw)
        return;
    if (gw->sock)
    {
        wm_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.type = WM_MSG_UNREGISTER;
        msg.pid = gw->pid;
        socket_write(gw->sock, &msg, sizeof(msg));
        socket_close(gw->sock);
    }
    if (gw->event_sock)
        socket_close(gw->event_sock);
    socket_delete(gw->evname);
    zen_shm_close(gw->shmname);
    harp_window_used[gw->pid >> 24] = 0;
    free(gw);
}

static inline void harp_pixel(harp_window_t *gw, int x, int y, uint32_t c)
{
    if (!gw || x < 0 || y < 0 || x >= gw->w || y >= gw->h)
        return;
    gw->buf[y * gw->w + x] = c;
}

static inline void harp_fill(harp_window_t *gw, uint32_t c)
{
    if (!gw)
        return;
    for (int i = 0; i < gw->w * gw->h; i++)
        gw->buf[i] = c;
}

static inline void harp_rect(harp_window_t *gw, int x, int y, int w, int h, uint32_t c)
{
    int x1 = x < 0 ? 0 : x;
    int y1 = y < 0 ? 0 : y;
    int x2 = x + w > gw->w ? gw->w : x + w;
    int y2 = y + h > gw->h ? gw->h : y + h;
    for (int row = y1; row < y2; row++)
    {
        uint32_t *line = gw->buf + row * gw->w;
        for (int col = x1; col < x2; col++)
            line[col] = c;
    }
}

static inline void harp_hline(harp_window_t *gw, int x, int y, int w, uint32_t c)
{
    harp_rect(gw, x, y, w, 1, c);
}

static inline void harp_vline(harp_window_t *gw, int x, int y, int h, uint32_t c)
{
    harp_rect(gw, x, y, 1, h, c);
}

static inline void harp_rect_outline(harp_window_t *gw, int x, int y, int w, int h, uint32_t c)
{
    harp_hline(gw, x, y, w, c);
    harp_hline(gw, x, y + h - 1, w, c);
    harp_vline(gw, x, y, h, c);
    harp_vline(gw, x + w - 1, y, h, c);
}
#define WM_MSG_NOTIFY      10
#define WM_MSG_NOTIFY_BODY 11
#define WM_MSG_TRAY_SET    12
#define WM_MSG_TRAY_REMOVE 13
#define HARP_EVENT_TRAY    11

static inline void harp_send_text(socket_file_t *sock, uint32_t type, uint32_t pid, const char *text, int x)
{
    wm_msg_t msg;
    if (!sock)
        return;
    memset(&msg, 0, sizeof(msg));
    msg.type = type;
    msg.pid = pid;
    msg.x = x;
    strncpy(msg.title, text, sizeof(msg.title) - 1);
    socket_write(sock, &msg, sizeof(msg));
}

static inline int harp_notify(const char *title, const char *body)
{
    socket_file_t *sock = NULL;
    if (socket_exists(WM_SOCK))
        socket_open(WM_SOCK, &sock);
    if (!sock)
        return -1;
    uint32_t pid = (uint32_t)getpid() & 0xFFFFFFu;
    harp_send_text(sock, WM_MSG_NOTIFY, pid, title, 0);
    if (body && *body)
        harp_send_text(sock, WM_MSG_NOTIFY_BODY, pid, body, 0);
    socket_close(sock);
    return 0;
}

static inline void harp_tray_set(harp_window_t *gw, const char *icon, uint32_t rgb)
{
    if (gw)
        harp_send_text(gw->sock, WM_MSG_TRAY_SET, gw->pid, icon, (int)rgb);
}

static inline void harp_tray_remove(harp_window_t *gw)
{
    if (gw)
        harp_send_text(gw->sock, WM_MSG_TRAY_REMOVE, gw->pid, "", 0);
}

#define WM_MSG_CLIP        14

#define HARP_CLIP_FILE "/tmp/harp.clip"

static inline void harp_clip_store(const char *text)
{
    int fd = open(HARP_CLIP_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return;
    size_t n = strlen(text), at = 0;
    for (ssize_t put; at < n && (put = write(fd, text + at, n - at)) > 0;)
        at += (size_t)put;
    close(fd);
}

static inline size_t harp_paste(char *out, size_t cap)
{
    size_t n = 0;
    int fd = open(HARP_CLIP_FILE, O_RDONLY);
    if (fd >= 0)
    {
        for (ssize_t got; n + 1 < cap && (got = read(fd, out + n, cap - 1 - n)) > 0;)
            n += (size_t)got;
        close(fd);
    }
    if (cap)
        out[n] = '\0';
    return n;
}

static inline int harp_copy(const char *text)
{
    harp_clip_store(text);
    socket_file_t *sock = NULL;
    if (socket_exists(WM_SOCK))
        socket_open(WM_SOCK, &sock);
    if (!sock)
        return -1;
    uint32_t pid = (uint32_t)getpid() & 0xFFFFFFu;
    size_t n = strlen(text);
    for (size_t at = 0; at < n; at += 63)
        harp_send_text(sock, WM_MSG_CLIP, pid, text + at, n - at > 63);
    socket_close(sock);
    return 0;
}
