#include "mem.h"
#include "../string.h"
#include "../spinlock.h"
#include "../debug/serial.h"
#include "../../cpu/isr.h"
#include "../../cpu/smp.h"
#include "../../drv/local_apic.h"

#define TLB_IPI_VECTOR IRQ13
#define TLB_MAX_CPUS 64
#define TLB_SPIN_LIMIT 20000000ULL
#define VM_BATCH 256

static volatile uint64_t tlb_gen = 0;
static volatile uint64_t tlb_seen[TLB_MAX_CPUS];
static volatile uint64_t tlb_dead_mask = 0;

static inline void local_flush_all(void)
{
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0\n\tmov %0, %%cr3" : "=r"(cr3) : : "memory");
}

static inline void local_invlpg(uint64_t virt)
{
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

static void tlb_service(void)
{
    uint32_t me = smp_current_cpu_index();
    if (me >= TLB_MAX_CPUS)
        return;
    uint64_t gen = __atomic_load_n(&tlb_gen, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&tlb_seen[me], __ATOMIC_ACQUIRE) < gen)
    {
        local_flush_all();
        __atomic_store_n(&tlb_seen[me], gen, __ATOMIC_RELEASE);
    }
}

void tlb_poll(void)
{
    if (__atomic_load_n(&tlb_gen, __ATOMIC_ACQUIRE))
        tlb_service();
}

static void tlb_ipi_handler(registers_t *regs)
{
    (void)regs;
    tlb_service();
}

void tlb_shootdown_init(void)
{
    register_interrupt_handler(TLB_IPI_VECTOR, tlb_ipi_handler, "TLB shootdown");
}

void tlb_shootdown(void)
{
    uint32_t me = smp_current_cpu_index();
    uint32_t n = smp_cpu_count();
    uint64_t gen = __atomic_add_fetch(&tlb_gen, 1, __ATOMIC_ACQ_REL);

    local_flush_all();
    if (me < TLB_MAX_CPUS)
        __atomic_store_n(&tlb_seen[me], gen, __ATOMIC_RELEASE);
    if (n <= 1)
        return;

    LocalApicBroadcastFixed(TLB_IPI_VECTOR);

    for (uint32_t c = 0; c < n && c < TLB_MAX_CPUS; c++)
    {
        if (c == me || (tlb_dead_mask & (1ULL << c)))
            continue;
        uint64_t spins = 0;
        while (__atomic_load_n(&tlb_seen[c], __ATOMIC_ACQUIRE) < gen)
        {
            tlb_service();
            __asm__ volatile("pause");
            if (++spins > TLB_SPIN_LIMIT)
            {
                __atomic_or_fetch(&tlb_dead_mask, 1ULL << c, __ATOMIC_RELAXED);
                break;
            }
        }
    }
}

static uint64_t *vm_pte_walk(page_table_t *pml4, uint64_t virt, uint64_t *next)
{
    uint64_t e = pml4->entries[(virt >> 39) & 0x1FF];
    if (!(e & PAGE_PRESENT))
    {
        *next = (virt & ~((1ULL << 39) - 1)) + (1ULL << 39);
        return NULL;
    }
    page_table_t *pdpt = (page_table_t *)((e & PTE_ADDR_MASK) + KERNEL_VIRT_OFFSET);

    e = pdpt->entries[(virt >> 30) & 0x1FF];
    if (!(e & PAGE_PRESENT) || (e & (1ULL << 7)))
    {
        *next = (virt & ~((1ULL << 30) - 1)) + (1ULL << 30);
        return NULL;
    }
    page_table_t *pd = (page_table_t *)((e & PTE_ADDR_MASK) + KERNEL_VIRT_OFFSET);

    e = pd->entries[(virt >> 21) & 0x1FF];
    if (!(e & PAGE_PRESENT) || (e & (1ULL << 7)))
    {
        *next = (virt & ~((1ULL << 21) - 1)) + (1ULL << 21);
        return NULL;
    }
    page_table_t *pt = (page_table_t *)((e & PTE_ADDR_MASK) + KERNEL_VIRT_OFFSET);

    *next = virt + PAGE_SIZE;
    return &pt->entries[(virt >> 12) & 0x1FF];
}

