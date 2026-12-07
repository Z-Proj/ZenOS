#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include "../../userlib.h"

#define IOC_GET_RATE 0x4102
#define MAX_VOICES 16
#define CHUNK 1024
#define MASTER_GAIN 0.2f

enum { V_TONE, V_BELL, V_SAW, V_NOISE };

typedef struct {
    int kind;
    float freq;
    float slide;
    float start;
    float dur;
    float amp;
} voice_t;

static voice_t voices[MAX_VOICES];
static int nvoices;
static float total;
static uint32_t rng = 0x1234ABCDu;

static void add(int kind, float freq, float slide, float start, float dur, float amp)
{
    if (nvoices >= MAX_VOICES)
        return;
    voice_t *v = &voices[nvoices++];
    v->kind = kind;
    v->freq = freq;
    v->slide = slide;
    v->start = start;
    v->dur = dur;
    v->amp = amp;
    if (start + dur > total)
        total = start + dur;
}

static float fsin(float p)
{
    p -= (float)(int)p;
    if (p < 0.0f)
        p += 1.0f;
    float y = p < 0.5f ? 16.0f * p * (0.5f - p) : -16.0f * (p - 0.5f) * (1.0f - p);
    float a = y < 0.0f ? -y : y;
    return 0.775f * y + 0.225f * y * a;
}

static float noise(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)(int32_t)rng / 2147483648.0f;
}

static float voice_sample(const voice_t *v, float t)
{
    if (t < 0.0f || t >= v->dur)
        return 0.0f;
    float env = t < 0.006f ? t / 0.006f : 1.0f;
    float k = 1.0f - t / v->dur;
    env *= k * k;
    float ph = v->freq * t + 0.5f * v->slide * t * t;
    float s;
    switch (v->kind) {
    case V_BELL:
        s = fsin(ph) + 0.5f * fsin(2.76f * ph) + 0.3f * fsin(5.4f * ph);
        break;
    case V_SAW:
        s = 0.6f * (2.0f * (ph - (float)(int)ph) - 1.0f);
        break;
    case V_NOISE:
        s = noise();
        break;
    default:
        s = (fsin(ph) + 0.3f * fsin(2.0f * ph) + 0.12f * fsin(3.0f * ph)) * 0.7f;
        break;
    }
    return s * env * v->amp;
}

static int build(const char *name)
{
    if (!strcmp(name, "boot")) {
        add(V_TONE, 174.61f, 0.0f, 0.00f, 1.85f, 0.22f);
        add(V_TONE, 261.63f, 0.0f, 0.04f, 1.75f, 0.18f);
        add(V_BELL, 349.23f, 0.0f, 0.02f, 1.15f, 0.32f);
        add(V_BELL, 440.00f, 0.0f, 0.17f, 1.15f, 0.34f);
        add(V_BELL, 523.25f, 0.0f, 0.32f, 1.25f, 0.36f);
        add(V_BELL, 698.46f, 0.0f, 0.48f, 1.45f, 0.38f);
        add(V_BELL, 783.99f, 0.0f, 0.64f, 1.55f, 0.30f);
    } else if (!strcmp(name, "launch")) {
        add(V_TONE, 659.25f, 0, 0.00f, 0.14f, 0.5f);
        add(V_TONE, 987.77f, 0, 0.07f, 0.20f, 0.5f);
    } else if (!strcmp(name, "close")) {
        add(V_TONE, 987.77f, 0, 0.00f, 0.12f, 0.5f);
        add(V_TONE, 659.25f, 0, 0.07f, 0.20f, 0.5f);
    } else if (!strcmp(name, "crash")) {
        add(V_SAW, 220.0f, -120.0f, 0.0f, 0.6f, 0.5f);
        add(V_SAW, 233.0f, -125.0f, 0.0f, 0.6f, 0.5f);
        add(V_TONE, 110.0f, -50.0f, 0.0f, 0.7f, 0.5f);
        add(V_NOISE, 0.0f, 0.0f, 0.0f, 0.12f, 0.6f);
    } else if (!strcmp(name, "notify")) {
        add(V_BELL, 880.0f, 0, 0.00f, 0.6f, 0.6f);
        add(V_BELL, 1320.0f, 0, 0.10f, 0.5f, 0.4f);
    } else if (!strcmp(name, "error")) {
        add(V_TONE, 330.0f, 0, 0.00f, 0.12f, 0.6f);
        add(V_TONE, 262.0f, 0, 0.14f, 0.20f, 0.6f);
    } else {
        return -1;
    }
    return 0;
}

static int write_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w <= 0)
            return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc < 2 || build(argv[1]) < 0) {
        fputs("Usage: sfx <boot|launch|close|crash|notify|error> [device]\n", stdout);
        return 1;
    }
    int dev = open(argc > 2 ? argv[2] : "/dev/dsp", O_WRONLY);
    if (dev < 0)
        return 1;
    uint32_t rate = 0;
    if (zen_ioctl(dev, IOC_GET_RATE, &rate) < 0 || rate < 4000)
        rate = 44100;

    static int16_t buf[CHUNK * 2];
    uint32_t frames = (uint32_t)(total * (float)rate) + rate / 20;
    for (uint32_t base = 0; base < frames; base += CHUNK) {
        uint32_t n = frames - base < CHUNK ? frames - base : CHUNK;
        for (uint32_t i = 0; i < n; i++) {
            float t = (float)(base + i) / (float)rate;
            float s = 0.0f;
            for (int k = 0; k < nvoices; k++)
                s += voice_sample(&voices[k], t - voices[k].start);
            s *= MASTER_GAIN * 32767.0f;
            if (s > 32767.0f)
                s = 32767.0f;
            if (s < -32768.0f)
                s = -32768.0f;
            buf[i * 2] = buf[i * 2 + 1] = (int16_t)s;
        }
        if (write_all(dev, buf, (size_t)n * 4) < 0)
            break;
    }
    close(dev);
    return 0;
}
