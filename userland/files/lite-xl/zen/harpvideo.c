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

#ifdef HARP_GLES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#endif

typedef struct
{
    harp_window_t *hw;
    Uint32 *pix;
    int w, h;
#ifdef HARP_GLES
    EGLSurface surf;
    int sw, sh, fb;
#endif
} hv_window;

static SDL_Window *current;
static int ctrl, alt;

static int hv_relative(SDL_bool enabled)
{
    hv_window *z = current ? current->driverdata : NULL;
    if (!z) {
        return enabled ? SDL_SetError("No Harp window") : 0;
    }
    harp_set_mouse_capture(z->hw, enabled);
    return 0;
}

static int hv_video_init(_THIS)
{
    SDL_DisplayMode mode;
    SDL_GetMouse()->SetRelativeMouseMode = hv_relative;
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

#ifdef HARP_GLES
static EGLDisplay dpy;
static EGLConfig config;

static int hv_gl_load(_THIS, const char *path)
{
    EGLint n = 0;
    EGLint attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                      EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE };
    dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(dpy, attr, &config, 1, &n) || !n) {
        return SDL_SetError("EGL initialisation failed");
    }
    return 0;
}

static void *hv_gl_proc(_THIS, const char *name)
{
    return (void *)eglGetProcAddress(name);
}

static void hv_gl_unload(_THIS)
{
    eglTerminate(dpy);
}

static EGLSurface hv_surface(int w, int h)
{
    EGLint attr[] = { EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE };
    return eglCreatePbufferSurface(dpy, config, attr);
}

static int hv_gl_current(_THIS, SDL_Window *window, SDL_GLContext context)
{
    hv_window *z = window ? window->driverdata : NULL;
    EGLSurface s;
    if (z && context && z->surf == EGL_NO_SURFACE) {
        z->sw = z->w;
        z->sh = z->h;
        z->surf = hv_surface(z->sw, z->sh);
    }
    s = z && context ? z->surf : EGL_NO_SURFACE;
    return eglMakeCurrent(dpy, s, s, (EGLContext)context) ? 0 : SDL_SetError("eglMakeCurrent failed");
}

static SDL_GLContext hv_gl_create(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    EGLint attr[] = { EGL_CONTEXT_MAJOR_VERSION, _this->gl_config.major_version,
                      EGL_CONTEXT_MINOR_VERSION, _this->gl_config.minor_version, EGL_NONE };
    EGLContext c = eglCreateContext(dpy, config, EGL_NO_CONTEXT, attr);
    if (c == EGL_NO_CONTEXT) {
        SDL_SetError("eglCreateContext failed");
        return NULL;
    }
    z->sw = z->w;
    z->sh = z->h;
    z->surf = hv_surface(z->sw, z->sh);
    if (z->surf == EGL_NO_SURFACE || !eglMakeCurrent(dpy, z->surf, z->surf, c)) {
        eglDestroyContext(dpy, c);
        SDL_SetError("Cannot create the EGL surface");
        return NULL;
    }
    return (SDL_GLContext)c;
}

static int hv_gl_swap(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    Uint32 *p;
    int x, y;
    if (!z->hw) {
        return 0;
    }
    if (z->sw == z->w && z->sh == z->h) {
        p = SDL_realloc(z->pix, (size_t)z->w * z->h * 4);
        if (!p) {
            return SDL_OutOfMemory();
        }
        z->pix = p;
        glReadPixels(0, 0, z->w, z->h, GL_RGBA, GL_UNSIGNED_BYTE, p);
        for (y = 0; y < z->h; y++) {
            const Uint32 *src = p + (size_t)(z->h - 1 - y) * z->w;
            Uint32 *dst = z->hw->buf + (size_t)y * z->w;
            for (x = 0; x < z->w; x++) {
                Uint32 c = src[x];
                dst[x] = 0xFF000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
            }
        }
        harp_flush(z->hw);
    } else {
        EGLContext c = eglGetCurrentContext();
        EGLSurface s = hv_surface(z->w, z->h);
        if (s == EGL_NO_SURFACE || !eglMakeCurrent(dpy, s, s, c)) {
            return SDL_SetError("Cannot resize the EGL surface");
        }
        eglDestroySurface(dpy, z->surf);
        z->surf = s;
        z->sw = z->w;
        z->sh = z->h;
    }
    return 0;
}

static int hv_gl_interval(_THIS, int interval)
{
    return 0;
}

static void hv_gl_delete(_THIS, SDL_GLContext context)
{
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, (EGLContext)context);
}
#endif

static int hv_create(_THIS, SDL_Window *window)
{
    hv_window *z = SDL_calloc(1, sizeof(*z));
    if (!z) {
        return SDL_OutOfMemory();
    }
    z->w = window->w;
    z->h = window->h;
    window->driverdata = z;
    return 0;
}

static void hv_show(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    if (!z) {
        return;
    }
    if (!z->hw) {
        z->hw = harp_open(window->title ? window->title : "SDL", 40, 30, z->w, z->h);
        if (!z->hw) {
            SDL_SetError("Cannot open a Harp window");
            return;
        }
        harp_set_resizable(z->hw, 320, 240);
    }
    current = window;
    SDL_SetKeyboardFocus(window);
    SDL_SetMouseFocus(window);
    SDL_SendWindowEvent(window, SDL_WINDOWEVENT_EXPOSED, 0, 0);
}

static void hv_hide(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    if (z && z->hw) {
        harp_close(z->hw);
        z->hw = NULL;
    }
    if (SDL_GetKeyboardFocus() == window) {
        SDL_SetKeyboardFocus(NULL);
    }
    if (current == window) {
        current = NULL;
    }
}

