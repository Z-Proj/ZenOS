/**
 * 
 * @file : zen.c
 * @brief : Zen - package manager with multi-source HTTPS repositories, hash verification and upgrades.
 * 
 * MIT License
 * 
 * Copyright (c) 2026 Rishies2010
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * 
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 * 
 * @author : Rishies2010
 * @copyright (c) 2026
 * 
 */

#include "../../include/zhttp.h"
#include <sys/stat.h>

#define ETC_DIR "/etc/zen"
#define SRC_FILE ETC_DIR "/sources"
#define DB_FILE ETC_DIR "/installed"
#define CACHE_FILE ETC_DIR "/index"
#define INSTALL_DIR "/bin"
#define DEFAULT_SOURCE "https://github.com/Z-Proj/ZenOS/releases/download/packages"
#define MAX_INDEX (8 * 1024 * 1024)

typedef struct {
    char name[64], ver[32], sha[65], base[256], dir[128], desc[160];
    long size;
} pkg_t;

typedef struct {
    char *buf;
    size_t len, cap;
} mem_t;

typedef struct {
    int fd, status, quiet, pct;
    long got, total;
    const char *path, *label;
    br_sha256_context sha;
} dl_t;

static void ensure_dirs(void)
{
    mkdir("/etc", 0755);
    mkdir(ETC_DIR, 0755);
}

static char *slurp0(const char *path, size_t *len)
{
    size_t n = 0;
    char *b = zh_slurp(path, &n);
    if (!b) return NULL;
    char *r = realloc(b, n + 1);
    if (!r) { free(b); return NULL; }
    r[n] = 0;
    if (len) *len = n;
    return r;
}

static int write_file(const char *path, const void *data, size_t n)
{
    ensure_dirs();
    zh_create(path);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    int rc = n ? zh_fd_write(&fd, data, n) : 0;
    close(fd);
    return rc;
}

static int ci_contains(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++)
        if (!zh_ncase(hay, needle, n) && strlen(hay) >= n) return 1;
    return 0;
}

static int valid_name(const char *s)
{
    if (!*s || strlen(s) >= 64 || s[0] == '.') return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_' || *s == '.' || *s == '+')) return 0;
    return 1;
}

static int is_url(const char *s)
{
    return !strncmp(s, "http://", 7) || !strncmp(s, "https://", 8);
}

