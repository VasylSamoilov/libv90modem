/* V.92 starts over an A-law line whose silence is digital: A-law has no
 * zero, so the silent caller arrives as a steady +8 while the answerer's
 * echo canceller learns. PCM upstream must come up from the first start-up
 * whatever the caller's sampling phase and start, B1u's symbols on their
 * points (v92/v92_p34d.h V92D_B1U_MIN). 24 calls, the caller behind
 * sim/dschan without loss or noise. */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

int main(void)
{
    static const int seed[] = { 30, 41, 55, 62, 63, 69, 92, 100, 110, 122, 140, 182, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    const unsigned mods = V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34;
    unsigned i;
    int low = 1000;
    for (i = 0; i < sizeof seed / sizeof seed[0]; i++) {
        static cpair_t p;
        bearer_cfg bc;
        dschan_cfg d;
        v90m_phase2_t p2;
        v90m_stats st;
        int16_t z = 0, o;
        long k;
        bearer_cfg_clear(&bc); bc.law = 1;
        if (cp_init(&p, mods, mods, V90M_CONN_V92, &bc)) { CHECK(0); break; }
        memset(&d, 0, sizeof d);
        d.noise_dbm0 = -200; d.echo_db = -200;
        d.phase = seed[i] * 0.0137 - (int)(seed[i] * 0.0137); d.seed = (uint32_t)(7 + seed[i]);
        cp_set_dschan(&p, &d);
        for (k = 0; k < seed[i] * 37L; k++) v90m_process_linear(p.a.m, &z, &o, 1);     /* the answerer begins first */
        CHECK_EQ_I(cp_to_data(&p, 8000L * 40), 0);
        memset(&p2, 0, sizeof p2);
        CHECK(v90m_get_phase2(p.a.m, &p2, sizeof p2) > 0);
        v90m_get_stats(p.a.m, &st);
        CHECK_EQ_I(p.a.s.modulation, V90M_CONN_V92);
        CHECK_EQ_I(st.retrains, 0);
        CHECK(p2.b1u_fit >= p2.build_b1u_min + (145 - p2.build_b1u_min) / 2);
        if (p2.b1u_fit < low) low = p2.b1u_fit;
        cp_free(&p);
    }
    printf("  %u starts, B1u's poorest fit %d of 144\n", i, low);
    T_REPORT("v92_alaw");
}
