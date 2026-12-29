/* V.34 at 3429 symbols a second (0.8.0 F19, on by default): the modulator,
 * the receiver core and the S detector at 24000 / 7; whole calls at 3429 at
 * every data signalling rate 4800 ... 33600 through G.711 mu-law and
 * A-law, answering (modem/v34ans against the test peer sim/v34peer) and
 * calling (modem/orig against the library's answerer, modem/answer);
 * precoder, pre-emphasis and the caller's clock at 3429; renegotiation and
 * retrain at 3429; K56flex keeping 3200; long bad runs that are no slip
 * still stepping the rate down, and garbage that never stops ending in a
 * retrain; and the opt-out
 * (ANS_MODE_V34_NO_3429, ORIG_OPT_V34_NO_3429: V90M_OPT_V34_NO_3429), and a
 * far end that does not allow 3429, against the hashes of two calls made
 * before 3429 existed (0.8.0 int-080 + F20/F4/F13, 25f6144). With x2
 * offered (0.8.2, cases 13 and 14) a V.34 caller, ours and the test peer,
 * gets 3429 as without x2; the opt-out, and a caller without 3429, against
 * the hashes of the same calls made before (b7b0541). */
#include <stdio.h>
#include "test.h"
#include "dxline.h"
#include "line34.h"
#include "../modem/v34mod.h"
#include "../modem/v34sr.h"
#include "../modem/qamrx.h"
#include "../modem/v34train.h"
#include "../modem/v8ans.h"
#include "../modem/v8msg.h"
#include "../modem/v34ans.h"
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "../sim/v34peer.h"

#define NCASES 15
#define CASE_UNITS     1
#define CASE_ANS_MU    2
#define CASE_ANS_A     3
#define CASE_ORIG_MU   4
#define CASE_ORIG_A    5
#define CASE_SAME      6
#define CASE_LINE      7
#define CASE_K56_RENEG 8
#define CASE_LONG_RUNS 9
#define CASE_GARBAGE   10
#define CASE_SPACED    11
#define CASE_HOLES     12
#define CASE_X2_ORIG   13
#define CASE_X2_PEER   14
#define CASE_START     15

/* FNV-1a over 16-bit samples; `after` from the first sample `from` says so */
typedef struct { uint32_t all, after; int on; } hh_t;
static void hh_init(hh_t *h) { h->all = h->after = 2166136261u; h->on = 0; }
static void hh(hh_t *h, int16_t s, int from)
{
    h->all = (h->all ^ (uint16_t)s) * 16777619u;
    if (from) h->on = 1;
    if (h->on) h->after = (h->after ^ (uint16_t)s) * 16777619u;
}

/* ---------------- the answering side: V.8, then v34ans ---------------- */
typedef struct { v8ans_t v8; v34ans_t m; v34ans_cfg cfg; int phase; } ans_t;
static ans_t A; static v34peer_t C; static line34_t L; static bend_t UA, UC; static hh_t HA, HC;

/* noise bursts into the answerer (case 9): from sample burst_from on,
 * burst_len samples of it every burst_period, RMS burst_rms */
static long burst_from = -1, burst_len, burst_period; static double burst_rms; static rng_t burst_rng;
/* (case 12) a hole in the far signal the answerer hears, hole_len samples
 * from hole_at in each burst_period (burst_period - hole_len: just before
 * the burst), as silence or comfort noise at RMS hole_rms; our echo stays */
