/* v90m_get_line and v90m_levels_t through the public API.
 *
 *   errors     NULL and a short size V90M_EINVAL; a fresh modem all V90M_NA;
 *              a cut size gets its prefix, a larger one zeros
 *   V.34       between two of ours: the coding both ends run, each end's rx
 *              the other's tx, carriers of V.34 Table 2, the probing's tones
 *              level on a flat line and NA where none is sent; with the
 *              caller's clock 100 ppm fast and slow, clock_ppm10 within
 *              5 ppm of it, and the carrier's offset under 0.5 Hz
 *   V.90       rx as V.34's upstream, tx NA; the probing there
 *   V.32bis    all NA
 *   levels     against v90m_spec_t on steady tones, the mean over windows,
 *              silence, nothing kept of the samples after it, stop */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

static int na(const v90m_coding *c)
{
    return c->carrier_hz10 == V90M_NA && c->trellis == V90M_NA && c->nonlinear == V90M_NA && c->shaping == V90M_NA
           && c->precoding == V90M_NA && c->preemph == V90M_NA;
}

static int same(const v90m_coding *a, const v90m_coding *b)
{
    return a->carrier_hz10 == b->carrier_hz10 && a->trellis == b->trellis && a->nonlinear == b->nonlinear
           && a->shaping == b->shaping && a->precoding == b->precoding;
}

static void print_coding(const char *w, const v90m_coding *c)
{
    printf("  %s: carrier %d.%d Hz, trellis %d, nonlinear %d, shaping %d, precoding %d, pre-emphasis %d\n", w,
           (int)c->carrier_hz10 / 10, (int)c->carrier_hz10 % 10, (int)c->trellis, (int)c->nonlinear, (int)c->shaping,
           (int)c->precoding, (int)c->preemph);
}

static void errors(void)
{
    v90m_cfg c; v90m_t *m; int err, k;
    v90m_line l;
    struct { v90m_line l; uint8_t more[16]; } big;
    v90m_cfg_default(&c);
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    memset(&l, 0xA5, sizeof l);
    CHECK_EQ_I(v90m_get_line(NULL, &l, sizeof l), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_line(m, NULL, sizeof l), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_line(m, &l, sizeof l.size - 1), V90M_EINVAL);
    CHECK_EQ_I(((const uint8_t *)&l)[0], 0xA5);
    CHECK_EQ_I(v90m_get_line(m, &l, sizeof l.size + 4), (int)sizeof l);
    CHECK_EQ_I(l.size, sizeof l.size + 4);
    CHECK_EQ_I(((const uint8_t *)&l)[sizeof l.size + 4], 0xA5);
    memset(&big, 0xA5, sizeof big);
    CHECK_EQ_I(v90m_get_line(m, &big.l, sizeof big), (int)sizeof l);
    for (k = 0; k < 16; k++) CHECK_EQ_I(big.more[k], 0);
    CHECK(na(&big.l.rx) && na(&big.l.tx));
    CHECK_EQ_I(big.l.probed, 0);
    CHECK_EQ_I(big.l.clock_ppm10, V90M_NA);
    CHECK_EQ_I(big.l.probe_dbm10[0], V90M_NA);
    v90m_destroy(m);
    printf("errors, sizes, a fresh modem: as described\n");
}

static void probe_flat(const v90m_line *l)
{
    int k, lo = 32767, hi = -32768;
    CHECK_EQ_I(l->probed, 1);
    for (k = 0; k < V90M_PROBE_TONES; k++) {
        int hz = 150 * (k + 1);
        if (hz == 900 || hz == 1200 || hz == 1800 || hz == 2400) {
            CHECK_EQ_I(l->probe_dbm10[k], V90M_NA); CHECK_EQ_I(l->probe_snr10[k], V90M_NA);
            continue;
        }
        if (l->probe_dbm10[k] < lo) lo = l->probe_dbm10[k];
        if (l->probe_dbm10[k] > hi) hi = l->probe_dbm10[k];
        CHECK(l->probe_snr10[k] >= 0 && l->probe_snr10[k] <= 600);
    }
    printf("  probe: tones from %d to %d (0.1 dBm0)\n", lo, hi);
    CHECK(hi - lo <= 10);
    CHECK(hi < 0 && lo > -400);
}

