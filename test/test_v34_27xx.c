/* V.34 at its optional symbol rates 2743 (19200 / 7) and 2800 (V.34 5.2,
 * Table 1): the modulator, the receiver core and the S detector; whole
 * calls at both, at every data signalling rate of Table 8 (4800 ... 26400)
 * through G.711 mu-law and A-law, answering (modem/v34ans against the test
 * peer sim/v34peer) and calling (modem/orig against modem/answer); calls
 * whose line is good enough for a higher symbol rate, which are the same
 * with 2743 and 2800 on as with them off; narrow lines, where they carry
 * more than the others; the caller's clock, what the caller asks for,
 * renegotiation and retrain; and a caller that has only one of the two. */
#include "call34.h"
#include "../modem/v34mod.h"
#include "../modem/v34sr.h"
#include "../modem/qamrx.h"
#include "../modem/v34train.h"

#define NCASES 9
#define CASE_UNITS   1
#define CASE_ANS_MU  2
#define CASE_ANS_A   3
#define CASE_ORIG_MU 4
#define CASE_ORIG_A  5
#define CASE_SAME    6
#define CASE_NARROW  7
#define CASE_LINE    8
#define CASE_RENEG   9

static const int SR[2] = { 2743, 2800 };

/* a caller with all six symbol rates */
static void peer_all(v34peer_cfg *pc)
{
    v34peer_default(pc, 3000);
    pc->p2.info0c.sr2743 = pc->p2.info0c.sr2800 = 1;
    pc->p2.info0c.sr3429 = pc->p2.info0c.allow3429 = 1;
}

/* our caller's far end: an answerer whose Phase 2 may take the symbol rates
 * in `take` alone, its INFO0a saying all it has */
static void orig_run_sr(long samples, int take)
{
    long i;
    for (i = 0; i < samples; i++) {
        if (take && AA.phase == ANS_V34) AA.v34.p2.cfg.sr_mask = take;
        orig_run(1);
    }
}
/* a call with 2743 and 2800 on at both ends */
static void orig_start_27xx(const line34_cfg *lc, int law, int max_bps)
{
    a_sr_on = o_sr_on = P2N_SR_27XX;
    orig_start(lc, law, 0, 0, 0, max_bps);
    a_sr_on = o_sr_on = 0;
}
static int orig_to_data_sr(int max_ms, int take)
{
    long end = L.n + 8L * max_ms;
    while (L.n < end) {
        orig_run_sr(8, take);
        if (both_moving()) return 1;
        if (AA.phase == ANS_FAILED || O.phase == ORIG_FAILED) return 0;
    }
    return 0;
}

/* ---------------- case 1: the signal path ---------------- */
/* the S detector's average of the line f Hz of a signal, against its
 * input's, dB: one detector gets the line's real part, one its imaginary
 * part, so that the line at -f is not in the sum */
static double sdet_gain(int k, double f)
{
    sdet_t d[2];
    double pw = 0;
    int n, i;
    for (i = 0; i < 2; i++) sdet_init(&d[i], SR[k], 3, 5);
    for (n = 0; n < 4800; n++) {
        const double w = 6.283185307179586 * fmod(f * n, 8000.0) / 8000.0;
        double re, im;
        (void)sdet_tick(&d[0], (int16_t)floor(16000.0 * cos(w) + 0.5));
        (void)sdet_tick(&d[1], (int16_t)floor(16000.0 * sin(w) + 0.5));
        i = (d[0].zpos - 1) & 31;
        re = (double)d[0].zr[i] - d[1].zi[i]; im = (double)d[0].zi[i] + d[1].zr[i];
        if (n >= 800) pw += re * re + im * im;
    }
    return 10 * log10(pw / 4000.0 / (16000.0 * 16000.0 * d[0].len * d[0].len));
}

