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
#include "libfont.h"
#include "../../userlib.h"

#define LOCK_USERS 8
#define PASS_MAX 128
#define IN_MS 700
#define OUT_MS 150
#define MARGIN 40
#define FIELD_W 230
#define FIELD_H 34
#define BLUR_R 3
#define CLOCK_FONT "/lib/fonts/clock.ttf"
#define FROST_R 9
#define RIM 2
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
static int changed;
static font_face_t *clock_font;
static uint32_t *canvas, *frost;
static zen_powerinfo_t power;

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
    int fx, fy, name_y, power_y;
} layout_t;

static layout_t layout(void)
{
    layout_t l;
    l.fx = (int)SCR_W - MARGIN - FIELD_W;
    l.fy = (int)SCR_H - MARGIN - FIELD_H;
    l.name_y = l.fy - 14;
    l.power_y = (int)SCR_H - 58;
    return l;
}

static int power_x(int i)
{
    return MARGIN + 28 + (i ? 84 : 0);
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
    if (count > 1 && x >= l.fx && x < l.fx + FIELD_W && y >= l.name_y - 24 && y < l.name_y + 8)
        select_account((sel + 1) % count);
    if (len && inside(x, y, l.fx + FIELD_W - FIELD_H / 2, l.fy + FIELD_H / 2, FIELD_H / 2))
        submit();
    if (inside(x, y, power_x(0), l.power_y, 22))
        zen_reboot();
    if (inside(x, y, power_x(1), l.power_y, 22))
        zen_shutdown();
}

static void draw_field(uint32_t now, const layout_t *l, int dx)
{
    int x = l->fx + dx, y = l->fy, w = FIELD_W, h = FIELD_H, mid = y + h / 2;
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

static uint32_t mix(uint32_t d, uint32_t s, uint32_t a)
{
    uint32_t rb = (((d & 0xFF00FF) * (255 - a) + (s & 0xFF00FF) * a) >> 8) & 0xFF00FF;
    uint32_t g = (((d & 0x00FF00) * (255 - a) + (s & 0x00FF00) * a) >> 8) & 0x00FF00;
    return 0xFF000000 | rb | g;
}

static uint32_t coverage(const uint32_t *g, int w, int h, int x, int y)
{
    return x < 0 || y < 0 || x >= w || y >= h ? 0 : g[y * w + x] & 0xFF;
}

static void draw_glass(const uint32_t *g, int w, int h, int left, int top, uint32_t opacity)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            int sx = left + x, sy = top + y;
            uint32_t a = coverage(g, w, h, x, y);
            if (!a || sx < 0 || sy < 0 || sx >= (int)SCR_W || sy >= (int)SCR_H)
                continue;
            uint32_t lit = a - a * coverage(g, w, h, x - RIM, y - RIM) / 255;
            uint32_t dim = a - a * coverage(g, w, h, x + RIM, y + RIM) / 255;
            uint32_t edge = lit + dim * 5 / 8;
            int i = sy * (int)SCR_W + sx;
            uint32_t glass = mix(frost ? frost[i] : canvas[i], 0xFFFFFF, 0xA8 - 0x30 * y / h);
            glass = mix(glass, 0xFFFFFF, (edge > 255 ? 255 : edge) * 3 / 4);
            canvas[i] = mix(canvas[i], glass, a * opacity / 255);
        }
}

static void draw_clock(const char *date, const char *text, int top, uint32_t opacity)
{
    int size = (int)SCR_H * 6 / 25;
    int small = size / 10 < 16 ? 16 : size / 10;
    int w = clock_font ? font_measure(clock_font, size, text) : text_w_sz(text, 80);
    int dx = MARGIN + (w - text_w_sz(date, small)) / 2;
    bb_text_at(dx, top + small, small, 0xFFFFFF, date);
    bb_text_at(dx + 1, top + small, small, 0xFFFFFF, date);
    top += small + 16;
    if (!clock_font)
    {
        bb_text_at(MARGIN, top + 80, 80, 0xFFFFFF, text);
        return;
    }
    int h = size + 16;
    uint32_t *glyphs = (uint32_t *)calloc((size_t)w * h, 4);
    if (!glyphs)
        return;
    font_draw(clock_font, glyphs, w, h, 0, size + 8, size, 0xFFFFFF, 0, text);
    draw_glass(glyphs, w, h, MARGIN, top, opacity);
    free(glyphs);
}

static void draw_status(uint32_t alpha)
{
    int battery = power.flags & ZEN_POWER_BATTERY;
    int online = !!(power.flags & ZEN_POWER_NET);
    int w = battery ? 122 : 46, h = 30, x = (int)SCR_W - 20 - w, y = 16;
    bb_rrect_a(x, y, w, h, h / 2, 0x40FFFFFF, ROUND_ALL);
    bb_rrect_ring(x, y, w, h, h / 2, 0x30FFFFFF);
    draw_zicon("network", x + 14, y + 6, 18, 0xFFFFFF, online ? alpha : alpha / 3);
    if (!online)
        bb_line_a((float)(x + 14), (float)(y + 24), (float)(x + 32), (float)(y + 6), 2.0f, 0xE0FFFFFF);
    if (!battery)
        return;
    int pct = power.percent < 0 ? 0 : power.percent > 100 ? 100 : power.percent;
    int bx = x + 44, by = y + 9;
    bb_rrect_ring(bx, by, 26, 12, 3, 0xD0FFFFFF);
    bb_rect_a(bx + 27, by + 4, 2, 4, 0xD0FFFFFF);
    if (pct)
        bb_rrect_a(bx + 2, by + 2, 1 + pct * 21 / 100, 8, 1,
                   power.flags & ZEN_POWER_CHARGING ? 0xFF4CD964 : pct <= 20 ? 0xFFFF453A : 0xFFFFFFFF, ROUND_ALL);
    char text[8];
    snprintf(text, sizeof(text), "%d%%", pct);
    bb_text_at(x + 78, text_baseline(y, h, 12), 12, 0xFFFFFF, text);
}

