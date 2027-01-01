#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "../../userlib.h"
#include "nk_harp.h"
#include "zicon_nk.h"

#define WIN_W 720
#define WIN_H 520
#define MAX_PROCS 256
#define MAX_CPUS 16
#define HISTORY 60
#define ROW_H 24
#define REFRESH_MS 1000

#define TM_SURFACE nk_rgb(20, 22, 26)
#define TM_SURFACE_2 nk_rgb(32, 35, 40)
#define TM_SURFACE_3 nk_rgb(48, 52, 60)
#define TM_ACCENT_LO nk_rgb(36, 87, 190)
#define TM_ACCENT_HI nk_rgb(76, 137, 255)
#define TM_TEXT nk_rgb(230, 232, 235)
#define TM_TEXT_HI nk_rgb(255, 255, 255)
#define TM_TEXT_DIM nk_rgb(140, 145, 153)

#define SIG_KILL 9
#define SIG_TERM 15
#define SIG_CONT 18
#define SIG_STOP 19
#define MAX_ARGS 16

enum { DLG_NONE, DLG_ACTIONS, DLG_RUN };
enum { ARM_NONE, ARM_KILL, ARM_TREE, ARM_RESTART };

static const struct { int num; const char *name; } signals[] = {
    {15, "TERM"}, {2, "INT"}, {3, "QUIT"}, {1, "HUP"}, {9, "KILL"},
    {19, "STOP"}, {18, "CONT"}, {20, "TSTP"}, {6, "ABRT"}, {11, "SEGV"},
    {10, "USR1"}, {12, "USR2"}, {13, "PIPE"}, {14, "ALRM"}, {28, "WINCH"},
};

enum { PAGE_PROCS, PAGE_PERF };
enum { COL_PID, COL_NAME, COL_STATE, COL_CPU, COL_MEM, COL_THREADS, COL_COUNT };

typedef struct {
    int pid;
    int ppid;
    char name[64];
    char state;
    unsigned long long ticks;
    unsigned long long vsize;
    unsigned long long rss;
    unsigned threads;
    float cpu;
} proc_t;

static const char *col_names[COL_COUNT] = {"PID", "Name", "State", "CPU", "Memory", "Threads"};

static proc_t procs[MAX_PROCS], prev[MAX_PROCS];
static int proc_count, prev_count;
static int visible[MAX_PROCS];
static int visible_count;

static int page = PAGE_PROCS;
static int sort_col = COL_CPU;
static int sort_desc = 1;
static int selected = -1;
static int scroll_to_selected;
static int armed, armed_pid;
static int dialog = DLG_NONE;
static int dialog_pid;
static char command[256];
static char detail_exe[256], detail_cwd[256], detail_cmd[256];
static nk_bool show_kernel = 0;
static char filter[48];
static char status[96];
static float row_x, row_w;

static int ncpu = 1;
static float core_pct[MAX_CPUS];
static float cpu_hist[HISTORY], mem_hist[HISTORY];
static float cpu_total;
static unsigned long long mem_total, mem_free;
static char load_avg[48] = "-";
static char cpu_model[64] = "Unknown CPU";
static unsigned long long uptime_s;

static size_t read_text(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "r");
    size_t n = 0;
    if (f) {
        n = fread(buf, 1, cap - 1, f);
        fclose(f);
    }
    buf[n] = 0;
    return n;
}

static unsigned long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int read_proc(int pid, proc_t *p)
{
    char path[48], buf[512];
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    if (!read_text(path, buf, sizeof(buf)))
        return 0;
    char *end = strrchr(buf, ')');
    if (!end || !end[1])
        return 0;

    unsigned long long utime = 0, stime = 0, vsize = 0;
    long long rss = 0;
    unsigned threads = 1;
    char state = '?';
    int ppid = 0;
    if (sscanf(end + 2,
               "%c %d %*s %*s %*s %*s %*s %*s %*s %*s %*s %llu %llu %*s %*s %*s %*s %u %*s %*s %llu %lld",
               &state, &ppid, &utime, &stime, &threads, &vsize, &rss) != 7)
        return 0;

    p->pid = pid;
    p->ppid = ppid;
    p->state = state;
    p->ticks = utime + stime;
    p->vsize = vsize;
    p->rss = (unsigned long long)rss * 4096;
    p->threads = threads;
    p->cpu = 0;

    snprintf(path, sizeof(path), "/proc/%d/comm", pid);
    if (read_text(path, buf, sizeof(buf)))
        buf[strcspn(buf, "\n")] = 0;
    snprintf(p->name, sizeof(p->name), "%.63s", buf[0] ? buf : "[Unnamed Proc]");
    return 1;
}

