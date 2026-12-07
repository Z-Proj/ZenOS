#ifndef _ENDIAN_H
#define _ENDIAN_H

#include <stdint.h>

#ifdef __GNUC__
# 	define BYTE_ORDER __BYTE_ORDER__
#	define LITTLE_ENDIAN __ORDER_LITTLE_ENDIAN__
#	define BIG_ENDIAN __ORDER_BIG_ENDIAN__
#	define PDP_ENDIAN __ORDER_PDP_ENDIAN__

# 	define __BYTE_ORDER __BYTE_ORDER__
#	define __LITTLE_ENDIAN __ORDER_LITTLE_ENDIAN__
#	define __BIG_ENDIAN __ORDER_BIG_ENDIAN__
#	define __PDP_ENDIAN __ORDER_PDP_ENDIAN__

#elif defined(__TINYC__)
#   define BYTE_ORDER 1234
#   define LITTLE_ENDIAN 1234
#   define BIG_ENDIAN 4321
#   define PDP_ENDIAN 3412

#   define __BYTE_ORDER 1234
#   define __LITTLE_ENDIAN 1234
#   define __BIG_ENDIAN 4321
#   define __PDP_ENDIAN 3412
#else
#	error "Unsupported compiler"
#endif

#if BYTE_ORDER == LITTLE_ENDIAN
#ifdef __TINYC__
#   define htobe16(x) ((uint16_t)((((uint16_t)(x) & 0xff00) >> 8) | (((uint16_t)(x) & 0x00ff) << 8)))
#   define htole16(x) (uint16_t)(x)
#   define be16toh(x) htobe16(x)
#   define le16toh(x) (uint16_t)(x)

#   define htobe32(x) ((uint32_t)((((uint32_t)(x) & 0xff000000) >> 24) | \
                                  (((uint32_t)(x) & 0x00ff0000) >> 8)  | \
                                  (((uint32_t)(x) & 0x0000ff00) << 8)  | \
                                  (((uint32_t)(x) & 0x000000ff) << 24)))
#   define htole32(x) (uint32_t)(x)
#   define be32toh(x) htobe32(x)
#   define le32toh(x) (uint32_t)(x)

#   define htobe64(x) ((uint64_t)((((uint64_t)(x) & 0xff00000000000000ULL) >> 56) | \
                                  (((uint64_t)(x) & 0x00ff000000000000ULL) >> 40) | \
                                  (((uint64_t)(x) & 0x0000ff0000000000ULL) >> 24) | \
                                  (((uint64_t)(x) & 0x000000ff00000000ULL) >> 8)  | \
                                  (((uint64_t)(x) & 0x00000000ff000000ULL) << 8)  | \
                                  (((uint64_t)(x) & 0x0000000000ff0000ULL) << 24) | \
                                  (((uint64_t)(x) & 0x000000000000ff00ULL) << 40) | \
                                  (((uint64_t)(x) & 0x00000000000000ffULL) << 56)))
#   define htole64(x) (uint64_t)(x)
#   define be64toh(x) htobe64(x)
#   define le64toh(x) (uint64_t)(x)
#else
    /* Standard GCC/Clang path */
#   define htobe16(x) __builtin_bswap16(x)
#   define htole16(x) (uint16_t)(x)
#   define be16toh(x) __builtin_bswap16(x)
#   define le16toh(x) (uint16_t)(x)

#   define htobe32(x) __builtin_bswap32(x)
#   define htole32(x) (uint32_t)(x)
#   define be32toh(x) __builtin_bswap32(x)
#   define le32toh(x) (uint32_t)(x)

#   define htobe64(x) __builtin_bswap64(x)
#   define htole64(x) (uint64_t)(x)
#   define be64toh(x) __builtin_bswap64(x)
#   define le64toh(x) (uint64_t)(x)
#endif
#else
#	define htobe16(x) (uint16_t)(x)
#	define htole16(x) __builtin_bswap16(x)
#	define be16toh(x) (uint16_t)(x)
#	define le16toh(x) __builtin_bswap16(x)

#	define htobe32(x) (uint32_t)(x)
#	define htole32(x) __builtin_bswap32(x)
#	define be32toh(x) (uint32_t)(x)
#	define le32toh(x) __builtin_bswap32(x)

#	define htobe64(x) (uint64_t)(x)
#	define htole64(x) __builtin_bswap64(x)
#	define be64toh(x) (uint64_t)(x)
#	define le64toh(x) __builtin_bswap64(x)
#endif

#endif /* _ENDIAN_H */