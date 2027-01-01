#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"
#include "qtfm_dialog.h"
#include "vault_core.h"

#define WIN_W 740
#define WIN_H 540

enum { DLG_NONE, DLG_OPEN, DLG_NEW_DIR, DLG_NEW_SAVE, DLG_EXTRACT_SEL, DLG_EXTRACT_ALL };
enum { JOB_NONE, JOB_EXTRACT, JOB_ZIP };

static varch_t arch;
static unsigned char *sel;
static int *vis;
static int nvis;
static int vis_dirty = 1;
static char filter[64];
static int filter_len;
static char last_filter[64];
static char status[320] = "Open an archive (.zip, .tar, .tar.gz, .tgz) or create a new zip.";

static qtfm_dialog_t dlg;
static int dlg_kind = DLG_NONE;
static char pending_dir[512];

static int job = JOB_NONE;
static int *job_idx;
static int job_n, job_pos, job_fail;
static char job_dest[512];
static char job_err[160];
static vlist_t zl;
static mz_zip_archive zip_out;
static char zip_path[512];

static uint64_t total_size;
static int total_files;

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' '))
        s[--n] = 0;
}

static int ci_contains(const char *hay, const char *needle)
{
    size_t nl = strlen(needle), hl = strlen(hay), i, j;
    if (!nl)
        return 1;
    if (nl > hl)
        return 0;
    for (i = 0; i + nl <= hl; i++)
    {
        for (j = 0; j < nl; j++)
            if (tolower((unsigned char)hay[i + j]) != tolower((unsigned char)needle[j]))
                break;
        if (j == nl)
            return 1;
    }
    return 0;
}

static const char *base_of(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static void dir_of(const char *p, char *out, size_t cap)
{
    const char *s = strrchr(p, '/');
    if (!s || s == p)
        snprintf(out, cap, "/");
    else
        snprintf(out, cap, "%.*s", (int)(s - p), p);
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
        {"zip", "archive"}, {"tar", "archive"}, {"gz", "archive"}, {"tgz", "archive"},
        {"xz", "archive"}, {"7z", "archive"},
    };
    const char *dot;
    size_t i;
    if (is_dir)
        return "folder";
    dot = strrchr(base_of(name), '.');
    if (dot)
        for (i = 0; i < sizeof(map) / sizeof(map[0]); i++)
            if (!strcasecmp(dot + 1, map[i].ext))
                return map[i].icon;
    return "file";
}

static int tool_button(struct nk_context *ctx, const char *icon, const char *label)
{
    return zicon_nk_button_label(ctx, icon, ZICON_NK_SMALL, label, NK_TEXT_CENTERED);
}

static void close_archive(void)
{
    if (arch.kind != VA_NONE)
        va_close(&arch);
    free(sel);
    free(vis);
    sel = NULL;
    vis = NULL;
    nvis = 0;
    total_size = 0;
    total_files = 0;
    vis_dirty = 1;
}

static void open_archive(const char *path)
{
    char err[128] = "";
    int i;
    close_archive();
    if (va_open(&arch, path, err, sizeof(err)) != 0)
    {
        snprintf(status, sizeof(status), "Could not open %s: %s", base_of(path), err);
        return;
    }
    sel = (unsigned char *)calloc((size_t)(arch.n ? arch.n : 1), 1);
    vis = (int *)malloc((size_t)(arch.n ? arch.n : 1) * sizeof(int));
    for (i = 0; i < arch.n; i++)
    {
        if (!arch.e[i].is_dir)
        {
            total_files++;
            total_size += arch.e[i].size;
        }
    }
    {
        char sz[32];
        vf_size(total_size, sz, sizeof(sz));
        snprintf(status, sizeof(status), "Opened %s: %d files, %s unpacked.", base_of(path),
                 total_files, sz);
    }
    vis_dirty = 1;
}

static void rebuild_vis(void)
{
    int i;
    nvis = 0;
    for (i = 0; i < arch.n; i++)
        if (ci_contains(arch.e[i].name, filter))
            vis[nvis++] = i;
    snprintf(last_filter, sizeof(last_filter), "%s", filter);
    vis_dirty = 0;
}