static void hv_title(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    if (z && z->hw && window->title) {
        harp_retitle(z->hw, window->title);
    }
}

static void hv_destroy(_THIS, SDL_Window *window)
{
    hv_window *z = window->driverdata;
    if (z) {
#ifdef HARP_GLES
        if (z->surf) {
            eglDestroySurface(dpy, z->surf);
        }
#endif
        if (z->hw) {
            harp_close(z->hw);
        }
        SDL_free(z->pix);
        SDL_free(z);
    }
    window->driverdata = NULL;
    if (current == window) {
        current = NULL;
    }
}

static int hv_fb_create(_THIS, SDL_Window *window, Uint32 *format, void **pixels, int *pitch)
{
    hv_window *z = window->driverdata;
    z->w = window->w;
    z->h = window->h;
    if (z->hw) {
        if (harp_resize(z->hw, window->w, window->h) != 0) {
            return SDL_SetError("Cannot resize the Harp window");
        }
        z->w = z->hw->w;
        z->h = z->hw->h;
    }
#ifdef HARP_GLES
    z->fb = 1;
#endif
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
    if (!z->hw) {
        return;
    }
#ifdef HARP_GLES
    if (z->surf && !z->fb) {
        harp_flush_rect(z->hw, 0, 0, z->w, z->h);
        return;
    }
#endif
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
    SDL_Window *win, *next;
    for (win = _this->windows; win; win = next) {
    next = win->next;
    while (win->driverdata && harp_poll_event(((hv_window *)win->driverdata)->hw, &ev)) {
        switch (ev.type) {
        case HARP_EVENT_CLOSE_REQ:
            SDL_SendWindowEvent(win, SDL_WINDOWEVENT_CLOSE, 0, 0);
            break;
        case HARP_EVENT_RESIZE: {
            hv_window *z = win->driverdata;
            if (harp_resize(z->hw, ev.w, ev.h) == 0) {
                z->w = z->hw->w;
                z->h = z->hw->h;
                SDL_free(z->pix);
                z->pix = NULL;
                SDL_SendWindowEvent(win, SDL_WINDOWEVENT_RESIZED, z->w, z->h);
            }
            break;
        }
        case HARP_EVENT_FOCUS:
            current = win;
            SDL_SetKeyboardFocus(win);
            SDL_SetMouseFocus(win);
            if (SDL_GetRelativeMouseMode()) {
                hv_relative(SDL_TRUE);
            }
            SDL_SendWindowEvent(win, SDL_WINDOWEVENT_EXPOSED, 0, 0);
            break;
        case HARP_EVENT_BLUR:
            if (SDL_GetKeyboardFocus() == win) {
                ctrl = alt = 0;
                SDL_ResetKeyboard();
                SDL_SetKeyboardFocus(NULL);
            }
            break;
        case HARP_EVENT_EXPOSE:
            hv_present(win->driverdata);
            break;
        case HARP_EVENT_KEY:
            hv_key(&ev);
            break;
        case HARP_EVENT_MOUSE_MOVE:
            SDL_SendMouseMotion(win, 0, 0, ev.x, ev.y);
            break;
        case HARP_EVENT_MOUSE_RAW_MOVE:
            SDL_SendMouseMotion(win, 0, 1, ev.x, ev.y);
            break;
        case HARP_EVENT_MOUSE_BUTTON: {
            Uint8 b = ev.code == BTN_LEFT ? SDL_BUTTON_LEFT : ev.code == BTN_MIDDLE ? SDL_BUTTON_MIDDLE
                    : ev.code == BTN_RIGHT ? SDL_BUTTON_RIGHT : 0;
            if (b) {
                if (!SDL_GetRelativeMouseMode()) {
                    SDL_SendMouseMotion(win, 0, 0, ev.x, ev.y);
                }
                SDL_SendMouseButton(win, 0, ev.value ? SDL_PRESSED : SDL_RELEASED, b);
            }
            break;
        }
        case HARP_EVENT_MOUSE_WHEEL:
            SDL_SendMouseWheel(win, 0, 0, (float)ev.value, SDL_MOUSEWHEEL_NORMAL);
            break;
        }
    }
    }
}

static void hv_delete(_THIS)
{
    SDL_free(_this);
}

static int hv_clip_set(_THIS, const char *text)
{
    (void)_this;
    harp_copy(text);
    return 0;
}

static char *hv_clip_get(_THIS)
{
    (void)_this;
    char *text = SDL_calloc(1, 65536);
    if (text)
        harp_paste(text, 65536);
    return text;
}

static SDL_bool hv_clip_has(_THIS)
{
    char probe[2];
    (void)_this;
    return harp_paste(probe, sizeof(probe)) ? SDL_TRUE : SDL_FALSE;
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
    d->ShowWindow = hv_show;
    d->HideWindow = hv_hide;
    d->CreateWindowFramebuffer = hv_fb_create;
    d->UpdateWindowFramebuffer = hv_fb_update;
    d->DestroyWindowFramebuffer = hv_fb_destroy;
#ifdef HARP_GLES
    d->GL_LoadLibrary = hv_gl_load;
    d->GL_GetProcAddress = hv_gl_proc;
    d->GL_UnloadLibrary = hv_gl_unload;
    d->GL_CreateContext = hv_gl_create;
    d->GL_MakeCurrent = hv_gl_current;
    d->GL_SwapWindow = hv_gl_swap;
    d->GL_SetSwapInterval = hv_gl_interval;
    d->GL_DeleteContext = hv_gl_delete;
#endif
    d->PumpEvents = hv_pump;
    d->SetClipboardText = hv_clip_set;
    d->GetClipboardText = hv_clip_get;
    d->HasClipboardText = hv_clip_has;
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
