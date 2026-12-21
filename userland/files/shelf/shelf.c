#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"
#include "shelf_dialog.h"

#define WIN_W 820
#define WIN_H 560
#define SIDE_W 52
#define HISTORY 32
#define MAX_RESULTS 1000
#define SCAN_MS 4
#define ROW_H 22
#define P SHELF_PATH_MAX

enum { MODE_BROWSE, MODE_OPEN, MODE_SAVE, MODE_FOLDER, MODE_MESSAGE, MODE_CONFIRM, MODE_INPUT };
enum { DLG_NONE, DLG_RENAME, DLG_MKDIR, DLG_MKFILE, DLG_DELETE, DLG_OVERWRITE, DLG_INFO };

typedef struct
{
    char name[P];
    int is_dir;
    int selected;
    long long size;
} entry_t;

static nk_harp_t *nh;
static entry_t *items;
static int count, cap, cursor = -1, anchor = -1;
static char cwd[P] = "/";
static char location[P] = "/";
static char status[192];
static char field[P];
static int mode = MODE_BROWSE;
static int dialog = DLG_NONE;
static int show_hidden, editing, done, exit_code = 1, follow_cursor, focus_field;
static char (*clip)[P];
static int clip_count, clip_cut;
static char target[P];
static const char *opt_title = "Shelf";
static const char *opt_filter = "";
static const char *opt_text = "";
static const char *opt_out = NULL;
static int last_click = -1;
static long long last_click_ms;
static char history[HISTORY][P];
static int history_len, history_pos;
static char query[P];
static int sort_by;
static char **pending;
static int pending_head, pending_count, pending_cap;
static DIR *scan_dir;
static char scan_path[P];
static int scanning, found;
static const char *sort_names[] = {"Sort: name", "Sort: size", "Sort: type"};

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status, sizeof(status), fmt, ap);
    va_end(ap);
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int join(char *out, const char *dir, const char *name)
{
    int n = name[0] == '/' ? snprintf(out, P, "%s", name)
                           : snprintf(out, P, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
    if (n >= P)
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static const char *base_name(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static void parent_of(char *out, const char *path)
{
    snprintf(out, P, "%s", path);
    char *s = strrchr(out, '/');
    if (s)
        s[s == out] = '\0';
}

static int exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int is_directory(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int valid_name(const char *n)
{
    return n[0] && !strchr(n, '/') && strcmp(n, ".") && strcmp(n, "..");
}

static int ends_with(const char *name, const char *ext, size_t len)
{
    size_t n = strlen(name);
    return n >= len && !strncasecmp(name + n - len, ext, len);
}

static int matches_filter(const char *name)
{
    const char *p = opt_filter;
    if (!*p)
        return 1;
    while (*p)
    {
        size_t len = strcspn(p, ";");
        if (len && ends_with(name, p, len))
            return 1;
        p += len;
        if (*p == ';')
            p++;
    }
    return 0;
}

static int compare(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir)
        return y->is_dir - x->is_dir;
    if (sort_by == 1 && x->size != y->size)
        return x->size < y->size ? 1 : -1;
    if (sort_by == 2)
    {
        const char *a_ext = strrchr(x->name, '.'), *b_ext = strrchr(y->name, '.');
        int by_ext = strcasecmp(a_ext ? a_ext : "", b_ext ? b_ext : "");
        if (by_ext)
            return by_ext;
    }
    return strcasecmp(x->name, y->name);
}

static int contains(const char *name, const char *part)
{
    size_t n = strlen(part);
    for (; *name; name++)
        if (!strncasecmp(name, part, n))
            return 1;
    return !n;
}

static int wanted(const char *name, int is_dir)
{
    if (!show_hidden && name[0] == '.')
        return 0;
    if (!contains(name, query))
        return 0;
    if (is_dir)
        return 1;
    if (mode == MODE_FOLDER)
        return 0;
    return (mode != MODE_OPEN && mode != MODE_SAVE) || matches_filter(name);
}

static int add_item(const char *name, int is_dir, long long size)
{
    if (count == cap)
    {
        int bigger = cap ? cap * 2 : 128;
        entry_t *grown = realloc(items, bigger * sizeof(*items));
        if (!grown)
            return -1;
        items = grown;
        cap = bigger;
    }
    entry_t *e = &items[count++];
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_dir = is_dir;
    e->selected = 0;
    e->size = size;
    return 0;
}

static void push_pending(const char *path)
{
    if (pending_count == pending_cap)
    {
        int bigger = pending_cap ? pending_cap * 2 : 64;
        char **grown = realloc(pending, bigger * sizeof(*pending));
        if (!grown)
            return;
        pending = grown;
        pending_cap = bigger;
    }
    char *copy = strdup(path);
    if (copy)
        pending[pending_count++] = copy;
}

static void stop_scan(void)
{
    if (scan_dir)
        closedir(scan_dir);
    scan_dir = NULL;
    while (pending_head < pending_count)
        free(pending[pending_head++]);
    pending_head = pending_count = 0;
    scanning = 0;
}

static int scan_step(void)
{
    if (!scanning || dialog)
        return 0;
    long long until = now_ms() + SCAN_MS;
    int before = count;
    do
    {
        if (!scan_dir)
        {
            if (pending_head == pending_count || found >= MAX_RESULTS)
            {
                int limited = found >= MAX_RESULTS;
                stop_scan();
                say("%d item%s, search %s", count, count == 1 ? "" : "s", limited ? "limit reached" : "complete");
                return 1;
            }
            snprintf(scan_path, sizeof(scan_path), "%s", pending[pending_head]);
            free(pending[pending_head++]);
            scan_dir = opendir(scan_path);
            continue;
        }
        struct dirent *de = readdir(scan_dir);
        if (!de)
        {
            closedir(scan_dir);
            scan_dir = NULL;
            continue;
        }
        char full[P];
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") || join(full, scan_path, de->d_name))
            continue;
        if (!show_hidden && de->d_name[0] == '.')
            continue;
        int is_dir = de->d_type == DT_DIR;
        if (is_dir)
            push_pending(full);
        if (strcmp(scan_path, cwd) && wanted(de->d_name, is_dir))
        {
            struct stat st;
            long long size = !is_dir && !stat(full, &st) ? (long long)st.st_size : 0;
            if (!add_item(full, is_dir, size))
                found++;
        }
    } while (now_ms() < until);
    if (count == before)
        return 0;
    say("%d item%s, searching...", count, count == 1 ? "" : "s");
    return 1;
}

static int load_dir(const char *path)
{
    char next[P], full[P];
    snprintf(next, sizeof(next), "%s", path);
    DIR *d = opendir(next);
    if (!d)
    {
        say("Cannot open %s", next);
        return -1;
    }
    stop_scan();
    snprintf(cwd, sizeof(cwd), "%s", next);
    snprintf(location, sizeof(location), "%s", next);
    count = 0;
    cursor = anchor = last_click = -1;
    struct dirent *de;
    while ((de = readdir(d)))
    {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") || join(full, cwd, de->d_name))
            continue;
        struct stat st;
        int ok = stat(full, &st) == 0;
        int dirflag = ok && S_ISDIR(st.st_mode);
        if (wanted(de->d_name, dirflag) && add_item(de->d_name, dirflag, ok ? (long long)st.st_size : 0))
            break;
    }
    closedir(d);
    qsort(items, count, sizeof(*items), compare);
    say("%d item%s%s", count, count == 1 ? "" : "s", query[0] ? ", searching..." : "");
    if (query[0])
    {
        found = 0;
        scanning = 1;
        push_pending("/");
    }
    follow_cursor = 1;
    return 0;
}

static void reload(void)
{
    char keep[192];
    snprintf(keep, sizeof(keep), "%s", status);
    load_dir(cwd);
    if (keep[0])
        say("%s", keep);
}

static void navigate(const char *path)
{
    char from[P];
    snprintf(from, sizeof(from), "%s", cwd);
    query[0] = '\0';
    if (load_dir(path) || !strcmp(from, cwd))
        return;
    if (history_len)
        history_len = history_pos + 1;
    else
        snprintf(history[history_len++], P, "%s", from);
    if (history_len == HISTORY)
        memmove(history[0], history[1], (size_t)(--history_len) * P);
    snprintf(history[history_len], P, "%s", cwd);
    history_pos = history_len++;
}

static void travel(int step)
{
    int next = history_pos + step;
    if (next < 0 || next >= history_len)
        return;
    query[0] = '\0';
    if (!load_dir(history[next]))
        history_pos = next;
}

static void go_up(void)
{
    char parent[P];
    snprintf(parent, sizeof(parent), "%s", cwd);
    char *s = strrchr(parent, '/');
    if (!s)
        return;
    if (s == parent)
        s[1] = '\0';
    else
        *s = '\0';
    navigate(parent);
}

static int selection_count(void)
{
    int n = 0;
    for (int i = 0; i < count; i++)
        n += items[i].selected;
    return n;
}

static void select_only(int i)
{
    for (int k = 0; k < count; k++)
        items[k].selected = k == i;
    cursor = anchor = i;
}

static int copy_file(const char *src, const char *dst)
{
    static char buf[65536];
    FILE *in = fopen(src, "rb");
    if (!in)
        return -1;
    FILE *out = fopen(dst, "wb");
    if (!out)
    {
        fclose(in);
        return -1;
    }
    size_t n;
    int rc = 0;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n)
        {
            rc = -1;
            break;
        }
    if (ferror(in))
        rc = -1;
    fclose(in);
    if (fclose(out))
        rc = -1;
    if (rc)
        unlink(dst);
    return rc;
}

static int walk(const char *src, const char *dst, int depth)
{
    int dir = is_directory(src);
    if (!dir)
        return dst ? copy_file(src, dst) : unlink(src);
    if (depth > 32 || (dst && mkdir(dst, 0755)))
        return -1;
    char (*names)[256] = NULL;
    int n = 0, room = 0, rc = 0;
    DIR *d = opendir(src);
    if (!d)
        return -1;
    struct dirent *de;
    while ((de = readdir(d)))
    {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        if (n == room)
        {
            room = room ? room * 2 : 32;
            void *grown = realloc(names, room * sizeof(*names));
            if (!grown)
            {
                rc = -1;
                break;
            }
            names = grown;
        }
        snprintf(names[n++], 256, "%s", de->d_name);
    }
    closedir(d);
    for (int i = 0; i < n && !rc; i++)
    {
        char a[P], b[P];
        if (join(a, src, names[i]) || (dst && join(b, dst, names[i])))
            rc = -1;
        else
            rc = walk(a, dst ? b : NULL, depth + 1);
    }
    free(names);
    if (!rc && !dst)
        rc = rmdir(src);
    return rc;
}

static int inside(const char *parent, const char *child)
{
    size_t n = strlen(parent);
    return !strncasecmp(parent, child, n) && (child[n] == '/' || child[n] == '\0');
}

static int free_name(char *out, const char *dir, const char *name, int is_dir)
{
    if (join(out, dir, name))
        return -1;
    const char *dot = is_dir ? NULL : strrchr(name, '.');
    int stem = dot && dot != name ? (int)(dot - name) : (int)strlen(name);
    for (int i = 1; exists(out) && i < 1000; i++)
    {
        char alt[256];
        if (snprintf(alt, sizeof(alt), "%.*s copy %d%s", stem, name, i, name + stem) >= (int)sizeof(alt) || join(out, dir, alt))
            return -1;
    }
    return exists(out) ? -1 : 0;
}

static void clip_set(int cut)
{
    int n = selection_count();
    if (!n)
        return;
    void *grown = realloc(clip, n * sizeof(*clip));
    if (!grown)
        return;
    clip = grown;
    clip_count = 0;
    clip_cut = cut;
    for (int i = 0; i < count; i++)
        if (items[i].selected && !join(clip[clip_count], cwd, items[i].name))
            clip_count++;
    say("%s %d item%s", cut ? "Cut" : "Copied", clip_count, clip_count == 1 ? "" : "s");
}

static void paste(void)
{
    int ok = 0, failed = 0;
    for (int i = 0; i < clip_count; i++)
    {
        const char *src = clip[i];
        char dst[P];
        int dir = is_directory(src);
        if (!exists(src) || (dir && inside(src, cwd)))
        {
            failed++;
            continue;
        }
        if (clip_cut && !join(dst, cwd, base_name(src)) && !strcasecmp(src, dst))
            continue;
        if (free_name(dst, cwd, base_name(src), dir))
        {
            failed++;
            continue;
        }
        int rc;
        if (!clip_cut)
            rc = walk(src, dst, 0);
        else if ((rc = rename(src, dst)) && errno == EXDEV && !(rc = walk(src, dst, 0)))
            rc = walk(src, NULL, 0);
        rc ? failed++ : ok++;
    }
    if (clip_cut && !failed)
        clip_count = 0;
    if (failed)
        say("Pasted %d, failed %d", ok, failed);
    else
        say("Pasted %d item%s", ok, ok == 1 ? "" : "s");
    reload();
}

static void duplicate(void)
{
    int ok = 0, failed = 0;
    for (int i = 0; i < count; i++)
    {
        char src[P], dst[P], dir[P];
        if (!items[i].selected)
            continue;
        int bad = join(src, cwd, items[i].name);
        if (!bad)
            parent_of(dir, src);
        if (bad || free_name(dst, dir, base_name(src), items[i].is_dir) || walk(src, dst, 0))
            failed++;
        else
            ok++;
    }
    if (!ok && !failed)
        return;
    if (failed)
        say("Duplicated %d, failed %d", ok, failed);
    else
        say("Duplicated %d", ok);
    reload();
}

static long long tree_size(const char *path, int depth)
{
    struct stat st;
    if (stat(path, &st))
        return 0;
    if (!S_ISDIR(st.st_mode))
        return (long long)st.st_size;
    DIR *d = depth < 8 ? opendir(path) : NULL;
    if (!d)
        return 0;
    long long total = 0;
    struct dirent *de;
    char child[P];
    while ((de = readdir(d)))
        if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..") && !join(child, path, de->d_name))
            total += tree_size(child, depth + 1);
    closedir(d);
    return total;
}

static long long info_size;

static void finish(const char *result)
{
    if (opt_out)
    {
        FILE *f = fopen(opt_out, "w");
        if (!f)
        {
            say("Cannot return result");
            return;
        }
        fputs(result, f);
        fclose(f);
    }
    else
        puts(result);
    exit_code = 0;
    done = 1;
}

static void launch(const char *path)
{
    unsigned char magic[4] = {0};
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        say("Cannot read %s", base_name(path));
        return;
    }
    size_t got = fread(magic, 1, 4, f);
    fclose(f);
    static const struct
    {
        const char *ext, *app, *flag;
    } types[] = {
        {".png", "/bin/glance"}, {".jpg", "/bin/glance"}, {".jpeg", "/bin/glance"}, {".bmp", "/bin/glance"},
        {".gif", "/bin/glance"}, {".tga", "/bin/glance"}, {".psd", "/bin/glance"}, {".hdr", "/bin/glance"},
        {".pic", "/bin/glance"}, {".pnm", "/bin/glance"}, {".ppm", "/bin/glance"}, {".pgm", "/bin/glance"},
        {".cw", "/bin/classicube"}, {".lvl", "/bin/classicube"}, {".mine", "/bin/classicube"},
        {".fcm", "/bin/classicube"}, {".mclevel", "/bin/classicube"},
        {".html", "/bin/netsurf"}, {".htm", "/bin/netsurf"}, {".xhtml", "/bin/netsurf"},
        {".xht", "/bin/netsurf"}, {".shtml", "/bin/netsurf"}, {".svg", "/bin/netsurf"},
        {".wad", "/bin/doom", "-iwad"}};
    char url[P + 8];
    const char *app = "/bin/typer", *flag = NULL;
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
        if (ends_with(path, types[i].ext, strlen(types[i].ext)))
        {
            app = types[i].app;
            flag = types[i].flag;
        }
    char *argv[] = {(char *)app, (char *)(flag ? flag : path), flag ? (char *)path : NULL, NULL};
    if (!strcmp(app, "/bin/netsurf"))
    {
        snprintf(url, sizeof(url), "file://%s", path);
        argv[1] = url;
    }
    if (got == 4 && !memcmp(magic, "\177ELF", 4))
    {
        argv[0] = (char *)path;
        argv[1] = NULL;
    }
    if (zen_spawn(argv[0], argv) <= 0)
        say("Could not open %s", base_name(path));
    else
        say("Opened %s", base_name(path));
}

static void accept_save(void)
{
    char name[P], path[P];
    snprintf(name, sizeof(name), "%s", field);
    if (!valid_name(name))
    {
        say("Enter a valid file name");
        return;
    }
    if (*opt_filter && !matches_filter(name))
    {
        size_t used = strlen(name);
        snprintf(name + used, sizeof(name) - used, "%.*s", (int)strcspn(opt_filter, ";"), opt_filter);
    }
    if (join(path, cwd, name) || is_directory(path))
    {
        say("That name cannot be used");
        return;
    }
    if (exists(path))
    {
        snprintf(target, sizeof(target), "%s", path);
        dialog = DLG_OVERWRITE;
        return;
    }
    finish(path);
}

static void activate(int i)
{
    char path[P];
    if (i < 0 || i >= count || join(path, cwd, items[i].name))
        return;
    if (items[i].is_dir)
        navigate(path);
    else if (mode == MODE_OPEN)
        finish(path);
    else if (mode == MODE_SAVE)
    {
        char dir[P];
        parent_of(dir, path);
        snprintf(field, sizeof(field), "%s", base_name(path));
        if (strcmp(dir, cwd))
            navigate(dir);
        accept_save();
    }
    else if (mode == MODE_BROWSE)
        launch(path);
}

static void accept_picker(void)
{
    char path[P];
    if (mode == MODE_SAVE)
        accept_save();
    else if (mode == MODE_FOLDER)
    {
        if (cursor >= 0 && items[cursor].selected && !join(path, cwd, items[cursor].name))
            finish(path);
        else
            finish(cwd);
    }
    else if (cursor >= 0 && items[cursor].selected)
        activate(cursor);
    else
        say("Select a file first");
}

static void begin(int kind)
{
    int n = selection_count();
    if ((kind == DLG_RENAME || kind == DLG_INFO) && n != 1)
    {
        say("Select exactly one item");
        return;
    }
    if (kind == DLG_DELETE && !n)
        return;
    field[0] = '\0';
    for (int i = 0; i < count; i++)
        if (items[i].selected)
        {
            join(target, cwd, items[i].name);
            if (kind == DLG_RENAME)
                snprintf(field, sizeof(field), "%s", base_name(items[i].name));
            break;
        }
    if (kind == DLG_INFO)
        info_size = tree_size(target, 0);
    dialog = kind;
    focus_field = kind <= DLG_MKFILE;
}

static void commit_dialog(void)
{
    char path[P];
    int kind = dialog;
    if (kind == DLG_OVERWRITE)
    {
        dialog = DLG_NONE;
        finish(target);
        return;
    }
    if (kind == DLG_INFO)
    {
        dialog = DLG_NONE;
        return;
    }
    if (kind == DLG_DELETE)
    {
        int failed = 0;
        for (int i = 0; i < count; i++)
            if (items[i].selected && (join(path, cwd, items[i].name) || walk(path, NULL, 0)))
                failed++;
        say(failed ? "Failed to delete %d" : "Deleted", failed);
    }
    else
    {
        char dir[P];
        if (kind == DLG_RENAME)
            parent_of(dir, target);
        else
            snprintf(dir, sizeof(dir), "%s", cwd);
        if (!valid_name(field) || join(path, dir, field))
        {
            say("Invalid name");
            return;
        }
        if (exists(path) && !(kind == DLG_RENAME && !strcasecmp(path, target)))
        {
            say("%s already exists", field);
            return;
        }
        int rc = 0;
        if (kind == DLG_RENAME)
            rc = strcmp(path, target) ? rename(target, path) : 0;
        else if (kind == DLG_MKDIR)
            rc = mkdir(path, 0755);
        else
        {
            FILE *f = fopen(path, "w");
            rc = !f || fclose(f);
        }
        say(rc ? "Operation failed" : "Done");
    }
    dialog = DLG_NONE;
    reload();
}

static void move_cursor(int step, int extend)
{
    if (!count)
        return;
    int i = cursor < 0 ? 0 : cursor + step;
    i = i < 0 ? 0 : i >= count ? count - 1 : i;
    if (extend && (mode == MODE_BROWSE) && anchor >= 0)
    {
        for (int k = 0; k < count; k++)
            items[k].selected = (k - anchor) * (k - i) <= 0;
        cursor = i;
    }
    else
        select_only(i);
    if (mode == MODE_SAVE && !items[i].is_dir)
        snprintf(field, sizeof(field), "%s", base_name(items[i].name));
    follow_cursor = 1;
}

static uint32_t mods;

static void shortcut(const harp_event_t *ev)
{
    int ctrl = mods & HARP_MOD_CTRL;
    int simple = mode >= MODE_MESSAGE;
    if (ev->code == KEY_ESC)
    {
        if (dialog)
            dialog = DLG_NONE;
        else if (mode != MODE_BROWSE)
            done = 1;
        else
            for (int i = 0; i < count; i++)
                items[i].selected = 0;
        return;
    }
    if (simple || dialog || editing)
        return;
    if (ev->code == KEY_UP)
        move_cursor(-1, mods & HARP_MOD_SHIFT);
    else if (ev->code == KEY_DOWN)
        move_cursor(1, mods & HARP_MOD_SHIFT);
    else if (ev->code == KEY_ENTER)
        mode == MODE_BROWSE ? activate(cursor) : accept_picker();
    else if (ev->code == KEY_BACKSPACE)
        go_up();
    else if (ctrl && ev->code == KEY_H)
    {
        show_hidden = !show_hidden;
        reload();
    }
    else if (ctrl && ev->code == KEY_N)
        begin(DLG_MKDIR);
    else if (mode != MODE_BROWSE)
        return;
    else if (ctrl && ev->code == KEY_C)
        clip_set(0);
    else if (ctrl && ev->code == KEY_X)
        clip_set(1);
    else if (ctrl && ev->code == KEY_U)
        duplicate();
    else if (ctrl && ev->code == KEY_V)
        paste();
    else if (ctrl && ev->code == KEY_R)
        begin(DLG_RENAME);
    else if (ctrl && ev->code == KEY_D)
        begin(DLG_DELETE);
    else if (ctrl && ev->code == KEY_A)
        for (int i = 0; i < count; i++)
            items[i].selected = 1;
}

static void feed(void)
{
    static harp_event_t keys[32];
    int nkeys = 0;
    harp_event_t ev;
    nk_input_begin(&nh->ctx);
    nh->had_event = 0;
    while (harp_poll_event(nh->win, &ev))
    {
        nh->had_event = 1;
        if (ev.type == HARP_EVENT_CLOSE_REQ)
            nh->close_req = 1;
        else if (ev.type == HARP_EVENT_BLUR)
            mods = 0;
        else if (ev.type == HARP_EVENT_MOUSE_MOVE)
            nk_input_motion(&nh->ctx, ev.x, ev.y);
        else if (ev.type == HARP_EVENT_MOUSE_WHEEL)
            nk_input_scroll(&nh->ctx, nk_vec2(0.0f, (float)ev.value));
        else if (ev.type == HARP_EVENT_MOUSE_BUTTON)
        {
            mods = ev.modifiers;
            int b = ev.code == BTN_RIGHT ? NK_BUTTON_RIGHT : ev.code == BTN_MIDDLE ? NK_BUTTON_MIDDLE : NK_BUTTON_LEFT;
            nk_input_button(&nh->ctx, b, ev.x, ev.y, ev.value != 0);
        }
        else if (ev.type == HARP_EVENT_KEY)
        {
            mods = ev.modifiers;
            if (!ev.value)
                continue;
            if (ev.code == KEY_BACKSPACE)
                nk_input_key(&nh->ctx, NK_KEY_BACKSPACE, 1);
            else if (ev.code == KEY_ENTER)
                nk_input_key(&nh->ctx, NK_KEY_ENTER, 1);
            else if (ev.code == KEY_LEFT)
                nk_input_key(&nh->ctx, NK_KEY_LEFT, 1);
            else if (ev.code == KEY_RIGHT)
                nk_input_key(&nh->ctx, NK_KEY_RIGHT, 1);
            else if (!(mods & HARP_MOD_CTRL) && ev.key >= 0x20 && ev.key < 0x7F)
                nk_input_char(&nh->ctx, (char)ev.key);
            if (nkeys < 32)
                keys[nkeys++] = ev;
        }
    }
    nk_input_end(&nh->ctx);
    for (int i = 0; i < nkeys; i++)
        shortcut(&keys[i]);
    if (!nh->had_event)
    {
        struct timespec idle = {0, 8000000};
        nanosleep(&idle, NULL);
    }
}

static int text_field(char *buf)
{
    int len = (int)strlen(buf);
    if (focus_field && buf == field)
    {
        nk_edit_focus(&nh->ctx, 0);
        nh->ctx.current->edit.cursor = len;
        focus_field = 0;
    }
    nk_flags f = nk_edit_string(&nh->ctx, NK_EDIT_FIELD | NK_EDIT_SIG_ENTER, buf, &len, P - 1, nk_filter_default);
    buf[len] = '\0';
    if (f & NK_EDIT_ACTIVE)
        editing = 1;
    return (f & NK_EDIT_COMMITED) != 0;
}

static void size_text(char *out, size_t n, long long v)
{
    if (v < 1024)
        snprintf(out, n, "%lld B", v);
    else if (v < 1024 * 1024)
        snprintf(out, n, "%lld KB", v / 1024);
    else
        snprintf(out, n, "%lld.%lld MB", v >> 20, (v % (1 << 20)) * 10 >> 20);
}

static void click_row(int i)
{
    long long now = now_ms();
    int twice = last_click == i && now - last_click_ms < 400;
    last_click = i;
    last_click_ms = now;
    if (mode == MODE_BROWSE && (mods & HARP_MOD_CTRL))
    {
        items[i].selected = !items[i].selected;
        cursor = anchor = i;
        return;
    }
    if (mode == MODE_BROWSE && (mods & HARP_MOD_SHIFT) && anchor >= 0)
    {
        for (int k = 0; k < count; k++)
            items[k].selected = (k - anchor) * (k - i) <= 0;
        cursor = i;
        return;
    }
    select_only(i);
    if (mode == MODE_SAVE && !items[i].is_dir)
        snprintf(field, sizeof(field), "%s", base_name(items[i].name));
    if (twice)
    {
        last_click = -1;
        activate(i);
    }
}

static int menu_item(const char *icon, const char *label)
{
    return zicon_nk_contextual_item(&nh->ctx, icon, ZICON_NK_SMALL, label, NK_TEXT_LEFT);
}

static const char *file_icon(const char *name, int is_dir)
{
    static const struct
    {
        const char *ext;
        const char *icon;
    } map[] = {
        {"txt", "file-text"}, {"md", "file-text"}, {"log", "file-text"}, {"cfg", "file-text"},
        {"conf", "file-text"}, {"ini", "file-text"}, {"run", "file-text"}, {"json", "file-text"},
        {"c", "code"}, {"h", "code"}, {"asm", "code"}, {"lua", "code"}, {"py", "code"},
        {"sh", "code"}, {"js", "code"}, {"css", "code"}, {"html", "code"},
        {"png", "image"}, {"jpg", "image"}, {"jpeg", "image"}, {"bmp", "image"},
        {"tga", "image"}, {"gif", "image"}, {"svg", "image"},
        {"wav", "file-music"}, {"mp3", "file-music"}, {"ogg", "file-music"},
        {"flac", "file-music"}, {"mid", "file-music"},
        {"mp4", "film"}, {"mkv", "film"}, {"avi", "film"},
        {"zip", "archive"}, {"tar", "archive"}, {"gz", "archive"}, {"xz", "archive"}, {"7z", "archive"},
        {"elf", "cube"}, {"bin", "cube"}, {"so", "cube"}, {"exe", "cube"},
        {"ttf", "type"}, {"otf", "type"}, {"vhd", "database"}, {"iso", "database"},
        {"img", "database"}, {"pdf", "book"},
    };
    if (is_dir)
        return "folder";
    const char *dot = strrchr(base_name(name), '.');
    if (!dot || !dot[1])
        return "file";
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (!strcasecmp(dot + 1, map[i].ext))
            return map[i].icon;
    return "file";
}

static void draw_list(float height)
{
    struct nk_context *c = &nh->ctx;
    struct nk_rect area = nk_widget_bounds(c);
    if (mode == MODE_BROWSE && nk_input_is_mouse_click_in_rect(&c->input, NK_BUTTON_RIGHT, area))
    {
        nk_uint sx = 0, sy = 0;
        nk_group_get_scroll(c, "files", &sx, &sy);
        int i = (int)((c->input.mouse.pos.y - area.y - c->style.window.group_padding.y + sy) / (ROW_H + c->style.window.spacing.y));
        if (i >= 0 && i < count && !items[i].selected)
            select_only(i);
        nh->force_redraw = 1;
    }
    if (mode == MODE_BROWSE && nk_contextual_begin(c, 0, nk_vec2(160, 300), area))
    {
        nk_layout_row_dynamic(c, 24, 1);
        if (menu_item("folder-open", "Open"))
            activate(cursor);
        if (menu_item("copy", "Copy"))
            clip_set(0);
        if (menu_item("scissors", "Cut"))
            clip_set(1);
        if (menu_item("clipboard", "Paste"))
            paste();
        if (menu_item("pencil", "Rename"))
            begin(DLG_RENAME);
        if (menu_item("trash", "Delete"))
            begin(DLG_DELETE);
        if (menu_item("folder-plus", "New folder"))
            begin(DLG_MKDIR);
        if (menu_item("file-plus", "New file"))
            begin(DLG_MKFILE);
        if (menu_item("info", "Properties"))
            begin(DLG_INFO);
        nk_contextual_end(c);
    }
    if (follow_cursor)
    {
        nk_uint sx = 0, sy = 0;
        nk_group_get_scroll(c, "files", &sx, &sy);
        int step = ROW_H + (int)c->style.window.spacing.y;
        int top = cursor < 0 ? 0 : cursor * step;
        int view = (int)height - 20;
        if (cursor < 0)
            sy = 0;
        else if (top < (int)sy)
            sy = top;
        else if (top + step > (int)sy + view)
            sy = top + step - view;
        nk_group_set_scroll(c, "files", sx, sy);
        follow_cursor = 0;
        nh->force_redraw = 1;
    }
    if (!nk_group_begin(c, "files", NK_WINDOW_BORDER))
        return;
    int clicked = -1;
    for (int i = 0; i < count; i++)
    {
        char label[P + 2], size[32] = "folder";
        if (items[i].name[0] == '/')
        {
            char dir[P];
            parent_of(dir, items[i].name);
            snprintf(label, sizeof(label), "%s%s  -  %.*s", base_name(items[i].name), items[i].is_dir ? "/" : "", P / 2, dir);
        }
        else
            snprintf(label, sizeof(label), "%s%s", items[i].name, items[i].is_dir ? "/" : "");
        if (!items[i].is_dir)
            size_text(size, sizeof(size), items[i].size);
        nk_layout_row_begin(c, NK_DYNAMIC, ROW_H, 2);
        nk_layout_row_push(c, 0.80f);
        nk_bool sel = items[i].selected;
        if (zicon_nk_selectable(c, file_icon(items[i].name, items[i].is_dir), ZICON_NK_SMALL, label, NK_TEXT_LEFT, &sel))
            clicked = i;
        nk_layout_row_push(c, 0.18f);
        nk_label(c, size, NK_TEXT_RIGHT);
        nk_layout_row_end(c);
    }
    if (!count)
    {
        nk_layout_row_dynamic(c, ROW_H, 1);
        nk_label(c, "Nothing here", NK_TEXT_CENTERED);
    }
    nk_group_end(c);
    if (clicked >= 0)
        click_row(clicked);
}

static void draw_buttons(const char *yes, const char *no)
{
    struct nk_context *c = &nh->ctx;
    nk_layout_row_dynamic(c, 28, 4);
    nk_spacing(c, no ? 2 : 3);
    if (no && zicon_nk_button_label(c, "x", ZICON_NK_SMALL, no, NK_TEXT_CENTERED))
        dialog ? (void)(dialog = DLG_NONE) : (void)(done = 1);
    if (zicon_nk_button_label(c, !strcmp(yes, "Delete") ? "trash" : "check", ZICON_NK_SMALL, yes, NK_TEXT_CENTERED))
    {
        if (dialog)
            commit_dialog();
        else if (mode == MODE_INPUT)
            finish(field);
        else
            finish("ok");
    }
}

static void draw_dialog(void)
{
    struct nk_context *c = &nh->ctx;
    const char *titles[] = {"", "Rename", "New folder", "New file", "Delete permanently?", "Replace existing file?", "Properties"};
    const char *title_icons[] = {"", "pencil", "folder-plus", "file-plus", "trash", "alert-triangle", "info"};
    zicon_nk_label(c, title_icons[dialog], ZICON_NK_SMALL, titles[dialog], NK_TEXT_LEFT, nk_rgb(230, 232, 235));
    if (dialog <= DLG_MKFILE)
    {
        nk_layout_row_dynamic(c, 28, 1);
        if (text_field(field))
        {
            commit_dialog();
            return;
        }
        nk_layout_row_dynamic(c, 20, 1);
        nk_label(c, status, NK_TEXT_LEFT);
    }
    else if (dialog == DLG_DELETE)
    {
        char line[320];
        int n = selection_count();
        if (n == 1)
            snprintf(line, sizeof(line), "%s", base_name(target));
        else
            snprintf(line, sizeof(line), "%d items", n);
        nk_layout_row_dynamic(c, 22, 1);
        nk_label(c, line, NK_TEXT_LEFT);
    }
    else
    {
        struct stat st;
        nk_layout_row_dynamic(c, 22, 1);
        nk_label_wrap(c, target);
        if (dialog == DLG_INFO && !stat(target, &st))
        {
            char line[96], size[32];
            size_text(size, sizeof(size), info_size);
            snprintf(line, sizeof(line), "%s, %s", S_ISDIR(st.st_mode) ? "Folder" : "File", size);
            nk_label(c, line, NK_TEXT_LEFT);
            time_t t = st.st_mtime;
            struct tm *tm = localtime(&t);
            if (t && tm && strftime(line, sizeof(line), "Modified %Y-%m-%d %H:%M", tm))
                nk_label(c, line, NK_TEXT_LEFT);
        }
    }
    draw_buttons(dialog == DLG_DELETE ? "Delete" : dialog == DLG_OVERWRITE ? "Replace" : "OK",
                 dialog == DLG_INFO ? NULL : "Cancel");
}

static void draw_simple(void)
{
    struct nk_context *c = &nh->ctx;
    nk_layout_row_dynamic(c, mode == MODE_INPUT ? 40 : 90, 1);
    nk_label_wrap(c, opt_text);
    if (mode == MODE_INPUT)
    {
        nk_layout_row_dynamic(c, 28, 1);
        if (text_field(field))
            finish(field);
    }
    draw_buttons(mode == MODE_CONFIRM ? "Yes" : "OK",
                 mode == MODE_MESSAGE ? NULL : mode == MODE_CONFIRM ? "No" : "Cancel");
}

static int side_button(const char *icon, const char *label)
{
    return zicon_nk_button_tip(&nh->ctx, icon, ZICON_NK_SMALL, label);
}

static void draw_sidebar(void)
{
    struct nk_context *c = &nh->ctx;
    if (!nk_group_begin(c, "side", 0))
        return;
    nk_layout_row_dynamic(c, 26, 1);
    if (mode == MODE_BROWSE)
    {
        if (side_button("folder-open", "Open"))
            activate(cursor);
        if (side_button("copy", "Copy"))
            clip_set(0);
        if (side_button("scissors", "Cut"))
            clip_set(1);
        if (side_button("clipboard", "Paste"))
            paste();
        if (side_button("plus-square", "Duplicate"))
            duplicate();
        if (side_button("pencil", "Rename"))
            begin(DLG_RENAME);
        if (side_button("trash", "Delete"))
            begin(DLG_DELETE);
        if (side_button("checkbox", "Select all"))
            for (int i = 0; i < count; i++)
                items[i].selected = 1;
        if (side_button("info", "Properties"))
            begin(DLG_INFO);
        if (side_button("file-plus", "New file"))
            begin(DLG_MKFILE);
    }
    if (side_button("folder-plus", "New folder"))
        begin(DLG_MKDIR);
    if (side_button(show_hidden ? "eye-off" : "eye", show_hidden ? "Hide dotfiles" : "Show hidden"))
    {
        show_hidden = !show_hidden;
        reload();
    }
    if (side_button("filter", sort_names[sort_by]))
    {
        sort_by = (sort_by + 1) % 3;
        reload();
    }
    if (side_button("refresh", "Refresh"))
        reload();
    nk_group_end(c);
}

static void draw_browser(int h)
{
    struct nk_context *c = &nh->ctx;
    nk_layout_row_begin(c, NK_STATIC, 26, 7);
    nk_layout_row_push(c, 30);
    if (zicon_nk_button_tip(c, "arrow-left", ZICON_NK_SMALL, "Back"))
        travel(-1);
    nk_layout_row_push(c, 30);
    if (zicon_nk_button_tip(c, "arrow-right", ZICON_NK_SMALL, "Forward"))
        travel(1);
    nk_layout_row_push(c, 30);
    if (zicon_nk_button_tip(c, "arrow-up", ZICON_NK_SMALL, "Up one folder"))
        go_up();
    nk_layout_row_push(c, nh->win->w - 30 - 30 - 30 - 30 - 24 - 160 - 60);
    int go = text_field(location);
    nk_layout_row_push(c, 30);
    if (zicon_nk_button_tip(c, "arrow-right-circle", ZICON_NK_SMALL, "Go") || go)
    {
        char wanted[P];
        snprintf(wanted, sizeof(wanted), "%s", location);
        if (wanted[0] == '/')
            navigate(wanted);
        else
            say("Use an absolute path");
    }
    nk_layout_row_push(c, 24);
    zicon_nk_icon(c, "search", ZICON_NK_SMALL, nk_rgb(140, 145, 153));
    nk_layout_row_push(c, 160);
    char before[P];
    snprintf(before, sizeof(before), "%s", query);
    text_field(query);
    if (strcmp(before, query))
    {
        char typed[P];
        snprintf(typed, sizeof(typed), "%s", location);
        load_dir(cwd);
        snprintf(location, sizeof(location), "%s", typed);
    }
    nk_layout_row_end(c);

    int height = h - (mode == MODE_BROWSE ? 74 : mode == MODE_SAVE ? 118 : 84);
    nk_layout_row_begin(c, NK_STATIC, height, 2);
    nk_layout_row_push(c, SIDE_W);
    draw_sidebar();
    nk_layout_row_push(c, nh->win->w - SIDE_W - 24);
    draw_list(height);
    nk_layout_row_end(c);

    if (mode == MODE_BROWSE)
    {
        nk_layout_row_dynamic(c, 18, 1);
        nk_label(c, status, NK_TEXT_LEFT);
        return;
    }
    if (mode == MODE_SAVE)
    {
        nk_layout_row_dynamic(c, 28, 1);
        if (text_field(field))
            accept_save();
    }
    nk_layout_row_begin(c, NK_STATIC, 28, 3);
    nk_layout_row_push(c, nh->win->w - 100 - 100 - 34);
    nk_label(c, status, NK_TEXT_LEFT);
    nk_layout_row_push(c, 100);
    if (zicon_nk_button_label(c, "x", ZICON_NK_SMALL, "Cancel", NK_TEXT_CENTERED))
        done = 1;
    nk_layout_row_push(c, 100);
    if (zicon_nk_button_label(c, mode == MODE_SAVE ? "floppy-disk" : mode == MODE_FOLDER ? "check" : "folder-open", ZICON_NK_SMALL,
                              mode == MODE_SAVE ? "Save" : mode == MODE_FOLDER ? "Choose" : "Open", NK_TEXT_CENTERED))
        accept_picker();
    nk_layout_row_end(c);
}

int main(int argc, char **argv)
{
    const char *flags[] = {"", "--open", "--save", "--folder", "--message", "--confirm", "--input"};
    const char *start = "/";
    const char *title = NULL;
    for (int i = 1; i < argc; i++)
    {
        int m = 0;
        for (int k = 1; k < 7; k++)
            if (!strcmp(argv[i], flags[k]))
                m = k;
        if (m)
            mode = m;
        else if (argv[i][0] != '-')
            start = argv[i];
        else if (i + 1 < argc)
        {
            const char *key = argv[i], *val = argv[++i];
            if (!strcmp(key, "--title"))
                title = val;
            else if (!strcmp(key, "--dir"))
                start = val;
            else if (!strcmp(key, "--filter"))
                opt_filter = val;
            else if (!strcmp(key, "--name"))
                snprintf(field, sizeof(field), "%s", val);
            else if (!strcmp(key, "--text"))
                opt_text = val;
            else if (!strcmp(key, "--out"))
                opt_out = val;
        }
    }
    const char *defaults[] = {"Shelf", "Open file", "Save file", "Choose folder", "Message", "Confirm", "Input"};
    opt_title = title ? title : defaults[mode];

    if (!harp_online())
    {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return 1;
    }
    int simple = mode >= MODE_MESSAGE;
    int w = simple ? 420 : WIN_W, h = simple ? 200 : WIN_H;
    focus_field = mode == MODE_INPUT;
    nh = nk_harp_init(opt_title, 60, 40, w, h, "/lib/fonts/default.ttf");
    if (!nh)
        return 1;
    if (!simple)
        nk_harp_set_resizable(nh, 560, 380);
    if (!simple && load_dir(start))
        load_dir("/");

    int settle = 2;
    while (!nh->close_req && !done)
    {
        feed();
        int was = dialog;
        char shown[P];
        snprintf(shown, sizeof(shown), "%s", cwd);
        int had = nh->had_event;
        editing = 0;
        static int last_dialog;
        int closed = last_dialog && !dialog;
        last_dialog = dialog;
        if (nk_begin(&nh->ctx, opt_title, nk_rect(0, 0, nh->win->w, nh->win->h), NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR))
        {
            if (closed)
                nk_edit_unfocus(&nh->ctx);
            if (dialog)
                draw_dialog();
            else if (simple)
                draw_simple();
            else
                draw_browser(nh->win->h);
        }
        nk_end(&nh->ctx);
        nk_harp_render(nh);
        nk_harp_flush(nh);
        if (scan_step() || had || was != dialog || strcmp(shown, cwd))
            settle = 2;
        if (settle > 0)
        {
            nh->force_redraw = 1;
            settle--;
        }
    }
    nk_harp_free(nh);
    return exit_code;
}
