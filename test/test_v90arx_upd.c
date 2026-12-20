/* The channel estimator's tap update (modem/v90arx.c, upd_step) against its
 * definition: h[j] += (es sb[(m0 - j) & 255]) >> 8 for the 128 taps, modulo
 * 2^32, and the sum it returns, that of h[j] sb[(m0 + 1 - j) & 255] over
 * j >= 1 with the new taps. upd_step has three forms by the size of the step:
 * none for es = 0, one 32-bit product a tap for |es| < 2^16 (upd_small) and
 * upd_sb beyond; the steps tried stand on every side of those limits, and
 * upd_sb is tried on the small ones too. Taps and symbols random over their
 * whole range or at its ends (a product of -2^15 by the largest small step is
 * 2^15 short of 2^31), m0 at every place of the ring.
 *
 * The functions are static: the library's file is compiled into this one. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "test.h"
#include "../modem/v90arx.c"

#ifdef TEST_SHORT
#define N_RAND 20000L
#else
#define N_RAND 400000L
#endif

static uint64_t rs = 0x9e3779b97f4a7c15u;
static uint32_t rnd32(void)
{
    rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17;
    return (uint32_t)(rs >> 32);
}

static int64_t ref_upd(int32_t *h, const int16_t *sb, int32_t m0, int64_t es)
{
    int64_t an = 0;
    int j;
    for (j = 0; j < V90ARX_NCH; j++)
        h[j] = (int32_t)((uint32_t)h[j] + (uint32_t)(uint64_t)((es * sb[(m0 - j) & 255]) >> 8));
    for (j = 1; j < V90ARX_NCH; j++) an += (int64_t)h[j] * sb[(m0 + 1 - j) & 255];
    return an;
}

static int32_t h0[V90ARX_NCH];
static int16_t sb[256];
static long n_zero, n_small, n_big, n_bad, n_old;

/* new taps and symbols: random, or (ends) each at an end of its range */
static void fill(int ends)
{
    int i;
    for (i = 0; i < V90ARX_NCH; i++) h0[i] = !ends ? (int32_t)rnd32() : (rnd32() & 1) ? INT32_MAX : INT32_MIN;
    for (i = 0; i < 256; i++) sb[i] = !ends ? (int16_t)rnd32() : (rnd32() & 1) ? INT16_MAX : INT16_MIN;
}

static void one(int32_t m0, int64_t es)
{
    int32_t a[V90ARX_NCH], b[V90ARX_NCH];
    int64_t ra, rb;
    memcpy(a, h0, sizeof a); memcpy(b, h0, sizeof b);
    ra = upd_step(a, sb, m0, es); rb = ref_upd(b, sb, m0, es);
    if (es == 0) n_zero++;
    else if (es > -65536 && es < 65536) n_small++;
    else n_big++;
    if (ra != rb || memcmp(a, b, sizeof a) != 0) {
        if (n_bad++ < 5) printf("  m0 %ld, es %lld: differs\n", (long)m0, (long long)es);
    }
    memcpy(a, h0, sizeof a);
    if (upd_sb(a, sb, m0, es) != rb || memcmp(a, b, sizeof a) != 0) n_old++;
}

int main(void)
{
    static const int64_t ed[] = { 0, 1, 255, 256, 257, 32767, 32768, 32769, 65534, 65535, 65536, 65537,
                                  INT32_MAX, (int64_t)INT32_MAX + 1, (int64_t)1 << 32, (int64_t)1 << 40 };
    int32_t m0;
    int ends;
    unsigned i;
    long n;
    for (ends = 0; ends < 2; ends++)
        for (m0 = 1000; m0 < 1256; m0++) {
            fill(ends);
            for (i = 0; i < sizeof ed / sizeof ed[0]; i++) { one(m0, ed[i]); one(m0, -ed[i]); }
        }
    for (n = 0; n < N_RAND; n++) {
        int64_t es = (int64_t)(((uint64_t)rnd32() << 8 | (rnd32() & 255u)) >> (rnd32() % 40));
        if ((n & 63) == 0) fill((n & 64) != 0);
        one((int32_t)(rnd32() >> 8), (rnd32() & 1) ? -es : es);
    }
    printf("  upd_step: %ld steps of 0, %ld below 2^16, %ld beyond; %ld differences\n", n_zero, n_small, n_big, n_bad);
    printf("  upd_sb on the same: %ld differences\n", n_old);
    CHECK(n_zero > 0 && n_small > 0 && n_big > 0);
    CHECK_EQ_I(n_bad, 0); CHECK_EQ_I(n_old, 0);
    T_REPORT("v90arx_upd");
}
