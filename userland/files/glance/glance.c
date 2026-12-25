#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_RESIZE_IMPLEMENTATION

#include "../../include/harp_api.h"
#include "../../include/shelf_dialog.h"
#include "stb_image.h"
#include "stb_image_resize2.h"
#include "../harp/stb_image_write.h"

#define VIEW_W 640
#define VIEW_H 480
#define MIN_LONG 240
#define MIN_SIDE 64
#define MAX_FILES 1024
#define MAX_PATH_LEN 512

typedef struct {
    harp_window_t *win;
    char file_names[MAX_FILES][MAX_PATH_LEN];
    int file_count;
    int file_index;
    uint8_t *orig_pixels;
    int orig_w;
    int orig_h;
    uint8_t *view_pixels;
    int view_w;
    int view_h;
    int win_w;
    int win_h;
    int dirty;
    int close_req;
    float zoom;
    float center_x;
    float center_y;
} viewer_t;

static char lower_ascii(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c - 'A' + 'a');
    return c;
}

static int str_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (lower_ascii(*a) != lower_ascii(*b))
            return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static const char *path_basename(const char *path)
{
    const char *base = path;
    while (*path) {
        if (*path == '/' || *path == '\\')
            base = path + 1;
        path++;
    }
    return base;
}

static const char *path_ext(const char *path)
{
    const char *dot = NULL;
    while (*path) {
        if (*path == '/' || *path == '\\')
            dot = NULL;
        else if (*path == '.')
            dot = path + 1;
        path++;
    }
    return dot;
}

static int load_ext_supported(const char *path)
{
    const char *ext = path_ext(path);
    if (!ext)
        return 0;
    return str_ieq(ext, "jpg") || str_ieq(ext, "jpeg") ||
           str_ieq(ext, "png") || str_ieq(ext, "bmp") ||
           str_ieq(ext, "psd") || str_ieq(ext, "tga") ||
           str_ieq(ext, "gif") || str_ieq(ext, "hdr") ||
           str_ieq(ext, "pic") || str_ieq(ext, "pnm") ||
           str_ieq(ext, "ppm") || str_ieq(ext, "pgm");
}

static int save_ext_supported(const char *ext)
{
    if (!ext)
        return 0;
    return str_ieq(ext, "png") || str_ieq(ext, "bmp") || str_ieq(ext, "tga") ||
           str_ieq(ext, "jpg") || str_ieq(ext, "jpeg") || str_ieq(ext, "hdr");
}

static int path_is_hdr(const char *path)
{
    const char *ext = path_ext(path);
    return ext && str_ieq(ext, "hdr");
}

static uint8_t *read_file_bytes(const char *path, size_t *out_size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;

    size_t cap = 4096;
    size_t len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) {
        close(fd);
        return NULL;
    }

    for (;;) {
        if (len == cap) {
            size_t next = cap * 2;
            if (next <= cap) {
                free(buf);
                close(fd);
                return NULL;
            }
            uint8_t *bigger = (uint8_t *)realloc(buf, next);
            if (!bigger) {
                free(buf);
                close(fd);
                return NULL;
            }
            buf = bigger;
            cap = next;
        }

        ssize_t n = read(fd, buf + len, cap - len);
        if (n < 0) {
            free(buf);
            close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        len += (size_t)n;
    }

    close(fd);
    if (out_size)
        *out_size = len;
    return buf;
}

static uint8_t *decode_rgba_bytes(const char *path, const uint8_t *data, size_t size, int *w, int *h)
{
    if (!data || size == 0 || size > INT_MAX)
        return NULL;

    int comp = 0;
    int len = (int)size;
    if (path_is_hdr(path)) {
        float *hdr = stbi_loadf_from_memory(data, len, w, h, &comp, 4);
        if (!hdr)
            return NULL;
        size_t count = (size_t)(*w) * (size_t)(*h);
        uint8_t *rgba = (uint8_t *)malloc(count * 4);
        if (!rgba) {
            stbi_image_free(hdr);
            return NULL;
        }
        for (size_t i = 0; i < count; i++) {
            float r = hdr[i * 4 + 0];
            float g = hdr[i * 4 + 1];
            float b = hdr[i * 4 + 2];
            float a = hdr[i * 4 + 3];
            if (r < 0.0f) r = 0.0f; if (r > 1.0f) r = 1.0f;
            if (g < 0.0f) g = 0.0f; if (g > 1.0f) g = 1.0f;
            if (b < 0.0f) b = 0.0f; if (b > 1.0f) b = 1.0f;
            if (a < 0.0f) a = 0.0f; if (a > 1.0f) a = 1.0f;
            rgba[i * 4 + 0] = (uint8_t)(r * 255.0f + 0.5f);
            rgba[i * 4 + 1] = (uint8_t)(g * 255.0f + 0.5f);
            rgba[i * 4 + 2] = (uint8_t)(b * 255.0f + 0.5f);
            rgba[i * 4 + 3] = (uint8_t)(a * 255.0f + 0.5f);
        }
        stbi_image_free(hdr);
        return rgba;
    }

    return stbi_load_from_memory(data, len, w, h, &comp, 4);
}