static long hole_len, hole_at; static double hole_rms;
static int16_t a_tick(void *u, int16_t rx)
{
    ans_t *a = (ans_t *)u;
    int16_t tx = 0;
    if (burst_from >= 0 && L.n >= burst_from && (L.n - burst_from) % burst_period < burst_len) {
        double v = rx + burst_rms * rng_gauss(&burst_rng);
        rx = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (burst_from >= 0 && hole_len > 0 && L.n >= burst_from) {
        /* the far signal muted (the line's mute, before our echo is added:
         * what our canceller works on keeps the echo) over the next hole;
         * comfort noise in it, the far signal replaced */
        long ph = (L.n - burst_from) % burst_period, start = L.n - ph + hole_at;
        if (start + hole_len <= L.n) start += burst_period;
        L.c.mute_ca_from = start; L.c.mute_ca_to = start + hole_len;
        if (hole_rms > 0 && L.n > start && L.n <= start + hole_len) {
            double v = rx + hole_rms * rng_gauss(&burst_rng);
            rx = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    if (a->phase == 0) {
        if (v8ans_tick(&a->v8, rx, &tx) == V8A_DONE) {
            if (a->v8.result == V8A_RES_OK && a->v8.selected == 1) { v34ans_init(&a->m, &a->cfg); a->phase = 1; }
            else a->phase = 2;
        }
    } else if (a->phase == 1) {
        tx = v34ans_tick(&a->m, rx);
    }
    hh(&HA, tx, a->phase == 1 && a->m.p2.state != P2N_INFO0);
    return tx;
}
static int16_t c_tick(void *u, int16_t rx) { int16_t t = v34peer_tick((v34peer_t *)u, rx); hh(&HC, t, 0); return t; }

static void ans_start(const line34_cfg *lc, v34ans_cfg *ac, v34peer_cfg *pc)
{
    v8_menu_t local;
    memset(&A, 0, sizeof A);
    bend_init(&UA, &A.m.dx, 0xACE1, 0xBEEF1); bend_init(&UC, &C.dx, 0xBEEF1, 0xACE1);
    ac->getbit = bend_get; ac->putbit = bend_put; ac->user = &UA;
    pc->dx.getbit = bend_get; pc->dx.putbit = bend_put; pc->dx.user = &UC;
    A.cfg = *ac;
    memset(&local, 0, sizeof local);
    local.call_function = V8_CALLF_DATA; local.modes = V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21; local.n_mod_octets = 3;
    local.has_pcm = 1; local.pcm = V8_PCM_DIGITAL;
    v8ans_init(&A.v8, 8000, (int16_t)(ac->level * 181 / 128), &local);
    v34peer_init(&C, pc); line34_init(&L, lc);
    hh_init(&HA); hh_init(&HC);
}

/* force_n > 0: both ends' MPs ask force_n x 2400 for what they receive,
 * set as the MPs are made at the end of Phase 4's TRN (v34dx's
 * set_mp_limits, between the measure and the MP's first bit), where TRN's
 * rule (its 3 dB in hand) gives less: through G.711 at this level it stops
 * at 28800 or 31200, so that 31200 and 33600 are carried through the codec
 * all the same (the engines and the line under test there, not the rule).
 * past: how many MPs the rule alone would have left lower */
static int force_n, past;
static void top_mp(v34dx_t *d)
{
    uint8_t *rx;
    if (!force_n || d->state != DX_P4_MP || !d->tx_next || d->in_reneg) return;
    rx = d->cfg.answer ? &d->mp.max_ca : &d->mp.max_ac;
    if (*rx < force_n) { *rx = (uint8_t)force_n; past++; }
}

static void ans_run(long samples)
{
    long i;
    for (i = 0; i < samples; i++) {
        (void)line34_step(&L, a_tick, &A, c_tick, &C);
        if (A.m.dx.tx_starts == 0) UA.seen_tx = 0;
        if (A.m.dx.rx_starts == 0) UA.seen_rx = 0;
        if (C.dx.tx_starts == 0) UC.seen_tx = 0;
        if (C.dx.rx_starts == 0) UC.seen_rx = 0;
        top_mp(&A.m.dx); top_mp(&C.dx);
    }
}

static int ans_to_data(int max_ms)
{
    long end = L.n + 8L * max_ms;
    while (L.n < end) {
        ans_run(8);
        if (A.phase == 1 && A.m.state == V34A_DATA && C.state == VP_DATA) return 1;
        if (A.phase == 2 || (A.phase == 1 && A.m.state == V34A_ENDED) || C.state == VP_ENDED) return 0;
    }
    return 0;
}

/* a caller that offers 3429 as a V.34 modem with it does: supported, and
 * its transmitter may send it (INFO0c bits 14 and 19) */
static void peer_3429(v34peer_cfg *pc)
{
    v34peer_default(pc, 3000);
    pc->p2.info0c.sr3429 = pc->p2.info0c.allow3429 = 1;
}

/* data both ways for secs seconds: every bit, none wrong */
static void ans_data_ok(int secs, long *bits_a, long *bits_c)
{
    UA.sink.n = UA.sink.errs = UC.sink.n = UC.sink.errs = 0;
    ans_run(8000L * secs);
    CHECK_EQ_I(A.m.state, V34A_DATA); CHECK_EQ_I(C.state, VP_DATA);
    CHECK(UA.sink.n > (long)(secs - 1) * A.m.dx.rx_rate); CHECK(UC.sink.n > (long)(secs - 1) * A.m.dx.tx_rate);
    CHECK_EQ_I(UA.sink.errs, 0); CHECK_EQ_I(UC.sink.errs, 0);
    if (bits_a) *bits_a = UA.sink.n;
    if (bits_c) *bits_c = UC.sink.n;
}

/* ---------------- the calling side: modem/orig against modem/answer ---------------- */
static answer_t AA; static orig_t O; static bend_t U2a, U2o; static hh_t H2a, H2o;

static int16_t aa_tick(void *u, int16_t rx)
{
    int16_t t = answer_tick((answer_t *)u, rx);
    hh(&H2a, t, AA.phase == ANS_V34 && AA.v34.state == V34A_PHASE2 && AA.v34.p2.state != P2N_INFO0);
    return t;
}
static int16_t o_tick(void *u, int16_t rx)
{
    int16_t t = orig_tick((orig_t *)u, rx);
    hh(&H2o, t, O.phase == ORIG_V34 && O.e.v34.p2.state != P2L_INFO0);
    return t;
}

#define MODES (V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21)

static void orig_start(const line34_cfg *lc, int law, int o_law, unsigned a_modes, unsigned o_opts, int max_bps)
{
    answer_cfg ac; orig_cfg oc;
    memset(&AA, 0, sizeof AA); memset(&O, 0, sizeof O);
    bend_init(&U2a, &AA.v34.dx, 0xACE1, 0xBEEF1); bend_init(&U2o, &O.e.v34.dx, 0xBEEF1, 0xACE1);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = MODES | a_modes; ac.getbit = bend_get; ac.putbit = bend_put; ac.user = &U2a;
    answer_init(&AA, &ac);
    if (law == 2) { p2d_cfg pc = AA.p2cfg; pc.alaw = 1; answer_v90_cfg(&AA, &pc); }
    answer_v90_line(&AA, lc->io_delay, max_bps, max_bps);
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = MODES; oc.getbit = bend_get; oc.putbit = bend_put; oc.user = &U2o;
    oc.law = o_law; oc.opts = o_opts; oc.max_tx_bps = oc.max_rx_bps = max_bps;
    orig_init(&O, &oc);
    line34_init(&L, lc);
    hh_init(&H2a); hh_init(&H2o);
}

static void orig_run(long samples)
{
    long i;
    for (i = 0; i < samples; i++) {
        (void)line34_step(&L, aa_tick, &AA, o_tick, &O);
        if (AA.v34.dx.tx_starts == 0) U2a.seen_tx = 0;
        if (AA.v34.dx.rx_starts == 0) U2a.seen_rx = 0;
        if (O.e.v34.dx.tx_starts == 0) U2o.seen_tx = 0;
        if (O.e.v34.dx.rx_starts == 0) U2o.seen_rx = 0;
        top_mp(&AA.v34.dx);
        if (O.phase == ORIG_V34) top_mp(&O.e.v34.dx);
    }
}

static int both_moving(void) { return O.connected && orig_moving(&O) && AA.connected && answer_moving(&AA); }

static int orig_to_data(int max_ms)
{
    long end = L.n + 8L * max_ms;
    while (L.n < end) {
        orig_run(8);
        if (both_moving()) return 1;
        if (AA.phase == ANS_FAILED || O.phase == ORIG_FAILED) return 0;
    }
    return 0;
}

static void orig_data_ok(int secs)
{
    U2a.sink.n = U2a.sink.errs = U2o.sink.n = U2o.sink.errs = 0;
    orig_run(8000L * secs);
    CHECK_EQ_I(both_moving(), 1);
    CHECK(U2a.sink.n > (long)(secs - 1) * O.bitrate); CHECK(U2o.sink.n > (long)(secs - 1) * O.rx_bitrate);
    CHECK_EQ_I(U2a.sink.errs, 0); CHECK_EQ_I(U2o.sink.errs, 0);
}

/* the lines: test_v34call's base (mu-law or A-law at the answerer, 3 ms
 * each way, an echo at each end), and test_orig_v34's real one (20 ms each
 * way, noise 40 dB down, the caller's clock 100 ppm slow, 1 Hz of carrier
 * shift each way) */
static void line_base(line34_cfg *lc, int law)
{
    memset(lc, 0, sizeof *lc);
    lc->law = law; lc->d_ca = 24; lc->d_ac = 20; lc->gain = 0.5; lc->echo_a = 0.3; lc->echo_c = 0.3;
}
static void line_real(line34_cfg *lc)
{
    memset(lc, 0, sizeof *lc);
    lc->law = 1; lc->d_ca = 160; lc->d_ac = 160; lc->gain = 0.5; lc->echo_a = 0.3; lc->echo_c = 0.3;
    lc->noise = 15.0; lc->ppm = -100; lc->foff_ca = 1.0; lc->foff_ac = -1.0;
}

/* ---------------- case 15: the first rate, call after call ---------------- */
/* a line some 0.6 dB better than 33600 asks for at the caller: the rate is
 * the same in every call, whatever the noise */
static void first_rate(void)
{
    int s, low = 0;
    printf("the first rate over 100 calls, mu-law and noise\n");
    for (s = 0; s < 100; s++) {
        line34_cfg lc;
        line_base(&lc, 1);
        lc.gain = 1; lc.echo_a = lc.echo_c = 0; lc.noise = 14;
        lc.d_ca = 100 + s % 97; lc.d_ac = 80 + s * 31 % 89;
        orig_start(&lc, 1, 1, 0, 0, 0);
        rng_seed(&L.rng, (uint32_t)s * 7919 + 1);
        CHECK_EQ_I(orig_to_data(20000), 1);
        if (O.rx_bitrate < 33600 || O.bitrate < 33600) low++;
    }
    printf("  under 33600: %d\n", low);
    CHECK_EQ_I(low, 0);
}

/* ---------------- case 1: the signal path at 3429 ---------------- */
static void units(void)
{
    v34mod_t m; qamrx_t r; sdet_t d;
    int pre, k, n, syms, ev_at = -1;
    double pw = 0;
    /* 24000 / 7, exact */
    CHECK_EQ_I(v34sr_num(3429), 24000); CHECK_EQ_I(v34sr_den(3429), 7);
    CHECK_EQ_I(v34sr_num(3200), 3200); CHECK_EQ_I(v34sr_den(3200), 1);
    /* the modulator: every filter, the one carrier (4/7: 1959 Hz) */
    for (pre = 0; pre <= 10; pre++) CHECK_EQ_I(v34mod_init(&m, 3429, 4, 7, pre, 3000, 0), 0);
    CHECK_EQ_I(v34mod_init(&m, 3429, 4, 7, 0, 3000, 0), 0);
    /* three symbols in seven samples, for ever: 24000 symbols in 7 s */
    for (n = 0, syms = 0; n < 56000; n++) {
        if (v34mod_due(&m)) { v34mod_put(&m, (n & 1) ? V34MOD_REF : -V34MOD_REF, (n & 2) ? V34MOD_REF : -V34MOD_REF); syms++; }
        { int16_t y = v34mod_tick(&m); if (n >= 8000) pw += (double)y * y; }
    }
    CHECK_EQ_I(syms, 24000);
    /* the carrier, 12 / 49 of a turn a sample (1959.18 Hz), within the
     * truncation of one step */
    CHECK(fabs((double)m.dph * 49.0 - 12.0 * 4294967296.0) < 49.0);
    /* a 4-point signal leaves at the level */
    CHECK_NEAR(10 * log10(pw / 48000.0 / (3000.0 * 3000.0)), 0.0, 0.3);
    /* the pulse's delay: V34MOD_SPAN symbols of 7 / 3 samples */
    CHECK_EQ_I(v34mod_delay_q8(&m), (int32_t)((int64_t)V34MOD_SPAN * 8000 * 256 * 7 / 24000));
    /* the receiver core: 7 / 9 of a sample a T/3 output */
    qamrx_init(&r, 3429, 4, 7);
    CHECK_EQ_I(r.step, (int32_t)(((int64_t)7 << 24) / 9));
    qamrx_init(&r, 3200, 4, 7);
    CHECK_EQ_I(r.step, (int32_t)(((int64_t)8000 << 24) / 9600));
    /* S then S-bar at 3429, through the modulator: the detector's window
     * nulls the side lines (14 samples), and the transition is found
     * within a few symbols of where it is on the line */
    sdet_init(&d, 3429, 4, 7);
    CHECK_EQ_I(d.len, 14);
    CHECK_EQ_I(v34mod_init(&m, 3429, 4, 7, 0, 3000, 0), 0);
    {
        int sent = 0, sbar_at = -1;
        for (n = 0; n < 4000; n++) {
            int16_t y;
            if (v34mod_due(&m)) {
                int32_t re, im;
                if (sent < 256) v34_s(sent, 256, &re, &im); else v34_sbar((sent - 256) % V34_SBAR_LEN, &re, &im);
                if (sent == 256) sbar_at = n;
                v34mod_put(&m, re, im); sent++;
            }
            y = v34mod_tick(&m);
            if (sdet_tick(&d, y) && ev_at < 0) ev_at = n;
        }
        /* on the line one pulse delay after the tick that took it */
        k = ev_at - (sbar_at + V34MOD_SPAN * 7 / 3) - SDET_DELAY(&d);
        printf("  S / S-bar at 3429: found %d samples from where it is on the line\n", k);
        CHECK(ev_at > 0); CHECK(k > -8 && k < 8);
    }
}

/* ---------------- cases 2, 3: answering at every rate ---------------- */
static void ans_rates(int law)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int n;
    line_base(&lc, law);
    for (n = 2; n <= 14; n++) {
        long ba, bc;
        memset(&ac, 0, sizeof ac);
        ac.level = 3000; ac.law = law; ac.max_rx_rate = ac.max_tx_rate = 2400 * n;
        peer_3429(&pc);
        pc.dx.max_rx_rate = pc.dx.max_tx_rate = 2400 * n;
        force_n = n >= 13 ? n : 0; past = 0;   /* (above) */
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        CHECK_EQ_I(A.m.p2.sym_rate, 3429); CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429); CHECK_EQ_I(C.dx.cfg.sym_rate, 3429);
        /* what each said of itself in INFO0 */
        CHECK_EQ_I(C.p2.info0a.sr3429, 1); CHECK_EQ_I(C.p2.info0a.allow3429, 1);
        CHECK_EQ_I(A.m.p2.info0c.sr3429, 1);
        CHECK_EQ_I(A.m.dx.tx_rate, 2400 * n); CHECK_EQ_I(A.m.dx.rx_rate, 2400 * n);
        CHECK_EQ_I(C.dx.tx_rate, 2400 * n); CHECK_EQ_I(C.dx.rx_rate, 2400 * n);
        CHECK_EQ_I(A.m.retrains, 0); CHECK_EQ_I(C.retrains, 0);
        force_n = 0;
        ans_data_ok(3, &ba, &bc);
        printf("  %s answering %5d bit/s both ways at %d%s: %ld / %ld bits, TRN %.1f / %.1f dB\n",
               law == 2 ? "A-law " : "mu-law", 2400 * n, A.m.dx.cfg.sym_rate, past ? " (MPs past the rule)" : "", ba, bc,
               A.m.dx.snr_db10 / 10.0, C.dx.snr_db10 / 10.0);
    }
}

/* ---------------- cases 4, 5: calling at every rate ---------------- */
static void orig_rates(int law)
{
    line34_cfg lc;
    int n;
    line_base(&lc, law);
    for (n = 2; n <= 14; n++) {
        force_n = n >= 13 ? n : 0; past = 0;
        orig_start(&lc, law, 0, 0, 0, 2400 * n);
        CHECK_EQ_I(orig_to_data(30000), 1);
        CHECK_EQ_I(O.phase, ORIG_V34); CHECK_EQ_I(AA.phase, ANS_V34);
        CHECK_EQ_I(O.e.v34.p2.sym_rate, 3429); CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429);
        CHECK_EQ_I(AA.v34.dx.cfg.sym_rate, 3429);
        CHECK_EQ_I(O.e.v34.p2.info0a.sr3429, 1); CHECK_EQ_I(AA.v34.p2.info0c.sr3429, 1);
        CHECK_EQ_I(O.bitrate, 2400 * n); CHECK_EQ_I(O.rx_bitrate, 2400 * n);
        CHECK_EQ_I(AA.bitrate, 2400 * n); CHECK_EQ_I(AA.rx_bitrate, 2400 * n);
        CHECK_EQ_I(orig_retrains(&O), 0);
        force_n = 0;
        orig_data_ok(3);
        printf("  %s calling   %5d bit/s both ways at %d%s: %ld / %ld bits, TRN %.1f / %.1f dB\n",
               law == 2 ? "A-law " : "mu-law", 2400 * n, O.e.v34.dx.cfg.sym_rate, past ? " (MPs past the rule)" : "",
               U2a.sink.n, U2o.sink.n, AA.v34.dx.snr_db10 / 10.0, O.e.v34.dx.snr_db10 / 10.0);
    }
}

