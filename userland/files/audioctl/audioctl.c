#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include "../../userlib.h"

#define IOC_SET_RATE 0x4101
#define IOC_GET_RATE 0x4102
#define IN_CHUNK 8192
#define OUT_FRAMES 1024
#define DEFAULT_DEV "/dev/dsp"

typedef struct {
    uint32_t rate;
    int channels;
    int bits;
    int is_signed;
    int big_endian;
} fmt_t;

static uint8_t pushback[12];
static int pb_len;
static int pb_pos;

static ssize_t in_read(int fd, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (pb_pos < pb_len && got < n)
        p[got++] = pushback[pb_pos++];
    if (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0)
            return got ? (ssize_t)got : -1;
        got += (size_t)r;
    }
    return (ssize_t)got;
}

static int read_full(int fd, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = in_read(fd, p + got, n - got);
        if (r <= 0)
            return -1;
        got += (size_t)r;
    }
    return 0;
}

static int skip_bytes(int fd, uint32_t n)
{
    uint8_t tmp[256];
    while (n) {
        uint32_t c = n < sizeof(tmp) ? n : (uint32_t)sizeof(tmp);
        if (read_full(fd, tmp, c) < 0)
            return -1;
        n -= c;
    }
    return 0;
}

static uint32_t rd16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int sniff_wav(int fd, fmt_t *f, uint64_t *limit)
{
    uint8_t h[12];
    int n = 0;
    while (n < 12) {
        ssize_t r = read(fd, h + n, (size_t)(12 - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    if (n != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        memcpy(pushback, h, (size_t)n);
        pb_len = n;
        pb_pos = 0;
        return 0;
    }
    int have_fmt = 0;
    for (;;) {
        uint8_t ch[8];
        if (read_full(fd, ch, 8) < 0)
            return -1;
        uint32_t sz = rd32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            uint8_t b[40];
            uint32_t take = sz < sizeof(b) ? sz : (uint32_t)sizeof(b);
            if (take < 16 || read_full(fd, b, take) < 0)
                return -1;
            if (skip_bytes(fd, (sz - take) + (sz & 1)) < 0)
                return -1;
            uint32_t tag = rd16(b);
            if (tag != 1 && tag != 0xFFFE)
                return -1;
            f->channels = (int)rd16(b + 2);
            f->rate = rd32(b + 4);
            f->bits = (int)rd16(b + 14);
            f->is_signed = f->bits > 8;
            f->big_endian = 0;
            have_fmt = 1;
        } else if (!memcmp(ch, "data", 4)) {
            *limit = (sz == 0 || sz == 0xFFFFFFFFu) ? 0 : sz;
            return have_fmt ? 1 : -1;
        } else {
            if (skip_bytes(fd, sz + (sz & 1)) < 0)
                return -1;
        }
    }
}

static int is_alnum(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z');
}

static int has_tok(const char *s, const char *tok)
{
    size_t len = strlen(tok);
    const char *p = s;
    while ((p = strstr(p, tok)) != NULL) {
        int before = p == s || !is_alnum(p[-1]);
        int after = !is_alnum(p[len]);
        if (before && after)
            return 1;
        p++;
    }
    return 0;
}

static void name_hints(const char *path, fmt_t *f)
{
    static const uint32_t rates[] = {8000, 11025, 12000, 16000, 22050,
                                     24000, 32000, 44100, 48000, 96000};
    char n[128];
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t i = 0;
    for (; base[i] && i < sizeof(n) - 1; i++) {
        char c = base[i];
        n[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    n[i] = 0;
    for (size_t j = 0; j < sizeof(rates) / sizeof(rates[0]); j++) {
        char t[16];
        snprintf(t, sizeof(t), "%u", (unsigned)rates[j]);
        if (strstr(n, t))
            f->rate = rates[j];
    }
    if (has_tok(n, "mono"))
        f->channels = 1;
    if (has_tok(n, "stereo"))
        f->channels = 2;
    if (has_tok(n, "u8") || has_tok(n, "8bit")) {
        f->bits = 8;
        f->is_signed = 0;
    }
    if (has_tok(n, "s8")) {
        f->bits = 8;
        f->is_signed = 1;
    }
    if (has_tok(n, "16bit") || has_tok(n, "s16")) {
        f->bits = 16;
        f->is_signed = 1;
    }
    if (has_tok(n, "24bit") || has_tok(n, "s24")) {
        f->bits = 24;
        f->is_signed = 1;
    }
    if (has_tok(n, "32bit") || has_tok(n, "s32")) {
        f->bits = 32;
        f->is_signed = 1;
    }
}

static int parse_fmt(const char *s, fmt_t *f)
{
    if (*s == 's')
        f->is_signed = 1;
    else if (*s == 'u')
        f->is_signed = 0;
    else
        return -1;
    s++;
    int b = 0;
    while (*s >= '0' && *s <= '9')
        b = b * 10 + (*s++ - '0');
    if (b != 8 && b != 16 && b != 24 && b != 32)
        return -1;
    f->bits = b;
    f->big_endian = 0;
    if (!*s)
        return 0;
    if (!strcmp(s, "le"))
        return 0;
    if (!strcmp(s, "be")) {
        f->big_endian = 1;
        return 0;
    }
    return -1;
}

static int16_t clamp16(int32_t v)
{
    if (v > 32767)
        return 32767;
    if (v < -32768)
        return -32768;
    return (int16_t)v;
}

static int32_t sample(const uint8_t *p, const fmt_t *f)
{
    uint32_t u = 0;
    int n = f->bits / 8;
    for (int i = 0; i < n; i++)
        u = (u << 8) | p[f->big_endian ? i : n - 1 - i];
    if (!f->is_signed)
        u ^= 1u << (f->bits - 1);
    return (int32_t)(u << (32 - f->bits)) >> 16;
}

static int write_all(int dev, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        ssize_t w = write(dev, p, n);
        if (w <= 0)
            return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int play(int in, int dev, const fmt_t *f, uint32_t out_rate,
                int32_t vol, uint64_t limit)
{
    static uint8_t ib[IN_CHUNK];
    static int16_t ob[OUT_FRAMES * 2];
    uint32_t bps = (uint32_t)f->bits / 8;
    uint32_t fs = bps * (uint32_t)f->channels;
    uint32_t step = (uint32_t)(((uint64_t)f->rate << 16) / out_rate);
    uint64_t left = limit ? limit : UINT64_MAX;
    uint32_t have = 0;
    uint32_t on = 0;
    uint32_t frac = 65536;
    int32_t pl = 0, pr = 0, cl = 0, cr = 0;

    for (;;) {
        uint32_t want = (uint32_t)(sizeof(ib) - have);
        if ((uint64_t)want > left)
            want = (uint32_t)left;
        if (!want)
            break;
        ssize_t r = in_read(in, ib + have, want);
        if (r <= 0)
            break;
        if (limit)
            left -= (uint64_t)r;
        have += (uint32_t)r;
        uint32_t frames = have / fs;
        for (uint32_t k = 0; k < frames; k++) {
            const uint8_t *p = ib + (size_t)k * fs;
            int32_t nl = sample(p, f);
            int32_t nr = f->channels > 1 ? sample(p + bps, f) : nl;
            pl = cl;
            pr = cr;
            cl = nl;
            cr = nr;
            while (frac < 65536) {
                int32_t l = pl + (int32_t)(((int64_t)(cl - pl) * frac) >> 16);
                int32_t rr = pr + (int32_t)(((int64_t)(cr - pr) * frac) >> 16);
                ob[on * 2] = clamp16(l * vol / 100);
                ob[on * 2 + 1] = clamp16(rr * vol / 100);
                if (++on == OUT_FRAMES) {
                    if (write_all(dev, ob, (size_t)on * 4) < 0)
                        return -1;
                    on = 0;
                }
                frac += step;
            }
            frac -= 65536;
        }
        uint32_t used = frames * fs;
        have -= used;
        memmove(ib, ib + used, have);
    }
    if (on && write_all(dev, ob, (size_t)on * 4) < 0)
        return -1;
    return 0;
}

static void usage(void)
{
    fputs("Usage: audioctl [options] <file|->\n"
          "  -r HZ     input sample rate\n"
          "  -c N      input channels\n"
          "  -b BITS   input bits (8, 16, 24, 32)\n"
          "  -f FMT    input format: s8 u8 s16le s16be u16le s24le s32le ...\n"
          "  -R HZ     force device rate\n"
          "  -n        keep device rate, always resample to it\n"
          "  -g PCT    volume percent (0-400, default 100)\n"
          "  -d DEV    device (default /dev/dsp)\n"
          "  -m        manual: no WAV or filename detection\n"
          "  -i        show device rate and exit\n"
          "  -q        quiet\n"
          "Auto mode reads WAV headers and name hints like song_22050_mono_u8.raw.\n"
          "Raw defaults: 44100 Hz, 2 channels, s16le.\n",
          stdout);
}

int main(int argc, char *argv[])
{
    fmt_t f = {44100, 2, 16, 1, 0};
    fmt_t cli = f;
    int o_rate = 0, o_ch = 0, o_fmt = 0, o_bits = 0;
    uint32_t dev_rate = 0;
    int keep_rate = 0, manual = 0, info = 0, quiet = 0;
    int32_t vol = 100;
    const char *devpath = DEFAULT_DEV;
    const char *path = NULL;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) {
            path = a;
            continue;
        }
        char o = a[1];
        if (o == 'n') {
            keep_rate = 1;
        } else if (o == 'm') {
            manual = 1;
        } else if (o == 'i') {
            info = 1;
        } else if (o == 'q') {
            quiet = 1;
        } else if (o == 'h') {
            usage();
            return 0;
        } else if (strchr("rcbfRgd", o)) {
            const char *v = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (!v) {
                usage();
                return 1;
            }
            if (o == 'r') {
                cli.rate = (uint32_t)atoi(v);
                o_rate = 1;
            } else if (o == 'c') {
                cli.channels = atoi(v);
                o_ch = 1;
            } else if (o == 'b') {
                cli.bits = atoi(v);
                o_bits = 1;
            } else if (o == 'f') {
                if (parse_fmt(v, &cli) < 0) {
                    fputs("audioctl: bad format\n", stdout);
                    return 1;
                }
                o_fmt = 1;
            } else if (o == 'R') {
                dev_rate = (uint32_t)atoi(v);
            } else if (o == 'g') {
                vol = atoi(v);
            } else {
                devpath = v;
            }
        } else {
            usage();
            return 1;
        }
    }

    int dev = open(devpath, O_WRONLY);
    if (dev < 0) {
        fputs("audioctl: cannot open device\n", stdout);
        return 1;
    }
    uint32_t cur = 0;
    if (zen_ioctl(dev, IOC_GET_RATE, &cur) < 0)
        cur = 0;

    if (info) {
        printf("%s: rate %u Hz, format s16le stereo\n", devpath, (unsigned)cur);
        close(dev);
        return 0;
    }
    if (!path) {
        usage();
        close(dev);
        return 1;
    }

    int in = strcmp(path, "-") ? open(path, O_RDONLY) : 0;
    if (in < 0) {
        fputs("audioctl: cannot open input\n", stdout);
        close(dev);
        return 1;
    }

    uint64_t limit = 0;
    if (!manual) {
        int w = sniff_wav(in, &f, &limit);
        if (w < 0) {
            fputs("audioctl: unsupported or broken WAV\n", stdout);
            return 1;
        }
        if (w == 0 && in != 0)
            name_hints(path, &f);
    }
    if (o_rate)
        f.rate = cli.rate;
    if (o_ch)
        f.channels = cli.channels;
    if (o_bits) {
        f.bits = cli.bits;
        f.is_signed = f.bits > 8;
    }
    if (o_fmt) {
        f.bits = cli.bits;
        f.is_signed = cli.is_signed;
        f.big_endian = cli.big_endian;
    }
    if (f.bits != 8 && f.bits != 16 && f.bits != 24 && f.bits != 32) {
        fputs("audioctl: unsupported bit depth\n", stdout);
        return 1;
    }
    if (f.channels < 1 || f.channels > 8 || f.rate < 1000 || f.rate > 192000) {
        fputs("audioctl: unsupported channels or rate\n", stdout);
        return 1;
    }
    if (vol < 0 || vol > 400)
        vol = 100;

    uint32_t want = dev_rate ? dev_rate : f.rate;
    if (cur != want && (dev_rate || !keep_rate)) {
        uint32_t w = want;
        if (zen_ioctl(dev, IOC_SET_RATE, &w) < 0 && dev_rate && !quiet)
            fputs("audioctl: device rejected rate, resampling\n", stdout);
    }
    uint32_t out_rate = 0;
    if (zen_ioctl(dev, IOC_GET_RATE, &out_rate) < 0 || !out_rate)
        out_rate = cur ? cur : 44100;

    if (!quiet)
        printf("audioctl: %u Hz %uch %c%u%s -> %u Hz s16le stereo%s\n",
               (unsigned)f.rate, (unsigned)f.channels, f.is_signed ? 's' : 'u',
               (unsigned)f.bits, f.bits > 8 ? (f.big_endian ? "be" : "le") : "",
               (unsigned)out_rate, out_rate == f.rate ? "" : " (resampled)");

    int rc = play(in, dev, &f, out_rate, vol, limit);
    if (rc < 0)
        fputs("audioctl: write failed\n", stdout);
    if (in)
        close(in);
    close(dev);
    return rc < 0 ? 1 : 0;
}
