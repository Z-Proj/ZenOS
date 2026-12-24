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
#include <openssl/evp.h>

static EVP_MD_CTX *zen_md;

static void sha_start(void)
{
    if (!zen_md) zen_md = EVP_MD_CTX_new();
    EVP_DigestInit_ex(zen_md, EVP_sha256(), NULL);
}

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
} dl_t;

#define CACHE_MAGIC "# zen-index 2"
#define MAX_JOBS 128

static int opt_yes, opt_quiet, opt_verbose;

static const char *zen_version(void)
{
    static utsname_t u;
    static int got;
    if (!got) {
        got = 1;
        if (uname(&u) < 0 || !u.release[0]) snprintf(u.release, sizeof u.release, "unknown");
    }
    return u.release;
}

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

static int valid_dir(const char *d)
{
    size_t n = strlen(d);
    if (n < 1 || n > 120 || d[0] != '/' || (n > 1 && d[n - 1] == '/')) return 0;
    for (const char *s = d; *s; s++) {
        if ((unsigned char)*s <= ' ') return 0;
        if (s[0] == '/' && s[1] == '.' && s[2] == '.' && (s[3] == '/' || !s[3])) return 0;
    }
    return 1;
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
    EVP_DigestUpdate(zen_md, b, n);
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
        if (status > 0) fprintf(stderr, "E: Failed to fetch %s  HTTP %d\n", url, status);
        else fprintf(stderr, "E: Cannot write local file\n");
    } else if (e) fprintf(stderr, "E: Failed to fetch %s\n   %s\n", url, r->err);
    return e ? -1 : 0;
}

static int retriable(int e)
{
    return e == ZH_E_CONN || e == ZH_E_DNS || e == ZH_E_RECV || e == ZH_E_SEND;
}

static int fetch_mem(const char *url, mem_t *m)
{
    for (int att = 1;; att++) {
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
        q.verbose = opt_verbose;
        q.sink = mem_sink;
        q.sink_ctx = m;
        q.on_head = head_ok;
        q.head_ctx = &d;
        int e = zh_fetch(&q, &r);
        if (e && retriable(e) && att < 4) {
            free(m->buf);
            fprintf(stderr, "W: %s, retrying (%d/3)\n", r.err, att);
            sleep((unsigned)att * 2);
            continue;
        }
        if (report(e, d.status, &r, url)) {
            free(m->buf);
            memset(m, 0, sizeof *m);
            return -1;
        }
        if (!m->buf) mem_sink(m, "", 0);
        return 0;
    }
}

static int fetch_file(const char *url, const char *dest, const char *want_sha, long want_size, int quiet, const char *label, char *got_sha)
{
    char part[300];
    unsigned char dig[32];
    dl_t d;
    zh_req q;
    zh_res r;
    int e, att = 0;
    snprintf(part, sizeof part, "%s.part", dest);
    for (;;) {
        memset(&d, 0, sizeof d);
        memset(&q, 0, sizeof q);
        d.fd = -1;
        d.pct = -1;
        d.quiet = quiet;
        d.total = want_size;
        d.path = part;
        d.label = label;
        sha_start();
        q.url = url;
        q.follow = 1;
        q.maxredir = 10;
        q.ua = "zen/2";
        q.verbose = opt_verbose;
        q.sink = file_sink;
        q.sink_ctx = &d;
        q.on_head = head_ok;
        q.head_ctx = &d;
        e = zh_fetch(&q, &r);
        if (d.fd >= 0) close(d.fd);
        if (!quiet && d.pct >= 0) printf("\n");
        if (e && retriable(e) && ++att < 4) {
            unlink(part);
            fprintf(stderr, "W: %s, retrying (%d/3)\n", r.err, att);
            sleep((unsigned)att * 2);
            continue;
        }
        break;
    }
    if (report(e, d.status, &r, url)) {
        unlink(part);
        return -1;
    }
    EVP_DigestFinal_ex(zen_md, dig, NULL);
    for (int i = 0; i < 32; i++) sprintf(got_sha + 2 * i, "%02x", dig[i]);
    if (want_size > 0 && d.got != want_size) {
        fprintf(stderr, "E: Size mismatch (%ld/%ld bytes)\n", d.got, want_size);
        unlink(part);
        return -1;
    }
    if (want_sha && strcmp(want_sha, got_sha)) {
        fprintf(stderr, "E: SHA256 mismatch, refusing to install\n");
        unlink(part);
        return -1;
    }
    unlink(dest);
    if (rename(part, dest) < 0) {
        fprintf(stderr, "E: Cannot move into place: %s\n", dest);
        unlink(part);
        return -1;
    }
    return 0;
}