static int head_ok(void *c, const zh_res *r)
{
    dl_t *d = c;
    d->status = r->status;
    if (r->status != 200) return 1;
    if (d->total <= 0 && r->clen > 0) d->total = r->clen;
    if (d->path) {
        zh_create(d->path);
        d->fd = open(d->path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (d->fd < 0) {
            d->status = -1;
            return 1;
        }
    }
    return 0;
}

static int mem_sink(void *c, const void *b, size_t n)
{
    mem_t *m = c;
    if (m->len + n + 1 > MAX_INDEX) return -1;
    if (m->len + n + 1 > m->cap) {
        size_t nc = m->cap ? m->cap : 4096;
        while (nc < m->len + n + 1) nc *= 2;
        char *nb = realloc(m->buf, nc);
        if (!nb) return -1;
        m->buf = nb;
        m->cap = nc;
    }
    memcpy(m->buf + m->len, b, n);
    m->len += n;
    m->buf[m->len] = 0;
    return 0;
}

static int file_sink(void *c, const void *b, size_t n)
{
    dl_t *d = c;
    if (zh_fd_write(&d->fd, b, n)) return -1;
    br_sha256_update(&d->sha, b, n);
    d->got += (long)n;
    if (!d->quiet) {
        if (d->total > 0) {
            int p = (int)(d->got * 100 / d->total);
            if (p != d->pct) {
                d->pct = p;
                printf("\r  %s %3d%%", d->label, p);
                fflush(stdout);
            }
        } else if (d->got / 65536 != d->pct) {
            d->pct = (int)(d->got / 65536);
            printf("\r  %s %ld KB", d->label, d->got / 1024);
            fflush(stdout);
        }
    }
    return 0;
}

static int report(int e, int status, const zh_res *r, const char *url)
{
    if (e == ZH_E_ABORT) {
        if (status > 0) fprintf(stderr, "zen: HTTP %d for %s\n", status, url);
        else fprintf(stderr, "zen: cannot write local file\n");
    } else if (e) fprintf(stderr, "zen: %s (%s)\n", r->err, url);
    return e ? -1 : 0;
}

static int fetch_mem(const char *url, mem_t *m)
{
    dl_t d;
    zh_req q;
    zh_res r;
    memset(&d, 0, sizeof d);
    memset(&q, 0, sizeof q);
    memset(m, 0, sizeof *m);
    d.fd = -1;
    q.url = url;
    q.follow = 1;
    q.maxredir = 10;
    q.ua = "zen/2";
    q.sink = mem_sink;
    q.sink_ctx = m;
    q.on_head = head_ok;
    q.head_ctx = &d;
    int e = zh_fetch(&q, &r);
    if (report(e, d.status, &r, url)) {
        free(m->buf);
        memset(m, 0, sizeof *m);
        return -1;
    }
    if (!m->buf) mem_sink(m, "", 0);
    return 0;
}

static int fetch_file(const char *url, const char *dest, const char *want_sha, long want_size, int quiet, const char *label, char *got_sha)
{
    char part[300];
    unsigned char dig[32];
    dl_t d;
    zh_req q;
    zh_res r;
    snprintf(part, sizeof part, "%s.part", dest);
    memset(&d, 0, sizeof d);
    memset(&q, 0, sizeof q);
    d.fd = -1;
    d.pct = -1;
    d.quiet = quiet;
    d.total = want_size;
    d.path = part;
    d.label = label;
    br_sha256_init(&d.sha);
    q.url = url;
    q.follow = 1;
    q.maxredir = 10;
    q.ua = "zen/2";
    q.sink = file_sink;
    q.sink_ctx = &d;
    q.on_head = head_ok;
    q.head_ctx = &d;
    int e = zh_fetch(&q, &r);
    if (d.fd >= 0) close(d.fd);
    if (!quiet && d.pct >= 0) printf("\n");
    if (report(e, d.status, &r, url)) {
        unlink(part);
        return -1;
    }
    br_sha256_out(&d.sha, dig);
    for (int i = 0; i < 32; i++) sprintf(got_sha + 2 * i, "%02x", dig[i]);
    if (want_size > 0 && d.got != want_size) {
        fprintf(stderr, "zen: size mismatch (%ld/%ld bytes)\n", d.got, want_size);
        unlink(part);
        return -1;
    }
    if (want_sha && strcmp(want_sha, got_sha)) {
        fprintf(stderr, "zen: sha256 mismatch, refusing to install\n");
        unlink(part);
        return -1;
    }
    unlink(dest);
    if (rename(part, dest) < 0) {
        fprintf(stderr, "zen: cannot move into place: %s\n", dest);
        unlink(part);
        return -1;
    }
    return 0;
}

static int parse_index_line(const char *line, pkg_t *p)
{
    memset(p, 0, sizeof *p);
    int n = sscanf(line, "%63s %31s %ld %64s %255s %127s %159[^\n]", p->name, p->ver, &p->size, p->sha, p->base, p->dir, p->desc);
    return n >= 6 && p->name[0] != '#';
}

static int each_line(char *text, int (*cb)(const char *line, void *ctx), void *ctx)
{
    char line[640];
    char *s = text;
    while (s && *s) {
        char *nl = strchr(s, '\n');
        size_t n = nl ? (size_t)(nl - s) : strlen(s);
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, s, n);
        line[n] = 0;
        if (n && line[n - 1] == '\r') line[n - 1] = 0;
        if (line[0] && cb(line, ctx)) return 1;
        s = nl ? nl + 1 : NULL;
    }
    return 0;
}

typedef struct {
    const char *name;
    pkg_t *out;
    int found;
} find_t;

