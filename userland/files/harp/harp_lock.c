#include <pwd.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "harp_anim.h"
#include "harp_draw.h"
#include "harp_input.h"
#include "harp_lock.h"
#include "harp_wm.h"
#include "../../userlib.h"

#define LOCK_USERS 8
#define PASS_MAX 128
#define IN_MS 700
#define OUT_MS 350
#define SHAKE_MS 420
#define SWAP_MS 260

static struct
{
    char name[32];
    char title[64];
} accounts[LOCK_USERS];

static int count, sel;
static char pass[PASS_MAX];
static int len;
static pid_t checker;
static uint32_t typed_at, failed_at, swapped_at;
static int changed, greeting;

static void add_account(const struct passwd *pw)
{
    if (!pw || count >= LOCK_USERS)
        return;
    snprintf(accounts[count].name, sizeof(accounts[count].name), "%s", pw->pw_name);
    const char *t = pw->pw_gecos && *pw->pw_gecos ? pw->pw_gecos : pw->pw_name;
    snprintf(accounts[count].title, sizeof(accounts[count].title), "%.*s", (int)strcspn(t, ","), t);
    count++;
}

static int can_log_in(const char *name)
{
    char line[256];
    size_t n = strlen(name);
    int ok = 0;
    FILE *fp = fopen("/etc/shadow", "r");
    while (fp && !ok && fgets(line, sizeof(line), fp))
        ok = !strncmp(line, name, n) && line[n] == ':' && line[n + 1] == '$';
    if (fp)
        fclose(fp);
    return ok;
}

static void load_accounts(int greeter)
{
    struct passwd *pw;
    count = sel = 0;
    if (!greeter)
    {
        add_account(getpwuid(getuid()));
        return;
    }
    setpwent();
    while ((pw = getpwent()))
        if (pw->pw_uid >= 1000 && pw->pw_uid < 60000)
            add_account(pw);
    endpwent();
    if (can_log_in("root"))
        add_account(getpwuid(0));
}

static void wipe(void)
{
    memset(pass, 0, sizeof(pass));
    len = 0;
}

static void submit(void)
{
    int fd[2];
    if (!len || checker || pipe(fd))
        return;
    checker = fork();
    if (!checker)
    {
        dup2(fd[0], 0);
        close(fd[0]);
        close(fd[1]);
        execl("/bin/checkpass", "checkpass", accounts[sel].name, (char *)NULL);
        _exit(127);
    }
    close(fd[0]);
    if (checker > 0)
    {
        write(fd[1], pass, (size_t)len);
        write(fd[1], "\n", 1);
    }
    else
        checker = 0;
    close(fd[1]);
    wipe();
}

static void select_account(int i);

static void on_key(int k)
{
    changed = 1;
    if (checker)
        return;
    if (k == '\n')
        submit();
    else if (k == '\b')
    {
        if (len)
            pass[--len] = '\0';
    }
    else if (k == 27)
        wipe();
    else if (count > 1 && (k == '\t' || k == KEY_ARROW_LEFT || k == KEY_ARROW_RIGHT))
    {
        select_account((sel + (k == KEY_ARROW_LEFT ? count - 1 : 1)) % count);
    }
    else if (k >= 32 && k < 127 && len < PASS_MAX - 1)
    {
        pass[len++] = (char)k;
        typed_at = anim_now();
        failed_at = 0;
    }
}

static void centered(int cx, int y, int size, uint32_t rgb, const char *s)
{
    bb_text_at(cx - text_w_sz(s, size) / 2, y, size, rgb, s);
}

static float progress(uint32_t now, uint32_t start, int ms)
{
    return start ? anim_clamp01((float)(now - start) / (float)ms) : 1.0f;
}

static void label(int cx, int y, int size, uint32_t rgb, const char *s)
{
    centered(cx + 1, y + 1, size, 0x20242C, s);
    centered(cx, y, size, rgb, s);
}

typedef struct
{
    int ay, rad, fx, fy, fw, fh, power_y;
} layout_t;

static layout_t layout(void)
{
    layout_t l;
    l.rad = 40;
    l.ay = (int)SCR_H * 62 / 100;
    l.fw = 210;
    l.fh = 32;
    l.fx = (int)SCR_W / 2 - l.fw / 2;
    l.fy = l.ay + l.rad + 46;
    l.power_y = (int)SCR_H - 58;
    return l;
}

static int account_x(int i)
{
    return (int)SCR_W / 2 + (2 * i - (count - 1)) * 60;
}

static int power_x(int i)
{
    return (int)SCR_W / 2 + (i ? 56 : -56);
}

