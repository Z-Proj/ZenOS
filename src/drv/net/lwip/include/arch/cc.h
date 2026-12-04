#ifndef ZEN_LWIP_CC_H
#define ZEN_LWIP_CC_H

#include <stdint.h>
#include <stddef.h>

typedef long ssize_t;

#undef SSIZE_MAX
#define SSIZE_MAX 0x7fffffffffffffffL
typedef long ssize_t;

#define BYTE_ORDER LITTLE_ENDIAN

#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1

#define X8_F  "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "lu"

#define LWIP_PLATFORM_DIAG(x) do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { } while (0)

#define LWIP_DONT_PROVIDE_BYTEORDER_FUNCTIONS 1

void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
int snprintf(char *s, size_t n, const char *f, ...);
#define lwip_snprintf snprintf

uint32_t zen_net_rand(void);

#endif