static uint64_t *vm_pte_lookup(page_table_t *pml4, uint64_t virt)
{
    uint64_t next;
    return vm_pte_walk(pml4, virt, &next);
}

uint64_t vm_get_pte(page_table_t *pml4, uint64_t virt)
{
    uint64_t *p = vm_pte_lookup(pml4, virt);
    return p ? __atomic_load_n(p, __ATOMIC_ACQUIRE) : 0;
}

int vm_set_lazy(page_table_t *pml4, uint64_t virt, uint64_t flags)
{
    uint64_t lazy = PAGE_LAZY | (flags & (PAGE_USER | PAGE_WRITABLE | PAGE_PROTNONE));
    map_page(pml4, virt, 0, lazy);
    uint64_t *p = vm_pte_lookup(pml4, virt);
    return (p && (*p & PAGE_LAZY)) ? 0 : -1;
}

static int vm_fix(page_table_t *pml4, uint64_t addr, uint64_t err)
{
    uint64_t virt = addr & ~(uint64_t)(PAGE_SIZE - 1);
    int present = (err & 1) != 0;
    int write = (err & 2) != 0;
    int user = (err & 4) != 0;

    for (int tries = 0; tries < 16; tries++)
    {
        uint64_t *p = vm_pte_lookup(pml4, virt);
        if (!p)
            return 0;
        uint64_t e = __atomic_load_n(p, __ATOMIC_ACQUIRE);

        if (!(e & PAGE_PRESENT))
        {
            if (!(e & PAGE_LAZY) || (e & PAGE_PROTNONE))
                return 0;
            uint64_t phys = alloc_page();
            if (!phys)
            {
                serial_write_string("ZenOS: out of memory resolving page fault\n");
                return 0;
            }
            memset((void *)(phys + KERNEL_VIRT_OFFSET), 0, PAGE_SIZE);
            uint64_t ne = phys | PAGE_PRESENT | (e & (PAGE_USER | PAGE_WRITABLE));
            if (!__sync_bool_compare_and_swap(p, e, ne))
            {
                free_page(phys);
                continue;
            }
            return 1;
        }

        if (!present && !write)
            return 1;
        if (user && !(e & PAGE_USER))
            return 0;
        if (!write)
            return 0;
        if (e & PAGE_WRITABLE)
        {
            local_invlpg(virt);
            return 1;
        }
        if (!(e & PAGE_COW))
            return 0;

        uint64_t old = e & PTE_ADDR_MASK;
        if (page_refcount(old) == 1)
        {
            uint64_t ne = (e & ~PAGE_COW) | PAGE_WRITABLE;
            if (!__sync_bool_compare_and_swap(p, e, ne))
                continue;
            local_invlpg(virt);
            return 1;
        }

        uint64_t np = alloc_page();
        if (!np)
        {
            serial_write_string("ZenOS: out of memory resolving page fault\n");
            return 0;
        }
        memcpy((void *)(np + KERNEL_VIRT_OFFSET), (void *)(old + KERNEL_VIRT_OFFSET), PAGE_SIZE);
        uint64_t ne = np | ((e & ~PTE_ADDR_MASK) & ~PAGE_COW) | PAGE_WRITABLE;
        if (!__sync_bool_compare_and_swap(p, e, ne))
        {
            free_page(np);
            continue;
        }
        tlb_shootdown();
        free_page(old);
        return 1;
    }
    return 0;
}

int vm_handle_fault(uint64_t addr, uint64_t err)
{
    if (addr >= 0x800000000000ULL || (err & 8))
        return 0;
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    page_table_t *pml4 = (page_table_t *)((cr3 & PTE_ADDR_MASK) + KERNEL_VIRT_OFFSET);
    return vm_fix(pml4, addr, err);
}

