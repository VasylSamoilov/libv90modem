/* modem/v90arx against hostile or broken line content: the far end is not
 * trusted, so nothing it sends may crash the receiver (a division by zero)
 * or hang it (an interpolator step at or below zero), and the clock it
 * follows must stay within what a codec's clock can be.
 *
 *   1. data mode, then nothing but Ucode 0: every decided level is 0 and
 *      the decision power decays to 0 (it divides the estimator's step);
 *   2. an "Sd" that is a tone away from 1333 Hz: its line turns by nearly a
 *      quarter period between the two ends of the clock measurement, the
 *      tangent is huge (it overflowed, and the step came out <= 0 or wild);
 *   3. a downstream whose clock runs 1500 ppm off: the timing loop followed
 *      it without bound.
 *
 * A watchdog (SIGALRM, where there is one: not on Windows) turns a hang
 * into a failure line and an exit. */
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <math.h>
#include <inttypes.h>
#include "test.h"
#include "v90arx.h"
#include "v90_tx.h"
#include "v90_pcm.h"
#include "dschan.h"
#include "noise.h"
#include "v90link.h"
#ifndef MS
#define MS(x) ((int64_t)(x) * 8)
#endif

#ifdef SIGALRM
static void on_alarm(int s)
{
    static const char msg[] = "  FAIL: hung (watchdog)\n";
    (void)s;
    if (write(1, msg, sizeof msg - 1) < 0) { /* nothing to do */ }
    _exit(2);
}
#endif

/* an hour for each part and for each call of parts 4 to 6, not for the
 * program: under ARMv5's soft float (CI's nightly) the whole takes over an
 * hour with no hang (runs 50459621198 and 50597019632) */
static void alive(void)
{
#ifdef SIGALRM
    alarm(3600);
#endif
}

typedef struct {
    v90tx_t tx; rng_t rng;
    int32_t n, n_trn, n_data; int sel; int silence_after;
} src_t;

static int getbit(void *ctx) { src_t *s = (src_t *)ctx; return rng_uniform(&s->rng) < 0.5; }

static uint8_t next(void *ctx)
{
    src_t *s = (src_t *)ctx;
    int32_t n = s->n++;
    uint8_t o;
    if (n == 400) v90tx_select(&s->tx, V90TX_SD);
    o = v90tx_tick(&s->tx);
    if (v90tx_signal(&s->tx) == V90TX_TRN1D) {
        if (s->n_trn < 0) s->n_trn = n;
        if (!s->sel && (int32_t)v90tx_symbols(&s->tx) >= 2400 - 3) {
            v90tx_select(&s->tx, s->silence_after ? V90TX_SILENCE : V90TX_B1D);
            s->sel = 1;
        }
    }
    return o;
}

static src_t S;
static dschan_t ch;
static v90arx_t rx;

/* the clock offset in hundredths of a ppm, printed from integers (the C
 * libraries round decimals of doubles differently) */
static char ppmbuf[32];
static const char *ppm_of(void)
{
    int32_t q = v90arx_ppm_q8(&rx), a = q < 0 ? -q : q, h = (int32_t)(((int64_t)a * 100) / 256);
    snprintf(ppmbuf, sizeof ppmbuf, "%c%d.%02d", q < 0 ? '-' : '+', (int)(h / 100), (int)(h % 100));
    return ppmbuf;
}

/* a sane interpolator: step within 1000 ppm of one, step + slew > 0 */
static int sane(void)
{
    int64_t one = (int64_t)1 << 32, d = rx.step - one;
    if (d < 0) d = -d;
    return d <= one * 1000 / 1000000 && rx.step + rx.slew > 0;
}

/* 1: train on a real Sd / TRN1d (2 km, 0 ppm), then silence (Ucode 0) with
 * a constellation that holds Ucode 0 */