static int in_selected_dir(const char *name)
{
    int i;
    for (i = 0; i < arch.n; i++)
    {
        const char *d = arch.e[i].name;
        size_t len;
        if (!sel[i] || !arch.e[i].is_dir)
            continue;
        len = strlen(d);
        if (len && !strncmp(name, d, len) && (d[len - 1] == '/' || name[len] == '/'))
            return 1;
    }
    return 0;
}

static int same_path(const char *a, const char *b)
{
    while (*a && *b)
    {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        if (*a == '/')
        {
            while (*a == '/')
                a++;
            while (*b == '/')
                b++;
        }
        else
        {
            a++;
            b++;
        }
    }
    return !*a && !*b;
}

static void drop_from_list(vlist_t *l, const char *path)
{
    int i, kept = 0;
    for (i = 0; i < l->n; i++)
    {
        if (same_path(l->real[i], path))
        {
            free(l->real[i]);
            free(l->name[i]);
            continue;
        }
        l->real[kept] = l->real[i];
        l->name[kept] = l->name[i];
        kept++;
    }
    l->n = kept;
}

static void start_extract(int only_selected, const char *dest)
{
    int i;
    free(job_idx);
    job_idx = (int *)malloc((size_t)(arch.n ? arch.n : 1) * sizeof(int));
    job_n = 0;
    for (i = 0; i < arch.n; i++)
        if (!only_selected || sel[i] || in_selected_dir(arch.e[i].name))
            job_idx[job_n++] = i;
    if (!job_n)
    {
        snprintf(status, sizeof(status), "Nothing to extract.");
        return;
    }
    snprintf(job_dest, sizeof(job_dest), "%s", dest);
    job_pos = 0;
    job_fail = 0;
    job_err[0] = 0;
    job = JOB_EXTRACT;
}

static void start_zip(const char *folder, const char *out)
{
    vl_free(&zl);
    vl_collect(&zl, folder);
    drop_from_list(&zl, out);
    if (!zl.n)
    {
        snprintf(status, sizeof(status), "That folder has no files to add.");
        return;
    }
    if (vz_begin(&zip_out, out) != 0)
    {
        snprintf(status, sizeof(status), "Cannot create %s", base_of(out));
        return;
    }
    snprintf(zip_path, sizeof(zip_path), "%s", out);
    job_pos = 0;
    job_fail = 0;
    job_n = zl.n;
    job = JOB_ZIP;
}

static void step_job(void)
{
    double t0 = now_s();
    if (job == JOB_NONE)
        return;
    while (job_pos < job_n && now_s() - t0 < 0.03)
    {
        if (job == JOB_EXTRACT)
        {
            char err[160] = "";
            if (va_extract(&arch, job_idx[job_pos], job_dest, err, sizeof(err)) != 0)
            {
                job_fail++;
                snprintf(job_err, sizeof(job_err), "%s", err);
            }
        }
        else if (vz_add(&zip_out, zl.real[job_pos], zl.name[job_pos]) != 0)
        {
            job_fail++;
        }
        job_pos++;
    }
    if (job_pos < job_n)
        return;
    if (job == JOB_EXTRACT)
    {
        if (job_fail)
            snprintf(status, sizeof(status), "Extracted %d of %d to %s (%d failed: %s)",
                     job_n - job_fail, job_n, job_dest, job_fail, job_err);
        else
            snprintf(status, sizeof(status), "Extracted %d items to %s", job_n, job_dest);
        free(job_idx);
        job_idx = NULL;
    }
    else
    {
        int rc = vz_end(&zip_out);
        if (rc != 0)
            snprintf(status, sizeof(status), "Failed to finish %s", base_of(zip_path));
        else
            snprintf(status, sizeof(status), "Created %s with %d files (%d skipped)",
                     zip_path, job_n - job_fail, job_fail);
        vl_free(&zl);
    }
    job = JOB_NONE;
}

