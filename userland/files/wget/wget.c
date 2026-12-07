#include "../../include/zhttp.h"

typedef struct {
    const char *out;
    int quiet, tostdout, fd, opened, show_hdr;
    char name[256];
} wctx;

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static int w_head(void *c, const zh_res *r)
{
    wctx *w = c;
    if (r->status < 200 || r->status >= 300) {
        fprintf(stderr, "wget: server returned HTTP %d\n", r->status);
        return 1;
    }
    if (!w->quiet) {
        if (r->clen >= 0) printf("wget: HTTP %d, %ld bytes [%s]\n", r->status, r->clen, r->ctype);
        else printf("wget: HTTP %d, length unknown [%s]\n", r->status, r->ctype);
    }
    if (w->tostdout) { w->fd = 1; return 0; }
    if (w->out) snprintf(w->name, sizeof w->name, "%s", w->out);
    else zh_basename(r->furl, w->name, sizeof w->name);
    zh_create(w->name);
    w->fd = open(w->name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (w->fd < 0) {
        fprintf(stderr, "wget: cannot open %s for writing\n", w->name);
        return 1;
    }
    w->opened = 1;
    return 0;
}

static int w_sink(void *c, const void *b, size_t n)
{
    wctx *w = c;
    return zh_fd_write(&w->fd, b, n);
}

static int w_hsink(void *c, const void *b, size_t n)
{
    (void)c;
    fwrite(b, 1, n, stderr);
    return 0;
}

static void usage(void)
{
    puts("usage: wget [options] URL...");
    puts("       wget <host> <port> <path> [outfile]");
    puts("  -O FILE              write to FILE (- for stdout)");
    puts("  -q                   quiet");
    puts("  -S                   print server response headers");
    puts("  -U AGENT             set User-Agent");
    puts("  -k                   skip certificate verification");
    puts("  --header=H           extra request header (repeatable)");
    puts("  --post-data=DATA     send DATA with POST");
    puts("  --post-file=FILE     send contents of FILE with POST");
    puts("  --user=U --password=P  basic auth");
    puts("  --max-redirect=N     redirect limit (default 20)");
}

int main(int argc, char **argv)
{
    zh_req q;
    memset(&q, 0, sizeof q);
    q.follow = 1;
    q.maxredir = 20;
    wctx w;
    memset(&w, 0, sizeof w);
    const char *urls[32];
    int nurl = 0;
    char legacy_url[1100];
    char userbuf[256];
    const char *user = NULL, *pass = NULL;
    char *postbuf = NULL;

    int is_legacy = 0;
    if (argc >= 4 && argv[3][0] == '/' && argv[2][0] >= '0' && argv[2][0] <= '9') {
        const char *p = argv[2];
        is_legacy = 1;
        while (*p) { if (*p < '0' || *p > '9') is_legacy = 0; p++; }
    }
    if (is_legacy) {
        int port = (int)zh_atol(argv[2]);
        snprintf(legacy_url, sizeof legacy_url, "%s://%s:%d%s", port == 443 ? "https" : "http", argv[1], port, argv[3]);
        urls[nurl++] = legacy_url;
        if (argc >= 5) w.out = argv[4]; else w.tostdout = 1;
    } else {
        for (int i = 1; i < argc; i++) {
            const char *a = argv[i], *v;
            if (a[0] != '-' || a[1] == 0) {
                if (nurl < 32) urls[nurl++] = a;
            } else if (!strcmp(a, "-q") || !strcmp(a, "--quiet")) w.quiet = 1;
            else if (!strcmp(a, "-S") || !strcmp(a, "--server-response")) w.show_hdr = 1;
            else if (!strcmp(a, "-k") || !strcmp(a, "--no-check-certificate")) q.insecure = 1;
            else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
            else if (!strcmp(a, "-O") && i + 1 < argc) { w.out = argv[++i]; if (!strcmp(w.out, "-")) { w.out = NULL; w.tostdout = 1; } }
            else if (!strcmp(a, "-U") && i + 1 < argc) q.ua = argv[++i];
            else if ((v = zh_longopt(argc, argv, &i, "--user-agent"))) q.ua = v;
            else if ((v = zh_longopt(argc, argv, &i, "--header"))) { if (q.nhdr < 24) q.hdr[q.nhdr++] = v; }
            else if ((v = zh_longopt(argc, argv, &i, "--post-data"))) { q.body = v; q.body_len = strlen(v); }
            else if ((v = zh_longopt(argc, argv, &i, "--post-file"))) {
                size_t n;
                postbuf = zh_slurp(v, &n);
                if (!postbuf) { fprintf(stderr, "wget: cannot read %s\n", v); return 1; }
                q.body = postbuf;
                q.body_len = n;
            }
            else if ((v = zh_longopt(argc, argv, &i, "--user"))) user = v;
            else if ((v = zh_longopt(argc, argv, &i, "--password"))) pass = v;
            else if ((v = zh_longopt(argc, argv, &i, "--max-redirect"))) q.maxredir = (int)zh_atol(v);
            else { fprintf(stderr, "wget: unknown option %s\n", a); return 1; }
        }
    }
    if (!nurl) { usage(); return 1; }
    if (user) {
        snprintf(userbuf, sizeof userbuf, "%s:%s", user, pass ? pass : "");
        q.user = userbuf;
    }
    if (w.show_hdr) { q.hsink = w_hsink; }
    q.sink = w_sink;
    q.sink_ctx = &w;
    q.on_head = w_head;
    q.head_ctx = &w;

    int rc = 0;
    for (int i = 0; i < nurl; i++) {
        zh_res r;
        w.opened = 0;
        w.fd = -1;
        q.url = urls[i];
        if (!w.quiet) printf("wget: fetching %s\n", urls[i]);
        long t0 = now_ms();
        int e = zh_fetch(&q, &r);
        if (w.opened) close(w.fd);
        if (e == ZH_E_ABORT) { rc = 8; continue; }
        if (e) {
            fprintf(stderr, "wget: %s\n", r.err);
            rc = 1;
            continue;
        }
        if (!w.quiet && !w.tostdout) {
            long ms = now_ms() - t0;
            if (ms < 1) ms = 1;
            printf("wget: saved %s [%ld bytes] (%ld KB/s)\n", w.name, r.got, r.got * 1000 / ms / 1024);
        }
    }
    free(postbuf);
    return rc;
}