static void units(void)
{
    static const int CAR[2][2] = { { 3, 5 }, { 2, 3 } };        /* Table 2: low, high */
    v34mod_t m; qamrx_t r; sdet_t d;
    int k, c, n;
    CHECK_EQ_I(v34sr_num(2743), 19200); CHECK_EQ_I(v34sr_den(2743), 7);
    CHECK_EQ_I(v34sr_num(2800), 2800); CHECK_EQ_I(v34sr_den(2800), 1);
    for (k = 0; k < 2; k++) {
        const double s = k ? 2800.0 : 19200.0 / 7;
        for (c = 0; c < 2; c++) {
            int syms = 0;
            CHECK_EQ_I(v34mod_init(&m, SR[k], CAR[c][0], CAR[c][1], 0, 3000, 0), 0);
            for (n = 0; n < 56000; n++) {                       /* 7 s: 19200 or 19600 symbols */
                if (v34mod_due(&m)) { v34mod_put(&m, V34MOD_REF, (n & 2) ? V34MOD_REF : -V34MOD_REF); syms++; }
                (void)v34mod_tick(&m);
            }
            CHECK_EQ_I(syms, k ? 19600 : 19200);
            CHECK(fabs((double)m.dph - s * CAR[c][0] / CAR[c][1] / 8000.0 * 4294967296.0) < 1.0);
        }
        qamrx_init(&r, SR[k], 3, 5);                            /* a T/3 output, Q24 samples */
        CHECK(fabs((double)r.step - 8000.0 / (3 * s) * 16777216.0) < 1.0);
        /* the lines of S: the carrier passes, those S / 2 either side do not */
        {
            const double fc = s * 3 / 5, lo = sdet_gain(k, fc - s / 2), mid = sdet_gain(k, fc), hi = sdet_gain(k, fc + s / 2);
            printf("  S detector at %d: carrier line %.2f dB, side lines %.1f and %.1f dB\n", SR[k], mid, lo, hi);
            CHECK(mid > -0.6 && mid < 0.1); CHECK(lo < -45); CHECK(hi < -45);
        }
        for (c = 0; c < 2; c++) {
            int sent = 0, sbar_at = -1, ev_at = -1;
            sdet_init(&d, SR[k], CAR[c][0], CAR[c][1]);
            CHECK_EQ_I(d.len, 18);
            CHECK_EQ_I(v34mod_init(&m, SR[k], CAR[c][0], CAR[c][1], 0, 3000, 0), 0);
            for (n = 0; n < 4000; n++) {
                if (v34mod_due(&m)) {
                    int32_t re, im;
                    if (sent < 256) v34_s(sent, 256, &re, &im); else v34_sbar((sent - 256) % V34_SBAR_LEN, &re, &im);
                    if (sent == 256) sbar_at = n;
                    v34mod_put(&m, re, im); sent++;
                }
                if (sdet_tick(&d, v34mod_tick(&m)) && ev_at < 0) ev_at = n;
            }
            n = ev_at - (sbar_at + (int)(V34MOD_SPAN * 8000 / s)) - SDET_DELAY(&d);
            printf("  S / S-bar at %d, carrier %d/%d: found %d samples from where it is on the line\n",
                   SR[k], CAR[c][0], CAR[c][1], n);
            CHECK(ev_at > 0); CHECK(n > -8 && n < 8);
        }
    }
}

/* ---------------- cases 2, 3: answering at every rate ---------------- */
static void ans_rates(int law)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int k, n;
    line_base(&lc, law);
    for (k = 0; k < 2; k++) for (n = 2; n <= 11; n++) {
        long ba, bc;
        memset(&ac, 0, sizeof ac);
        ac.level = 3000; ac.law = law; ac.max_rx_rate = ac.max_tx_rate = 2400 * n;
        ac.sr_mask = 1 << (k + 1);
        peer_all(&pc);
        pc.dx.max_rx_rate = pc.dx.max_tx_rate = 2400 * n;
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        CHECK_EQ_I(A.m.p2.sym_rate, SR[k]); CHECK_EQ_I(A.m.dx.cfg.sym_rate, SR[k]); CHECK_EQ_I(C.dx.cfg.sym_rate, SR[k]);
        CHECK_EQ_I(C.p2.info0a.sr2743, k == 0); CHECK_EQ_I(C.p2.info0a.sr2800, k == 1);
        CHECK_EQ_I(A.m.dx.tx_rate, 2400 * n); CHECK_EQ_I(A.m.dx.rx_rate, 2400 * n);
        CHECK_EQ_I(C.dx.tx_rate, 2400 * n); CHECK_EQ_I(C.dx.rx_rate, 2400 * n);
        CHECK_EQ_I(A.m.retrains, 0); CHECK_EQ_I(C.retrains, 0);
        ans_data_ok(3, &ba, &bc);
        printf("  %s answering %5d bit/s both ways at %d: %ld / %ld bits, TRN %.1f / %.1f dB\n",
               law == 2 ? "A-law " : "mu-law", 2400 * n, A.m.dx.cfg.sym_rate, ba, bc,
               A.m.dx.snr_db10 / 10.0, C.dx.snr_db10 / 10.0);
    }
}

