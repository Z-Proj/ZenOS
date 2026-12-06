#include "audio.h"
#include "../net/pci.h"
#include "../hpet.h"
#include "../../cpu/isr.h"
#include "../../libk/ports.h"
#include "../../libk/spinlock.h"
#include "../../libk/string.h"
#include "../../libk/core/mem.h"
#include "../../libk/debug/log.h"
#include "../../kernel/sched.h"

#define NAM_RESET       0x00
#define NAM_MASTER      0x02
#define NAM_PCM         0x18
#define NAM_POWER       0x26
#define NAM_EXT_ID      0x28
#define NAM_EXT_CTRL    0x2A
#define NAM_RATE_FRONT  0x2C

#define PO_BASE         0x10
#define PO_BDBAR        0x00
#define PO_CIV          0x04
#define PO_LVI          0x05
#define PO_SR           0x06
#define PO_CR           0x0B
#define GLOB_CNT        0x2C
#define GLOB_STA        0x30

#define CR_RPBM         0x01
#define CR_RR           0x02
#define CR_LVBIE        0x04
#define CR_IOCE         0x10
#define SR_DCH          0x01
#define SR_CLEAR        0x1C

#define BDL_ENTRIES     32
#define BUF_SIZE        4096
#define BDL_IOC         0x8000
#define START_GUARD_NS  20000000ULL
#define LIMIT_4G        0x100000000ULL

typedef struct {
    uint32_t addr;
    uint16_t samples;
    uint16_t flags;
} __attribute__((packed)) bdl_entry_t;

static uint16_t nam;
static uint16_t nabm;
static bdl_entry_t *bdl;
static uint64_t bdl_phys;
static uint8_t *buffers;
static uint64_t buffers_phys;
static int fill;
static int running;
static int vra;
static int ready;
static uint32_t rate = 48000;
static uint64_t start_ns;
static spinlock_t lock;

static inline uint16_t po_reg(uint16_t reg)
{
    return (uint16_t)(nabm + PO_BASE + reg);
}

static int halted_locked(void)
{
    if (!running)
        return 1;
    if (hpet_monotonic_ns() - start_ns < START_GUARD_NS)
        return 0;
    if (inportw(po_reg(PO_SR)) & SR_DCH) {
        running = 0;
        return 1;
    }
    return 0;
}

static int queued_locked(void)
{
    if (!running)
        return 0;
    int civ = inportb(po_reg(PO_CIV)) & (BDL_ENTRIES - 1);
    return (fill - civ + BDL_ENTRIES) % BDL_ENTRIES;
}

static void start_locked(void)
{
    outportb(po_reg(PO_CR), 0);
    outportb(po_reg(PO_CR), CR_RR);
    for (int i = 0; i < 100000 && (inportb(po_reg(PO_CR)) & CR_RR); i++)
        __asm__ volatile("pause" ::: "memory");
    outportl(po_reg(PO_BDBAR), (uint32_t)bdl_phys);
    outportw(po_reg(PO_SR), SR_CLEAR);
    outportb(po_reg(PO_LVI), (uint8_t)((fill - 1 + BDL_ENTRIES) % BDL_ENTRIES));
    outportb(po_reg(PO_CR), CR_RPBM | CR_IOCE | CR_LVBIE);
    start_ns = hpet_monotonic_ns();
    running = 1;
}

static int ac97_write(const void *buf, uint32_t size)
{
    const uint8_t *p = buf;
    if (!ready || (!buf && size))
        return -1;
    size &= ~3u;
    while (size) {
        uint32_t n = size > BUF_SIZE ? BUF_SIZE : size;
        uint32_t seq = sched_io_seq();
        uint64_t flags = spinlock_acquire_irqsave(&lock);
        halted_locked();
        int ok = queued_locked() < BDL_ENTRIES - 1;
        if (ok) {
            if (!running)
                fill = 0;
            int slot = fill;
            memcpy(buffers + (uint64_t)slot * BUF_SIZE, p, n);
            bdl[slot].samples = (uint16_t)(n / 2);
            bdl[slot].flags = BDL_IOC;
            fill = (fill + 1) % BDL_ENTRIES;
            if (running)
                outportb(po_reg(PO_LVI), (uint8_t)slot);
            else
                start_locked();
        }
        spinlock_release_irqrestore(&lock, flags);
        if (!ok) {
            sched_wait_io(seq, 10);
            continue;
        }
        p += n;
        size -= n;
    }
    return 0;
}

