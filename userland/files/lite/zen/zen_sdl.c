#include <stdio.h>
#include <string.h>
#include <time.h>
#include <linux/input.h>
#include "../../../include/harp_api.h"
#include "SDL2/SDL.h"

#define QCAP 512
#define SPECIAL 0x40000000

struct SDL_Window {
    harp_window_t *hw;
    int w, h;
};

struct SDL_Cursor {
    int id;
};

static SDL_Window g_win;
static SDL_Surface g_surf;
static SDL_Event queue[QCAP];
static int qhead, qtail;
static char *clip;
static int focused = 1;
static int last_mx, last_my;
static int ctrl_down, alt_down, meta_down;
static uint32_t last_click_ms;
static int last_click_x, last_click_y, click_count;

static const unsigned char charmap[128] = {
    [KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5',
    [KEY_6] = '6', [KEY_7] = '7', [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0',
    [KEY_MINUS] = '-', [KEY_EQUAL] = '=',
    [KEY_Q] = 'q', [KEY_W] = 'w', [KEY_E] = 'e', [KEY_R] = 'r', [KEY_T] = 't',
    [KEY_Y] = 'y', [KEY_U] = 'u', [KEY_I] = 'i', [KEY_O] = 'o', [KEY_P] = 'p',
    [KEY_LEFTBRACE] = '[', [KEY_RIGHTBRACE] = ']',
    [KEY_A] = 'a', [KEY_S] = 's', [KEY_D] = 'd', [KEY_F] = 'f', [KEY_G] = 'g',
    [KEY_H] = 'h', [KEY_J] = 'j', [KEY_K] = 'k', [KEY_L] = 'l',
    [KEY_SEMICOLON] = ';', [KEY_APOSTROPHE] = '\'', [KEY_GRAVE] = '`',
    [KEY_BACKSLASH] = '\\',
    [KEY_Z] = 'z', [KEY_X] = 'x', [KEY_C] = 'c', [KEY_V] = 'v', [KEY_B] = 'b',
    [KEY_N] = 'n', [KEY_M] = 'm', [KEY_COMMA] = ',', [KEY_DOT] = '.', [KEY_SLASH] = '/'
};

static const struct { int code; const char *name; } specials[] = {
    {KEY_ESC, "Escape"}, {KEY_ENTER, "Return"}, {KEY_BACKSPACE, "Backspace"},
    {KEY_TAB, "Tab"}, {KEY_SPACE, "Space"},
    {KEY_LEFTCTRL, "Left Ctrl"}, {KEY_RIGHTCTRL, "Right Ctrl"},
    {KEY_LEFTSHIFT, "Left Shift"}, {KEY_RIGHTSHIFT, "Right Shift"},
    {KEY_LEFTALT, "Left Alt"}, {KEY_RIGHTALT, "Right Alt"},
    {KEY_LEFTMETA, "Left GUI"}, {KEY_RIGHTMETA, "Right GUI"},
    {KEY_CAPSLOCK, "CapsLock"},
    {KEY_UP, "Up"}, {KEY_DOWN, "Down"}, {KEY_LEFT, "Left"}, {KEY_RIGHT, "Right"},
    {KEY_HOME, "Home"}, {KEY_END, "End"}, {KEY_PAGEUP, "PageUp"}, {KEY_PAGEDOWN, "PageDown"},
    {KEY_INSERT, "Insert"}, {KEY_DELETE, "Delete"},
    {KEY_F1, "F1"}, {KEY_F2, "F2"}, {KEY_F3, "F3"}, {KEY_F4, "F4"}, {KEY_F5, "F5"},
    {KEY_F6, "F6"}, {KEY_F7, "F7"}, {KEY_F8, "F8"}, {KEY_F9, "F9"}, {KEY_F10, "F10"},
    {KEY_F11, "F11"}, {KEY_F12, "F12"}
};

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

static void push(const SDL_Event *e)
{
    int next = (qtail + 1) % QCAP;
    if (next == qhead)
        return;
    queue[qtail] = *e;
    qtail = next;
}

static int keysym_for(int code)
{
    unsigned i;
    if (code >= 0 && code < 128 && charmap[code])
        return charmap[code];
    for (i = 0; i < sizeof(specials) / sizeof(specials[0]); i++)
        if (specials[i].code == code)
            return SPECIAL | code;
    return 0;
}

static void push_key(int type, int sym)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = (uint32_t)type;
    e.key.keysym.sym = sym;
    push(&e);
}

static void track_mods(int code, int down)
{
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL)
        ctrl_down = down;
    else if (code == KEY_LEFTALT || code == KEY_RIGHTALT)
        alt_down = down;
    else if (code == KEY_LEFTMETA || code == KEY_RIGHTMETA)
        meta_down = down;
}