/* ---------------- cases 4, 5: calling at every rate ---------------- */
static void orig_rates(int law)
{
    line34_cfg lc;
    int k, n;
    line_base(&lc, law);
    for (k = 0; k < 2; k++) for (n = 2; n <= 11; n++) {
        orig_start_27xx(&lc, law, 2400 * n);
        CHECK_EQ_I(orig_to_data_sr(30000, 1 << (k + 1)), 1);
        CHECK_EQ_I(O.phase, ORIG_V34); CHECK_EQ_I(AA.phase, ANS_V34);
        CHECK_EQ_I(O.e.v34.p2.sym_rate, SR[k]); CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, SR[k]);
        CHECK_EQ_I(AA.v34.dx.cfg.sym_rate, SR[k]);
        CHECK_EQ_I(AA.v34.p2.info0c.sr2743, 1); CHECK_EQ_I(AA.v34.p2.info0c.sr2800, 1);
        CHECK_EQ_I(O.bitrate, 2400 * n); CHECK_EQ_I(O.rx_bitrate, 2400 * n);
        CHECK_EQ_I(AA.bitrate, 2400 * n); CHECK_EQ_I(AA.rx_bitrate, 2400 * n);
        CHECK_EQ_I(orig_retrains(&O), 0);
        orig_data_ok(3);
        printf("  %s calling   %5d bit/s both ways at %d: %ld / %ld bits, TRN %.1f / %.1f dB\n",
               law == 2 ? "A-law " : "mu-law", 2400 * n, O.e.v34.dx.cfg.sym_rate,
               U2a.sink.n, U2o.sink.n, AA.v34.dx.snr_db10 / 10.0, O.e.v34.dx.snr_db10 / 10.0);
    }
}

/* ---------------- case 6: where a higher symbol rate is better ---------------- */
/* Two calls, 2743 and 2800 off and on at both ends: INFO1c the same but
 * for their fields, INFO1a the same, and from the end of Phase 2 on every
 * sample both ends send, over 14 s. (Before that the INFO0s and the INFO1c
 * differ by the bits that say them.) */
static void info1c_same(const info1c_t *a, const info1c_t *b)
{
    int k;
    CHECK_EQ_I(a->min_pwr_red, b->min_pwr_red); CHECK_EQ_I(a->add_pwr_red, b->add_pwr_red);
    CHECK_EQ_I(a->md_len, b->md_len); CHECK_EQ_I(a->freq_off, b->freq_off);
    for (k = 0; k < 6; k++) {
        if ((P2N_SR_27XX >> k) & 1) { CHECK_EQ_I(a->sr[k].max_rate, 0); CHECK(b->sr[k].max_rate > 0); continue; }
        CHECK_EQ_I(a->sr[k].max_rate, b->sr[k].max_rate); CHECK_EQ_I(a->sr[k].preemph, b->sr[k].preemph);
        CHECK_EQ_I(a->sr[k].hi_carrier, b->sr[k].hi_carrier);
    }
}

