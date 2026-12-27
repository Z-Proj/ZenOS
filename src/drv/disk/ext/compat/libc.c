#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../libk/core/mem.h"

void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    char *b = base;
    for (size_t i = 1; i < n; i++)
        for (size_t j = i; j && cmp(b + (j - 1) * size, b + j * size) > 0; j--)
            for (size_t k = 0; k < size; k++)
            {
                char t = b[(j - 1) * size + k];
                b[(j - 1) * size + k] = b[j * size + k];
                b[j * size + k] = t;
            }
}

void *ext4_user_malloc(size_t n) { return kmalloc(n); }
void ext4_user_free(void *p) { if (p) kfree(p); }
void *ext4_user_realloc(void *p, size_t n) { return krealloc(p, n); }

void *ext4_user_calloc(size_t n, size_t s)
{
    void *p = kmalloc(n * s);
    if (p)
        memset(p, 0, n * s);
    return p;
}
