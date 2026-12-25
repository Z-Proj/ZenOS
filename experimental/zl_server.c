#define _GNU_SOURCE
#include <SDL.h>
#include <linux/input.h>
#include <stdarg.h>
#include "userlib.h"

int __real_open(const char *path, int flags, ...);
const char *zl_path(const char *path, char *out, size_t cap);

extern pid_t zl_children[64];

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static uint32_t *pixels;
static int width = 1280, height = 720, last_x, last_y;
static int kbd[2] = {-1, -1}, mouse[2] = {-1, -1};

static void make_pipe(int *p)
{
    if (p[0] < 0 && pipe2(p, O_NONBLOCK | O_CLOEXEC) < 0)
        exit(1);
}

int __wrap_open(const char *path, int flags, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, flags);
    int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    if (!strcmp(path, "/dev/input/event0")) {
        make_pipe(kbd);
        return kbd[0];
    }
    if (!strcmp(path, "/dev/input/event1")) {
        make_pipe(mouse);
        return mouse[0];
    }
    if (!strcmp(path, "/dev/dsp"))
        path = "/dev/null";
    return __real_open(zl_path(path, buf, sizeof(buf)), flags, mode);
}

char *__wrap_getcwd(char *buf, size_t size)
{
    snprintf(buf, size, "/");
    return buf;
}

static void emit(int fd, int type, int code, int value)
{
    struct input_event ev = {0};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (fd >= 0 && write(fd, &ev, sizeof(ev)) < 0)
        return;
}

static int keycode(SDL_Scancode s)
{
    static const int letters[26] = {KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I,
        KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V,
        KEY_W, KEY_X, KEY_Y, KEY_Z};
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z)
        return letters[s - SDL_SCANCODE_A];
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0)
        return KEY_1 + (s - SDL_SCANCODE_1);
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10)
        return s == SDL_SCANCODE_F10 ? KEY_F10 : KEY_F1 + (s - SDL_SCANCODE_F1);
    switch (s) {
    case SDL_SCANCODE_RETURN: return KEY_ENTER;
    case SDL_SCANCODE_ESCAPE: return KEY_ESC;
    case SDL_SCANCODE_BACKSPACE: return KEY_BACKSPACE;
    case SDL_SCANCODE_TAB: return KEY_TAB;
    case SDL_SCANCODE_SPACE: return KEY_SPACE;
    case SDL_SCANCODE_MINUS: return KEY_MINUS;
    case SDL_SCANCODE_EQUALS: return KEY_EQUAL;
    case SDL_SCANCODE_LEFTBRACKET: return KEY_LEFTBRACE;
    case SDL_SCANCODE_RIGHTBRACKET: return KEY_RIGHTBRACE;
    case SDL_SCANCODE_BACKSLASH: return KEY_BACKSLASH;
    case SDL_SCANCODE_SEMICOLON: return KEY_SEMICOLON;
    case SDL_SCANCODE_APOSTROPHE: return KEY_APOSTROPHE;
    case SDL_SCANCODE_GRAVE: return KEY_GRAVE;
    case SDL_SCANCODE_COMMA: return KEY_COMMA;
    case SDL_SCANCODE_PERIOD: return KEY_DOT;
    case SDL_SCANCODE_SLASH: return KEY_SLASH;
    case SDL_SCANCODE_CAPSLOCK: return KEY_CAPSLOCK;
    case SDL_SCANCODE_LSHIFT: return KEY_LEFTSHIFT;
    case SDL_SCANCODE_RSHIFT: return KEY_RIGHTSHIFT;
    case SDL_SCANCODE_LCTRL: return KEY_LEFTCTRL;
    case SDL_SCANCODE_RCTRL: return KEY_RIGHTCTRL;
    case SDL_SCANCODE_LALT: return KEY_LEFTALT;
    case SDL_SCANCODE_RALT: return KEY_RIGHTALT;
    case SDL_SCANCODE_LGUI:
    case SDL_SCANCODE_F12: return KEY_LEFTMETA;
    case SDL_SCANCODE_UP: return KEY_UP;
    case SDL_SCANCODE_DOWN: return KEY_DOWN;
    case SDL_SCANCODE_LEFT: return KEY_LEFT;
    case SDL_SCANCODE_RIGHT: return KEY_RIGHT;
    case SDL_SCANCODE_HOME: return KEY_HOME;
    case SDL_SCANCODE_END: return KEY_END;
    case SDL_SCANCODE_PAGEUP: return KEY_PAGEUP;
    case SDL_SCANCODE_PAGEDOWN: return KEY_PAGEDOWN;
    case SDL_SCANCODE_DELETE: return KEY_DELETE;
    default: return 0;
    }
}

