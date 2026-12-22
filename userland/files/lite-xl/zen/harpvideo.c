#include "../../SDL_internal.h"
#include "SDL_video.h"
#include "../SDL_sysvideo.h"
#include "../../events/SDL_events_c.h"
#include "../../events/SDL_keyboard_c.h"
#include "../../events/SDL_mouse_c.h"
#include "../../events/SDL_windowevents_c.h"
#include "../../events/scancodes_linux.h"
#include "SDL_nullvideo.h"
#include "harp_api.h"

typedef struct
{
    harp_window_t *hw;
    Uint32 *pix;
    int w, h;
} hv_window;

static SDL_Window *current;
static int ctrl, alt;

static int hv_video_init(_THIS)
{
    SDL_DisplayMode mode;
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_ARGB8888;
    mode.w = 1200;
    mode.h = 760;
    mode.refresh_rate = 60;
    if (!harp_online()) {
        return SDL_SetError("Harp is unreachable");
    }
    SDL_setenv("HOME", "/", 0);
    return SDL_AddBasicVideoDisplay(&mode) < 0 ? -1 : 0;
}

static void hv_video_quit(_THIS)
{
}

static int hv_create(_THIS, SDL_Window *window)
{
    hv_window *z = SDL_calloc(1, sizeof(*z));
    if (!z) {
        return SDL_OutOfMemory();
    }
    z->w = window->w;
    z->h = window->h;
    z->hw = harp_open(window->title ? window->title : "SDL", 40, 30, z->w, z->h);
    if (!z->hw) {
        SDL_free(z);
        return SDL_SetError("Cannot open a Harp window");
    }
    harp_set_resizable(z->hw, 320, 240);
    window->driverdata = z;
    current = window;
    SDL_SetKeyboardFocus(window);
    SDL_SetMouseFocus(window);
    return 0;
}

static void hv_title(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    if (z && window->title) {
        harp_retitle(z->hw, window->title);
    }
}

static void hv_destroy(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    if (z) {
        harp_close(z->hw);
        SDL_free(z->pix);
        SDL_free(z);
    }
    window->driverdata = NULL;
    current = NULL;
}

static int hv_fb_create(_THIS, SDL_Window *window, Uint32 *format, void **pixels, int *pitch)
{
    hv_window *z = window->driverdata;
    if (harp_resize(z->hw, window->w, window->h) != 0) {
        return SDL_SetError("Cannot resize the Harp window");
    }
    z->w = z->hw->w;
    z->h = z->hw->h;
    SDL_free(z->pix);
    z->pix = SDL_calloc((size_t)z->w * z->h, 4);
    if (!z->pix) {
        return SDL_OutOfMemory();
    }
    *format = SDL_PIXELFORMAT_ARGB8888;
    *pixels = z->pix;
    *pitch = z->w * 4;
    return 0;
}

static void hv_present(hv_window *z)
{
    int i;
    if (!z->pix) {
        return;
    }
    for (i = 0; i < z->w * z->h; i++) {
        z->hw->buf[i] = z->pix[i] | 0xFF000000u;
    }
    harp_flush(z->hw);
}

static int hv_fb_update(_THIS, SDL_Window *window, const SDL_Rect *rects, int numrects)
{
    hv_present(window->driverdata);
    return 0;
}

static void hv_fb_destroy(_THIS, SDL_Window *window)
{
}

static void hv_key(const harp_event_t *ev)
{
    int down = ev->value != 0;
    SDL_Scancode sc = ev->code < SDL_arraysize(linux_scancode_table) ? linux_scancode_table[ev->code] : SDL_SCANCODE_UNKNOWN;
    if (ev->code == KEY_LEFTCTRL || ev->code == KEY_RIGHTCTRL) {
        ctrl = down;
    } else if (ev->code == KEY_LEFTALT || ev->code == KEY_RIGHTALT) {
        alt = down;
    }
    SDL_SendKeyboardKey(down ? SDL_PRESSED : SDL_RELEASED, sc);
    if (down && !ctrl && !alt && ev->key >= 0x20 && ev->key < 0x7F) {
        char text[2] = { (char)ev->key, 0 };
        SDL_SendKeyboardText(text);
    }
}

static void hv_pump(_THIS)
{
    harp_event_t ev;
    while (current && current->driverdata && harp_poll_event(((hv_window *)current->driverdata)->hw, &ev)) {
        switch (ev.type) {
        case HARP_EVENT_CLOSE_REQ:
            SDL_SendWindowEvent(current, SDL_WINDOWEVENT_CLOSE, 0, 0);
            break;
        case HARP_EVENT_RESIZE: {
            hv_window *z = current->driverdata;
            if (harp_resize(z->hw, ev.w, ev.h) == 0) {
                z->w = z->hw->w;
                z->h = z->hw->h;
                SDL_free(z->pix);
                z->pix = NULL;
                SDL_SendWindowEvent(current, SDL_WINDOWEVENT_RESIZED, z->w, z->h);
            }
            break;
        }
        case HARP_EVENT_FOCUS:
            SDL_SetKeyboardFocus(current);
            SDL_SendWindowEvent(current, SDL_WINDOWEVENT_EXPOSED, 0, 0);
            break;
        case HARP_EVENT_BLUR:
            ctrl = alt = 0;
            SDL_ResetKeyboard();
            SDL_SetKeyboardFocus(NULL);
            break;
        case HARP_EVENT_EXPOSE:
            hv_present(current->driverdata);
            break;
        case HARP_EVENT_KEY:
            hv_key(&ev);
            break;
        case HARP_EVENT_MOUSE_MOVE:
            SDL_SendMouseMotion(current, 0, 0, ev.x, ev.y);
            break;
        case HARP_EVENT_MOUSE_BUTTON: {
            Uint8 b = ev.code == BTN_LEFT ? SDL_BUTTON_LEFT : ev.code == BTN_MIDDLE ? SDL_BUTTON_MIDDLE
                    : ev.code == BTN_RIGHT ? SDL_BUTTON_RIGHT : 0;
            if (b) {
                SDL_SendMouseMotion(current, 0, 0, ev.x, ev.y);
                SDL_SendMouseButton(current, 0, ev.value ? SDL_PRESSED : SDL_RELEASED, b);
            }
            break;
        }
        case HARP_EVENT_MOUSE_WHEEL:
            SDL_SendMouseWheel(current, 0, 0, (float)ev.value, SDL_MOUSEWHEEL_NORMAL);
            break;
        }
    }
}

static void hv_delete(_THIS)
{
    SDL_free(_this);
}

static SDL_VideoDevice *hv_device(void)
{
    SDL_VideoDevice *d = SDL_calloc(1, sizeof(*d));
    if (!d) {
        SDL_OutOfMemory();
        return NULL;
    }
    d->VideoInit = hv_video_init;
    d->VideoQuit = hv_video_quit;
    d->CreateSDLWindow = hv_create;
    d->SetWindowTitle = hv_title;
    d->DestroyWindow = hv_destroy;
    d->CreateWindowFramebuffer = hv_fb_create;
    d->UpdateWindowFramebuffer = hv_fb_update;
    d->DestroyWindowFramebuffer = hv_fb_destroy;
    d->PumpEvents = hv_pump;
    d->free = hv_delete;
    return d;
}

VideoBootStrap DUMMY_bootstrap = { "harp", "ZenOS Harp", hv_device, NULL };

#ifdef SDL_INPUT_LINUXEV
static SDL_VideoDevice *hv_none(void)
{
    return NULL;
}

VideoBootStrap DUMMY_evdev_bootstrap = { "harp-evdev", "unused", hv_none, NULL };
#endif
