#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../../userlib.h"
#include "harp_wm.h"
#include "harp_draw.h"
#include "harp_desktop.h"
#include "harp_ctx.h"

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

static const struct
{
    const char *icon, *exts;
} kinds[] = {
    {"text", " txt text "}, {"c", " c "}, {"header", " h hpp hh "}, {"cpp", " cpp cc cxx "},
    {"python", " py "}, {"bytecode", " pyc "}, {"shell", " sh bash zsh "}, {"js", " js mjs "}, {"ts", " ts "},
    {"java", " java "}, {"jar", " jar "}, {"rust", " rs "}, {"go", " go "}, {"lua", " lua "}, {"php", " php "},
    {"ruby", " rb "}, {"asm", " asm s "}, {"makefile", " mk "}, {"cmake", " cmake "}, {"markdown", " md "},
    {"html", " html htm "}, {"css", " css "}, {"json", " json "}, {"xml", " xml "}, {"yaml", " yml yaml "},
    {"toml", " toml "}, {"config", " cfg conf ini "}, {"log", " log "}, {"csv", " csv tsv "},
    {"patch", " patch diff "}, {"pdf", " pdf "}, {"word", " doc docx odt "}, {"excel", " xls xlsx ods "},
    {"slides", " ppt pptx odp "}, {"ebook", " epub "}, {"png", " png "}, {"jpg", " jpg jpeg "},
    {"gif", " gif "}, {"svg", " svg "}, {"image", " bmp tga webp ppm "}, {"audio", " mp3 wav ogg flac "},
    {"midi", " mid midi xm mod s3m it "}, {"video", " mp4 mkv avi webm mov "}, {"archive", " gz xz bz2 7z rar zst "},
    {"zip", " zip "}, {"tar", " tar tgz "}, {"iso", " iso "}, {"executable", " elf exe "},
    {"library", " so a dll "}, {"object", " o "}, {"binary", " bin "}, {"diskimage", " img vhd vdi "},
    {"database", " db sqlite "}, {"font", " ttf otf sfn woff "}, {"flash", " swf "}, {"torrent", " torrent "},
    {"rom", " nes gb gbc gba sfc "}, {"wad", " wad "}, {"model", " stl obj "},
};

static const char *const folders[] = {
    "backup", "books", "code", "desktop", "documents", "download", "games", "git", "github", "linux",
    "locked", "music", "pictures", "projects", "public", "script", "templates", "videos", "photo",
};

static const char *icon_name(const char *name, int dir)
{
    if (dir)
    {
        static char out[32];
        for (size_t i = 0; i < sizeof(folders) / sizeof(folders[0]); i++)
            if (!strcasecmp(name, folders[i]))
            {
                snprintf(out, sizeof(out), "folder-%s", folders[i]);
                return out;
            }
        if (!strcasecmp(name, "Downloads"))
            return "folder-download";
        return "folder";
    }
    if (!strcasecmp(name, "Makefile"))
        return "makefile";
    if (!strcasecmp(name, "LICENSE"))
        return "license";
    if (!strncasecmp(name, "README", 6))
        return "readme";
    const char *ext = strrchr(name, '.');
    if (!ext || strlen(ext) > 10)
        return "file";
    char key[16];
    snprintf(key, sizeof(key), " %s ", ext + 1);
    for (char *p = key; *p; p++)
        *p = (char)tolower((unsigned char)*p);
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
        if (strstr(kinds[i].exts, key))
            return kinds[i].icon;
    return "file";
}

static unsigned long hash(unsigned long h, const char *s)
{
    while (*s)
        h = h * 33 + (unsigned char)*s++;
    return h;
}

