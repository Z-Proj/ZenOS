/**
 * @file : /userland/files/avxtest/avxtest.c
 * @brief : Checks that AVX is enabled by the kernel and that YMM registers survive preemption.
 *
 * Prints what CPUID/XCR0 report, then forks: parent and child each keep a different 256-bit pattern in
 * ymm0/ymm1 inside a long register-only loop (no calls, so the compiler cannot spill them) while the
 * scheduler preempts both. If the kernel does not save/restore the full YMM state per task, the final
 * values are wrong and the test says FAIL. Prints SKIP when the kernel has not enabled AVX.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

static void cpuid(uint32_t leaf, uint32_t sub, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(sub));
}

static int avx_usable(int verbose)
{
    uint32_t a, b, c, d;
    cpuid(1, 0, &a, &b, &c, &d);
    int osxsave = (c >> 27) & 1, avx = (c >> 28) & 1, fma = (c >> 12) & 1, f16c = (c >> 29) & 1;
    uint32_t xlo = 0, xhi = 0;
    if (osxsave)
        __asm__ volatile("xgetbv" : "=a"(xlo), "=d"(xhi) : "c"(0));
    cpuid(7, 0, &a, &b, &c, &d);
    int avx2 = (b >> 5) & 1;
    if (verbose)
        printf("cpuid: OSXSAVE=%d AVX=%d AVX2=%d FMA=%d F16C=%d XCR0=0x%x\n", osxsave, avx, avx2, fma, f16c, xlo);
    return osxsave && avx && (xlo & 6) == 6;
}

/* 8 x u32 lanes: out = a + n * b, computed with ymm0/ymm1 held in registers the whole time. */
__attribute__((target("avx")))
static void spin(const uint32_t a[8], const uint32_t b[8], uint64_t n, uint32_t out[8])
{
    __asm__ volatile(
        "vmovdqu (%1), %%ymm0\n\t"
        "vmovdqu (%2), %%ymm1\n\t"
        "1:\n\t"
        "vpaddd %%ymm1, %%ymm0, %%ymm0\n\t"
        "dec %3\n\t"
        "jnz 1b\n\t"
        "vmovdqu %%ymm0, (%0)\n\t"
        "vzeroupper\n\t"
        :
        : "r"(out), "r"(a), "r"(b), "r"(n)
        : "ymm0", "ymm1", "cc", "memory");
}

static int run(uint32_t seed, int rounds, uint64_t iters)
{
    int bad = 0;
    for (int r = 0; r < rounds; r++)
    {
        uint32_t a[8], b[8], out[8];
        for (int i = 0; i < 8; i++)
        {
            a[i] = seed * 0x01000193u + (uint32_t)(i * 0x9e3779b1u) + (uint32_t)r;
            b[i] = seed * 3u + (uint32_t)i * 2u + 1u;
        }
        spin(a, b, iters, out);
        for (int i = 0; i < 8; i++)
            if (out[i] != a[i] + (uint32_t)iters * b[i])
                bad++;
    }
    return bad;
}

int main(int argc, char **argv)
{
    uint64_t iters = 150000000ull; /* ~0.1-0.3 s per round on a VM: several scheduler ticks */
    int rounds = 8;
    if (argc > 1)
        iters = strtoull(argv[1], 0, 10);
    if (argc > 2)
        rounds = atoi(argv[2]);

    if (!avx_usable(1))
    {
        printf("SKIP: AVX not enabled by the kernel (no OSXSAVE / XCR0 AVX bits)\n");
        return 0;
    }

    pid_t pid = fork();
    if (pid < 0)
    {
        printf("FAIL: fork failed\n");
        return 2;
    }
    if (pid == 0)
        _exit(run(2, rounds, iters) ? 1 : 0);

    int bad = run(1, rounds, iters);
    int st = 0;
    waitpid(pid, &st, 0);
    int child_bad = !(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    if (bad || child_bad)
    {
        printf("FAIL: YMM state corrupted across context switches (parent bad=%d, child bad=%d)\n", bad, child_bad);
        return 1;
    }
    printf("PASS: YMM registers preserved across %d rounds in two processes\n", rounds);
    return 0;
}