static void on_key(const harp_event_t *ev)
{
    int down = ev->value != 0;
    int sym = keysym_for(ev->code);
    track_mods(ev->code, down);
    if (!sym)
        return;
    push_key(down ? SDL_KEYDOWN : SDL_KEYUP, sym);
    if (down && !ctrl_down && !alt_down && !meta_down && ev->key >= 0x20 && ev->key < 0x7F) {
        SDL_Event t;
        memset(&t, 0, sizeof(t));
        t.type = SDL_TEXTINPUT;
        t.text.text[0] = (char)ev->key;
        push(&t);
    }
}

static void on_button(const harp_event_t *ev)
{
    SDL_Event e;
    int b, down = ev->value != 0;
    if (ev->code == BTN_LEFT)
        b = 1;
    else if (ev->code == BTN_MIDDLE)
        b = 2;
    else if (ev->code == BTN_RIGHT)
        b = 3;
    else
        return;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.button = (uint8_t)b;
    e.button.x = ev->x;
    e.button.y = ev->y;
    if (down) {
        uint32_t t = now_ms();
        int dx = ev->x - last_click_x, dy = ev->y - last_click_y;
        if (t - last_click_ms < 400 && dx * dx + dy * dy < 25)
            click_count++;
        else
            click_count = 1;
        last_click_ms = t;
        last_click_x = ev->x;
        last_click_y = ev->y;
    }
    e.button.clicks = (uint8_t)click_count;
    push(&e);
}

static void pump(void)
{
    harp_event_t ev;
    SDL_Event e;
    if (!g_win.hw)
        return;
    while (harp_poll_event(g_win.hw, &ev)) {
        memset(&e, 0, sizeof(e));
        switch (ev.type) {
        case HARP_EVENT_CLOSE_REQ:
            e.type = SDL_QUIT;
            push(&e);
            break;
        case HARP_EVENT_FOCUS:
            focused = 1;
            e.type = SDL_WINDOWEVENT;
            e.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
            push(&e);
            e.window.event = SDL_WINDOWEVENT_EXPOSED;
            push(&e);
            break;
        case HARP_EVENT_BLUR:
            focused = 0;
            ctrl_down = alt_down = meta_down = 0;
            break;
        case HARP_EVENT_KEY:
            on_key(&ev);
            break;
        case HARP_EVENT_MOUSE_MOVE:
            e.type = SDL_MOUSEMOTION;
            e.motion.x = ev.x;
            e.motion.y = ev.y;
            e.motion.xrel = ev.x - last_mx;
            e.motion.yrel = ev.y - last_my;
            last_mx = ev.x;
            last_my = ev.y;
            push(&e);
            break;
        case HARP_EVENT_MOUSE_BUTTON:
            on_button(&ev);
            break;
        case HARP_EVENT_MOUSE_WHEEL:
            e.type = SDL_MOUSEWHEEL;
            e.wheel.y = ev.value;
            push(&e);
            break;
        default:
            break;
        }
    }
}

int SDL_Init(uint32_t flags)
{
    (void)flags;
    if (!harp_online()) {
        fprintf(stderr, "lite: WM unreachable.\n");
        exit(1);
    }
    return 0;
}

void SDL_Quit(void)
{
}

void SDL_EnableScreenSaver(void)
{
}

uint8_t SDL_EventState(uint32_t type, int state)
{
    (void)type;
    return (uint8_t)state;
}

int SDL_GetCurrentDisplayMode(int index, SDL_DisplayMode *mode)
{
    (void)index;
    mode->w = 1200;
    mode->h = 760;
    return 0;
}

int SDL_GetDisplayDPI(int index, float *ddpi, float *hdpi, float *vdpi)
{
    (void)index;
    if (ddpi)
        *ddpi = 96.0f;
    if (hdpi)
        *hdpi = 96.0f;
    if (vdpi)
        *vdpi = 96.0f;
    return 0;
}

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, uint32_t flags)
{
    (void)x;
    (void)y;
    (void)flags;
    g_win.hw = harp_open(title && *title ? title : "Lite", 40, 30, w, h);
    if (!g_win.hw)
        return NULL;
    g_win.w = w;
    g_win.h = h;
    g_surf.w = w;
    g_surf.h = h;
    g_surf.pixels = calloc((size_t)w * (size_t)h, 4);
    if (!g_surf.pixels)
        return NULL;
    return &g_win;
}

void SDL_DestroyWindow(SDL_Window *win)
{
    if (win && win->hw) {
        harp_close(win->hw);
        win->hw = NULL;
    }
}

SDL_Surface *SDL_GetWindowSurface(SDL_Window *win)
{
    (void)win;
    return &g_surf;
}

static void copy_rect(const SDL_Rect *r)
{
    int x0 = r->x, y0 = r->y, x1 = r->x + r->w, y1 = r->y + r->h, x, y;
    const uint32_t *src = (const uint32_t *)g_surf.pixels;
    uint32_t *dst = g_win.hw->buf;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > g_win.w)
        x1 = g_win.w;
    if (y1 > g_win.h)
        y1 = g_win.h;
    for (y = y0; y < y1; y++) {
        const uint32_t *s = src + (size_t)y * g_win.w;
        uint32_t *d = dst + (size_t)y * g_win.w;
        for (x = x0; x < x1; x++)
            d[x] = s[x] | 0xFF000000u;
    }
}