static int parse_index_line(const char *line, pkg_t *p)
{
    memset(p, 0, sizeof *p);
    int n = sscanf(line, "%63s %31s %ld %64s %255s %127s %159[^\n]", p->name, p->ver, &p->size, p->sha, p->base, p->dir, p->desc);
    return n >= 6 && p->name[0] != '#' && is_url(p->base);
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
    if (s) return s;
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
    if (strlen(p.sha) != 64 || strspn(p.sha, "0123456789abcdefABCDEF") != 64) return 0;
    for (char *c = p.sha; *c; c++)
        if (*c >= 'A' && *c <= 'F') *c += 32;
    if (strcmp(p.dir, "-") && !valid_dir(p.dir)) return 0;
    int l = snprintf(row, sizeof row, "%s %s %ld %s %s %s %s\n", p.name, p.ver, p.size, p.sha, u->base, p.dir, p.desc);
    if (l > 0 && (size_t)l < sizeof row) mem_sink(&u->out, row, (size_t)l);
    u->count++;
    return 0;
}

typedef struct {
    upd_t *u;
    const char *failed;
} carry_t;

static int carry_cb(const char *line, void *c)
{
    carry_t *k = c;
    pkg_t p;
    char needle[300];
    if (!parse_index_line(line, &p)) return 0;
    snprintf(needle, sizeof needle, "\n%s\n", p.base);
    if (!strstr(k->failed, needle)) return 0;
    mem_sink(&k->u->out, line, strlen(line));
    mem_sink(&k->u->out, "\n", 1);
    k->u->count++;
    return 0;
}

static int cmd_update(void)
{
    char *src = load_sources();
    if (!src) return 1;
    upd_t u;
    memset(&u, 0, sizeof u);
    mem_sink(&u.out, CACHE_MAGIC "\n", sizeof CACHE_MAGIC);
    char *s = src;
    int ok = 0, bad = 0, idx = 0;
    mem_t failed;
    memset(&failed, 0, sizeof failed);
    while (*s) {
        char *nl = strchr(s, '\n');
        if (nl) *nl = 0;
        char *b = s;
        while (*b == ' ' || *b == '\t' || *b == '\r') b++;
        size_t bl = strlen(b);
        while (bl && (b[bl - 1] == '/' || b[bl - 1] == ' ' || b[bl - 1] == '\r')) b[--bl] = 0;
        if (is_url(b) && bl < 256 && !strpbrk(b, " \t")) {
            char url[300];
            mem_t m;
            snprintf(url, sizeof url, "%s/index.txt", b);
            idx++;
            if (!opt_quiet) printf("Get:%d %s\n", idx, url);
            if (!fetch_mem(url, &m)) {
                u.base = b;
                int before = u.count;
                each_line(m.buf, upd_cb, &u);
                if (!opt_quiet) printf("Fetched %d packages\n", u.count - before);
                ok++;
                free(m.buf);
            } else {
                bad++;
                mem_sink(&failed, "\n", 1);
                mem_sink(&failed, b, strlen(b));
            }
        } else if (*b && *b != '#') fprintf(stderr, "W: Ignoring invalid source '%s'\n", b);
        if (!nl) break;
        s = nl + 1;
    }
    int rc = 1;
    if (failed.buf) {
        mem_sink(&failed, "\n", 1);
        char *old = slurp0(CACHE_FILE, NULL);
        carry_t k = {&u, failed.buf};
        if (old) each_line(old, carry_cb, &k);
        free(old);
    }
    if (ok && u.count) {
        rc = write_file(CACHE_FILE, u.out.buf, u.out.len) ? 1 : 0;
        if (!rc) {
            printf("Reading package lists... Done\n%d packages available.\n", u.count);
            if (bad) fprintf(stderr, "W: Some sources failed to download and were ignored\n");
        } else fprintf(stderr, "E: Cannot write package lists\n");
    } else if (ok) fprintf(stderr, "E: Sources contained no packages, package lists unchanged\n");
    else if (!idx) fprintf(stderr, "E: No package sources configured. Add one with: zen source add <url>\n");
    else fprintf(stderr, "E: No package source could be reached, package lists unchanged\n");
    free(failed.buf);
    free(u.out.buf);
    free(src);
    return rc;
}