static void scan_procs(double dt)
{
    memcpy(prev, procs, sizeof(proc_t) * proc_count);
    prev_count = proc_count;
    proc_count = 0;

    DIR *d = opendir("/proc");
    if (!d)
        return;
    struct dirent *de;
    while (proc_count < MAX_PROCS && (de = readdir(d))) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9')
            continue;
        proc_t *p = &procs[proc_count];
        if (!read_proc(atoi(de->d_name), p))
            continue;
        for (int i = 0; i < prev_count && dt > 0; i++) {
            if (prev[i].pid == p->pid && p->ticks >= prev[i].ticks) {
                p->cpu = (float)((p->ticks - prev[i].ticks) / dt);
                break;
            }
        }
        proc_count++;
    }
    closedir(d);
}

static unsigned long long meminfo_value(const char *buf, const char *key)
{
    const char *p = strstr(buf, key);
    return p ? strtoull(p + strlen(key), NULL, 10) : 0;
}

static void scan_system(void)
{
    char buf[1024];
    zen_cpustat_t cs = {0};
    if (zen_cpustat(&cs) >= 0 && cs.ncpu) {
        ncpu = cs.ncpu > MAX_CPUS ? MAX_CPUS : (int)cs.ncpu;
        float sum = 0;
        for (int i = 0; i < ncpu; i++) {
            core_pct[i] = cs.busy_pct[i] > 100 ? 100 : (float)cs.busy_pct[i];
            sum += core_pct[i];
        }
        cpu_total = sum / ncpu;
    }

    read_text("/proc/meminfo", buf, sizeof(buf));
    mem_total = meminfo_value(buf, "MemTotal:");
    mem_free = meminfo_value(buf, "MemAvailable:");

    if (read_text("/proc/loadavg", buf, sizeof(buf))) {
        char a[12], b[12], c[12];
        if (sscanf(buf, "%11s %11s %11s", a, b, c) == 3)
            snprintf(load_avg, sizeof(load_avg), "%s  %s  %s", a, b, c);
    }
    if (read_text("/proc/uptime", buf, sizeof(buf)))
        uptime_s = strtoull(buf, NULL, 10);

    memmove(cpu_hist, cpu_hist + 1, sizeof(float) * (HISTORY - 1));
    memmove(mem_hist, mem_hist + 1, sizeof(float) * (HISTORY - 1));
    cpu_hist[HISTORY - 1] = cpu_total;
    mem_hist[HISTORY - 1] = mem_total ? 100.0f * (mem_total - mem_free) / mem_total : 0;
}

static void read_cpu_model(void)
{
    char buf[1024];
    read_text("/proc/cpuinfo", buf, sizeof(buf));
    char *p = strstr(buf, "model name");
    if (p && (p = strchr(p, ':'))) {
        p += 2;
        p[strcspn(p, "\n")] = 0;
        snprintf(cpu_model, sizeof(cpu_model), "%.63s", p);
    }
}

static int compare_procs(const void *a, const void *b)
{
    const proc_t *x = a, *y = b;
    int r = 0;
    switch (sort_col) {
    case COL_NAME: r = strcasecmp(x->name, y->name); break;
    case COL_STATE: r = x->state - y->state; break;
    case COL_CPU: r = (x->cpu > y->cpu) - (x->cpu < y->cpu); break;
    case COL_MEM: r = (x->rss > y->rss) - (x->rss < y->rss); break;
    case COL_THREADS: r = (x->threads > y->threads) - (x->threads < y->threads); break;
    }
    if (!r)
        return x->pid - y->pid;
    return sort_desc ? -r : r;
}

