#ifndef ZAUTH_H
#define ZAUTH_H

#include <signal.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define Z_HASH_LEN 128

typedef struct
{
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t len;
} z_sha;

static const uint32_t z_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

#define Z_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static inline void z_sha_block(z_sha *s, const uint8_t *p)
{
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (Z_ROR(w[i - 15], 7) ^ Z_ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
               (Z_ROR(w[i - 2], 17) ^ Z_ROR(w[i - 2], 19) ^ (w[i - 2] >> 10));
    memcpy(v, s->h, sizeof(v));
    for (int i = 0; i < 64; i++)
    {
        uint32_t a = v[0], b = v[1], c = v[2], e = v[4];
        uint32_t t1 = v[7] + (Z_ROR(e, 6) ^ Z_ROR(e, 11) ^ Z_ROR(e, 25)) + ((e & v[5]) ^ (~e & v[6])) + z_k[i] + w[i];
        uint32_t t2 = (Z_ROR(a, 2) ^ Z_ROR(a, 13) ^ Z_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        memmove(v + 1, v, 7 * sizeof(*v));
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++)
        s->h[i] += v[i];
}

static inline void z_sha_init(z_sha *s)
{
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof(iv));
    s->len = 0;
}

static inline void z_sha_add(z_sha *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    while (n--)
    {
        s->buf[s->len++ % 64] = *p++;
        if (!(s->len % 64))
            z_sha_block(s, s->buf);
    }
}

static inline void z_sha_end(z_sha *s, uint8_t out[32])
{
    uint64_t bits = s->len * 8;
    uint8_t c = 0x80, l[8];
    z_sha_add(s, &c, 1);
    c = 0;
    while (s->len % 64 != 56)
        z_sha_add(s, &c, 1);
    for (int i = 0; i < 8; i++)
        l[i] = (uint8_t)(bits >> (56 - 8 * i));
    z_sha_add(s, l, 8);
    for (int i = 0; i < 32; i++)
        out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

static inline void z_fill(z_sha *s, const uint8_t *digest, size_t n)
{
    for (; n > 32; n -= 32)
        z_sha_add(s, digest, 32);
    z_sha_add(s, digest, n);
}

static inline int z_crypt(const char *key, const char *salt, char out[Z_HASH_LEN])
{
    size_t kl = strlen(key), sl;
    if (!strncmp(salt, "$5$", 3))
        salt += 3;
    sl = strcspn(salt, "$");
    if (sl > 16)
        sl = 16;
    if (kl > 255)
        return -1;
    z_sha s;
    uint8_t a[32], b[32], p[256], sb[16];
    z_sha_init(&s);
    z_sha_add(&s, key, kl);
    z_sha_add(&s, salt, sl);
    z_sha_add(&s, key, kl);
    z_sha_end(&s, b);
    z_sha_init(&s);
    z_sha_add(&s, key, kl);
    z_sha_add(&s, salt, sl);
    z_fill(&s, b, kl);
    for (size_t n = kl; n; n >>= 1)
    {
        if (n & 1)
            z_sha_add(&s, b, 32);
        else
            z_sha_add(&s, key, kl);
    }
    z_sha_end(&s, a);
    z_sha_init(&s);
    for (size_t i = 0; i < kl; i++)
        z_sha_add(&s, key, kl);
    z_sha_end(&s, b);
    for (size_t i = 0; i < kl; i++)
        p[i] = b[i % 32];
    z_sha_init(&s);
    for (int i = 0; i < 16 + a[0]; i++)
        z_sha_add(&s, salt, sl);
    z_sha_end(&s, b);
    memcpy(sb, b, sl);
    for (int r = 0; r < 5000; r++)
    {
        z_sha_init(&s);
        if (r & 1)
            z_sha_add(&s, p, kl);
        else
            z_sha_add(&s, a, 32);
        if (r % 3)
            z_sha_add(&s, sb, sl);
        if (r % 7)
            z_sha_add(&s, p, kl);
        if (r & 1)
            z_sha_add(&s, a, 32);
        else
            z_sha_add(&s, p, kl);
        z_sha_end(&s, a);
    }
    static const char t[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    char *o = out + sprintf(out, "$5$%.*s$", (int)sl, salt);
    for (int i = 0; i < 11; i++)
    {
        uint32_t v;
        int n = 4;
        if (i < 10)
        {
            int x = i, y = i + 10, z = i + 20, k = (i % 3);
            int hi = k == 0 ? x : k == 1 ? z : y;
            int mid = k == 0 ? y : k == 1 ? x : z;
            int lo = k == 0 ? z : k == 1 ? y : x;
            v = (uint32_t)a[hi] << 16 | (uint32_t)a[mid] << 8 | a[lo];
        }
        else
        {
            v = (uint32_t)a[31] << 8 | a[30];
            n = 3;
        }
        while (n--)
        {
            *o++ = t[v & 63];
            v >>= 6;
        }
    }
    *o = '\0';
    return 0;
}

static inline int z_hash_new(const char *pass, char out[Z_HASH_LEN])
{
    uint8_t r[16];
    char salt[17];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, r, sizeof(r));
    close(fd);
    if (n != sizeof(r))
        return -1;
    for (int i = 0; i < 16; i++)
        salt[i] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789./"[r[i] & 63];
    salt[16] = '\0';
    return z_crypt(pass, salt, out);
}

static inline int z_readline(const char *prompt, char *buf, size_t n, int secret)
{
    struct termios old, t;
    int tty = 0;
    fputs(prompt, stdout);
    fflush(stdout);
    if (!tcgetattr(0, &old))
    {
        t = old;
        t.c_lflag &= ~(tcflag_t)(ECHO | ICANON | ISIG);
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        tty = !tcsetattr(0, secret ? TCSAFLUSH : TCSANOW, &t);
    }
    size_t len = 0;
    char c;
    ssize_t r;
    while ((r = read(0, &c, 1)) == 1 && c != '\n' && c != '\r')
    {
        if (tty && (old.c_lflag & ISIG) && c && ((cc_t)c == old.c_cc[VINTR] || (cc_t)c == old.c_cc[VQUIT]))
        {
            tcsetattr(0, TCSANOW, &old);
            fputc('\n', stdout);
            fflush(stdout);
            raise((cc_t)c == old.c_cc[VINTR] ? SIGINT : SIGQUIT);
            memset(buf, 0, n);
            return -1;
        }
        if (tty && (c == '\b' || c == 127))
        {
            if (len)
            {
                len--;
                if (!secret)
                {
                    fputs("\b \b", stdout);
                    fflush(stdout);
                }
            }
            continue;
        }
        if (len + 1 < n && (!tty || (unsigned char)c >= 32))
        {
            buf[len++] = c;
            if (tty && !secret)
            {
                fputc(c, stdout);
                fflush(stdout);
            }
        }
    }
    buf[len] = '\0';
    if (tty)
    {
        tcsetattr(0, TCSANOW, &old);
        fputc('\n', stdout);
        fflush(stdout);
    }
    return r == 1 ? 0 : -1;
}

static inline int z_valid_name(const char *s)
{
    size_t n = strlen(s);
    if (!n || n > 31 || !((*s >= 'a' && *s <= 'z') || *s == '_'))
        return 0;
    return strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_-") == n;
}

#endif