static int inside(int x, int y, int cx, int cy, int r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

static void select_account(int i)
{
    if (i == sel || checker)
        return;
    sel = i;
    swapped_at = anim_now();
    failed_at = 0;
    wipe();
}

static void on_click(int x, int y)
{
    layout_t l = layout();
    changed = 1;
    for (int i = 0; i < count; i++)
        if (inside(x, y, account_x(i), l.ay, l.rad))
            select_account(i);
    if (len && inside(x, y, l.fx + l.fw - l.fh / 2, l.fy + l.fh / 2, l.fh / 2))
        submit();
    if (inside(x, y, power_x(0), l.power_y, 22))
        zen_reboot();
    if (inside(x, y, power_x(1), l.power_y, 22))
        zen_shutdown();
}

static void draw_avatar(int cx, int cy, float rad)
{
    bb_circle_a((float)cx, (float)cy, rad, 0xFF8E939C);
    bb_circle_a((float)cx, (float)cy - rad * 0.22f, rad * 0.34f, 0xFFF2F3F5);
    draw_set_clip(cx - (int)rad, cy, (int)rad * 2, (int)(rad * 0.72f));
    bb_circle_a((float)cx, (float)cy + rad * 0.85f, rad * 0.63f, 0xFFF2F3F5);
    draw_reset_clip();
}

static void draw_field(uint32_t now, const layout_t *l, int dx)
{
    int x = l->fx + dx, y = l->fy, w = l->fw, h = l->fh, mid = y + h / 2;
    bb_shadow(x, y, w, h, h / 2, 12, 3, 70);
    bb_rrect_a(x, y, w, h, h / 2, 0x48FFFFFF, ROUND_ALL);
    bb_rrect_ring(x, y, w, h, h / 2, 0x50FFFFFF);
    if (checker)
    {
        static const signed char dir[8][2] = {{0, -10}, {7, -7}, {10, 0}, {7, 7}, {0, 10}, {-7, 7}, {-10, 0}, {-7, -7}};
        int head = (int)(now / 90 % 8);
        for (int i = 0; i < 8; i++)
        {
            uint32_t a = 255u - (uint32_t)((head - i + 8) % 8) * 28u;
            float ux = dir[i][0] / 10.0f, uy = dir[i][1] / 10.0f;
            float px = (float)(x + w / 2), py = (float)mid;
            bb_line_a(px + ux * 4.0f, py + uy * 4.0f, px + ux * 9.0f, py + uy * 9.0f, 2.0f, (a << 24) | 0xFFFFFF);
        }
        return;
    }
    if (!len)
    {
        centered(x + w / 2, text_baseline(y, h, 14), 14, 0xD8DCE4, "Enter Password");
        return;
    }
    int shown = len > 16 ? 16 : len;
    float pop = ease_out_cubic(progress(now, typed_at, 110));
    for (int i = 0; i < shown; i++)
        bb_circle_a((float)(x + 18 + i * 10), (float)mid, i == shown - 1 ? 1.5f + 2.0f * pop : 3.5f, 0xFFFFFFFF);
    float ax = (float)(x + w - h / 2), ay = (float)mid;
    bb_ring_a(ax, ay, 11.0f, 1.5f, 0xD0FFFFFF);
    bb_line_a(ax - 5.0f, ay, ax + 5.0f, ay, 1.5f, 0xFFFFFFFF);
    bb_line_a(ax + 1.0f, ay - 4.0f, ax + 5.0f, ay, 1.5f, 0xFFFFFFFF);
    bb_line_a(ax + 1.0f, ay + 4.0f, ax + 5.0f, ay, 1.5f, 0xFFFFFFFF);
}

static void draw_scene(uint32_t now, float in)
{
    int cx = (int)SCR_W / 2, h = (int)SCR_H;
    int rise = (int)((1.0f - in) * 18.0f);
    layout_t l = layout();
    char line[64];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);

    draw_set_alpha((uint32_t)(in * 255.0f));
    if (tm)
    {
        strftime(line, sizeof(line), "%A, %e %B", tm);
        label(cx, h / 10 - rise, 20, 0xF0F2F6, line);
        strftime(line, sizeof(line), "%H:%M", tm);
        label(cx, h / 10 + 84 - rise, 80, 0xFFFFFF, line);
        centered(cx + 2, h / 10 + 84 - rise, 80, 0xFFFFFF, line);
    }

    float swap = ease_out_cubic(progress(now, swapped_at, SWAP_MS));
    for (int i = 0; i < count; i++)
    {
        int ax = account_x(i);
        float rad = i == sel ? 34.0f + 6.0f * swap : 30.0f;
        draw_set_alpha((uint32_t)(in * (i == sel ? 255.0f : 130.0f)));
        draw_avatar(ax, l.ay + rise, rad);
        label(ax, l.ay + l.rad + 26 + rise, i == sel ? 16 : 13, 0xFFFFFF, accounts[i].title);
    }
    draw_set_alpha((uint32_t)(in * 255.0f));

    float shake = progress(now, failed_at, SHAKE_MS);
    int dx = shake < 1.0f ? (int)(sinf(shake * 18.85f) * 14.0f * (1.0f - shake)) : 0;
    draw_field(now, &l, dx);
    if (input_modifiers() & HARP_MOD_CAPS)
        label(cx, l.fy + l.fh + 22, 12, 0xE0E3E8, "Caps Lock is on");

    static const char *icons[2] = {"refresh", "power"};
    static const char *names[2] = {"Restart", "Shut Down"};
    for (int i = 0; i < 2; i++)
    {
        bb_circle_a((float)power_x(i), (float)l.power_y, 20.0f, 0x38FFFFFF);
        draw_zicon(icons[i], power_x(i) - 9, l.power_y - 9, 18, 0xFFFFFF, (uint32_t)(in * 255.0f));
        label(power_x(i), l.power_y + 36, 12, 0xF0F2F6, names[i]);
    }
    draw_set_alpha(255);
}