/* ---------------- case 6: the same calls as before 3429 ---------------- */
/* 14 s of each call, recorded with V34DX_SNR0_DB10 67: the answerer's (A) and the
 * caller's (C, O) transmit hashes, "after" from the end of the sender's
 * INFO0 state, and the data bits each received */
#define S1_A_ALL   0xcfbeddafu
#define S1_A_AFTER 0x97e7ab09u
#define S1_C_ALL   0xfec0c1eau
#define S1_RX_A    189930L
#define S1_RX_C    190554L
#define S2_A_ALL   0x7d986383u
#define S2_A_AFTER 0xf916d075u
#define S2_O_ALL   0x19459756u
#define S2_O_AFTER 0x836b4f24u
#define S2_RX_A    144804L
#define S2_RX_O    159264L

static void s1(int opt_out)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    line_base(&lc, 1);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.law = 1;
    if (opt_out) ac.sr_mask = P2N_SR_2400 | P2N_SR_3000 | P2N_SR_3200;     /* as ans_v34_cfg sets it */
    v34peer_default(&pc, 3000);
    ans_start(&lc, &ac, &pc);
    UA.sink.n = UC.sink.n = 0;
    ans_run(8000L * 14);
}

static void s2(unsigned a_modes, unsigned o_opts)
{
    line34_cfg lc;
    line_real(&lc);
    orig_start(&lc, 1, 1, a_modes, o_opts, 0);
    orig_run(8000L * 14);
}