static void start_dialog(int kind)
{
    char dir[512];
    const char *start = "/";
    if (dlg.pid)
        return;
    if (arch.kind != VA_NONE)
    {
        dir_of(arch.path, dir, sizeof(dir));
        start = dir;
    }
    switch (kind)
    {
    case DLG_OPEN:
        qtfm_dialog_start(&dlg, "--open", "Open archive", start, ".zip;.tar;.tgz;.gz", NULL, NULL);
        break;
    case DLG_NEW_DIR:
        qtfm_dialog_start(&dlg, "--folder", "Choose a folder to compress", start, NULL, NULL, NULL);
        break;
    case DLG_NEW_SAVE:
    {
        char name[160];
        snprintf(name, sizeof(name), "%s.zip", base_of(pending_dir)[0] ? base_of(pending_dir) : "archive");
        dir_of(pending_dir, dir, sizeof(dir));
        qtfm_dialog_start(&dlg, "--save", "Save zip as", dir, ".zip", name, NULL);
        break;
    }
    default:
        qtfm_dialog_start(&dlg, "--folder", "Extract to folder", start, NULL, NULL, NULL);
        break;
    }
    dlg_kind = kind;
}

static void poll_dialog(void)
{
    char res[512];
    int rc;
    int kind = dlg_kind;
    if (!dlg.pid)
        return;
    rc = qtfm_dialog_poll(&dlg, res, sizeof(res));
    if (rc < 0)
        return;
    dlg_kind = DLG_NONE;
    trim(res);
    if (rc == 0 || !res[0])
    {
        if (kind == DLG_NEW_SAVE)
            snprintf(status, sizeof(status), "Cancelled.");
        return;
    }
    switch (kind)
    {
    case DLG_OPEN:
        open_archive(res);
        break;
    case DLG_NEW_DIR:
        snprintf(pending_dir, sizeof(pending_dir), "%s", res);
        start_dialog(DLG_NEW_SAVE);
        break;
    case DLG_NEW_SAVE:
        start_zip(pending_dir, res);
        break;
    case DLG_EXTRACT_SEL:
        start_extract(1, res);
        break;
    case DLG_EXTRACT_ALL:
        start_extract(0, res);
        break;
    default:
        break;
    }
}

