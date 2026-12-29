/* modem/v34dx: the V.34 Phase 3 / Phase 4 / data engine, answer role against
 * call role, over a two-way path. Segment lengths and time limits of V.34
 * 11.3 and 11.4, the rates reached, bit errors in both directions, what the
 * far receiver may ask of our transmitter, rate renegotiation, cleardown,
 * and the conditions that must end in a retrain. */
#include "test.h"
#include "dxline.h"
#include "../sim/g711.h"
#include "../modem/v34ans.h"
#include "../modem/clock.h"
#include <inttypes.h>
#include "wctr.h"
#include "../modem/v34dxi.h"
#include "../modem/sup34.h"

typedef struct {
    v34dx_t a, c; bend_t ua, uc; dxline_t line;
    int16_t arx, crx;
    double erle_a, erle_c;              /* echo attenuation measured during J */
    double pw_a, pw_c; long pw_n;       /* transmit power, since the last sinks_reset() */
    long n; long data_a, data_c;        /* sample clock; when each side reached data mode */
} pair_t;
static pair_t P;

static void mkcfg(v34dx_cfg *a, v34dx_cfg *c, int sym_idx, int a_hi, int c_hi, const dxline_cfg *lc)
{
    memset(a, 0, sizeof *a); memset(c, 0, sizeof *c);
    a->answer = 1; c->answer = 0;
    a->sym_rate = c->sym_rate = v34_symbol_rate(sym_idx);
    v34_carrier(sym_idx, a_hi, &a->tx_car_num, &a->tx_car_den);
    c->rx_car_num = a->tx_car_num; c->rx_car_den = a->tx_car_den;
    v34_carrier(sym_idx, c_hi, &c->tx_car_num, &c->tx_car_den);
    a->rx_car_num = c->tx_car_num; a->rx_car_den = c->tx_car_den;
    a->level = c->level = 3000;
    a->rtd = c->rtd = lc->d_ca + lc->d_ac;
    a->echo_delay = lc->echo_a_delay; c->echo_delay = 0;
    a->lead = 456;
    a->peer_1664 = c->peer_1664 = 1;
    a->getbit = c->getbit = bend_get; a->putbit = c->putbit = bend_put;
    a->user = &P.ua; c->user = &P.uc;
}

static void pair_init(const v34dx_cfg *a, const v34dx_cfg *c, const dxline_cfg *lc)
{
    memset(&P, 0, sizeof P);
    bend_init(&P.ua, &P.a, 0x1234567, 0x7654321); bend_init(&P.uc, &P.c, 0x7654321, 0x1234567);
    dxline_init(&P.line, lc);
    CHECK_EQ_I(v34dx_init(&P.a, a), 0);
    CHECK_EQ_I(v34dx_init(&P.c, c), 0);
    P.data_a = P.data_c = -1;
}

/* a short B1 (0.8.16): an end's B1 of its data start number `start` is ones
 * for `ones` mapping frames, then other bits (not its user data) to the end
 * of that data frame; frame and superframe timing as for a full B1 (a
 * D-Modem build of 2026-11: 10 of 15, then V.42 idle). ones 0: off */
typedef struct { bend_t *e; v34dx_t *dx; int ones, start, tail; uint32_t s; } shortb1_t;
static shortb1_t SB_A = { &P.ua, &P.a, 0, 0, 0, 0 }, SB_C = { &P.uc, &P.c, 0, 0, 0, 0 };
static int sb_get(void *u)
{
    shortb1_t *b = (shortb1_t *)u;
    if (b->tail && b->dx->vtx.mf < b->ones) b->tail = 0;     /* that data frame is over */
    if (b->tail) { b->s = b->s * 1103515245u + 12345u; return (int)((b->s >> 16) & 1); }
    return bend_get(b->e);
}
static void sb_put(void *u, int bit) { bend_put(((shortb1_t *)u)->e, bit); }
static void sb_step(shortb1_t *b)
{
    v34_tx_t *t = &b->dx->vtx;
    if (b->ones && b->dx->txsig == DXS_DATA && b->dx->tx_starts == b->start && t->b1 && t->pos >= 8 && t->mf >= b->ones) {
        t->b1 = 0; b->tail = 1;
    }
}
/* the next pair_init's ends, their user data through SB_A / SB_C: the
 * answer modem's data start number start_a with a B1 of ones_a frames,
 * the call modem's start_c with ones_c (0: full) */
static void sb_cfg(v34dx_cfg *a, v34dx_cfg *c, int ones_a, int start_a, int ones_c, int start_c)
{
    a->getbit = c->getbit = sb_get; a->putbit = c->putbit = sb_put;
    a->user = &SB_A; c->user = &SB_C;
    SB_A.ones = ones_a; SB_A.start = start_a; SB_C.ones = ones_c; SB_C.start = start_c;
    SB_A.tail = SB_C.tail = 0; SB_A.s = 0xB1A; SB_C.s = 0xB1C;
}

static void pair_run(long samples)
{
    long i;
    for (i = 0; i < samples; i++) {
        sb_step(&SB_A); sb_step(&SB_C);
        int16_t atx = v34dx_tick(&P.a, P.arx), ctx = v34dx_tick(&P.c, P.crx);
        dxline_step(&P.line, atx, ctx, &P.arx, &P.crx);
        P.n++; P.pw_a += (double)atx * atx; P.pw_c += (double)ctx * ctx; P.pw_n++;
        if (P.a.state == DX_P3_J && P.a.t == 200) P.erle_a = 10 * log10((P.a.pw_in + 1.0) / (P.a.pw_res + 1.0));
        if (P.c.state == DX_P3_J && P.c.t == 200) P.erle_c = 10 * log10((P.c.pw_in + 1.0) / (P.c.pw_res + 1.0));
        if (P.data_a < 0 && P.a.state == DX_DATA) P.data_a = P.n;
        if (P.data_c < 0 && P.c.state == DX_DATA) P.data_c = P.n;
    }
}

/* run until both are in data mode (1), or one has stopped / time is up (0) */
static int pair_to_data(int max_ms)
{
    long end = P.n + 8L * max_ms;
    while (P.n < end) {
        pair_run(8);
        if (P.a.state == DX_DATA && P.c.state == DX_DATA) return 1;
        if (P.a.state >= DX_RETRAIN || P.c.state >= DX_RETRAIN) return 0;
    }
    return 0;
}

static void sinks_reset(void) { P.ua.sink.n = P.ua.sink.errs = P.uc.sink.n = P.uc.sink.errs = 0; P.pw_a = P.pw_c = 0; P.pw_n = 0; }

/* counter words (test/wctr.h) each way: what an end sends, what it receives */
typedef struct { wctr_t out, in; } wend_t;
static wend_t WA, WC;
static int w_get(void *u) { return wctr_get(&((wend_t *)u)->out); }
static void w_put(void *u, int bit) { wctr_put(&((wend_t *)u)->in, bit); }

static const dxline_cfg CLEAN = { 20, 24, 0.5, 0.5, 0.3, 0.3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

/* one end's user data as bits counted: sent, received, received wrong */
typedef struct { bsrc_t out, ref; long sent, got, bad; } cend_t;
static cend_t CE[2];
static int c_get(void *u) { cend_t *e = (cend_t *)u; e->sent++; return bsrc_bit(&e->out); }
static void c_put(void *u, int bit) { cend_t *e = (cend_t *)u; e->got++; if (bsrc_bit(&e->ref) != bit) e->bad++; }

/* a rate renegotiation begun after each of `places` mapping frames of one
 * data mode at 3429 symbols/s, through G.711: every bit sent before S is received,
 * wherever S falls on the symbol clock and whatever data it follows */
static void s_places(int law, int from, int places)
{
    static pair_t keep;
    static cend_t kc[2];
    v34dx_cfg a, c;
    v34dx_t *t = from ? &P.c : &P.a, *r = from ? &P.a : &P.c;
    int16_t at[24], ct[24];
    int i, k, pos = 0, lost = 0, bad = 0;

    mkcfg(&a, &c, 5, 1, 1, &CLEAN);
    a.rtd = c.rtd = 48;
    a.getbit = c.getbit = c_get; a.putbit = c.putbit = c_put; a.user = &CE[0]; c.user = &CE[1];
    pair_init(&a, &c, &CLEAN);
    memset(CE, 0, sizeof CE); memset(at, 0, sizeof at); memset(ct, 0, sizeof ct);
    CE[0].out.s = CE[1].ref.s = 0x1234567; CE[1].out.s = CE[0].ref.s = 0x7654321;
#define S_STEP() do { int16_t ya = v34dx_tick(&P.a, ct[pos]), yc = v34dx_tick(&P.c, at[pos]); \
        at[pos] = (int16_t)(law ? alaw_to_linear(linear_to_alaw(ya)) : ulaw_to_linear(linear_to_ulaw(ya))); \
        ct[pos] = (int16_t)(law ? alaw_to_linear(linear_to_alaw(yc)) : ulaw_to_linear(linear_to_ulaw(yc))); \
        pos = (pos + 1) % 24; } while (0)
    for (k = 0; k < 8 * 8000 && (P.a.state != DX_DATA || P.c.state != DX_DATA); k++) S_STEP();
    CHECK(P.a.state == DX_DATA && P.c.state == DX_DATA);
    for (k = 0; k < 4000; k++) S_STEP();
    for (i = 0; i < places; i++) {
        int16_t ka[24], kt[24]; int kp;
        long sent, bad0 = CE[!from].bad;
        while (t->vtx.pos < 8) S_STEP();
        while (t->vtx.pos >= 8) S_STEP();
        keep = P; memcpy(kc, CE, sizeof kc); memcpy(ka, at, sizeof ka); memcpy(kt, ct, sizeof kt); kp = pos;
        CHECK_EQ_I(v34dx_renegotiate(t, 0), 0);
        for (k = 0; k < 100 && t->tx_next; k++) S_STEP();
        sent = CE[from].sent;
        for (k = 0; k < 800; k++) S_STEP();         /* S, S-bar and the way there: some 50 ms */
        CHECK_EQ_I(r->in_reneg, 1);
        lost += CE[!from].got != sent; bad += CE[!from].bad != bad0;
        P = keep; memcpy(CE, kc, sizeof kc); memcpy(at, ka, sizeof ka); memcpy(ct, kt, sizeof kt); pos = kp;
    }
#undef S_STEP
    printf("  %s-law, renegotiation begun by the %s modem after %d mapping frames in turn: data missing in %d, wrong in %d\n",
           law ? "A" : "mu", from ? "call" : "answer", places, lost, bad);
    CHECK_EQ_I(lost, 0); CHECK_EQ_I(bad, 0);
}