static int find_cb(const char *line, void *c)
{
    find_t *f = c;
    pkg_t p;
    if (!parse_index_line(line, &p) || strcmp(p.name, f->name)) return 0;
    *f->out = p;
    f->found = 1;
    return 1;
}

static int load_cache(char **out)
{
    *out = slurp0(CACHE_FILE, NULL);
    return *out ? 0 : -1;
}

static int find_pkg(const char *name, pkg_t *p)
{
    char *c;
    if (load_cache(&c)) return 0;
    find_t f = {name, p, 0};
    each_line(c, find_cb, &f);
    free(c);
    return f.found;
}

static char *load_sources(void)
{
    char *s = slurp0(SRC_FILE, NULL);
    if (s && strchr(s, 'h')) return s;
    free(s);
    s = malloc(sizeof DEFAULT_SOURCE + 2);
    if (s) snprintf(s, sizeof DEFAULT_SOURCE + 2, "%s\n", DEFAULT_SOURCE);
    return s;
}

typedef struct {
    mem_t out;
    const char *base;
    int count;
} upd_t;

static int upd_cb(const char *line, void *c)
{
    upd_t *u = c;
    pkg_t p;
    char row[900];
    if (line[0] == '#') return 0;
    memset(&p, 0, sizeof p);
    int n = sscanf(line, "%63s %31s %ld %64s %127s %159[^\n]", p.name, p.ver, &p.size, p.sha, p.dir, p.desc);
    if (n < 5 || !valid_name(p.name)) return 0;
    int l = snprintf(row, sizeof row, "%s %s %ld %s %s %s %s\n", p.name, p.ver, p.size, p.sha, u->base, p.dir, p.desc);
    if (l > 0 && (size_t)l < sizeof row) mem_sink(&u->out, row, (size_t)l);
    u->count++;
    return 0;
}

static int cmd_update(void)
{
    char *src = load_sources();
    if (!src) return 1;
    upd_t u;
    memset(&u, 0, sizeof u);
    char *s = src;
    int ok = 0;
    while (*s) {
        char *nl = strchr(s, '\n');
        if (nl) *nl = 0;
        char *b = s;
        while (*b == ' ' || *b == '\t' || *b == '\r') b++;
        size_t bl = strlen(b);
        while (bl && (b[bl - 1] == '/' || b[bl - 1] == ' ' || b[bl - 1] == '\r')) b[--bl] = 0;
        if (is_url(b) && bl < 256) {
            char url[300];
            mem_t m;
            snprintf(url, sizeof url, "%s/index.txt", b);
            printf("zen: fetching %s\n", url);
            if (!fetch_mem(url, &m)) {
                u.base = b;
                int before = u.count;
                each_line(m.buf, upd_cb, &u);
                printf("zen:   %d packages\n", u.count - before);
                ok++;
                free(m.buf);
            }
        }
        if (!nl) break;
        s = nl + 1;
    }
    int rc = 1;
    if (ok) {
        if (!u.out.buf) mem_sink(&u.out, "", 0);
        rc = write_file(CACHE_FILE, u.out.buf, u.out.len) ? 1 : 0;
        if (!rc) printf("zen: %d packages indexed\n", u.count);
    } else fprintf(stderr, "zen: no source reachable, cache unchanged\n");
    free(u.out.buf);
    free(src);
    return rc;
}

static int ensure_cache(void)
{
    char *c;
    if (!load_cache(&c)) { free(c); return 0; }
    return cmd_update();
}

typedef struct {
    char name[64], ver[32], sha[65], path[200];
} rec_t;

typedef struct {
    const char *name;
    rec_t *out;
    int found;
} dbfind_t;

static int rec_parse(const char *line, rec_t *r)
{
    memset(r, 0, sizeof *r);
    return sscanf(line, "%63s %31s %64s %199s", r->name, r->ver, r->sha, r->path) == 4;
}

static int dbfind_cb(const char *line, void *c)
{
    dbfind_t *f = c;
    rec_t r;
    if (!rec_parse(line, &r) || strcmp(r.name, f->name)) return 0;
    *f->out = r;
    f->found = 1;
    return 1;
}

