#ifndef ZCERTS_H
#define ZCERTS_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <bearssl/bearssl.h>

#define ZC_DEFAULT_BUNDLE "/certs/ca-bundle.pem"

typedef struct {
    unsigned char *data;
    size_t len, cap;
    int failed;
} zc_buf;

static void zc_append(void *ctx, const void *src, size_t len)
{
    zc_buf *b = ctx;
    if (b->failed) return;
    if (b->len + len > b->cap) {
        size_t cap = b->cap ? b->cap : 512;
        while (cap < b->len + len) cap *= 2;
        unsigned char *p = realloc(b->data, cap);
        if (!p) { b->failed = 1; return; }
        b->data = p;
        b->cap = cap;
    }
    memcpy(b->data + b->len, src, len);
    b->len += len;
}

static unsigned char *zc_dup(const void *src, size_t len)
{
    unsigned char *p = malloc(len ? len : 1);
    if (p) memcpy(p, src, len);
    return p;
}

static int zc_make_anchor(const zc_buf *der, br_x509_trust_anchor *ta)
{
    br_x509_decoder_context dc;
    zc_buf dn = {0};
    br_x509_decoder_init(&dc, zc_append, &dn);
    br_x509_decoder_push(&dc, der->data, der->len);
    br_x509_pkey *k = br_x509_decoder_get_pkey(&dc);
    if (!k || dn.failed) { free(dn.data); return -1; }
    memset(ta, 0, sizeof(*ta));
    ta->dn.data = dn.data;
    ta->dn.len = dn.len;
    ta->flags = br_x509_decoder_isCA(&dc) ? BR_X509_TA_CA : 0;
    ta->pkey.key_type = k->key_type;
    if (k->key_type == BR_KEYTYPE_RSA) {
        ta->pkey.key.rsa.n = zc_dup(k->key.rsa.n, k->key.rsa.nlen);
        ta->pkey.key.rsa.nlen = k->key.rsa.nlen;
        ta->pkey.key.rsa.e = zc_dup(k->key.rsa.e, k->key.rsa.elen);
        ta->pkey.key.rsa.elen = k->key.rsa.elen;
        if (ta->pkey.key.rsa.n && ta->pkey.key.rsa.e) return 0;
    } else if (k->key_type == BR_KEYTYPE_EC) {
        ta->pkey.key.ec.curve = k->key.ec.curve;
        ta->pkey.key.ec.q = zc_dup(k->key.ec.q, k->key.ec.qlen);
        ta->pkey.key.ec.qlen = k->key.ec.qlen;
        if (ta->pkey.key.ec.q) return 0;
    }
    free(dn.data);
    return -1;
}

static size_t zc_load_bundle(const char *path, br_x509_trust_anchor **out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    br_pem_decoder_context pc;
    br_pem_decoder_init(&pc);
    br_x509_trust_anchor *list = NULL;
    size_t count = 0, cap = 0, n;
    zc_buf der = {0};
    int inside = 0;
    unsigned char in[1024];
    while ((n = fread(in, 1, sizeof in, f)) > 0) {
        size_t off = 0;
        while (off < n) {
            off += br_pem_decoder_push(&pc, in + off, n - off);
            int ev = br_pem_decoder_event(&pc);
            if (ev == BR_PEM_BEGIN_OBJ) {
                inside = strcmp(br_pem_decoder_name(&pc), "CERTIFICATE") == 0;
                der.len = 0;
                der.failed = 0;
                br_pem_decoder_setdest(&pc, inside ? zc_append : 0, &der);
            } else if (ev == BR_PEM_END_OBJ && inside) {
                inside = 0;
                if (der.failed) continue;
                if (count == cap) {
                    size_t next = cap ? cap * 2 : 64;
                    br_x509_trust_anchor *p = realloc(list, next * sizeof *p);
                    if (!p) continue;
                    list = p;
                    cap = next;
                }
                if (zc_make_anchor(&der, &list[count]) == 0) count++;
            } else if (ev == BR_PEM_ERROR) {
                inside = 0;
                br_pem_decoder_init(&pc);
            }
        }
    }
    fclose(f);
    free(der.data);
    *out = list;
    return count;
}

#endif