static void present(void)
{
    static Uint32 last;
    static int shot;
    if (!renderer || SDL_GetTicks() - last < 16)
        return;
    last = SDL_GetTicks();
    SDL_UpdateTexture(texture, NULL, pixels, width * 4);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
    const char *path = getenv("HARP_SCREENSHOT");
    if (path && !shot && last > 4000) {
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(pixels, width, height, 32, width * 4,
                                                            SDL_PIXELFORMAT_RGB888);
        SDL_SaveBMP(s, path);
        SDL_FreeSurface(s);
        shot = 1;
    }
}

static void pump(void)
{
    static int button_pending;
    SDL_Event e;
    if (button_pending) {
        int unread = 0;
        button_pending = !ioctl(mouse[0], FIONREAD, &unread) && unread;
    }
    while (renderer && !button_pending && SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT)
            exit(0);
        if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && e.key.keysym.scancode == SDL_SCANCODE_F11) {
            if (e.type == SDL_KEYDOWN && !e.key.repeat)
                SDL_SetWindowFullscreen(window, SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN
                                                    ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            continue;
        }
        if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && keycode(e.key.keysym.scancode))
            emit(kbd[1], EV_KEY, keycode(e.key.keysym.scancode),
                 e.type == SDL_KEYUP ? 0 : e.key.repeat ? 2 : 1);
        if (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
            int x = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x;
            int y = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
            if (x != last_x)
                emit(mouse[1], EV_REL, REL_X, x - last_x);
            if (y != last_y)
                emit(mouse[1], EV_REL, REL_Y, y - last_y);
            last_x = x;
            last_y = y;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
            emit(mouse[1], EV_KEY,
                 e.button.button == SDL_BUTTON_LEFT ? BTN_LEFT :
                 e.button.button == SDL_BUTTON_RIGHT ? BTN_RIGHT : BTN_MIDDLE,
                 e.type == SDL_MOUSEBUTTONDOWN);
            button_pending = 1;
        }
        if (e.type == SDL_MOUSEWHEEL)
            emit(mouse[1], EV_REL, REL_WHEEL, e.wheel.y);
    }
    present();
}

static void cleanup(void)
{
    for (int i = 0; i < 64; i++)
        if (zl_children[i] > 0)
            kill(zl_children[i], SIGTERM);
    socket_delete("wm:events");
    SDL_Quit();
}

int zen_fbclaim(void)
{
    const char *g = getenv("HARP_GEOMETRY");
    SDL_DisplayMode mode;
    if (SDL_Init(SDL_INIT_VIDEO) < 0)
        return -1;
    if (g) {
        sscanf(g, "%dx%d", &width, &height);
    } else if (!SDL_GetDesktopDisplayMode(0, &mode)) {
        width = mode.w;
        height = mode.h;
    }
    window = SDL_CreateWindow("Harp", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
                              g ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888,
                                           SDL_TEXTUREACCESS_STREAMING, width, height) : NULL;
    if (renderer)
        SDL_RenderSetLogicalSize(renderer, width, height);
    pixels = calloc((size_t)width * height, 4);
    if (!texture || !pixels)
        return -1;
    SDL_ShowCursor(SDL_DISABLE);
    last_x = width / 2;
    last_y = height / 2;
    atexit(cleanup);
    return 0;
}

int zen_fbinfo(fb_info_t *fb)
{
    if (!pixels)
        return -1;
    *fb = (fb_info_t){(uint64_t)(uintptr_t)pixels, width, height, 32, width * 4};
    return 0;
}

int zen_ioctl(int fd, unsigned long req, void *argp)
{
    pump();
    return req == ZEN_FIONREAD ? ioctl(fd, FIONREAD, argp) : 0;
}

void zen_sleep_ms(uint32_t ms)
{
    pump();
    SDL_Delay(ms);
}

int zen_list_tasks(task_info_t *infos, uint32_t max)
{
    const char *env = getenv("HARP_RUNTIME");
    char dir[128];
    snprintf(dir, sizeof(dir), "/tmp/harp-%u", (unsigned)getuid());
    DIR *d = opendir(env ? env : dir);
    if (!d)
        return 0;
    struct dirent *de;
    uint32_t n = 0;
    unsigned pid;
    while (n < max && (de = readdir(d)))
        if (sscanf(de->d_name, "wm:ev_%u", &pid) == 1 && !kill(pid, 0))
            infos[n++] = (task_info_t){.pid = pid};
    closedir(d);
    return n;
}

int zen_set_focus(int pid) { (void)pid; return 0; }
int zen_powerinfo(zen_powerinfo_t *pi) { (void)pi; return -1; }
long zen_power(int reboot_) { (void)reboot_; exit(0); }
void zen_shutdown(void) { exit(0); }
void zen_reboot(void) { exit(0); }