static uint8_t *load_rgba_file(const char *path, int *w, int *h)
{
    size_t size = 0;
    uint8_t *data = read_file_bytes(path, &size);
    if (!data)
        return NULL;

    uint8_t *rgba = decode_rgba_bytes(path, data, size, w, h);
    free(data);
    return rgba;
}

static int load_image_dims(const char *path, int *w, int *h)
{
    size_t size = 0;
    uint8_t *data = read_file_bytes(path, &size);
    if (!data || size == 0 || size > INT_MAX) {
        free(data);
        return 0;
    }

    int comp = 0;
    int ok = stbi_info_from_memory(data, (int)size, w, h, &comp);
    if (!ok && path_is_hdr(path)) {
        float *hdr = stbi_loadf_from_memory(data, (int)size, w, h, &comp, 0);
        if (hdr) {
            ok = 1;
            stbi_image_free(hdr);
        }
    }

    free(data);
    if (ok)
        return 1;
    return 0;
}

static void free_viewer_image(viewer_t *v)
{
    if (v->orig_pixels) {
        stbi_image_free(v->orig_pixels);
        v->orig_pixels = NULL;
    }
    if (v->view_pixels) {
        free(v->view_pixels);
        v->view_pixels = NULL;
    }
    v->orig_w = 0;
    v->orig_h = 0;
    v->view_w = 0;
    v->view_h = 0;
}

static int compare_paths(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

static void add_file(viewer_t *v, const char *path)
{
    if (v->file_count >= MAX_FILES || strlen(path) >= MAX_PATH_LEN || !load_ext_supported(path))
        return;
    strcpy(v->file_names[v->file_count++], path);
}

static void scan_directory(viewer_t *v, const char *dir)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    const char *sep = dir[strlen(dir) - 1] == '/' ? "" : "/";
    struct dirent *de;
    while ((de = readdir(d))) {
        char path[MAX_PATH_LEN];
        if (de->d_name[0] == '.' || de->d_type == DT_DIR)
            continue;
        if (snprintf(path, sizeof(path), "%s%s%s", dir, sep, de->d_name) < (int)sizeof(path))
            add_file(v, path);
    }
    closedir(d);
    qsort(v->file_names, v->file_count, MAX_PATH_LEN, compare_paths);
}

static int absolute_path(char *out, const char *path)
{
    char cwd[MAX_PATH_LEN] = "/";
    int n;
    if (path[0] == '/')
        n = snprintf(out, MAX_PATH_LEN, "%s", path);
    else {
        if (!getcwd(cwd, sizeof(cwd)))
            return 0;
        if (!strcmp(path, "."))
            n = snprintf(out, MAX_PATH_LEN, "%s", cwd);
        else
            n = snprintf(out, MAX_PATH_LEN, "%s%s%s", cwd, cwd[strlen(cwd) - 1] == '/' ? "" : "/", path);
    }
    return n > 0 && n < MAX_PATH_LEN;
}

static int collect_files(viewer_t *v, int count, char **args)
{
    char path[MAX_PATH_LEN];
    struct stat st;
    v->file_count = 0;

    if (count > 1) {
        for (int i = 0; i < count; i++)
            if (absolute_path(path, args[i]))
                add_file(v, path);
        return 0;
    }

    if (!absolute_path(path, count ? args[0] : "."))
        return 0;
    if (!stat(path, &st) && S_ISDIR(st.st_mode)) {
        scan_directory(v, path);
        return 0;
    }

    char dir[MAX_PATH_LEN];
    strcpy(dir, path);
    char *slash = strrchr(dir, '/');
    slash[slash == dir] = 0;
    scan_directory(v, dir);

    for (int i = 0; i < v->file_count; i++)
        if (!strcmp(path_basename(v->file_names[i]), path_basename(path)))
            return i;

    if (v->file_count == MAX_FILES)
        v->file_count--;
    int before = v->file_count;
    add_file(v, path);
    return v->file_count > before ? before : 0;
}

