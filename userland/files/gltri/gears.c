#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <math.h>
#include "harp_api.h"

#define W 300
#define H 300
#define PI 3.14159265f

#define GL_FUNCS(X) \
    X(void, Begin, (unsigned)) X(void, End, (void)) X(void, Vertex3f, (float, float, float)) \
    X(void, Normal3f, (float, float, float)) X(void, ShadeModel, (unsigned)) X(unsigned, GenLists, (int)) \
    X(void, NewList, (unsigned, unsigned)) X(void, EndList, (void)) X(void, CallList, (unsigned)) \
    X(void, Materialfv, (unsigned, unsigned, const float *)) X(void, Lightfv, (unsigned, unsigned, const float *)) \
    X(void, Enable, (unsigned)) X(void, MatrixMode, (unsigned)) X(void, LoadIdentity, (void)) \
    X(void, Frustum, (double, double, double, double, double, double)) X(void, Viewport, (int, int, int, int)) \
    X(void, Translatef, (float, float, float)) X(void, Rotatef, (float, float, float, float)) \
    X(void, PushMatrix, (void)) X(void, PopMatrix, (void)) X(void, Clear, (unsigned)) \
    X(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *))

#define DECL(r, n, a) static r (*gl##n) a;
#define LOAD(r, n, a) gl##n = (r (*) a)eglGetProcAddress("gl" #n); if (!gl##n) return 1;
GL_FUNCS(DECL)

static uint32_t px[W * H];

static void vert(float r, float a, float z)
{
    glVertex3f(r * cosf(a), r * sinf(a), z);
}

static void gear(float inner, float outer, float width, int teeth, float depth)
{
    float r0 = inner, r1 = outer - depth / 2, r2 = outer + depth / 2;
    float da = 2 * PI / teeth / 4, hw = width * 0.5f;

    glShadeModel(0x1D00);
    for (int side = 1; side >= -1; side -= 2)
    {
        float z = side * hw;
        glNormal3f(0, 0, (float)side);
        glBegin(8);
        for (int i = 0; i <= teeth; i++)
        {
            float a = i * 2 * PI / teeth;
            float b = i < teeth ? a + 3 * da : a;
            if (side > 0) { vert(r0, a, z); vert(r1, a, z); vert(r0, a, z); vert(r1, b, z); }
            else { vert(r1, a, z); vert(r0, a, z); vert(r1, b, z); vert(r0, a, z); }
        }
        glEnd();
        glBegin(7);
        for (int i = 0; i < teeth; i++)
        {
            float a = i * 2 * PI / teeth;
            if (side > 0) { vert(r1, a, z); vert(r2, a + da, z); vert(r2, a + 2 * da, z); vert(r1, a + 3 * da, z); }
            else { vert(r1, a + 3 * da, z); vert(r2, a + 2 * da, z); vert(r2, a + da, z); vert(r1, a, z); }
        }
        glEnd();
    }

    for (int i = 0; i < teeth; i++)
    {
        float a = i * 2 * PI / teeth;
        float r[5] = {r1, r2, r2, r1, r1};
        glBegin(7);
        for (int e = 0; e < 4; e++)
        {
            float a0 = a + e * da, a1 = a + (e + 1) * da;
            float dx = r[e + 1] * cosf(a1) - r[e] * cosf(a0);
            float dy = r[e + 1] * sinf(a1) - r[e] * sinf(a0);
            glNormal3f(dy, -dx, 0);
            vert(r[e], a0, hw); vert(r[e], a0, -hw); vert(r[e + 1], a1, -hw); vert(r[e + 1], a1, hw);
        }
        glEnd();
    }

    glShadeModel(0x1D01);
    glBegin(8);
    for (int i = 0; i <= teeth; i++)
    {
        float a = i * 2 * PI / teeth;
        glNormal3f(-cosf(a), -sinf(a), 0);
        vert(r0, a, -hw);
        vert(r0, a, hw);
    }
    glEnd();
}

static unsigned make_gear(const float *color, float inner, float outer, float width, int teeth)
{
    unsigned list = glGenLists(1);
    glNewList(list, 0x1300);
    glMaterialfv(0x404, 0x1602, color);
    gear(inner, outer, width, teeth, 0.7f);
    glEndList();
    return list;
}

static void draw(unsigned list, float x, float y, float angle)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glRotatef(angle, 0, 0, 1);
    glCallList(list);
    glPopMatrix();
}

int gears_main(void)
{
    static const EGLint ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE};
    static const EGLint sa[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE};
    static const float pos[] = {5, 5, 10, 0};
    static const float red[] = {0.8f, 0.1f, 0.0f, 1};
    static const float green[] = {0.0f, 0.8f, 0.2f, 1};
    static const float blue[] = {0.2f, 0.2f, 1.0f, 1};
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLConfig cfg;
    EGLint n = 0;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_API) ||
        !eglChooseConfig(d, ca, &cfg, 1, &n) || !n)
        return 1;
    EGLSurface surf = eglCreatePbufferSurface(d, cfg, sa);
    EGLContext ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, NULL);
    if (!eglMakeCurrent(d, surf, surf, ctx))
        return 1;
    GL_FUNCS(LOAD)

    glLightfv(0x4000, 0x1203, pos);
    glEnable(0x0B44);
    glEnable(0x0B50);
    glEnable(0x4000);
    glEnable(0x0B71);
    glEnable(0x0BA1);
    unsigned g1 = make_gear(red, 1.0f, 4.0f, 1.0f, 20);
    unsigned g2 = make_gear(green, 0.5f, 2.0f, 2.0f, 10);
    unsigned g3 = make_gear(blue, 1.3f, 2.0f, 0.5f, 10);
    glViewport(0, 0, W, H);
    glMatrixMode(0x1701);
    glLoadIdentity();
    glFrustum(-1, 1, -1, 1, 5, 60);
    glMatrixMode(0x1700);
    glLoadIdentity();
    glTranslatef(0, 0, -40);

    harp_window_t *win = harp_open("glxgears", 560, 60, W, H);
    if (!win)
        return 1;
    float angle = 0;
    for (;;)
    {
        harp_event_t ev;
        while (harp_poll_event(win, &ev))
            if (ev.type == HARP_EVENT_CLOSE_REQ)
            {
                harp_close(win);
                return 0;
            }
        glClear(0x4100);
        glPushMatrix();
        glRotatef(20, 1, 0, 0);
        glRotatef(30, 0, 1, 0);
        draw(g1, -3.0f, -2.0f, angle);
        draw(g2, 3.1f, -2.0f, -2 * angle - 9);
        draw(g3, -3.1f, 4.2f, -2 * angle - 25);
        glPopMatrix();
        glReadPixels(0, 0, W, H, 0x1908, 0x1401, px);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                uint32_t c = px[(H - 1 - y) * W + x];
                win->buf[y * W + x] = 0xFF000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
            }
        harp_flush(win);
        angle += 2.0f;
        zen_sleep_ms(16);
    }
}
