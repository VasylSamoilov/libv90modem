/* The upstream rate the V.90 digital modem names in its first MP must not
 * depend on where the end of TRN2d falls between two centring updates of the
 * receiver (qamrx_update, one every 1024 symbols). The simulated line falls
 * off at both ends of the band, so the equaliser's taps settle off their
 * middle. The caller listens to the DIL 64 symbols longer from call to call:
 * sixteen calls cover the 1024 symbols. The noise leaves room for 31200 bit/s
 * at 3200 symbols a second in each of them. */
#include <string.h>
#include "test.h"
#include "../modem/p34d.h"
#include "../sim/p34a.h"
#include "../sim/noise.h"
#include "../v90/v90_pcm.h"

#define NCALLS 16
#define DELAY_MAX 64    /* samples kept of each direction */
#define DELAY_DOWN 20   /* samples */
#define DELAY_UP 24
#define LEVEL 3000.0    /* the caller's signal before the line, RMS */
#define SNR_DB 42.5     /* LEVEL over the noise */

static uint32_t data_state;
static int  data_bit(void *u) { (void)u; data_state = data_state * 1103515245u + 12345u; return (int)((data_state >> 16) & 1); }
static void no_bit(void *u, int b) { (void)u; (void)b; }

typedef struct { int state, snr_db10, rate, since; } res_t;

/* one start-up up to our MP; more: symbols the caller adds to the DIL */
static void start_up(int more, res_t *o)
{
    static p34d_t d; static p34a_t a;
    uint8_t down[DELAY_MAX]; double up[DELAY_MAX];
    double x1 = 0, y1 = 0, y2 = 0;
    const double noise = LEVEL / pow(10.0, SNR_DB / 20.0);
    p34d_cfg dc; p34a_cfg ac; rng_t rng;
    int i, k;

    memset(&dc, 0, sizeof dc); memset(&ac, 0, sizeof ac);
    dc.sym_rate = 3200; dc.car_num = 3; dc.car_den = 5; dc.uinfo = 91;
    dc.rtd = DELAY_DOWN + DELAY_UP; dc.rx_linear = 1;
    dc.getbit = data_bit; dc.putbit = no_bit;
    CHECK_EQ_I(p34d_init(&d, &dc), 0);
    ac.uinfo = 91; ac.sym_rate = 3200; ac.fc = 1920.0; ac.gain = LEVEL;
    ac.sil0 = 224; ac.ntrn = 600; ac.jd_wait = 100; ac.dil_n = 6; ac.dil_syms = 1500 + more; ac.scr_in_dil = 1;
    ac.Kt = 12; ac.Mt = 4; ac.Kd = 32; ac.Md = 41; ac.up_rates = 0x1FFF;
    ac.getbit = data_bit; ac.putbit = no_bit;
    p34a_init(&a, &ac);
    for (k = 0; k < DELAY_MAX; k++) { down[k] = v90_pcm_octet(0, 0, 1); up[k] = 0; }
    rng_seed(&rng, 5 + (uint32_t)more);
    data_state = 1;
    for (i = 0; i < 20 * 8000 && d.state < P34_MP; i++) {
        /* a zero at 0 Hz, then a low-pass 7 dB down at 4000 Hz */
        double x = up[(i + DELAY_MAX - DELAY_UP) % DELAY_MAX], y = x - x1 + 0.9 * y1, rx;
        rx = (y + 0.5 * y1 + 0.3 * y2) / 1.1 + noise * rng_gauss(&rng);
        x1 = x; y2 = y1; y1 = y;
        if (rx > 32767) rx = 32767;
        if (rx < -32768) rx = -32768;
        down[i % DELAY_MAX] = p34d_tick(&d, (int16_t)floor(rx + 0.5));
        up[i % DELAY_MAX] = p34a_tick(&a, down[(i + DELAY_MAX - DELAY_DOWN) % DELAY_MAX]);
    }
    o->state = d.state; o->snr_db10 = d.snr_db10; o->rate = d.mp.max_rate * 2400; o->since = d.up.rx.nsym & 1023;
}

int main(void)
{
    int k, lo = 1000, hi = 0;
    for (k = 0; k < NCALLS; k++) {
        res_t o;
        start_up(64 * k, &o);
        printf("  TRN2d ends %4d symbols after a centring update: SNR %.1f dB, MP %d bit/s\n", o.since, o.snr_db10 / 10.0, o.rate);
        CHECK_EQ_I(o.state, P34_MP);
        CHECK_EQ_I(o.rate, 31200);
        if (o.snr_db10 < lo) lo = o.snr_db10;
        if (o.snr_db10 > hi) hi = o.snr_db10;
    }
    printf("  the readings lie within %.1f dB\n", (hi - lo) / 10.0);
    CHECK(hi - lo <= 18);
    T_REPORT("p34_centre");
}