static int save_rgba_file(const char *path, const uint8_t *rgba, int w, int h)
{
    const char *ext = path_ext(path);
    if (!save_ext_supported(ext))
        return 0;
    if (str_ieq(ext, "png"))
        return stbi_write_png(path, w, h, 4, rgba, w * 4);
    if (str_ieq(ext, "bmp"))
        return stbi_write_bmp(path, w, h, 4, rgba);
    if (str_ieq(ext, "tga"))
        return stbi_write_tga(path, w, h, 4, rgba);
    if (str_ieq(ext, "jpg") || str_ieq(ext, "jpeg"))
        return stbi_write_jpg(path, w, h, 4, rgba, 90);
    if (str_ieq(ext, "hdr")) {
        float *hdr = (float *)malloc((size_t)w * (size_t)h * 3 * sizeof(float));
        if (!hdr)
            return 0;
        for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; i++) {
            hdr[i * 3 + 0] = rgba[i * 4 + 0] / 255.0f;
            hdr[i * 3 + 1] = rgba[i * 4 + 1] / 255.0f;
            hdr[i * 3 + 2] = rgba[i * 4 + 2] / 255.0f;
        }
        int ok = stbi_write_hdr(path, w, h, 3, hdr);
        free(hdr);
        return ok;
    }
    return 0;
}

static int convert_file(const char *input, const char *output)
{
    if (!load_ext_supported(input)) {
        fprintf(stderr, "glance: unsupported input: %s\n", input);
        return 1;
    }
    if (!save_ext_supported(path_ext(output))) {
        fprintf(stderr, "glance: unsupported output format: %s\n", output);
        return 1;
    }
    int w = 0;
    int h = 0;
    uint8_t *rgba = load_rgba_file(input, &w, &h);
    if (!rgba) {
        fprintf(stderr, "glance: failed to load: %s\n", input);
        return 1;
    }
    int ok = save_rgba_file(output, rgba, w, h);
    stbi_image_free(rgba);
    if (!ok) {
        fprintf(stderr, "glance: failed to save: %s\n", output);
        return 1;
    }
    return 0;
}

static int rename_file_cli(const char *old_path, const char *new_path)
{
    if (rename(old_path, new_path) != 0) {
        fprintf(stderr, "glance: rename failed: %s -> %s\n", old_path, new_path);
        return 1;
    }
    return 0;
}

static int open_window_for_image(viewer_t *v, const char *title)
{
    if (v->win) {
        harp_retitle(v->win, title);
        if (harp_resize(v->win, v->win_w, v->win_h) < 0)
            return 0;
        v->dirty = 1;
        return 1;
    }
    v->win = harp_open(title, 120, 70, v->win_w, v->win_h);
    if (!v->win)
        return 0;
    v->dirty = 1;
    return 1;
}

static void fit_window(viewer_t *v, int w, int h)
{
    int long_side = w > h ? w : h;
    if (long_side < MIN_LONG) {
        w = (int)((int64_t)w * MIN_LONG / long_side);
        h = (int)((int64_t)h * MIN_LONG / long_side);
    }
    v->win_w = w < MIN_SIDE ? MIN_SIDE : w;
    v->win_h = h < MIN_SIDE ? MIN_SIDE : h;
}

static int load_viewer_image(viewer_t *v, int index)
{
    if (index < 0 || index >= v->file_count)
        return 0;
    int w = 0;
    int h = 0;
    uint8_t *orig = load_rgba_file(v->file_names[index], &w, &h);
    if (!orig)
        return 0;

    if (w <= 0 || h <= 0) {
        stbi_image_free(orig);
        return 0;
    }
    int view_w = w;
    int view_h = h;
    if (view_w > VIEW_W) {
        view_h = (int)((int64_t)view_h * VIEW_W / view_w);
        view_w = VIEW_W;
    }
    if (view_h > VIEW_H) {
        view_w = (int)((int64_t)view_w * VIEW_H / view_h);
        view_h = VIEW_H;
    }
    if (view_w < 1)
        view_w = 1;
    if (view_h < 1)
        view_h = 1;
    uint8_t *view = (uint8_t *)malloc((size_t)view_w * (size_t)view_h * 4);
    if (!view) {
        stbi_image_free(orig);
        return 0;
    }

    if (w == view_w && h == view_h)
        memcpy(view, orig, (size_t)w * (size_t)h * 4);
    else if (!stbir_resize_uint8_linear(orig, w, h, 0, view, view_w, view_h, 0, STBIR_RGBA)) {
        free(view);
        stbi_image_free(orig);
        return 0;
    }

    free_viewer_image(v);
    v->orig_pixels = orig;
    v->orig_w = w;
    v->orig_h = h;
    v->view_pixels = view;
    v->view_w = view_w;
    v->view_h = view_h;
    v->file_index = index;
    v->zoom = 1.0f;
    v->center_x = (float)w * 0.5f;
    v->center_y = (float)h * 0.5f;
    char title[64];
    snprintf(title, sizeof(title), "%.45s (%d/%d)", path_basename(v->file_names[index]), index + 1, v->file_count);
    fit_window(v, view_w, view_h);
    return open_window_for_image(v, title);
}