static int matches(const proc_t *p)
{
    if (!show_kernel && !p->vsize)
        return 0;
    if (!filter[0])
        return 1;
    char pid[16];
    snprintf(pid, sizeof(pid), "%d", p->pid);
    size_t n = strlen(filter);
    for (const char *s = p->name; *s; s++)
        if (!strncasecmp(s, filter, n))
            return 1;
    return strstr(pid, filter) != NULL;
}

static void build_view(void)
{
    qsort(procs, proc_count, sizeof(proc_t), compare_procs);
    visible_count = 0;
    for (int i = 0; i < proc_count; i++)
        if (matches(&procs[i]))
            visible[visible_count++] = i;
}

static int selected_row(void)
{
    for (int i = 0; i < visible_count; i++)
        if (procs[visible[i]].pid == selected)
            return i;
    return -1;
}

static void format_mem(char *out, size_t cap, unsigned long long bytes)
{
    if (!bytes)
        snprintf(out, cap, "-");
    else if (bytes >= 1024ULL * 1024 * 1024)
        snprintf(out, cap, "%.1f GB", bytes / (1024.0 * 1024 * 1024));
    else if (bytes >= 1024 * 1024)
        snprintf(out, cap, "%.1f MB", bytes / (1024.0 * 1024));
    else
        snprintf(out, cap, "%llu KB", bytes / 1024);
}

static const char *state_label(char s)
{
    switch (s) {
    case 'R': return "Running";
    case 'T': return "Stopped";
    case 'Z': return "Zombie";
    default: return "Sleeping";
    }
}

static void column_rects(struct nk_rect b, struct nk_rect *out)
{
    static const float width[COL_COUNT] = {60, 0, 90, 70, 90, 70};
    float fixed = 0;
    for (int i = 0; i < COL_COUNT; i++)
        fixed += width[i];
    float x = b.x;
    for (int i = 0; i < COL_COUNT; i++) {
        float w = i == COL_NAME ? b.w - fixed : width[i];
        out[i] = nk_rect(x, b.y, w, b.h);
        x += w;
    }
}

static void cell(struct nk_context *ctx, struct nk_rect r, const char *s, struct nk_color fg)
{
    const struct nk_user_font *f = ctx->style.font;
    char buf[96];
    float w = 0;
    int len = zicon_nk_fit_text(f, s, r.w - 12, buf, sizeof(buf), &w);
    if (len)
        nk_draw_text(nk_window_get_canvas(ctx), nk_rect(r.x + 6, r.y + (r.h - f->height) / 2, w + 2, f->height),
                     buf, len, f, nk_rgba(0, 0, 0, 0), fg);
}

static int clicked_in(struct nk_context *ctx, struct nk_rect r)
{
    return dialog == DLG_NONE && nk_input_is_mouse_hovering_rect(&ctx->input, r) &&
           nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_LEFT);
}

static void draw_header(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    struct nk_rect b, col[COL_COUNT];
    nk_layout_row_dynamic(ctx, ROW_H, 1);
    if (!nk_widget(&b, ctx))
        return;
    nk_fill_rect(nk_window_get_canvas(ctx), b, 6, TM_SURFACE_2);
    if (row_w > 0) {
        b.x = row_x;
        b.w = row_w;
    }
    column_rects(b, col);
    for (int i = 0; i < COL_COUNT; i++) {
        char label[24];
        snprintf(label, sizeof(label), "%s%s", col_names[i], i != sort_col ? "" : sort_desc ? "  v" : "  ^");
        cell(ctx, col[i], label, i == sort_col ? TM_TEXT_HI : TM_TEXT_DIM);
        if (clicked_in(ctx, col[i])) {
            if (sort_col == i)
                sort_desc = !sort_desc;
            else {
                sort_col = i;
                sort_desc = i == COL_CPU || i == COL_MEM || i == COL_THREADS;
            }
            build_view();
            nk_harp_request_redraw(nh);
        }
    }
}

static void select_pid(int pid);
static void open_actions(int pid);