static void report(const char *what)
{
    printf("  %-34s %d sym/s  A->C %5d bit/s %7ld bits %ld errors   C->A %5d bit/s %7ld bits %ld errors\n",
           what, P.a.cfg.sym_rate, P.a.tx_rate, P.uc.sink.n, P.uc.sink.errs, P.a.rx_rate, P.ua.sink.n, P.ua.sink.errs);
}

int main(void)
{
    v34dx_cfg a, c;
    dxline_cfg lc;
    int k;

    /* ---- clean line, each symbol rate, both carriers: lengths, limits, data ---- */
    for (k = 0; k < 6; k++) {
        static const int idx[3] = { 4, 3, 0 }, top[3] = { 31200, 28800, 21600 };
        int si = idx[k / 2], hi = k & 1, S = v34_symbol_rate(si);
        long t_sbar_c;
        mkcfg(&a, &c, si, hi, !hi, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        /* 11.3.1.2: S 128 T, S-bar 16 T, PP 288 T, TRN >= 512 T and (no MD) within 2000 ms */
        CHECK_EQ_I(P.a.tx_count[DXS_PP], 288); CHECK_EQ_I(P.c.tx_count[DXS_PP], 288);
        CHECK(P.a.tx_count[DXS_TRN] >= 512 && P.a.tx_count[DXS_TRN] * 1000L / S <= 2000);
        CHECK(P.c.tx_count[DXS_TRN] >= 512 && P.c.tx_count[DXS_TRN] * 1000L / S <= 2000);
        /* Phase 3 and Phase 4 each have one S / S-bar from the answer modem; the call modem has one */
        CHECK_EQ_I(P.a.tx_count[DXS_S], 2 * 128); CHECK_EQ_I(P.a.tx_count[DXS_SBAR], 2 * 16);
        CHECK_EQ_I(P.c.tx_count[DXS_S], 128); CHECK_EQ_I(P.c.tx_count[DXS_SBAR], 16);
        /* J in whole repetitions; one J' from the call modem, none from the answer modem */
        CHECK_EQ_I(P.a.tx_count[DXS_J] % 8, 0); CHECK_EQ_I(P.c.tx_count[DXS_J] % 8, 0);
        CHECK_EQ_I(P.c.tx_count[DXS_JP], 8); CHECK_EQ_I(P.a.tx_count[DXS_JP], 0);
        CHECK_EQ_I(P.a.got_jp, 1);
        /* 11.3.2.2.1: the caller's S / S-bar within 600 ms + a round trip of the start of our J
         * (the call modem may wait 500 ms; this one does not) */
        t_sbar_c = P.c.tx_first[DXS_PP];
        CHECK(clk_diff((uint32_t)t_sbar_c, P.a.tx_first[DXS_J]) < 8 * 600);
        /* 11.4.2.2.1: J' within 100 ms + a round trip of our S / S-bar transition */
        CHECK(clk_diff(P.a.t_jp, P.a.tx_first[DXS_TRN4]) < 8 * 100 + P.a.cfg.rtd + 8 * 20);
        /* 11.4.1.x.2: TRN of Phase 4 at least 512 T, at most 2000 ms */
        CHECK(P.a.tx_count[DXS_TRN4] >= 512 && P.a.tx_count[DXS_TRN4] * 1000L / S <= 2000);
        CHECK(P.c.tx_count[DXS_TRN4] >= 512 && P.c.tx_count[DXS_TRN4] * 1000L / S <= 2000);
        /* MP in whole sequences of 88 bits, E 20 bits, with four points */
        CHECK_EQ_I(P.a.tx_count[DXS_MP] % 44, 0); CHECK_EQ_I(P.c.tx_count[DXS_MP] % 44, 0);
        CHECK(P.a.mpa_sent >= 1 && P.c.mpa_sent >= 1);
        CHECK_EQ_I(P.a.tx_count[DXS_E], 10); CHECK_EQ_I(P.c.tx_count[DXS_E], 10);
        /* 11.4.2.x.2: E within 2500 ms of the start of Phase 4 */
        CHECK(P.data_a - (long)P.a.tx_first[DXS_S] < 8 * 2500 + 3 * P.a.cfg.rtd);
        /* the rates: the same at both ends, the top of Table 8 for this symbol rate */
        CHECK_EQ_I(P.a.tx_rate, P.c.rx_rate); CHECK_EQ_I(P.a.rx_rate, P.c.tx_rate);
        if (S == 2400) {
            /* the echo canceller learns less from the narrow TRN: the last step may be missing */
            CHECK(P.a.tx_rate >= 19200 && P.a.rx_rate >= 19200);
        } else {
            CHECK_EQ_I(P.a.tx_rate, top[k / 2]); CHECK_EQ_I(P.a.rx_rate, top[k / 2]);
        }
        CHECK(P.erle_a > (S == 2400 ? 27 : 45)); CHECK(P.erle_c > (S == 2400 ? 27 : 45));
        sinks_reset();
        pair_run(8000L * 4);
        CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.c.state, DX_DATA);
        CHECK(P.ua.sink.n > 3 * P.a.rx_rate); CHECK(P.uc.sink.n > 3 * P.a.tx_rate);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        printf("  data after %.2f s (Phase 3 + 4), SNR at MP: answer %.1f dB, call %.1f dB; echo down %.0f / %.0f dB\n",
               P.data_a / 8000.0, P.a.snr_db10 / 10.0, P.c.snr_db10 / 10.0, P.erle_a, P.erle_c);
        report(hi ? "clean, answer on the high carrier" : "clean, answer on the low carrier");
    }

    /* ---- noise: the rate follows the line, the data stays clean ---- */
    {
        static const int snr[5] = { 38, 32, 26, 20, 14 };
        int last = 99999;
        for (k = 0; k < 5; k++) {
            lc = CLEAN;
            lc.noise_a = lc.noise_c = 1500.0 / pow(10, snr[k] / 20.0);     /* the signal arrives at RMS 1500 */
            mkcfg(&a, &c, 4, 1, 0, &lc);
            pair_init(&a, &c, &lc);
            CHECK_EQ_I(pair_to_data(8000), 1);
            sinks_reset();
            pair_run(8000L * 8);
            CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.c.state, DX_DATA);
            CHECK(P.ua.sink.n > 7 * P.a.rx_rate); CHECK(P.uc.sink.n > 7 * P.a.tx_rate);
            CHECK(P.ua.sink.errs * 100000 <= P.ua.sink.n); CHECK(P.uc.sink.errs * 100000 <= P.uc.sink.n);
            CHECK(P.a.rx_rate <= last && P.a.rx_rate >= 2400 * (snr[k] - 12) * 4 / 9 - 2400);
            CHECK_EQ_I(P.a.rate_drops + P.c.rate_drops + P.a.n_reneg, 0);
            last = P.a.rx_rate;
            printf("  noise %d dB below the signal:", snr[k]); report("");
        }
    }

    /* ---- what a far receiver may ask of our transmitter ---- */
    for (k = 0; k < 9; k++) {
        static const char *name[9] = { "16-point TRN / MP / E", "32-state trellis", "64-state trellis", "non-linear encoder",
            "expanded shaping", "precoder (MP Type 1)", "pre-emphasis 7, 3 dB less power", "pre-emphasis 3, all of the above", "all asked of the caller too" };
        double ref_pw;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); sinks_reset(); pair_run(8000);
        ref_pw = P.pw_a / P.pw_n;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        if (k == 0 || k >= 7) c.ask_16pt = 1;
        if (k == 1) c.ask_trellis = 1;
        if (k == 2 || k >= 7) c.ask_trellis = 2;
        if (k == 3 || k >= 7) c.ask_nonlinear = 1;
        if (k == 4 || k >= 7) c.ask_shaping = 1;
        if (k == 5 || k >= 7) { c.ask_h[0][0] = 4096; c.ask_h[0][1] = -1638; c.ask_h[1][0] = -2048; c.ask_h[2][1] = 819; }
        if (k == 6) { a.tx_preemph = 7; a.tx_pwr_red = 3; }
        if (k >= 7) { a.tx_preemph = 3; a.tx_pwr_red = 1; }
        if (k == 8) {
            a.ask_16pt = 1; a.ask_trellis = 1; a.ask_nonlinear = 1; a.ask_shaping = 1;
            a.ask_h[0][0] = 3000; a.ask_h[1][1] = 1500; c.tx_preemph = 10; c.tx_pwr_red = 2;
        }
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        if (c.ask_16pt) {
            CHECK_EQ_I(P.a.tx_count[DXS_E], 5);
            CHECK_EQ_I(P.a.tx_count[DXS_MP] % (a.ask_h[0][0] ? 47 : 22), 0);    /* 88 or 188 bits, 4 a symbol */
        } else {
            CHECK_EQ_I(P.a.tx_count[DXS_E], 10);
        }
        CHECK_EQ_I(P.a.tpar.cfg.trellis, c.ask_trellis); CHECK_EQ_I(P.a.tpar.cfg.nonlinear, c.ask_nonlinear);
        CHECK_EQ_I(P.a.tpar.cfg.expanded, c.ask_shaping); CHECK_EQ_I(P.a.tpar.precode, c.ask_h[0][0] != 0);
        CHECK_EQ_I(P.a.tpar.cfg.h[0][1], c.ask_h[0][1]);
        CHECK_EQ_I(P.c.tpar.cfg.trellis, a.ask_trellis); CHECK_EQ_I(P.c.tpar.precode, a.ask_h[0][0] != 0);
        sinks_reset();
        pair_run(8000L * 4);
        CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.c.state, DX_DATA);
        CHECK(P.ua.sink.n > 3 * P.a.rx_rate); CHECK(P.uc.sink.n > 3 * P.a.tx_rate);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        CHECK(P.a.tx_rate >= 24000 && P.a.rx_rate >= 24000);
        /* transmit power: nominal, less the reduction asked, with the non-linear encoder too
         * (a real modem scales its encoded signal back and expects the same of us) */
        CHECK_NEAR(10 * log10(P.pw_a / P.pw_n / ref_pw), -a.tx_pwr_red, 0.3);
        report(name[k]);
    }

    /* ---- E14 (0.8.0; a field analysis of a Conexant CX93001-like caller):
     * our pair, each end asking the other for the low carrier, pre-emphasis
     * filter index 1, the minimum constellation (no expanded shaping), the
     * non-linear encoder and 16-point TRN / MP / E, all together, at every
     * symbol rate it does (2400, 3000, 3200). Our transmitter was checked against V.34: these are pins,
     * not fixes. Data both ways, no error, each end transmitting what was
     * asked ---- */
    for (k = 0; k < 6; k++) {
        if (k != 0 && k != 3 && k != 4) continue;
        mkcfg(&a, &c, k, 0, 0, &CLEAN);
        a.tx_preemph = c.tx_preemph = 1;
        a.ask_16pt = c.ask_16pt = 1;
        a.ask_nonlinear = c.ask_nonlinear = 1;
        a.ask_shaping = c.ask_shaping = 0;
        pair_init(&a, &c, &CLEAN);
        if (!pair_to_data(8000)) { printf("  E14 at %d baud: no data mode\n", a.sym_rate); CHECK(0); continue; }
        CHECK_EQ_I(P.a.tx_count[DXS_E], 5); CHECK_EQ_I(P.c.tx_count[DXS_E], 5);
        CHECK_EQ_I(P.a.tpar.cfg.nonlinear, 1); CHECK_EQ_I(P.c.tpar.cfg.nonlinear, 1);
        CHECK_EQ_I(P.a.tpar.cfg.expanded, 0); CHECK_EQ_I(P.c.tpar.cfg.expanded, 0);
        sinks_reset();
        pair_run(8000L * 4);
        CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.c.state, DX_DATA);
        CHECK(P.ua.sink.n > 3 * P.a.rx_rate); CHECK(P.uc.sink.n > 3 * P.a.tx_rate);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        report("E14: low carrier, filter 1, min. constellation, non-linear, 16-pt");
    }

    /* ---- our own path delayed by a driver and not known; a far echo a round trip late ---- */
    {
        lc = CLEAN; lc.echo_a_delay = 160;
        mkcfg(&a, &c, 4, 1, 0, &lc); a.echo_delay = -1;
        pair_init(&a, &c, &lc);
        CHECK_EQ_I(pair_to_data(8000), 1);
        CHECK(P.a.ecd.delay >= 148 && P.a.ecd.delay <= 161);
        CHECK(P.a.tx_count[DXS_TRN] * 1000L / 3200 <= 2000);
        sinks_reset(); pair_run(8000L * 4);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0); CHECK(P.a.rx_rate >= 28800);
        printf("  echo delay found: %d samples (true 160);", P.a.ecd.delay); report("");

        lc = CLEAN; lc.d_ca = 300; lc.d_ac = 340; lc.far_a = 0.15; lc.echo_a_delay = 40;
        mkcfg(&a, &c, 4, 1, 0, &lc); a.rtd = 640 + 5;     /* Phase 2 is a few samples out */
        pair_init(&a, &c, &lc);
        CHECK_EQ_I(pair_to_data(9000), 1);
        CHECK_EQ_I(P.a.far_on, 1); CHECK_EQ_I(P.c.far_on, 1);
        sinks_reset(); pair_run(8000L * 4);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0); CHECK(P.a.rx_rate >= 28800);
        printf("  far echo 80 ms late, 16 dB down: echo down %.0f dB;", P.erle_a); report("");
        CHECK(P.erle_a > 40);
    }

    /* ---- the answering side of a digital modem behind an ATA or a VoIP
     * gateway (ISP calls of 2026-11-23: a Cisco IOS FXS port's hybrid at
     * 302 ms, 19.5 dB down): no echo of its own, the far hybrid's a round
     * trip late, 20 dB down; our own path's delay not known, so Phase 2's
     * round trip still holds it (as answer.c gives it). The far canceller
     * sits on the echo; the upstream error below -30 dB. And a round trip
     * of 100 ms: inside the search, so the near canceller takes the echo
     * and the far one is off ---- */
    {
        static const int ms[3] = { 300, 400, 100 };
        for (k = 0; k < 3; k++) {
            int e, lag;
            double mse_db;
#ifdef TEST_SHORT
            if (k > 0) break;
#endif
            lc = CLEAN; lc.echo_a = 0; lc.d_ca = lc.d_ac = ms[k] * 4; lc.far_a = 0.124;
            e = lc.d_ca + lc.d_ac + 2;                  /* (the echo path's first tap) */
            mkcfg(&a, &c, 4, 1, 0, &lc); a.echo_delay = -1; a.rtd_has_io = 1; a.rtd = lc.d_ca + lc.d_ac + 3;
            pair_init(&a, &c, &lc);
            CHECK_EQ_I(pair_to_data(9000), 1);
            CHECK_EQ_I(P.a.far_on, ms[k] > 160);
            /* where the canceller's taps begin: the far one's, or the near one's */
            lag = P.a.ecd.delay + (P.a.far_on ? P.a.far_back : 0);
            sinks_reset(); pair_run(8000L * 4);
            mse_db = 10 * log10((P.a.up.rx.mse + 1e-9) / 65536.0);
            /* (A->C: the calling side has no far echo, and its far canceller must not learn
             * one: 28800 at 300 ms, 12000 at 400 when it trained before its reference was
             * all TRN) */
            printf("  far echo %d ms, 20 dB down, nothing near: canceller from %d (the echo at %d), echo down %.0f dB,"
                   " upstream error %.1f dB;", ms[k], lag, e, P.erle_a, mse_db); report("");
            CHECK(lag >= e - 30 && lag <= e);
            CHECK(mse_db < -30);
            CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0); CHECK(P.a.rx_rate >= 28800);
            CHECK_EQ_I(P.c.rx_rate, 31200);
        }
    }

    /* ---- ceilings, symmetric and asymmetric rates (MP bits 20:27, 50) ---- */
    {
        mkcfg(&a, &c, 4, 1, 0, &CLEAN); c.max_rx_rate = 19200; a.max_rx_rate = 26400;
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        CHECK_EQ_I(P.a.tx_rate, 19200); CHECK_EQ_I(P.a.rx_rate, 26400);
        CHECK_EQ_I(P.c.tx_rate, 26400); CHECK_EQ_I(P.c.rx_rate, 19200);
        sinks_reset(); pair_run(8000L * 2);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        report("asymmetric: ceilings 19200 / 26400");
        mkcfg(&a, &c, 4, 1, 0, &CLEAN); c.max_rx_rate = 19200; a.max_rx_rate = 26400; c.symmetric = 1;
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        CHECK_EQ_I(P.a.tx_rate, 19200); CHECK_EQ_I(P.a.rx_rate, 19200);
        mkcfg(&a, &c, 4, 1, 0, &CLEAN); a.max_tx_rate = 9600; a.peer_1664 = c.peer_1664 = 0;
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        CHECK_EQ_I(P.a.tx_rate, 9600); CHECK_EQ_I(P.a.rx_rate, 28800);    /* no 1664-point constellations: 28800 at most */
    }

    /* ---- rate renegotiation (11.6) ---- */
    for (k = 0; k < 3; k++) {
        long t0, s0 = 0;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000);
        if (k == 1) { CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0); (void)v34dx_renegotiate(&P.a, 0); s0 = P.c.tx_count[DXS_S]; }
        else        { CHECK_EQ_I(v34dx_renegotiate(&P.a, k == 2 ? 14400 : 0), 0); s0 = P.a.tx_count[DXS_S]; }
        (void)s0;
        t0 = P.n;
        pair_run(80);
        CHECK(P.a.state != DX_DATA);
        CHECK_EQ_I(pair_to_data(3000), 1);
        CHECK_EQ_I(P.a.n_reneg, 1); CHECK_EQ_I(P.c.n_reneg, 1);
        CHECK_EQ_I(P.a.tx_count[DXS_S], 3 * 128); CHECK_EQ_I(P.c.tx_count[DXS_S], 2 * 128);
        CHECK_EQ_I(P.a.tx_count[DXS_SBAR], 3 * 16); CHECK_EQ_I(P.c.tx_count[DXS_SBAR], 2 * 16);
        CHECK(P.n - t0 < 8 * 1000);
        CHECK_EQ_I(P.a.rx_rate, k == 2 ? 14400 : 31200); CHECK_EQ_I(P.a.tx_rate, 31200);
        CHECK_EQ_I(P.c.tx_rate, P.a.rx_rate);
        sinks_reset(); pair_run(8000L * 3);
        CHECK(P.ua.sink.n > 2 * P.a.rx_rate); CHECK(P.uc.sink.n > 2 * P.a.tx_rate);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        printf("  renegotiation took %ld ms;", (P.n - 8000L * 3 - t0) / 8);
        report(k == 0 ? "begun by the answer modem" : k == 1 ? "begun by both at once" : "answer modem, new ceiling 14400");
    }
    /* ---- the data whole across a rate renegotiation (11.6), begun by either
     * end: counter words each way. Each transmitter sends its mapping frame
     * under way whole before its S; each receiver delivers the frames its
     * decoder still held at the far S (v34_rx_flush_before): nothing lost,
     * repeated or wrong ---- */
    for (k = 0; k < 2; k++) {
        static const char *const who[2] = { "the answer modem", "the call modem" };
        wend_t *rx[2] = { &WC, &WA };   /* A -> C, C -> A */
        int64_t w0[2], l0[2], b0[2], g0[2], frame[2];
        int d;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        a.getbit = c.getbit = w_get; a.putbit = c.putbit = w_put; a.user = &WA; c.user = &WC;
        memset(&WA, 0, sizeof WA); memset(&WC, 0, sizeof WC);
        WA.out.gen = 0x5a00; WC.out.gen = 0x2c00;
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000);
        frame[0] = (int64_t)P.a.tx_rate * 8 / P.a.cfg.sym_rate; frame[1] = (int64_t)P.a.rx_rate * 8 / P.a.cfg.sym_rate;
        for (d = 0; d < 2; d++) {
            w0[d] = rx[d]->in.words; l0[d] = rx[d]->in.lost; b0[d] = rx[d]->in.breaks; g0[d] = rx[d]->in.gap_bits;
        }
        CHECK_EQ_I(v34dx_renegotiate(k ? &P.c : &P.a, 0), 0);
        pair_run(80);
        CHECK_EQ_I(pair_to_data(3000), 1);
        CHECK_EQ_I(P.a.n_reneg, 1); CHECK_EQ_I(P.c.n_reneg, 1);
        pair_run(8000L * 2);
        printf("  renegotiation begun by %s, counter words:\n", who[k]);
        for (d = 0; d < 2; d++) {
            const wctr_t *w = &rx[d]->in;
            int64_t gap = w->gap_bits - g0[d];
            printf("    %s words before %" PRId64 ", after %" PRId64 ", lost %" PRId64 ", again %" PRId64 "; breaks %" PRId64
                   " (%" PRId64 " bits missing, the mapping frame %" PRId64 ")\n", d ? "C->A" : "A->C", w0[d], w->words - w0[d],
                   w->lost - l0[d], w->again, w->breaks - b0[d], gap, frame[d]);
            CHECK(w0[d] > 1000); CHECK(w->words - w0[d] > 1000);
            CHECK_EQ_I(w->again, 0);
            CHECK_EQ_I(w->breaks - b0[d], 0);
            CHECK_EQ_I(gap, 0);
            CHECK_EQ_I(w->lost - l0[d], 0);
            CHECK_EQ_I(w->locked, 1);
        }
    }
    s_places(0, 0, 500); s_places(0, 1, 500); s_places(1, 0, 500); s_places(1, 1, 500);
    {
        /* A renegotiation whose MP is Type 0 (a Conexant CX93001 does that) leaves the
         * precoding coefficients of the first MP in force (10.1.3.9). */
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        c.ask_h[0][0] = 4096; c.ask_h[0][1] = -1638; c.ask_h[1][0] = -2048; c.ask_h[2][1] = 819; c.reneg_type0 = 1;
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000);
        CHECK_EQ_I(P.a.tpar.cfg.h[0][1], -1638);
        CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
        pair_run(80);
        CHECK_EQ_I(pair_to_data(3000), 1);
        CHECK_EQ_I(P.c.n_reneg, 1); CHECK_EQ_I(P.a.far_mp.type, 0);
        CHECK_EQ_I(P.a.tpar.cfg.h[0][0], 4096); CHECK_EQ_I(P.a.tpar.cfg.h[0][1], -1638); CHECK_EQ_I(P.a.tpar.cfg.h[2][1], 819);
        sinks_reset(); pair_run(8000L * 3);
        CHECK(P.uc.sink.n > 2 * P.a.tx_rate);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        report("renegotiation with a Type 0 MP: precoder kept");
    }
    {
        /* the line gets worse in the middle of the call: the answer modem lowers its receive rate */
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000);
        CHECK_EQ_I(P.a.rx_rate, 31200);
        P.line.c.noise_a = 1500.0 / pow(10, 27 / 20.0);
        pair_run(8000L * 4);
        CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.c.state, DX_DATA);
        CHECK(P.a.rate_drops >= 1); CHECK(P.a.n_reneg >= 1);
        CHECK(P.a.rx_rate <= 24000 && P.a.rx_rate >= 14400); CHECK_EQ_I(P.a.tx_rate, 31200);
        sinks_reset(); pair_run(8000L * 4);
        CHECK_EQ_I(P.a.state, DX_DATA);
        CHECK(P.ua.sink.errs * 100000 <= P.ua.sink.n); CHECK_EQ_I(P.uc.sink.errs, 0);
        printf("  noise rises to -27 dB in data mode: %d renegotiation(s) of our own;", P.a.rate_drops); report("");
    }
    /* ---- up_after_drop (0.8.0, audit §6): the line at 36 dB, 26 dB for
     * 5 s (our receiver's error drops the rate), then 36 dB again: within
     * 20 s of the recovery we renegotiate back up, to the rate of before
     * or one step under it. Each end's receiver in turn ---- */
    for (k = 0; k < 2; k++) {
        v34dx_t *me = k ? &P.c : &P.a;
        double *nz;
        int before, low;
        long t_rec, t_up = -1;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        nz = k ? &P.line.c.noise_c : &P.line.c.noise_a;
        *nz = 1500.0 / pow(10, 36 / 20.0);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000L * 2);
        before = me->rx_rate;
        *nz = 1500.0 / pow(10, 26 / 20.0);
        pair_run(8000L * 5);
        low = me->rx_rate;
        *nz = 1500.0 / pow(10, 36 / 20.0);
        t_rec = P.n;
        while (P.n < t_rec + 8000L * 25) {
            pair_run(80);
            if (t_up < 0 && me->rx_rate >= before - 2400 && me->rx_rate > low && me->state == DX_DATA) t_up = P.n;
        }
        sinks_reset(); pair_run(8000L * 2);
        printf("  up_after_drop, the %s hearing: %d bit/s, at 26 dB %d (drops %d), back at %d bit/s %.1f s after the line"
               " recovered; renegotiations %d\n", k ? "caller" : "answerer", before, low, me->rate_drops, me->rx_rate,
               t_up < 0 ? -1.0 : (t_up - t_rec) / 8000.0, me->n_reneg);
        /* back to the rate of before, or one step under it: data mode's own
         * measure of the line can sit a dB under Phase 4's (4-point TRN) */
        CHECK(low < before); CHECK(me->rx_rate >= before - 2400 && me->rx_rate > low);
        CHECK(t_up >= 0 && t_up - t_rec <= 8000L * 20);
        CHECK_EQ_I(me->state, DX_DATA);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
    }
    /* ---- edge_no_flap (Review Focus 3): after a drop, the answerer's line
     * 0.5 dB above where the up-step to its old rate is taken (31200 at
     * 3200 baud), wandering +-1 dB (a 40 s period), for
     * 300 s: at most 2 up-steps. (The line stays above where it drops, so
     * this cannot flap: it checks the up-step's side alone; burst_flap
     * below crosses both) ---- */
    {
        double edge = (V34DX_SNR0_DB10 - V34DX_RAISE_DB10) / 10.0 + 3.0 * 31200 / 3200;
        int ups = 0, last_rate;
        long end;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        P.line.c.noise_a = 0;           /* 31200 */
        CHECK_EQ_I(pair_to_data(8000), 1);
        /* one drop first, so that up-steps may follow */
        P.line.c.noise_a = 1500.0 / pow(10, 24 / 20.0);
        pair_run(8000L * 4);
        last_rate = P.a.rx_rate;
        end = P.n + 8000L * 300;
        while (P.n < end) {
            double snr = edge + 0.5 + sin(6.283185307179586 * (double)P.n / (8000.0 * 40));
            P.line.c.noise_a = 1500.0 / pow(10, snr / 20.0);
            pair_run(80);
            if (P.a.state == DX_DATA && P.a.rx_rate > last_rate) ups++;
            if (P.a.state == DX_DATA) last_rate = P.a.rx_rate;
        }
        printf("  edge_no_flap: the up-step to 31200 at %.2f dB; 300 s at %.2f +- 1 dB: %d up-step(s), %d drops, grace %d s, %d bit/s\n",
               edge, edge + 0.5, ups, P.a.rate_drops, P.a.up_grace, P.a.rx_rate);
        CHECK(ups <= 2);
    }
    /* ---- burst_flap (line E review I3): the answerer's line 0.5 dB above
     * the up-step's threshold for 31200 with a 3 s burst at 20 dB (under
     * where it drops) every 12 s, for 300 s. A drop that follows an up-step
     * lengthens the wait for the next one, and all through that wait the
     * line has to be good, which here it never is: at most 8 up-steps, and
     * at most 14 renegotiations of ours (measured: 1 and 3, against 25
     * bursts) ---- */
    {
        double good = (V34DX_SNR0_DB10 - V34DX_RAISE_DB10) / 10.0 + 3.0 * 31200 / 3200 + 0.5;
        int ups = 0, last_rate, max_grace = 0, bursts = 0;
        long end, t0;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        last_rate = P.a.rx_rate;
        t0 = P.n; end = P.n + 8000L * 300;
        while (P.n < end) {
            long ms = (P.n - t0) / 8;
            int burst = ms % 12000 < 3000;
            if (ms % 12000 == 0 && P.n - t0 == ms * 8) bursts++;
            P.line.c.noise_a = 1500.0 / pow(10, (burst ? 20 : good) / 20.0);
            pair_run(80);
            if (P.a.state == DX_DATA && P.a.rx_rate > last_rate) ups++;
            if (P.a.state == DX_DATA) last_rate = P.a.rx_rate;
            if (P.a.up_grace > max_grace) max_grace = P.a.up_grace;
        }
        printf("  burst_flap: 300 s, a 3 s burst at 20 dB every 12 s (%d): %d drops, %d up-steps, grace %d s (most %d),"
               " our renegotiations %d (all %d), state %d\n", bursts, P.a.rate_drops, ups, P.a.up_grace, max_grace,
               P.a.rate_drops + ups, P.a.n_reneg, (int)P.a.state);
        CHECK_EQ_I(P.a.state, DX_DATA);
        CHECK(max_grace >= SUP_NEXT_GRACE(0));
        CHECK(ups <= 8);
        CHECK(P.a.rate_drops + ups <= 14);
    }
    /* ---- swing: the answerer's SNR 30 dB, up and down by 6 dB once a
     * minute, for 600 s. The higher rate holds for the better half of each
     * minute only: after the first tries the call stays at a rate it can
     * keep (measured: 13 renegotiations; 52 where 5 s of good error are
     * enough for each up-step) ---- */
    {
        int ups = 0, last_rate;
        long end, t0;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        last_rate = P.a.rx_rate;
        t0 = P.n; end = P.n + 8000L * 600;
        while (P.n < end) {
            P.line.c.noise_a = 1500.0 / pow(10, (30 + 6 * sin(6.283185307179586 * (double)(P.n - t0) / (8000.0 * 60))) / 20.0);
            pair_run(80);
            if (P.a.state == DX_DATA && P.a.rx_rate > last_rate) ups++;
            if (P.a.state == DX_DATA) last_rate = P.a.rx_rate;
        }
        printf("  swing: 600 s at 30 +- 6 dB, once a minute: %d drops, %d up-steps, our renegotiations %d, %d bit/s, state %d\n",
               P.a.rate_drops, ups, P.a.n_reneg, P.a.rx_rate, (int)P.a.state);
        CHECK_EQ_I(P.a.state, DX_DATA);
        CHECK(P.a.n_reneg <= 20);
        CHECK(P.a.rx_rate >= 14400);
    }
    /* ---- the far modem renegotiates (to lower our transmit, as an Agere
     * caller behind a FRITZ!Box did, 2026-11-28) just as our receiver's line
     * gets worse: our MP's receive ceiling is what the renegotiation's own
     * training shows, not what Phase 4 found (the caller sent B1 at our old
     * 31200, which nothing could decode at 28 dB, and we hung up) ---- */
    {
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000);
        CHECK_EQ_I(P.a.rx_rate, 31200); CHECK_EQ_I(P.a.tx_rate, 31200);
        CHECK_EQ_I(v34dx_renegotiate(&P.c, 26400), 0);
        P.line.c.noise_a = 1500.0 / pow(10, 28 / 20.0);
        CHECK_EQ_I(pair_to_data(4000), 1);
        CHECK_EQ_I(P.a.n_reneg, 1); CHECK_EQ_I(P.c.n_reneg, 1); CHECK_EQ_I(P.a.rate_drops, 0);
        CHECK_EQ_I(P.a.tx_rate, 26400);
        CHECK(P.a.rx_rate <= 24000 && P.a.rx_rate >= 14400); CHECK_EQ_I(P.c.tx_rate, P.a.rx_rate);
        sinks_reset(); pair_run(8000L * 3);
        CHECK_EQ_I(P.a.state, DX_DATA);
        CHECK(P.ua.sink.n > 2 * P.a.rx_rate); CHECK(P.ua.sink.errs * 100000 <= P.ua.sink.n);
        CHECK_EQ_I(P.uc.sink.errs, 0);
        report("caller's renegotiation, line at 28 dB");
        /* the line gets worse once the MPs are agreed: B1 comes at a rate
         * that can no longer be received. That is a retrain, ours (our
         * receiver's errors), not the end of the call */
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(8000);
        CHECK_EQ_I(v34dx_renegotiate(&P.c, 26400), 0);
        while (P.n < 8000L * 30 && !(P.a.state == DX_P4_E && P.a.in_reneg)) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_P4_E);
        P.line.c.noise_a = 1500.0 / pow(10, 20 / 20.0);
        while (P.n < 8000L * 34 && P.a.state == DX_P4_E) pair_run(8);
        printf("  the line at 20 dB once the renegotiation's MPs are agreed: state %d, error %d, retrain_ours %d\n",
               (int)P.a.state, P.a.error, P.a.retrain_ours);
        CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, WHY_RX_ERRORS);
        /* where it stopped (v90m_get_data_end): E and B1 of the far end's renegotiation */
        CHECK(P.a.stop_note & DX_STOPPED); CHECK_EQ_I(P.a.stop_note & 0xFF, DX_P4_E);
        CHECK(P.a.stop_note & DX_NOTE_FAR); CHECK(!(P.a.stop_note & DX_STOPPED_RX));
        CHECK_EQ_I(P.c.stop_note & DX_NOTE_FAR, 0);    /* the caller's own, at the caller */
    }

    /* ---- the rate after the far end's retrain: the data heard worse than
     * the 4-point signals of training (a caller's log: 21600 from TRN,
     * given up a second later, each time, on a line that held 19200).
     * dn: the data's SNR; the first start-up trains at t0 dB, the later ones
     * at 31 (21600). Up to 0.10.5 each was at 21600 again ---- */
    {
        static const struct { const char *what; double t0, dn, dn2; int first, least, most; } rt[] = {
            { "no drop before it", 28, 23.8, 23.8, 21600, 21600, 21600 },
            { "after a drop",      31, 23.8, 23.8, 24000, 19200, 19200 },
            { "a clean line",      31, 31,   31,   24000, 24000, 24000 },
            { "the line better",   31, 20.5, 40,   24000, 14400, 19200 },
        };
        for (k = 0; k < 4; k++) {
            int r;
            mkcfg(&a, &c, 4, 1, 1, &CLEAN);
            pair_init(&a, &c, &CLEAN);
            for (r = 0; r < 4; r++) {
                double tr = r ? (rt[k].dn2 > 31 ? rt[k].dn2 : 31) : rt[k].t0, dn = r ? rt[k].dn2 : rt[k].dn;
                int began;
                long end;
                P.line.c.noise_a = 1500.0 / pow(10, tr / 20.0);
                CHECK_EQ_I(pair_to_data(8000), 1);
                began = P.a.rx_rate;
                /* (the third data mode too short to say anything) */
                end = P.n + (r == 2 ? 8000L : 8000L * (r ? 30 : 45));
                while (P.n < end && P.a.state < DX_RETRAIN) {
                    P.line.c.noise_a = 1500.0 / pow(10, (P.c.txsig == DXS_DATA ? dn : tr) / 20.0);
                    pair_run(8);
                }
                printf("  retrain, %s: start-up %d at %.1f dB, %d bit/s, then %d; renegotiations %d\n",
                       rt[k].what, r, P.a.snr_db10 / 10.0, began, P.a.rx_rate, P.a.n_reneg);
                CHECK_EQ_I(P.a.state, DX_DATA);
                if (r == 0) CHECK_EQ_I(began, rt[k].first);
                else if (r == 1 || k < 3) {
                    CHECK(began >= rt[k].least && began <= rt[k].most);
                    if (k < 3) { CHECK_EQ_I(P.a.n_reneg, 0); CHECK_EQ_I(P.a.rate_drops, 0); }
                }
                if (k == 3 && r == 1) CHECK(P.a.rx_rate >= 26400);     /* up again */
                /* the far end stops for its tone */
                P.line.c.mute_ca = 1; P.line.c.tone_a_hz = 1200; P.line.c.tone_amp = 1500;
                end = P.n + 8000;
                while (P.n < end && P.a.state != DX_RETRAIN) pair_run(8);
                CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, 0);
                P.line.c.mute_ca = 0; P.line.c.tone_a_hz = 0;
                P.c.state = DX_RETRAIN;
                CHECK_EQ_I(v34dx_init(&P.a, &a), 0); CHECK_EQ_I(v34dx_init(&P.c, &c), 0);
                bend_init(&P.ua, &P.a, 0x1234567, 0x7654321); bend_init(&P.uc, &P.c, 0x7654321, 0x1234567);
            }
        }
    }

    /* ---- cleardown (11.7), both ways ---- */
    for (k = 0; k < 2; k++) {
        v34dx_t *me = k ? &P.c : &P.a, *far = k ? &P.a : &P.c;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        CHECK_EQ_I(v34dx_cleardown(me), 0);
        pair_run(8000);
        CHECK_EQ_I(me->state, DX_FAILED); CHECK_EQ_I(me->error, DX_ERR_HANGUP);
        CHECK_EQ_I(far->state, DX_FAILED); CHECK_EQ_I(far->error, DX_ERR_CLEARDOWN);
        CHECK(me->mp_sent >= 1 && far->mpa_sent >= 1);
    }

    /* ---- our cleardown is not turned into a retrain, either side: the far
     * modem's retrain tone heard during it, or the renegotiation's time-out
     * in it, ends it as our cleardown ---- */
    for (k = 0; k < 2; k++) {
        v34dx_t *me = k ? &P.c : &P.a;
        long t;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        CHECK_EQ_I(v34dx_cleardown(me), 0);
        /* the far modem stops at once for its tone: Tone B to the answer
         * modem, Tone A to the call modem */
        if (k) { P.line.c.mute_ac = 1; P.line.c.tone_c_hz = 2400; }
        else { P.line.c.mute_ca = 1; P.line.c.tone_a_hz = 1200; }
        P.line.c.tone_amp = 1500;
        t = P.n; while (P.n < t + 8000 && me->state != DX_FAILED && me->state != DX_RETRAIN) pair_run(8);
        printf("  %s's cleardown, the far tone during it: state %d, error %d after %ld ms\n", k ? "caller" : "answerer",
               (int)me->state, me->error, (P.n - t) / 8);
        CHECK_EQ_I(me->state, DX_FAILED); CHECK_EQ_I(me->error, DX_ERR_HANGUP);
        CHECK(P.n - t < 8 * 1000);
        /* the renegotiation's time-out (11.6) one sample away */
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        CHECK_EQ_I(v34dx_cleardown(me), 0);
        CHECK_EQ_I(me->state, DX_P4_TRN);
        me->t_neg = me->now - 8 * 6000;
        (void)v34dx_tick(me, 0);
        CHECK_EQ_I(me->state, DX_FAILED); CHECK_EQ_I(me->error, DX_ERR_HANGUP);
    }

    /* A clean caller that changes its level at B1 and holds that
     * level in data mode. Scale the data constellation only. */
    for (k = -1; k <= 1; k++) {
        int gain;
        mkcfg(&a, &c, 5, 1, 1, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        while (P.c.txsig != DXS_DATA && P.n < 8000L * 8) pair_run(1);
        CHECK_EQ_I(P.c.txsig, DXS_DATA);
        gain = P.c.tx_dg;
        P.c.tx_dg += k * gain / 16;
        CHECK_EQ_I(pair_to_data(3000), 1);
        CHECK_EQ_I(P.a.rx_rate, 33600);
        if (!k) CHECK_EQ_I(P.a.up.gain, gain);
        sinks_reset(); pair_run(16000);
        CHECK_EQ_I(P.a.state, DX_DATA);
        CHECK(P.ua.sink.n > 60000);
        CHECK_EQ_I(P.ua.sink.errs, 0);
        report(k < 0 ? "B1 level -6.25%" : k > 0 ? "B1 level +6.25%" : "B1 level unchanged");
    }

    /* An asymmetric WebTV link. The peer renegotiates periodically,
     * changing level at the return from E to B1. Each exchange must
     * finish at the first B1, with the original rates and data intact. */
    for (k = -1; k <= 1; k++) {
        int j;
        mkcfg(&a, &c, 5, 1, 0, &CLEAN);
        a.max_tx_rate = 28800;
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        for (j = 1; j <= 4; j++) {
            long end = P.n + 8000;
            int next = P.c.tx_starts + 1;
            CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
            while (P.c.tx_starts < next && P.n < end) pair_run(1);
            CHECK_EQ_I(P.c.tx_starts, next);
            P.c.tx_dg += k * P.c.tx_dg / 16;
            CHECK_EQ_I(pair_to_data(2500), 1);
            CHECK_EQ_I(P.c.tx_starts, next);
            CHECK_EQ_I(P.a.n_reneg, j);
            CHECK_EQ_I(P.a.rx_rate, 33600); CHECK_EQ_I(P.a.tx_rate, 28800);
            sinks_reset(); pair_run(16000);
            CHECK(P.a.state == DX_DATA && P.c.state == DX_DATA);
            CHECK(P.ua.sink.n > 60000 && P.uc.sink.n > 50000);
            CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        }
        report(k < 0 ? "peer B1 level -6.25%" : k > 0 ? "peer B1 level +6.25%" : "peer B1 level unchanged");
    }

    /* ---- a short B1 (0.8.16), either role: the far end's B1 ones for 8
     * of its mapping frames (at least half of any data frame), then other
     * bits to the frame's end, frame and superframe kept (a D-Modem build of
     * 2026-11: 10 of 15, then V.42 idle). V.34 asks no receiver to reject
     * it: data mode and the data clean, where 0.8.15 failed the whole
     * frame's count (DX_ERR_B1). Ones for 2 frames: more than 1 in 8 wrong
     * at every boundary from half the frame on, a retrain, whose receive
     * ceiling is a step under the rate that failed. And a
     * renegotiation's B1 short (the call modem's second data start): data
     * again at once, where 0.8.15 retrained */
    for (k = 0; k < 5; k++) {
        static const char *name[5] = { "call modem's B1 8 frames of ones", "answer modem's B1 8 frames of ones",
                                       "call modem's B1 2 frames of ones", "answer modem's B1 2 frames of ones",
                                       "call modem's renegotiation B1 8 of ones" };
        int to_a = !(k & 1) || k == 4, ones = k == 2 || k == 3 ? 2 : 8;
        v34dx_t *rx = to_a ? &P.a : &P.c;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        sb_cfg(&a, &c, to_a ? 0 : ones, 1, to_a ? ones : 0, k == 4 ? 2 : 1);
        pair_init(&a, &c, &CLEAN);
        if (k == 2 || k == 3) {
            CHECK_EQ_I(pair_to_data(8000), 0);
            CHECK_EQ_I(rx->state, DX_RETRAIN); CHECK_EQ_I(rx->error, DX_OK); CHECK_EQ_I(rx->retrain_ours, WHY_RX_ERRORS);
            CHECK_EQ_I(rx->note.rule, SUPR_B1_FAIL); CHECK_EQ_I(rx->note.action, SUPA_RETRAIN);
            CHECK_EQ_I(rx->rx_cap, rx->rx_rate / 2400 - 1);
            CHECK_EQ_I(rx->up.vrx.b1_ok, 0);
            printf("  %-40s B1 %d of %d bits wrong: retrain\n", name[k], (int)rx->up.vrx.b1_errors, (int)rx->up.vrx.b1_bits);
            continue;
        }
        CHECK_EQ_I(pair_to_data(8000), 1);
        if (k == 4) {
            pair_run(8000);
            CHECK_EQ_I(v34dx_renegotiate(&P.a, 0), 0);
            pair_run(80);
            CHECK(P.a.state != DX_DATA);
            CHECK_EQ_I(pair_to_data(3000), 1);
            CHECK_EQ_I(P.a.n_reneg, 1); CHECK_EQ_I(P.c.n_reneg, 1);
            CHECK_EQ_I(P.c.tx_starts, 2);
        }
        sinks_reset(); pair_run(8000L * 3);
        CHECK(P.a.state == DX_DATA && P.c.state == DX_DATA);
        CHECK(P.ua.sink.n > 2 * P.a.rx_rate); CHECK(P.uc.sink.n > 2 * P.a.tx_rate);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        CHECK(rx->up.vrx.b1_errors * 8 > rx->up.vrx.b1_bits);    /* the whole frame's rule failed it */
        CHECK(rx->up.vrx.b1_ok >= 8);
        printf("  %-40s B1 %d of %d bits wrong, passed at %d of %d frames;", name[k], (int)rx->up.vrx.b1_errors,
               (int)rx->up.vrx.b1_bits, (int)rx->up.vrx.b1_ok, (int)rx->up.par.map.P);
        report("data");
    }
    /* An asymmetric link. The peer initiates renegotiation, then
     * supplies only two good mapping frames in its second B1. */
    mkcfg(&a, &c, 5, 1, 0, &CLEAN);
    a.max_tx_rate = 28800;
    sb_cfg(&a, &c, 0, 1, 2, 2);
    pair_init(&a, &c, &CLEAN);
    CHECK_EQ_I(pair_to_data(8000), 1);
    pair_run(8000L * 20);
    CHECK_EQ_I(P.a.tx_rate, 28800); CHECK_EQ_I(P.a.rx_rate, 33600);
    CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
    pair_run(80);
    CHECK_EQ_I(pair_to_data(3500), 1);
    CHECK_EQ_I(P.c.tx_starts, 3);
    CHECK(!(P.a.up_flags2 & DX_B1_RETRY));
    sinks_reset(); pair_run(8000L * 3);
    CHECK(P.a.state == DX_DATA && P.c.state == DX_DATA);
    CHECK(P.ua.sink.n > 2 * P.a.rx_rate); CHECK(P.uc.sink.n > 2 * P.a.tx_rate);
    CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
    report("peer B1 retry");

    /* the same at other delays of the line */
    for (k = 6; k < 48; k += 7) {
        lc = CLEAN; lc.d_ca += 5 * k; lc.d_ac += 3 * k;
        mkcfg(&a, &c, 5, 1, 0, &lc);
        a.max_tx_rate = 28800;
        sb_cfg(&a, &c, 0, 1, 2, 2);
        pair_init(&a, &c, &lc);
        CHECK_EQ_I(pair_to_data(8000), 1);
        pair_run(8000L * 2 + 37 * k);
        CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
        pair_run(80);
        CHECK_EQ_I(pair_to_data(3500), 1);
        CHECK_EQ_I(P.c.tx_starts, 3);
    }
    mkcfg(&a, &c, 5, 1, 0, &CLEAN);
    a.max_tx_rate = 28800;

    /* Corrupt both attempts. The second failure must still retrain. */
    sb_cfg(&a, &c, 0, 1, 2, 2);
    pair_init(&a, &c, &CLEAN);
    CHECK_EQ_I(pair_to_data(8000), 1);
    pair_run(8000);
    CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
    pair_run(80);
    for (k = 0; k < 3500 && P.a.state < DX_RETRAIN; k++) {
        if (P.a.up_flags2 & DX_B1_RETRY) SB_C.start = 3;
        pair_run(8);
    }
    CHECK_EQ_I(P.c.tx_starts, 3);
    CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, WHY_RX_ERRORS);
    SB_A.ones = SB_C.ones = 0;

    /* ---- a higher rate that fails: our up-step's B1 undecodable, a retrain.
     * Phase 4 there measures the line the up-step was taken on and asks for
     * its rate again. Its B1 good (a slip had spoiled the up-step's): data at
     * that rate at once (k 0). Bad too: one such B1 ended the call
     * (DX_ERR_B1, up to 0.10.0); now a retrain at the rate before the
     * up-step, and no up-step above it again (k 1). That one's B1 bad as
     * well: a step lower, from which up-steps go to that rate, no higher
     * (k 2). The engine is the same one throughout, as v34ans and v34orig
     * keep it; the caller starts afresh ---- */
    for (k = 0; k < 3; k++) {
        static const int want[3] = { 19200, 16800, 14400 }, last[3] = { 19200, 16800, 16800 };
        v34dx_t keep;
        int j;
        lc = CLEAN; lc.d_ca = lc.d_ac = 1260; lc.noise_a = 38;
        mkcfg(&a, &c, 5, 1, 0, &lc);
        a.max_rx_rate = 16800; a.max_tx_rate = 28800; c.max_tx_rate = 19200;
        sb_cfg(&a, &c, 0, 1, 2, 2);
        pair_init(&a, &c, &lc);
        CHECK_EQ_I(pair_to_data(15000), 1);
        CHECK_EQ_I(P.a.rx_rate, 16800); CHECK_EQ_I(P.a.rx_cap, 0);
        P.a.cfg.max_rx_rate = 0; P.a.up_flags = 8 << 4 | DX_UP_DROPPED;     /* as if dropped from 19200 */
        a.max_rx_rate = 0;
        while (P.n < 8000L * 60 && P.a.state < DX_RETRAIN) pair_run(1);
        CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.rx_rate, 19200); CHECK_EQ_I(P.a.rx_cap, 7);
        CHECK_EQ_I(P.a.note.rule, SUPR_B1_FAR_RETRAIN); CHECK_EQ_I(P.a.note.action, SUPA_RETRAIN);
        CHECK(P.a.note.evid > SUPNOTE_B1 + 12 && P.a.note.evid <= SUPNOTE_B1 + 100);
        for (j = 0; j <= k; j++) {
            keep = P.a;
            sb_cfg(&a, &c, 0, 1, j < k ? 2 : 0, 1);
            pair_init(&a, &c, &lc);
            P.a = keep; CHECK_EQ_I(v34dx_init(&P.a, &a), 0);
            CHECK_EQ_I(P.a.up_fail, j ? DX_UPF_NONE : DX_UPF_ONCE);
            CHECK_EQ_I(pair_to_data(15000), j == k);
            CHECK_EQ_I(P.a.rx_rate, want[j]);
            if (j == k) break;
            CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.error, DX_OK);
            CHECK_EQ_I(P.a.note.rule, SUPR_B1_FAIL); CHECK_EQ_I(P.a.note.action, SUPA_RETRAIN);
        }
        CHECK_EQ_I(P.a.rx_cap, 0); CHECK_EQ_I(P.a.up_fail, DX_UPF_NONE);
        pair_run(8000L * 90);
        CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.a.rx_rate, last[k]);
        CHECK_EQ_I(P.a.n_reneg, k == 2);
        sinks_reset(); pair_run(8000L * 3);
        CHECK(P.a.state == DX_DATA && P.c.state == DX_DATA);
        CHECK(P.ua.sink.n > 2 * P.a.rx_rate); CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        report(k == 0 ? "up-step failed" : k == 1 ? "... and its retrain" : "... and the next");
    }
    /* another call: nothing of it kept */
    P.a.rx_cap = 6; P.a.up_fail = DX_UPF_TWICE;
    CHECK_EQ_I(v34dx_init(&P.a, &a), 0);
    CHECK_EQ_I(P.a.rx_cap, 0); CHECK_EQ_I(P.a.up_fail, DX_UPF_NONE);

    /* #133's renegotiation as data mode begins, its B1 undecodable: our drop
     * there stays marked as before any data (DX_NOTE_EARLY), for the API to
     * record; and our ceiling for the caller's precoding is told */
    lc = CLEAN; lc.d_ca = lc.d_ac = 1260; lc.noise_a = 38;
    mkcfg(&a, &c, 5, 1, 0, &lc); c.max_tx_rate = 19200;
    c.ask_h[0][0] = 3000; c.ask_h[0][1] = -1500; c.ask_h[1][0] = 800;
    sb_cfg(&a, &c, 0, 1, 2, 2);
    a.precode = DX_PRECODE_28800;
    pair_init(&a, &c, &lc);
    CHECK_EQ_I(pair_to_data(15000), 1);
    CHECK_EQ_I(P.a.tx_rate, 28800); CHECK_EQ_I(P.a.rx_rate, 16800); CHECK_EQ_I(P.a.capped, 1);
    CHECK_EQ_I(P.a.note.rule, SUPR_B1_OURS_STEP); CHECK(P.a.stop_note & DX_NOTE_EARLY);
    CHECK_EQ_I(P.a.up_flags >> 4, 8);
    SB_A.ones = SB_C.ones = 0;

    /* the coefficients the far modem asks for are used by default, and
     * through its MP of Type 0 in a renegotiation (10.1.3.9); with
     * DX_PRECODE_OFF they never are */
    {
        int off, t;
        for (off = 0; off < 2; off++) {
            mkcfg(&a, &c, 5, 1, 0, &CLEAN);
            c.ask_h[0][0] = 3000; c.ask_h[0][1] = -1500; c.ask_h[1][0] = 800; c.reneg_type0 = 1;
            a.precode = off ? DX_PRECODE_OFF : DX_PRECODE_ON;
            pair_init(&a, &c, &CLEAN);
            for (t = 0; t < 8000 * 15 && !P.a.tx_ready; t++) pair_run(1);
            printf("  precoding %s: our transmitter precodes %d, first coefficient %d\n", off ? "off" : "on",
                   P.a.tpar.precode, P.a.tpar.cfg.h[0][0]);
            CHECK_EQ_I(P.a.tx_ready, 1); CHECK_EQ_I(P.a.far_h[0][0], 3000);
            CHECK_EQ_I(P.a.tpar.precode, !off); CHECK_EQ_I(P.a.tpar.cfg.h[0][0], off ? 0 : 3000);
            if (off) continue;
            CHECK_EQ_I(pair_to_data(15000), 1);
            CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
            for (t = 0; t < 8000 * 5 && P.a.n_reneg == 0; t++) pair_run(1);
            CHECK_EQ_I(P.a.n_reneg, 1); CHECK_EQ_I(P.a.far_mp.type, 0);
            CHECK_EQ_I(P.a.tpar.precode, 1); CHECK_EQ_I(P.a.tpar.cfg.h[0][0], 3000);
        }
    }
    /* ---- what must end in a retrain ---- */
    {
        long t;
        /* the far modem's tone for more than 50 ms: Tone B to the answer modem, Tone A to the call modem */
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        P.line.c.mute_ca = 1; P.line.c.tone_a_hz = 1200; P.line.c.tone_amp = 1500;
        t = P.n; while (P.n < t + 4000 && P.a.state == DX_DATA) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, 0);
        CHECK(P.n - t > 8 * 50 && P.n - t < 8 * 110);
        printf("  Tone B in data mode: retrain after %ld ms\n", (P.n - t) / 8);
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        P.line.c.mute_ac = 1; P.line.c.tone_c_hz = 2400; P.line.c.tone_amp = 1500;
        t = P.n; while (P.n < t + 4000 && P.c.state == DX_DATA) pair_run(8);
        CHECK_EQ_I(P.c.state, DX_RETRAIN); CHECK_EQ_I(P.c.retrain_ours, 0);
        CHECK(P.n - t > 8 * 50 && P.n - t < 8 * 110);
        /* Tone A as V.34 10.1.2.1 sends it: its 1800 Hz guard tone at the
         * nominal power, 1 dB above it (the call role is the one a V.90
         * digital modem takes when the caller's INFO1a selects V.34) */
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        P.line.c.mute_ac = 1; P.line.c.tone_c_hz = 2400; P.line.c.tone_amp = 1340; P.line.c.guard_c = 1.122;
        t = P.n; while (P.n < t + 4000 && P.c.state != DX_RETRAIN && P.c.state != DX_FAILED) pair_run(8);
        CHECK_EQ_I(P.c.state, DX_RETRAIN); CHECK_EQ_I(P.c.retrain_ours, 0);
        CHECK(P.n - t > 8 * 50 && P.n - t < 8 * 110);
        printf("  Tone A 1 dB under its guard tone in data mode: retrain after %ld ms\n", (P.n - t) / 8);
        /* ... and in a rate renegotiation, after the far end's S */
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        CHECK_EQ_I(v34dx_renegotiate(&P.a, 0), 0);
        while (P.n < 8000L * 30 && P.c.state == DX_DATA) pair_run(8);
        pair_run(8 * 60);
        CHECK_EQ_I(P.c.in_reneg, 1);
        P.line.c.mute_ac = 1; P.line.c.tone_c_hz = 2400; P.line.c.tone_amp = 1340; P.line.c.guard_c = 1.122;
        t = P.n; while (P.n < t + 4000 && P.c.state != DX_RETRAIN && P.c.state != DX_FAILED) pair_run(8);
        CHECK_EQ_I(P.c.state, DX_RETRAIN); CHECK_EQ_I(P.c.retrain_ours, 0);
        CHECK(P.n - t > 8 * 50 && P.n - t < 8 * 110);
        /* the data signal itself must not look like the tone: covered by every run above */

        /* our own wish */
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(v34dx_retrain(&P.a), -1);
        CHECK_EQ_I(pair_to_data(8000), 1);
        CHECK_EQ_I(v34dx_retrain(&P.a), 0);
        CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, 1);
        CHECK_EQ_I(v34dx_tick(&P.a, 0), 0);

        /* 11.3.2.2.1: no S from the caller within 600 ms + a round trip of the start of J */
        lc = CLEAN; lc.mute_ca = 1;
        pair_init(&a, &c, &lc);
        t = 0; while (P.n < 8000L * 6 && P.a.state != DX_RETRAIN) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, 1);
        CHECK_NEAR((P.n - (long)P.a.tx_first[DXS_J]) / 8.0, 600 + 44 / 8.0, 4);
        /* 11.3.2.2.2: the caller's S comes but its J does not */
        pair_init(&a, &c, &CLEAN);
        while (P.n < 8000L * 6 && P.a.state != DX_P3_RX) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_P3_RX);
        P.line.c.mute_ca = 1; t = P.n;
        while (P.n < t + 8000L * 6 && P.a.state != DX_RETRAIN) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_RETRAIN); CHECK_EQ_I(P.a.retrain_ours, 1);
        CHECK(P.n - t < 8 * 2900);
        /* Phase 4: the caller goes away, no E within 2500 ms + three round trips */
        pair_init(&a, &c, &CLEAN);
        while (P.n < 8000L * 6 && P.a.state != DX_P4_TRN) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_P4_TRN);
        P.line.c.mute_ca = 1; t = P.n;
        while (P.n < t + 8000L * 6 && P.a.state != DX_RETRAIN) pair_run(8);
        CHECK_EQ_I(P.a.state, DX_RETRAIN);
        CHECK(P.n - t < 8 * 2600 + 3 * 44);
        /* data mode: the caller's signal stops */
        pair_init(&a, &c, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1); pair_run(4000);
        P.line.c.mute_ca = 1; t = P.n;
        while (P.n < t + 8000L * 6 && P.a.state == DX_DATA) pair_run(8);
        CHECK(P.a.state == DX_RETRAIN || (P.a.state == DX_FAILED && P.a.error == DX_ERR_CARRIER));
        printf("  caller's signal lost in data mode: %s after %ld ms\n", P.a.state == DX_RETRAIN ? "retrain" : "carrier lost", (P.n - t) / 8);
        CHECK(P.n - t < 8 * 2700);
        /* the call modem alone: no S at all */
        lc = CLEAN; lc.mute_ac = 1;
        pair_init(&a, &c, &lc);
        pair_run(8000L * 7);
        CHECK_EQ_I(P.c.state, DX_RETRAIN); CHECK_EQ_I(P.c.error, 0); CHECK_EQ_I(P.c.retrain_ours, 1);
        /* ... and the answer modem's Tone A there, with its guard tone (a
         * V.90 caller that chose V.34 and gives its Phase 3 up) */
        {
            int n;
            pair_init(&a, &c, &lc);
            for (n = 0; n < 8000 && P.c.state != DX_RETRAIN; n++)
                (void)v34dx_tick(&P.c, (int16_t)(2000 * sin(6.283185307179586 * 1800 * n / 8000.0)
                                                 + 1780 * sin(6.283185307179586 * 2400 * n / 8000.0)));
            printf("  the call modem, Tone A in place of the first S: state %d after %d ms\n", (int)P.c.state, n / 8);
            CHECK_EQ_I(P.c.state, DX_RETRAIN); CHECK_EQ_I(P.c.retrain_ours, 0); CHECK(n < 100 * 8);
        }
        /* #133: the far end's wish for precoding holds through a retrain
         * of the call, and not into another call */
        mkcfg(&a, &c, 5, 1, 0, &CLEAN);
        CHECK_EQ_I(v34dx_init(&P.a, &a), 0); CHECK_EQ_I(P.a.far_precoded, 0);
        P.a.far_precoded = 1; P.a.state = DX_RETRAIN;
        CHECK_EQ_I(v34dx_init(&P.a, &a), 0); CHECK_EQ_I(P.a.far_precoded, 1);
        P.a.state = DX_DATA;
        CHECK_EQ_I(v34dx_init(&P.a, &a), 0); CHECK_EQ_I(P.a.far_precoded, 0);
        /* a configuration that does not exist */
        mkcfg(&a, &c, 4, 1, 0, &CLEAN); a.sym_rate = 2743;
        CHECK_EQ_I(v34dx_init(&P.a, &a), -1); CHECK_EQ_I(P.a.error, DX_ERR_CFG);
    }

    /* ---- the far end silent after its J: E is waited for 2500 ms and the
     * round trips, 30 s with the CME bit in its INFO0 (11.4.2.1.2, 11.4.2.2.2) ---- */
    for (k = 0; k < 4; k++) {
        v34dx_t *d = k & 1 ? &P.c : &P.a;
        int cme = k >> 1, want = cme ? 30000 : 2500;
        long t = 0;
        mkcfg(&a, &c, 4, 1, 0, &CLEAN); a.far_cme = c.far_cme = (int16_t)cme;
        pair_init(&a, &c, &CLEAN);
        while (d->state < DX_P4_MP && P.n < 8000L * 10) pair_run(1);
        CHECK_EQ_I(d->state, DX_P4_MP); CHECK_EQ_I(d->rx_starts, 0);
        while (d->state < DX_RETRAIN && t < 8000L * 40) { (void)v34dx_tick(d, 0); t++; }
        t = (long)(d->now - d->t_neg);
        CHECK_EQ_I(d->state, DX_RETRAIN); CHECK(t >= 8L * want && t < 8L * want + 4 * d->cfg.rtd + 8);
    }
    /* ... and with the bit a call and a renegotiation as without */
    mkcfg(&a, &c, 4, 1, 0, &CLEAN); a.far_cme = c.far_cme = 1;
    pair_init(&a, &c, &CLEAN);
    CHECK_EQ_I(pair_to_data(8000), 1);
    CHECK_EQ_I(v34dx_renegotiate(&P.c, 0), 0);
    pair_run(8000L * 2);
    CHECK_EQ_I(P.a.state, DX_DATA); CHECK_EQ_I(P.c.state, DX_DATA); CHECK_EQ_I(P.a.n_reneg, 1);

    /* ---- the caller announced MD: our J ends at its first S-bar, silence through the MD (11.3.1.2.4) ---- */
    mkcfg(&a, &c, 4, 1, 0, &CLEAN); a.md_len = 20;
    pair_init(&a, &c, &CLEAN);
    while (P.a.md_wait == 0 && P.n < 8000L * 10) pair_run(1);
    CHECK(P.a.md_wait > 0); CHECK_EQ_I(P.a.txsig, DXS_J);
    pair_run(8L * 8000 / 3200 + 2);
    CHECK_EQ_I(P.a.state, DX_P3_J); CHECK_EQ_I(P.a.txsig, DXS_SIL); CHECK_EQ_I(P.a.tx_count[DXS_J] % 8, 0);

    /* ---- V.90 9.2.1.1.8: after V.90 Phase 2 the caller's INFO1a selects V.34; we
     * are then the CALL modem of V.34 Phase 3. The configuration from INFO1a. ---- */
    {
        info1a_t i; v34ans_cfg ac; v34dx_cfg d;
        memset(&i, 0, sizeof i); memset(&ac, 0, sizeof ac);
        ac.level = 3000; ac.law = 1; ac.getbit = bend_get; ac.putbit = bend_put; ac.user = &P.uc;
        i.v90 = 1; i.up_sr = i.down_sr = 4;
        CHECK_EQ_I(v34_call_cfg_from_v90(&i, 1, 1, 44, &ac, &d), -1);  /* that is a V.90 INFO1a */
        i.v90 = 0; i.up_sr = 4; i.down_sr = 3;
        CHECK_EQ_I(v34_call_cfg_from_v90(&i, 1, 1, 44, &ac, &d), -1);  /* two symbol rates: not done */
        i.up_sr = i.down_sr = 5;                                        /* 3429 (0.9.0): taken, 4/7 */
        CHECK_EQ_I(v34_call_cfg_from_v90(&i, 1, 1, 44, &ac, &d), 0);
        CHECK_EQ_I(d.sym_rate, 3429); CHECK_EQ_I(d.tx_car_num, 4); CHECK_EQ_I(d.tx_car_den, 7);
        i.up_sr = i.down_sr = 2;
        CHECK_EQ_I(v34_call_cfg_from_v90(&i, 1, 1, 44, &ac, &d), -1);  /* 2800: not done */
        i.up_sr = i.down_sr = 4; i.hi_carrier = 0; i.preemph = 3; i.min_pwr_red = 2;
        CHECK_EQ_I(v34_call_cfg_from_v90(&i, 1, 1, 44, &ac, &d), 0);
        CHECK_EQ_I(d.answer, 0); CHECK_EQ_I(d.sym_rate, 3200); CHECK_EQ_I(d.law, 1);
        CHECK_EQ_I(d.tx_car_num, 4); CHECK_EQ_I(d.tx_car_den, 7); CHECK_EQ_I(d.rx_car_num, 3); CHECK_EQ_I(d.rx_car_den, 5);
        CHECK_EQ_I(d.tx_preemph, 3); CHECK_EQ_I(d.tx_pwr_red, 2); CHECK_EQ_I(d.rtd, 44);
        /* and a call with it: the other end is this module's answer role, standing in for the analogue modem */
        mkcfg(&a, &c, 4, 1, 0, &CLEAN);
        pair_init(&a, &d, &CLEAN);
        CHECK_EQ_I(pair_to_data(8000), 1);
        sinks_reset(); pair_run(8000L * 3);
        CHECK_EQ_I(P.ua.sink.errs, 0); CHECK_EQ_I(P.uc.sink.errs, 0);
        CHECK(P.c.tx_rate >= 24000 && P.c.rx_rate >= 24000);
        report("as call modem after V.90 Phase 2");
    }
    {
        /* a renegotiation's ceiling at 3429 from the mean over n symbols of
         * TRN: tenths of a dB, 33600 in force, data mode's mean, kept? */
        static const struct { int n, trn, rate, data, keep; } r[] = {
            {  448, 343, 33600, 370, 1 }, {  448, 342, 33600, 370, 0 },
            { 1024, 345, 33600, 370, 1 }, { 1024, 344, 33600, 370, 0 },
            {   64, 333, 33600, 370, 1 }, {   64, 332, 33600, 370, 0 },
            {  448, 343, 31200, 357, 1 }, {  448, 342, 31200, 357, 0 },
            {  448, 358, 31200, 354, 1 }, {  448, 357, 31200, 354, 0 },
            { 1024, 356, 31200,   0, 1 }, { 1024, 355, 31200,   0, 0 },
            {    0, 300, 31200,   0, 1 }, {    0, 300, 33600, 370, 1 },
        };
        static v34dx_t d;
        size_t i;
        int j;
        for (i = 0; i < sizeof r / sizeof r[0]; i++) {
            memset(&d, 0, sizeof d);
            d.cfg.sym_rate = 3429; d.cfg.peer_1664 = 1;
            d.rxmode = RX_SEQ; d.in_reneg = 1; d.line_n = 14; d.rx_rate = r[i].rate;
            d.up.trn_n = r[i].n; d.up.rx.mse = (int32_t)(65536 * pow(10, -r[i].trn / 100.0));
            for (j = 0; j < V34UP_TRN_BLOCKS; j++)
                d.up.trn_e[j] = (int32_t)(2.0 * QRX_REF * QRX_REF * pow(10, -(r[i].trn + 0.5) / 100));
            if (r[i].data) d.up.mse_m = (int64_t)(65536 * 256 * pow(10, -(r[i].data + 0.5) / 100)) - 128;
            sup34_reneg_limits(&d);
            CHECK_EQ_I(d.line_n, r[i].keep ? 14 : 13);
            CHECK_EQ_I(d.mp.max_ac, r[i].keep ? 14 : 13);
        }
    }
    T_REPORT("v34dx");
}