int lock_run(uint32_t *fb, uint32_t pitch, uint32_t *back, int greeter, char *user, size_t n)
{
    greeting = greeter;
    load_accounts(greeter);
    if (!count)
        return 0;
    size_t bytes = (size_t)SCR_W * SCR_H * 4;
    uint32_t *base = (uint32_t *)malloc(bytes);
    if (!base)
        return 0;
    draw_reset_clip();
    draw_set_alpha(255);
    bb_rect_a(0, 0, (int)SCR_W, (int)SCR_H, 0xFF101218);
    bb_rrect_backdrop(0, 0, (int)SCR_W, (int)SCR_H, 0);
    bb_rect_a(0, 0, (int)SCR_W, (int)SCR_H, 0x28000000);
    memcpy(base, back, bytes);

    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    input_set_key_sink(on_key);

    uint32_t start = anim_now(), last = 0;
    time_t shown = 0;
    int done = 0, live = 1;
    uint32_t px = input_ptr_x(), py = input_ptr_y(), held = input_ptr_btn() & 1;
    changed = 1;
    while (!done)
    {
        input_pump_keyboard();
        input_pump_mouse();
        uint32_t now = anim_now();
        uint32_t mx = input_ptr_x(), my = input_ptr_y(), down = input_ptr_btn() & 1;
        if (down && !held)
            on_click((int)mx, (int)my);
        if (mx != px || my != py)
            changed = 1;
        px = mx;
        py = my;
        held = down;
        if (checker)
        {
            int st = 0;
            if (waitpid(checker, &st, WNOHANG) == checker)
            {
                checker = 0;
                changed = 1;
                if (WIFEXITED(st) && !WEXITSTATUS(st))
                    done = 1;
                else
                    failed_at = now;
            }
        }
        time_t minute = time(NULL) / 60;
        if (changed || live || minute != shown)
        {
            float in = ease_out_cubic(progress(now, start, IN_MS));
            memcpy(back, base, bytes);
            draw_scene(now, in);
            if (in < 1.0f)
                present_scaled(fb, pitch, 256, (int)(in * 256.0f));
            else
            {
                dirty_all();
                push_to_fb(fb, mx, my, pitch);
            }
            shown = minute;
            changed = 0;
            last = now;
        }
        live = checker || now - start < IN_MS + 32 ||
               (typed_at && now - typed_at < 180) ||
               (failed_at && now - failed_at < SHAKE_MS + 32) ||
               (swapped_at && now - swapped_at < SWAP_MS + 32) || now - last < 32;
        if (!done)
            input_wait(live ? 16 : 100);
    }

    uint32_t t0 = anim_now();
    for (;;)
    {
        uint32_t e = anim_now() - t0;
        if (e >= OUT_MS)
            break;
        float k = ease_in_cubic((float)e / (float)OUT_MS);
        present_scaled(fb, pitch, (int)((1.0f + 0.08f * k) * 256.0f), (int)((1.0f - k) * 256.0f));
    }

    snprintf(user, n, "%s", accounts[sel].name);
    free(base);
    wipe();
    input_set_key_sink(NULL);
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    tcflush(0, TCIFLUSH);
    return 1;
}