static void draw_row(nk_harp_t *nh, const proc_t *p, int index)
{
    struct nk_context *ctx = &nh->ctx;
    struct nk_rect b, col[COL_COUNT];
    if (!nk_widget(&b, ctx))
        return;
    row_x = b.x;
    row_w = b.w;

    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    int sel = p->pid == selected;
    int hover = dialog == DLG_NONE && nk_input_is_mouse_hovering_rect(&ctx->input, b);
    if (sel)
        nk_fill_rect(cv, b, 6, TM_ACCENT_LO);
    else if (hover)
        nk_fill_rect(cv, b, 6, TM_SURFACE_3);
    else if (index & 1)
        nk_fill_rect(cv, b, 6, TM_SURFACE);

    if (clicked_in(ctx, b)) {
        select_pid(p->pid);
        nk_harp_request_redraw(nh);
    }
    if (hover && nk_input_is_mouse_pressed(&ctx->input, NK_BUTTON_RIGHT)) {
        select_pid(p->pid);
        open_actions(p->pid);
        nk_harp_request_redraw(nh);
    }

    struct nk_color fg = sel ? TM_TEXT_HI : p->vsize ? TM_TEXT : TM_TEXT_DIM;
    struct nk_color hot = p->cpu >= 50 ? nk_rgb(255, 120, 100) : p->cpu >= 10 ? nk_rgb(245, 190, 80) : fg;
    char s[32];
    column_rects(b, col);
    snprintf(s, sizeof(s), "%d", p->pid);
    cell(ctx, col[COL_PID], s, fg);
    cell(ctx, col[COL_NAME], p->name, fg);
    cell(ctx, col[COL_STATE], state_label(p->state), fg);
    snprintf(s, sizeof(s), "%.1f%%", p->cpu);
    cell(ctx, col[COL_CPU], s, hot);
    format_mem(s, sizeof(s), p->rss);
    cell(ctx, col[COL_MEM], s, fg);
    snprintf(s, sizeof(s), "%u", p->threads);
    cell(ctx, col[COL_THREADS], s, fg);
}

__attribute__((format(printf, 3, 4)))
static void labelf(struct nk_context *ctx, nk_flags align, const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    nk_label(ctx, buf, align);
}

static const proc_t *find_proc(int pid)
{
    for (int i = 0; i < proc_count; i++)
        if (procs[i].pid == pid)
            return &procs[i];
    return NULL;
}

static void select_pid(int pid)
{
    selected = pid;
    armed = ARM_NONE;
    status[0] = 0;
}

static void read_details(int pid)
{
    char path[48];
    char *links[] = {detail_exe, detail_cwd};
    const char *names[] = {"exe", "cwd"};
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "/proc/%d/%s", pid, names[i]);
        ssize_t n = readlink(path, links[i], 255);
        links[i][n > 0 ? n : 0] = 0;
    }
    snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
    size_t n = read_text(path, detail_cmd, sizeof(detail_cmd));
    for (size_t i = 0; i + 1 < n; i++)
        if (!detail_cmd[i])
            detail_cmd[i] = ' ';
}

static void open_actions(int pid)
{
    dialog = DLG_ACTIONS;
    dialog_pid = pid;
    armed = ARM_NONE;
    read_details(pid);
}

static int allowed(const proc_t *p)
{
    if (!p)
        snprintf(status, sizeof(status), "Select a process first");
    else if (!p->vsize)
        snprintf(status, sizeof(status), "Kernel tasks are protected");
    else
        return 1;
    return 0;
}

static void send_signal(const proc_t *p, int sig, const char *what)
{
    if (zen_kill(p->pid, sig) < 0)
        snprintf(status, sizeof(status), "Could not send %s to %.40s", what, p->name);
    else
        snprintf(status, sizeof(status), "Sent %s to %.40s (%d)", what, p->name, p->pid);
    armed = ARM_NONE;
}

static int confirmed(int action, int pid)
{
    if (armed == action && armed_pid == pid) {
        armed = ARM_NONE;
        return 1;
    }
    armed = action;
    armed_pid = pid;
    return 0;
}

static int kill_tree(int pid, int depth)
{
    int killed = 0;
    for (int i = 0; i < proc_count && depth < 32; i++)
        if (procs[i].ppid == pid && procs[i].pid != pid)
            killed += kill_tree(procs[i].pid, depth + 1);
    const proc_t *p = find_proc(pid);
    if (p && p->vsize && pid != (int)getpid() && zen_kill(pid, SIG_KILL) >= 0)
        killed++;
    return killed;
}