static int ensure_cache(void)
{
    char *c = slurp0(CACHE_FILE, NULL);
    int ok = c && !strncmp(c, CACHE_MAGIC, sizeof CACHE_MAGIC - 1);
    free(c);
    return ok ? 0 : cmd_update();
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

static int rec_present(const rec_t *r)
{
    struct stat st;
    return stat(r->path, &st) == 0;
}

static int db_installed(const char *name, rec_t *r)
{
    return db_get(name, r) && rec_present(r);
}

static int file_sha(const char *path, char *out)
{
    unsigned char buf[4096], dig[32];
    ssize_t n;
    int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    sha_start();
    while ((n = read(fd, buf, sizeof buf)) > 0) EVP_DigestUpdate(zen_md, buf, (size_t)n);
    close(fd);
    if (n < 0) return -1;
    EVP_DigestFinal_ex(zen_md, dig, NULL);
    for (int i = 0; i < 32; i++) sprintf(out + 2 * i, "%02x", dig[i]);
    return 0;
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

static void fmt_size(long n, char *o, size_t c)
{
    if (n <= 0) snprintf(o, c, "unknown size");
    else if (n < 1024) snprintf(o, c, "%ld B", n);
    else if (n < 1048576) snprintf(o, c, "%ld.%ld kB", n / 1024, n * 10 / 1024 % 10);
    else snprintf(o, c, "%ld.%ld MB", n / 1048576, n * 10 / 1048576 % 10);
}

static int confirm(void)
{
    if (opt_yes) return 1;
    printf("Do you want to continue? [Y/n] ");
    fflush(stdout);
    int c = getchar(), first = c;
    while (c != '\n' && c != EOF) c = getchar();
    return first == '\n' || first == 'y' || first == 'Y';
}

static int install_url(const char *url, const char *name, const char *destdir, const char *ver, const char *want_sha, long size)
{
    char dest[300], got[65];
    snprintf(dest, sizeof dest, "%s/%s", destdir, name);
    mkdir_p(destdir);
    if (fetch_file(url, dest, want_sha, size, opt_quiet, name, got)) return 1;
    rec_t r;
    memset(&r, 0, sizeof r);
    snprintf(r.name, sizeof r.name, "%s", name);
    snprintf(r.ver, sizeof r.ver, "%s", ver);
    snprintf(r.sha, sizeof r.sha, "%s", got);
    snprintf(r.path, sizeof r.path, "%s", dest);
    if (db_update(name, &r)) fprintf(stderr, "W: Cannot record installation of %s\n", name);
    printf("Setting up %s (%s) ...\n", name, ver);
    return 0;
}

typedef struct {
    pkg_t p;
    char dir[200], url[600];
    int upg;
} job_t;

static void list_jobs(const job_t *j, int n, int upg, const char *title)
{
    int c = 0;
    for (int i = 0; i < n; i++) c += j[i].upg == upg;
    if (!c) return;
    printf("%s\n ", title);
    for (int i = 0; i < n; i++)
        if (j[i].upg == upg) printf(" %s", j[i].p.name);
    putchar('\n');
}

static int run_jobs(job_t *j, int n)
{
    int nu = 0, rc = 0;
    long total = 0;
    char sz[32];
    for (int i = 0; i < n; i++) {
        nu += j[i].upg;
        total += j[i].p.size;
    }
    list_jobs(j, n, 0, "The following NEW packages will be installed:");
    list_jobs(j, n, 1, "The following packages will be upgraded:");
    printf("%d upgraded, %d newly installed, 0 to remove.\n", nu, n - nu);
    if (total > 0) {
        fmt_size(total, sz, sizeof sz);
        printf("Need to get %s of archives.\n", sz);
    }
    if (!confirm()) {
        puts("Abort.");
        return 1;
    }
    for (int i = 0; i < n; i++) {
        fmt_size(j[i].p.size, sz, sizeof sz);
        printf("Get:%d %s %s [%s]\n", i + 1, j[i].url, j[i].p.ver, sz);
        rc |= install_url(j[i].url, j[i].p.name, j[i].dir, j[i].p.ver, j[i].p.sha[0] ? j[i].p.sha : NULL, j[i].p.size);
    }
    return rc;
}

static int add_job(job_t *j, int *n, const char *arg, const char *destdir)
{
    job_t *t = &j[*n];
    rec_t r;
    if (*n >= MAX_JOBS) {
        fprintf(stderr, "E: Too many packages requested\n");
        return 1;
    }
    memset(t, 0, sizeof *t);
    if (is_url(arg)) {
        zh_basename(arg, t->p.name, sizeof t->p.name);
        if (!valid_name(t->p.name)) {
            fprintf(stderr, "E: Cannot derive a package name from %s\n", arg);
            return 1;
        }
        fprintf(stderr, "W: %s is not in a signed index, it will be installed unverified\n", arg);
        snprintf(t->p.ver, sizeof t->p.ver, "url");
        snprintf(t->url, sizeof t->url, "%s", arg);
        snprintf(t->dir, sizeof t->dir, "%s", destdir ? destdir : INSTALL_DIR);
        t->upg = db_installed(t->p.name, &r);
        (*n)++;
        return 0;
    }
    if (!valid_name(arg)) {
        fprintf(stderr, "E: Invalid package name '%s'\n", arg);
        return 1;
    }
    if (ensure_cache()) return 1;
    if (!find_pkg(arg, &t->p)) {
        fprintf(stderr, "E: Unable to locate package %s\n", arg);
        return 1;
    }
    snprintf(t->url, sizeof t->url, "%s/%s", t->p.base, t->p.name);
    snprintf(t->dir, sizeof t->dir, "%s", destdir ? destdir : (strcmp(t->p.dir, "-") ? t->p.dir : INSTALL_DIR));
    char cur[65], dest[300];
    snprintf(dest, sizeof dest, "%s/%s", t->dir, arg);
    for (int i = 0; i < *n; i++)
        if (!strcmp(j[i].p.name, arg) && !strcmp(j[i].dir, t->dir)) return 0;
    if (db_installed(arg, &r) && !strcmp(r.path, dest)) {
        if (!file_sha(r.path, cur) && !strcmp(cur, t->p.sha)) {
            printf("%s is already the newest version (%s).\n", arg, t->p.ver);
            return 0;
        }
        t->upg = 1;
    } else if (!access(dest, F_OK)) fprintf(stderr, "W: %s exists and is not managed by zen, it will be overwritten\n", dest);
    (*n)++;
    return 0;
}

static int cmd_install(int argc, char **argv)
{
    const char *dir = NULL;
    int rc = 0, n = 0, seen = 0;
    job_t *j = calloc(MAX_JOBS, sizeof *j);
    if (!j) return 1;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) {
            dir = argv[++i];
            if (!valid_dir(dir)) {
                fprintf(stderr, "E: Invalid install directory '%s' (absolute path, no spaces, no trailing slash)\n", dir);
                free(j);
                return 1;
            }
            continue;
        }
        seen++;
        rc |= add_job(j, &n, argv[i], dir);
    }
    if (!seen) {
        fprintf(stderr, "E: No packages specified. Usage: zen install <package|url>...\n");
        rc = 1;
    } else if (n) rc |= run_jobs(j, n);
    free(j);
    return rc;
}

