/* The compiler's extensions the library uses, each behind a plain C99
 * fallback that gives the same result (audit Task 31).
 *
 *   V90M_NOINLINE     keep a function out of line (a hint; empty where the
 *                     compiler has no such attribute)
 *   V90M_INLINE_ALWAYS  a static function inline at every call (plain inline,
 *                     a hint, where the compiler has no such attribute): one
 *                     body for two entry points, one of them with a constant
 *                     argument that folds its tests away
 *   V90M_CLZ32(x)     the number of leading zero bits of x, x != 0
 *   V90M_BITREV32(x)  x with its 32 bits in the reverse order (plain C)
 *
 *   V90M_HOT          marks the functions that take time: the ones that run
 *                     more than a little in some 10 ms of a call. Empty, so it
 *                     changes nothing, unless the build defines it, for a
 *                     processor with a small fast memory, e.g. as
 *                       __attribute__((section(".text.v90m_hot")))
 *                     and its linker file places that section. make check-hot
 *                     measures calls and fails for a function that should
 *                     have the mark and does not (tools/hot-check.sh)
 *
 * -DV90M_NO_BUILTINS takes the fallback everywhere (the tests build both). */
#ifndef V90M_COMPILER_H
#define V90M_COMPILER_H

#include <stdint.h>

#if defined(__GNUC__)
#define V90M_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define V90M_NOINLINE __declspec(noinline)
#else
#define V90M_NOINLINE
#endif

#if defined(__GNUC__)
#define V90M_INLINE_ALWAYS inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define V90M_INLINE_ALWAYS __forceinline
#else
#define V90M_INLINE_ALWAYS inline
#endif

#ifndef V90M_HOT
#define V90M_HOT
#endif

/* leading zeros of x, 0 to 31; x must not be 0 */
static inline int V90M_CLZ32(uint32_t x)
{
#if defined(__GNUC__) && !defined(V90M_NO_BUILTINS)
    /* one instruction on ARMv5 (CLZ); unsigned int is at least 32 bits here */
    return __builtin_clz((unsigned int)x) - (int)(sizeof(unsigned int) * 8 - 32);
#else
    int n = 0;
    if (!(x & 0xFFFF0000u)) { n += 16; x <<= 16; }
    if (!(x & 0xFF000000u)) { n += 8; x <<= 8; }
    if (!(x & 0xF0000000u)) { n += 4; x <<= 4; }
    if (!(x & 0xC0000000u)) { n += 2; x <<= 2; }
    if (!(x & 0x80000000u)) n += 1;
    return n;
#endif
}

static inline uint32_t V90M_BITREV32(uint32_t x)
{
    x = x >> 16 | x << 16;
    x = (x >> 8 & 0x00FF00FFu) | (x & 0x00FF00FFu) << 8;
    x = (x >> 4 & 0x0F0F0F0Fu) | (x & 0x0F0F0F0Fu) << 4;
    x = (x >> 2 & 0x33333333u) | (x & 0x33333333u) << 2;
    return (x >> 1 & 0x55555555u) | (x & 0x55555555u) << 1;
}

#endif