static int ac97_set_rate(uint32_t hz)
{
    if (hz < 8000 || hz > 48000)
        return -1;
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    halted_locked();
    int busy = running;
    spinlock_release_irqrestore(&lock, flags);
    if (busy)
        return -1;
    if (!vra)
        return hz == 48000 ? 0 : -1;
    outportw((uint16_t)(nam + NAM_RATE_FRONT), (uint16_t)hz);
    rate = inportw((uint16_t)(nam + NAM_RATE_FRONT));
    return rate == hz ? 0 : -1;
}

static uint32_t ac97_get_rate(void)
{
    return rate;
}

static const audio_ops_t ac97_ops = {
    .name = "AC97",
    .write = ac97_write,
    .set_rate = ac97_set_rate,
    .get_rate = ac97_get_rate,
};

static void ac97_irq(registers_t *regs)
{
    (void)regs;
    uint16_t sr = inportw(po_reg(PO_SR));
    if (!(sr & SR_CLEAR))
        return;
    outportw(po_reg(PO_SR), (uint16_t)(sr & SR_CLEAR));
    sched_wake_io();
}

void ac97_init(void)
{
    pci_device_t *d = pci_find_device_by_class(PCI_CLASS_MULTIMEDIA, 0x01);
    if (!d || !(d->bars[0] & 1) || !(d->bars[1] & 1))
        return;

    nam = (uint16_t)(d->bars[0] & 0xFFFC);
    nabm = (uint16_t)(d->bars[1] & 0xFFFC);
    pci_enable_io_space(d);
    pci_enable_bus_mastering(d);
    spinlock_init(&lock);

    outportl((uint16_t)(nabm + GLOB_CNT), 0x2);
    int codec = 0;
    for (int i = 0; i < 2000000; i++) {
        if (inportl((uint16_t)(nabm + GLOB_STA)) & 0x100) {
            codec = 1;
            break;
        }
        __asm__ volatile("pause" ::: "memory");
    }
    if (!codec) {
        log("AC97: codec not ready", 2, 0);
        return;
    }

    outportw((uint16_t)(nam + NAM_RESET), 0);
    for (int i = 0; i < 2000000; i++) {
        if ((inportw((uint16_t)(nam + NAM_POWER)) & 0xF) == 0xF)
            break;
        __asm__ volatile("pause" ::: "memory");
    }

    outportw((uint16_t)(nam + NAM_MASTER), 0x0000);
    outportw((uint16_t)(nam + NAM_PCM), 0x0808);

    if (inportw((uint16_t)(nam + NAM_EXT_ID)) & 1) {
        outportw((uint16_t)(nam + NAM_EXT_CTRL), (uint16_t)(inportw((uint16_t)(nam + NAM_EXT_CTRL)) | 1));
        outportw((uint16_t)(nam + NAM_RATE_FRONT), 48000);
        vra = 1;
    }

    bdl_phys = alloc_page();
    buffers_phys = alloc_pages((BDL_ENTRIES * BUF_SIZE) / PAGE_SIZE);
    if (!bdl_phys || !buffers_phys ||
        bdl_phys + PAGE_SIZE > LIMIT_4G ||
        buffers_phys + (uint64_t)BDL_ENTRIES * BUF_SIZE > LIMIT_4G) {
        log("AC97: DMA memory unavailable", 2, 0);
        if (bdl_phys)
            free_page(bdl_phys);
        if (buffers_phys)
            free_pages(buffers_phys, (BDL_ENTRIES * BUF_SIZE) / PAGE_SIZE);
        return;
    }
    bdl = (bdl_entry_t *)(bdl_phys + KERNEL_VIRT_OFFSET);
    buffers = (uint8_t *)(buffers_phys + KERNEL_VIRT_OFFSET);
    memset(bdl, 0, PAGE_SIZE);
    memset(buffers, 0, (uint64_t)BDL_ENTRIES * BUF_SIZE);
    for (int i = 0; i < BDL_ENTRIES; i++)
        bdl[i].addr = (uint32_t)(buffers_phys + (uint64_t)i * BUF_SIZE);

    if (d->interrupt_line < 16)
        register_interrupt_handler(32 + d->interrupt_line, ac97_irq, "AC97");

    ready = 1;
    audio_register(&ac97_ops);
    log("AC97: %02x:%02x.%x IRQ %d VRA %d", 1, 0, d->bus, d->slot, d->func, d->interrupt_line, vra);
}