static uint32_t blend_rgba_over(uint32_t dst, const uint8_t *src)
{
    uint32_t a = src[3];
    uint32_t sr = src[0];
    uint32_t sg = src[1];
    uint32_t sb = src[2];
    if (a == 255)
        return 0xFF000000U | (sr << 16) | (sg << 8) | sb;
    if (a == 0)
        return dst;
    uint32_t dr = (dst >> 16) & 0xFF;
    uint32_t dg = (dst >> 8) & 0xFF;
    uint32_t db = dst & 0xFF;
    uint32_t ia = 255 - a;
    uint32_t r = (sr * a + dr * ia) / 255;
    uint32_t g = (sg * a + dg * ia) / 255;
    uint32_t b = (sb * a + db * ia) / 255;
    return 0xFF000000U | (r << 16) | (g << 8) | b;
}

static void render_zoomed(viewer_t *v)
{
    float scale = (float)v->view_w / (float)v->orig_w * v->zoom;
    float half_w = (float)v->win->w * 0.5f;
    float half_h = (float)v->win->h * 0.5f;
    for (int y = 0; y < v->win->h; y++) {
        uint32_t *dst = v->win->buf + y * v->win->w;
        float sy = v->center_y + ((float)y + 0.5f - half_h) / scale;
        for (int x = 0; x < v->win->w; x++) {
            float sx = v->center_x + ((float)x + 0.5f - half_w) / scale;
            dst[x] = 0xFF000000U;
            if (sx >= 0.0f && sy >= 0.0f && sx < (float)v->orig_w && sy < (float)v->orig_h)
                dst[x] = blend_rgba_over(0xFF000000U,
                    v->orig_pixels + ((size_t)(int)sy * (size_t)v->orig_w + (size_t)(int)sx) * 4);
        }
    }
}

static void zoom_viewer(viewer_t *v, int notches, int mx, int my)
{
    if (!v->orig_pixels || v->orig_w <= 0 || v->view_w <= 0)
        return;
    float base = (float)v->view_w / (float)v->orig_w;
    float zoom = v->zoom;
    for (int i = 0; i < notches && i < 16; i++)
        zoom *= 1.25f;
    for (int i = 0; i > notches && i > -16; i--)
        zoom /= 1.25f;
    if (zoom > 16.0f)
        zoom = 16.0f;
    if (zoom <= 1.0f) {
        v->zoom = 1.0f;
        v->center_x = (float)v->orig_w * 0.5f;
        v->center_y = (float)v->orig_h * 0.5f;
    } else {
        float dx = (float)mx - (float)v->win->w * 0.5f;
        float dy = (float)my - (float)v->win->h * 0.5f;
        v->center_x += dx / (base * v->zoom) - dx / (base * zoom);
        v->center_y += dy / (base * v->zoom) - dy / (base * zoom);
        if (v->center_x < 0.0f) v->center_x = 0.0f;
        if (v->center_y < 0.0f) v->center_y = 0.0f;
        if (v->center_x > (float)v->orig_w) v->center_x = (float)v->orig_w;
        if (v->center_y > (float)v->orig_h) v->center_y = (float)v->orig_h;
        v->zoom = zoom;
    }
    v->dirty = 1;
}

