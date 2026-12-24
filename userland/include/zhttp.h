#ifndef ZHTTP_H
#define ZHTTP_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>

#ifndef ZH_HOST_TEST
#include "../userlib.h"
#define zh_resolve zen_gethostbyname4
#define zh_create zen_create
#endif

#define ZH_E_ABORT (-1)
#define ZH_E_URL 3
#define ZH_E_DNS 6
#define ZH_E_CONN 7
#define ZH_E_HDR 8
#define ZH_E_SINK 23
#define ZH_E_TLS 35
#define ZH_E_REDIR 47
#define ZH_E_SEND 55
#define ZH_E_RECV 56

#define ZH_MIN_SANE_TIME 1767225600ULL

typedef struct {
    int https, port;
    char host[256];
    char path[1024];
    char auth[160];
} zh_url;

typedef struct {
    int status;
    long clen;
    long got;
    char loc[1024];
    char ctype[96];
    char furl[1200];
    char err[128];
} zh_res;

typedef int (*zh_sink_fn)(void *ctx, const void *buf, size_t len);

typedef struct {
    const char *method;
    const char *url;
    const char *hdr[24];
    int nhdr;
    const char *body;
    size_t body_len;
    const char *user;
    const char *ua;
    const char *referer;
    int insecure, follow, maxredir, verbose;
    zh_sink_fn sink;
    void *sink_ctx;
    zh_sink_fn hsink;
    void *hsink_ctx;
    int (*on_head)(void *ctx, const zh_res *r);
    void *head_ctx;
} zh_req;

typedef struct {
    int fd, tls;
    SSL *ssl;
    long verify;
    unsigned long err;
} zh_conn;

static zh_conn zh_c = { -1, 0, NULL, 0, 0 };
static unsigned char zh_rb[16384];
static size_t zh_rp, zh_rl;
static char zh_hb[16384];
static char zh_qb[8192];

static long zh_atol(const char *s)
{
    long v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
}

static int zh_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int zh_ncase(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int x = zh_lower((unsigned char)a[i]), y = zh_lower((unsigned char)b[i]);
        if (x != y) return 1;
        if (!x) return 0;
    }
    return 0;
}

static int zh_hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static const char *zh_longopt(int argc, char **argv, int *i, const char *name)
{
    size_t n = strlen(name);
    const char *a = argv[*i];
    if (strncmp(a, name, n)) return NULL;
    if (a[n] == '=') return a + n + 1;
    if (a[n] == 0 && *i + 1 < argc) return argv[++*i];
    return NULL;
}

static char *zh_slurp(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return NULL;
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);
    for (;;) {
        if (!b) { close(fd); return NULL; }
        if (n == cap) { cap *= 2; b = realloc(b, cap); continue; }
        int r = read(fd, b + n, cap - n);
        if (r < 0) { free(b); close(fd); return NULL; }
        if (r == 0) break;
        n += (size_t)r;
    }
    close(fd);
    *len = n;
    return b;
}