static int spawn_line(const char *line)
{
    char buf[256], path[256];
    char *argv[MAX_ARGS + 1];
    int argc = 0;
    snprintf(buf, sizeof(buf), "%s", line);
    for (char *t = strtok(buf, " "); t && argc < MAX_ARGS; t = strtok(NULL, " "))
        argv[argc++] = t;
    argv[argc] = NULL;
    if (!argc)
        return 0;
    if (!strchr(argv[0], '/')) {
        snprintf(path, sizeof(path), "/bin/%s", argv[0]);
        argv[0] = path;
    }
    int pid = zen_spawn(argv[0], argv);
    if (pid > 0)
        snprintf(status, sizeof(status), "Started %.60s (%d)", argv[0], pid);
    else
        snprintf(status, sizeof(status), "Could not start %.60s", argv[0]);
    return pid > 0;
}

static void toggle_suspend(const proc_t *p)
{
    if (!allowed(p))
        return;
    int stopped = p->state == 'T';
    send_signal(p, stopped ? SIG_CONT : SIG_STOP, stopped ? "CONT" : "STOP");
}

static void action_bar(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    const proc_t *p = find_proc(selected);
    int stopped = p && p->state == 'T';
    int kill_armed = p && armed == ARM_KILL && armed_pid == p->pid;
    int tree_armed = p && armed == ARM_TREE && armed_pid == p->pid;

    nk_layout_row_dynamic(ctx, 34, 5);
    if (zicon_nk_button_label(ctx, stopped ? "play" : "pause", ZICON_NK_SMALL,
                              stopped ? "Resume" : "Suspend", NK_TEXT_CENTERED)) {
        toggle_suspend(p);
        nk_harp_request_redraw(nh);
    }
    if (zicon_nk_button_label(ctx, "x-circle", ZICON_NK_SMALL, "End task", NK_TEXT_CENTERED)) {
        if (allowed(p))
            send_signal(p, SIG_TERM, "TERM");
        nk_harp_request_redraw(nh);
    }
    if (zicon_nk_button_label(ctx, "stop", ZICON_NK_SMALL, kill_armed ? "Confirm?" : "Force kill",
                              NK_TEXT_CENTERED)) {
        if (allowed(p) && confirmed(ARM_KILL, p->pid))
            send_signal(p, SIG_KILL, "KILL");
        nk_harp_request_redraw(nh);
    }
    if (zicon_nk_button_label(ctx, "trash", ZICON_NK_SMALL, tree_armed ? "Confirm?" : "Kill tree",
                              NK_TEXT_CENTERED)) {
        if (allowed(p) && confirmed(ARM_TREE, p->pid))
            snprintf(status, sizeof(status), "Killed %d tasks", kill_tree(p->pid, 0));
        nk_harp_request_redraw(nh);
    }
    if (zicon_nk_button_label(ctx, "info", ZICON_NK_SMALL, "Signals", NK_TEXT_CENTERED)) {
        if (p)
            open_actions(p->pid);
        else
            allowed(p);
        nk_harp_request_redraw(nh);
    }
}

static void detail_row(struct nk_context *ctx, const char *key, const char *value)
{
    nk_layout_row_template_begin(ctx, 18);
    nk_layout_row_template_push_static(ctx, 80);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    nk_label_colored(ctx, key, NK_TEXT_LEFT, TM_TEXT_DIM);
    nk_label(ctx, value[0] ? value : "-", NK_TEXT_LEFT);
}

static void section(struct nk_context *ctx, const char *title)
{
    struct nk_rect b;
    nk_layout_row_dynamic(ctx, 22, 1);
    if (!nk_widget(&b, ctx))
        return;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    float tw = zicon_nk_text_w(f, title, (int)strlen(title));
    nk_draw_text(cv, nk_rect(b.x, b.y + (b.h - f->height) / 2, tw + 2, f->height), title, (int)strlen(title), f,
                 nk_rgba(0, 0, 0, 0), TM_ACCENT_HI);
    nk_stroke_line(cv, b.x + tw + 10, b.y + b.h / 2, b.x + b.w, b.y + b.h / 2, 1, TM_SURFACE_3);
}

