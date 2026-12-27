#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../../userlib.h"
#include "harp_wm.h"
#include "harp_draw.h"
#include "harp_desktop.h"

#define MAX_ITEMS 48
#define CELL_W 96
#define CELL_H 88
#define ICON 48
#define TOP (DASH_H + 16)
#define DOUBLE_MS 450

typedef struct
{
    char name[64], path[192], exec[128];
    int dir;
    img_t *icon;
} item_t;

static item_t items[MAX_ITEMS];
static int count, selected = -1;
static unsigned long signature;
static uint64_t last_click;
static char drive[32], desk[64];

static img_t *icon_load(const char *sub, const char *name)
{
    char path[192];
    snprintf(path, sizeof(path), "%s/lib/harp/%s/%s.png", drive, sub, name);
    return img_load_png(path, ICON, ICON);
}

static unsigned long hash(unsigned long h, const char *s)
{
    while (*s)
        h = h * 33 + (unsigned char)*s++;
    return h;
}

void desktop_scan(const char *root)
{
    snprintf(drive, sizeof(drive), "%s", root);
    snprintf(desk, sizeof(desk), "%s/root/Desktop", root);

    DIR *d = opendir(desk);
    unsigned long sig = 5381;
    struct dirent *de;
    while (d && (de = readdir(d)))
    {
        if (de->d_name[0] == '.')
            continue;
        char path[192];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", desk, de->d_name);
        sig = hash(sig, de->d_name);
        if (!stat(path, &st))
            sig = sig * 33 + (unsigned long)st.st_mtime;
    }
    if (sig == signature)
    {
        if (d)
            closedir(d);
        return;
    }
    signature = sig;

    for (int i = 0; i < count; i++)
        img_free(items[i].icon);
    count = 0;
    selected = -1;

    if (d)
        rewinddir(d);
    while (d && count < MAX_ITEMS && (de = readdir(d)))
    {
        if (de->d_name[0] == '.')
            continue;
        item_t *it = &items[count];
        memset(it, 0, sizeof(*it));
        snprintf(it->path, sizeof(it->path), "%s/%s", desk, de->d_name);
        snprintf(it->name, sizeof(it->name), "%s", de->d_name);

        struct stat st;
        it->dir = !stat(it->path, &st) && S_ISDIR(st.st_mode);

        char *ext = strrchr(it->name, '.');
        if (!it->dir && ext && !strcmp(ext, ".app"))
        {
            FILE *fp = fopen(it->path, "r");
            char exec[96] = "", icon[64] = "";
            if (fp)
            {
                if (fgets(exec, sizeof(exec), fp) && fgets(icon, sizeof(icon), fp))
                    icon[strcspn(icon, "\r\n")] = 0;
                fclose(fp);
            }
            exec[strcspn(exec, "\r\n")] = 0;
            *ext = 0;
            if (exec[0])
                snprintf(it->exec, sizeof(it->exec), "%s%s", drive, exec);
            if (icon[0])
                it->icon = icon_load("icons", icon);
        }
        if (!it->icon)
            it->icon = icon_load("desktop", it->dir ? "folder" : "file");
        count++;
    }
    if (d)
        closedir(d);
    damage_all();
}

static void cell(int i, int *x, int *y)
{
    int rows = ((int)SCR_H - TOP * 2) / CELL_H;
    if (rows < 1)
        rows = 1;
    *x = 12 + (i / rows) * CELL_W;
    *y = TOP + (i % rows) * CELL_H;
}

void desktop_draw(void)
{
    for (int i = 0; i < count; i++)
    {
        int x, y;
        cell(i, &x, &y);
        if (i == selected)
            bb_rect_a(x, y, CELL_W - 8, CELL_H - 4, 0x403070FFu);
        if (items[i].icon)
            img_blit(items[i].icon, x + (CELL_W - 8 - ICON) / 2, y + 6, ICON, 255);
        char label[64];
        fit_text(label, sizeof(label), items[i].name, CELL_W - 12, 13);
        bb_text_at(x + 5, y + ICON + 23, 13, 0x000000, label);
        bb_text_at(x + 4, y + ICON + 22, 13, 0xFFFFFF, label);
    }
}

static void open_item(const item_t *it)
{
    char shelf[64], target[192];
    char *argv[3] = {NULL, NULL, NULL};
    if (it->exec[0])
        argv[0] = (char *)it->exec;
    else
    {
        snprintf(shelf, sizeof(shelf), "%s/bin/shelf", drive);
        snprintf(target, sizeof(target), "%s", it->dir ? it->path : desk);
        argv[0] = shelf;
        argv[1] = target;
    }
    int pid = zen_spawn(argv[0], argv);
    if (pid > 0)
        zen_set_focus(pid);
}

int desktop_click(int px, int py)
{
    int hit = -1;
    for (int i = 0; i < count; i++)
    {
        int x, y;
        cell(i, &x, &y);
        if (px >= x && px < x + CELL_W - 8 && py >= y && py < y + CELL_H - 4)
            hit = i;
    }

    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000u + ts.tv_nsec / 1000000u;

    if (hit >= 0 && hit == selected && now - last_click < DOUBLE_MS)
    {
        open_item(&items[hit]);
        hit = -1;
    }
    last_click = now;
    if (hit != selected)
    {
        selected = hit;
        damage_all();
    }
    return hit >= 0;
}