static int db_get(const char *name, rec_t *r)
{
    char *t = slurp0(DB_FILE, NULL);
    if (!t) return 0;
    dbfind_t f = {name, r, 0};
    each_line(t, dbfind_cb, &f);
    free(t);
    return f.found;
}

typedef struct {
    mem_t out;
    const char *skip;
} dbrw_t;

static int dbrw_cb(const char *line, void *c)
{
    dbrw_t *w = c;
    rec_t r;
    if (!rec_parse(line, &r) || !strcmp(r.name, w->skip)) return 0;
    mem_sink(&w->out, line, strlen(line));
    mem_sink(&w->out, "\n", 1);
    return 0;
}

static int db_update(const char *name, const rec_t *add)
{
    dbrw_t w;
    memset(&w, 0, sizeof w);
    w.skip = name;
    char *t = slurp0(DB_FILE, NULL);
    if (t) each_line(t, dbrw_cb, &w);
    free(t);
    if (add) {
        char row[400];
        int l = snprintf(row, sizeof row, "%s %s %s %s\n", add->name, add->ver, add->sha, add->path);
        mem_sink(&w.out, row, (size_t)l);
    }
    if (!w.out.buf) mem_sink(&w.out, "", 0);
    int rc = write_file(DB_FILE, w.out.buf, w.out.len);
    free(w.out.buf);
    return rc;
}

static void mkdir_p(const char *path)
{
    char t[300];
    snprintf(t, sizeof t, "%s", path);
    for (char *c = t + 1; *c; c++) {
        if (*c != '/') continue;
        *c = 0;
        mkdir(t, 0755);
        *c = '/';
    }
    mkdir(t, 0755);
}

static int install_url(const char *url, const char *name, const char *destdir, const char *ver, const char *want_sha, long size)
{
    char dest[300], got[65];
    snprintf(dest, sizeof dest, "%s/%s", destdir, name);
    printf("zen: installing %s -> %s\n", name, dest);
    mkdir_p(destdir);
    if (fetch_file(url, dest, want_sha, size, 0, name, got)) return 1;
    rec_t r;
    memset(&r, 0, sizeof r);
    snprintf(r.name, sizeof r.name, "%s", name);
    snprintf(r.ver, sizeof r.ver, "%s", ver);
    snprintf(r.sha, sizeof r.sha, "%s", got);
    snprintf(r.path, sizeof r.path, "%s", dest);
    if (db_update(name, &r)) fprintf(stderr, "zen: warning: cannot record install\n");
    printf("zen: installed %s %s\n", name, ver);
    return 0;
}

static int install_one(const char *arg, const char *destdir)
{
    if (is_url(arg)) {
        char name[64];
        zh_basename(arg, name, sizeof name);
        if (!valid_name(name)) { fprintf(stderr, "zen: cannot derive a package name from %s\n", arg); return 1; }
        fprintf(stderr, "zen: warning: %s is not in a signed index, installing unverified\n", arg);
        return install_url(arg, name, destdir ? destdir : INSTALL_DIR, "url", NULL, 0);
    }
    if (!valid_name(arg)) { fprintf(stderr, "zen: invalid package name '%s'\n", arg); return 1; }
    if (ensure_cache()) return 1;
    pkg_t p;
    if (!find_pkg(arg, &p)) { fprintf(stderr, "zen: package '%s' not found (try: zen update)\n", arg); return 1; }
    char url[600];
    snprintf(url, sizeof url, "%s/%s", p.base, p.name);
    const char *dir = destdir ? destdir : (strcmp(p.dir, "-") ? p.dir : INSTALL_DIR);
    return install_url(url, p.name, dir, p.ver, p.sha, p.size);
}

static int cmd_install(int argc, char **argv)
{
    const char *dir = NULL;
    int rc = 0, n = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) { dir = argv[++i]; continue; }
        n++;
        rc |= install_one(argv[i], dir);
    }
    if (!n) { fprintf(stderr, "zen: install needs a package name or URL\n"); return 1; }
    return rc;
}

