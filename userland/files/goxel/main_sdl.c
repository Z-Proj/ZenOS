#include <SDL.h>
#include "goxel.h"

bool zen_dialog(SDL_Window *window, char *buf, size_t size, bool save, const char *title,
                const char *path);

static SDL_Window *window;

static void set_window_title(void *user, const char *title)
{
    SDL_SetWindowTitle(window, title);
}

static const char *get_clipboard_text(void *user)
{
    static char *text;
    SDL_free(text);
    text = SDL_GetClipboardText();
    return text;
}

static void set_clipboard_text(void *user, const char *text)
{
    SDL_SetClipboardText(text);
}

static bool open_dialog(void *user, char *buf, size_t size, int flags, const char *title,
                        const char *default_path_and_file, int nb_filters,
                        const char *const *filters, const char *filters_desc)
{
    return zen_dialog(window, buf, size, flags & 1, title, default_path_and_file);
}

static int translate(SDL_Keycode key)
{
    static const struct { SDL_Keycode from; int to; } map[] = {
        {SDLK_ESCAPE, KEY_ESCAPE}, {SDLK_RETURN, KEY_ENTER}, {SDLK_TAB, KEY_TAB},
        {SDLK_BACKSPACE, KEY_BACKSPACE}, {SDLK_DELETE, KEY_DELETE}, {SDLK_RIGHT, KEY_RIGHT},
        {SDLK_LEFT, KEY_LEFT}, {SDLK_DOWN, KEY_DOWN}, {SDLK_UP, KEY_UP},
        {SDLK_PAGEUP, KEY_PAGE_UP}, {SDLK_PAGEDOWN, KEY_PAGE_DOWN}, {SDLK_HOME, KEY_HOME},
        {SDLK_END, KEY_END}, {SDLK_LSHIFT, KEY_LEFT_SHIFT}, {SDLK_LCTRL, KEY_LEFT_CONTROL},
        {SDLK_LALT, KEY_LEFT_ALT}, {SDLK_RSHIFT, KEY_RIGHT_SHIFT}, {SDLK_RCTRL, KEY_RIGHT_CONTROL},
    };
    int i;
    if (key >= 'a' && key <= 'z') return key - 'a' + 'A';
    if (key >= 32 && key < 127) return key;
    for (i = 0; i < (int)ARRAY_SIZE(map); i++) {
        if (map[i].from == key) return map[i].to;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static inputs_t inputs;
    static bool keys[ARRAY_SIZE(((inputs_t *)0)->keys)];
    bool running = true;
    SDL_Event event;
    int w, h, x, y, key, i;
    Uint32 buttons;
    float wheel;
    const char *p;
    unsigned int c;

    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    window = SDL_CreateWindow("Goxel", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                              1100, 700, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!window || !SDL_GL_CreateContext(window)) {
        fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }

    sys_callbacks.set_window_title = set_window_title;
    sys_callbacks.get_clipboard_text = get_clipboard_text;
    sys_callbacks.set_clipboard_text = set_clipboard_text;
    sys_callbacks.open_dialog = open_dialog;

    goxel_init();
    if (argc > 1) goxel_import_file(argv[1], NULL);
    SDL_StartTextInput();

    while (running && !goxel.quit) {
        wheel = 0;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_QUIT:
                gui_query_quit();
                break;
            case SDL_MOUSEWHEEL:
                wheel += event.wheel.y;
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP:
                key = translate(event.key.keysym.sym);
                if (key) keys[key] = event.type == SDL_KEYDOWN;
                break;
            case SDL_TEXTINPUT:
                p = event.text.text;
                while (*p) {
                    c = (unsigned char)*p++;
                    i = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
                    if (i) c &= 0x3f >> i;
                    while (i-- && *p) c = (c << 6) | (*p++ & 0x3f);
                    inputs_insert_char(&inputs, c);
                }
                break;
            }
        }
        SDL_GetWindowSize(window, &w, &h);
        buttons = SDL_GetMouseState(&x, &y);
        inputs.window_size[0] = w;
        inputs.window_size[1] = h;
        inputs.scale = 1;
        inputs.mouse_wheel = wheel;
        memcpy(inputs.keys, keys, sizeof(keys));
        vec2_set(inputs.touches[0].pos, x, y);
        inputs.touches[0].down[0] = buttons & SDL_BUTTON_LMASK;
        inputs.touches[0].down[1] = buttons & SDL_BUTTON_MMASK;
        inputs.touches[0].down[2] = buttons & SDL_BUTTON_RMASK;

        GL(glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT));
        goxel_iter(&inputs);
        goxel_render(&inputs);
        memset(&inputs, 0, sizeof(inputs));
        SDL_GL_SwapWindow(window);
        SDL_Delay(8);
    }
    goxel_release();
    SDL_Quit();
    return 0;
}