static void render_viewer(viewer_t *v)
{
    if (!v->win || !v->view_pixels)
        return;
    if (v->zoom > 1.0f) {
        render_zoomed(v);
        harp_flush(v->win);
        v->dirty = 0;
        return;
    }
    for (int i = 0; i < v->win->w * v->win->h; i++)
        v->win->buf[i] = 0xFF000000U;
    int left = (v->win->w - v->view_w) / 2;
    int top = (v->win->h - v->view_h) / 2;
    for (int y = 0; y < v->view_h; y++) {
        uint32_t *dst = v->win->buf + (top + y) * v->win->w + left;
        const uint8_t *src = v->view_pixels + (size_t)y * (size_t)v->view_w * 4;
        for (int x = 0; x < v->view_w; x++)
            dst[x] = blend_rgba_over(0xFF000000U, src + x * 4);
    }
    harp_flush(v->win);
    v->dirty = 0;
}

static int try_load_direction(viewer_t *v, int delta)
{
    if (v->file_count <= 0)
        return 0;
    int start = v->file_index;
    int index = start;
    for (int tries = 0; tries < v->file_count; tries++) {
        index += delta;
        if (index < 0)
            index = v->file_count - 1;
        else if (index >= v->file_count)
            index = 0;
        if (load_viewer_image(v, index))
            return 1;
    }
    return 0;
}

static void handle_viewer_events(viewer_t *v)
{
    if (!v->win)
        return;
    harp_event_t ev;
    while (harp_poll_event(v->win, &ev)) {
        if (ev.type == HARP_EVENT_CLOSE_REQ) {
            v->close_req = 1;
        } else if (ev.type == HARP_EVENT_EXPOSE) {
            v->dirty = 1;
        } else if (ev.type == HARP_EVENT_MOUSE_WHEEL) {
            zoom_viewer(v, ev.value, ev.x, ev.y);
        } else if (ev.type == HARP_EVENT_KEY && ev.value != 0) {
            if (ev.key == KEY_ARROW_LEFT)
                try_load_direction(v, -1);
            else if (ev.key == KEY_ARROW_RIGHT)
                try_load_direction(v, 1);
        }
    }
}

static int run_viewer(int count, char **args)
{
    static viewer_t v;

    int start_index = collect_files(&v, count, args);
    if (!v.file_count) {
        fprintf(stderr, "glance: no supported images found\n");
        return 1;
    }
    v.file_index = start_index;

    if (!load_viewer_image(&v, start_index) && !try_load_direction(&v, 1)) {
        fprintf(stderr, "glance: failed to load image\n");
        return 1;
    }

    while (!v.close_req) {
        handle_viewer_events(&v);
        if (v.dirty)
            render_viewer(&v);
        else
        {
            struct timespec idle_ts = {0, 10000000};
            nanosleep(&idle_ts, NULL);
        }
    }

    free_viewer_image(&v);
    if (v.win)
        harp_close(v.win);
    return 0;
}

static int pick_image(char *path, size_t cap)
{
    shelf_dialog_t dlg = {0};
    if (shelf_dialog_start(&dlg, "--open", "Open image", "/",
                           ".png;.jpg;.jpeg;.bmp;.gif;.tga;.psd;.hdr;.pic;.pnm;.ppm;.pgm", NULL, NULL))
        return -1;
    if (!shelf_dialog_wait(&dlg, path, cap))
        return 0;
    path[strcspn(path, "\r\n")] = 0;
    return path[0] != 0;
}

static void print_usage(void)
{
    fputs("usage:\n", stderr);
    fputs("  glance [image | directory]\n", stderr);
    fputs("  glance <image> <image>...\n", stderr);
    fputs("  glance --convert <input> <output>\n", stderr);
    fputs("  glance --rename <old> <new>\n", stderr);
}

int main(int argc, char **argv)
{
	if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
		return -1;
	}
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        print_usage();
        return 0;
    }
    if (argc == 4 && strcmp(argv[1], "--save-as") == 0)
        return convert_file(argv[2], argv[3]);
    if (argc == 4 && strcmp(argv[1], "--convert") == 0)
        return convert_file(argv[2], argv[3]);
    if (argc == 4 && strcmp(argv[1], "--rename") == 0)
        return rename_file_cli(argv[2], argv[3]);
    if (argc > 1 && !strncmp(argv[1], "--", 2)) {
        print_usage();
        return 1;
    }
    if (argc < 2) {
        static char path[SHELF_PATH_MAX];
        char *args[] = {path};
        int picked = pick_image(path, sizeof(path));
        if (picked < 0) {
            fprintf(stderr, "glance: cannot open file dialog\n");
            return 1;
        }
        return picked ? run_viewer(1, args) : 0;
    }
    return run_viewer(argc - 1, argv + 1);
}