static int cmd_remove(int argc, char **argv)
{
    int rc = 0;
    if (argc < 1) { fprintf(stderr, "zen: remove needs a package name\n"); return 1; }
    for (int i = 0; i < argc; i++) {
        rec_t r;
        if (!db_get(argv[i], &r)) { fprintf(stderr, "zen: %s is not installed by zen\n", argv[i]); rc = 1; continue; }
        if (unlink(r.path) < 0) printf("zen: %s already gone\n", r.path);
        db_update(argv[i], NULL);
        printf("zen: removed %s\n", argv[i]);
    }
    return rc;
}

typedef struct {
    int mode;
    const char *term;
    int n;
} list_t;

static int list_cb(const char *line, void *c)
{
    list_t *l = c;
    pkg_t p;
    rec_t r;
    if (!parse_index_line(line, &p)) return 0;
    if (l->term && !ci_contains(p.name, l->term) && !ci_contains(p.desc, l->term)) return 0;
    int inst = db_get(p.name, &r);
    printf("%-18s %-12s %s%s\n", p.name, p.ver, inst ? (strcmp(r.sha, p.sha) ? "[upgrade] " : "[installed] ") : "", p.desc);
    l->n++;
    return 0;
}

static int cmd_list(const char *term)
{
    if (ensure_cache()) return 1;
    char *c;
    if (load_cache(&c)) return 1;
    list_t l = {0, term, 0};
    each_line(c, list_cb, &l);
    free(c);
    if (!l.n) puts("zen: no matching packages");
    return 0;
}

static int cmd_installed(void)
{
    char *t = slurp0(DB_FILE, NULL);
    if (!t) { puts("zen: nothing installed"); return 0; }
    char *s = t;
    int n = 0;
    while (*s) {
        char *nl = strchr(s, '\n');
        if (nl) *nl = 0;
        rec_t r;
        if (rec_parse(s, &r)) { printf("%-18s %-12s %s\n", r.name, r.ver, r.path); n++; }
        if (!nl) break;
        s = nl + 1;
    }
    if (!n) puts("zen: nothing installed");
    free(t);
    return 0;
}

static int cmd_info(const char *name)
{
    if (ensure_cache()) return 1;
    pkg_t p;
    if (!find_pkg(name, &p)) { fprintf(stderr, "zen: package '%s' not found\n", name); return 1; }
    rec_t r;
    int inst = db_get(name, &r);
    printf("name:    %s\nversion: %s\nsize:    %ld bytes\nsha256:  %s\nsource:  %s\ninfo:    %s\nstatus:  %s\n",
           p.name, p.ver, p.size, p.sha, p.base, p.desc,
           inst ? (strcmp(r.sha, p.sha) ? "installed, upgrade available" : "installed, up to date") : "not installed");
    return 0;
}

static int cmd_upgrade(int argc, char **argv)
{
    if (cmd_update()) return 1;
    char *t = slurp0(DB_FILE, NULL);
    if (!t) { puts("zen: nothing installed"); return 0; }
    int rc = 0, n = 0;
    char *s = t;
    while (*s) {
        char *nl = strchr(s, '\n');
        if (nl) *nl = 0;
        rec_t r;
        pkg_t p;
        int want = argc == 0;
        for (int i = 0; i < argc; i++) if (rec_parse(s, &r) && !strcmp(r.name, argv[i])) want = 1;
        if (want && rec_parse(s, &r) && strcmp(r.ver, "url") && find_pkg(r.name, &p) && strcmp(p.sha, r.sha)) {
            char url[600], dir[200];
            snprintf(url, sizeof url, "%s/%s", p.base, p.name);
            snprintf(dir, sizeof dir, "%s", r.path);
            char *slash = strrchr(dir, '/');
            if (slash && slash != dir) *slash = 0; else snprintf(dir, sizeof dir, "/");
            rc |= install_url(url, p.name, dir, p.ver, p.sha, p.size);
            n++;
        }
        if (!nl) break;
        s = nl + 1;
    }
    if (!n) puts("zen: everything is up to date");
    free(t);
    return rc;
}

