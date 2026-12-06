#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include "../../userlib.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "minimp3.h"

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#define DR_FLAC_NO_WCHAR
#define DRFLAC_ASSERT(x) ((void)0)
#include "dr_flac.h"

#define IOC_SET_RATE 0x4101
#define IOC_GET_RATE 0x4102
#define IN_CHUNK 8192
#define OUT_FRAMES 1024
#define DEFAULT_DEV "/dev/dsp"

enum { T_RAW, T_WAV, T_MP3, T_FLAC };

typedef struct {
    uint32_t rate;
    int channels;
    int bits;
    int is_signed;
    int big_endian;
} fmt_t;

typedef struct {
    int dev;
    uint32_t cur;
    uint32_t dev_rate;
    int keep_rate;
    int quiet;
    int32_t vol;
    uint32_t step;
    uint32_t frac;
    int32_t pl, pr, cl, cr;
    uint32_t on;
    int16_t ob[OUT_FRAMES * 2];
} out_t;

static out_t out;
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

static int skip_bytes(int fd, uint64_t n)
{
    uint8_t tmp[256];
    while (n) {
        uint32_t c = n < sizeof(tmp) ? (uint32_t)n : (uint32_t)sizeof(tmp);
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

static int parse_wav(int fd, fmt_t *f, uint64_t *limit)
{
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
            if (skip_bytes(fd, (uint64_t)(sz - take) + (sz & 1)) < 0)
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
            return have_fmt ? 0 : -1;
        } else {
            if (skip_bytes(fd, (uint64_t)sz + (sz & 1)) < 0)
                return -1;
        }
    }
}

