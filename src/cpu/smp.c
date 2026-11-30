/**
 * 
 * @file : /src/cpu/smp.c
 * @brief : SMP initialization - brings up APs, sets up per-CPU GDT/IDT, tracks core count.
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

#include "smp.h"
#include "../libk/debug/log.h"
#include "../drv/local_apic.h"
#include "../libk/string.h"
#include "sse_fpu.h"
#include "../libk/limine.h"
#include "../libk/core/syscall.h"
#include "gdt.h"
#include "idt.h"
#include "id/core.h"
#include "../drv/vga.h"

#define STACK_SIZE 4096

static volatile struct limine_smp_request smp_request = {
    .id = LIMINE_SMP_REQUEST,
    .revision = 0
};

volatile uint32_t g_activeCpuCount = 1;
static cpu_info_t g_cpu_info[MAX_CPUS];
static uint32_t g_cpu_count = 1;
static uint32_t g_bsp_cpu_index = 0;
static volatile int g_have_rdtscp = 0;

#define MSR_TSC_AUX 0xC0000103


static void smp_tag_this_cpu(uint32_t cpu_index)
{
    uint32_t a, b, c, d;
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u), "c"(0));
    if (a < 0x80000001u)
        return;
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001u), "c"(0));
    if (!(d & (1u << 27)))
        return;
    uint32_t v = cpu_index + 1;
    asm volatile("wrmsr" :: "c"(MSR_TSC_AUX), "a"(v), "d"(0));
    g_have_rdtscp = 1;
}

void ap_entry(struct limine_smp_info *info) {
    uint32_t cpu_index = (uint32_t)info->extra_argument;
    enable_sse_and_fpu();
    smp_tag_this_cpu(cpu_index);
    init_gdt_for_cpu(cpu_index);
    init_idt();
    LocalApicInit();
    LocalApicTimerInit(200);
    init_syscalls();
    __atomic_add_fetch(&g_activeCpuCount, 1, __ATOMIC_SEQ_CST);
    ap_main();
    while(1);
}

void smp_prepare(void)
{
    struct limine_smp_response *smp = smp_request.response;
    if (smp == NULL) { 
        clr();
        log("Failed to fetch SMP (CPU) info.", 0, 1);
    }
    if(smp->cpu_count > MAX_CPUS) { 
        clr();
        log("\n\nThis system cannot run ZenOS\n\n - This system does not meet the requirement of maximum 16 CPUs.\n\nConsider downgrading your CPU.\nDecrease CPUs available if on a VM.\n ", 0, 1);
    }

    g_cpu_count = (uint32_t)smp->cpu_count;
    g_bsp_cpu_index = 0;

    for (uint32_t i = 0; i < g_cpu_count; i++)
    {
        g_cpu_info[i].processor_id = smp->cpus[i]->processor_id;
        g_cpu_info[i].lapic_id = smp->cpus[i]->lapic_id;
        if (smp->cpus[i]->lapic_id == smp->bsp_lapic_id)
            g_bsp_cpu_index = i;
    }
    smp_tag_this_cpu(g_bsp_cpu_index);
}

void init_smp() {
    struct limine_smp_response *smp = smp_request.response;
    log("Bootstrap Processor ID: %d, Total CPUs: %d", 1, 0,
        smp->bsp_lapic_id, smp->cpu_count);
    for (size_t i = 0; i < smp->cpu_count; i++) {
        if (smp->cpus[i]->lapic_id != smp->bsp_lapic_id) {
            log("Starting CPU %lu (LAPIC ID %d)", 1, 0,
                i, smp->cpus[i]->lapic_id);
            smp->cpus[i]->extra_argument = i;
            smp->cpus[i]->goto_address = ap_entry; 
        }
    }
    while (g_activeCpuCount < smp->cpu_count) {
        asm volatile("pause");
    }
    log("All %d CPUs online", 4, 0, smp->cpu_count);
}

uint32_t smp_cpu_count(void)
{
    return g_cpu_count;
}

uint32_t smp_bsp_cpu_index(void)
{
    return g_bsp_cpu_index;
}

uint32_t smp_current_cpu_index(void)
{
    if (g_have_rdtscp)
    {
        uint32_t lo, hi, aux;
        asm volatile("rdtscp" : "=a"(lo), "=d"(hi), "=c"(aux));
        if (aux >= 1 && aux <= g_cpu_count)
            return aux - 1;
    }
    int lapic_id = LocalApicGetId();

    for (uint32_t i = 0; i < g_cpu_count; i++)
    {
        if ((int)g_cpu_info[i].lapic_id == lapic_id)
            return i;
    }

    return g_bsp_cpu_index;
}

const cpu_info_t *smp_cpu_info(uint32_t cpu_index)
{
    if (cpu_index >= g_cpu_count)
        return NULL;

    return &g_cpu_info[cpu_index];
}