static void actions_body(nk_harp_t *nh, const proc_t *p)
{
    struct nk_context *ctx = &nh->ctx;
    char info[96];

    nk_layout_row_dynamic(ctx, 22, 1);
    nk_label_colored(ctx, p->name, NK_TEXT_LEFT, TM_TEXT_HI);

    snprintf(info, sizeof(info), "%d  (parent %d)", p->pid, p->ppid);
    detail_row(ctx, "PID", info);
    snprintf(info, sizeof(info), "%s, %u thread%s, CPU time %.2f s", state_label(p->state), p->threads,
             p->threads == 1 ? "" : "s", p->ticks / 100.0);
    detail_row(ctx, "Status", info);
    detail_row(ctx, "Path", detail_exe);
    detail_row(ctx, "Folder", detail_cwd);
    detail_row(ctx, "Command", detail_cmd);

    section(ctx, "Send signal");
    nk_layout_row_dynamic(ctx, 28, 5);
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
        struct nk_style_button style = ctx->style.button;
        if (signals[i].num == SIG_KILL) {
            style.normal = nk_style_item_color(nk_rgb(122, 36, 40));
            style.hover = nk_style_item_color(nk_rgb(165, 48, 52));
        }
        if (nk_button_label_styled(ctx, &style, signals[i].name) && allowed(p))
            send_signal(p, signals[i].num, signals[i].name);
    }

    section(ctx, "Actions");
    nk_layout_row_dynamic(ctx, 32, 3);
    int restart_armed = armed == ARM_RESTART && armed_pid == p->pid;
    if (nk_button_label(ctx, restart_armed ? "Confirm?" : "Restart")) {
        if (allowed(p) && detail_exe[0] && confirmed(ARM_RESTART, p->pid)) {
            char line[256];
            const char *args = strchr(detail_cmd, ' ');
            snprintf(line, sizeof(line), "%.180s%.70s", detail_exe, args ? args : "");
            if (zen_kill(p->pid, SIG_KILL) >= 0)
                spawn_line(line);
            dialog = DLG_NONE;
        }
    }
    if (nk_button_label(ctx, "Open location")) {
        char dir[256];
        snprintf(dir, sizeof(dir), "%s", detail_exe);
        char *slash = strrchr(dir, '/');
        if (slash) {
            slash[slash == dir] = 0;
            char *argv[] = {(char *)"/bin/qtfm", dir, NULL};
            zen_spawn(argv[0], argv);
            dialog = DLG_NONE;
        }
    }
    if (nk_button_label(ctx, "Close"))
        dialog = DLG_NONE;
    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label(ctx, status, NK_TEXT_LEFT);
}

static void draw_dialog(nk_harp_t *nh)
{
    if (dialog == DLG_NONE)
        return;
    struct nk_context *ctx = &nh->ctx;
    const proc_t *p = NULL;
    if (dialog == DLG_ACTIONS && !(p = find_proc(dialog_pid))) {
        dialog = DLG_NONE;
        return;
    }
    float w = 480, h = dialog == DLG_RUN ? 150 : 430;
    if (h > nh->win->h - 24)
        h = nh->win->h - 24;
    struct nk_rect r = nk_rect((nh->win->w - w) / 2, (nh->win->h - h) / 2, w, h);
    if (!nk_popup_begin(ctx, NK_POPUP_STATIC, dialog == DLG_RUN ? "New task" : "Process",
                        NK_WINDOW_BORDER | NK_WINDOW_TITLE, r)) {
        dialog = DLG_NONE;
        return;
    }
    if (dialog == DLG_RUN) {
        nk_layout_row_dynamic(ctx, 30, 1);
        nk_flags ev = nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD | NK_EDIT_SIG_ENTER, command,
                                                     sizeof(command), nk_filter_default);
        nk_layout_row_dynamic(ctx, 30, 2);
        if (nk_button_label(ctx, "Run") || (ev & NK_EDIT_COMMITED)) {
            if (spawn_line(command))
                dialog = DLG_NONE;
        }
        if (nk_button_label(ctx, "Cancel"))
            dialog = DLG_NONE;
    } else {
        actions_body(nh, p);
    }
    if (dialog == DLG_NONE) {
        nk_popup_close(ctx);
        nk_harp_request_redraw(nh);
    }
    nk_popup_end(ctx);
}