int SDL_UpdateWindowSurfaceRects(SDL_Window *win, const SDL_Rect *rects, int count)
{
    int i;
    (void)win;
    if (!g_win.hw)
        return -1;
    for (i = 0; i < count; i++)
        copy_rect(&rects[i]);
    harp_flush(g_win.hw);
    for (i = 0; i < count; i++)
        copy_rect(&rects[i]);
    return 0;
}

void SDL_ShowWindow(SDL_Window *win)
{
    (void)win;
}

void SDL_SetWindowTitle(SDL_Window *win, const char *title)
{
    (void)win;
    (void)title;
}

void SDL_SetWindowIcon(SDL_Window *win, SDL_Surface *icon)
{
    (void)win;
    (void)icon;
}

SDL_Surface *SDL_CreateRGBSurfaceFrom(void *pixels, int w, int h, int depth, int pitch,
                                      uint32_t rm, uint32_t gm, uint32_t bm, uint32_t am)
{
    (void)pixels; (void)w; (void)h; (void)depth; (void)pitch;
    (void)rm; (void)gm; (void)bm; (void)am;
    return NULL;
}

void SDL_FreeSurface(SDL_Surface *surf)
{
    (void)surf;
}

int SDL_SetWindowFullscreen(SDL_Window *win, uint32_t flags)
{
    (void)win;
    (void)flags;
    return 0;
}

void SDL_RestoreWindow(SDL_Window *win)
{
    (void)win;
}

void SDL_MaximizeWindow(SDL_Window *win)
{
    (void)win;
}

uint32_t SDL_GetWindowFlags(SDL_Window *win)
{
    (void)win;
    return focused ? SDL_WINDOW_INPUT_FOCUS : 0;
}

void SDL_GetWindowPosition(SDL_Window *win, int *x, int *y)
{
    (void)win;
    *x = 0;
    *y = 0;
}

uint32_t SDL_GetGlobalMouseState(int *x, int *y)
{
    *x = last_mx;
    *y = last_my;
    return 0;
}

int SDL_CaptureMouse(int enabled)
{
    (void)enabled;
    return 0;
}

int SDL_PollEvent(SDL_Event *e)
{
    pump();
    if (qhead == qtail)
        return 0;
    if (e)
        *e = queue[qhead];
    qhead = (qhead + 1) % QCAP;
    return 1;
}

int SDL_WaitEventTimeout(SDL_Event *e, int timeout_ms)
{
    uint32_t start = now_ms();
    (void)e;
    for (;;) {
        pump();
        if (qhead != qtail)
            return 1;
        if ((int)(now_ms() - start) >= timeout_ms)
            return 0;
        {
            struct timespec ts = {0, 2000000};
            nanosleep(&ts, NULL);
        }
    }
}

void SDL_FlushEvent(uint32_t type)
{
    int i = qhead, j = qhead;
    SDL_Event tmp[QCAP];
    int n = 0;
    while (i != qtail) {
        if (queue[i].type != type)
            tmp[n++] = queue[i];
        i = (i + 1) % QCAP;
    }
    qhead = 0;
    qtail = 0;
    (void)j;
    for (i = 0; i < n; i++)
        queue[qtail++] = tmp[i];
}

const char *SDL_GetKeyName(int sym)
{
    static char one[2];
    unsigned i;
    if (sym & SPECIAL) {
        int code = sym & ~SPECIAL;
        for (i = 0; i < sizeof(specials) / sizeof(specials[0]); i++)
            if (specials[i].code == code)
                return specials[i].name;
        return "";
    }
    one[0] = (char)sym;
    one[1] = 0;
    return one;
}

char *SDL_GetClipboardText(void)
{
    return strdup(clip ? clip : "");
}

int SDL_SetClipboardText(const char *text)
{
    free(clip);
    clip = strdup(text ? text : "");
    return 0;
}

void SDL_free(void *p)
{
    free(p);
}

uint64_t SDL_GetPerformanceCounter(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t SDL_GetPerformanceFrequency(void)
{
    return 1000000000ull;
}

void SDL_Delay(uint32_t ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

SDL_Cursor *SDL_CreateSystemCursor(int id)
{
    static SDL_Cursor c[16];
    return &c[id & 15];
}

void SDL_SetCursor(SDL_Cursor *cursor)
{
    (void)cursor;
}

const char *SDL_GetPlatform(void)
{
    return "ZenOS";
}

int SDL_ShowMessageBox(const SDL_MessageBoxData *data, int *buttonid)
{
    (void)data;
    *buttonid = 0;
    return 0;
}