static int cmd_remove(int argc, char **argv)
{
    int rc = 0, n = 0;
    if (argc < 1) {
        fprintf(stderr, "E: No packages specified. Usage: zen remove <package>...\n");
        return 1;
    }
    rec_t *r = calloc((size_t)argc, sizeof *r);
    if (!r) return 1;
    for (int i = 0; i < argc; i++) {
        int dup = 0;
        for (int k = 0; k < n; k++) dup |= !strcmp(r[k].name, argv[i]);
        if (dup) continue;
        if (db_get(argv[i], &r[n])) n++;
        else {
            fprintf(stderr, "E: Package '%s' is not installed\n", argv[i]);
            rc = 1;
        }
    }
    if (n) {
        printf("The following packages will be REMOVED:\n ");
        for (int i = 0; i < n; i++) printf(" %s", r[i].name);
        printf("\n0 upgraded, 0 newly installed, %d to remove.\n", n);
        if (!confirm()) {
            puts("Abort.");
            rc = 1;
        } else {
            for (int i = 0; i < n; i++) {
                printf("Removing %s (%s) ...\n", r[i].name, r[i].ver);
                if (unlink(r[i].path) < 0) fprintf(stderr, "W: %s was already gone\n", r[i].path);
                db_update(r[i].name, NULL);
            }
        }
    }
    free(r);
    return rc;
}

