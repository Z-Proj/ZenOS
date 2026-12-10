#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#include "../../include/harp_api.h"
#include "peanut_gb.h"

#define SCALE 3
#define WIN_W (LCD_WIDTH * SCALE)
#define WIN_H (LCD_HEIGHT * SCALE)
#define FRAME_NS 16742706LL
#define SAVE_INTERVAL_NS 5000000000LL

struct priv {
    uint8_t *rom;
    uint8_t *ram;
    size_t ram_size;
    harp_window_t *win;
    int palette;
    int dirty;
};

static const uint32_t palettes[][4] = {
    {0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820},
    {0xFFFFFFFF, 0xFFAAAAAA, 0xFF555555, 0xFF000000},
    {0xFFFCE4B8, 0xFFD89860, 0xFF8C4C28, 0xFF2C1408},
    {0xFFC8F0FF, 0xFF70B0E8, 0xFF2858B0, 0xFF081048}
};
#define NPAL ((int)(sizeof(palettes) / sizeof(palettes[0])))

static struct gb_s gb;
static struct priv priv;
static const char *save_path;

static uint8_t rom_read(struct gb_s *g, const uint_fast32_t a)
{
    return ((struct priv *)g->direct.priv)->rom[a];
}

static uint8_t ram_read(struct gb_s *g, const uint_fast32_t a)
{
    return ((struct priv *)g->direct.priv)->ram[a];
}

static void ram_write(struct gb_s *g, const uint_fast32_t a, const uint8_t v)
{
    struct priv *p = g->direct.priv;
    if (p->ram[a] != v) {
        p->ram[a] = v;
        p->dirty = 1;
    }
}

static void gb_fault(struct gb_s *g, const enum gb_error_e e, const uint16_t addr)
{
    fprintf(stderr, "gb: fault %d at %04X\n", (int)e, addr);
    if (save_path && priv.ram && priv.ram_size) {
        FILE *f = fopen(save_path, "wb");
        if (f) {
            fwrite(priv.ram, 1, priv.ram_size, f);
            fclose(f);
        }
    }
    _exit(1);
}

static void draw_line(struct gb_s *g, const uint8_t *px, const uint_fast8_t line)
{
    struct priv *p = g->direct.priv;
    if (!p->win || line >= LCD_HEIGHT)
        return;
    const uint32_t *pal = palettes[p->palette];
    uint32_t *row = p->win->buf + (size_t)line * SCALE * WIN_W;
    for (int x = 0; x < LCD_WIDTH; x++) {
        uint32_t c = pal[px[x] & 3];
        uint32_t *d = row + x * SCALE;
        for (int k = 0; k < SCALE; k++)
            d[k] = c;
    }
    for (int r = 1; r < SCALE; r++)
        memcpy(row + (size_t)r * WIN_W, row, WIN_W * sizeof(uint32_t));
}

static void save_ram(void)
{
    if (!priv.dirty || !save_path || !priv.ram || !priv.ram_size)
        return;
    FILE *f = fopen(save_path, "wb");
    if (!f)
        return;
    fwrite(priv.ram, 1, priv.ram_size, f);
    fclose(f);
    priv.dirty = 0;
}

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void set_key(uint8_t bit, int pressed)
{
    if (pressed)
        gb.direct.joypad &= (uint8_t)~bit;
    else
        gb.direct.joypad |= bit;
}

static void shutdown_app(int code)
{
    priv.dirty = 1;
    save_ram();
    if (priv.win)
        harp_close(priv.win);
    _exit(code);
}

static void pump(void)
{
    harp_event_t ev;
    while (harp_poll_event(priv.win, &ev)) {
        if (ev.type == HARP_EVENT_CLOSE_REQ) {
            shutdown_app(0);
        } else if (ev.type == HARP_EVENT_BLUR) {
            gb.direct.joypad = 0xFF;
        } else if (ev.type == HARP_EVENT_KEY) {
            int down = ev.value != 0;
            switch (ev.code) {
            case KEY_UP:         set_key(JOYPAD_UP, down); break;
            case KEY_DOWN:       set_key(JOYPAD_DOWN, down); break;
            case KEY_LEFT:       set_key(JOYPAD_LEFT, down); break;
            case KEY_RIGHT:      set_key(JOYPAD_RIGHT, down); break;
            case KEY_Z:          set_key(JOYPAD_A, down); break;
            case KEY_X:          set_key(JOYPAD_B, down); break;
            case KEY_ENTER:      set_key(JOYPAD_START, down); break;
            case KEY_BACKSPACE:
            case KEY_RIGHTSHIFT: set_key(JOYPAD_SELECT, down); break;
            case KEY_P:
                if (down && ev.value == 1)
                    priv.palette = (priv.palette + 1) % NPAL;
                break;
            case KEY_ESC:
                if (down)
                    shutdown_app(0);
                break;
            }
        }
    }
}

static uint8_t *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) {
        fclose(f);
        return NULL;
    }
    uint8_t *b = malloc((size_t)n);
    if (!b) {
        fclose(f);
        return NULL;
    }
    if (fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)n;
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <rom.gb>\n", argv[0]);
        return 1;
    }
    if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return 1;
    }

    size_t rom_len = 0;
    priv.rom = slurp(argv[1], &rom_len);
    if (!priv.rom) {
        fprintf(stderr, "%s: cannot read %s\n", argv[0], argv[1]);
        return 1;
    }

    enum gb_init_error_e err = gb_init(&gb, rom_read, ram_read, ram_write, gb_fault, &priv);
    if (err != GB_INIT_NO_ERROR) {
        fprintf(stderr, "%s: init failed (%d)\n", argv[0], (int)err);
        return 1;
    }

    if (gb_get_save_size_s(&gb, &priv.ram_size) == 0 && priv.ram_size > 0) {
        priv.ram = calloc(1, priv.ram_size);
        if (!priv.ram)
            return 1;
        size_t pl = strlen(argv[1]);
        char *sp = malloc(pl + 5);
        if (!sp)
            return 1;
        memcpy(sp, argv[1], pl);
        memcpy(sp + pl, ".sav", 5);
        save_path = sp;
        FILE *f = fopen(save_path, "rb");
        if (f) {
            size_t r = fread(priv.ram, 1, priv.ram_size, f);
            (void)r;
            fclose(f);
        }
    }

    gb_init_lcd(&gb, draw_line);

    const char *base = strrchr(argv[1], '/');
    base = base ? base + 1 : argv[1];
    char title[64];
    snprintf(title, sizeof(title), "GB - %s", base);

    priv.win = harp_open(title, 60, 40, WIN_W, WIN_H);
    if (!priv.win) {
        fprintf(stderr, "%s: harp_open failed\n", argv[0]);
        return 1;
    }

    int64_t next = now_ns();
    int64_t last_rtc = next;
    int64_t last_save = next;

    for (;;) {
        pump();
        gb_run_frame(&gb);
        harp_flush(priv.win);

        int64_t t = now_ns();
        if (t - last_rtc >= 1000000000LL) {
            gb_tick_rtc(&gb);
            last_rtc += 1000000000LL;
        }
        if (t - last_save >= SAVE_INTERVAL_NS) {
            save_ram();
            last_save = t;
        }

        next += FRAME_NS;
        if (t > next + FRAME_NS * 4)
            next = t;
        while (now_ns() < next) {
            pump();
            sched_yield();
        }
    }
}
