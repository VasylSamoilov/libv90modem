/* V.90, the answerer's V.34 upstream on a line whose noise comes and goes
 * (modem/supup.h): the SNR up and down by 6 dB in 20 s, 300 s of
 * data. The higher rate holds for the better half only; the call has to
 * settle at a rate the line keeps, with a few renegotiations and no retrain,
 * where 5 s of good error before each up-step gave 13 each. */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

static cpair_t p;

static void swing(double mid, int per, int seed, int most, int low)
{
    bearer_cfg bc;
    rng_t r;
    v90m_stats a, b;
    double sig = 0, bits = 0;
    long k;
    bearer_cfg_clear(&bc); bc.law = seed & 1;
    CHECK_EQ_I(cp_init(&p, V90M_MOD_V90 | V90M_MOD_V34, V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, &bc), 0);
    CHECK_EQ_I(cp_to_data(&p, 320000), 0);
    for (k = 0; k < 8000; k++) { cp_step(&p); sig += (double)p.a_rx * p.a_rx; }
    sig = sqrt(sig / 8000);
    rng_seed(&r, 100 + seed);
    v90m_get_stats(p.a.m, &a);
    for (k = 0; k < 8000L * 300; k++) {
        double snr = mid + 6 * sin(6.283185307179586 * ((double)k / (8000.0 * per) + 0.37 * seed));
        p.a_rx = cp_clip(p.a_rx + sig / pow(10, snr / 20) * rng_gauss(&r));
        if (!cp_step(&p)) break;
        if (p.a.s.moving) bits += p.a.s.rx_bps / 8000.0;
    }
    v90m_get_stats(p.a.m, &b);
    printf("  SNR %.0f +- 6 dB in %d s: renegotiations %d, retrains %d, mean rate %.0f bit/s\n", mid, per,
           (int)(b.renegotiations - a.renegotiations), (int)(b.retrains - a.retrains), bits / 300);
    CHECK_EQ_I(p.a.s.end, V90M_END_NONE);
    CHECK((int)(b.renegotiations - a.renegotiations) <= most);
    CHECK_EQ_I((int)(b.retrains - a.retrains), 0);
    CHECK(bits / 300 >= low);
    cp_free(&p);
}

int main(void)
{
    swing(24, 20, 1, 8, 8000);
    swing(30, 20, 2, 8, 12000);
    T_REPORT("up_swing");
}