static void draw_processes(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;

    nk_layout_row_template_begin(ctx, 32);
    nk_layout_row_template_push_static(ctx, 24);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_push_static(ctx, 150);
    nk_layout_row_template_end(ctx);
    zicon_nk_icon(ctx, "search", ZICON_NK_SMALL, TM_TEXT_DIM);
    char old[sizeof(filter)];
    memcpy(old, filter, sizeof(filter));
    nk_bool old_kernel = show_kernel;
    nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, filter, sizeof(filter), nk_filter_default);
    nk_checkbox_label(ctx, "Kernel tasks", &show_kernel);
    if (strcmp(old, filter) || old_kernel != show_kernel) {
        build_view();
        nk_harp_request_redraw(nh);
    }

    action_bar(nh);
    draw_header(nh);

    float list_h = nh->win->h - 196.0f;
    nk_layout_row_dynamic(ctx, list_h, 1);
    int row = selected_row();
    if (scroll_to_selected && row >= 0) {
        int stride = ROW_H + (int)ctx->style.window.spacing.y;
        int y = row * stride - (int)list_h / 2;
        nk_group_set_scroll(ctx, "procs", 0, y > 0 ? (nk_uint)y : 0);
    }
    scroll_to_selected = 0;

    struct nk_list_view view;
    if (nk_list_view_begin(ctx, &view, "procs", NK_WINDOW_BORDER, ROW_H, visible_count)) {
        nk_layout_row_dynamic(ctx, ROW_H, 1);
        for (int i = view.begin; i < view.end && i < visible_count; i++)
            draw_row(nh, &procs[visible[i]], i);
        nk_list_view_end(&view);
    }

    nk_layout_row_dynamic(ctx, 20, 1);
    if (status[0])
        nk_label(ctx, status, NK_TEXT_LEFT);
    else
        labelf(ctx, NK_TEXT_LEFT, "%d of %d tasks   CPU %.0f%%   Right-click a task for more", visible_count,
               proc_count, cpu_total);
}

static void draw_chart(struct nk_context *ctx, const float *data)
{
    nk_layout_row_dynamic(ctx, 110, 1);
    if (nk_chart_begin_colored(ctx, NK_CHART_LINES, TM_ACCENT_HI, TM_TEXT_HI, HISTORY, 0, 100)) {
        for (int i = 0; i < HISTORY; i++)
            nk_chart_push(ctx, data[i]);
        nk_chart_end(ctx);
    }
}

static void draw_performance(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    nk_layout_row_dynamic(ctx, nh->win->h - 56.0f, 1);
    if (!nk_group_begin(ctx, "perf", 0))
        return;

    zicon_nk_label(ctx, "gauge", ZICON_NK_SMALL, cpu_model, NK_TEXT_LEFT, TM_TEXT);
    nk_layout_row_dynamic(ctx, 20, 1);
    labelf(ctx, NK_TEXT_LEFT, "CPU %.0f%%   %d core%s", cpu_total, ncpu, ncpu == 1 ? "" : "s");
    draw_chart(ctx, cpu_hist);

    for (int i = 0; i < ncpu; i++) {
        nk_layout_row_template_begin(ctx, 14);
        nk_layout_row_template_push_static(ctx, 60);
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, 50);
        nk_layout_row_template_end(ctx);
        labelf(ctx, NK_TEXT_LEFT, "Core %d", i);
        nk_size v = (nk_size)core_pct[i];
        nk_progress(ctx, &v, 100, NK_FIXED);
        labelf(ctx, NK_TEXT_RIGHT, "%.0f%%", core_pct[i]);
    }

    nk_layout_row_dynamic(ctx, 20, 1);
    labelf(ctx, NK_TEXT_LEFT, "Memory %llu MB used of %llu MB   (%.0f%%)",
              (mem_total - mem_free) / 1024, mem_total / 1024, mem_hist[HISTORY - 1]);
    draw_chart(ctx, mem_hist);

    nk_layout_row_dynamic(ctx, 20, 1);
    labelf(ctx, NK_TEXT_LEFT, "Uptime %llu:%02llu:%02llu   Tasks %d   Load %s",
              uptime_s / 3600, uptime_s / 60 % 60, uptime_s % 60, proc_count, load_avg);
    nk_group_end(ctx);
}