static void same(void)
{
    /* the opt-out at the answerer, a caller that does not allow 3429: the
     * whole call as before */
    s1(1);
    printf("  opt-out, answering: %d sym/s, A %08x after %08x, C %08x after %08x, bits %ld / %ld\n", A.m.dx.cfg.sym_rate,
           (unsigned)HA.all, (unsigned)HA.after, (unsigned)HC.all, (unsigned)HC.after, UA.sink.n, UC.sink.n);
    CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3200);
    CHECK_EQ_I(HA.all, S1_A_ALL); CHECK_EQ_I(HC.all, S1_C_ALL);
    CHECK_EQ_I(UA.sink.n, S1_RX_A); CHECK_EQ_I(UC.sink.n, S1_RX_C);
    /* 3429 on, the same caller (INFO0c without 3429): our INFO0a has bits
     * 14 and 19 now, and from its end on the call is the same */
    s1(0);
    printf("  3429 on, caller without it: %d sym/s, A %08x after %08x, C %08x after %08x, bits %ld / %ld\n", A.m.dx.cfg.sym_rate,
           (unsigned)HA.all, (unsigned)HA.after, (unsigned)HC.all, (unsigned)HC.after, UA.sink.n, UC.sink.n);
    CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3200);
    CHECK(HA.all != S1_A_ALL);
    CHECK_EQ_I(HA.after, S1_A_AFTER); CHECK_EQ_I(HC.all, S1_C_ALL);
    CHECK_EQ_I(UA.sink.n, S1_RX_A); CHECK_EQ_I(UC.sink.n, S1_RX_C);
    CHECK_EQ_I(C.p2.info0a.sr3429, 1); CHECK_EQ_I(C.p2.info0a.allow3429, 1);
    /* the opt-out at both ends of our own pair: as before */
    s2(ANS_MODE_V34_NO_3429, ORIG_OPT_V34_NO_3429);
    printf("  opt-out, both ends: %d sym/s, A %08x after %08x, O %08x after %08x, bits %ld / %ld\n", O.e.v34.dx.cfg.sym_rate,
           (unsigned)H2a.all, (unsigned)H2a.after, (unsigned)H2o.all, (unsigned)H2o.after, U2a.sink.n, U2o.sink.n);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3200);
    CHECK_EQ_I(H2a.all, S2_A_ALL); CHECK_EQ_I(H2a.after, S2_A_AFTER); CHECK_EQ_I(H2o.all, S2_O_ALL);
    CHECK_EQ_I(U2a.sink.n, S2_RX_A); CHECK_EQ_I(U2o.sink.n, S2_RX_O);
    CHECK_EQ_I(O.e.v34.p2.info0a.sr3429, 0); CHECK_EQ_I(AA.v34.p2.info0c.sr3429, 0);
    /* our caller (3429 on) and an answerer without it: the answerer's whole
     * call as before; ours from the end of its INFO0c */
    s2(ANS_MODE_V34_NO_3429, 0);
    printf("  3429 on, answerer without it: %d sym/s, A %08x after %08x, O %08x after %08x, bits %ld / %ld\n", O.e.v34.dx.cfg.sym_rate,
           (unsigned)H2a.all, (unsigned)H2a.after, (unsigned)H2o.all, (unsigned)H2o.after, U2a.sink.n, U2o.sink.n);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3200);
    CHECK_EQ_I(H2a.all, S2_A_ALL); CHECK(H2o.all != S2_O_ALL); CHECK_EQ_I(H2o.after, S2_O_AFTER);
    CHECK_EQ_I(U2a.sink.n, S2_RX_A); CHECK_EQ_I(U2o.sink.n, S2_RX_O);
    CHECK_EQ_I(AA.v34.p2.info0c.sr3429, 1); CHECK_EQ_I(AA.v34.p2.info0c.allow3429, 1);
    /* the same pair with 3429 on at both ends takes it */
    s2(0, 0);
    printf("  3429 on at both ends: %d sym/s, %d / %d bit/s\n", O.e.v34.dx.cfg.sym_rate, O.bitrate, O.rx_bitrate);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429);
    CHECK_EQ_I(both_moving(), 1);
}

