/**
 * 
 * @file : /src/drv/audio/audio.c
 * @brief : Initialize, register and handle audio drivers and events.
 * 
 * This file is a part of the Zen (ZenOS)
 * Operating System, and is released under
 * the terms of the MIT Licensing : Read
 * LICENSE at the root of the repository.
 * 
 * @copyright (c) 2026
 * @author : Rishies2010
 * 
 */

#include "audio.h"
#include "../disk/devfs.h"
#include "../hpet.h"
#include "../../libk/debug/log.h"
#include "../../libk/spinlock.h"
#include "../../libk/string.h"
#include "../../libk/core/mem.h"
#include "../../kernel/sched.h"

#define AUDIO_MAX 2
#define MIX_STREAMS 6
#define MIX_RING 32768u
#define MIX_CHUNK 4096u
#define MIX_IDLE_NS 1500000000ULL

typedef struct {
    int used;
    uint64_t key;
    uint64_t last;
    uint32_t r;
    uint32_t w;
    uint8_t *ring;
} mix_stream_t;

typedef struct {
    int ok;
    spinlock_t lock;
    mix_stream_t st[MIX_STREAMS];
    int32_t acc[MIX_CHUNK / 2];
    int16_t out[MIX_CHUNK / 2];
} mixer_t;

static const audio_ops_t *cards[AUDIO_MAX];
static mixer_t mix[AUDIO_MAX];
static int card_count;

static int card_ioctl(int i, unsigned long req, void *argp)
{
    if (!argp)
        return -1;
    if (req == AUDIO_IOC_SET_RATE)
        return cards[i]->set_rate(*(uint32_t *)argp);
    if (req == AUDIO_IOC_GET_RATE) {
        *(uint32_t *)argp = cards[i]->get_rate();
        return 0;
    }
    if (req == AUDIO_IOC_SET_VOLUME) {
        if (!cards[i]->set_volume)
            return -1;
        return cards[i]->set_volume(*(uint32_t *)argp);
    }
    if (req == AUDIO_IOC_GET_VOLUME) {
        if (!cards[i]->get_volume)
            return -1;
        *(uint32_t *)argp = cards[i]->get_volume();
        return 0;
    }
    return -1;
}

static mix_stream_t *stream_get(mixer_t *m, uint64_t key, uint64_t now)
{
    mix_stream_t *free_s = 0;
    for (int i = 0; i < MIX_STREAMS; i++) {
        mix_stream_t *s = &m->st[i];
        if (s->used && s->key == key)
            return s;
        if (!s->used && !free_s)
            free_s = s;
    }
    if (!free_s)
        return 0;
    free_s->used = 1;
    free_s->key = key;
    free_s->r = 0;
    free_s->w = 0;
    free_s->last = now;
    return free_s;
}

static int mix_write(int c, const void *buf, uint32_t size)
{
    mixer_t *m = &mix[c];
    if (!buf && size)
        return -1;
    if (!m->ok)
        return cards[c]->write(buf, size);
    task_t *cur = sched_current_task();
    uint64_t key = cur ? task_tgid(cur) : 0;
    const uint8_t *p = buf;
    size &= ~3u;
    while (size) {
        uint32_t seq = sched_io_seq();
        uint64_t now = hpet_monotonic_ns();
        uint32_t n = 0;
        uint64_t fl = spinlock_acquire_irqsave(&m->lock);
        mix_stream_t *s = stream_get(m, key, now);
        if (s) {
            uint32_t room = MIX_RING - (s->w - s->r);
            n = room < size ? room : size;
            if (n > 8192u)
                n = 8192u;
            n &= ~3u;
            for (uint32_t i = 0; i < n; i++)
                s->ring[(s->w + i) & (MIX_RING - 1)] = p[i];
            s->w += n;
            s->last = now;
        }
        spinlock_release_irqrestore(&m->lock, fl);
        if (n) {
            p += n;
            size -= n;
            sched_wake_io();
        } else {
            sched_wait_io(seq, 10);
        }
    }
    return 0;
}

static void mixer_loop(int c)
{
    mixer_t *m = &mix[c];
    for (;;) {
        uint32_t seq = sched_io_seq();
        uint64_t now = hpet_monotonic_ns();
        uint32_t maxn = 0;
        uint64_t fl = spinlock_acquire_irqsave(&m->lock);
        memset(m->acc, 0, sizeof(m->acc));
        for (int i = 0; i < MIX_STREAMS; i++) {
            mix_stream_t *s = &m->st[i];
            if (!s->used)
                continue;
            uint32_t avail = s->w - s->r;
            if (!avail) {
                if (now - s->last > MIX_IDLE_NS)
                    s->used = 0;
                continue;
            }
            uint32_t n = avail < MIX_CHUNK ? avail : MIX_CHUNK;
            n &= ~3u;
            for (uint32_t j = 0; j < n; j += 2) {
                uint32_t idx = s->r + j;
                int16_t v = (int16_t)((uint16_t)s->ring[idx & (MIX_RING - 1)] | ((uint16_t)s->ring[(idx + 1) & (MIX_RING - 1)] << 8));
                m->acc[j >> 1] += v;
            }
            s->r += n;
            if (n > maxn)
                maxn = n;
        }
        for (uint32_t j = 0; j < maxn / 2; j++) {
            int32_t v = m->acc[j];
            m->out[j] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
        }
        spinlock_release_irqrestore(&m->lock, fl);
        if (!maxn) {
            sched_wait_io(seq, 10);
            continue;
        }
        sched_wake_io();
        cards[c]->write(m->out, maxn);
    }
}

void audio_mixd0(void)
{
    while (!card_count)
        sched_wait_io(sched_io_seq(), 100);
    mixer_loop(0);
}

void audio_mixd1(void)
{
    while (card_count < 2)
        sched_wait_io(sched_io_seq(), 250);
    mixer_loop(1);
}

static int dsp0_write(const void *buf, uint32_t size)
{
    return mix_write(0, buf, size);
}

static int dsp0_ioctl(unsigned long req, void *argp)
{
    return card_ioctl(0, req, argp);
}

static int dsp1_write(const void *buf, uint32_t size)
{
    return mix_write(1, buf, size);
}

static int dsp1_ioctl(unsigned long req, void *argp)
{
    return card_ioctl(1, req, argp);
}

int audio_register(const audio_ops_t *ops)
{
    if (!ops || card_count >= AUDIO_MAX)
        return -1;
    int i = card_count;
    mixer_t *m = &mix[i];
    spinlock_init(&m->lock);
    int ok = 1;
    for (int k = 0; k < MIX_STREAMS; k++) {
        m->st[k].ring = (uint8_t *)kmalloc(MIX_RING);
        if (!m->st[k].ring)
            ok = 0;
    }
    m->ok = ok;
    cards[i] = ops;
    card_count++;
    if (i == 0)
        return devfs_register("dsp", 0, dsp0_write, dsp0_ioctl);
    return devfs_register("dsp1", 0, dsp1_write, dsp1_ioctl);
}

void audio_init(void)
{
    ac97_init();
    sb16_init();
}