static void handle_keys(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    int step = nk_input_is_key_pressed(&ctx->input, NK_KEY_DOWN) -
               nk_input_is_key_pressed(&ctx->input, NK_KEY_UP);
    if (dialog != DLG_NONE || page != PAGE_PROCS)
        return;
    if (nk_input_is_key_pressed(&ctx->input, NK_KEY_ENTER) && find_proc(selected)) {
        open_actions(selected);
        nk_harp_request_redraw(nh);
        return;
    }
    if (!step || !visible_count)
        return;
    int row = selected_row();
    row = row < 0 ? 0 : row + step;
    if (row < 0)
        row = 0;
    if (row >= visible_count)
        row = visible_count - 1;
    select_pid(procs[visible[row]].pid);
    scroll_to_selected = 1;
    nk_harp_request_redraw(nh);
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
    if (!harp_online()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return 1;
    }
    char font_path[640];
    if (!harp_configured_font_path(font_path, sizeof(font_path)) || !font_path[0])
        snprintf(font_path, sizeof(font_path), "/lib/fonts/default.ttf");
    nk_harp_t *nh = nk_harp_init("Process Manager", 100, 60, WIN_W, WIN_H, font_path);
    if (!nh)
        return 1;
    nk_harp_set_resizable(nh, 600, 360);

    nh->ctx.style.chart.background = nk_style_item_color(nk_rgb(4, 5, 7));
    nh->ctx.style.chart.border_color = nk_rgb(110, 118, 134);
    nh->ctx.style.chart.border = 1.0f;
    nh->ctx.style.chart.padding = nk_vec2(6, 6);
    nh->ctx.style.progress.normal = nk_style_item_color(nk_rgb(4, 5, 7));
    nh->ctx.style.progress.border_color = nk_rgb(110, 118, 134);
    nh->ctx.style.progress.border = 1.0f;

    read_cpu_model();
    scan_system();
    scan_procs(0);
    build_view();
    unsigned long long last = now_ms();

    while (!nh->close_req) {
        nk_harp_feed_events(nh);

        unsigned long long now = now_ms();
        if (now - last >= REFRESH_MS) {
            scan_system();
            scan_procs((now - last) / 1000.0);
            build_view();
            last = now;
            nk_harp_request_redraw(nh);
        }

        if (nk_begin(&nh->ctx, "procman", nk_rect(0, 0, nh->win->w, nh->win->h), NK_WINDOW_NO_SCROLLBAR)) {
            handle_keys(nh);
            nk_layout_row_static(&nh->ctx, 32, 140, 3);
            static const char *tabs[] = {"Processes", "Performance"};
            static const char *icons[] = {"list", "gauge"};
            for (int i = 0; i < 2; i++) {
                nk_bool on = page == i;
                if (zicon_nk_selectable(&nh->ctx, icons[i], ZICON_NK_SMALL, tabs[i], NK_TEXT_CENTERED, &on)) {
                    page = i;
                    nk_harp_request_redraw(nh);
                }
            }
            if (nk_button_label(&nh->ctx, "New task")) {
                dialog = DLG_RUN;
                nk_harp_request_redraw(nh);
            }
            if (page == PAGE_PROCS)
                draw_processes(nh);
            else
                draw_performance(nh);
            draw_dialog(nh);
        }
        nk_end(&nh->ctx);
        nh->ctx.input.keyboard.keys[NK_KEY_UP].down = 0;
        nh->ctx.input.keyboard.keys[NK_KEY_DOWN].down = 0;
        nh->ctx.input.keyboard.keys[NK_KEY_ENTER].down = 0;

        nk_harp_render(nh);
        nk_harp_flush(nh);
        zen_sleep_ms(10);
    }

    nk_harp_free(nh);
    return 0;
}