extern int vm_copy_user_raw(void *dst, const void *src, size_t len);
extern char vm_copy_user_insn[], vm_copy_user_fixup[];

__asm__(".pushsection .text\n"
        ".global vm_copy_user_raw\n"
        "vm_copy_user_raw:\n"
        "cld\n"
        "mov %rdx, %rcx\n"
        ".global vm_copy_user_insn\n"
        "vm_copy_user_insn:\n"
        "rep movsb\n"
        "xor %eax, %eax\n"
        "ret\n"
        ".global vm_copy_user_fixup\n"
        "vm_copy_user_fixup:\n"
        "mov $-14, %eax\n"
        "ret\n"
        ".popsection\n");

int vm_copy_to_user(void *dst, const void *src, size_t len)
{
    uint64_t start = (uint64_t)dst;
    if (start + len < start || start + len > 0x800000000000ULL)
        return -14;
    return vm_copy_user_raw(dst, src, len);
}

int vm_fixup_fault(uint64_t *rip)
{
    if (*rip != (uint64_t)vm_copy_user_insn)
        return 0;
    *rip = (uint64_t)vm_copy_user_fixup;
    return 1;
}

uint64_t vm_user_phys(page_table_t *pml4, uint64_t virt, int write)
{
    for (int tries = 0; tries < 4; tries++)
    {
        uint64_t e = vm_get_pte(pml4, virt);
        if ((e & PAGE_PRESENT) && (!write || (e & PAGE_WRITABLE)))
            return e & PTE_ADDR_MASK;
        uint64_t err = ((e & PAGE_PRESENT) ? 1 : 0) | (write ? 2 : 0);
        if (!vm_fix(pml4, virt, err))
            return 0;
    }
    return 0;
}

static void vm_free_batch(uint64_t *batch, size_t n)
{
    tlb_shootdown();
    for (size_t i = 0; i < n; i++)
        free_page(batch[i]);
}

static void vm_zap(page_table_t *pml4, uint64_t start, size_t pages, int keep_lazy)
{
    uint64_t batch[VM_BATCH];
    size_t n = 0;
    uint64_t end = start + (uint64_t)pages * PAGE_SIZE;

    for (uint64_t v = start; v < end;)
    {
        uint64_t next;
        uint64_t *p = vm_pte_walk(pml4, v, &next);
        if (!p)
        {
            v = next;
            continue;
        }

        uint64_t e = __atomic_load_n(p, __ATOMIC_ACQUIRE);
        if (keep_lazy)
        {
            if (!(e & (PAGE_PRESENT | PAGE_LAZY | PAGE_PROTNONE)) || (e & PAGE_SHARED))
            {
                v += PAGE_SIZE;
                continue;
            }
            uint64_t ne = PAGE_LAZY | (e & (PAGE_USER | PAGE_WRITABLE | PAGE_PROTNONE));
            if (e & PAGE_COW)
                ne |= PAGE_WRITABLE;
            e = __atomic_exchange_n(p, ne, __ATOMIC_SEQ_CST);
        }
        else
            e = __atomic_exchange_n(p, 0, __ATOMIC_SEQ_CST);

        uint64_t phys = e & PTE_ADDR_MASK;
        if (phys)
        {
            local_invlpg(v);
            batch[n++] = phys;
            if (n == VM_BATCH)
            {
                vm_free_batch(batch, n);
                n = 0;
            }
        }
        v += PAGE_SIZE;
    }

    if (n)
        vm_free_batch(batch, n);
}

void vm_unmap_range(page_table_t *pml4, uint64_t start, size_t pages)
{
    vm_zap(pml4, start, pages, 0);
}

void vm_discard_range(page_table_t *pml4, uint64_t start, size_t pages)
{
    vm_zap(pml4, start, pages, 1);
}