static int zh_fd_write(void *ctx, const void *buf, size_t n)
{
    int fd = *(int *)ctx;
    const char *p = buf;
    while (n) {
        int w = write(fd, p, n);
        if (w <= 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static void zh_basename(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    while (*p && *p != '/' && *p != '?' && *p != '#') p++;
    const char *s = p, *e = p;
    while (*e && *e != '?' && *e != '#') e++;
    for (const char *q = p; q < e; q++) if (*q == '/') s = q + 1;
    size_t n = (size_t)(e - s);
    if (n == 0 || n >= cap) { snprintf(out, cap, "index.html"); return; }
    memcpy(out, s, n);
    out[n] = 0;
}

static int zh_parse_url(const char *u, zh_url *o)
{
    memset(o, 0, sizeof(*o));
    o->port = 80;
    if (!zh_ncase(u, "https://", 8)) { o->https = 1; o->port = 443; u += 8; }
    else if (!zh_ncase(u, "http://", 7)) u += 7;
    else if (strstr(u, "://")) return -1;
    const char *p = u;
    while (*p && *p != '/' && *p != '?' && *p != '#') p++;
    const char *at = NULL;
    for (const char *q = u; q < p; q++) if (*q == '@') at = q;
    const char *h = u;
    if (at) {
        size_t n = (size_t)(at - u);
        if (n >= sizeof(o->auth)) return -1;
        memcpy(o->auth, u, n);
        h = at + 1;
    }
    if (*h == '[') return -1;
    const char *colon = NULL;
    for (const char *q = h; q < p; q++) if (*q == ':') colon = q;
    const char *he = colon ? colon : p;
    size_t hl = (size_t)(he - h);
    if (!hl || hl >= sizeof(o->host)) return -1;
    memcpy(o->host, h, hl);
    if (colon) {
        o->port = (int)zh_atol(colon + 1);
        if (o->port <= 0 || o->port > 65535) return -1;
    }
    size_t pl = 0;
    if (*p != '/') o->path[pl++] = '/';
    while (*p && *p != '#') {
        if (*p == ' ') {
            if (pl + 3 >= sizeof(o->path)) return -1;
            o->path[pl++] = '%'; o->path[pl++] = '2'; o->path[pl++] = '0';
            p++;
            continue;
        }
        if (pl + 1 >= sizeof(o->path)) return -1;
        o->path[pl++] = *p++;
    }
    o->path[pl] = 0;
    return 0;
}

static int zh_resolve_loc(const zh_url *cur, const char *loc, char *out, size_t cap)
{
    const char *sch = cur->https ? "https" : "http";
    char hp[300];
    if (cur->port == (cur->https ? 443 : 80)) snprintf(hp, sizeof hp, "%s", cur->host);
    else snprintf(hp, sizeof hp, "%s:%d", cur->host, cur->port);
    int n;
    if (!zh_ncase(loc, "http://", 7) || !zh_ncase(loc, "https://", 8)) n = snprintf(out, cap, "%s", loc);
    else if (loc[0] == '/' && loc[1] == '/') n = snprintf(out, cap, "%s:%s", sch, loc);
    else if (loc[0] == '/') n = snprintf(out, cap, "%s://%s%s", sch, hp, loc);
    else {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s", cur->path);
        char *q = strchr(dir, '?');
        if (q) *q = 0;
        q = strrchr(dir, '/');
        if (q) q[1] = 0;
        n = snprintf(out, cap, "%s://%s%s%s", sch, hp, dir, loc);
    }
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

static void zh_b64(const char *in, char *out)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = strlen(in), i = 0, o = 0;
    for (; i + 2 < n; i += 3) {
        uint32_t v = ((uint32_t)(unsigned char)in[i] << 16) | ((uint32_t)(unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
        out[o++] = t[v >> 18]; out[o++] = t[(v >> 12) & 63]; out[o++] = t[(v >> 6) & 63]; out[o++] = t[v & 63];
    }
    if (n - i == 1) {
        uint32_t v = (uint32_t)(unsigned char)in[i] << 16;
        out[o++] = t[v >> 18]; out[o++] = t[(v >> 12) & 63]; out[o++] = '='; out[o++] = '=';
    } else if (n - i == 2) {
        uint32_t v = ((uint32_t)(unsigned char)in[i] << 16) | ((uint32_t)(unsigned char)in[i + 1] << 8);
        out[o++] = t[v >> 18]; out[o++] = t[(v >> 12) & 63]; out[o++] = t[(v >> 6) & 63]; out[o++] = '=';
    }
    out[o] = 0;
}

static int zh_resolve_host(const char *host, uint8_t ip[4])
{
    int a[4], ok = 1;
    const char *s = host;
    for (int i = 0; i < 4 && ok; i++) {
        if (*s < '0' || *s > '9') { ok = 0; break; }
        int v = 0;
        while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); if (v > 255) { ok = 0; break; } }
        if (!ok) break;
        a[i] = v;
        if (i < 3) { if (*s != '.') ok = 0; else s++; }
    }
    if (ok && *s == 0) {
        for (int i = 0; i < 4; i++) ip[i] = (uint8_t)a[i];
        return 0;
    }
    return zh_resolve(host, ip);
}

static SSL_CTX *zh_ctx;
static BIO_METHOD *zh_bm;

static int zh_bio_read(BIO *b, char *buf, int n)
{
    (void)b;
    int r = recv(zh_c.fd, buf, n, 0);
    return r < 0 ? -1 : r;
}

static int zh_bio_write(BIO *b, const char *buf, int n)
{
    (void)b;
    int w = send(zh_c.fd, buf, n, 0);
    return w <= 0 ? -1 : w;
}

static long zh_bio_ctrl(BIO *b, int cmd, long num, void *ptr)
{
    (void)b; (void)num; (void)ptr;
    return cmd == BIO_CTRL_FLUSH;
}

static int zh_ctx_init(void)
{
    if (zh_ctx) return 0;
    const char *path = getenv("CURL_CA_BUNDLE");
    if (!path || !*path) path = getenv("SSL_CERT_FILE");
    if (!path || !*path) path = "/certs/ca-bundle.pem";
    zh_bm = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "zhsock");
    zh_ctx = SSL_CTX_new(TLS_client_method());
    if (!zh_bm || !zh_ctx) return -1;
    BIO_meth_set_read(zh_bm, zh_bio_read);
    BIO_meth_set_write(zh_bm, zh_bio_write);
    BIO_meth_set_ctrl(zh_bm, zh_bio_ctrl);
    SSL_CTX_set_min_proto_version(zh_ctx, TLS1_2_VERSION);
    SSL_CTX_set_options(zh_ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);
    SSL_CTX_load_verify_file(zh_ctx, path);
    return 0;
}

static int zh_tls_open(const char *host, int insecure)
{
    struct in_addr ia;
    struct timeval tv;
    zh_c.verify = X509_V_OK;
    zh_c.err = 0;
    if (zh_ctx_init() < 0) return -1;
    zh_c.ssl = SSL_new(zh_ctx);
    BIO *bio = BIO_new(zh_bm);
    if (!zh_c.ssl || !bio) { BIO_free(bio); goto bad; }
    BIO_set_init(bio, 1);
    SSL_set_bio(zh_c.ssl, bio, bio);
    SSL_set_connect_state(zh_c.ssl);
    SSL_set_verify(zh_c.ssl, insecure ? SSL_VERIFY_NONE : SSL_VERIFY_PEER, NULL);
    if (inet_pton(AF_INET, host, &ia) == 1) {
        if (!X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(zh_c.ssl), host)) goto bad;
    } else if (!SSL_set_tlsext_host_name(zh_c.ssl, host) || !SSL_set1_host(zh_c.ssl, host)) {
        goto bad;
    }
    gettimeofday(&tv, NULL);
    if ((uint64_t)tv.tv_sec < ZH_MIN_SANE_TIME)
        X509_VERIFY_PARAM_set_time(SSL_get0_param(zh_c.ssl), (time_t)ZH_MIN_SANE_TIME);
    return 0;
bad:
    SSL_free(zh_c.ssl);
    zh_c.ssl = NULL;
    return -1;
}

static int zh_raw_send(int fd, const void *b, size_t n)
{
    const char *p = b;
    while (n) {
        int w = send(fd, p, n, 0);
        if (w <= 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int zh_ssl_fail(int ret)
{
    int e = SSL_get_error(zh_c.ssl, ret);
    if (e == SSL_ERROR_ZERO_RETURN) return 0;
    zh_c.verify = SSL_get_verify_result(zh_c.ssl);
    zh_c.err = ERR_get_error();
    return -1;
}

static int zh_conn_read(void *buf, size_t n)
{
    if (!zh_c.tls) {
        int r = recv(zh_c.fd, buf, n, 0);
        return r < 0 ? -1 : r;
    }
    ERR_clear_error();
    int r = SSL_read(zh_c.ssl, buf, n > 16384 ? 16384 : (int)n);
    return r > 0 ? r : zh_ssl_fail(r);
}

static int zh_conn_write(const void *buf, size_t n)
{
    if (!zh_c.tls) return zh_raw_send(zh_c.fd, buf, n);
    const char *p = buf;
    while (n) {
        ERR_clear_error();
        int w = SSL_write(zh_c.ssl, p, n > 16384 ? 16384 : (int)n);
        if (w <= 0) { zh_ssl_fail(w); return -1; }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static void zh_close(void)
{
    if (zh_c.fd < 0) return;
    if (zh_c.ssl) {
        if (SSL_is_init_finished(zh_c.ssl)) SSL_shutdown(zh_c.ssl);
        SSL_free(zh_c.ssl);
        zh_c.ssl = NULL;
    }
    close(zh_c.fd);
    zh_c.fd = -1;
}

static int zh_connect(const zh_url *u, const zh_req *q)
{
    uint8_t ip[4];
    int last = ZH_E_CONN;
    for (int a = 0; a < 4; a++) {
        if (zh_resolve_host(u->host, ip) < 0) { last = ZH_E_DNS; continue; }
        int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd < 0) { last = ZH_E_CONN; continue; }
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof addr);
        addr.sin_family = AF_INET;
        addr.sin_port = htons((uint16_t)u->port);
        memcpy(&addr.sin_addr.s_addr, ip, 4);
        if (connect(fd, (const struct sockaddr *)&addr, sizeof addr) < 0) { close(fd); last = ZH_E_CONN; continue; }
        zh_c.fd = fd;
        zh_c.tls = 0;
        if (u->https) {
            if (zh_tls_open(u->host, q->insecure) < 0) { close(fd); zh_c.fd = -1; return ZH_E_TLS; }
            zh_c.tls = 1;
        }
        return 0;
    }
    return last;
}

static int zh_fill(void)
{
    int r = zh_conn_read(zh_rb, sizeof zh_rb);
    zh_rp = 0;
    zh_rl = r > 0 ? (size_t)r : 0;
    return r;
}

static int zh_getc(void)
{
    if (zh_rp >= zh_rl && zh_fill() <= 0) return -1;
    return zh_rb[zh_rp++];
}

static int zh_read_head(void)
{
    size_t n = 0;
    for (;;) {
        int c = zh_getc();
        if (c < 0) return n == 0 ? 0 : -1;
        if (n >= sizeof zh_hb - 1) return -1;
        zh_hb[n++] = (char)c;
        if (n >= 4 && !memcmp(zh_hb + n - 4, "\r\n\r\n", 4)) { zh_hb[n] = 0; return (int)n; }
    }
}

static int zh_parse_head(zh_res *r, int *chunked)
{
    char *s = zh_hb;
    if (strncmp(s, "HTTP/", 5)) return -1;
    while (*s && *s != ' ') s++;
    if (!*s) return -1;
    r->status = (int)zh_atol(s + 1);
    r->clen = -1;
    r->loc[0] = 0;
    r->ctype[0] = 0;
    *chunked = 0;
    char *l = strstr(zh_hb, "\r\n");
    while (l) {
        l += 2;
        if (l[0] == '\r') break;
        char *e = strstr(l, "\r\n");
        if (!e) break;
        if (!zh_ncase(l, "content-length:", 15)) {
            const char *v = l + 15;
            while (*v == ' ') v++;
            r->clen = zh_atol(v);
        } else if (!zh_ncase(l, "transfer-encoding:", 18)) {
            for (char *q = l + 18; q + 7 <= e; q++) if (!zh_ncase(q, "chunked", 7)) *chunked = 1;
        } else if (!zh_ncase(l, "location:", 9)) {
            char *v = l + 9;
            while (*v == ' ') v++;
            size_t n = (size_t)(e - v);
            if (n >= sizeof r->loc) n = sizeof r->loc - 1;
            memcpy(r->loc, v, n);
            r->loc[n] = 0;
        } else if (!zh_ncase(l, "content-type:", 13)) {
            char *v = l + 13;
            while (*v == ' ') v++;
            size_t n = (size_t)(e - v);
            if (n >= sizeof r->ctype) n = sizeof r->ctype - 1;
            memcpy(r->ctype, v, n);
            r->ctype[n] = 0;
        }
        l = e;
    }
    return 0;
}

static int zh_copy(zh_req *q, zh_res *r, long n, int discard)
{
    while (n != 0) {
        if (zh_rp >= zh_rl) {
            int a = zh_fill();
            if (a < 0) return ZH_E_RECV;
            if (a == 0) return n < 0 ? 0 : ZH_E_RECV;
        }
        size_t take = zh_rl - zh_rp;
        if (n > 0 && (long)take > n) take = (size_t)n;
        if (!discard) {
            if (q->sink(q->sink_ctx, zh_rb + zh_rp, take)) return ZH_E_SINK;
            r->got += (long)take;
        }
        zh_rp += take;
        if (n > 0) n -= (long)take;
    }
    return 0;
}

static int zh_chunked(zh_req *q, zh_res *r, int discard)
{
    for (;;) {
        long sz = 0;
        int c, any = 0;
        while ((c = zh_getc()) >= 0) {
            int d = zh_hexv(c);
            if (d < 0) break;
            sz = sz * 16 + d;
            any = 1;
        }
        if (c < 0 || !any) return ZH_E_RECV;
        while (c != '\n') { c = zh_getc(); if (c < 0) return ZH_E_RECV; }
        if (sz == 0) break;
        int e = zh_copy(q, r, sz, discard);
        if (e) return e;
        c = zh_getc();
        if (c == '\r') c = zh_getc();
        if (c != '\n') return ZH_E_RECV;
    }
    for (;;) {
        int len = 0, c;
        while ((c = zh_getc()) >= 0 && c != '\n') if (c != '\r') len++;
        if (c < 0 || len == 0) break;
    }
    return 0;
}

static int zh_has_hdr(const zh_req *q, const char *name)
{
    size_t n = strlen(name);
    for (int i = 0; i < q->nhdr; i++) if (!zh_ncase(q->hdr[i], name, n)) return 1;
    return 0;
}

#define ZH_APP(...) do { int _n = snprintf(zh_qb + o, sizeof zh_qb - o, __VA_ARGS__); if (_n < 0 || (size_t)_n >= sizeof zh_qb - o) return -1; o += (size_t)_n; } while (0)

static int zh_build(const zh_req *q, const char *method, const zh_url *u, const char *cred, size_t blen)
{
    size_t o = 0;
    ZH_APP("%s %s HTTP/1.1\r\n", method, u->path);
    if (u->port == (u->https ? 443 : 80)) ZH_APP("Host: %s\r\n", u->host);
    else ZH_APP("Host: %s:%d\r\n", u->host, u->port);
    if (!zh_has_hdr(q, "user-agent:")) ZH_APP("User-Agent: %s\r\n", q->ua ? q->ua : "ZenOS/1.0");
    if (!zh_has_hdr(q, "accept:")) ZH_APP("Accept: */*\r\n");
    ZH_APP("Accept-Encoding: identity\r\nConnection: close\r\n");
    if (q->referer) ZH_APP("Referer: %s\r\n", q->referer);
    if (cred && !zh_has_hdr(q, "authorization:")) {
        char enc[400];
        if (strlen(cred) > 250) return -1;
        zh_b64(cred, enc);
        ZH_APP("Authorization: Basic %s\r\n", enc);
    }
    for (int i = 0; i < q->nhdr; i++) ZH_APP("%s\r\n", q->hdr[i]);
    if (blen || !strcmp(method, "POST") || !strcmp(method, "PUT")) {
        ZH_APP("Content-Length: %lu\r\n", (unsigned long)blen);
        if (blen && !strcmp(method, "POST") && !zh_has_hdr(q, "content-type:"))
            ZH_APP("Content-Type: application/x-www-form-urlencoded\r\n");
    }
    ZH_APP("\r\n");
    return (int)o;
}

static void zh_dump(const char *pfx, const char *s)
{
    while (*s) {
        const char *e = strstr(s, "\r\n");
        if (!e) break;
        if (e == s) { s += 2; continue; }
        fprintf(stderr, "%s%.*s\n", pfx, (int)(e - s), s);
        s = e + 2;
    }
}

static int zh_tls_fail(zh_res *r)
{
    if (!zh_c.tls) return 0;
    long v = zh_c.verify;
    if (v == X509_V_OK && !zh_c.err) return 0;
    if (v == X509_V_ERR_CERT_HAS_EXPIRED || v == X509_V_ERR_CERT_NOT_YET_VALID)
        snprintf(r->err, sizeof r->err, "certificate expired or not yet valid");
    else if (v == X509_V_ERR_HOSTNAME_MISMATCH || v == X509_V_ERR_IP_ADDRESS_MISMATCH)
        snprintf(r->err, sizeof r->err, "certificate does not match host name");
    else if (v != X509_V_OK) snprintf(r->err, sizeof r->err, "certificate is not trusted");
    else snprintf(r->err, sizeof r->err, "TLS error %lx", zh_c.err);
    return 1;
}

static void zh_seterr(zh_res *r, int e, const char *host)
{
    if (r->err[0]) return;
    switch (e) {
    case ZH_E_URL: snprintf(r->err, sizeof r->err, "invalid URL"); break;
    case ZH_E_DNS: snprintf(r->err, sizeof r->err, "could not resolve host %s", host); break;
    case ZH_E_CONN: snprintf(r->err, sizeof r->err, "failed to connect to %s", host); break;
    case ZH_E_HDR: snprintf(r->err, sizeof r->err, "malformed HTTP response"); break;
    case ZH_E_SINK: snprintf(r->err, sizeof r->err, "write error"); break;
    case ZH_E_TLS: snprintf(r->err, sizeof r->err, "TLS setup failed"); break;
    case ZH_E_REDIR: snprintf(r->err, sizeof r->err, "too many redirects"); break;
    case ZH_E_SEND: snprintf(r->err, sizeof r->err, "send failed"); break;
    case ZH_E_RECV: snprintf(r->err, sizeof r->err, "connection closed before transfer completed"); break;
    }
}

static int zh_fail(zh_res *r, int e, const char *host)
{
    if (zh_tls_fail(r)) e = ZH_E_TLS;
    zh_seterr(r, e, host);
    zh_close();
    return e;
}

static int zh_fetch(zh_req *q, zh_res *r)
{
    char url[1200], nurl[1200], method[16];
    const char *body = q->body;
    size_t blen = q->body_len;
    zh_url u, u0;
    int hops = 0;
    memset(r, 0, sizeof *r);
    zh_c.fd = -1;
    snprintf(url, sizeof url, "%s", q->url);
    snprintf(method, sizeof method, "%s", q->method ? q->method : (body ? "POST" : "GET"));
    if (zh_parse_url(url, &u0) < 0) return zh_fail(r, ZH_E_URL, "");
    for (;;) {
        if (zh_parse_url(url, &u) < 0) return zh_fail(r, ZH_E_URL, "");
        snprintf(r->furl, sizeof r->furl, "%s", url);
        int same = !strcmp(u.host, u0.host);
        const char *cred = u.auth[0] ? u.auth : (same ? (q->user ? q->user : (u0.auth[0] ? u0.auth : NULL)) : NULL);
        int rl = zh_build(q, method, &u, cred, blen);
        if (rl < 0) return zh_fail(r, ZH_E_URL, u.host);
        int head = !strcmp(method, "HEAD"), chunked = 0, e;
        for (int tries = 0;; tries++) {
            e = zh_connect(&u, q);
            if (e) return zh_fail(r, e, u.host);
            if (q->verbose) {
                fprintf(stderr, "* connected to %s port %d%s\n", u.host, u.port, u.https ? " (TLS)" : "");
                zh_dump("> ", zh_qb);
            }
            int h = -1;
            if (zh_conn_write(zh_qb, (size_t)rl) == 0 && (!blen || zh_conn_write(body, blen) == 0)) {
                zh_rp = zh_rl = 0;
                h = zh_read_head();
                if (h > 0) break;
                e = h < 0 ? ZH_E_HDR : ZH_E_RECV;
            } else e = ZH_E_SEND;
            if (zh_tls_fail(r) || tries >= 3 || e == ZH_E_HDR || blen) return zh_fail(r, e, u.host);
            zh_close();
        }
        if (zh_parse_head(r, &chunked) < 0) return zh_fail(r, ZH_E_HDR, u.host);
        if (q->verbose) zh_dump("< ", zh_hb);
        if (q->hsink && q->hsink(q->hsink_ctx, zh_hb, strlen(zh_hb))) return zh_fail(r, ZH_E_SINK, u.host);
        int st = r->status;
        int redir = (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) && q->follow && r->loc[0];
        int nobody = head || st == 204 || st == 304 || (st >= 100 && st < 200);
        if (redir) {
            if (++hops > q->maxredir) return zh_fail(r, ZH_E_REDIR, u.host);
            if (!nobody) {
                e = chunked ? zh_chunked(q, r, 1) : zh_copy(q, r, r->clen, 1);
                (void)e;
            }
            zh_close();
            if (zh_resolve_loc(&u, r->loc, nurl, sizeof nurl) < 0) return zh_fail(r, ZH_E_URL, u.host);
            if (st == 303 || ((st == 301 || st == 302) && !strcmp(method, "POST"))) {
                if (strcmp(method, "HEAD")) snprintf(method, sizeof method, "GET");
                body = NULL;
                blen = 0;
            }
            memcpy(url, nurl, sizeof url);
            continue;
        }
        if (q->on_head && q->on_head(q->head_ctx, r)) { zh_close(); return ZH_E_ABORT; }
        e = 0;
        if (!nobody) e = chunked ? zh_chunked(q, r, 0) : zh_copy(q, r, r->clen, 0);
        if (e) return zh_fail(r, e, u.host);
        zh_close();
        return 0;
    }
}

#endif
