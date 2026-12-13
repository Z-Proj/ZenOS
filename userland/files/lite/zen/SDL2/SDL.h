#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define SDL_INIT_VIDEO 1
#define SDL_INIT_EVENTS 2
#define SDL_ENABLE 1
#define SDL_WINDOWPOS_UNDEFINED 0
#define SDL_WINDOW_RESIZABLE 1
#define SDL_WINDOW_ALLOW_HIGHDPI 2
#define SDL_WINDOW_HIDDEN 4
#define SDL_WINDOW_INPUT_FOCUS 8
#define SDL_WINDOW_FULLSCREEN_DESKTOP 16
#define SDL_VERSION_ATLEAST(a, b, c) 0

#define SDL_QUIT 0x100
#define SDL_WINDOWEVENT 0x200
#define SDL_KEYDOWN 0x300
#define SDL_KEYUP 0x301
#define SDL_TEXTINPUT 0x303
#define SDL_MOUSEMOTION 0x400
#define SDL_MOUSEBUTTONDOWN 0x401
#define SDL_MOUSEBUTTONUP 0x402
#define SDL_MOUSEWHEEL 0x403
#define SDL_DROPFILE 0x1000

#define SDL_WINDOWEVENT_EXPOSED 3
#define SDL_WINDOWEVENT_RESIZED 5
#define SDL_WINDOWEVENT_FOCUS_GAINED 12

#define SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT 1
#define SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT 2
#define SDL_MESSAGEBOX_INFORMATION 0x20

enum {
    SDL_SYSTEM_CURSOR_ARROW,
    SDL_SYSTEM_CURSOR_IBEAM,
    SDL_SYSTEM_CURSOR_WAIT,
    SDL_SYSTEM_CURSOR_CROSSHAIR,
    SDL_SYSTEM_CURSOR_WAITARROW,
    SDL_SYSTEM_CURSOR_SIZENWSE,
    SDL_SYSTEM_CURSOR_SIZENESW,
    SDL_SYSTEM_CURSOR_SIZEWE,
    SDL_SYSTEM_CURSOR_SIZENS,
    SDL_SYSTEM_CURSOR_SIZEALL,
    SDL_SYSTEM_CURSOR_NO,
    SDL_SYSTEM_CURSOR_HAND
};

typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { int w, h; } SDL_DisplayMode;
typedef struct { int w, h; void *pixels; } SDL_Surface;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Cursor SDL_Cursor;

typedef struct { uint32_t flags; int buttonid; const char *text; } SDL_MessageBoxButtonData;
typedef struct {
    uint32_t flags;
    SDL_Window *window;
    const char *title;
    const char *message;
    int numbuttons;
    const SDL_MessageBoxButtonData *buttons;
    const void *colorScheme;
} SDL_MessageBoxData;

typedef struct { uint32_t type; uint8_t event; int32_t data1, data2; } SDL_WindowEvent;
typedef struct { uint32_t type; char *file; } SDL_DropEvent;
typedef struct { int32_t sym; } SDL_Keysym;
typedef struct { uint32_t type; SDL_Keysym keysym; } SDL_KeyboardEvent;
typedef struct { uint32_t type; char text[32]; } SDL_TextInputEvent;
typedef struct { uint32_t type; uint8_t button; uint8_t clicks; int32_t x, y; } SDL_MouseButtonEvent;
typedef struct { uint32_t type; int32_t x, y, xrel, yrel; } SDL_MouseMotionEvent;
typedef struct { uint32_t type; int32_t x, y; } SDL_MouseWheelEvent;

typedef union {
    uint32_t type;
    SDL_WindowEvent window;
    SDL_DropEvent drop;
    SDL_KeyboardEvent key;
    SDL_TextInputEvent text;
    SDL_MouseButtonEvent button;
    SDL_MouseMotionEvent motion;
    SDL_MouseWheelEvent wheel;
} SDL_Event;

int SDL_Init(uint32_t flags);
void SDL_Quit(void);
void SDL_EnableScreenSaver(void);
uint8_t SDL_EventState(uint32_t type, int state);
int SDL_GetCurrentDisplayMode(int index, SDL_DisplayMode *mode);
int SDL_GetDisplayDPI(int index, float *ddpi, float *hdpi, float *vdpi);
SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, uint32_t flags);
void SDL_DestroyWindow(SDL_Window *win);
SDL_Surface *SDL_GetWindowSurface(SDL_Window *win);
int SDL_UpdateWindowSurfaceRects(SDL_Window *win, const SDL_Rect *rects, int count);
void SDL_ShowWindow(SDL_Window *win);
void SDL_SetWindowTitle(SDL_Window *win, const char *title);
void SDL_SetWindowIcon(SDL_Window *win, SDL_Surface *icon);
SDL_Surface *SDL_CreateRGBSurfaceFrom(void *pixels, int w, int h, int depth, int pitch,
                                      uint32_t rm, uint32_t gm, uint32_t bm, uint32_t am);
void SDL_FreeSurface(SDL_Surface *surf);
int SDL_SetWindowFullscreen(SDL_Window *win, uint32_t flags);
void SDL_RestoreWindow(SDL_Window *win);
void SDL_MaximizeWindow(SDL_Window *win);
uint32_t SDL_GetWindowFlags(SDL_Window *win);
void SDL_GetWindowPosition(SDL_Window *win, int *x, int *y);
uint32_t SDL_GetGlobalMouseState(int *x, int *y);
int SDL_CaptureMouse(int enabled);
int SDL_PollEvent(SDL_Event *e);
int SDL_WaitEventTimeout(SDL_Event *e, int timeout_ms);
void SDL_FlushEvent(uint32_t type);
const char *SDL_GetKeyName(int sym);
char *SDL_GetClipboardText(void);
int SDL_SetClipboardText(const char *text);
void SDL_free(void *p);
uint64_t SDL_GetPerformanceCounter(void);
uint64_t SDL_GetPerformanceFrequency(void);
void SDL_Delay(uint32_t ms);
SDL_Cursor *SDL_CreateSystemCursor(int id);
void SDL_SetCursor(SDL_Cursor *cursor);
const char *SDL_GetPlatform(void);
int SDL_ShowMessageBox(const SDL_MessageBoxData *data, int *buttonid);