int vm_range_last_used(page_table_t *pml4, uint64_t start, size_t pages)
{
    uint64_t end = start + (uint64_t)pages * PAGE_SIZE;
    int64_t last = -1;
    for (uint64_t v = start; v < end;)
    {
        uint64_t next;
        uint64_t *p = vm_pte_walk(pml4, v, &next);
        if (!p)
        {
            v = next;
            continue;
        }
        if (*p & (PAGE_PRESENT | PAGE_LAZY | PAGE_PROTNONE))
            last = (int64_t)((v - start) / PAGE_SIZE);
        v += PAGE_SIZE;
    }
    return (int)last;
}

int vm_range_all_mapped(page_table_t *pml4, uint64_t start, size_t pages)
{
    for (size_t i = 0; i < pages; i++)
    {
        uint64_t e = vm_get_pte(pml4, start + (uint64_t)i * PAGE_SIZE);
        if (!(e & (PAGE_PRESENT | PAGE_LAZY | PAGE_PROTNONE)))
            return 0;
    }
    return 1;
}

int vm_range_accessible(page_table_t *pml4, uint64_t start, size_t pages)
{
    for (size_t i = 0; i < pages; i++)
    {
        uint64_t e = vm_get_pte(pml4, start + (uint64_t)i * PAGE_SIZE);
        if (!(e & PAGE_PRESENT) && (!(e & PAGE_LAZY) || (e & PAGE_PROTNONE)))
            return 0;
    }
    return 1;
}

int vm_protect_range(page_table_t *pml4, uint64_t start, size_t pages, int prot)
{
    if (!vm_range_all_mapped(pml4, start, pages))
        return -1;

    int none = (prot & 7) == 0;
    int want_write = (prot & 2) != 0;
    int downgraded = 0;

    for (size_t i = 0; i < pages; i++)
    {
        uint64_t virt = start + (uint64_t)i * PAGE_SIZE;
        uint64_t *p = vm_pte_lookup(pml4, virt);
        if (!p)
            continue;

        for (;;)
        {
            uint64_t e = __atomic_load_n(p, __ATOMIC_ACQUIRE);
            uint64_t phys = e & PTE_ADDR_MASK;
            uint64_t keep = e & PAGE_SHARED;
            uint64_t ne;

            if (none)
            {
                ne = phys | keep | PAGE_PROTNONE | PAGE_USER | (want_write ? PAGE_WRITABLE : 0);
                if (!phys)
                    ne |= PAGE_LAZY;
                if (e & PAGE_PRESENT)
                    downgraded = 1;
            }
            else if (phys)
            {
                ne = phys | keep | PAGE_PRESENT | PAGE_USER;
                if (want_write)
                {
                    if (!keep && page_refcount(phys) > 1)
                        ne |= PAGE_COW;
                    else
                        ne |= PAGE_WRITABLE;
                }
                if ((e & PAGE_PRESENT) && (e & PAGE_WRITABLE) && !(ne & PAGE_WRITABLE))
                    downgraded = 1;
            }
            else
                ne = PAGE_LAZY | PAGE_USER | (want_write ? PAGE_WRITABLE : 0);

            if (__sync_bool_compare_and_swap(p, e, ne))
                break;
        }
        local_invlpg(virt);
    }

    if (downgraded)
        tlb_shootdown();
    return 0;
}

int vm_move_page(page_table_t *pml4, uint64_t from, uint64_t to)
{
    uint64_t *src = vm_pte_lookup(pml4, from);
    if (!src)
        return -1;
    map_page(pml4, to, 0, PAGE_USER | PAGE_LAZY);
    uint64_t *dst = vm_pte_lookup(pml4, to);
    if (!dst)
        return -1;
    uint64_t e = __atomic_exchange_n(src, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(dst, e, __ATOMIC_RELEASE);
    local_invlpg(from);
    local_invlpg(to);
    return (e & PAGE_PRESENT) ? 1 : 0;
}
