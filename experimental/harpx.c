#include <sys/prctl.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/XTest.h>
#include "userlib.h"
#include "harp_api.h"

#define MAX_W 2560
#define MAX_H 1600

static Display *dpy;
static Window root;
static XImage *img;
static XShmSegmentInfo seg;
static int width = 900, height = 560, mapped;
static uint32_t *last;
static volatile sig_atomic_t quit;

static void on_signal(int s) { (void)s; quit = 1; }
static int ignore_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static pid_t run(char *const argv[], int keep_fd)
{
    pid_t pid = fork();
    if (!pid) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (keep_fd >= 0)
            fcntl(keep_fd, F_SETFD, 0);
        execvp(argv[0], argv);
        _exit(127);
    }
    return pid;
}

static pid_t start_x(void)
{
    int p[2];
    char fd[16], screen[32], num[16] = {0}, name[24];
    if (pipe2(p, O_CLOEXEC) < 0)
        return -1;
    snprintf(fd, sizeof(fd), "%d", p[1]);
    snprintf(screen, sizeof(screen), "%dx%dx24", MAX_W, MAX_H);
    char *argv[] = {"Xvfb", "-displayfd", fd, "-screen", "0", screen, "-nolisten", "tcp", NULL};
    pid_t pid = run(argv, p[1]);
    close(p[1]);
    size_t n = 0;
    while (n < sizeof(num) - 1 && !strchr(num, '\n') && read(p[0], num + n, 1) == 1)
        n++;
    close(p[0]);
    if (!n)
        return -1;
    snprintf(name, sizeof(name), ":%d", atoi(num));
    setenv("DISPLAY", name, 1);
    return pid;
}

static int alloc_image(void)
{
    if (img) {
        XShmDetach(dpy, &seg);
        XDestroyImage(img);
        shmdt(seg.shmaddr);
    }
    img = XShmCreateImage(dpy, DefaultVisual(dpy, 0), 24, ZPixmap, NULL, &seg, width, height);
    if (!img)
        return -1;
    seg.shmid = shmget(IPC_PRIVATE, (size_t)img->bytes_per_line * height, IPC_CREAT | 0600);
    if (seg.shmid < 0)
        return -1;
    seg.shmaddr = img->data = shmat(seg.shmid, NULL, 0);
    seg.readOnly = False;
    XShmAttach(dpy, &seg);
    XSync(dpy, False);
    shmctl(seg.shmid, IPC_RMID, NULL);
    free(last);
    last = calloc((size_t)width * height, 4);
    return last ? 0 : -1;
}

static int is_dialog(Window w)
{
    Window parent;
    return XGetTransientForHint(dpy, w, &parent);
}

static void place(Window w)
{
    XWindowAttributes a;
    if (!XGetWindowAttributes(dpy, w, &a) || a.override_redirect)
        return;
    if (is_dialog(w))
        XMoveWindow(dpy, w, a.width < width ? (width - a.width) / 2 : 0,
                    a.height < height ? (height - a.height) / 2 : 0);
    else
        XMoveResizeWindow(dpy, w, 0, 0, width, height);
}

static void place_all(void)
{
    Window r, p, *kids;
    unsigned n;
    if (!XQueryTree(dpy, root, &r, &p, &kids, &n))
        return;
    mapped = 0;
    for (unsigned i = 0; i < n; i++) {
        XWindowAttributes a;
        if (XGetWindowAttributes(dpy, kids[i], &a) && a.map_state == IsViewable && !a.override_redirect) {
            mapped++;
            place(kids[i]);
        }
    }
    if (kids)
        XFree(kids);
}

static void manage(void)
{
    while (XPending(dpy)) {
        XEvent e;
        XNextEvent(dpy, &e);
        if (e.type == MapRequest) {
            place(e.xmaprequest.window);
            XMapRaised(dpy, e.xmaprequest.window);
            XSetInputFocus(dpy, e.xmaprequest.window, RevertToPointerRoot, CurrentTime);
        } else if (e.type == ConfigureRequest) {
            XConfigureRequestEvent *c = &e.xconfigurerequest;
            XWindowChanges ch = {c->x, c->y, c->width, c->height, c->border_width, c->above, c->detail};
            XConfigureWindow(dpy, c->window, c->value_mask, &ch);
            XWindowAttributes a;
            if (XGetWindowAttributes(dpy, c->window, &a) && a.map_state == IsViewable)
                place(c->window);
        } else if (e.type == MapNotify || e.type == UnmapNotify) {
            place_all();
        }
    }
}

