#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <math.h>
#include <unistd.h>
#include "harp_api.h"

#define W 480
#define H 360

static uint32_t px[W * H];

static int fail(const char *what)
{
    fprintf(stderr, "gltri: %s failed (egl 0x%x)\n", what, eglGetError());
    return 1;
}

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok ? s : 0;
}

int gears_main(void);

int main(void)
{
    pid_t pid = fork();
    if (pid == 0)
        return gears_main();
    if (pid < 0)
        perror("gltri: fork");

    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL))
        return fail("eglInitialize");
    static const EGLint ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    static const EGLint sa[] = {EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE};
    static const EGLint xa[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(d, ca, &cfg, 1, &n) || !n)
        return fail("eglChooseConfig");
    EGLSurface surf = eglCreatePbufferSurface(d, cfg, sa);
    EGLContext ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, xa);
    if (!eglMakeCurrent(d, surf, surf, ctx))
        return fail("eglMakeCurrent");

    GLuint prog = glCreateProgram();
    glAttachShader(prog, shader(GL_VERTEX_SHADER,
        "attribute vec2 p;attribute vec3 c;uniform float a;varying vec3 v;"
        "void main(){v=c;gl_Position=vec4(mat2(cos(a),sin(a),-sin(a),cos(a))*p*vec2(0.75,1.0),0.0,1.0);}"));
    glAttachShader(prog, shader(GL_FRAGMENT_SHADER,
        "precision mediump float;varying vec3 v;void main(){gl_FragColor=vec4(v,1.0);}"));
    glBindAttribLocation(prog, 0, "p");
    glBindAttribLocation(prog, 1, "c");
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok)
        return fail("glLinkProgram");
    glUseProgram(prog);
    printf("gltri: %s\n", (const char *)glGetString(GL_RENDERER));

    static const GLfloat pos[] = {0.0f, 0.8f, -0.7f, -0.4f, 0.7f, -0.4f};
    static const GLfloat col[] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, col);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glViewport(0, 0, W, H);

    harp_window_t *win = harp_open("gltri", 60, 60, W, H);
    if (!win)
        return 1;
    float angle = 0.0f;
    for (;;)
    {
        harp_event_t ev;
        while (harp_poll_event(win, &ev))
            if (ev.type == HARP_EVENT_CLOSE_REQ)
            {
                harp_close(win);
                return 0;
            }
        glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUniform1f(glGetUniformLocation(prog, "a"), angle += 0.03f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                uint32_t c = px[(H - 1 - y) * W + x];
                win->buf[y * W + x] = 0xFF000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
            }
        harp_flush(win);
        zen_sleep_ms(16);
    }
}