typedef struct {
    int mode, n;
    const char *term;
} list_t;

static int list_cb(const char *line, void *c)
{
    list_t *l = c;
    pkg_t p;
    rec_t r;
    if (!parse_index_line(line, &p)) return 0;
    if (l->term && !ci_contains(p.name, l->term) && !ci_contains(p.desc, l->term)) return 0;
    int inst = db_installed(p.name, &r), upg = inst && strcmp(r.sha, p.sha);
    if (l->mode == 2 && !upg) return 0;
    printf("%-20s %-10s%s\n", p.name, p.ver, inst ? (upg ? " [installed,upgradable]" : " [installed]") : "");
    if (l->mode == 3 && p.desc[0]) printf("  %s\n\n", p.desc);
    l->n++;
    return 0;
}

static int cmd_installed(void)
{
    char *t = slurp0(DB_FILE, NULL);
    int n = 0;
    if (t) {
        char *s = t;
        while (*s) {
            char *nl = strchr(s, '\n');
            if (nl) *nl = 0;
            rec_t r;
            if (rec_parse(s, &r)) {
                printf("%-20s %-10s %s %s\n", r.name, r.ver, rec_present(&r) ? "[installed]" : "[missing]", r.path);
                n++;
            }
            if (!nl) break;
            s = nl + 1;
        }
        free(t);
    }
    if (!n) puts("No packages installed.");
    return 0;
}

static int cmd_list(int argc, char **argv, int search)
{
    list_t l = {search ? 3 : 0, 0, NULL};
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--installed")) return cmd_installed();
        if (!strcmp(argv[i], "--upgradable")) l.mode = 2;
        else l.term = argv[i];
    }
    if (search && !l.term) {
        fprintf(stderr, "E: No search term specified. Usage: zen search <term>\n");
        return 1;
    }
    if (ensure_cache()) return 1;
    char *c;
    if (load_cache(&c)) return 1;
    each_line(c, list_cb, &l);
    free(c);
    if (!l.n) puts("No matching packages found.");
    return 0;
}

static int cmd_info(const char *name)
{
    if (ensure_cache()) return 1;
    pkg_t p;
    if (!find_pkg(name, &p)) {
        fprintf(stderr, "E: Unable to locate package %s\n", name);
        return 1;
    }
    rec_t r;
    char sz[32];
    int inst = db_installed(name, &r);
    fmt_size(p.size, sz, sizeof sz);
    printf("Package: %s\nVersion: %s\nSize: %s\nSHA256: %s\nSource: %s\nDescription: %s\nStatus: %s\n",
           p.name, p.ver, sz, p.sha, p.base, p.desc,
           inst ? (strcmp(r.sha, p.sha) ? "installed, upgrade available" : "installed, up to date") : "not installed");
    if (inst) printf("Installed-Path: %s\n", r.path);
    return 0;
}

typedef struct {
    job_t *j;
    int n, argc;
    char **argv;
} up_t;

static int up_cb(const char *line, void *c)
{
    up_t *u = c;
    rec_t r;
    int want = u->argc == 0;
    if (u->n >= MAX_JOBS || !rec_parse(line, &r) || !strcmp(r.ver, "url") || !rec_present(&r)) return 0;
    for (int i = 0; i < u->argc; i++)
        if (!strcmp(r.name, u->argv[i])) want = 1;
    if (!want) return 0;
    job_t *t = &u->j[u->n];
    memset(t, 0, sizeof *t);
    if (!find_pkg(r.name, &t->p) || !strcmp(t->p.sha, r.sha)) return 0;
    snprintf(t->url, sizeof t->url, "%s/%s", t->p.base, t->p.name);
    snprintf(t->dir, sizeof t->dir, "%s", r.path);
    char *slash = strrchr(t->dir, '/');
    if (slash && slash != t->dir) *slash = 0;
    else snprintf(t->dir, sizeof t->dir, "/");
    t->upg = 1;
    u->n++;
    return 0;
}

