#include "zicon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(x) ((void)0)
#include "stb_image.h"

#define ZPK_MAGIC "ZICN"
#define ZPK_VERSION 1u
#define ZPK_MAX_ICONS 65536u
#define ZPK_FALLBACK "help-circle"

typedef struct {
    char magic[4];
    uint32_t version;
    uint32_t count;
    uint32_t index_off;
} zpk_header_t;

typedef struct {
    char name[32];
    uint8_t style;
    uint8_t size;
    uint16_t pad;
    uint32_t off;
    uint32_t len;
} __attribute__((packed)) zpk_entry_t;

typedef struct {
    const char *alias;
    const char *target;
} zicon_alias_t;

static const zicon_alias_t g_aliases[] = {
    {"audioctl", "volume"}, {"beep", "bell"}, {"busybox", "terminal"}, {"calc", "calculator"},
    {"cat", "file-text"}, {"cc", "code"}, {"classicube", "cube"}, {"console", "terminal"},
    {"counter", "plus-circle"}, {"cp", "copy"}, {"curl", "download"}, {"doom", "gamepad"},
    {"echo", "message-text"}, {"fibonacci", "bar-chart"}, {"figlet", "type"}, {"glance", "image"},
    {"harp", "window"}, {"hello", "smile"}, {"ink", "brush"}, {"install-zen", "package"},
    {"kill", "x-circle"}, {"kilo", "pencil"}, {"ls", "list"}, {"lua", "code"},
    {"mkdir", "folder-plus"}, {"mv", "folder-arrow-right"}, {"netsurf", "globe"}, {"nqm", "package"},
    {"ping", "signal"}, {"primes", "table"}, {"ps", "layers"}, {"pwd", "map-pin"},
    {"rename", "pencil"}, {"rm", "trash"}, {"rmdir", "folder-x"}, {"rv32ima", "devices"},
    {"sfx", "music"}, {"shelf", "folder"}, {"shell", "terminal"}, {"sleep", "hourglass"},
    {"smlrc", "code"}, {"stat", "info"}, {"sysinfo", "gauge"}, {"time", "stopwatch"},
    {"touch", "file-plus"}, {"typer", "type"}, {"uname", "info"}, {"vault", "archive"}, {"wc", "list-ordered"},
    {"wget", "download"}, {"yes", "check"}, {"zen", "sparkles"},

    {"folder-new", "folder-plus"}, {"directory", "folder"}, {"inode-directory", "folder"},
    {"folder-remote", "folder-arrow-right"}, {"document-open", "folder-open"},
    {"document-new", "file-plus"}, {"document-save", "floppy-disk"}, {"save", "floppy-disk"},
    {"document-save-as", "file-export"}, {"document-export", "file-export"},
    {"document-import", "file-import"}, {"document-print", "printer"}, {"print", "printer"},
    {"document-properties", "info"}, {"document-edit", "file-pencil"}, {"edit", "pencil"},
    {"text-x-generic", "file-text"}, {"text-plain", "file-text"}, {"text-x-script", "code"},
    {"text-x-source", "code"}, {"application-x-executable", "cube"}, {"executable", "cube"},
    {"audio-x-generic", "file-music"}, {"image-x-generic", "image"}, {"video-x-generic", "film"},
    {"application-x-archive", "archive"}, {"package-x-generic", "package"},
    {"application-octet-stream", "file"}, {"unknown", "help-circle"},
    {"x-office-document", "file-text"}, {"x-office-spreadsheet", "table"},
    {"x-office-presentation", "presentation"}, {"x-office-calendar", "calendar"},
    {"x-office-address-book", "address-book"},

    {"edit-copy", "copy"}, {"edit-cut", "scissors"}, {"cut", "scissors"}, {"edit-paste", "clipboard"},
    {"paste", "clipboard"}, {"edit-delete", "trash"}, {"delete", "trash"}, {"user-trash", "trash"},
    {"edit-undo", "undo"}, {"edit-redo", "redo"}, {"edit-find", "search"}, {"find", "search"},
    {"system-search", "search"}, {"edit-clear", "x-circle"}, {"view-refresh", "refresh"},
    {"reload", "refresh"}, {"go-previous", "arrow-left"}, {"back", "arrow-left"},
    {"go-next", "arrow-right"}, {"forward", "arrow-right"}, {"go-up", "arrow-up"}, {"up", "arrow-up"},
    {"go-down", "arrow-down"}, {"down", "arrow-down"}, {"go-home", "home"}, {"list-add", "plus"},
    {"add", "plus"}, {"new", "plus"}, {"list-remove", "minus"}, {"remove", "minus"},
    {"window-close", "x"}, {"close", "x"}, {"window-maximize", "maximize"},
    {"window-minimize", "minimize"}, {"window-new", "window"}, {"view-fullscreen", "maximize"},
    {"view-restore", "minimize"}, {"view-list", "list"}, {"view-grid", "grid"}, {"menu", "list"},
    {"open-menu", "list"}, {"view-sort-ascending", "chevron-up"},
    {"view-sort-descending", "chevron-down"}, {"pan-up", "chevron-up"}, {"pan-down", "chevron-down"},
    {"pan-start", "chevron-left"}, {"pan-end", "chevron-right"}, {"open", "folder-open"},
    {"properties", "info"}, {"process-working", "loader"}, {"emblem-readonly", "lock"},

    {"application-exit", "power"}, {"system-shutdown", "power"}, {"shutdown", "power"},
    {"system-reboot", "sync"}, {"restart", "sync"}, {"reboot", "sync"}, {"system-log-out", "arrow-right-circle"},
    {"logout", "arrow-right-circle"}, {"system-lock-screen", "lock"}, {"dialog-password", "key"},
    {"security-high", "shield"}, {"emblem-favorite", "heart"}, {"starred", "star"},
    {"bookmark-new", "bookmark"}, {"mail-send", "send"}, {"contact-new", "user"},
    {"appointment-new", "calendar"}, {"user-info", "user"}, {"account", "user"}, {"avatar", "user"},
    {"user-home", "home"}, {"user-desktop", "monitor"},

    {"dialog-information", "info"}, {"dialog-warning", "alert-triangle"}, {"warning", "alert-triangle"},
    {"dialog-error", "x-circle"}, {"error", "x-circle"}, {"dialog-question", "help-circle"},
    {"question", "help-circle"}, {"dialog-ok", "check-circle"}, {"success", "check-circle"},
    {"help-about", "info"}, {"about", "info"}, {"help-contents", "help-circle"}, {"help", "help-circle"},

    {"preferences-system", "settings"}, {"preferences-desktop", "settings"},
    {"applications-system", "gears"}, {"system", "gears"}, {"applications-utilities", "tools"},
    {"applications-accessories", "wrench"}, {"applications-games", "gamepad"},
    {"applications-internet", "globe"}, {"applications-multimedia", "film"},
    {"applications-graphics", "image"}, {"applications-office", "briefcase"},
    {"applications-development", "code"}, {"utilities-terminal", "terminal"},
    {"system-file-manager", "folder"}, {"accessories-calculator", "calculator"},
    {"accessories-text-editor", "pencil"}, {"web-browser", "browser"}, {"internet-web-browser", "browser"},
    {"preferences-desktop-theme", "brush"}, {"theme", "brush"}, {"appearance", "brush"},
    {"preferences-desktop-wallpaper", "image"}, {"wallpaper", "image"},
    {"preferences-desktop-display", "monitor"}, {"display", "monitor"}, {"video-display", "monitor"},
    {"computer", "monitor"}, {"preferences-desktop-keyboard", "type"}, {"keyboard", "type"},
    {"mouse", "cursor"}, {"preferences-desktop-sound", "volume"}, {"sound", "volume"},
    {"audio", "volume"}, {"preferences-system-network", "network"}, {"ethernet", "network"},
    {"network-wired", "network"}, {"network-wireless", "wifi"}, {"network-workgroup", "network"},
    {"network-offline", "ban"}, {"bluetooth", "broadcast"}, {"preferences-system-time", "clock"},
    {"time-and-date", "clock"}, {"preferences-system-power", "battery"}, {"power-management", "battery"},
    {"preferences-desktop-accessibility", "eye"}, {"accessibility", "eye"},
    {"startup", "play"}, {"autostart", "play"}, {"preferences-system-session", "play"},

    {"audio-volume-high", "volume"}, {"audio-volume-medium", "volume-low"},
    {"audio-volume-low", "volume-low"}, {"audio-volume-muted", "volume-off"}, {"mute", "volume-off"},
    {"media-playback-start", "play"}, {"media-playback-pause", "pause"}, {"media-playback-stop", "stop"},
    {"media-skip-forward", "skip-forward"}, {"media-skip-backward", "skip-back"},
    {"media-seek-forward", "fast-forward"}, {"media-seek-backward", "rewind"},
    {"media-record", "record"}, {"media-eject", "eject"},

    {"drive-harddisk", "database"}, {"disk", "database"}, {"storage", "database"},
    {"drive-removable-media", "floppy-disk"}, {"drive-optical", "record"}, {"memory", "layers"},
    {"cpu", "bolt"}, {"processes", "layers"}, {"task-manager", "gauge"}, {"log", "file-text"},
    {"weather-clear", "sun"}, {"weather-overcast", "cloud"}, {"weather-showers", "cloud-rain"},
    {"tool", "wrench"}, {"extract", "archive"},
};

