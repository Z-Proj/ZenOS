#pragma once
#include <sched.h>
#include <string.h>

#ifndef CPU_ZERO
#define CPU_ZERO(s) memset((s), 0, sizeof(cpu_set_t))
#define CPU_SET(c, s) (((unsigned char *)(s))[(c) / 8] |= 1u << ((c) % 8))
#define CPU_ISSET(c, s) ((((const unsigned char *)(s))[(c) / 8] >> ((c) % 8)) & 1)
static inline int CPU_COUNT(const cpu_set_t *s)
{
    int n = 0;
    for (size_t i = 0; i < sizeof(cpu_set_t); i++)
        n += __builtin_popcount(((const unsigned char *)s)[i]);
    return n;
}
#endif