/* ---------------- case 7: lines, clocks, what the caller asks ---------------- */
static void lines(void)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int k;
    /* no ceilings, a clean line, each codec: what the line gives at 3429 */
    for (k = 0; k < 3; k++) {
        line_base(&lc, k);
        memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = k;
        peer_3429(&pc);
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
        CHECK(A.m.dx.tx_rate >= (k ? 28800 : 33600)); CHECK(A.m.dx.rx_rate >= (k ? 28800 : 33600));
        ans_data_ok(4, NULL, NULL);
        printf("  answering, %s, no ceiling: %d / %d bit/s at %d\n", k == 0 ? "linear" : k == 1 ? "mu-law" : "A-law",
               A.m.dx.tx_rate, A.m.dx.rx_rate, A.m.dx.cfg.sym_rate);
    }
    /* the caller's clock 100 ppm either way, 20 s of data: the timing at
     * 24000 / 7 holds (the rounded 3429 was 125 ppm off) */
    for (k = -1; k <= 1; k += 2) {
        line_base(&lc, 1); lc.ppm = 100.0 * k;
        memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.max_rx_rate = ac.max_tx_rate = 28800;
        peer_3429(&pc);
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
        ans_data_ok(20, NULL, NULL);
        CHECK_EQ_I(A.m.dx.n_reneg, 0); CHECK_EQ_I(A.m.retrains, 0);
        printf("  caller's clock %+d ppm: 20 s at %d / %d bit/s, no errors\n", 100 * k, A.m.dx.tx_rate, A.m.dx.rx_rate);
    }
    /* the caller asks for a pre-emphasis filter, power reduction, 16-point
     * training, 64 states, the non-linear encoder, shaping and a precoder,
     * at 3429 */
    line_base(&lc, 1);
    memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.max_rx_rate = ac.max_tx_rate = 24000;
    peer_3429(&pc);
    pc.p2.preemph[5] = 6; pc.p2.min_pwr_red = 2;
    pc.dx.max_rx_rate = pc.dx.max_tx_rate = 24000;
    pc.dx.ask_16pt = 1; pc.dx.ask_trellis = 2; pc.dx.ask_nonlinear = 1; pc.dx.ask_shaping = 1;
    pc.dx.ask_h[0][0] = 3277; pc.dx.ask_h[0][1] = -1638; pc.dx.ask_h[1][0] = -819;
    ans_start(&lc, &ac, &pc);
    CHECK_EQ_I(ans_to_data(25000), 1);
    CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
    CHECK_EQ_I(A.m.dx.cfg.tx_preemph, 6); CHECK_EQ_I(A.m.dx.cfg.tx_pwr_red, 2);
    CHECK_EQ_I(A.m.dx.cfg.tx_car_num * 7, A.m.dx.cfg.tx_car_den * 4);
    CHECK_EQ_I(A.m.dx.far_16pt, 1); CHECK_EQ_I(A.m.dx.tpar.cfg.trellis, 2);
    CHECK_EQ_I(A.m.dx.tpar.cfg.nonlinear, 1); CHECK_EQ_I(A.m.dx.tpar.cfg.expanded, 1);
    CHECK_EQ_I(A.m.dx.tpar.cfg.h[0][0], 3277);
    ans_data_ok(4, NULL, NULL);
    printf("  caller asks for everything at 3429: %d / %d bit/s, no errors\n", A.m.dx.tx_rate, A.m.dx.rx_rate);
    /* our caller and our answerer on a line without a codec: 33600 up by
     * the rule itself; down our answerer sends codec values all the same
     * (answer.c: V.34 sends what a G.711 codec can carry), whose own
     * quantisation leaves the rule 31200 */
    line_base(&lc, 0);
    orig_start(&lc, 0, 0, 0, 0, 0);
    CHECK_EQ_I(orig_to_data(30000), 1);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429);
    CHECK_EQ_I(O.bitrate, 33600); CHECK(O.rx_bitrate >= 31200);
    orig_data_ok(4);
    printf("  calling, linear, no ceiling: %d / %d bit/s at %d\n", O.bitrate, O.rx_bitrate, O.e.v34.dx.cfg.sym_rate);
    /* our caller on test_orig_v34's real line (noise, 100 ppm, carrier shift) */
    line_real(&lc);
    orig_start(&lc, 1, 0, 0, 0, 0);
    CHECK_EQ_I(orig_to_data(30000), 1);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429);
    orig_data_ok(8);
    printf("  calling on a real line: %d sym/s, %d / %d bit/s, no errors\n", O.e.v34.dx.cfg.sym_rate, O.bitrate, O.rx_bitrate);
}

/* ---------------- case 8: K56flex keeps 3200; renegotiation and retrain at 3429 ---------------- */
static void k56_reneg(void)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int r0;
    /* a K56flex client taking it up (INFO1c's flag) that also offers 3429:
     * 3200 and the flagged INFO1a, as without 3429 */
    line_base(&lc, 1);
    memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1; ac.k56 = 1;
    peer_3429(&pc); pc.k56 = 1; pc.p2.k56 = P2C_K56_ACCEPT;
    ans_start(&lc, &ac, &pc);
    while (L.n < 8000L * 15 && !(A.phase == 1 && A.m.state != V34A_PHASE2)) ans_run(8);
    CHECK_EQ_I(A.m.state, V34A_K56); CHECK_EQ_I(A.m.p2.k56, 1); CHECK_EQ_I(A.m.p2.sym_rate, 3200);
    CHECK_EQ_I(A.m.p2.info1c.sr[5].max_rate > 0, 1);
    /* ... and one declining it (0x200): plain V.34, at 3429 */
    peer_3429(&pc); pc.k56 = 1; pc.p2.k56 = P2C_K56_DECLINE;
    ans_start(&lc, &ac, &pc);
    CHECK_EQ_I(ans_to_data(25000), 1);
    CHECK_EQ_I(A.m.p2.k56, 0); CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
    printf("  K56flex taken up: 3200 and the flag; declined: V.34 at %d\n", A.m.dx.cfg.sym_rate);

    /* renegotiation at 3429: ours down, the caller's up, ours back up */
    memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1;
    peer_3429(&pc);
    ans_start(&lc, &ac, &pc);
    CHECK_EQ_I(ans_to_data(25000), 1);
    CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
    r0 = A.m.dx.rx_rate;
    CHECK_EQ_I(v34ans_renegotiate(&A.m, 19200), 0);
    ans_run(8000L * 2);
    CHECK_EQ_I(A.m.state, V34A_DATA);
    CHECK_EQ_I(A.m.dx.rx_rate, 19200); CHECK_EQ_I(C.dx.tx_rate, 19200);
    ans_data_ok(3, NULL, NULL);
    CHECK_EQ_I(v34dx_renegotiate(&C.dx, 21600), 0);
    ans_run(8000L * 2);
    CHECK_EQ_I(A.m.state, V34A_DATA);
    CHECK_EQ_I(A.m.dx.tx_rate, 21600); CHECK_EQ_I(C.dx.rx_rate, 21600);
    ans_data_ok(3, NULL, NULL);
    CHECK_EQ_I(v34ans_renegotiate(&A.m, r0), 0);
    ans_run(8000L * 2);
    /* back up: what our receiver makes of the renegotiation's short TRN
     * (reneg_limits, the rule) decides, at most the ceiling asked */
    CHECK(A.m.dx.rx_rate <= r0 && A.m.dx.rx_rate >= r0 - 2400);
    ans_data_ok(3, NULL, NULL);
    CHECK_EQ_I(A.m.retrains, 0);
    printf("  renegotiated at 3429: rx %d -> 19200 -> %d, tx -> 21600, no errors\n", r0, A.m.dx.rx_rate);
    /* a retrain of ours: Phase 2 again, 3429 again */
    CHECK_EQ_I(v34ans_retrain(&A.m), 0);
    ans_run(2400);
    CHECK_EQ_I(ans_to_data(25000), 1);
    CHECK_EQ_I(A.m.retrains, 1); CHECK_EQ_I(A.m.connects, 2);
    CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
    ans_data_ok(3, NULL, NULL);
    printf("  retrained: %d sym/s, %d / %d bit/s, no errors\n", A.m.dx.cfg.sym_rate, A.m.dx.tx_rate, A.m.dx.rx_rate);
    /* our caller begins a renegotiation and a retrain at 3429 */
    orig_start(&lc, 1, 0, 0, 0, 0);
    CHECK_EQ_I(orig_to_data(30000), 1);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429);
    CHECK_EQ_I(orig_renegotiate(&O, 16800), 0);
    orig_run(8000L * 2);
    CHECK_EQ_I(O.rx_bitrate, 16800); CHECK_EQ_I(AA.bitrate, 16800);
    orig_data_ok(3);
    CHECK_EQ_I(orig_retrain(&O), 0);
    orig_run(2400);
    CHECK_EQ_I(orig_to_data(30000), 1);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429); CHECK_EQ_I(orig_retrains(&O), 1);
    orig_data_ok(3);
    printf("  calling: renegotiated to 16800 and retrained at %d, %d / %d bit/s\n", O.e.v34.dx.cfg.sym_rate, O.bitrate, O.rx_bitrate);
}