static void same(void)
{
    static const struct { int law; double noise, ppm; int d; const char *what; } W[] = {
        { 1, 0, 0, 24, "mu-law" }, { 2, 0, 0, 24, "A-law" }, { 0, 5, 0, 24, "no codec" },
        { 1, 15, -100, 160, "mu-law, noise, 20 ms, -100 ppm" }, { 1, 60, 100, 400, "mu-law, more noise, 50 ms, +100 ppm" } };
    static const struct { unsigned a_modes, o_opts; const char *what; } M[] = {
        { 0, 0, "3429 on" }, { ANS_MODE_V34_NO_3429, ORIG_OPT_V34_NO_3429, "3429 off" } };
    line34_cfg lc;
    size_t i, j;
    int on;
    hh_from_training = 1;
    for (i = 0; i < sizeof W / sizeof W[0]; i++) for (j = 0; j < 2; j++) {
        info1c_t c[2]; info1a_t a[2]; hh_t ha[2], ho[2]; long bits[2][2];
        int sr[2], tx[2], rx[2];
        line_base(&lc, W[i].law);
        lc.noise = W[i].noise; lc.ppm = W[i].ppm; lc.d_ca = lc.d_ac = W[i].d;
        for (on = 0; on < 2; on++) {
            a_sr_on = o_sr_on = on ? P2N_SR_27XX : 0;
            orig_start(&lc, W[i].law, 0, M[j].a_modes, M[j].o_opts, 0);
            a_sr_on = o_sr_on = 0;
            orig_run(8000L * 14);
            CHECK_EQ_I(both_moving(), 1);
            CHECK_EQ_I(AA.v34.p2.info0c.sr2743, on); CHECK_EQ_I(O.e.v34.p2.info0a.sr2800, on);
            c[on] = AA.v34.p2.info1c; a[on] = O.e.v34.p2.info1a; ha[on] = H2a; ho[on] = H2o;
            bits[on][0] = U2a.sink.n; bits[on][1] = U2o.sink.n;
            sr[on] = O.e.v34.dx.cfg.sym_rate; tx[on] = O.bitrate; rx[on] = O.rx_bitrate;
        }
        info1c_same(&c[0], &c[1]);
        CHECK_EQ_I(memcmp(&a[0], &a[1], sizeof a[0]), 0);
        CHECK_EQ_I(sr[0], sr[1]); CHECK(sr[1] >= 3000); CHECK_EQ_I(tx[0], tx[1]); CHECK_EQ_I(rx[0], rx[1]);
        CHECK(ha[0].on && ho[0].on); CHECK(ha[0].all != ha[1].all); CHECK(ho[0].all != ho[1].all);
        CHECK_EQ_I(ha[0].after, ha[1].after); CHECK_EQ_I(ho[0].after, ho[1].after);
        CHECK_EQ_I(bits[0][0], bits[1][0]); CHECK_EQ_I(bits[0][1], bits[1][1]);
        printf("  %s, %s: %d sym/s, %d / %d bit/s, from Phase 3 on %s\n", W[i].what, M[j].what, sr[1], tx[1], rx[1],
               ha[0].after == ha[1].after && ho[0].after == ho[1].after ? "the same samples" : "OTHER SAMPLES");
    }
    hh_from_training = 0;
}

/* ---------------- case 7: narrow lines ---------------- */
#define NTAP 63
/* a channel that ends at fc Hz (-6 dB there; some 200 Hz from the last of
 * the pass band to -40 dB) */
static void lowpass(double *h, double fc)
{
    double sum = 0;
    int i;
    for (i = 0; i < NTAP; i++) {
        double t = i - NTAP / 2, w = 0.54 + 0.46 * cos(3.14159265358979 * t / (NTAP / 2 + 1));
        h[i] = w * (t == 0 ? 2 * fc / 8000 : sin(6.283185307179586 * fc / 8000 * t) / (3.14159265358979 * t));
        sum += h[i];
    }
    for (i = 0; i < NTAP; i++) h[i] /= sum;
}

static void narrow(void)
{
    static const struct { double fc, noise; int sr; } W[] = {
        { 2850, 0, 2400 }, { 2950, 0, 2743 }, { 3050, 0, 2743 }, { 3050, 50, 2743 }, { 3150, 100, 2743 }, { 3150, 20, 2800 },
        { 3200, 50, 2800 }, { 3300, 0, 3000 } };
    static double h[NTAP];
    line34_cfg lc;
    size_t i;
    for (i = 0; i < sizeof W / sizeof W[0]; i++) {
        int sum[2], sr[2], on;
        for (on = 0; on < 2; on++) {
            line_base(&lc, 1); lowpass(h, W[i].fc);
            lc.loop = h; lc.nloop = NTAP; lc.noise = W[i].noise;
            a_sr_on = o_sr_on = on ? P2N_SR_27XX : 0;
            orig_start(&lc, 1, 0, 0, 0, 0);
            a_sr_on = o_sr_on = 0;
            CHECK_EQ_I(orig_to_data(30000), 1);
            sr[on] = O.e.v34.dx.cfg.sym_rate; sum[on] = O.bitrate + O.rx_bitrate;
            CHECK_EQ_I(orig_retrains(&O), 0);
            orig_data_ok(5);
            printf("  ends at %.0f Hz, noise %.0f, 2743 and 2800 %s: %d sym/s, %d / %d bit/s\n", W[i].fc, W[i].noise,
                   on ? "on " : "off", sr[on], O.bitrate, O.rx_bitrate);
        }
        CHECK_EQ_I(sr[1], W[i].sr);
        if (sr[1] == 2743 || sr[1] == 2800) CHECK(sum[1] > sum[0]); else { CHECK_EQ_I(sr[1], sr[0]); CHECK_EQ_I(sum[1], sum[0]); }
    }
}