static int g_fd = -1;
static int g_tried;
static zpk_entry_t *g_idx;
static uint32_t g_count;
static zicon_t **g_cache;
static zicon_style_t g_style = ZICON_SOLID;

static int read_full(int fd, void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    while (len) {
        ssize_t n = read(fd, p, len);
        if (n <= 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static void load_conf(void)
{
    FILE *fp = fopen(ZICON_CONF_PATH, "r");
    if (!fp)
        return;
    char buf[128];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = 0;
    const char *p = strstr(buf, "style=");
    if (!p)
        return;
    p += 6;
    if (!strncmp(p, "solid", 5))
        g_style = ZICON_SOLID;
    else if (!strncmp(p, "line", 4))
        g_style = ZICON_LINE;
}

int zicon_init(void)
{
    if (g_idx)
        return 0;
    if (g_tried)
        return -1;
    g_tried = 1;

    int fd = open(ZICON_PACK_PATH, O_RDONLY);
    if (fd < 0)
        return -1;

    zpk_header_t hdr;
    if (read_full(fd, &hdr, sizeof(hdr)) < 0 || memcmp(hdr.magic, ZPK_MAGIC, 4) != 0 ||
        hdr.version != ZPK_VERSION || hdr.count == 0 || hdr.count > ZPK_MAX_ICONS) {
        close(fd);
        return -1;
    }
    if (lseek(fd, (off_t)hdr.index_off, SEEK_SET) < 0) {
        close(fd);
        return -1;
    }

    zpk_entry_t *idx = (zpk_entry_t *)malloc((size_t)hdr.count * sizeof(zpk_entry_t));
    zicon_t **cache = (zicon_t **)calloc(hdr.count, sizeof(zicon_t *));
    if (!idx || !cache || read_full(fd, idx, (size_t)hdr.count * sizeof(zpk_entry_t)) < 0) {
        free(idx);
        free(cache);
        close(fd);
        return -1;
    }

    g_fd = fd;
    g_idx = idx;
    g_cache = cache;
    g_count = hdr.count;
    load_conf();
    return 0;
}

void zicon_shutdown(void)
{
    if (g_cache) {
        for (uint32_t i = 0; i < g_count; i++)
            free(g_cache[i]);
    }
    free(g_cache);
    free(g_idx);
    if (g_fd >= 0)
        close(g_fd);
    g_cache = NULL;
    g_idx = NULL;
    g_count = 0;
    g_fd = -1;
    g_tried = 0;
}

int zicon_ready(void)
{
    return zicon_init() == 0;
}

void zicon_set_style(zicon_style_t style)
{
    if (style == ZICON_LINE || style == ZICON_SOLID)
        g_style = style;
}

zicon_style_t zicon_get_style(void)
{
    zicon_init();
    return g_style;
}

int zicon_save_style(zicon_style_t style)
{
    if (style != ZICON_LINE && style != ZICON_SOLID)
        return -1;
    FILE *fp = fopen(ZICON_CONF_PATH, "w");
    if (!fp)
        return -1;
    int rc = fputs(style == ZICON_SOLID ? "style=solid\n" : "style=line\n", fp) < 0 ? -1 : 0;
    fclose(fp);
    if (rc == 0)
        g_style = style;
    return rc;
}

int zicon_count(void)
{
    return zicon_init() == 0 ? (int)g_count : 0;
}

const char *zicon_name_at(int index)
{
    if (zicon_init() != 0 || index < 0 || (uint32_t)index >= g_count)
        return NULL;
    return g_idx[index].name;
}

static int find_entry(const char *name, int style, int size)
{
    int lo = 0;
    int hi = (int)g_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const zpk_entry_t *e = &g_idx[mid];
        int c = strncmp(name, e->name, sizeof(e->name));
        if (!c)
            c = style - (int)e->style;
        if (!c)
            c = size - (int)e->size;
        if (!c)
            return mid;
        if (c < 0)
            hi = mid - 1;
        else
            lo = mid + 1;
    }
    return -1;
}

static const char *entry_name(const char *name)
{
    for (int sz = 16; sz <= 48; sz += 16) {
        int i = find_entry(name, 0, sz);
        if (i >= 0)
            return g_idx[i].name;
    }
    return NULL;
}

const char *zicon_resolve(const char *name)
{
    if (!name || !*name || zicon_init() != 0)
        return NULL;

    char buf[64];
    size_t n = 0;
    for (; name[n] && n < sizeof(buf) - 1; n++) {
        char c = name[n];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        else if (c == '_' || c == ' ')
            c = '-';
        buf[n] = c;
    }
    buf[n] = 0;

    if (n > 9 && !strcmp(buf + n - 9, "-symbolic"))
        buf[n - 9] = 0;
    n = strlen(buf);
    if (n > 4 && !strcmp(buf + n - 4, ".png"))
        buf[n - 4] = 0;

    const char *hit = entry_name(buf);
    if (hit)
        return hit;

    for (size_t i = 0; i < sizeof(g_aliases) / sizeof(g_aliases[0]); i++) {
        if (!strcmp(buf, g_aliases[i].alias))
            return entry_name(g_aliases[i].target);
    }
    return NULL;
}

int zicon_exists(const char *name)
{
    return zicon_resolve(name) != NULL;
}

static const zicon_t *load_entry(int idx)
{
    if (g_cache[idx])
        return g_cache[idx];

    const zpk_entry_t *e = &g_idx[idx];
    if (e->len == 0 || e->len > (1u << 20))
        return NULL;
    uint8_t *blob = (uint8_t *)malloc(e->len);
    if (!blob)
        return NULL;
    if (lseek(g_fd, (off_t)e->off, SEEK_SET) < 0 || read_full(g_fd, blob, e->len) < 0) {
        free(blob);
        return NULL;
    }

    int w = 0, h = 0, comp = 0;
    uint8_t *rgba = stbi_load_from_memory(blob, (int)e->len, &w, &h, &comp, 4);
    free(blob);
    if (!rgba)
        return NULL;

    zicon_t *ic = (zicon_t *)malloc(sizeof(zicon_t) + (size_t)w * h * 4);
    if (!ic) {
        stbi_image_free(rgba);
        return NULL;
    }
    ic->w = w;
    ic->h = h;
    ic->mask = 1;
    ic->px = (uint32_t *)(ic + 1);
    for (int i = 0; i < w * h; i++)
        ic->px[i] = ((uint32_t)rgba[i * 4 + 3] << 24) | 0x00FFFFFFu;
    stbi_image_free(rgba);
    g_cache[idx] = ic;
    return ic;
}

const zicon_t *zicon_get(const char *name, int size, zicon_style_t style)
{
    if (zicon_init() != 0)
        return NULL;
    if (style != ZICON_LINE && style != ZICON_SOLID)
        style = g_style;

    const char *res = zicon_resolve(name);
    if (!res)
        res = zicon_resolve(ZPK_FALLBACK);
    if (!res)
        return NULL;

    int want = size <= 16 ? 16 : (size <= 32 ? 32 : 48);
    static const int order[3][3] = {{16, 32, 48}, {32, 48, 16}, {48, 32, 16}};
    const int *seq = order[want == 16 ? 0 : (want == 32 ? 1 : 2)];

    for (int pass = 0; pass < 2; pass++) {
        int st = pass == 0 ? (int)style : 1 - (int)style;
        for (int k = 0; k < 3; k++) {
            int i = find_entry(res, st, seq[k]);
            if (i >= 0) {
                const zicon_t *ic = load_entry(i);
                if (ic)
                    return ic;
            }
        }
    }
    return NULL;
}

zicon_t *zicon_load_png(const char *path)
{
    if (!path)
        return NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;
    off_t len = lseek(fd, 0, SEEK_END);
    if (len <= 0 || len > (16 << 20) || lseek(fd, 0, SEEK_SET) < 0) {
        close(fd);
        return NULL;
    }
    uint8_t *blob = (uint8_t *)malloc((size_t)len);
    if (!blob || read_full(fd, blob, (size_t)len) < 0) {
        free(blob);
        close(fd);
        return NULL;
    }
    close(fd);

    int w = 0, h = 0, comp = 0;
    uint8_t *rgba = stbi_load_from_memory(blob, (int)len, &w, &h, &comp, 4);
    free(blob);
    if (!rgba)
        return NULL;

    zicon_t *ic = (zicon_t *)malloc(sizeof(zicon_t) + (size_t)w * h * 4);
    if (!ic) {
        stbi_image_free(rgba);
        return NULL;
    }
    ic->w = w;
    ic->h = h;
    ic->mask = 0;
    ic->px = (uint32_t *)(ic + 1);
    for (int i = 0; i < w * h; i++) {
        const uint8_t *s = &rgba[i * 4];
        ic->px[i] = ((uint32_t)s[3] << 24) | ((uint32_t)s[0] << 16) | ((uint32_t)s[1] << 8) | s[2];
    }
    stbi_image_free(rgba);
    return ic;
}

void zicon_free(zicon_t *icon)
{
    free(icon);
}