/* ---------------- case 9: long bad runs that are no slip ---------------- */
/* The error watch's alarm after an unbroken run of bad symbols may be a
 * slip's and is answered by a resync where the drop would come (0.8.0 F19
 * review), but a run with no hole in the signal at its start (no fill: no
 * slip's) only RESYNC_RUN times in a streak of alarms: noise bursts of 1 s
 * (15 dB under the signal: past every rate's limit, short of dead) every
 * 2.5 s, which make such a run each time and pass before the resync's B1,
 * still step the rate down, and below the lowest a retrain comes. Each
 * streak's resyncs are bounded (RESYNC_RUN bypasses, the others by the
 * rules before them) */
typedef struct { int r0, drops, most_between, renegs; } runs_t;
/* (ramp: the noise that many dB a second louder, to as loud as the signal) */
static void bad_runs(long len, long period, double down_db, double ramp, long secs, runs_t *o)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int last_drops = 0, last_reneg = 0;
    long end, from;
    memset(o, 0, sizeof *o);
    line_base(&lc, 1);
    memset(&ac, 0, sizeof ac); ac.level = 3000; ac.law = 1;
    peer_3429(&pc);
    ans_start(&lc, &ac, &pc);
    CHECK_EQ_I(ans_to_data(25000), 1);
    CHECK_EQ_I(A.m.dx.cfg.sym_rate, 3429);
    o->r0 = A.m.dx.rx_rate;
    rng_seed(&burst_rng, 4711);
    burst_from = L.n + 8000L * 2; burst_len = len; burst_period = period; burst_rms = 1500.0 / pow(10.0, down_db / 20.0);
    end = L.n + 8000L * secs; from = burst_from;
    while (L.n < end && A.m.state != V34A_ENDED && A.m.retrains == 0) {
        if (ramp > 0) { double db = down_db - ramp * (double)(L.n - from) / 8000.0; burst_rms = 1500.0 / pow(10.0, (db > 0 ? db : 0) / 20.0); }
        ans_run(8);
        if (A.m.dx.rate_drops != last_drops) {
            o->drops += A.m.dx.rate_drops > last_drops ? A.m.dx.rate_drops - last_drops : 0;
            last_drops = A.m.dx.rate_drops; last_reneg = A.m.dx.n_reneg;
        }
        if (A.m.dx.n_reneg - last_reneg > o->most_between) o->most_between = A.m.dx.n_reneg - last_reneg;
    }
    o->renegs = A.m.dx.n_reneg;
    burst_from = -1;
}

static void long_runs(void)
{
    runs_t o;
    bad_runs(8000, 20000, 15.0, 0, 90, &o);
    printf("  noise bursts 1 s in 2.5 s, 15 dB down, 88 s: from %d bit/s, %d drops, at most %d renegotiations between two;"
           " %s, %d bit/s\n", o.r0, o.drops, o.most_between,
           A.m.retrains ? "retrained" : A.m.state == V34A_ENDED ? "ended" : "in data", A.m.dx.rx_rate);
    CHECK(o.drops >= 2);
    CHECK(A.m.retrains >= 1 || A.m.state == V34A_ENDED || A.m.dx.rx_rate < o.r0);
    /* each streak of resyncs bounded: RESYNC_RUN taken for slips, the others by the rules before them */
    CHECK(o.most_between <= 2 * RESYNC_RUN + 2);
}

/* ---------------- case 10: garbage that never stops ---------------- */
/* A line gone to garbage that never clears, no slip anywhere: noise from 15
 * dB under the signal, 1 dB a second louder to as loud as the signal (each
 * rate's limit passed in turn, no hole in the signal), 120 s. The rate
 * steps down and a retrain (or the end) follows, the renegotiations
 * between two drops bounded. (Noise that holds still finds a rate it
 * allows, the lowest at 8 dB, and stays there; one that stays past the
 * lowest rate's limit is the dead watch's) */
static void garbage(void)
{
    runs_t o;
    bad_runs(8000, 8000, 15.0, 1.0, 120, &o);
    printf("  noise without a pause, 15 dB down and 1 dB a second louder: from %d bit/s, %d drops, at most %d"
           " renegotiations between two, %d in all; %s, %d bit/s\n", o.r0, o.drops, o.most_between, o.renegs,
           A.m.retrains ? "retrained" : A.m.state == V34A_ENDED ? "ended" : "in data", A.m.dx.rx_rate);
    CHECK(o.drops >= 1);
    CHECK(A.m.retrains >= 1 || A.m.state == V34A_ENDED);
    CHECK(o.most_between <= 2 * RESYNC_RUN + 2);
    CHECK(o.renegs <= (o.drops + 1) * (2 * RESYNC_RUN + 2));
}