static int sniff_type(int fd, fmt_t *f, uint64_t *limit)
{
    uint8_t h[12];
    int n = 0;
    while (n < 12) {
        ssize_t r = read(fd, h + n, (size_t)(12 - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    memcpy(pushback, h, (size_t)n);
    pb_len = n;
    pb_pos = 0;
    if (n == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) {
        pb_len = 0;
        return parse_wav(fd, f, limit) < 0 ? -1 : T_WAV;
    }
    if (n >= 4 && !memcmp(h, "fLaC", 4))
        return T_FLAC;
    if (n >= 3 && !memcmp(h, "ID3", 3))
        return T_MP3;
    if (n >= 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0)
        return T_MP3;
    return T_RAW;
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

static int parse_type(const char *s)
{
    if (!strcmp(s, "raw"))
        return T_RAW;
    if (!strcmp(s, "wav"))
        return T_WAV;
    if (!strcmp(s, "mp3"))
        return T_MP3;
    if (!strcmp(s, "flac"))
        return T_FLAC;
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

static int write_all(const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        ssize_t w = write(out.dev, p, n);
        if (w <= 0)
            return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int out_flush(void)
{
    if (!out.on)
        return 0;
    int rc = write_all(out.ob, (size_t)out.on * 4);
    out.on = 0;
    return rc;
}

static int out_push(int32_t l, int32_t r)
{
    out.pl = out.cl;
    out.pr = out.cr;
    out.cl = l;
    out.cr = r;
    while (out.frac < 65536) {
        int32_t ol = out.pl + (int32_t)(((int64_t)(out.cl - out.pl) * out.frac) >> 16);
        int32_t or_ = out.pr + (int32_t)(((int64_t)(out.cr - out.pr) * out.frac) >> 16);
        out.ob[out.on * 2] = clamp16(ol * out.vol / 100);
        out.ob[out.on * 2 + 1] = clamp16(or_ * out.vol / 100);
        if (++out.on == OUT_FRAMES && out_flush() < 0)
            return -1;
        out.frac += out.step;
    }
    out.frac -= 65536;
    return 0;
}

static void out_open(uint32_t in_rate, const char *desc)
{
    uint32_t want = out.dev_rate ? out.dev_rate : in_rate;
    if (out.cur != want && (out.dev_rate || !out.keep_rate)) {
        uint32_t w = want;
        if (zen_ioctl(out.dev, IOC_SET_RATE, &w) < 0 && out.dev_rate && !out.quiet)
            fputs("audioctl: device rejected rate, resampling\n", stdout);
    }
    uint32_t out_rate = 0;
    if (zen_ioctl(out.dev, IOC_GET_RATE, &out_rate) < 0 || !out_rate)
        out_rate = out.cur ? out.cur : 44100;
    out.step = (uint32_t)(((uint64_t)in_rate << 16) / out_rate);
    out.frac = 65536;
    out.on = 0;
    out.pl = out.pr = out.cl = out.cr = 0;
    if (!out.quiet)
        printf("audioctl: %s -> %u Hz s16le stereo%s\n", desc,
               (unsigned)out_rate, out_rate == in_rate ? "" : " (resampled)");
}

static int play_raw(int in, const fmt_t *f, uint64_t limit)
{
    static uint8_t ib[IN_CHUNK];
    uint32_t bps = (uint32_t)f->bits / 8;
    uint32_t fs = bps * (uint32_t)f->channels;
    uint64_t left = limit ? limit : UINT64_MAX;
    uint32_t have = 0;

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
            if (out_push(nl, nr) < 0)
                return -1;
        }
        uint32_t used = frames * fs;
        have -= used;
        memmove(ib, ib + used, have);
    }
    return out_flush();
}

static int play_mp3(int in)
{
    static mp3dec_t dec;
    static uint8_t buf[16384];
    static mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int have = 0, eof = 0, opened = 0;

    uint8_t id[10];
    if (read_full(in, id, 10) == 0) {
        if (!memcmp(id, "ID3", 3)) {
            uint64_t size = ((uint64_t)(id[6] & 0x7F) << 21) | ((uint64_t)(id[7] & 0x7F) << 14) |
                            ((uint64_t)(id[8] & 0x7F) << 7) | (uint64_t)(id[9] & 0x7F);
            if (skip_bytes(in, size) < 0)
                return 0;
        } else {
            memcpy(buf, id, 10);
            have = 10;
        }
    }
    mp3dec_init(&dec);
    for (;;) {
        if (!eof && have < 8192) {
            ssize_t r = in_read(in, buf + have, sizeof(buf) - (size_t)have);
            if (r <= 0)
                eof = 1;
            else
                have += (int)r;
        }
        if (have <= 0)
            break;
        mp3dec_frame_info_t info;
        int n = mp3dec_decode_frame(&dec, buf, have, pcm, &info);
        if (n > 0) {
            if (!opened) {
                char desc[48];
                snprintf(desc, sizeof(desc), "%d Hz %dch mp3", info.hz, info.channels);
                out_open((uint32_t)info.hz, desc);
                opened = 1;
            }
            for (int i = 0; i < n; i++) {
                int32_t l = pcm[i * info.channels];
                int32_t r = info.channels > 1 ? pcm[i * info.channels + 1] : l;
                if (out_push(l, r) < 0)
                    return -1;
            }
        }
        if (info.frame_bytes > 0) {
            have -= info.frame_bytes;
            memmove(buf, buf + info.frame_bytes, (size_t)have);
        } else if (eof) {
            break;
        } else if (have >= (int)sizeof(buf)) {
            have = 0;
        }
    }
    return out_flush();
}

static int flac_fd;
static int64_t flac_pos;

static size_t flac_read(void *ud, void *buf, size_t n)
{
    (void)ud;
    ssize_t r = in_read(flac_fd, buf, n);
    if (r <= 0)
        return 0;
    flac_pos += r;
    return (size_t)r;
}

static drflac_bool32 flac_seek(void *ud, int offset, drflac_seek_origin origin)
{
    (void)ud;
    int64_t target;
    if (origin == DRFLAC_SEEK_SET)
        target = offset;
    else if (origin == DRFLAC_SEEK_CUR)
        target = flac_pos + offset;
    else
        return DRFLAC_FALSE;
    if (target < flac_pos)
        return DRFLAC_FALSE;
    if (skip_bytes(flac_fd, (uint64_t)(target - flac_pos)) < 0)
        return DRFLAC_FALSE;
    flac_pos = target;
    return DRFLAC_TRUE;
}

static int play_flac(int in)
{
    static int16_t pcm[512 * 8];
    flac_fd = in;
    flac_pos = 0;
    drflac *fl = drflac_open(flac_read, flac_seek, NULL, NULL, NULL);
    if (!fl) {
        fputs("audioctl: cannot decode FLAC\n", stdout);
        return -1;
    }
    uint32_t ch = fl->channels;
    if (ch < 1 || ch > 8) {
        drflac_close(fl);
        fputs("audioctl: unsupported FLAC channel count\n", stdout);
        return -1;
    }
    char desc[48];
    snprintf(desc, sizeof(desc), "%u Hz %uch flac", (unsigned)fl->sampleRate, (unsigned)ch);
    out_open(fl->sampleRate, desc);
    int rc = 0;
    for (;;) {
        drflac_uint64 got = drflac_read_pcm_frames_s16(fl, 512, pcm);
        if (!got)
            break;
        for (drflac_uint64 i = 0; i < got; i++) {
            int32_t l = pcm[i * ch];
            int32_t r = ch > 1 ? pcm[i * ch + 1] : l;
            if (out_push(l, r) < 0) {
                rc = -1;
                break;
            }
        }
        if (rc < 0)
            break;
    }
    drflac_close(fl);
    return rc < 0 ? -1 : out_flush();
}

static void usage(void)
{
    fputs("Usage: audioctl [options] <file|->\n"
          "  -t TYPE   input type: raw wav mp3 flac (default: auto detect)\n"
          "  -r HZ     raw input sample rate\n"
          "  -c N      raw input channels\n"
          "  -b BITS   raw input bits (8, 16, 24, 32)\n"
          "  -f FMT    raw input format: s8 u8 s16le s16be u16le s24le s32le ...\n"
          "  -R HZ     force device rate\n"
          "  -n        keep device rate, always resample to it\n"
          "  -g PCT    software volume percent (0-400, default 100)\n"
          "  -d DEV    device (default /dev/dsp)\n"
          "  -m        manual: no format or filename detection\n"
          "  -i        show device rate and exit\n"
          "  -q        quiet\n"
          "Auto mode detects WAV, MP3 and FLAC, and reads raw hints from names like\n"
          "song_22050_mono_u8.raw. Raw defaults: 44100 Hz, 2 channels, s16le.\n",
          stdout);
}

int main(int argc, char *argv[])
{
    fmt_t f = {44100, 2, 16, 1, 0};
    fmt_t cli = f;
    int o_rate = 0, o_ch = 0, o_fmt = 0, o_bits = 0;
    int manual = 0, info = 0, forced = -1;
    const char *devpath = DEFAULT_DEV;
    const char *path = NULL;

    out.vol = 100;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) {
            path = a;
            continue;
        }
        char o = a[1];
        if (o == 'n') {
            out.keep_rate = 1;
        } else if (o == 'm') {
            manual = 1;
        } else if (o == 'i') {
            info = 1;
        } else if (o == 'q') {
            out.quiet = 1;
        } else if (o == 'h') {
            usage();
            return 0;
        } else if (strchr("trcbfRgd", o)) {
            const char *v = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (!v) {
                usage();
                return 1;
            }
            if (o == 't') {
                forced = parse_type(v);
                if (forced < 0) {
                    fputs("audioctl: unknown type\n", stdout);
                    return 1;
                }
            } else if (o == 'r') {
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
                out.dev_rate = (uint32_t)atoi(v);
            } else if (o == 'g') {
                out.vol = atoi(v);
            } else {
                devpath = v;
            }
        } else {
            usage();
            return 1;
        }
    }

    out.dev = open(devpath, O_WRONLY);
    if (out.dev < 0) {
        fputs("audioctl: cannot open device\n", stdout);
        return 1;
    }
    if (zen_ioctl(out.dev, IOC_GET_RATE, &out.cur) < 0)
        out.cur = 0;

    if (info) {
        printf("%s: rate %u Hz, format s16le stereo\n", devpath, (unsigned)out.cur);
        close(out.dev);
        return 0;
    }
    if (!path) {
        usage();
        close(out.dev);
        return 1;
    }

    int in = strcmp(path, "-") ? open(path, O_RDONLY) : 0;
    if (in < 0) {
        fputs("audioctl: cannot open input\n", stdout);
        close(out.dev);
        return 1;
    }
    if (out.vol < 0 || out.vol > 400)
        out.vol = 100;

    uint64_t limit = 0;
    int type = T_RAW;
    if (forced == T_WAV || (!manual && forced < 0)) {
        int t = sniff_type(in, &f, &limit);
        if (t < 0 || (forced == T_WAV && t != T_WAV)) {
            fputs("audioctl: unsupported or broken WAV\n", stdout);
            return 1;
        }
        type = t;
        if (type == T_RAW && in != 0)
            name_hints(path, &f);
    } else if (forced >= 0) {
        type = forced;
    }

    int rc = 0;
    if (type == T_MP3) {
        rc = play_mp3(in);
    } else if (type == T_FLAC) {
        rc = play_flac(in);
    } else {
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
        char desc[48];
        snprintf(desc, sizeof(desc), "%u Hz %uch %c%u%s", (unsigned)f.rate,
                 (unsigned)f.channels, f.is_signed ? 's' : 'u', (unsigned)f.bits,
                 f.bits > 8 ? (f.big_endian ? "be" : "le") : "");
        out_open(f.rate, desc);
        rc = play_raw(in, &f, limit);
    }
    if (rc < 0)
        fputs("audioctl: playback failed\n", stdout);
    if (in)
        close(in);
    close(out.dev);
    return rc < 0 ? 1 : 0;
}
