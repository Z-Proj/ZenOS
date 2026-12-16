/**
 *
 * @file : /src/cpu/sse_fpu.c
 * @brief : Enables SSE, FPU and (when available) XSAVE/AVX, and saves/restores the per-task vector state.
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

#include <stdint.h>
#include "sse_fpu.h"
#include "../libk/debug/log.h"
#include "../libk/string.h"
#include "stddef.h"

#define CR4_OSFXSR (1ull << 9)
#define CR4_OSXMMEXCPT (1ull << 10)
#define CR4_OSXSAVE (1ull << 18)

#define XCR0_X87 (1ull << 0)
#define XCR0_SSE (1ull << 1)
#define XCR0_AVX (1ull << 2)

static uint8_t initial_fpu_state[FPU_STATE_AREA] __attribute__((aligned(64)));
static volatile int initial_fpu_state_ready = 0;

static volatile int g_use_xsave = 0;
static volatile uint64_t g_xcr0 = 0;

static inline void cpuid_count(uint32_t leaf, uint32_t sub, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    asm volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(sub));
}

static inline void load_default_mxcsr(void)
{
    uint32_t mxcsr = 0x1F80;
    asm volatile("ldmxcsr %0" : : "m"(mxcsr) : "memory");
}

static inline void *align64(void *p)
{
    return (void *)(((uintptr_t)p + 63) & ~(uintptr_t)63);
}

void enable_sse_and_fpu(void)
{
    uint64_t cr0, cr4;
    asm volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ull << 2); /* EM = 0 */
    cr0 |= (1ull << 1);  /* MP = 1 */
    cr0 &= ~(1ull << 3); /* TS = 0 */
    cr0 |= (1ull << 16);
    asm volatile("mov %0, %%cr0" ::"r"(cr0));
    asm volatile("clts");
    asm volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= CR4_OSFXSR | CR4_OSXMMEXCPT;
    asm volatile("mov %0, %%cr4" ::"r"(cr4));
    asm volatile("fninit");
    load_default_mxcsr();

    uint32_t a, b, c, d;
    uint64_t xcr0 = 0;
    int xsave = 0;
    cpuid_count(1, 0, &a, &b, &c, &d);
    if (c & (1u << 26)) /* XSAVE */
    {
        uint32_t sup_lo, sup_ebx, sup_ecx, sup_hi;
        cpuid_count(0xD, 0, &sup_lo, &sup_ebx, &sup_ecx, &sup_hi);
        if ((sup_lo & (XCR0_X87 | XCR0_SSE)) == (XCR0_X87 | XCR0_SSE))
        {
            xcr0 = XCR0_X87 | XCR0_SSE;
            if ((c & (1u << 28)) && (sup_lo & XCR0_AVX)) /* AVX */
                xcr0 |= XCR0_AVX;
            asm volatile("mov %%cr4, %0" : "=r"(cr4));
            cr4 |= CR4_OSXSAVE;
            asm volatile("mov %0, %%cr4" ::"r"(cr4));
            asm volatile("xsetbv" : : "c"(0), "a"((uint32_t)xcr0), "d"((uint32_t)(xcr0 >> 32)));
            cpuid_count(0xD, 0, &sup_lo, &sup_ebx, &sup_ecx, &sup_hi);
            xsave = sup_ebx <= FPU_STATE_AREA;
            if (!xsave)
            {
                xcr0 = 0;
                asm volatile("mov %%cr4, %0" : "=r"(cr4));
                cr4 &= ~CR4_OSXSAVE;
                asm volatile("mov %0, %%cr4" ::"r"(cr4));
            }
        }
    }

    if (!initial_fpu_state_ready)
    {
        g_xcr0 = xcr0;
        g_use_xsave = xsave;
        fpu_save_state(initial_fpu_state);
        initial_fpu_state_ready = 1;
        log("FPU/SSE enabled, state save: %s, XCR0=%d", 1, 0, xsave ? "XSAVE" : "FXSAVE", (int)xcr0);
        if (xsave && (xcr0 & XCR0_AVX))
            log("AVX enabled for userspace", 1, 0);
    }
}

int fpu_xsave_enabled(void)
{
    return g_use_xsave;
}

void fpu_init_state(void *state)
{
    if (!state)
        return;
    uint8_t *p = align64(state);

    if (initial_fpu_state_ready) {
        memcpy(p, initial_fpu_state, FPU_STATE_AREA);
        return;
    }

    memset(p, 0, FPU_STATE_AREA);
    *(uint16_t *)(p + 0) = 0x037F;
    *(uint32_t *)(p + 24) = 0x1F80;
}

void fpu_save_state(void *state)
{
    if (!state)
        return;
    void *p = align64(state);
    if (g_use_xsave)
    {
        uint64_t m = g_xcr0;
        asm volatile("xsave64 (%0)" : : "r"(p), "a"((uint32_t)m), "d"((uint32_t)(m >> 32)) : "memory");
    }
    else
        asm volatile("fxsave64 (%0)" : : "r"(p) : "memory");
}

void fpu_restore_state(const void *state)
{
    if (!state)
        return;
    const void *p = align64((void *)state);
    if (g_use_xsave)
    {
        uint64_t m = g_xcr0;
        asm volatile("xrstor64 (%0)" : : "r"(p), "a"((uint32_t)m), "d"((uint32_t)(m >> 32)) : "memory");
    }
    else
        asm volatile("fxrstor64 (%0)" : : "r"(p) : "memory");
}