/* ---------------- case 11: noise bursts that are no slip, spaced out ---------------- */
/* (0.8.0 follow-up review.) Bursts of 1 s, 15 dB under the signal, every
 * 2.4 to 6 s for 90 s: each makes an unbroken run of bad symbols that
 * leaves the receiver as a slip leaves it (out of lock until a resync),
 * but with no hole in the signal at its start. Taken for slips (the bypass
 * count started afresh after each resync that held) 1 s bursts every 3 to
 * 5 s were resynced at 31200 for the whole call, garbled a second in every
 * few. They keep F19's rule: where the alarms make a streak (under
 * RESYNC_GAP_MS apart) the rate steps down after RESYNC_RUN bypasses, as
 * F19 alone did; spaced wider (6 s) each alarm is a first one, answered by a
 * resync, as before F19 (a resync every 6 s, for the length of the call) */
static void spaced_bursts(void)
{
    static const long SP[] = { 19200, 20960, 24000, 28000, 32000, 40000, 48000 };
    size_t i;
    for (i = 0; i < sizeof SP / sizeof SP[0]; i++) {
        runs_t o;
        bad_runs(8000, SP[i], 15.0, 0, 90, &o);
        printf("  noise bursts 1 s every %ld.%02ld s, 15 dB down, 88 s: %d drops, %d renegotiations, at most %d between two;"
               " %s, %d bit/s\n", SP[i] / 8000, SP[i] % 8000 / 80, o.drops, o.renegs, o.most_between,
               A.m.retrains ? "retrained" : A.m.state == V34A_ENDED ? "ended" : "in data", A.m.dx.rx_rate);
        if (SP[i] <= 8000L * RESYNC_GAP_MS / 1000) {
            /* a streak: down a rate (or a retrain), each streak's resyncs bounded */
            CHECK(o.drops >= 1 || A.m.retrains >= 1 || A.m.state == V34A_ENDED);
            CHECK(A.m.retrains >= 1 || A.m.state == V34A_ENDED || A.m.dx.rx_rate < o.r0);
            CHECK(o.most_between <= 2 * RESYNC_RUN + 2);
        } else {
            /* each alarm a first one: a resync a burst, no more */
            CHECK(o.renegs <= 90 * 8000L / SP[i] + 1);
        }
    }
}

/* ---------------- case 12: a hole before each burst ---------------- */
/* (0.8.0 follow-up re-review.) Case 11's 1 s bursts every 3 s, 15 dB down,
 * each opened by a hole in what the answerer hears (the far signal, before
 * its echo canceller): 20 or 60 ms of silence or of comfort noise (RMS 50,
 * about -50 dBm0), as a bearer's fill would make. Each burst's run then
 * begins at a hole, as a slip's does, and is taken for a slip's; but the
 * slips' budget (RESYNC_BYP_*: 15 a minute, here 20 come) and their count of
 * resyncs that relapse bound it: the rate drops within 90 s (20 ms holes:
 * once, then back up; before the re-review's fix such a
 * stream never dropped, F19's rule granting what the budget refused). A
 * hole in the middle of a burst's run (0.5 s in) is no slip's: F19's rule,
 * as case 11 at 3 s */
static void holes(void)
{
    static const struct { long len, at; double rms; const char *what; } H[] = {
        { 160, -1, 0.0, "20 ms of silence before" }, { 480, -1, 0.0, "60 ms of silence before" },
        { 160, -1, 50.0, "20 ms of comfort noise before" }, { 480, -1, 50.0, "60 ms of comfort noise before" },
        { 160, 4000, 0.0, "20 ms of silence 0.5 s into" },
    };
    size_t i;
    for (i = 0; i < sizeof H / sizeof H[0]; i++) {
        runs_t o;
        hole_len = H[i].len; hole_at = H[i].at < 0 ? 24000 - H[i].len : H[i].at; hole_rms = H[i].rms;
        bad_runs(8000, 24000, 15.0, 0, 90, &o);
        hole_len = 0; L.c.mute_ca_from = L.c.mute_ca_to = 0;
        printf("  noise bursts 1 s every 3 s, 15 dB down, %s each, 88 s: %d drops, %d renegotiations, at most %d between"
               " two; %s, %d bit/s\n", H[i].what, o.drops, o.renegs, o.most_between,
               A.m.retrains ? "retrained" : A.m.state == V34A_ENDED ? "ended" : "in data", A.m.dx.rx_rate);
        CHECK(o.drops >= 1 || A.m.retrains >= 1 || A.m.state == V34A_ENDED);
        if (H[i].at >= 0) CHECK(A.m.retrains >= 1 || A.m.state == V34A_ENDED || A.m.dx.rx_rate < o.r0);   /* (no slip's: F19's rule, as case 11) */
    }
}

/* ---------------- case 13: x2 offered, our V.34 caller (0.8.2) ---------------- */
/* An answerer with x2 offered (ANS_MODE_X2: x2's JM, INFO0a with bits 23
 * and 24) sends its INFO0a before it can know whether the caller is an x2
 * client (the client's CM offers V.34 and no PCM, as any V.34 caller's
 * does; x2-facts.md "Phase 1"). From 0.8.2 that INFO0a says 3429 too, and
 * a caller that goes on as V.34 (INFO1c, no marker) gets it by the
 * probing, as without x2. 14 s of line_real's call, recorded with V34DX_SNR0_DB10 67: the
 * answerer's and the caller's transmit hashes, "after" from the end of
 * the sender's INFO0 state, and the data bits each received. S3: our
 * caller against the opt-out with x2 offered; S4: our caller without
 * 3429 against x2 offered */
#define S3_A_ALL   0xae89479eu
#define S3_O_ALL   0xe6f96a0cu
#define S3_RX_A    144804L
#define S3_RX_O    159264L
#define S4_A_ALL   0xae89479eu
#define S4_A_AFTER 0xf916d075u
#define S4_O_ALL   0x19459756u
#define S4_RX_A    144804L
#define S4_RX_O    159264L