/* ---------------- case 8: clocks, what the caller asks, a caller with one rate ---------------- */
static void lines(void)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int k, s, j;
    for (k = 0; k < 2; k++) {
        /* the caller's clock 100 ppm either way, 20 s of data, both roles */
        for (s = -1; s <= 1; s += 2) {
            line_base(&lc, 1); lc.ppm = 100.0 * s;
            memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.sr_mask = 1 << (k + 1);
            peer_all(&pc); pc.dx.max_rx_rate = pc.dx.max_tx_rate = 26400;
            ans_start(&lc, &ac, &pc);
            CHECK_EQ_I(ans_to_data(25000), 1);
            CHECK_EQ_I(A.m.dx.cfg.sym_rate, SR[k]);
            ans_data_ok(20, NULL, NULL);
            CHECK_EQ_I(A.m.dx.n_reneg, 0); CHECK_EQ_I(A.m.retrains, 0);
            printf("  answering at %d, caller's clock %+d ppm: 20 s at %d / %d bit/s, no errors\n", SR[k], 100 * s,
                   A.m.dx.tx_rate, A.m.dx.rx_rate);
            orig_start_27xx(&lc, 1, 0);
            CHECK_EQ_I(orig_to_data_sr(30000, 1 << (k + 1)), 1);
            CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, SR[k]);
            orig_data_ok(20);
            CHECK_EQ_I(orig_retrains(&O), 0);
            printf("  calling at %d, our clock %+d ppm: 20 s at %d / %d bit/s, no errors\n", SR[k], 100 * s, O.bitrate, O.rx_bitrate);
        }
        /* either carrier of Table 2, a pre-emphasis filter, power reduction,
         * 16-point training, 64 states, the non-linear encoder, shaping and
         * a precoder, as the caller asks */
        for (j = 0; j < 2; j++) {
            line_base(&lc, 1);
            memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.sr_mask = 1 << (k + 1);
            peer_all(&pc);
            pc.p2.preemph[k + 1] = 6; pc.p2.min_pwr_red = 2; pc.p2.hi_carrier_mask = j << (k + 1);
            pc.dx.max_rx_rate = pc.dx.max_tx_rate = 21600;
            pc.dx.ask_16pt = 1; pc.dx.ask_trellis = 2; pc.dx.ask_nonlinear = 1; pc.dx.ask_shaping = 1;
            pc.dx.ask_h[0][0] = 3277; pc.dx.ask_h[0][1] = -1638; pc.dx.ask_h[1][0] = -819;
            ans_start(&lc, &ac, &pc);
            CHECK_EQ_I(ans_to_data(25000), 1);
            CHECK_EQ_I(A.m.dx.cfg.sym_rate, SR[k]);
            CHECK_EQ_I(A.m.dx.cfg.tx_preemph, 6); CHECK_EQ_I(A.m.dx.cfg.tx_pwr_red, 2);
            CHECK_EQ_I(A.m.dx.cfg.tx_car_num * (j ? 3 : 5), A.m.dx.cfg.tx_car_den * (j ? 2 : 3));
            CHECK_EQ_I(A.m.dx.far_16pt, 1); CHECK_EQ_I(A.m.dx.tpar.cfg.trellis, 2);
            CHECK_EQ_I(A.m.dx.tpar.cfg.nonlinear, 1); CHECK_EQ_I(A.m.dx.tpar.cfg.expanded, 1);
            CHECK_EQ_I(A.m.dx.tpar.cfg.h[0][0], 3277);
            ans_data_ok(4, NULL, NULL);
            printf("  caller asks for everything at %d, %s carrier: %d / %d bit/s, no errors\n", SR[k], j ? "high" : "low",
                   A.m.dx.tx_rate, A.m.dx.rx_rate);
        }
        /* a caller with no other optional symbol rate, whose INFO1c allows
         * 2400 not: our choice among all six */
        line_base(&lc, 1);
        memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.sr_mask = P2N_SR_DEFAULT | P2N_SR_27XX;
        v34peer_default(&pc, 3000);
        pc.p2.info0c.lo3000 = pc.p2.info0c.hi3000 = pc.p2.info0c.lo3200 = pc.p2.info0c.hi3200 = 0;
        if (k) pc.p2.info0c.sr2800 = 1; else pc.p2.info0c.sr2743 = 1;
        for (j = 0; j < 6; j++) if (j != k + 1) pc.p2.max_rate[j] = 0;
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        CHECK_EQ_I(A.m.dx.cfg.sym_rate, SR[k]); CHECK_EQ_I(C.dx.cfg.sym_rate, SR[k]);
        ans_data_ok(4, NULL, NULL);
        printf("  a caller with %d alone: %d / %d bit/s, no errors\n", SR[k], A.m.dx.tx_rate, A.m.dx.rx_rate);
        /* ... which it says it has not (its INFO0c bit 0, a rate projected
         * all the same): nothing to take */
        pc.p2.info0c.sr2743 = pc.p2.info0c.sr2800 = 0;
        ans_start(&lc, &ac, &pc);
        while (L.n < 8000L * 12 && !(A.phase == 1 && A.m.state != V34A_PHASE2)) ans_run(8);
        CHECK(A.m.state != V34A_TRAINING);
    }
}