/* to data mode, then 4 s more */
static int call(cpair_t *p, unsigned mods, v90m_conn conn, double ppm, v90m_line *a, v90m_line *b)
{
    bearer_cfg bc;
    long to;
    int seen_na = 1, bad;
    bearer_cfg_clear(&bc);
    if (cp_init(p, mods, mods, conn, &bc)) return -1;
    if (ppm != 0) cp_set_ppm(p, ppm);
    while (p->t_data < 0 && p->k < 8000L * 40 && cp_step(p))
        if (p->k % 4000 == 0 && !p->a.s.moving && v90m_get_line(p->a.m, a, sizeof *a) > 0 && !na(&a->rx)) seen_na = 0;
    CHECK(seen_na);
    for (to = p->k + 32000; p->t_data >= 0 && p->k < to; ) if (!cp_step(p)) break;
    bad = v90m_get_line(p->a.m, a, sizeof *a) != (int)sizeof *a || v90m_get_line(p->b.m, b, sizeof *b) != (int)sizeof *b;
    CHECK(p->t_data >= 0 && !bad);
    return p->t_data >= 0 && !bad ? 0 : -1;
}

static cpair_t P;

static void v34(double ppm)
{
    v90m_line a, b;
    v90m_status st;
    double car;
    printf("V.34, the caller's clock %+.0f ppm\n", ppm);
    if (call(&P, V90M_MOD_V34, V90M_CONN_V34, ppm, &a, &b)) { cp_free(&P); return; }
    print_coding("rx", &a.rx); print_coding("tx", &a.tx);
    printf("  power reduction %d dB, clock %d (0.1 ppm), carrier offset %d (0.01 Hz); the caller's: clock %d, offset %d\n",
           (int)a.tx_pwr_red, (int)a.clock_ppm10, (int)a.carrier_hz100, (int)b.clock_ppm10, (int)b.carrier_hz100);
    CHECK(same(&a.rx, &b.tx)); CHECK(same(&a.tx, &b.rx));
    CHECK(a.rx.trellis == 16 && a.tx.trellis == 16);
    CHECK_EQ_I(a.rx.nonlinear, 0); CHECK_EQ_I(a.rx.shaping, 0); CHECK_EQ_I(a.rx.precoding, 0);
    v90m_get_status(P.a.m, &st, sizeof st);
    car = a.rx.carrier_hz10 / 10.0 / (st.rx_sym_rate == 3429 ? 24000.0 / 7 : st.rx_sym_rate);
    CHECK(car > 0.49 && car < 0.76);
    if (st.rx_sym_rate == 3429) CHECK_EQ_I(a.rx.carrier_hz10, 19592);
    CHECK(fabs(a.clock_ppm10 / 10.0 - ppm) < 5);
    CHECK(fabs(b.clock_ppm10 / 10.0 + ppm) < 5);
    CHECK(a.carrier_hz100 > -50 && a.carrier_hz100 < 50);
    CHECK_EQ_I(b.probed, 0);
    probe_flat(&a);
    cp_free(&P);
}

static void v90(void)
{
    v90m_line a, b;
    v90m_phase2_t p2;
    printf("V.90\n");
    if (call(&P, V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, 0, &a, &b)) { cp_free(&P); return; }
    print_coding("rx", &a.rx);
    CHECK_EQ_I(a.rx.trellis, 16); CHECK(na(&a.tx)); CHECK_EQ_I(a.tx_pwr_red, V90M_NA);
    CHECK(v90m_get_phase2(P.a.m, &p2, sizeof p2) > 0);
    CHECK_EQ_I(a.rx.preemph, p2.up_preemph);
    CHECK(na(&b.rx) && na(&b.tx));
    probe_flat(&a);
    cp_free(&P);
}

