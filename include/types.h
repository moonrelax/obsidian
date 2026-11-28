#ifndef N64EMU_TYPES_H
#define N64EMU_TYPES_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;

#ifdef __PS4__
#define PLATFORM_PS4 1
#else
#define PLATFORM_PS4 0
#endif

#define KB(x) ((x) * 1024)
#define MB(x) ((x) * 1024 * 1024)

#define N64_CPU_FREQ    93750000
#define N64_RDRAM_SIZE  MB(4)
#define N64_RDRAM_SIZE_EXPANDED MB(8)

#define BSWAP32(x) __builtin_bswap32(x)
#define BSWAP16(x) __builtin_bswap16(x)

#endif
