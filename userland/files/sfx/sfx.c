#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include "../../userlib.h"

#define IOC_GET_RATE 0x4102
#define MAX_VOICES 4
#define CHUNK 1024
#define MASTER_GAIN 0.35f

enum { V_SOFT = 1, V_MALLET };

typedef struct {
    int kind;
    float freq;
    float start;
    float dur;
    float amp;
} voice_t;

typedef struct {
    const char *name;
    voice_t voices[MAX_VOICES];
} sound_t;

static const sound_t sounds[] = {
    {"boot", {{V_SOFT, 196.00f, 0.000f, 1.600f, 0.30f},
        {V_SOFT, 293.66f, 0.080f, 1.520f, 0.22f},
        {V_SOFT, 392.00f, 0.160f, 1.440f, 0.20f},
        {V_MALLET, 587.33f, 0.320f, 1.200f, 0.14f}}},
    {"shutdown", {{V_SOFT, 392.00f, 0.000f, 0.700f, 0.24f},
        {V_SOFT, 293.66f, 0.180f, 0.800f, 0.24f},
        {V_SOFT, 196.00f, 0.360f, 1.100f, 0.28f}}},
    {"login", {{V_SOFT, 293.66f, 0.000f, 0.500f, 0.28f},
        {V_SOFT, 440.00f, 0.140f, 0.800f, 0.26f}}},
    {"logout", {{V_SOFT, 440.00f, 0.000f, 0.400f, 0.26f},
        {V_SOFT, 293.66f, 0.140f, 0.700f, 0.28f}}},
    {"lock", {{V_SOFT, 392.00f, 0.000f, 0.090f, 0.34f},
        {V_SOFT, 293.66f, 0.080f, 0.160f, 0.34f}}},
    {"unlock", {{V_SOFT, 293.66f, 0.000f, 0.090f, 0.34f},
        {V_SOFT, 392.00f, 0.080f, 0.160f, 0.34f}}},
    {"launch", {{V_MALLET, 587.33f, 0.000f, 0.120f, 0.30f}}},
    {"close", {{V_MALLET, 392.00f, 0.000f, 0.120f, 0.30f}}},
    {"notify", {{V_MALLET, 659.25f, 0.000f, 0.450f, 0.30f},
        {V_MALLET, 880.00f, 0.120f, 0.600f, 0.26f}}},
    {"message", {{V_MALLET, 783.99f, 0.000f, 0.180f, 0.30f},
        {V_MALLET, 783.99f, 0.130f, 0.400f, 0.24f}}},
    {"info", {{V_SOFT, 523.25f, 0.000f, 0.450f, 0.40f}}},
    {"question", {{V_SOFT, 440.00f, 0.000f, 0.180f, 0.36f},
        {V_SOFT, 587.33f, 0.150f, 0.380f, 0.34f}}},
    {"warning", {{V_SOFT, 349.23f, 0.000f, 0.220f, 0.42f},
        {V_SOFT, 349.23f, 0.240f, 0.380f, 0.40f}}},
    {"error", {{V_SOFT, 220.00f, 0.000f, 0.320f, 0.46f},
        {V_SOFT, 174.61f, 0.000f, 0.320f, 0.30f}}},
    {"crash", {{V_SOFT, 196.00f, 0.000f, 0.250f, 0.44f},
        {V_SOFT, 146.83f, 0.200f, 0.600f, 0.46f}}},
    {"complete", {{V_MALLET, 523.25f, 0.000f, 0.250f, 0.28f},
        {V_MALLET, 783.99f, 0.130f, 0.550f, 0.30f}}},
    {"connect", {{V_SOFT, 392.00f, 0.000f, 0.150f, 0.34f},
        {V_SOFT, 587.33f, 0.110f, 0.260f, 0.32f}}},
    {"disconnect", {{V_SOFT, 587.33f, 0.000f, 0.150f, 0.34f},
        {V_SOFT, 392.00f, 0.110f, 0.260f, 0.32f}}},
    {"battery", {{V_SOFT, 329.63f, 0.000f, 0.160f, 0.40f},
        {V_SOFT, 329.63f, 0.220f, 0.160f, 0.40f},
        {V_SOFT, 261.63f, 0.440f, 0.420f, 0.42f}}},
    {"trash", {{V_MALLET, 196.00f, 0.000f, 0.090f, 0.40f},
        {V_MALLET, 146.83f, 0.070f, 0.180f, 0.36f}}},
    {"screenshot", {{V_MALLET, 1046.50f, 0.000f, 0.050f, 0.30f},
        {V_MALLET, 783.99f, 0.060f, 0.090f, 0.26f}}},
    {"click", {{V_MALLET, 880.00f, 0.000f, 0.025f, 0.24f}}},
    {"volume", {{V_MALLET, 659.25f, 0.000f, 0.070f, 0.30f}}},
};

#define NSOUNDS (sizeof(sounds) / sizeof(sounds[0]))

static const voice_t *voices;
static float total;

static float fsin(float p)
{
    p -= (float)(int)p;
    if (p < 0.0f)
        p += 1.0f;
    float y = p < 0.5f ? 16.0f * p * (0.5f - p) : -16.0f * (p - 0.5f) * (1.0f - p);
    float a = y < 0.0f ? -y : y;
    return 0.775f * y + 0.225f * y * a;
}

static float voice_sample(const voice_t *v, float t)
{
    if (t < 0.0f || t >= v->dur)
        return 0.0f;
    float attack = v->kind == V_SOFT ? 0.018f : 0.004f;
    if (attack > v->dur * 0.25f)
        attack = v->dur * 0.25f;
    float k = 1.0f - t / v->dur;
    float env = k * k * k;
    if (t < attack)
        env *= t / attack;
    float ph = v->freq * t;
    float s = fsin(ph);
    if (v->kind == V_SOFT)
        s += 0.18f * fsin(2.0f * ph) + 0.05f * fsin(3.0f * ph);
    else
        s += 0.12f * k * k * fsin(4.0f * ph);
    return s * env * v->amp;
}

static int build(const char *name)
{
    for (size_t i = 0; i < NSOUNDS; i++) {
        if (strcmp(sounds[i].name, name))
            continue;
        voices = sounds[i].voices;
        for (int k = 0; k < MAX_VOICES && voices[k].kind; k++)
            if (voices[k].start + voices[k].dur > total)
                total = voices[k].start + voices[k].dur;
        return 0;
    }
    return -1;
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
        fputs("Usage: sfx <name> [device]\n", stdout);
        for (size_t i = 0; i < NSOUNDS; i++)
            printf("  %s\n", sounds[i].name);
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
            for (int k = 0; k < MAX_VOICES && voices[k].kind; k++)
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
