#ifndef ZEN_ICONV_H
#define ZEN_ICONV_H
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

enum { ZI_UTF8 = 1, ZI_ASCII, ZI_LATIN1, ZI_CP1252, ZI_UTF16LE, ZI_UTF16BE };

struct zen_iconv {
    int from;
    int to;
    int ignore;
    int translit;
};

typedef struct zen_iconv *iconv_t;

static const uint16_t zi_cp1252[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178
};

static int zi_lookup(const char *name, int *ignore, int *translit)
{
    char buf[64];
    size_t n = 0;
    char *suffix;
    while (name[n] && n < sizeof(buf) - 1) {
        buf[n] = (char)toupper((unsigned char)name[n]);
        n++;
    }
    buf[n] = 0;
    suffix = strstr(buf, "//");
    if (suffix) {
        if (strstr(suffix, "IGNORE") && ignore)
            *ignore = 1;
        if (strstr(suffix, "TRANSLIT") && translit)
            *translit = 1;
        *suffix = 0;
    }
    if (!buf[0] || !strcmp(buf, "UTF-8") || !strcmp(buf, "UTF8") ||
        !strcmp(buf, "CHAR") || !strcmp(buf, "LOCALE"))
        return ZI_UTF8;
    if (!strcmp(buf, "ASCII") || !strcmp(buf, "US-ASCII") || !strcmp(buf, "ANSI_X3.4-1968"))
        return ZI_ASCII;
    if (!strcmp(buf, "ISO-8859-1") || !strcmp(buf, "ISO_8859-1") ||
        !strcmp(buf, "LATIN1") || !strcmp(buf, "L1") || !strcmp(buf, "ISO8859-1"))
        return ZI_LATIN1;
    if (!strcmp(buf, "WINDOWS-1252") || !strcmp(buf, "CP1252"))
        return ZI_CP1252;
    if (!strcmp(buf, "UTF-16LE") || !strcmp(buf, "UCS-2LE"))
        return ZI_UTF16LE;
    if (!strcmp(buf, "UTF-16BE") || !strcmp(buf, "UCS-2BE"))
        return ZI_UTF16BE;
    return 0;
}

static iconv_t iconv_open(const char *tocode, const char *fromcode)
{
    iconv_t cd;
    int ignore = 0, translit = 0;
    int to = zi_lookup(tocode, &ignore, &translit);
    int from = zi_lookup(fromcode, NULL, NULL);
    if (!to || !from) {
        errno = EINVAL;
        return (iconv_t)-1;
    }
    cd = calloc(1, sizeof(*cd));
    if (!cd)
        return (iconv_t)-1;
    cd->from = from;
    cd->to = to;
    cd->ignore = ignore;
    cd->translit = translit;
    return cd;
}

static int iconv_close(iconv_t cd)
{
    free(cd);
    return 0;
}

static int zi_decode(int enc, const unsigned char *p, size_t left, uint32_t *cp, size_t *used)
{
    unsigned c = p[0];
    switch (enc) {
    case ZI_ASCII:
        if (c >= 0x80)
            return EILSEQ;
        *cp = c;
        *used = 1;
        return 0;
    case ZI_LATIN1:
        *cp = c;
        *used = 1;
        return 0;
    case ZI_CP1252:
        if (c >= 0x80 && c < 0xA0) {
            if (!zi_cp1252[c - 0x80])
                return EILSEQ;
            *cp = zi_cp1252[c - 0x80];
        } else {
            *cp = c;
        }
        *used = 1;
        return 0;
    case ZI_UTF16LE:
    case ZI_UTF16BE: {
        uint32_t u, u2;
        if (left < 2)
            return EINVAL;
        u = enc == ZI_UTF16LE ? (p[0] | (p[1] << 8)) : ((p[0] << 8) | p[1]);
        *used = 2;
        if (u >= 0xD800 && u < 0xDC00) {
            if (left < 4)
                return EINVAL;
            u2 = enc == ZI_UTF16LE ? (p[2] | (p[3] << 8)) : ((p[2] << 8) | p[3]);
            if (u2 < 0xDC00 || u2 >= 0xE000)
                return EILSEQ;
            u = 0x10000 + ((u - 0xD800) << 10) + (u2 - 0xDC00);
            *used = 4;
        } else if (u >= 0xDC00 && u < 0xE000) {
            return EILSEQ;
        }
        *cp = u;
        return 0;
    }
    default: {
        size_t len, i;
        uint32_t u;
        if (c < 0x80) {
            *cp = c;
            *used = 1;
            return 0;
        }
        if (c >= 0xC2 && c < 0xE0) {
            len = 2;
            u = c & 0x1F;
        } else if (c >= 0xE0 && c < 0xF0) {
            len = 3;
            u = c & 0x0F;
        } else if (c >= 0xF0 && c < 0xF5) {
            len = 4;
            u = c & 0x07;
        } else {
            return EILSEQ;
        }
        for (i = 1; i < len; i++) {
            if (i >= left)
                return EINVAL;
            if ((p[i] & 0xC0) != 0x80)
                return EILSEQ;
            u = (u << 6) | (p[i] & 0x3F);
        }
        if ((len == 3 && u < 0x800) || (len == 4 && (u < 0x10000 || u > 0x10FFFF)) ||
            (u >= 0xD800 && u < 0xE000))
            return EILSEQ;
        *cp = u;
        *used = len;
        return 0;
    }
    }
}

