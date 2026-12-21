/**
 * 
 * @file : /src/cpu/uACPI/acpi.h
 * @brief : ACPI init, IRQ overrides, power info, shutdown/reboot.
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

#include "acpi.h"
#include "include/uacpi/uacpi.h"
#include "include/uacpi/acpi.h"
#include "include/uacpi/tables.h"
#include "include/uacpi/sleep.h"
#include "include/uacpi/event.h"
#include "../isr.h"
#include "../../libk/core/power.h"
#include "include/uacpi/utilities.h"
#include "include/uacpi/namespace.h"
#include "include/uacpi/kernel_api.h"
#include "../../libk/core/mem.h"
#include "../../libk/limine.h"
#include "../../libk/debug/log.h"
#include "../../libk/ports.h"
#include "../../libk/spinlock.h"
#include "../../kernel/sched.h"
#include "../../drv/hpet.h"
#include "../../drv/net/pci.h"
#include "../../libk/string.h"
#include "../../drv/ioapic.h"
#include "../../drv/local_apic.h"

static uint8_t s_early_buffer[4096];
static bool s_early_ready;
static bool s_acpi_enabled;
static int s_level;
static struct acpi_madt *s_madt;

static bool RsdpChecksum(uint8_t *p, uint32_t len)
{
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len; i++)
        sum += p[i];
    return sum == 0;
}

static uint8_t *ScanRsdp(uint8_t *start, uint8_t *end)
{
    for (uint8_t *p = start; p + 20 <= end; p += 16)
    {
        if (memcmp(p, "RSD PTR ", 8) == 0 && RsdpChecksum(p, 20))
            return p;
    }
    return NULL;
}

static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST,
    .revision = 0};

uacpi_status uacpi_kernel_get_rsdp(uacpi_phys_addr *out_rsdp_address)
{
    if (rsdp_request.response && rsdp_request.response->address)
    {
        uint64_t addr = (uint64_t)rsdp_request.response->address;
        if (addr >= KERNEL_VIRT_OFFSET)
            addr -= KERNEL_VIRT_OFFSET;
        *out_rsdp_address = (uacpi_phys_addr)addr;
        return UACPI_STATUS_OK;
    }

    uint8_t *found = ScanRsdp((uint8_t *)(0xE0000 + KERNEL_VIRT_OFFSET), (uint8_t *)(0x100000 + KERNEL_VIRT_OFFSET));
    if (!found)
        return UACPI_STATUS_NOT_FOUND;
    *out_rsdp_address = (uacpi_phys_addr)((uintptr_t)found - KERNEL_VIRT_OFFSET);
    return UACPI_STATUS_OK;
}

void *uacpi_kernel_map(uacpi_phys_addr addr, uacpi_size len)
{
    (void)len;
    return (void *)(uintptr_t)(addr + KERNEL_VIRT_OFFSET);
}

void uacpi_kernel_unmap(void *addr, uacpi_size len)
{
    (void)addr;
    (void)len;
}

void uacpi_kernel_log(uacpi_log_level level, const uacpi_char *msg)
{
    int lvl = level <= UACPI_LOG_ERROR ? 3 : 1;
    log("uACPI: %s", lvl, 0, msg);
}

uacpi_status uacpi_kernel_pci_device_open(uacpi_pci_address address, uacpi_handle *out_handle)
{
    if (address.segment != 0)
        return UACPI_STATUS_UNIMPLEMENTED;
    uint32_t packed = ((uint32_t)address.bus << 16) | ((uint32_t)address.device << 8) | address.function;
    *out_handle = (uacpi_handle)(uintptr_t)(packed + 1);
    return UACPI_STATUS_OK;
}

void uacpi_kernel_pci_device_close(uacpi_handle handle)
{
    (void)handle;
}

static void PciUnpack(uacpi_handle h, uint8_t *bus, uint8_t *dev, uint8_t *fn)
{
    uint32_t packed = (uint32_t)(uintptr_t)h - 1;
    *bus = (packed >> 16) & 0xFF;
    *dev = (packed >> 8) & 0xFF;
    *fn = packed & 0xFF;
}

uacpi_status uacpi_kernel_pci_read8(uacpi_handle device, uacpi_size offset, uacpi_u8 *value)
{
    uint8_t b, d, f;
    PciUnpack(device, &b, &d, &f);
    *value = pci_read8(b, d, f, (uint8_t)offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read16(uacpi_handle device, uacpi_size offset, uacpi_u16 *value)
{
    uint8_t b, d, f;
    PciUnpack(device, &b, &d, &f);
    *value = pci_read16(b, d, f, (uint8_t)offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read32(uacpi_handle device, uacpi_size offset, uacpi_u32 *value)
{
    uint8_t b, d, f;
    PciUnpack(device, &b, &d, &f);
    *value = pci_read(b, d, f, (uint8_t)offset);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write8(uacpi_handle device, uacpi_size offset, uacpi_u8 value)
{
    uint8_t b, d, f;
    PciUnpack(device, &b, &d, &f);
    uint8_t aligned = (uint8_t)(offset & ~3u);
    uint32_t shift = (uint32_t)(offset & 3u) * 8;
    uint32_t cur = pci_read(b, d, f, aligned);
    cur = (cur & ~(0xFFu << shift)) | ((uint32_t)value << shift);
    pci_write(b, d, f, aligned, cur);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write16(uacpi_handle device, uacpi_size offset, uacpi_u16 value)
{
    uint8_t b, d, f;
    PciUnpack(device, &b, &d, &f);
    pci_write16(b, d, f, (uint8_t)offset, value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write32(uacpi_handle device, uacpi_size offset, uacpi_u32 value)
{
    uint8_t b, d, f;
    PciUnpack(device, &b, &d, &f);
    pci_write(b, d, f, (uint8_t)offset, value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_map(uacpi_io_addr base, uacpi_size len, uacpi_handle *out_handle)
{
    (void)len;
    *out_handle = (uacpi_handle)(uintptr_t)base;
    return UACPI_STATUS_OK;
}

void uacpi_kernel_io_unmap(uacpi_handle handle)
{
    (void)handle;
}

uacpi_status uacpi_kernel_io_read8(uacpi_handle h, uacpi_size offset, uacpi_u8 *out)
{
    *out = inportb((uint16_t)((uintptr_t)h + offset));
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_read16(uacpi_handle h, uacpi_size offset, uacpi_u16 *out)
{
    *out = inportw((uint16_t)((uintptr_t)h + offset));
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_read32(uacpi_handle h, uacpi_size offset, uacpi_u32 *out)
{
    *out = inportl((uint16_t)((uintptr_t)h + offset));
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_write8(uacpi_handle h, uacpi_size offset, uacpi_u8 value)
{
    outportb((uint16_t)((uintptr_t)h + offset), value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_write16(uacpi_handle h, uacpi_size offset, uacpi_u16 value)
{
    outportw((uint16_t)((uintptr_t)h + offset), value);
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_write32(uacpi_handle h, uacpi_size offset, uacpi_u32 value)
{
    outportl((uint16_t)((uintptr_t)h + offset), value);
    return UACPI_STATUS_OK;
}

void *uacpi_kernel_alloc(uacpi_size size)
{
    return kmalloc(size);
}

void uacpi_kernel_free(void *mem)
{
    if (mem)
        kfree(mem);
}

uacpi_u64 uacpi_kernel_get_nanoseconds_since_boot(void)
{
    return hpet_monotonic_ns();
}

void uacpi_kernel_stall(uacpi_u8 usec)
{
    sleep_us(usec);
}

void uacpi_kernel_sleep(uacpi_u64 msec)
{
    sleep_ms((uint32_t)msec);
}

uacpi_handle uacpi_kernel_create_semaphore(uacpi_u32 initial_units)
{
    uint32_t *sem = kmalloc(sizeof(uint32_t));
    if (sem)
        *sem = initial_units;
    return sem;
}

void uacpi_kernel_free_semaphore(uacpi_handle handle)
{
    kfree(handle);
}

uacpi_thread_id uacpi_kernel_get_thread_id(void)
{
    task_t *t = sched_current_task();
    return t ? (uacpi_thread_id)t : (uacpi_thread_id)1;
}

uacpi_interrupt_state uacpi_kernel_disable_interrupts(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags)::"memory");
    return (uacpi_interrupt_state)flags;
}

void uacpi_kernel_restore_interrupts(uacpi_interrupt_state state)
{
    if (state & (1ull << 9))
        __asm__ volatile("sti" ::: "memory");
}

uacpi_status uacpi_kernel_wait_for_semaphore(uacpi_handle handle, uacpi_u16 timeout)
{
    uint32_t *sem = handle;
    uint64_t deadline = hpet_monotonic_ns() + (uint64_t)timeout * 1000000ull;
    for (;;)
    {
        uint32_t cur = __atomic_load_n(sem, __ATOMIC_ACQUIRE);
        if (cur > 0 && __atomic_compare_exchange_n(sem, &cur, cur - 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            return UACPI_STATUS_OK;
        if (timeout == 0)
            return UACPI_STATUS_TIMEOUT;
        if (timeout != 0xFFFF && hpet_monotonic_ns() >= deadline)
            return UACPI_STATUS_TIMEOUT;
        if (sched_current_task())
            sched_yield();
        else
            __builtin_ia32_pause();
    }
}

void uacpi_kernel_signal_semaphore(uacpi_handle handle)
{
    __atomic_add_fetch((uint32_t *)handle, 1, __ATOMIC_RELEASE);
}

uacpi_status uacpi_kernel_handle_firmware_request(uacpi_firmware_request *req)
{
    (void)req;
    return UACPI_STATUS_OK;
}

static uacpi_interrupt_handler s_sci_handler;
static uacpi_handle s_sci_ctx;
static uint32_t s_sci_irq;

static void AcpiSciIsr(registers_t *regs)
{
    (void)regs;
    if (s_sci_handler)
        s_sci_handler(s_sci_ctx);
}

uacpi_status uacpi_kernel_install_interrupt_handler(uacpi_u32 irq, uacpi_interrupt_handler handler, uacpi_handle ctx, uacpi_handle *out_irq_handle)
{
    s_sci_irq = irq;
    s_sci_ctx = ctx;
    s_sci_handler = handler;
    *out_irq_handle = (uacpi_handle)1;
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_uninstall_interrupt_handler(uacpi_interrupt_handler handler, uacpi_handle irq_handle)
{
    (void)handler;
    (void)irq_handle;
    s_sci_handler = NULL;
    return UACPI_STATUS_OK;
}

uacpi_handle uacpi_kernel_create_spinlock(void)
{
    spinlock_t *lock = kmalloc(sizeof(spinlock_t));
    if (lock)
        spinlock_init(lock);
    return lock;
}

void uacpi_kernel_free_spinlock(uacpi_handle handle)
{
    kfree(handle);
}

uacpi_cpu_flags uacpi_kernel_lock_spinlock(uacpi_handle handle)
{
    return spinlock_acquire_irqsave((spinlock_t *)handle);
}

void uacpi_kernel_unlock_spinlock(uacpi_handle handle, uacpi_cpu_flags flags)
{
    spinlock_release_irqrestore((spinlock_t *)handle, flags);
}

uacpi_handle uacpi_kernel_create_work_item(void)
{
    return (uacpi_handle)1;
}

void uacpi_kernel_free_work_item(uacpi_handle handle)
{
    (void)handle;
}

void uacpi_kernel_schedule_work(uacpi_work_type type, uacpi_handle work_item, uacpi_work_handler handler, uacpi_handle ctx)
{
    (void)type;
    (void)work_item;
    handler(ctx);
}

uacpi_status uacpi_kernel_wait_for_work_completion(void)
{
    return UACPI_STATUS_OK;
}

static bool AcpiEnsureLevel(int level)
{
    if (s_level == -1)
        return false;
    if (s_level < 1 && level >= 1)
    {
        if (uacpi_unlikely_error(uacpi_initialize(0)))
        {
            s_level = -1;
            return false;
        }
        s_level = 1;
    }
    if (s_level < 2 && level >= 2)
    {
        if (uacpi_unlikely_error(uacpi_namespace_load()) ||
            uacpi_unlikely_error(uacpi_namespace_initialize()))
        {
            s_level = -1;
            return false;
        }
        s_level = 2;
    }
    return true;
}

static void AcpiParseMadt(void)
{
    g_localApicAddr = (uint8_t *)(uintptr_t)s_madt->local_interrupt_controller_address;

    bool have_ioapic = false;
    int overrides = 0;
    uint8_t *p = (uint8_t *)s_madt->entries;
    uint8_t *end = (uint8_t *)s_madt + s_madt->hdr.length;

    while (p + sizeof(struct acpi_entry_hdr) <= end)
    {
        struct acpi_entry_hdr *h = (struct acpi_entry_hdr *)p;
        if (h->length < sizeof(struct acpi_entry_hdr))
            break;
        if (h->type == ACPI_MADT_ENTRY_TYPE_IOAPIC && !have_ioapic)
        {
            struct acpi_madt_ioapic *io = (struct acpi_madt_ioapic *)p;
            g_ioApicAddr = (uint8_t *)(uintptr_t)io->address;
            g_ioApicGsiBase = io->gsi_base;
            have_ioapic = true;
        }
        else if (h->type == ACPI_MADT_ENTRY_TYPE_INTERRUPT_SOURCE_OVERRIDE)
        {
            overrides++;
        }
        else if (h->type == ACPI_MADT_ENTRY_TYPE_LAPIC_ADDRESS_OVERRIDE)
        {
            struct acpi_madt_lapic_address_override *lo = (struct acpi_madt_lapic_address_override *)p;
            g_localApicAddr = (uint8_t *)(uintptr_t)lo->address;
        }
        p += h->length;
    }

    log("ACPI: %d IRQ overrides", 1, 0, overrides);
}

void AcpiInit(void)
{
    uacpi_status st = uacpi_setup_early_table_access(s_early_buffer, sizeof(s_early_buffer));
    if (uacpi_unlikely_error(st))
    {
        log("ACPI early table access failed: %s", 3, 1, uacpi_status_to_string(st));
        return;
    }
    s_early_ready = true;

    uacpi_table tbl;
    if (uacpi_table_find_by_signature(ACPI_MADT_SIGNATURE, &tbl) == UACPI_STATUS_OK)
    {
        s_madt = (struct acpi_madt *)tbl.ptr;
        s_acpi_enabled = true;
        AcpiParseMadt();
    }
    else
    {
        log("MADT not found", 3, 1);
    }

    uacpi_table hpet_tbl;
    if (uacpi_table_find_by_signature(ACPI_HPET_SIGNATURE, &hpet_tbl) == UACPI_STATUS_OK)
    {
        struct acpi_hpet *hpet = (struct acpi_hpet *)hpet_tbl.ptr;
        SetHpetAddress(hpet->address.address);
    }
    else
    {
        log("HPET table not found", 3, 1);
    }
}

int AcpiRemapIrq(int irq)
{
    int gsi = irq;
    AcpiGetIrqOverride(irq, &gsi, NULL);
    return gsi;
}

bool AcpiGetIrqOverride(int irq, int *gsi, uint16_t *flags)
{
    if (gsi)
        *gsi = irq;
    if (flags)
        *flags = 0;

    if (!s_madt)
        return false;

    uint8_t *p = (uint8_t *)s_madt->entries;
    uint8_t *end = (uint8_t *)s_madt + s_madt->hdr.length;

    while (p + sizeof(struct acpi_entry_hdr) <= end)
    {
        struct acpi_entry_hdr *h = (struct acpi_entry_hdr *)p;
        if (h->length < sizeof(struct acpi_entry_hdr))
            break;
        if (h->type == ACPI_MADT_ENTRY_TYPE_INTERRUPT_SOURCE_OVERRIDE)
        {
            struct acpi_madt_interrupt_source_override *o = (struct acpi_madt_interrupt_source_override *)p;
            if (o->source == irq)
            {
                if (gsi)
                    *gsi = (int)o->gsi;
                if (flags)
                    *flags = o->flags;
                return true;
            }
        }
        p += h->length;
    }

    return false;
}

void AcpiShutdown(void)
{
    if (s_early_ready && AcpiEnsureLevel(2) &&
        !uacpi_unlikely_error(uacpi_prepare_for_sleep_state(UACPI_SLEEP_STATE_S5)))
    {
        __asm__ volatile("cli");
        uacpi_enter_sleep_state(UACPI_SLEEP_STATE_S5);
    }

    outportw(0x604, 0x2000);
    outportw(0xB004, 0x2000);
    outportw(0x4004, 0x3400);
    for (;;)
        __asm__ volatile("cli; hlt");
}

static uacpi_interrupt_ret AcpiPowerButton(uacpi_handle ctx)
{
    (void)ctx;
    power_button_press();
    return UACPI_INTERRUPT_HANDLED;
}

void AcpiEnablePowerButton(void)
{
    if (!s_early_ready || !AcpiEnsureLevel(2) || !s_sci_handler)
        return;
    if (uacpi_unlikely_error(uacpi_install_fixed_event_handler(UACPI_FIXED_EVENT_POWER_BUTTON, AcpiPowerButton, NULL)))
        return;
    register_interrupt_handler(IRQ9, AcpiSciIsr, "ACPI SCI");
    IoApicSetIrqPci((int)s_sci_irq, IRQ9);
}

void AcpiReboot(void)
{
    if (s_early_ready && AcpiEnsureLevel(1))
        uacpi_reboot();

    outportb(0x64, 0xFE);
    for (;;)
        __asm__ volatile("cli; hlt");
}

bool AcpiIsEnabled(void)
{
    return s_acpi_enabled;
}

typedef struct
{
    uint64_t remaining;
    uint64_t full;
    uint32_t charging;
    uint32_t present;
    int ac_known;
    int ac_online;
} power_scan_t;

static uint64_t pkg_int(uacpi_object_array *arr, uacpi_size idx)
{
    uacpi_u64 v = 0;
    if (idx >= arr->count)
        return 0;
    if (uacpi_object_get_integer(arr->objects[idx], &v) != UACPI_STATUS_OK)
        return 0;
    return v;
}

static uacpi_iteration_decision battery_cb(void *user, uacpi_namespace_node *node, uacpi_u32 depth)
{
    power_scan_t *ps = (power_scan_t *)user;
    uacpi_u64 sta = 0x1F;
    uacpi_object *obj = NULL;
    uacpi_object_array arr;
    uint64_t full = 0, design = 0;
    (void)depth;

    if (uacpi_eval_integer(node, "_STA", NULL, &sta) == UACPI_STATUS_OK && !(sta & 0x10))
        return UACPI_ITERATION_DECISION_CONTINUE;

    if (uacpi_eval_typed(node, "_BIX", NULL, UACPI_OBJECT_PACKAGE_BIT, &obj) == UACPI_STATUS_OK && obj)
    {
        if (uacpi_object_get_package(obj, &arr) == UACPI_STATUS_OK)
        {
            design = pkg_int(&arr, 2);
            full = pkg_int(&arr, 3);
        }
        uacpi_object_unref(obj);
        obj = NULL;
    }
    else if (uacpi_eval_typed(node, "_BIF", NULL, UACPI_OBJECT_PACKAGE_BIT, &obj) == UACPI_STATUS_OK && obj)
    {
        if (uacpi_object_get_package(obj, &arr) == UACPI_STATUS_OK)
        {
            design = pkg_int(&arr, 1);
            full = pkg_int(&arr, 2);
        }
        uacpi_object_unref(obj);
        obj = NULL;
    }
    if (!full || full == 0xFFFFFFFFull)
        full = design;

    if (uacpi_eval_typed(node, "_BST", NULL, UACPI_OBJECT_PACKAGE_BIT, &obj) == UACPI_STATUS_OK && obj)
    {
        if (uacpi_object_get_package(obj, &arr) == UACPI_STATUS_OK)
        {
            uint64_t state = pkg_int(&arr, 0);
            uint64_t rem = pkg_int(&arr, 2);
            if (state & 0x2)
                ps->charging = 1;
            if (rem != 0xFFFFFFFFull && full)
            {
                ps->remaining += rem;
                ps->full += full;
                ps->present = 1;
            }
        }
        uacpi_object_unref(obj);
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

static uacpi_iteration_decision ac_cb(void *user, uacpi_namespace_node *node, uacpi_u32 depth)
{
    power_scan_t *ps = (power_scan_t *)user;
    uacpi_u64 v = 0;
    (void)depth;
    if (uacpi_eval_integer(node, "_PSR", NULL, &v) == UACPI_STATUS_OK)
    {
        ps->ac_known = 1;
        if (v)
            ps->ac_online = 1;
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

void AcpiGetPowerInfo(acpi_power_info_t *out)
{
    power_scan_t ps;
    memset(&ps, 0, sizeof(ps));
    memset(out, 0, sizeof(*out));
    out->percent = -1;
    if (!s_acpi_enabled || !AcpiEnsureLevel(2))
        return;
    uacpi_find_devices("PNP0C0A", battery_cb, &ps);
    uacpi_find_devices("ACPI0003", ac_cb, &ps);
    if (ps.present && ps.full)
    {
        uint64_t pct = ps.remaining * 100 / ps.full;
        if (pct > 100)
            pct = 100;
        out->flags |= ACPI_POWER_BATTERY;
        out->percent = (int32_t)pct;
        if (ps.charging)
            out->flags |= ACPI_POWER_CHARGING;
    }
    if (ps.ac_online || (!ps.ac_known && !ps.present))
        out->flags |= ACPI_POWER_AC;
}
