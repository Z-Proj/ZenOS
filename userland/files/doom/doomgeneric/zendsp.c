#include <stdint.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <string.h>
#include "../../../userlib.h"
#include "zendsp.h"

#ifndef ZDSP_PATH
#define ZDSP_PATH "/dev/dsp"
#endif

#define ZDSP_IOC_SET_RATE 0x4101
#define ZDSP_IOC_GET_RATE 0x4102
#define NVOICES 32
#define CHUNK 1024

typedef struct {
    const uint8_t *s;
    uint32_t len;
    uint64_t pos;
    uint64_t step;
    int lv, rv;
    int active;
} voice_t;

static voice_t voices[NVOICES];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t thr;
static volatile int quit;
static int running;
static int dev = -1;
static uint32_t dev_rate = 44100;

static int any_active(void)
{
    for (int i = 0; i < NVOICES; i++)
        if (voices[i].active)
            return 1;
    return 0;
}

static void mix(int16_t *out, int frames)
{
    for (int i = 0; i < frames; i++) {
        int32_t l = 0, r = 0;
        for (int v = 0; v < NVOICES; v++) {
            voice_t *p = &voices[v];
            if (!p->active)
                continue;
            uint32_t idx = (uint32_t)(p->pos >> 16);
            if (idx >= p->len) {
                p->active = 0;
                continue;
            }
            int s0 = (int)p->s[idx] - 128;
            int s1 = idx + 1 < p->len ? (int)p->s[idx + 1] - 128 : s0;
            int s = s0 + (((s1 - s0) * (int)(p->pos & 0xFFFF)) >> 16);
            l += s * p->lv * 2;
            r += s * p->rv * 2;
            p->pos += p->step;
        }
        if (l > 32767) l = 32767;
        if (l < -32768) l = -32768;
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        out[i * 2] = (int16_t)l;
        out[i * 2 + 1] = (int16_t)r;
    }
}

static void *mixer(void *arg)
{
    static int16_t buf[CHUNK * 2];
    (void)arg;
    while (!quit) {
        pthread_mutex_lock(&lock);
        int act = any_active();
        if (act)
            mix(buf, CHUNK);
        pthread_mutex_unlock(&lock);
        if (!act) {
            struct timespec ts = {0, 4000000};
            nanosleep(&ts, NULL);
            continue;
        }
        const uint8_t *p = (const uint8_t *)buf;
        size_t left = sizeof(buf);
        while (left && !quit) {
            ssize_t w = write(dev, p, left);
            if (w <= 0) {
                struct timespec ts = {0, 2000000};
                nanosleep(&ts, NULL);
                continue;
            }
            p += w;
            left -= (size_t)w;
        }
    }
    return NULL;
}

int zdsp_init(void)
{
    if (running)
        return 1;
    dev = open(ZDSP_PATH, O_WRONLY);
    if (dev < 0)
        return 0;
    uint32_t want = 44100;
    zen_ioctl(dev, ZDSP_IOC_SET_RATE, &want);
    uint32_t got = 0;
    if (zen_ioctl(dev, ZDSP_IOC_GET_RATE, &got) == 0 && got >= 4000)
        dev_rate = got;
    memset(voices, 0, sizeof(voices));
    quit = 0;
    if (pthread_create(&thr, NULL, mixer, NULL) != 0) {
        close(dev);
        dev = -1;
        return 0;
    }
    running = 1;
    return 1;
}

void zdsp_shutdown(void)
{
    if (!running)
        return;
    quit = 1;
    pthread_join(thr, NULL);
    close(dev);
    dev = -1;
    running = 0;
}

int zdsp_start(int ch, const uint8_t *s, uint32_t len, uint32_t rate, int lv, int rv)
{
    if (!running || ch < 0 || !s || !len || !rate)
        return -1;
    voice_t *p = &voices[ch % NVOICES];
    pthread_mutex_lock(&lock);
    p->active = 0;
    p->s = s;
    p->len = len;
    p->pos = 0;
    p->step = ((uint64_t)rate << 16) / dev_rate;
    p->lv = lv;
    p->rv = rv;
    p->active = 1;
    pthread_mutex_unlock(&lock);
    return ch;
}

void zdsp_pan(int ch, int lv, int rv)
{
    if (!running || ch < 0)
        return;
    pthread_mutex_lock(&lock);
    voices[ch % NVOICES].lv = lv;
    voices[ch % NVOICES].rv = rv;
    pthread_mutex_unlock(&lock);
}

void zdsp_stop(int ch)
{
    if (!running || ch < 0)
        return;
    pthread_mutex_lock(&lock);
    voices[ch % NVOICES].active = 0;
    pthread_mutex_unlock(&lock);
}

int zdsp_playing(int ch)
{
    if (!running || ch < 0)
        return 0;
    pthread_mutex_lock(&lock);
    int a = voices[ch % NVOICES].active;
    pthread_mutex_unlock(&lock);
    return a;
}