static int zi_encode(int enc, uint32_t cp, unsigned char *out, size_t left, size_t *used)
{
    size_t need;
    int i;
    switch (enc) {
    case ZI_ASCII:
    case ZI_LATIN1:
    case ZI_CP1252:
        if (enc == ZI_ASCII ? cp >= 0x80 : cp >= 0x100) {
            if (enc != ZI_CP1252)
                return EILSEQ;
            for (i = 0; i < 32; i++)
                if (zi_cp1252[i] == cp && cp)
                    break;
            if (i == 32)
                return EILSEQ;
            if (!left)
                return E2BIG;
            out[0] = (unsigned char)(0x80 + i);
            *used = 1;
            return 0;
        }
        if (enc == ZI_CP1252 && cp >= 0x80 && cp < 0xA0)
            return EILSEQ;
        if (!left)
            return E2BIG;
        out[0] = (unsigned char)cp;
        *used = 1;
        return 0;
    case ZI_UTF16LE:
    case ZI_UTF16BE: {
        uint32_t w[2];
        int n = 1, k;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            w[0] = 0xD800 + (cp >> 10);
            w[1] = 0xDC00 + (cp & 0x3FF);
            n = 2;
        } else {
            w[0] = cp;
        }
        if (left < (size_t)n * 2)
            return E2BIG;
        for (k = 0; k < n; k++) {
            out[k * 2] = enc == ZI_UTF16LE ? (w[k] & 0xFF) : (w[k] >> 8);
            out[k * 2 + 1] = enc == ZI_UTF16LE ? (w[k] >> 8) : (w[k] & 0xFF);
        }
        *used = (size_t)n * 2;
        return 0;
    }
    default:
        need = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
        if (left < need)
            return E2BIG;
        if (need == 1) {
            out[0] = (unsigned char)cp;
        } else if (need == 2) {
            out[0] = 0xC0 | (cp >> 6);
            out[1] = 0x80 | (cp & 0x3F);
        } else if (need == 3) {
            out[0] = 0xE0 | (cp >> 12);
            out[1] = 0x80 | ((cp >> 6) & 0x3F);
            out[2] = 0x80 | (cp & 0x3F);
        } else {
            out[0] = 0xF0 | (cp >> 18);
            out[1] = 0x80 | ((cp >> 12) & 0x3F);
            out[2] = 0x80 | ((cp >> 6) & 0x3F);
            out[3] = 0x80 | (cp & 0x3F);
        }
        *used = need;
        return 0;
    }
}

static size_t iconv(iconv_t cd, char **inbuf, size_t *inleft, char **outbuf, size_t *outleft)
{
    size_t irreversible = 0;
    if (!inbuf || !*inbuf)
        return 0;
    while (*inleft > 0) {
        uint32_t cp;
        size_t in_used = 0, out_used = 0;
        int err = zi_decode(cd->from, (const unsigned char *)*inbuf, *inleft, &cp, &in_used);
        if (err == EINVAL) {
            errno = EINVAL;
            return (size_t)-1;
        }
        if (err) {
            if (cd->ignore) {
                (*inbuf)++;
                (*inleft)--;
                continue;
            }
            errno = EILSEQ;
            return (size_t)-1;
        }
        err = zi_encode(cd->to, cp, (unsigned char *)*outbuf, *outleft, &out_used);
        if (err == EILSEQ) {
            if (cd->translit) {
                err = zi_encode(cd->to, '?', (unsigned char *)*outbuf, *outleft, &out_used);
                irreversible++;
            } else if (cd->ignore) {
                *inbuf += in_used;
                *inleft -= in_used;
                continue;
            }
        }
        if (err) {
            errno = err;
            return (size_t)-1;
        }
        *inbuf += in_used;
        *inleft -= in_used;
        *outbuf += out_used;
        *outleft -= out_used;
    }
    return irreversible;
}
#endif