static void x2_orig(void)
{
    static const struct { int law, force; const char *what; } X[] = {
        { 1, 14, "mu-law, MPs at 33600" }, { 1, 0, "mu-law, TRN's rule" }, { 0, 0, "no codec, TRN's rule" } };
    line34_cfg lc;
    size_t k;
    for (k = 0; k < sizeof X / sizeof X[0]; k++) {
        line_base(&lc, X[k].law);
        force_n = X[k].force; past = 0;
        orig_start(&lc, X[k].law, 0, ANS_MODE_X2, 0, 0);
        CHECK_EQ_I(orig_to_data(30000), 1);
        printf("  x2 offered, our V.34 caller, %s: %s, %d sym/s, %d / %d bit/s%s\n", X[k].what,
               v8ans_x2(&AA.v8) ? "x2's JM and INFO0a" : "NO x2 OFFER", O.e.v34.dx.cfg.sym_rate, O.bitrate,
               O.rx_bitrate, past ? " (MPs past the rule)" : "");
        /* x2 was offered: x2's JM, INFO0a with bits 23 and 24, and 3429 */
        CHECK_EQ_I(AA.x2_offered & ANS_X2_OFFERED, ANS_X2_OFFERED); CHECK_EQ_I(v8ans_x2(&AA.v8), 1);
        CHECK_EQ_I(O.e.v34.p2.info0a.cme, 1); CHECK_EQ_I(O.e.v34.p2.info0a.max_sr_diff, 4);
        CHECK_EQ_I(O.e.v34.p2.info0a.sr3429, 1); CHECK_EQ_I(O.e.v34.p2.info0a.allow3429, 1);
        /* ... and not taken: V.34 at 3429 */
        CHECK_EQ_I(AA.v34.p2.x2_marker, -1);
        CHECK_EQ_I(O.phase, ORIG_V34); CHECK_EQ_I(AA.phase, ANS_V34); CHECK_EQ_I(AA.modulation, ANS_MOD_V34);
        CHECK_EQ_I(AA.v34.p2.sym_rate, 3429); CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3429);
        CHECK_EQ_I(AA.v34.dx.cfg.sym_rate, 3429);
        if (X[k].force) { CHECK_EQ_I(O.bitrate, 33600); CHECK_EQ_I(O.rx_bitrate, 33600); }
        CHECK_EQ_I(AA.bitrate, O.rx_bitrate); CHECK_EQ_I(AA.rx_bitrate, O.bitrate);
        CHECK_EQ_I(orig_retrains(&O), 0);
        force_n = 0;
        orig_data_ok(3);
    }
    /* the opt-out with x2 offered: the call as before, sample for sample */
    s2(ANS_MODE_X2 | ANS_MODE_V34_NO_3429, 0);
    printf("  x2 offered, opt-out: %d sym/s, A %08x after %08x, O %08x after %08x, bits %ld / %ld\n",
           O.e.v34.dx.cfg.sym_rate, (unsigned)H2a.all, (unsigned)H2a.after, (unsigned)H2o.all, (unsigned)H2o.after,
           U2a.sink.n, U2o.sink.n);
    CHECK_EQ_I(v8ans_x2(&AA.v8), 1); CHECK_EQ_I(O.e.v34.p2.info0a.cme, 1);
    CHECK_EQ_I(O.e.v34.p2.info0a.sr3429, 0); CHECK_EQ_I(O.e.v34.p2.info0a.allow3429, 0);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3200);
    CHECK_EQ_I(H2a.all, S3_A_ALL); CHECK_EQ_I(H2o.all, S3_O_ALL);
    CHECK_EQ_I(U2a.sink.n, S3_RX_A); CHECK_EQ_I(U2o.sink.n, S3_RX_O);
    /* a caller without 3429 (INFO0c without bits 14 and 19): ours from the
     * end of our INFO0a as before, the caller's whole call as before */
    s2(ANS_MODE_X2, ORIG_OPT_V34_NO_3429);
    printf("  x2 offered, caller without 3429: %d sym/s, A %08x after %08x, O %08x after %08x, bits %ld / %ld\n",
           O.e.v34.dx.cfg.sym_rate, (unsigned)H2a.all, (unsigned)H2a.after, (unsigned)H2o.all, (unsigned)H2o.after,
           U2a.sink.n, U2o.sink.n);
    CHECK_EQ_I(O.e.v34.p2.info0a.sr3429, 1); CHECK_EQ_I(O.e.v34.p2.info0a.allow3429, 1);
    CHECK_EQ_I(O.e.v34.dx.cfg.sym_rate, 3200);
    CHECK(H2a.all != S4_A_ALL); CHECK_EQ_I(H2a.after, S4_A_AFTER); CHECK_EQ_I(H2o.all, S4_O_ALL);
    CHECK_EQ_I(U2a.sink.n, S4_RX_A); CHECK_EQ_I(U2o.sink.n, S4_RX_O);
}

/* ---------------- case 14: x2 offered, the test peer as the V.34 caller ---------------- */
/* v34ans with x2 (p2ans_cfg.x2: INFO0a bits 23 and 24, the marker hunted
 * after our L1) against sim/v34peer offering 3429: no marker comes, its
 * INFO1c does, and 3429 is taken, at 33600 both ways with the MPs past
 * the rule (as case 2); with the opt-out's mask, 3200 */
static void x2_peer(void)
{
    line34_cfg lc; v34ans_cfg ac; v34peer_cfg pc;
    int opt;
    line_base(&lc, 1);
    for (opt = 0; opt <= 1; opt++) {
        memset(&ac, 0, sizeof ac);
        ac.level = 3000; ac.law = 1; ac.x2 = 1;
        if (opt) ac.sr_mask = P2N_SR_2400 | P2N_SR_3000 | P2N_SR_3200;     /* as ans_v34_cfg sets it */
        peer_3429(&pc);
        force_n = opt ? 0 : 14; past = 0;
        ans_start(&lc, &ac, &pc);
        CHECK_EQ_I(ans_to_data(25000), 1);
        printf("  x2 offered%s, the test peer with 3429: %d sym/s, %d / %d bit/s%s\n", opt ? " (opt-out)" : "",
               A.m.dx.cfg.sym_rate, A.m.dx.tx_rate, A.m.dx.rx_rate, past ? " (MPs past the rule)" : "");
        CHECK_EQ_I(C.p2.info0a.cme, 1); CHECK_EQ_I(C.p2.info0a.max_sr_diff, 4);
        CHECK_EQ_I(C.p2.info0a.sr3429, !opt); CHECK_EQ_I(C.p2.info0a.allow3429, !opt);
        CHECK_EQ_I(A.m.p2.x2_marker, -1);
        CHECK_EQ_I(A.m.dx.cfg.sym_rate, opt ? 3200 : 3429); CHECK_EQ_I(C.dx.cfg.sym_rate, opt ? 3200 : 3429);
        if (!opt) {
            CHECK_EQ_I(A.m.dx.tx_rate, 33600); CHECK_EQ_I(A.m.dx.rx_rate, 33600);
            CHECK_EQ_I(C.dx.tx_rate, 33600); CHECK_EQ_I(C.dx.rx_rate, 33600);
        }
        CHECK_EQ_I(A.m.retrains, 0); CHECK_EQ_I(C.retrains, 0);
        force_n = 0;
        ans_data_ok(3, NULL, NULL);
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
    if (T_CASE(only, CASE_LINE)) lines();
    if (T_CASE(only, CASE_K56_RENEG)) k56_reneg();
    if (T_CASE(only, CASE_LONG_RUNS)) long_runs();
    if (T_CASE(only, CASE_GARBAGE)) garbage();
    if (T_CASE(only, CASE_SPACED)) spaced_bursts();
    if (T_CASE(only, CASE_HOLES)) holes();
    if (T_CASE(only, CASE_X2_ORIG)) x2_orig();
    if (T_CASE(only, CASE_X2_PEER)) x2_peer();
    if (T_CASE(only, CASE_START)) first_rate();
    T_REPORT("test_v34_3429");
}
