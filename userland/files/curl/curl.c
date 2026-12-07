#include "../../include/zhttp.h"

typedef struct {
    const char *out;
    int remote_name, fail, silent, show_err, fd, opened, failed, to_stdout;
    char name[256];
} cctx;

static int c_head(void *c, const zh_res *r)
{
    cctx *x = c;
    if (x->fail && r->status >= 400) {
        x->failed = r->status;
        return 1;
    }
    if (x->out || x->remote_name) {
        if (x->out) snprintf(x->name, sizeof x->name, "%s", x->out);
        else zh_basename(r->furl, x->name, sizeof x->name);
        zh_create(x->name);
        x->fd = open(x->name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (x->fd < 0) {
            fprintf(stderr, "curl: (23) cannot open %s for writing\n", x->name);
            x->failed = -1;
            return 1;
        }
        x->opened = 1;
    } else x->fd = 1;
    return 0;
}

static int c_sink(void *c, const void *b, size_t n)
{
    cctx *x = c;
    return zh_fd_write(&x->fd, b, n);
}

static int hdr_fd = 1;

static int c_hsink(void *c, const void *b, size_t n)
{
    (void)c;
    return zh_fd_write(&hdr_fd, b, n);
}

static void usage(void)
{
    puts("usage: curl [options] URL...");
    puts("  -o FILE   write to FILE        -O   save as remote name");
    puts("  -L        follow redirects     -k   skip certificate verification");
    puts("  -s        silent               -S   show errors with -s");
    puts("  -i        include headers      -I   HEAD request");
    puts("  -v        verbose              -f   fail on HTTP errors");
    puts("  -X METHOD request method       -H H extra header (repeatable)");
    puts("  -d DATA   POST data (@file)    --data-binary DATA");
    puts("  -T FILE   PUT upload           -A UA user agent");
    puts("  -u U:P    basic auth           -e URL referer");
    puts("  --max-redirs N                 --url URL");
}

static int add_data(char **buf, size_t *len, const char *arg, int binary)
{
    const char *src = arg;
    char *file = NULL;
    size_t n = strlen(arg);
    if (arg[0] == '@') {
        file = zh_slurp(arg + 1, &n);
        if (!file) { fprintf(stderr, "curl: (26) cannot read %s\n", arg + 1); return -1; }
        src = file;
        if (!binary) {
            size_t j = 0;
            for (size_t i = 0; i < n; i++) if (file[i] != '\r' && file[i] != '\n') file[j++] = file[i];
            n = j;
        }
    }
    int amp = *len > 0;
    char *nb = realloc(*buf, *len + n + 2);
    if (!nb) { free(file); return -1; }
    *buf = nb;
    if (amp) nb[(*len)++] = '&';
    memcpy(nb + *len, src, n);
    *len += n;
    free(file);
    return 0;
}

int main(int argc, char **argv)
{
    zh_req q;
    memset(&q, 0, sizeof q);
    q.maxredir = 50;
    cctx x;
    memset(&x, 0, sizeof x);
    const char *urls[32];
    int nurl = 0, include = 0, head = 0;
    char *data = NULL, *upload = NULL;
    size_t dlen = 0, ulen = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v;
        if (a[0] != '-' || a[1] == 0) {
            if (nurl < 32) urls[nurl++] = a;
            continue;
        }
        if (a[1] == '-') {
            if (!strcmp(a, "--location")) q.follow = 1;
            else if (!strcmp(a, "--silent")) x.silent = 1;
            else if (!strcmp(a, "--show-error")) x.show_err = 1;
            else if (!strcmp(a, "--insecure")) q.insecure = 1;
            else if (!strcmp(a, "--include")) include = 1;
            else if (!strcmp(a, "--head")) head = 1;
            else if (!strcmp(a, "--verbose")) q.verbose = 1;
            else if (!strcmp(a, "--fail")) x.fail = 1;
            else if (!strcmp(a, "--remote-name")) x.remote_name = 1;
            else if (!strcmp(a, "--help")) { usage(); return 0; }
            else if ((v = zh_longopt(argc, argv, &i, "--data-binary"))) { if (add_data(&data, &dlen, v, 1)) return 26; }
            else if ((v = zh_longopt(argc, argv, &i, "--data-raw"))) { if (add_data(&data, &dlen, v, 1)) return 26; }
            else if ((v = zh_longopt(argc, argv, &i, "--data"))) { if (add_data(&data, &dlen, v, 0)) return 26; }
            else if ((v = zh_longopt(argc, argv, &i, "--header"))) { if (q.nhdr < 24) q.hdr[q.nhdr++] = v; }
            else if ((v = zh_longopt(argc, argv, &i, "--output"))) x.out = v;
            else if ((v = zh_longopt(argc, argv, &i, "--request"))) q.method = v;
            else if ((v = zh_longopt(argc, argv, &i, "--user-agent"))) q.ua = v;
            else if ((v = zh_longopt(argc, argv, &i, "--user"))) q.user = v;
            else if ((v = zh_longopt(argc, argv, &i, "--referer"))) q.referer = v;
            else if ((v = zh_longopt(argc, argv, &i, "--max-redirs"))) q.maxredir = (int)zh_atol(v);
            else if ((v = zh_longopt(argc, argv, &i, "--upload-file"))) {
                free(upload);
                upload = zh_slurp(v, &ulen);
                if (!upload) { fprintf(stderr, "curl: (26) cannot read %s\n", v); return 26; }
            }
            else if ((v = zh_longopt(argc, argv, &i, "--url"))) { if (nurl < 32) urls[nurl++] = v; }
            else { fprintf(stderr, "curl: unknown option %s\n", a); return 2; }
            continue;
        }
        for (int k = 1; a[k]; k++) {
            char c = a[k];
            if (c == 'L') q.follow = 1;
            else if (c == 's') x.silent = 1;
            else if (c == 'S') x.show_err = 1;
            else if (c == 'k') q.insecure = 1;
            else if (c == 'i') include = 1;
            else if (c == 'I') head = 1;
            else if (c == 'v') q.verbose = 1;
            else if (c == 'f') x.fail = 1;
            else if (c == 'O') x.remote_name = 1;
            else if (c == 'h') { usage(); return 0; }
            else if (strchr("oXHdAueT", c)) {
                if (a[k + 1]) v = a + k + 1;
                else if (i + 1 < argc) v = argv[++i];
                else { fprintf(stderr, "curl: option -%c needs an argument\n", c); return 2; }
                if (c == 'o') { x.out = strcmp(v, "-") ? v : NULL; }
                else if (c == 'X') q.method = v;
                else if (c == 'H') { if (q.nhdr < 24) q.hdr[q.nhdr++] = v; }
                else if (c == 'd') { if (add_data(&data, &dlen, v, 0)) return 26; }
                else if (c == 'A') q.ua = v;
                else if (c == 'u') q.user = v;
                else if (c == 'e') q.referer = v;
                else if (c == 'T') {
                    free(upload);
                    upload = zh_slurp(v, &ulen);
                    if (!upload) { fprintf(stderr, "curl: (26) cannot read %s\n", v); return 26; }
                }
                break;
            } else { fprintf(stderr, "curl: unknown option -%c\n", c); return 2; }
        }
    }
    if (!nurl) { usage(); return 2; }
    if (upload) {
        q.body = upload;
        q.body_len = ulen;
        if (!q.method) q.method = "PUT";
    } else if (data) {
        q.body = data;
        q.body_len = dlen;
    }
    if (head) { q.method = "HEAD"; include = 1; }
    if (include) { q.hsink = c_hsink; }
    q.sink = c_sink;
    q.sink_ctx = &x;
    q.on_head = c_head;
    q.head_ctx = &x;

    int rc = 0;
    for (int i = 0; i < nurl; i++) {
        zh_res r;
        x.opened = 0;
        x.failed = 0;
        x.fd = 1;
        q.url = urls[i];
        int e = zh_fetch(&q, &r);
        if (x.opened) close(x.fd);
        if (e == ZH_E_ABORT) {
            if (x.failed > 0) {
                if (!x.silent || x.show_err) fprintf(stderr, "curl: (22) The requested URL returned error: %d\n", x.failed);
                rc = 22;
            } else rc = 23;
            continue;
        }
        if (e) {
            if (!x.silent || x.show_err) fprintf(stderr, "curl: (%d) %s\n", e, r.err);
            rc = e;
        }
    }
    free(data);
    free(upload);
    return rc;
}