/* ---------------- case 9: renegotiation and retrain ---------------- */
static void reneg(void)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int k, r0;
    line_base(&lc, 1);
    for (k = 0; k < 2; k++) {
        memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.sr_mask = 1 << (k + 1);
        peer_all(&pc); pc.dx.max_rx_rate = pc.dx.max_tx_rate = 26400;
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        r0 = A.m.dx.rx_rate;
        CHECK_EQ_I(v34ans_renegotiate(&A.m, 14400), 0);
        ans_run(8000L * 2);
        CHECK_EQ_I(A.m.dx.rx_rate, 14400); CHECK_EQ_I(C.dx.tx_rate, 14400);
        ans_data_ok(3, NULL, NULL);
        CHECK_EQ_I(v34dx_renegotiate(&C.dx, 16800), 0);
        ans_run(8000L * 2);
        CHECK_EQ_I(A.m.dx.tx_rate, 16800); CHECK_EQ_I(C.dx.rx_rate, 16800);
        ans_data_ok(3, NULL, NULL);
        CHECK_EQ_I(v34ans_renegotiate(&A.m, r0), 0);
        ans_run(8000L * 2);
        CHECK_EQ_I(A.m.dx.rx_rate, r0);         /* the line is as good as it was */
        ans_data_ok(3, NULL, NULL);
        CHECK_EQ_I(A.m.retrains, 0);
        printf("  answering at %d: rx %d -> 14400 -> %d, tx -> 16800, no errors\n", SR[k], r0, A.m.dx.rx_rate);
        CHECK_EQ_I(v34ans_retrain(&A.m), 0);
        ans_run(2400);
        CHECK_EQ_I(ans_to_data(25000), 1);
        CHECK_EQ_I(A.m.retrains, 1); CHECK_EQ_I(A.m.connects, 2); CHECK_EQ_I(A.m.dx.cfg.sym_rate, SR[k]);
        ans_data_ok(3, NULL, NULL);
        printf("  retrained: %d sym/s, %d / %d bit/s, no errors\n", A.m.dx.cfg.sym_rate, A.m.dx.tx_rate, A.m.dx.rx_rate);

        orig_start_27xx(&lc, 1, 0);
        CHECK_EQ_I(orig_to_data_sr(30000, 1 << (k + 1)), 1);
        CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, SR[k]);
        CHECK_EQ_I(orig_renegotiate(&O, 16800), 0);
        orig_run(8000L * 2);
        CHECK_EQ_I(O.rx_bitrate, 16800); CHECK_EQ_I(AA.bitrate, 16800);
        orig_data_ok(3);
        CHECK_EQ_I(orig_retrain(&O), 0);
        orig_run_sr(2400, 1 << (k + 1));
        CHECK_EQ_I(orig_to_data_sr(30000, 1 << (k + 1)), 1);
        CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, SR[k]); CHECK_EQ_I(orig_retrains(&O), 1);
        orig_data_ok(3);
        printf("  calling: renegotiated to 16800 and retrained at %d, %d / %d bit/s\n", O.e.v34.dx.cfg.sym_rate, O.bitrate, O.rx_bitrate);
    }
}

int main(int argc, char **argv)
{
    const int only = t_case_arg(argc, argv, NCASES);
    if (T_CASE(only, CASE_UNITS)) units();
    if (T_CASE(only, CASE_ANS_MU)) ans_rates(1);
    if (T_CASE(only, CASE_ANS_A)) ans_rates(2);
    if (T_CASE(only, CASE_ORIG_MU)) orig_rates(1);
    if (T_CASE(only, CASE_ORIG_A)) orig_rates(2);
    if (T_CASE(only, CASE_SAME)) same();
    if (T_CASE(only, CASE_NARROW)) narrow();
    if (T_CASE(only, CASE_LINE)) lines();
    if (T_CASE(only, CASE_RENEG)) reneg();
    T_REPORT("test_v34_27xx");
}
