/**
 * 
 * @file : /src/drv/audio/sb16.c
 * @brief : Driver for the SoundBlaster 16 sound card.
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
#include "../ioapic.h"
#include "../../cpu/isr.h"
#include "../../libk/ports.h"
#include "../../libk/spinlock.h"
#include "../../libk/string.h"
#include "../../libk/core/mem.h"
#include "../../libk/debug/log.h"
#include "../../kernel/sched.h"

#define SB_SIZE         0x8000
#define SB_BLOCK        4096
#define SB_LEAD         4096
#define SB_MARGIN       2048
#define SB_IDLE_IRQS    24
#define SB_PAGES        (SB_SIZE / PAGE_SIZE)
#define SB_ALLOC_TRIES  4096
#define ISA_LIMIT       0x1000000ULL
#define DMA16_MASK      0xD4
#define DMA16_MODE      0xD6
#define DMA16_CLEAR     0xD8

static const uint16_t bases[] = {0x220, 0x240, 0x260, 0x280};
static const uint8_t dma_page_port[3] = {0x8B, 0x89, 0x8A};
static const uint8_t dma_addr_port[3] = {0xC4, 0xC8, 0xCC};
static const uint8_t dma_count_port[3] = {0xC6, 0xCA, 0xCE};

static uint16_t base;
static int irq;
static int dma16;
static uint64_t dma_phys;
static uint8_t *dma_buf;
static uint64_t wpos;
static uint64_t ppos;
static uint32_t last_off;
static int idle;
static int running;
static int ready;
static uint32_t rate = 44100;
static spinlock_t lock;

static void io_delay(void)
{
    for (int i = 0; i < 16; i++)
        inportb(0x80);
}

static int dsp_write(uint8_t v)
{
    for (int i = 0; i < 100000; i++) {
        if (!(inportb(base + 0xC) & 0x80)) {
            outportb(base + 0xC, v);
            return 0;
        }
    }
    return -1;
}

static int dsp_read(void)
{
    for (int i = 0; i < 100000; i++)
        if (inportb(base + 0xE) & 0x80)
            return inportb(base + 0xA);
    return -1;
}

static int dsp_reset(uint16_t port)
{
    base = port;
    outportb(base + 6, 1);
    io_delay();
    outportb(base + 6, 0);
    return dsp_read() == 0xAA ? 0 : -1;
}

static uint8_t mixer_read(uint8_t reg)
{
    outportb(base + 4, reg);
    return inportb(base + 5);
}

static void mixer_write(uint8_t reg, uint8_t v)
{
    outportb(base + 4, reg);
    outportb(base + 5, v);
}

static uint32_t dma_offset(void)
{
    int c = dma16 - 5;
    uint32_t start = (uint32_t)(dma_phys >> 1) & 0xFFFF;
    uint32_t prev = 0xFFFFFFFFu;
    uint32_t cur = 0;
    for (int i = 0; i < 8; i++) {
        outportb(DMA16_CLEAR, 0);
        uint32_t lo = inportb(dma_addr_port[c]);
        uint32_t hi = inportb(dma_addr_port[c]);
        cur = (hi << 8) | lo;
        if (cur == prev)
            break;
        prev = cur;
    }
    return (((cur - start) & 0xFFFF) * 2) & (SB_SIZE - 1);
}

static void poll_locked(void)
{
    if (!running)
        return;
    uint32_t off = dma_offset();
    uint32_t d = (off - last_off) & (SB_SIZE - 1);
    if (!d)
        return;
    uint32_t z = (uint32_t)(ppos & (SB_SIZE - 1));
    uint32_t first = SB_SIZE - z;
    if (first > d)
        first = d;
    memset(dma_buf + z, 0, first);
    if (d > first)
        memset(dma_buf, 0, d - first);
    ppos += d;
    last_off = off;
}

static void stop_locked(void)
{
    dsp_write(0xD9);
    dsp_write(0xD5);
    outportb(DMA16_MASK, (uint8_t)(4 | (dma16 & 3)));
    running = 0;
}

static void start_locked(void)
{
    int c = dma16 - 5;
    memset(dma_buf, 0, SB_SIZE);
    outportb(DMA16_MASK, (uint8_t)(4 | (dma16 & 3)));
    outportb(DMA16_CLEAR, 0);
    outportb(DMA16_MODE, (uint8_t)(0x58 | (dma16 & 3)));
    outportb(dma_page_port[c], (uint8_t)((dma_phys >> 16) & 0xFF));
    uint16_t a = (uint16_t)((dma_phys >> 1) & 0xFFFF);
    outportb(dma_addr_port[c], (uint8_t)(a & 0xFF));
    outportb(dma_addr_port[c], (uint8_t)(a >> 8));
    uint16_t total = (uint16_t)(SB_SIZE / 2 - 1);
    outportb(dma_count_port[c], (uint8_t)(total & 0xFF));
    outportb(dma_count_port[c], (uint8_t)(total >> 8));
    outportb(DMA16_MASK, (uint8_t)(dma16 & 3));

    ppos = 0;
    wpos = SB_LEAD;
    last_off = 0;
    idle = 0;
    dsp_write(0x41);
    dsp_write((uint8_t)(rate >> 8));
    dsp_write((uint8_t)(rate & 0xFF));
    dsp_write(0xB6);
    dsp_write(0x30);
    uint16_t len = (uint16_t)(SB_BLOCK / 2 - 1);
    dsp_write((uint8_t)(len & 0xFF));
    dsp_write((uint8_t)(len >> 8));
    running = 1;
}

static int sb16_write(const void *buf, uint32_t size)
{
    const uint8_t *p = buf;
    if (!ready || (!buf && size))
        return -1;
    size &= ~3u;
    while (size) {
        uint32_t seq = sched_io_seq();
        uint64_t flags = spinlock_acquire_irqsave(&lock);
        if (!running)
            start_locked();
        poll_locked();
        if (wpos < ppos)
            wpos = ppos + SB_LEAD;
        int64_t room = (int64_t)SB_SIZE - SB_MARGIN - (int64_t)(wpos - ppos);
        uint32_t n = 0;
        if (room > 0) {
            n = (uint32_t)room & ~3u;
            if (n > size)
                n = size;
            uint32_t w = (uint32_t)(wpos & (SB_SIZE - 1));
            uint32_t first = SB_SIZE - w;
            if (first > n)
                first = n;
            memcpy(dma_buf + w, p, first);
            if (n > first)
                memcpy(dma_buf, p + first, n - first);
            wpos += n;
            p += n;
            size -= n;
            idle = 0;
        }
        spinlock_release_irqrestore(&lock, flags);
        if (!n)
            sched_wait_io(seq, 10);
    }
    return 0;
}

static int sb16_set_rate(uint32_t hz)
{
    if (hz < 5000 || hz > 44100)
        return -1;
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    int busy = running;
    spinlock_release_irqrestore(&lock, flags);
    if (busy)
        return -1;
    rate = hz;
    return 0;
}

static uint32_t sb16_get_rate(void)
{
    return rate;
}

static uint32_t volume = 100;

static int sb16_set_volume(uint32_t pct)
{
    if (!ready || pct > 100)
        return -1;
    uint32_t lvl = pct ? 31 - (100 - pct) * 16 / 100 : 0;
    uint8_t v5 = (uint8_t)(lvl << 3);
    uint8_t v4 = (uint8_t)(lvl >> 1);
    uint8_t leg = (uint8_t)((v4 << 4) | v4);
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    mixer_write(0x22, leg);
    mixer_write(0x04, leg);
    mixer_write(0x30, v5);
    mixer_write(0x31, v5);
    mixer_write(0x32, v5);
    mixer_write(0x33, v5);
    volume = pct;
    spinlock_release_irqrestore(&lock, flags);
    return 0;
}

static uint32_t sb16_get_volume(void)
{
    return volume;
}

static const audio_ops_t sb16_ops = {
    .name = "SB16",
    .write = sb16_write,
    .set_rate = sb16_set_rate,
    .get_rate = sb16_get_rate,
    .set_volume = sb16_set_volume,
    .get_volume = sb16_get_volume,
};

static void sb16_irq(registers_t *regs)
{
    (void)regs;
    inportb(base + 0xF);
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    poll_locked();
    if (running) {
        if (ppos >= wpos) {
            if (++idle >= SB_IDLE_IRQS)
                stop_locked();
        } else {
            idle = 0;
        }
    }
    spinlock_release_irqrestore(&lock, flags);
    sched_wake_io();
}

static uint64_t alloc_isa_dma(void)
{
    uint64_t *rejected = kmalloc(SB_ALLOC_TRIES * sizeof(uint64_t));
    if (!rejected)
        return 0;
    int count = 0;
    uint64_t found = 0;
    for (int i = 0; i < SB_ALLOC_TRIES; i++) {
        uint64_t p = alloc_pages(SB_PAGES);
        if (!p)
            break;
        if (p + SB_SIZE <= ISA_LIMIT && (p & 0x1FFFF) + SB_SIZE <= 0x20000) {
            found = p;
            break;
        }
        rejected[count++] = p;
    }
    for (int i = 0; i < count; i++)
        free_pages(rejected[i], SB_PAGES);
    kfree(rejected);
    return found;
}

void sb16_init(void)
{
    int found = 0;
    for (size_t i = 0; i < sizeof(bases) / sizeof(bases[0]); i++) {
        if (dsp_reset(bases[i]))
            continue;
        if (dsp_write(0xE1))
            continue;
        int major = dsp_read();
        int minor = dsp_read();
        if (major >= 4) {
            log("SB16: DSP %d.%d @ %x", 1, 0, major, minor, base);
            found = 1;
            break;
        }
    }
    if (!found)
        return;

    uint8_t irq_mask = mixer_read(0x80);
    uint8_t dma_mask = mixer_read(0x81);
    irq = irq_mask & 1 ? 2 : irq_mask & 2 ? 5 : irq_mask & 4 ? 7 : irq_mask & 8 ? 10 : 5;
    dma16 = dma_mask & 0x20 ? 5 : dma_mask & 0x40 ? 6 : dma_mask & 0x80 ? 7 : 0;
    if (!dma16) {
        log("SB16: no 16-bit DMA channel", 2, 0);
        return;
    }

    dma_phys = alloc_isa_dma();
    if (!dma_phys) {
        log("SB16: no ISA DMA memory", 2, 0);
        return;
    }
    dma_buf = (uint8_t *)(dma_phys + KERNEL_VIRT_OFFSET);
    memset(dma_buf, 0, SB_SIZE);
    spinlock_init(&lock);

    mixer_write(0x22, 0xFF);
    mixer_write(0x04, 0xFF);
    mixer_write(0x30, 0xF8);
    mixer_write(0x31, 0xF8);
    mixer_write(0x32, 0xF8);
    mixer_write(0x33, 0xF8);
    dsp_write(0xD1);

    IoApicSetIrqMapped(irq, 32 + irq);
    register_interrupt_handler(32 + irq, sb16_irq, "SB16");

    ready = 1;
    audio_register(&sb16_ops);
    log("SB16: IRQ %d DMA16 %d buf %x", 1, 0, irq, dma16, (uint32_t)dma_phys);
}
