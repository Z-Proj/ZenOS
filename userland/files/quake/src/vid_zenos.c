#include "../../../include/harp_api.h"
#include "quakedef.h"
#include "d_local.h"

viddef_t vid;

unsigned short d_8to16table[256];
unsigned d_8to24table[256];

static harp_window_t *s_win;
static uint32_t s_pal[256];
static int s_scale = 2;
static int s_captured;
static int s_focused = 1;
static int s_mx, s_my;
static int s_inited;

extern kbutton_t in_strafe;
extern cvar_t sensitivity;
extern cvar_t m_pitch;
extern cvar_t m_yaw;
extern cvar_t m_forward;
extern cvar_t m_side;
extern cvar_t lookstrafe;

static cvar_t zen_invert = {"m_invert", "0", true};

static const unsigned char s_keymap[128] = {
    [KEY_ESC] = K_ESCAPE,
    [KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5',
    [KEY_6] = '6', [KEY_7] = '7', [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0',
    [KEY_MINUS] = '-', [KEY_EQUAL] = '=',
    [KEY_BACKSPACE] = K_BACKSPACE, [KEY_TAB] = K_TAB,
    [KEY_Q] = 'q', [KEY_W] = 'w', [KEY_E] = 'e', [KEY_R] = 'r', [KEY_T] = 't',
    [KEY_Y] = 'y', [KEY_U] = 'u', [KEY_I] = 'i', [KEY_O] = 'o', [KEY_P] = 'p',
    [KEY_LEFTBRACE] = '[', [KEY_RIGHTBRACE] = ']', [KEY_ENTER] = K_ENTER,
    [KEY_LEFTCTRL] = K_CTRL, [KEY_RIGHTCTRL] = K_CTRL,
    [KEY_A] = 'a', [KEY_S] = 's', [KEY_D] = 'd', [KEY_F] = 'f', [KEY_G] = 'g',
    [KEY_H] = 'h', [KEY_J] = 'j', [KEY_K] = 'k', [KEY_L] = 'l',
    [KEY_SEMICOLON] = ';', [KEY_APOSTROPHE] = '\'', [KEY_GRAVE] = '`',
    [KEY_LEFTSHIFT] = K_SHIFT, [KEY_RIGHTSHIFT] = K_SHIFT, [KEY_BACKSLASH] = '\\',
    [KEY_Z] = 'z', [KEY_X] = 'x', [KEY_C] = 'c', [KEY_V] = 'v', [KEY_B] = 'b',
    [KEY_N] = 'n', [KEY_M] = 'm', [KEY_COMMA] = ',', [KEY_DOT] = '.', [KEY_SLASH] = '/',
    [KEY_LEFTALT] = K_ALT, [KEY_RIGHTALT] = K_ALT, [KEY_SPACE] = K_SPACE,
    [KEY_F1] = K_F1, [KEY_F2] = K_F2, [KEY_F3] = K_F3, [KEY_F4] = K_F4,
    [KEY_F5] = K_F5, [KEY_F6] = K_F6, [KEY_F7] = K_F7, [KEY_F8] = K_F8,
    [KEY_F9] = K_F9, [KEY_F10] = K_F10, [KEY_F11] = K_F11, [KEY_F12] = K_F12,
    [KEY_HOME] = K_HOME, [KEY_UP] = K_UPARROW, [KEY_PAGEUP] = K_PGUP,
    [KEY_LEFT] = K_LEFTARROW, [KEY_RIGHT] = K_RIGHTARROW, [KEY_END] = K_END,
    [KEY_DOWN] = K_DOWNARROW, [KEY_PAGEDOWN] = K_PGDN,
    [KEY_INSERT] = K_INS, [KEY_DELETE] = K_DEL
};

int ZEN_WMOnline(void)
{
    return harp_online();
}

static void set_capture(int want)
{
    if (!s_win || want == s_captured)
        return;
    harp_set_mouse_capture(s_win, want);
    s_captured = want;
    if (!want) {
        s_mx = 0;
        s_my = 0;
    }
}

static void handle_key(harp_event_t *ev)
{
    int down = ev->value != 0;
    int k = 0;
    if (ev->code < 128)
        k = s_keymap[ev->code];
    if (k)
        Key_Event(k, down);
}

static void handle_button(harp_event_t *ev)
{
    int down = ev->value != 0;
    int k;
    if (!s_captured)
        return;
    if (ev->code == BTN_LEFT)
        k = K_MOUSE1;
    else if (ev->code == BTN_RIGHT)
        k = K_MOUSE2;
    else if (ev->code == BTN_MIDDLE)
        k = K_MOUSE3;
    else
        return;
    Key_Event(k, down);
}

void ZEN_PumpEvents(void)
{
    harp_event_t ev;
    if (!s_win)
        return;
    while (harp_poll_event(s_win, &ev)) {
        switch (ev.type) {
        case HARP_EVENT_CLOSE_REQ:
            Sys_Quit();
            break;
        case HARP_EVENT_RESIZE:
            harp_resize(s_win, ev.w, ev.h);
            break;
        case HARP_EVENT_FOCUS:
            s_focused = 1;
            break;
        case HARP_EVENT_BLUR:
            s_focused = 0;
            set_capture(0);
            Key_ClearStates();
            IN_ClearStates();
            break;
        case HARP_EVENT_KEY:
            if (ev.code != 0)
                handle_key(&ev);
            break;
        case HARP_EVENT_MOUSE_BUTTON:
            handle_button(&ev);
            break;
        case HARP_EVENT_MOUSE_WHEEL:
            if (s_captured && ev.value != 0) {
                int k = ev.value > 0 ? K_AUX1 : K_AUX2;
                Key_Event(k, true);
                Key_Event(k, false);
            }
            break;
        case HARP_EVENT_MOUSE_RAW_MOVE:
            if (s_captured) {
                s_mx += ev.x;
                s_my += ev.y;
            }
            break;
        default:
            break;
        }
    }
}

void IN_Init(void)
{
    Cvar_RegisterVariable(&zen_invert);
}

void IN_Shutdown(void)
{
    set_capture(0);
}

void IN_Commands(void)
{
    set_capture(s_focused && key_dest == key_game);
}

void IN_ClearStates(void)
{
    s_mx = 0;
    s_my = 0;
}

void IN_Move(usercmd_t *cmd)
{
    float mx, my;
    if (!s_captured) {
        s_mx = 0;
        s_my = 0;
        return;
    }
    mx = s_mx * sensitivity.value;
    my = s_my * sensitivity.value;
    s_mx = 0;
    s_my = 0;
    if (zen_invert.value)
        my = -my;

    if ((in_strafe.state & 1) || lookstrafe.value)
        cmd->sidemove += m_side.value * mx;
    else
        cl.viewangles[YAW] -= m_yaw.value * mx;

    if (!(in_strafe.state & 1)) {
        V_StopPitchDrift();
        cl.viewangles[PITCH] += m_pitch.value * my;
        if (cl.viewangles[PITCH] > 80)
            cl.viewangles[PITCH] = 80;
        if (cl.viewangles[PITCH] < -70)
            cl.viewangles[PITCH] = -70;
    } else {
        cmd->forwardmove -= m_forward.value * my;
    }
}

void VID_SetPalette(unsigned char *palette)
{
    int i;
    for (i = 0; i < 256; i++) {
        uint32_t r = palette[i * 3];
        uint32_t g = palette[i * 3 + 1];
        uint32_t b = palette[i * 3 + 2];
        s_pal[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
        d_8to24table[i] = s_pal[i];
    }
}

void VID_ShiftPalette(unsigned char *palette)
{
    VID_SetPalette(palette);
}

void VID_Init(unsigned char *palette)
{
    int w = 320, h = 200, p;
    short *zb;
    void *cache;
    int cachesize;

    p = COM_CheckParm("-width");
    if (p && p < com_argc - 1)
        w = Q_atoi(com_argv[p + 1]);
    p = COM_CheckParm("-height");
    if (p && p < com_argc - 1)
        h = Q_atoi(com_argv[p + 1]);
    p = COM_CheckParm("-scale");
    if (p && p < com_argc - 1)
        s_scale = Q_atoi(com_argv[p + 1]);
    if (w < 320)
        w = 320;
    if (h < 200)
        h = 200;
    if (s_scale < 1)
        s_scale = 1;
    if (s_scale > 4)
        s_scale = 4;

    vid.maxwarpwidth = vid.width = vid.conwidth = w;
    vid.maxwarpheight = vid.height = vid.conheight = h;
    vid.aspect = ((float)h / (float)w) * (320.0f / 240.0f);
    vid.numpages = 1;
    vid.colormap = host_colormap;
    vid.fullbright = 256 - LittleLong(*((int *)vid.colormap + 2048));
    vid.rowbytes = vid.conrowbytes = w;
    vid.buffer = vid.conbuffer = (pixel_t *)malloc((size_t)w * (size_t)h);
    zb = (short *)malloc((size_t)w * (size_t)h * sizeof(short));
    cachesize = D_SurfaceCacheForRes(w, h);
    cache = malloc((size_t)cachesize);
    if (!vid.buffer || !zb || !cache)
        Sys_Error("VID_Init: out of memory");
    d_pzbuffer = zb;
    D_InitCaches(cache, cachesize);

    s_win = harp_open("Quake", 40, 30, w * s_scale, h * s_scale);
    if (!s_win)
        Sys_Error("VID_Init: harp_open failed");
    memset(s_win->buf_base, 0, (size_t)w * s_scale * h * s_scale * 4 * 2);
    harp_set_resizable(s_win, 320, 200);

    VID_SetPalette(palette);
    s_inited = 1;
}

void VID_Shutdown(void)
{
    if (!s_inited)
        return;
    set_capture(0);
    harp_close(s_win);
    s_win = NULL;
    s_inited = 0;
}

static int *s_xmap;
static int s_xmap_n;

static void scale_blit(uint32_t *dst, int dw, int dh, const byte *src, int rowbytes, int sw, int sh)
{
    int ow, oh;
    if ((long)dw * sh <= (long)dh * sw) {
        ow = dw;
        oh = (int)((long)dw * sh / sw);
    } else {
        oh = dh;
        ow = (int)((long)dh * sw / sh);
    }
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    int ox = (dw - ow) / 2, oy = (dh - oh) / 2;
    if (s_xmap_n < ow) {
        free(s_xmap);
        s_xmap = (int *)malloc((size_t)ow * sizeof(int));
        s_xmap_n = s_xmap ? ow : 0;
        if (!s_xmap) return;
    }
    for (int x = 0; x < ow; x++)
        s_xmap[x] = x * sw / ow;
    for (int y = 0; y < dh; y++) {
        uint32_t *row = dst + (size_t)y * dw;
        if (y < oy || y >= oy + oh) {
            for (int x = 0; x < dw; x++)
                row[x] = 0xFF000000u;
            continue;
        }
        const byte *srow = src + (size_t)((y - oy) * sh / oh) * rowbytes;
        for (int x = 0; x < ox; x++)
            row[x] = 0xFF000000u;
        for (int x = 0; x < ow; x++)
            row[ox + x] = s_pal[srow[s_xmap[x]]];
        for (int x = ox + ow; x < dw; x++)
            row[x] = 0xFF000000u;
    }
}

void VID_Update(vrect_t *rects)
{
    int x, y, sx, sy;
    int w = vid.width, h = vid.height;
    int dw = w * s_scale;
    uint32_t *dst;
    const byte *src;

    if (!s_win)
        return;

    src = vid.buffer;
    dst = s_win->buf;

    if (s_win->w != dw || s_win->h != h * s_scale) {
        scale_blit(dst, s_win->w, s_win->h, src, vid.rowbytes, w, h);
        harp_flush(s_win);
        return;
    }

    if (s_scale == 1) {
        for (y = 0; y < h; y++) {
            uint32_t *row = dst + (size_t)y * dw;
            const byte *srow = src + (size_t)y * vid.rowbytes;
            for (x = 0; x < w; x++)
                row[x] = s_pal[srow[x]];
        }
    } else {
        for (y = 0; y < h; y++) {
            const byte *srow = src + (size_t)y * vid.rowbytes;
            uint32_t *row = dst + (size_t)y * s_scale * dw;
            for (x = 0; x < w; x++) {
                uint32_t c = s_pal[srow[x]];
                for (sx = 0; sx < s_scale; sx++)
                    row[x * s_scale + sx] = c;
            }
            for (sy = 1; sy < s_scale; sy++)
                memcpy(row + (size_t)sy * dw, row, (size_t)dw * 4);
        }
    }

    harp_flush(s_win);
}

void D_BeginDirectRect(int x, int y, byte *pbitmap, int width, int height)
{
}

void D_EndDirectRect(int x, int y, int width, int height)
{
}