static void seed_desktop(const char *root)
{
    char skel[128];
    snprintf(skel, sizeof(skel), "%s/lib/harp/skel", root);
    DIR *d = opendir(skel);
    if (!d || mkdir(desk, 0755))
    {
        if (d)
            closedir(d);
        return;
    }
    struct dirent *de;
    while ((de = readdir(d)))
    {
        if (de->d_name[0] == '.')
            continue;
        char from[512], to[512], buf[512];
        snprintf(from, sizeof(from), "%s/%s", skel, de->d_name);
        snprintf(to, sizeof(to), "%s/%s", desk, de->d_name);
        FILE *in = fopen(from, "rb");
        FILE *out = in ? fopen(to, "wb") : NULL;
        size_t n;
        while (out && (n = fread(buf, 1, sizeof(buf), in)) > 0)
            fwrite(buf, 1, n, out);
        if (out)
            fclose(out);
        if (in)
            fclose(in);
    }
    closedir(d);
}

void desktop_scan(const char *root)
{
    snprintf(drive, sizeof(drive), "%s", root);
    const char *home = getenv("HOME");
    snprintf(desk, sizeof(desk), "%s%s/Desktop", root, home && home[0] == '/' && home[1] ? home : "/root");
    if (access(desk, F_OK))
        seed_desktop(root);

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
    {
        closedir(d);
        d = opendir(desk);
    }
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
            it->icon = icon_load("desktop", icon_name(it->name, it->dir));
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
        int lx = x + (CELL_W - 8 - text_w_sz(label, 13)) / 2;
        bb_text_at(lx + 1, y + ICON + 23, 13, 0x000000, label);
        bb_text_at(lx, y + ICON + 22, 13, 0xFFFFFF, label);
    }
}

static void launch(const char *bin, const char *arg)
{
    char path[64];
    snprintf(path, sizeof(path), "%s/bin/%s", drive, bin);
    char *argv[3] = {path, (char *)arg, NULL};
    int pid = zen_spawn(path, argv);
    if (pid > 0)
        zen_set_focus(pid);
}

static void open_item(const item_t *it)
{
    char files[64], target[192];
    char *argv[3] = {NULL, NULL, NULL};
    if (it->exec[0])
        argv[0] = (char *)it->exec;
    else
    {
        snprintf(files, sizeof(files), "%s/bin/qtfm", drive);
        snprintf(target, sizeof(target), "%s", it->dir ? it->path : desk);
        argv[0] = files;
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

static int item_at(int px, int py)
{
    int hit = -1;
    for (int i = 0; i < count; i++)
    {
        int x, y;
        cell(i, &x, &y);
        if (px >= x && px < x + CELL_W - 8 && py >= y && py < y + CELL_H - 4)
            hit = i;
    }
    return hit;
}

int desktop_context(int px, int py)
{
    selected = item_at(px, py);
    damage_all();
    return selected >= 0;
}

static void rescan(void)
{
    char root[sizeof(drive)];
    snprintf(root, sizeof(root), "%s", drive);
    signature = 0;
    desktop_scan(root);
}

static void create(int dir)
{
    char path[192];
    struct stat st;
    for (int n = 1; n < 100; n++)
    {
        char suffix[8] = "";
        if (n > 1)
            snprintf(suffix, sizeof(suffix), " %d", n);
        snprintf(path, sizeof(path), "%s/%s%s%s", desk, dir ? "New Folder" : "Untitled", suffix, dir ? "" : ".txt");
        if (!stat(path, &st))
            continue;
        if (dir)
            mkdir(path, 0755);
        else
        {
            FILE *fp = fopen(path, "w");
            if (fp)
                fclose(fp);
        }
        break;
    }
    rescan();
}

void desktop_action(int action)
{
    int has = selected >= 0 && selected < count;
    switch (action)
    {
    case CTX_OPEN:
        if (has)
            open_item(&items[selected]);
        break;
    case CTX_DELETE:
        if (has)
        {
            if (items[selected].dir)
                rmdir(items[selected].path);
            else
                unlink(items[selected].path);
            rescan();
        }
        break;
    case CTX_NEW_FOLDER:
    case CTX_NEW_FILE:
        create(action == CTX_NEW_FOLDER);
        break;
    case CTX_REFRESH:
        rescan();
        break;
    case CTX_SHOW:
    case CTX_FILES:
        launch("qtfm", desk);
        break;
    case CTX_TERMINAL:
        launch("console", NULL);
        break;
    case CTX_SETTINGS:
        launch("settings", NULL);
        break;
    }
}