static int selected_count(void)
{
    int i, c = 0;
    for (i = 0; i < arch.n; i++)
        c += sel[i] ? 1 : 0;
    return c;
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
    nk_harp_t *nh;
    struct nk_context *ctx;
    int busy;

    if (!harp_online())
    {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return -1;
    }
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nh = nk_harp_init("Vault", 70, 40, WIN_W, WIN_H, font_path);
    if (!nh)
        return 1;
    ctx = &nh->ctx;
    nk_harp_set_resizable(nh, 520, 360);
    if (argc > 1)
        open_archive(argv[1]);

    while (!nh->close_req)
    {
        nk_harp_feed_events(nh);
        poll_dialog();
        step_job();
        busy = job != JOB_NONE || dlg.pid;
        if (busy)
            nk_harp_request_redraw(nh);

        if (arch.kind != VA_NONE && (vis_dirty || strcmp(filter, last_filter)))
            rebuild_vis();

        if (nk_begin(ctx, "Vault", nk_rect(0, 0, nh->win->w, nh->win->h), NK_WINDOW_NO_SCROLLBAR))
        {
            int list_h = nh->win->h - 210;
            if (list_h < 80)
                list_h = 80;
            nk_layout_row_dynamic(ctx, 28, 6);
            if (tool_button(ctx, "folder-open", "Open") && job == JOB_NONE)
                start_dialog(DLG_OPEN);
            if (tool_button(ctx, "file-plus", "New Zip") && job == JOB_NONE)
                start_dialog(DLG_NEW_DIR);
            if (tool_button(ctx, "file-export", "Extract") && job == JOB_NONE && arch.kind != VA_NONE)
            {
                if (selected_count())
                    start_dialog(DLG_EXTRACT_SEL);
                else
                    snprintf(status, sizeof(status), "Select some entries first.");
            }
            if (tool_button(ctx, "archive", "Extract All") && job == JOB_NONE && arch.kind != VA_NONE)
                start_dialog(DLG_EXTRACT_ALL);
            if (tool_button(ctx, "check-circle", "Select All") && arch.kind != VA_NONE)
            {
                int i;
                for (i = 0; i < nvis; i++)
                    sel[vis[i]] = 1;
            }
            if (tool_button(ctx, "x-circle", "Clear") && arch.kind != VA_NONE)
                memset(sel, 0, (size_t)arch.n);

            nk_layout_row_template_begin(ctx, 26);
            nk_layout_row_template_push_static(ctx, 24);
            nk_layout_row_template_push_variable(ctx, 120);
            nk_layout_row_template_push_static(ctx, 24);
            nk_layout_row_template_push_static(ctx, 190);
            nk_layout_row_template_end(ctx);
            zicon_nk_icon(ctx, "archive", ZICON_NK_SMALL, ctx->style.text.color);
            nk_label(ctx, arch.kind != VA_NONE ? base_of(arch.path) : "No archive open", NK_TEXT_LEFT);
            zicon_nk_icon(ctx, "search", ZICON_NK_SMALL, ctx->style.text.color);
            {
                nk_flags f = nk_edit_string(ctx, NK_EDIT_FIELD, filter, &filter_len, 63,
                                            nk_filter_default);
                (void)f;
                filter[filter_len] = 0;
            }

            nk_layout_row_template_begin(ctx, 20);
            nk_layout_row_template_push_variable(ctx, 250);
            nk_layout_row_template_push_static(ctx, 90);
            nk_layout_row_template_push_static(ctx, 90);
            nk_layout_row_template_push_static(ctx, 60);
            nk_layout_row_template_end(ctx);
            nk_label(ctx, "Name", NK_TEXT_LEFT);
            nk_label(ctx, "Size", NK_TEXT_RIGHT);
            nk_label(ctx, "Packed", NK_TEXT_RIGHT);
            nk_label(ctx, "Ratio", NK_TEXT_RIGHT);

            nk_layout_row_dynamic(ctx, list_h, 1);
            {
                struct nk_list_view view;
                if (nk_list_view_begin(ctx, &view, "entries", NK_WINDOW_BORDER, 22,
                                       arch.kind != VA_NONE ? nvis : 0))
                {
                    int i;
                    nk_layout_row_template_begin(ctx, 22);
                    nk_layout_row_template_push_variable(ctx, 250);
                    nk_layout_row_template_push_static(ctx, 90);
                    nk_layout_row_template_push_static(ctx, 90);
                    nk_layout_row_template_push_static(ctx, 60);
                    nk_layout_row_template_end(ctx);
                    for (i = view.begin; i < view.end && i < nvis; i++)
                    {
                        ventry_t *e = &arch.e[vis[i]];
                        char a[32], b[32], c[16];
                        nk_bool s = sel[vis[i]] ? nk_true : nk_false;
                        if (zicon_nk_selectable(ctx, file_icon(e->name, e->is_dir), ZICON_NK_SMALL, e->name,
                                                NK_TEXT_LEFT, &s))
                            sel[vis[i]] = s ? 1 : 0;
                        if (e->is_dir)
                        {
                            nk_label(ctx, "-", NK_TEXT_RIGHT);
                            nk_label(ctx, "-", NK_TEXT_RIGHT);
                            nk_label(ctx, "", NK_TEXT_RIGHT);
                        }
                        else
                        {
                            vf_size(e->size, a, sizeof(a));
                            vf_size(e->csize, b, sizeof(b));
                            if (e->size)
                                snprintf(c, sizeof(c), "%d%%",
                                         (int)(100.0 * (double)e->csize / (double)e->size));
                            else
                                snprintf(c, sizeof(c), "-");
                            nk_label(ctx, a, NK_TEXT_RIGHT);
                            nk_label(ctx, arch.kind == VA_TAR ? "-" : b, NK_TEXT_RIGHT);
                            nk_label(ctx, arch.kind == VA_TAR ? "-" : c, NK_TEXT_RIGHT);
                        }
                    }
                    nk_list_view_end(&view);
                }
            }

            nk_layout_row_dynamic(ctx, 18, 1);
            if (job != JOB_NONE)
            {
                nk_size cur = (nk_size)job_pos;
                nk_progress(ctx, &cur, (nk_size)(job_n ? job_n : 1), NK_FIXED);
            }
            else
            {
                nk_spacing(ctx, 1);
            }
            nk_layout_row_dynamic(ctx, 22, 1);
            nk_label(ctx, status, NK_TEXT_LEFT);
        }
        nk_end(ctx);

        nk_harp_render(nh);
        nk_harp_flush(nh);
    }

    close_archive();
    vl_free(&zl);
    nk_harp_free(nh);
    return 0;
}