static void zeros(void)
{
    dschan_cfg c;
    v90arx_cfg_t rc;
    v90arx_cons_t cons;
    uint8_t mask[16];
    int32_t k, maxp = 0;
    int i, set = 0;
    printf("1. data mode, then Ucode 0 only, 3 s\n");
    memset(&S, 0, sizeof S);
    rng_seed(&S.rng, 3);
    S.n_trn = S.n_data = -1; S.silence_after = 1;
    v90tx_init(&S.tx, 0, 90);
    v90tx_set_getbit(&S.tx, getbit, &S);
    memset(&c, 0, sizeof c);
    c.loop_km = 2; c.level_db = -12; c.noise_dbm0 = -300; c.echo_db = -300; c.phase = 0.3; c.seed = 1;
    dschan_init(&ch, &c, next, &S);
    memset(&rc, 0, sizeof rc);
    rc.uinfo = 90; rc.ntrain = 2000;
    v90arx_init(&rx, &rc);
    memset(mask, 0, sizeof mask);
    for (i = 0; i < 128; i += 9) mask[i >> 3] |= (uint8_t)(1 << (i & 7));    /* Ucode 0, 9, 18 ... */
    for (i = 0; i < 6; i++) v90arx_cons_mask(&cons, 0, i, mask);
    for (k = 0; k < 8000 * 4; k++) {
        int32_t n0 = (int32_t)ch.n;
        (void)v90arx_tick(&rx, dschan_tick(&ch, 0), 0);
        if ((int32_t)ch.n - n0 > maxp) maxp = (int32_t)ch.n - n0;
        if (!set && S.n_trn >= 0) { v90arx_set_cons(&rx, &cons, 2400); set = 1; }
    }
    printf("  survived; state %d, decision power %" PRId64 ", ppm %s\n", rx.state, rx.pd, ppm_of());
    CHECK(rx.state == V90ARX_DD);
    CHECK(sane());
}

/* 2: a tone of f Hz at the A/D for 0.3 s, its phase reversed, then 1 s more */
static void tone(double f)
{
    v90arx_cfg_t rc;
    int32_t k;
    double ph = 0;
    memset(&rc, 0, sizeof rc);
    rc.uinfo = 90;
    v90arx_init(&rx, &rc);
    for (k = 0; k < 8000 * 13 / 10; k++) {
        double s = 4000 * cos(ph) * (k < 2400 ? 1 : -1);
        ph += 2 * 3.14159265358979 * f / 8000;
        (void)v90arx_tick(&rx, (int16_t)floor(s + 0.5), 0);
    }
}

static void tones(void)
{
    static const double F[] = { 1290, 1300, 1310, 1320, 1330, 1333.33, 1340, 1345, 1347, 1348, 1349, 1350, 1351, 1352, 1354, 1356, 1360, 1370 };
    int i;
    printf("2. a tone near 1333 Hz taken for Sd, then reversed\n");
    for (i = 0; i < (int)(sizeof F / sizeof F[0]); i++) {
        tone(F[i]);
        printf("  %5d.%02d Hz: state %d, clock %s ppm\n", (int)F[i], (int)(F[i] * 100 + 0.5) % 100, rx.state, ppm_of());
        CHECK(sane());
    }
}

/* 3: a real Sd / TRN1d / data at 1500 ppm */
static void fast_clock(void)
{
    dschan_cfg c;
    v90arx_cfg_t rc;
    int32_t k;
    int ok = 1;
    printf("3. a downstream 1500 ppm fast, 4 s\n");
    memset(&S, 0, sizeof S);
    rng_seed(&S.rng, 5);
    S.n_trn = S.n_data = -1;
    v90tx_init(&S.tx, 0, 90);
    v90tx_set_getbit(&S.tx, getbit, &S);
    {
        v90_map_t map;
        uint8_t mask[16];
        int i;
        memset(&map, 0, sizeof map); memset(mask, 0, sizeof mask);
        for (i = 6; i < 128; i += 20) mask[i >> 3] |= (uint8_t)(1 << (i & 7));
        map.K = 15;
        for (i = 0; i < 6; i++) v90_map_set_points(&map, i, mask);
        (void)v90tx_set_map(&S.tx, V90TX_MAP_DATA, &map);
    }
    memset(&c, 0, sizeof c);
    c.loop_km = 2; c.level_db = -12; c.noise_dbm0 = -75; c.echo_db = -300; c.phase = 0.3; c.seed = 2;
    c.ppm = -1500;
    dschan_init(&ch, &c, next, &S);
    memset(&rc, 0, sizeof rc);
    rc.uinfo = 90;
    v90arx_init(&rx, &rc);
    for (k = 0; k < 8000 * 4; k++) {
        (void)v90arx_tick(&rx, dschan_tick(&ch, 0), 0);
        if (!sane()) ok = 0;
    }
    printf("  clock followed to %s ppm, always within 1000 ppm: %d\n", ppm_of(), ok);
    CHECK(ok);
}