static int cmd_upgrade(int argc, char **argv)
{
    int rc = 0;
    if (cmd_update()) return 1;
    char *t = slurp0(DB_FILE, NULL);
    job_t *j = calloc(MAX_JOBS, sizeof *j);
    up_t u = {j, 0, argc, argv};
    if (t && j) each_line(t, up_cb, &u);
    free(t);
    if (!j) return 1;
    if (!u.n) puts("0 upgraded, 0 newly installed, 0 to remove.");
    else rc = run_jobs(j, u.n);
    free(j);
    return rc;
}

static int cmd_fetch(int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "E: fetch needs a URL\n"); return 1; }
    char name[300], got[65];
    if (argc >= 2) snprintf(name, sizeof name, "%s", argv[1]);
    else zh_basename(argv[0], name, sizeof name);
    if (fetch_file(argv[0], name, NULL, 0, 0, name, got)) return 1;
    printf("Saved %s\nSHA256: %s\n", name, got);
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
        fprintf(stderr, "E: usage: zen source add|rm <http(s) url>\n");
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
    if (!add && !seen) fprintf(stderr, "E: source not found\n");
    if (!out.buf) mem_sink(&out, "", 0);
    int rc = write_file(SRC_FILE, out.buf, out.len);
    free(out.buf);
    free(s);
    if (!rc) puts(add ? "Source added. Run 'zen update' to refresh the package lists." : "Source removed.");
    return rc ? 1 : 0;
}

static void usage(void)
{
    printf("zen %s - ZenOS package manager\n\n", zen_version());
    puts("Usage: zen [options] command [arguments]\n");
    puts("Commands:");
    puts("  update                       Retrieve new lists of packages");
    puts("  upgrade [package...]         Upgrade installed packages");
    puts("  install [-d dir] pkg|url...  Install packages");
    puts("  remove package...            Remove packages");
    puts("  search term                  Search package names and descriptions");
    puts("  show package                 Show package details");
    puts("  list [--installed|--upgradable] [term]");
    puts("                               List packages");
    puts("  fetch url [file]             Download a file over http(s)");
    puts("  source [list|add|rm url]     Manage package sources\n");
    puts("Options:");
    puts("  -y, --yes                    Assume yes to all prompts");
    puts("  -q, --quiet                  Hide progress output");
    puts("  -v, --verbose                Show HTTP request details");
    puts("  -h, --help                   Show this help");
    puts("      --version                Show version");
}

int main(int argc, char **argv)
{
    int n = 0;
    char **av = malloc((size_t)argc * sizeof *av);
    if (!av) return 1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-y") || !strcmp(a, "--yes") || !strcmp(a, "--assume-yes")) opt_yes = 1;
        else if (!strcmp(a, "-q") || !strcmp(a, "--quiet")) opt_quiet = 1;
        else if (!strcmp(a, "-v") || !strcmp(a, "--verbose")) opt_verbose = 1;
        else if (!strcmp(a, "--version")) { printf("zen %s\n", zen_version()); return 0; }
        else av[n++] = argv[i];
    }
    if (n < 1) { usage(); return 0; }
    const char *c = av[0];
    if (!strcmp(c, "update") || !strcmp(c, "makecache")) return cmd_update();
    if (!strcmp(c, "list")) return cmd_list(n - 1, av + 1, 0);
    if (!strcmp(c, "search")) return cmd_list(n - 1, av + 1, 1);
    if (!strcmp(c, "show") || !strcmp(c, "info")) {
        if (n < 2) { fprintf(stderr, "E: No package specified. Usage: zen show <package>\n"); return 1; }
        return cmd_info(av[1]);
    }
    if (!strcmp(c, "install")) return cmd_install(n - 1, av + 1);
    if (!strcmp(c, "remove") || !strcmp(c, "erase") || !strcmp(c, "uninstall")) return cmd_remove(n - 1, av + 1);
    if (!strcmp(c, "upgrade") || !strcmp(c, "full-upgrade")) return cmd_upgrade(n - 1, av + 1);
    if (!strcmp(c, "installed")) return cmd_installed();
    if (!strcmp(c, "fetch") || !strcmp(c, "download")) return cmd_fetch(n - 1, av + 1);
    if (!strcmp(c, "source") || !strcmp(c, "sources")) return cmd_source(n - 1, av + 1);
    if (!strcmp(c, "help") || !strcmp(c, "--help") || !strcmp(c, "-h")) { usage(); return 0; }
    fprintf(stderr, "E: Invalid operation %s\n", c);
    return 1;
}