static void input(harp_window_t *win)
{
    harp_event_t ev;
    while (harp_poll_event(win, &ev)) {
        if (ev.type == HARP_EVENT_CLOSE_REQ) {
            quit = 1;
        } else if (ev.type == HARP_EVENT_KEY && ev.value != 2) {
            XTestFakeKeyEvent(dpy, ev.code + 8, ev.value, CurrentTime);
        } else if (ev.type == HARP_EVENT_MOUSE_MOVE) {
            XTestFakeMotionEvent(dpy, 0, ev.x, ev.y, CurrentTime);
        } else if (ev.type == HARP_EVENT_MOUSE_BUTTON) {
            int b = ev.code == BTN_LEFT ? 1 : ev.code == BTN_MIDDLE ? 2 : 3;
            XTestFakeMotionEvent(dpy, 0, ev.x, ev.y, CurrentTime);
            XTestFakeButtonEvent(dpy, b, ev.value != 0, CurrentTime);
        } else if (ev.type == HARP_EVENT_MOUSE_WHEEL) {
            for (int i = 0; i < abs(ev.value); i++) {
                XTestFakeButtonEvent(dpy, ev.value > 0 ? 4 : 5, True, CurrentTime);
                XTestFakeButtonEvent(dpy, ev.value > 0 ? 4 : 5, False, CurrentTime);
            }
        } else if (ev.type == HARP_EVENT_RESIZE && ev.w > 0 && ev.h > 0) {
            int w = ev.w < MAX_W ? ev.w : MAX_W, h = ev.h < MAX_H ? ev.h : MAX_H;
            if (harp_resize(win, w, h))
                continue;
            width = w;
            height = h;
            if (alloc_image())
                quit = 1;
            place_all();
        }
    }
    XFlush(dpy);
}

static void capture(harp_window_t *win)
{
    static int force = 2;
    if (!XShmGetImage(dpy, root, img, 0, 0, AllPlanes))
        return;
    size_t size = (size_t)width * height * 4;
    if (memcmp(last, img->data, size)) {
        memcpy(last, img->data, size);
        force = 2;
    }
    if (!force)
        return;
    force--;
    for (size_t i = 0; i < (size_t)width * height; i++)
        win->buf[i] = last[i] | 0xFF000000u;
    harp_flush(win);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: harpx command [args...]\n");
        return 1;
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    pid_t server = start_x();
    if (server < 0 || !(dpy = XOpenDisplay(NULL))) {
        fprintf(stderr, "harpx: cannot start Xvfb\n");
        return 1;
    }
    XSetErrorHandler(ignore_error);
    root = DefaultRootWindow(dpy);
    XSelectInput(dpy, root, SubstructureRedirectMask | SubstructureNotifyMask);
    if (system("setxkbmap -rules evdev -model pc105 -layout us"))
        fprintf(stderr, "harpx: setxkbmap failed\n");
    harp_window_t *win = harp_open(argv[1], 80, 60, width, height);
    if (!win || alloc_image())
        return 1;
    harp_set_resizable(win, 320, 200);
    unsetenv("WAYLAND_DISPLAY");
    setenv("GDK_BACKEND", "x11", 1);
    setenv("QT_QPA_PLATFORM", "xcb", 1);
    setenv("SDL_VIDEODRIVER", "x11", 1);
    setenv("MOZ_ENABLE_WAYLAND", "0", 1);
    if (getenv("HOME") && chdir(getenv("HOME")))
        perror("harpx: chdir");
    pid_t app = run(argv + 1, -1);
    int alive = 1, idle = 0;
    while (!quit) {
        manage();
        input(win);
        capture(win);
        if (alive && waitpid(app, NULL, WNOHANG) == app)
            alive = 0;
        idle = !alive && !mapped ? idle + 1 : 0;
        if (idle > 60)
            break;
        zen_sleep_ms(33);
    }
    harp_close(win);
    if (alive)
        kill(app, SIGTERM);
    XCloseDisplay(dpy);
    kill(server, SIGTERM);
    waitpid(server, NULL, 0);
    return 0;
}