static int cmd_fetch(int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "zen: fetch needs a URL\n"); return 1; }
    char name[300], got[65];
    if (argc >= 2) snprintf(name, sizeof name, "%s", argv[1]);
    else zh_basename(argv[0], name, sizeof name);
    if (fetch_file(argv[0], name, NULL, 0, 0, name, got)) return 1;
    printf("zen: saved %s\nzen: sha256 %s\n", name, got);
    return 0;
}

static int cmd_source(int argc, char **argv)
{
    char *s = load_sources();
    if (!s) return 1;
    if (argc < 1 || !strcmp(argv[0], "list")) {
        fputs(s, stdout);
        free(s);
        return 0;
    }
    if (argc < 2 || !is_url(argv[1])) {
        fprintf(stderr, "zen: usage: zen source add|rm <http(s) url>\n");
        free(s);
        return 1;
    }
    char want[300];
    snprintf(want, sizeof want, "%s", argv[1]);
    size_t wl = strlen(want);
    while (wl && want[wl - 1] == '/') want[--wl] = 0;
    mem_t out;
    memset(&out, 0, sizeof out);
    int add = !strcmp(argv[0], "add"), seen = 0;
    char *p = s;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        if (*p) {
            if (!strcmp(p, want)) { seen = 1; if (add) { mem_sink(&out, p, strlen(p)); mem_sink(&out, "\n", 1); } }
            else { mem_sink(&out, p, strlen(p)); mem_sink(&out, "\n", 1); }
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (add && !seen) { mem_sink(&out, want, strlen(want)); mem_sink(&out, "\n", 1); }
    if (!add && !seen) fprintf(stderr, "zen: source not found\n");
    if (!out.buf) mem_sink(&out, "", 0);
    int rc = write_file(SRC_FILE, out.buf, out.len);
    free(out.buf);
    free(s);
    if (!rc) puts(add ? "zen: source added, run: zen update" : "zen: source removed");
    return rc ? 1 : 0;
}

static void usage(void)
{
    puts("Zen - ZenOS Package Manager");
    puts("  zen update                  refresh package index from all sources");
    puts("  zen list [term]             list packages");
    puts("  zen search <term>           search names and descriptions");
    puts("  zen info <pkg>              show package details");
    puts("  zen install [-d dir] <pkg|url>...");
    puts("  zen remove <pkg>...");
    puts("  zen upgrade [pkg]...        upgrade installed packages");
    puts("  zen installed               show installed packages");
    puts("  zen fetch <url> [file]      download any http(s) URL");
    puts("  zen source [list|add|rm <url>]");
}

int main(int argc, char **argv)
{
    if (argc < 2) { usage(); return 0; }
    const char *c = argv[1];
    if (!strcmp(c, "update")) return cmd_update();
    if (!strcmp(c, "list")) return cmd_list(argc >= 3 ? argv[2] : NULL);
    if (!strcmp(c, "search")) {
        if (argc < 3) { fprintf(stderr, "zen: search needs a term\n"); return 1; }
        return cmd_list(argv[2]);
    }
    if (!strcmp(c, "info")) {
        if (argc < 3) { fprintf(stderr, "zen: info needs a package name\n"); return 1; }
        return cmd_info(argv[2]);
    }
    if (!strcmp(c, "install")) return cmd_install(argc - 2, argv + 2);
    if (!strcmp(c, "remove")) return cmd_remove(argc - 2, argv + 2);
    if (!strcmp(c, "upgrade")) return cmd_upgrade(argc - 2, argv + 2);
    if (!strcmp(c, "installed")) return cmd_installed();
    if (!strcmp(c, "fetch")) return cmd_fetch(argc - 2, argv + 2);
    if (!strcmp(c, "source")) return cmd_source(argc - 2, argv + 2);
    if (!strcmp(c, "help") || !strcmp(c, "--help")) { usage(); return 0; }
    fprintf(stderr, "zen: unknown command '%s'\n", c);
    return 1;
}