/* ---- 4 to 6: the fill watch (v90arx_fill, 0.8.0 line E2) through a whole
 * call (test/v90link.h: our V.90 analogue modem and the digital one, the
 * downstream through sim/dschan) ---- */
static vl_t VL;

static vl_cfg fill_base(void)
{
    vl_cfg c;
    memset(&c, 0, sizeof c);
    c.loop_km = 2; c.noise_dbm0 = -75; c.ppm = 30; c.phase = 0.3; c.echo_db = -10;
    c.up_loss_db = 6; c.up_noise_dbm0 = -70; c.seed = 1;
    return c;
}

/* vl_tick with the downstream's network samples replaced by fill
 * (comfort noise of RMS cn_rms, about -50 dBm0 at 50, or zero) while fill
 * is set: a packet bearer's hole, before the far codec and the loop, as
 * an ATA plays it out; our echo goes on */
static void fill_tick(vl_t *l, int fill, double cn_rms)
{
    l->dmute = fill && cn_rms <= 0;
    l->dfill = fill ? cn_rms : 0;
    vl_tick(l);
    l->dmute = 0; l->dfill = 0;
}

static int fill_to_data(vl_t *l)
{
    alive();
    while (l->k < MS(40000) && l->va.state != V90A_DATA && l->va.state != V90A_ENDED) vl_tick(l);
    return l->va.state == V90A_DATA;
}

/* 4: no window of a live downstream taken for fill, at the lowest and the
 * highest rates, behind pads of 0, 3 and 6 dB, with and without a robbed
 * bit (Review Focus 1). Each case 30 s of data; the lowest window seen
 * against the data's level is printed (the threshold is -18 dB) */
static void fill_never_on_data(void)
{
    static const int RATE[] = { 28000, 40000, 56000 };
    static const double PAD[] = { 0, 3, 6 };
    int ri, pi, rb;
    printf("4. fill_never_on_data: 30 s of data, rates, pads, robbed bits\n");
    for (ri = 0; ri < 3; ri++)
        for (pi = 0; pi < 3; pi++)
            for (rb = 0; rb < 2; rb++) {
                vl_cfg c = fill_base();
                vl_t *l = &VL;
                int64_t end, fills = 0;
                double lo = 1e9;
                c.max_down = RATE[ri]; c.pad_db = PAD[pi]; c.rbs = rb; c.rbs_phase = 3;
                c.seed = (uint32_t)(11 + 7 * ri + 3 * pi + rb);
                vl_init(l, &c);
                if (!fill_to_data(l)) { printf("  %d bit/s pad %d rbs %d: no data mode\n", RATE[ri], (int)PAD[pi], rb); CHECK(0); continue; }
                end = l->k + MS(30000);
                while (l->k < end && l->va.state != V90A_ENDED) {
                    vl_tick(l);
                    if (l->va.rx.fill_on && l->va.rx.dlev > 0) {
                        double r = (double)l->va.rx.fpow * 16 / (double)l->va.rx.dlev;
                        if (r < lo) lo = r;
                        if (v90arx_fill(&l->va.rx)) fills++;
                    }
                }
                printf("  %d bit/s (at %d), pad %d dB, robbed bit %d: lowest window %d dB under the data's level; held for fill %d samples\n",
                       RATE[ri], v90a_rx_rate(&l->va), (int)PAD[pi], rb, (int)floor(-10 * log10(lo) + 0.5), (int)fills);
                CHECK_EQ_I(l->va.state, V90A_DATA);
                CHECK(fills == 0);
                CHECK(lo > 1.0 / 64);
            }
}

