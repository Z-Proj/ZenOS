#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../userlib.h"
#include "nk_harp.h"

#define WIN_W 260
#define WIN_H 356

typedef struct
{
    double sum, term;
    char add, mul;
} calc_t;

static calc_t now, before;
static char entry[32] = "0";
static int typing, after_op;

static double apply(double a, char op, double b)
{
    if (op == '+')
        return a + b;
    if (op == '-')
        return a - b;
    if (op == '*')
        return a * b;
    return b == 0 ? NAN : a / b;
}

static void show(double v)
{
    if (isfinite(v))
        snprintf(entry, sizeof(entry), "%.10g", v == 0 ? 0 : v);
    else
        strcpy(entry, "Error");
    typing = 0;
}

static void clear_all(void)
{
    memset(&now, 0, sizeof(now));
    strcpy(entry, "0");
    typing = after_op = 0;
}

static void digit(char d)
{
    if (!typing)
    {
        strcpy(entry, "0");
        typing = 1;
    }
    after_op = 0;
    size_t n = strlen(entry);
    if (d == '.')
    {
        if (!strchr(entry, '.') && n < 15)
            strcat(entry, ".");
        return;
    }
    if (!strcmp(entry, "0") || !strcmp(entry, "-0"))
        n--;
    if (n < 15)
    {
        entry[n] = d;
        entry[n + 1] = '\0';
    }
}

static void operate(char op)
{
    if (!strcmp(entry, "Error"))
        return;
    if (after_op)
        now = before;
    before = now;
    double v = atof(entry);
    if (now.mul)
        v = apply(now.term, now.mul, v);
    if (op == '*' || op == '/')
    {
        now.term = v;
        now.mul = op;
        show(v);
    }
    else
    {
        if (now.add)
            v = apply(now.sum, now.add, v);
        now.mul = 0;
        now.add = op == '=' ? 0 : op;
        now.sum = v;
        show(v);
    }
    after_op = op != '=';
}

static void press(char k)
{
    if ((k >= '0' && k <= '9') || k == '.')
        digit(k);
    else if (k == '+' || k == '-' || k == '*' || k == '/' || k == '=')
        operate(k);
    else if (k == 'c')
        clear_all();
    else if (!strcmp(entry, "Error"))
        return;
    else if (k == 'n')
    {
        if (after_op)
        {
            strcpy(entry, "-0");
            typing = 1;
            after_op = 0;
        }
        else if (entry[0] == '-')
            memmove(entry, entry + 1, strlen(entry));
        else if (strlen(entry) + 1 < sizeof(entry))
        {
            memmove(entry + 1, entry, strlen(entry) + 1);
            entry[0] = '-';
        }
    }
    else if (k == '%')
    {
        double v = atof(entry) / 100;
        if (now.add && !now.mul)
            v *= now.sum;
        show(v);
        after_op = 0;
    }
    else if (k == '\b' && typing)
    {
        size_t n = strlen(entry);
        entry[n - 1] = '\0';
        if (!entry[0] || !strcmp(entry, "-"))
            strcpy(entry, "0");
    }
}

