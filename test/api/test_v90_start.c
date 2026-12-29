/* V.90 starts over an analogue line of 2 km with little noise (sim/dschan),
 * the A/D's sampling phase and the noise different from call to call: each
 * reaches V.90 data mode without a retrain. The equaliser's feedback has to
 * be right at the turn from the DIL to Ri: Ri repeats every six symbols, and
 * decisions made on a wrong feedback can hold each other wrong until the
 * time-out of Phase 4. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

static void start(int alaw, int s)
{
    static cpair_t p;
    const unsigned mods = V90M_MOD_V90 | V90M_MOD_V34;
    bearer_cfg bc;
    dschan_cfg d;
    v90m_stats st;
    int16_t z = 0, o;
    int k;
    bearer_cfg_clear(&bc);
    bc.law = alaw;
    if (cp_init(&p, mods, mods, V90M_CONN_V90, &bc)) { CHECK(0); return; }
    memset(&d, 0, sizeof d);
    d.loop_km = 2; d.level_db = -6; d.noise_dbm0 = -75; d.echo_db = -16;
    d.phase = s * 0.137 - (int)(s * 0.137);
    d.seed = (uint32_t)(7 + s);
    cp_set_dschan(&p, &d);
    for (k = 0; k < s * 37; k++) v90m_process_linear(p.a.m, &z, &o, 1);     /* the caller starts later */
    cp_to_data(&p, 8000L * 30);
    v90m_get_stats(p.b.m, &st);
    printf("  %s, call %3d: data mode at %.1f s, %d down / %d up, retrains %d\n", alaw ? "A-law" : "mu-law", s,
           p.t_data / 8000.0, p.b.s.rx_bps, p.b.s.tx_bps, (int)st.retrains);
    CHECK(p.t_data >= 0);
    CHECK_EQ_I(p.b.s.modulation, V90M_CONN_V90);
    CHECK_EQ_I((int)st.retrains, 0);
    cp_free(&p);
}

int main(void)
{
    static const int S[] = { 6, 13, 20, 35, 42, 57, 64, 79, 86, 93, 108, 115 };
    int i, l;
    for (l = 0; l < 2; l++) for (i = 0; i < (int)(sizeof S / sizeof S[0]); i++) start(l, S[i]);
    T_REPORT("v90_start");
}