static void v32(void)
{
    v90m_line a, b;
    printf("V.32bis\n");
    if (call(&P, V90M_MOD_V32BIS, V90M_CONN_V32BIS, 0, &a, &b) == 0) {
        CHECK(na(&a.rx) && na(&a.tx) && a.probed == 0 && a.clock_ppm10 == V90M_NA && a.carrier_hz100 == V90M_NA);
        printf("  nothing\n");
    }
    cp_free(&P);
}

static v90m_levels_t L;
static v90m_spec_t S;

static int cleared(void)
{
    int k, z = 1;
    for (k = 0; k < 256; k++) z &= L.win[k] == 0 && L.work[k] == 0;
    return z;
}

static void levels(void)
{
    static int16_t x[8000];
    int k, n, worst = 0, taken;
    for (n = 0; n < 8000; n++)
        x[n] = (int16_t)(8000 * sin(2 * 3.14159265358979 * 1015.625 * n / 8000) + 300 * sin(2 * 3.14159265358979 * 2578.125 * n / 8000));
    v90m_levels_put(&L, x, 8000);
    CHECK_EQ_I(L.done, 0); CHECK_EQ_I(L.fill, 0);
    v90m_levels_start(&L, 8);
    for (n = taken = 0; n < 8000 && !L.done; n += 80) { v90m_levels_put(&L, x + n, 80); taken += 80; }
    CHECK_EQ_I(L.done, 1); CHECK_EQ_I(taken, 2080);         /* 8 x 256 = 2048 samples */
    CHECK(cleared());
    v90m_spec_init(&S);
    v90m_spec_put(&S, x, 8000);
    for (k = 0; k < V90M_SPEC_BANDS; k++) {
        int d = L.lvl[k] - S.lvl[10][k];
        if (d < 0) d = -d;
        /* bands with a tone in them; the rest is rounding noise */
        if (S.lvl[10][k] > 100 && d > worst) worst = d;
    }
    printf("levels: 8 windows; the tones' bands %d and %d, within %d half dB of the spectrogram's\n", L.lvl[16], L.lvl[41], worst);
    CHECK(worst <= 1);
    CHECK(L.lvl[16] > 180 && L.lvl[41] > 120);
    memset(x, 0, sizeof x);
    v90m_levels_start(&L, 0);
    CHECK_EQ_I(L.done, 0); CHECK_EQ_I(L.slices, 1);
    v90m_levels_put(&L, x, 256);
    CHECK_EQ_I(L.done, 1);
    for (k = 0; k < V90M_SPEC_BANDS; k++) CHECK_EQ_I(L.lvl[k], 0);
    x[3] = 1000;
    for (n = 0; n < 8000; n++) x[n] = (int16_t)(n & 1 ? 32767 : -32768);     /* the loudest there is */
    v90m_levels_start(&L, 99);
    CHECK_EQ_I(L.slices, V90M_LEVELS_MAX);
    v90m_levels_put(&L, x, 4096);
    CHECK_EQ_I(L.done, 1); CHECK_EQ_I(L.lvl[63], 200); CHECK(L.lvl[10] < 60);
    v90m_levels_start(&L, 4);
    v90m_levels_put(&L, x, 300);
    v90m_levels_stop(&L);
    CHECK(cleared()); CHECK_EQ_I(L.done, 0);
    v90m_levels_put(&L, x, 8000);
    CHECK_EQ_I(L.done, 0);
    v90m_levels_start(NULL, 1); v90m_levels_put(NULL, x, 1); v90m_levels_stop(NULL);
}

int main(void)
{
    errors();
    levels();
    v34(0); v34(100); v34(-100);
    v90();
    v32();
    T_REPORT("test_line");
}