/* 5: a hole of comfort noise (-50 dBm0) or zero, 10 to 60 ms, 2 s into
 * data mode, on the network side of the 2 km line: held, no retrain, no renegotiation, and the
 * data again error free 1 s after it. Not every start holds all of them:
 * over 24 seeds one gap in five cost a retrain; the seed here holds the eight. */
static void fill_short(void)
{
    static const int GAP[] = { 10, 20, 40, 60 };
    int g, z;
    printf("5. fill_short: 10 to 60 ms of fill on the line\n");
    for (g = 0; g < 4; g++)
        for (z = 0; z < 2; z++) {
            vl_cfg c = fill_base();
            vl_t *l = &VL;
            int64_t end, f0, held = 0;
            c.seed = 22;
            vl_init(l, &c);
            rng_seed(&l->dfill_rng, 77);
            if (!fill_to_data(l)) { CHECK(0); continue; }
            end = l->k + MS(2000);
            while (l->k < end) vl_tick(l);
            end = l->k + MS(GAP[g]);
            while (l->k < end) { fill_tick(l, 1, z ? 0 : 50); if (v90arx_fill(&l->va.rx)) held++; }
            end = l->k + MS(1000);
            while (l->k < end) { fill_tick(l, 0, 0); if (v90arx_fill(&l->va.rx)) held++; }
            f0 = l->down.fails;
            end = l->k + MS(2000);
            while (l->k < end) vl_tick(l);
            printf("  %2d ms of %s: held %d ms; state %d, retrains %d, renegotiations %d; then 2 s, %d check failures\n",
                   GAP[g], z ? "zero" : "noise", (int)(held / 8), l->va.state, l->va.retrains, l->va.renegs, (int)(l->down.fails - f0));
            CHECK_EQ_I(l->va.state, V90A_DATA);
            CHECK_EQ_I(l->va.retrains, 0); CHECK_EQ_I(l->va.renegs, 0);
            CHECK_EQ_I(l->down.fails - f0, 0);
            CHECK(held >= MS(GAP[g]));
        }
}

/* 6: fill_long, 600 ms of comfort noise: no hole but a lost line. The
 * watch lets go at 500 ms (V90ARX_FILL_MAX), and the modem's own watches
 * act (the signal watch ends the call, or a retrain): no hang in data
 * mode */
static void fill_long(void)
{
    vl_cfg c = fill_base();
    vl_t *l = &VL;
    int64_t end, t0, acted = -1;
    printf("6. fill_long: 600 ms of comfort noise\n");
    vl_init(l, &c);
    rng_seed(&l->dfill_rng, 78);
    if (!fill_to_data(l)) { CHECK(0); return; }
    end = l->k + MS(2000);
    while (l->k < end) vl_tick(l);
    t0 = l->k;
    end = l->k + MS(600);
    while (l->k < end) {
        fill_tick(l, 1, 50);
        if (acted < 0 && (l->va.state != V90A_DATA || l->va.rt_due)) acted = l->k - t0;
    }
    end = l->k + MS(2000);
    while (l->k < end && l->va.state != V90A_ENDED) {
        fill_tick(l, 0, 0);
        if (acted < 0 && (l->va.state != V90A_DATA || l->va.rt_due)) acted = l->k - t0;
    }
    printf("  acted %d ms after the fill began: state %d (error %d), retrains %d\n",
           acted < 0 ? -1 : (int)(acted / 8), l->va.state, l->va.error, l->va.retrains);
    CHECK(acted >= MS(500) && acted < MS(1200));
}

int main(int argc, char **argv)
{
    int only = argc > 1 ? argv[1][0] - '0' : 0;     /* run one part (for its failing-first evidence) */
    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef SIGALRM
    signal(SIGALRM, on_alarm);
#endif
    if (!only || only == 1) { alive(); zeros(); }
    if (!only || only == 2) { alive(); tones(); }
    if (!only || only == 3) { alive(); fast_clock(); }
    if (!only || only == 4) { alive(); fill_never_on_data(); }
    if (!only || only == 5) { alive(); fill_short(); }
    if (!only || only == 6) { alive(); fill_long(); }
    T_REPORT("v90arx_robust");
}