static int take_key(struct nk_context *c, enum nk_keys key)
{
    int hit = c->input.keyboard.keys[key].down;
    c->input.keyboard.keys[key].down = 0;
    return hit;
}int harp_configured_font_path(char *out, size_t size)
{
    if (!out || size == 0)
        return 0;
    out[0] = '\0';
    char drive_root[512] = "";
    if (drive_root[0] == '\0')
    {
        char cwd[256];
        if (getcwd(cwd, sizeof(cwd)) && strncmp(cwd, "/mnt/drv", 8) == 0 &&
            (cwd[8] == '/' || cwd[8] == '\0'))
        {
            char *slash = cwd + 8;
            while (*slash && *slash != '/')
                slash++;
            size_t len = (size_t)(slash - cwd);
            if (len < sizeof(drive_root))
            {
                memcpy(drive_root, cwd, len);
                drive_root[len] = '\0';
            }
        }
    }
    char cfg_path[640] = "";
    const char *home = getenv("HOME");
    if (home && home[0])
    {
        snprintf(cfg_path, sizeof(cfg_path), "%s/.harp-appearance.cfg", home);
        if (access(cfg_path, R_OK) != 0)
            cfg_path[0] = '\0';
    }
    char name[256] = "";
    FILE *fp = fopen(cfg_path, "r");
    if (fp)
    {
        char line[320];
        while (fgets(line, sizeof(line), fp))
        {
            line[strcspn(line, "\r\n")] = '\0';
            if (!strncmp(line, "font=", 5))
            {
                snprintf(name, sizeof(name), "%s", line + 5);
                break;
            }
        }
        fclose(fp);
    }
    const char *font = name[0] ? name : "default.ttf";
    if (strchr(font, '/'))
        snprintf(out, size, "%s", font);
    else
        snprintf(out, size, "%s/lib/fonts/%s", drive_root, font);
    return 1;
}

int main(int argc, char **argv)
{
    (void)argc;
    if (!harp_online())
    {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return 1;
    } 
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Calculator", 160, 90, WIN_W, WIN_H, font_path);
    if (!nh)
        return 1;
    nk_harp_set_resizable(nh, 200, 280);

    struct nk_context *c = &nh->ctx;
    struct nk_user_font big = nh->nk_font;
    big.height = 34;
    struct nk_style_button plain = c->style.button, accent = c->style.button;
    accent.normal = nk_style_item_color(nk_rgb(175, 82, 222));
    accent.hover = nk_style_item_color(nk_rgb(191, 90, 242));
    accent.active = nk_style_item_color(nk_rgb(140, 60, 190));
    accent.text_normal = nk_rgb(255, 255, 255);

    const char *labels[] = {"C", "+/-", "%", "/", "7", "8", "9", "x", "4", "5", "6", "-",
                            "1", "2", "3", "+", "0", ".", "="};
    const char keys[] = "cn%/789*456-123+0.=";

    while (!nh->close_req)
    {
        nk_harp_feed_events(nh);
        for (int i = 0; i < c->input.keyboard.text_len; i++)
        {
            char k = c->input.keyboard.text[i];
            press(k == 'x' ? '*' : k == 'C' ? 'c' : k);
        }
        if (take_key(c, NK_KEY_ENTER))
            press('=');
        if (take_key(c, NK_KEY_BACKSPACE))
            press('\b');

        int clicked = 0;
        int cell_w = (nh->win->w - 36) / 4;
        int cell_h = (nh->win->h - 126) / 5;
        if (cell_w < 20) cell_w = 20;
        if (cell_h < 20) cell_h = 20;
        if (nk_begin(c, "Calculator", nk_rect(0, 0, nh->win->w, nh->win->h), NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR))
        {
            nk_style_push_font(c, &big);
            nk_layout_row_dynamic(c, 56, 1);
            nk_label(c, entry, NK_TEXT_RIGHT);
            nk_style_pop_font(c);

            for (int i = 0; i < 19; i++)
            {
                if (i < 16 && i % 4 == 0)
                    nk_layout_row_static(c, cell_h, cell_w, 4);
                if (i == 16)
                {
                    nk_layout_row_begin(c, NK_STATIC, cell_h, 3);
                    nk_layout_row_push(c, cell_w * 2 + 6);
                }
                else if (i > 16)
                    nk_layout_row_push(c, cell_w);
                int is_op = (i < 16 && i % 4 == 3) || i == 18;
                if (nk_button_label_styled(c, is_op ? &accent : &plain, labels[i]))
                {
                    press(keys[i]);
                    clicked = 1;
                }
            }
            nk_layout_row_end(c);
        }
        nk_end(c);
        nk_harp_render(nh);
        nk_harp_flush(nh);
        if (clicked)
            nk_harp_request_redraw(nh);
    }
    nk_harp_free(nh);
    return 0;
}