static void right_label(int y, int size, uint32_t rgb, const char *s)
{
    int x = (int)SCR_W - MARGIN - text_w_sz(s, size);
    bb_text_at(x + 1, y + 1, size, 0x20242C, s);
    bb_text_at(x, y, size, rgb, s);
}

static void draw_scene(uint32_t now, float in)
{
    int rise = (int)((1.0f - in) * 18.0f);
    uint32_t alpha = (uint32_t)(in * 255.0f);
    layout_t l = layout();
    char line[64];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);

    draw_set_alpha(alpha);
    if (tm)
    {
        strftime(line, sizeof(line), "%a %b %e", tm);
        char clock[8];
        strftime(clock, sizeof(clock), "%H:%M", tm);
        draw_clock(line, clock, 28 - rise, alpha);
    }
    draw_status(alpha);

    float swap = ease_out_cubic(progress(now, swapped_at, SWAP_MS));
    draw_set_alpha((uint32_t)(in * swap * 255.0f));
    right_label(l.name_y + rise, 18, 0xFFFFFF, accounts[sel].title);
    draw_set_alpha(alpha);

    float shake = progress(now, failed_at, SHAKE_MS);
    int dx = shake < 1.0f ? (int)(sinf(shake * 18.85f) * 14.0f * (1.0f - shake)) : 0;
    draw_field(now, &l, dx);
    if (input_modifiers() & HARP_MOD_CAPS)
        right_label(l.name_y - 28, 12, 0xE0E3E8, "Caps Lock is on");

    static const char *icons[2] = {"refresh", "power"};
    static const char *names[2] = {"Restart", "Shut Down"};
    for (int i = 0; i < 2; i++)
    {
        bb_circle_a((float)power_x(i), (float)l.power_y, 20.0f, 0x38FFFFFF);
        draw_zicon(icons[i], power_x(i) - 9, l.power_y - 9, 18, 0xFFFFFF, alpha);
        label(power_x(i), l.power_y + 36, 12, 0xF0F2F6, names[i]);
    }
    draw_set_alpha(255);
}

static void blur_line(uint32_t *p, int n, int step, int radius, uint32_t *tmp)
{
    for (int i = 0; i < n; i++)
        tmp[i] = p[i * step];
    uint32_t r = 0, g = 0, b = 0;
#define AT(i) tmp[(i) < 0 ? 0 : (i) >= n ? n - 1 : (i)]
    for (int i = -radius; i <= radius; i++)
        r += AT(i) >> 16 & 0xFF, g += AT(i) >> 8 & 0xFF, b += AT(i) & 0xFF;
    for (int i = 0; i < n; i++)
    {
        const int d = 2 * radius + 1;
        p[i * step] = 0xFF000000 | (r / d) << 16 | (g / d) << 8 | (b / d);
        uint32_t in = AT(i + radius + 1), out = AT(i - radius);
        r += (in >> 16 & 0xFF) - (out >> 16 & 0xFF);
        g += (in >> 8 & 0xFF) - (out >> 8 & 0xFF);
        b += (in & 0xFF) - (out & 0xFF);
    }
#undef AT
}

static void soft_blur(uint32_t *img, int w, int h, int radius)
{
    uint32_t *tmp = (uint32_t *)malloc((size_t)(w > h ? w : h) * 4);
    if (!tmp)
        return;
    for (int pass_no = 0; pass_no < 2; pass_no++)
    {
        for (int y = 0; y < h; y++)
            blur_line(img + y * w, w, 1, radius, tmp);
        for (int x = 0; x < w; x++)
            blur_line(img + x, h, w, radius, tmp);
    }
    free(tmp);
}

int lock_run(uint32_t *fb, uint32_t pitch, uint32_t *back, int greeter, char *user, size_t n)
{
    load_accounts(greeter);
    if (!count)
        return 0;
    size_t bytes = (size_t)SCR_W * SCR_H * 4;
    uint32_t *base = (uint32_t *)malloc(bytes);
    if (!base)
        return 0;
    draw_reset_clip();
    draw_set_alpha(255);
    canvas = back;
    if (draw_wallpaper())
    {
        memcpy(back, draw_wallpaper(), bytes);
        soft_blur(back, (int)SCR_W, (int)SCR_H, BLUR_R);
    }
    else
        bb_rect_a(0, 0, (int)SCR_W, (int)SCR_H, 0xFF101218);
    bb_rect_a(0, 0, (int)SCR_W, (int)SCR_H, 0x20000000);
    if (!clock_font)
        clock_font = font_load(CLOCK_FONT);
    zen_powerinfo(&power);
    memcpy(base, back, bytes);
    frost = (uint32_t *)malloc(bytes);
    if (frost)
    {
        memcpy(frost, back, bytes);
        soft_blur(frost, (int)SCR_W, (int)SCR_H, FROST_R);
    }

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
        zen_powerinfo_t latest = power;
        zen_powerinfo(&latest);
        if (memcmp(&latest, &power, sizeof(power)))
        {
            power = latest;
            changed = 1;
        }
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
    free(frost);
    frost = NULL;
    wipe();
    input_set_key_sink(NULL);
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    tcflush(0, TCIFLUSH);
    return 1;
}
