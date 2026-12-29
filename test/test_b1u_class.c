/* The search for the point of a class nearest to a sample, by which B1u is
 * fitted (class_error and class_is_slice of v92/v92_p34d.c), against a search
 * of all points: random constellations and moduli, all intervals and classes,
 * samples on, between and outside the points and half way between two. */
#include <stdio.h>
#include "../v92/v92_p34d.c"
#include "test.h"

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }

/* the point of class ki nearest to y, the lower of two as near */
static int full_search(const v92_map_t *m, int i, int ki, int32_t y)
{
    int eta, best = 0, lc = v92_lc(m, i);
    int32_t least = INT32_MAX;
    for (eta = -lc; eta < lc; eta++) {
        int32_t d = v92_point(m, i, eta) - y;
        if (v92_eta_to_k(m, i, eta) != ki) continue;
        if (d < 0) d = -d;
        if (d < least) { least = d; best = eta; }
    }
    return best;
}

int main(void)
{
    static v92_map_t m;
    long n, cases = 0, wrong = 0, taken = 0;
    for (n = 0; n < 4000; n++) {
        int lc = 1 + (int)rnd(n & 1 ? 12 : V92_MAX_LC), i = (int)rnd(V92_DFRAME), pair = i % V92_TFRAME == V92_TFRAME - 1;
        int most = pair ? lc : 2 * lc, ki, k, j, eta;
        int32_t v = 0;
        class_t c;
        for (j = 0; j < lc; j++) m.pt[0][j] = (uint16_t)(v += 1 + (int32_t)rnd(n & 2 ? 4 : 250));
        m.lc[0] = (uint8_t)lc;
        m.M[i] = (uint8_t)(1 + rnd((uint32_t)(most > 255 ? 255 : most)));
        c = class_of(&m, i);
        for (k = 0; k < 200; k++) {
            int32_t y, d;
            int want;
            j = (int)rnd((uint32_t)(2 * lc)) - lc;
            y = v92_point(&m, i, j);
            if (k % 4 == 1) y += (int32_t)rnd(9) - 4;
            if (k % 4 == 2) y = (y + v92_point(&m, i, (int)rnd((uint32_t)(2 * lc)) - lc)) / 2;
            if (k % 4 == 3) y = (int32_t)rnd((uint32_t)(3 * v + 100)) - (3 * v + 100) / 2;
            ki = (int)rnd(m.M[i]);
            want = full_search(&m, i, ki, y);
            d = class_error(&c, ki, y, &eta);
            wrong += eta != want || d != v92_point(&m, i, want) - y || class_is_slice(&c, eta, d) != (want == v92_slice(&m, i, y));
            taken += class_is_slice(&c, eta, d);
            cases++;
        }
    }
    printf("  %ld samples, %ld of them nearest to a point of their class, %ld differences\n", cases, taken, wrong);
    CHECK_EQ_I(wrong, 0); CHECK(taken > cases / 10 && taken < cases);
    T_REPORT("b1u_class");
}
