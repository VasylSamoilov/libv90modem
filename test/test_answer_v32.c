/* The answering modem (modem/answer) with a V.32bis caller (sim/v32call on
 * sim/v32line, mu-law at our side): through V.8, and a caller without V.8
 * that answers the answer tone with AA; data both ways, the rate ceiling,
 * our retrain, loss of the caller; and V.32bis not offered. V.32terbo
 * (ANS_V8_OPT_V32TERBO, issue #42): 19200 through V.8, AA and no V.8 at
 * all, the ceiling, and either end without it (14400). Our terbo answerer
 * falling back: a V.32bis caller (14400) and a V.32 one (sim/v32call made
 * V.32: 9600, V.32's R3 and E), with V.8, AA and no V.8 at all, callers
 * that miss our first reversal or two (sent again), and one that never
 * answers it (V32_ERR_NO_TONE 4 s after the first). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/answer.h"
#include "../sim/v8call.h"
#include "../sim/v32call.h"
#include "../sim/v32line.h"

/* 64 zeros, a one, then a pseudo-random stream; the checker finds the one */
typedef struct { uint32_t l; int n; } src_t;
typedef struct { uint32_t l; int zeros, synced; long bits, errs; } chk_t;
static int src_bit(void *u)
{
    src_t *s = u;
    if (s->n < 65) return s->n++ == 64;
    s->l = s->l * 1103515245u + 12345u;
    return (s->l >> 16) & 1;
}
static void chk_bit(void *u, int b)
{
    chk_t *c = u;
    if (!c->synced) {
        if (!b) c->zeros++;
        else { if (c->zeros >= 48) c->synced = 1; c->zeros = 0; }
        return;
    }
    c->l = c->l * 1103515245u + 12345u;
    c->bits++;
    c->errs += b != (int)((c->l >> 16) & 1);
}

static answer_t A; static v32call_t C; static v8call_t V8; static v32line_t L;
static src_t a_src, c_src; static chk_t a_chk, c_chk;
static int use_v8, mute; static long c_wait; static int16_t a_rx; static long now;

static void data_reset(void)
{
    memset(&a_src, 0, sizeof a_src); memset(&c_src, 0, sizeof c_src);
    memset(&a_chk, 0, sizeof a_chk); memset(&c_chk, 0, sizeof c_chk);
    a_src.l = c_chk.l = 1; c_src.l = a_chk.l = 7;
}

static int  a_get(void *u) { (void)u; return src_bit(&a_src); }
static void a_put(void *u, int b) { (void)u; chk_bit(&a_chk, b); }
static int  c_get(void *u) { (void)u; return src_bit(&c_src); }
static void c_put(void *u, int b) { (void)u; chk_bit(&c_chk, b); }

static double peer(void *u, double rx)
{
    (void)u;
    if (mute) return 0;
    if (use_v8 && V8.state != V8C_DONE) {
        int16_t tx = 0; long q = lrint(rx);
        v8call_tick(&V8, (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q), &tx);
        return tx;
    }
    if (c_wait > 0) { c_wait--; return 0; }
    return v32call_tick(&C, rx);
}

/* v8_opts: answer_cfg.v8_opts (ANS_V8_OPT_*); c_rates: the caller's */
static void start_opts(unsigned modes, int with_v8, int max_down, int max_up, unsigned v8_opts, unsigned c_rates)
{
    answer_cfg ac; vc_cfg cc; v32line_cfg lc; v8_menu_t cm;
    data_reset();
    memset(&lc, 0, sizeof lc);
    lc.mulaw = 1; lc.loss_db = 6; lc.delay = 200; lc.near_db = 15; lc.far_db = 20; lc.c_near_db = 15; lc.c_far_db = 20;
    lc.noise_a_dbm0 = -300; lc.noise_c_dbm0 = -300; lc.seed = 1;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = modes; ac.v8_opts = (uint16_t)v8_opts; ac.getbit = a_get; ac.putbit = a_put;
    answer_init(&A, &ac);
    answer_v90_line(&A, 0, max_down, max_up);
    memset(&cc, 0, sizeof cc);
    cc.level = 3000; cc.rates = c_rates; cc.trn_len = 1280; cc.getbit = c_get; cc.putbit = c_put; cc.user = NULL;
    v32call_init(&C, &cc);
    memset(&cm, 0, sizeof cm);
    cm.call_function = V8_CALLF_DATA; cm.modes = V8_MOD_V32 | V8_MOD_V22; cm.n_mod_octets = 3;
    v8call_init(&V8, 8000, 4243, &cm);
    v32line_init(&L, &lc);
    use_v8 = with_v8; mute = 0; c_wait = with_v8 ? 0 : 8000; a_rx = 0; now = 0;
}

static void start(unsigned modes, int with_v8, int max_down, int max_up)
{
    start_opts(modes, with_v8, max_down, max_up, 0, V32_RALL);
}

static void run(long samples)
{
    while (samples-- > 0) { a_rx = v32line_tick(&L, answer_tick(&A, a_rx), peer, NULL); now++; }
}

static int to_data(int max_ms)
{
    long end = now + 8L * max_ms;
    while (now < end) {
        run(8);
        if (A.connected && !A.retraining && C.connected && C.state == VCS_DATA) return 1;
        if (A.phase == ANS_FAILED || C.state == VCS_FAILED) return 0;
    }
    return 0;
}

/* V.32terbo through answer.c: data at `want` both ways for 3 s, no errors;
 * reported as V.32bis (no modulation of its own) at its bit rate. Returns
 * the rates our engine was given */
static unsigned terbo(const char *what, int with_v8, int max_down, unsigned v8_opts, unsigned c_rates, int want)
{
    const unsigned ALL = ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;
    int ok;
    start_opts(ALL, with_v8, max_down, 0, v8_opts, c_rates);
    ok = to_data(30000);
    CHECK_EQ_I(ok, 1);
    if (!ok) { printf("  %s: NO DATA\n", what); return 0; }
    run(8000L * 3);
    printf("  %s: %d / %d bit/s (our rates %02x; the caller heard R3 %04x, E %04x); %ld / %ld bits, %ld / %ld bad\n", what, A.bitrate, A.rx_bitrate,
           A.u.v32.cfg.rates, C.rate_word, C.e_word, c_chk.bits, a_chk.bits, c_chk.errs, a_chk.errs);
    CHECK_EQ_I(A.phase, ANS_V32); CHECK_EQ_I(A.used_v8, with_v8);
    CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS);
    CHECK_EQ_I(A.bitrate, want); CHECK_EQ_I(A.rx_bitrate, want);
    CHECK(a_chk.bits > (long)want * 2); CHECK(c_chk.bits > (long)want * 2);
    CHECK_EQ_I(a_chk.errs, 0); CHECK_EQ_I(c_chk.errs, 0);
    /* what our R3 and E said (want: 14400, 16800 or 19200; E words from
     * docs/v32terbo-spec.md, 14400's from V.32bis) */
    CHECK_EQ_I(v32_word_rates((uint16_t)C.rate_word), (int)(want == 19200 ? V32_R19200 : want == 16800 ? V32_R16800 : V32_R14400));
    CHECK_EQ_I((int)C.e_word, want == 19200 ? 0xF993 : want == 16800 ? 0xF995 : 0xF999);
    return A.u.v32.cfg.rates;
}

/* Our V.32terbo answerer (ANS_V8_OPT_V32TERBO) and a caller without it: a
 * V.32bis caller (all rates) or a V.32 one (v32call_set_v32: 4800 and
 * trellis-coded 9600, V.32's rate signals), with V.8, with AA in our
 * answer tone, or with no V.8 at all; `skip` of our reversals missed by
 * the caller (v32call_set_deaf). Data at the caller's best rate, `want`,
 * both ways for 3 s, no errors; no terbo rate in what the caller offered
 * or heard, and our R3 and E in the caller's own format (V.32's for a V.32
 * caller: B4 clear) */
static void fallback(const char *what, int with_v8, unsigned v8_opts, int v32, int skip, int want)
{
    const unsigned ALL = ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;
    unsigned rbit = want == 14400 ? V32_R14400 : want == 9600 ? V32_R9600 : V32_R4800;
    int ok;
    start_opts(ALL, with_v8, 0, 0, ANS_V8_OPT_V32TERBO | v8_opts, V32_RALL);
    if (v32) v32call_set_v32(&C);
    v32call_set_deaf(&C, 0, skip);
    ok = to_data(30000);
    CHECK_EQ_I(ok, 1);
    if (!ok) { printf("  %s: NO DATA (v32 state %d error %d, caller state %d)\n", what, A.u.v32.state, A.u.v32.error, C.state); return; }
    run(8000L * 3);
    printf("  %s: %d / %d bit/s, reversals repeated %d; caller's R2 %02x of our rates %02x, it heard R3 %04x, E %04x; %ld / %ld bits, %ld / %ld bad\n",
           what, A.bitrate, A.rx_bitrate, A.u.v32.rerev, A.u.v32.r2_rates, A.u.v32.cfg.rates, C.rate_word, C.e_word,
           c_chk.bits, a_chk.bits, c_chk.errs, a_chk.errs);
    CHECK_EQ_I(A.phase, ANS_V32); CHECK_EQ_I(A.used_v8, with_v8);
    CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS);
    CHECK_EQ_I(A.u.v32.cfg.rates, (int)(V32_RALL | V32_RTERBO));
    CHECK_EQ_I(A.bitrate, want); CHECK_EQ_I(A.rx_bitrate, want);
    CHECK(a_chk.bits > (long)want * 2); CHECK(c_chk.bits > (long)want * 2);
    CHECK_EQ_I(a_chk.errs, 0); CHECK_EQ_I(c_chk.errs, 0);
    CHECK_EQ_I(A.u.v32.rerev, skip);
    /* what the caller offered: its own rates, never terbo */
    CHECK_EQ_I(A.u.v32.r2_rates & V32_RTERBO, 0);
    CHECK_EQ_I(A.u.v32.r2_rates, (int)(v32 ? V32_R4800 | V32_R9600 : V32_RALL));
    CHECK_EQ_I(A.u.v32.v32_only, v32);
    /* what it heard: R3 and E naming `want` alone, no terbo bit; V.32's
     * words for a V.32 caller (Table 6/V.32: B4 clear, B8 with trellis
     * 9600), V.32bis's (B4 and B8 set) for the other */
    CHECK_EQ_I(v32_word_rates((uint16_t)C.rate_word), (int)rbit);
    CHECK_EQ_I(C.rate_word & 0x0006u, 0);
    CHECK_EQ_I((int)C.e_word, v32 ? (want == 9600 ? 0xF391 : 0xF511) : (int)(v32_rate_word(rbit) | V32_RW_E));
    CHECK_EQ_I((int)C.rate_word, v32 ? (want == 9600 ? 0x0391 : 0x0511) : (int)v32_rate_word(rbit));
}

/* ... and one that answers none of our reversals (a WebTV box on the
 * field, against 0.8.10): no data, and the call over 4 s after the first
 * (V32_ERR_NO_TONE) after two repeats, not left hanging */
static void never_reverses(const char *what, int v32)
{
    const unsigned ALL = ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;
    long t_ca = -1, t;
    start_opts(ALL, 1, 0, 0, ANS_V8_OPT_V32TERBO, V32_RALL);
    if (v32) v32call_set_v32(&C);
    v32call_set_deaf(&C, 0, 1000);
    for (t = 0; t < 8000L * 30 && A.phase != ANS_FAILED; t++) {
        run(1);
        if (A.phase == ANS_V32 && A.u.v32.state == V32S_CA && t_ca < 0) t_ca = now;
    }
    printf("  %s: phase %d, V.32 error %d, %d repeats, over %.3f s after our first reversal\n", what, A.phase,
           A.u.v32.error, A.u.v32.rerev, t_ca < 0 ? -1.0 : (now - t_ca) / 8000.0);
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(A.connected, 0);
    CHECK_EQ_I(A.u.v32.error, V32_ERR_NO_TONE); CHECK_EQ_I(A.u.v32.rerev, 2);
    CHECK(t_ca >= 0);
    CHECK_NEAR((now - t_ca) / 8000.0, 4.0, 0.01);
}

int main(void)
{
    long t;
    const unsigned ALL = ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;

    /* V.8 caller whose best mode is V.32bis */
    start(ALL, 1, 0, 0);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(A.phase, ANS_V32);
    CHECK_EQ_I(A.used_v8, 1);
    CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS);
    CHECK_EQ_I(A.bitrate, 14400); CHECK_EQ_I(A.rx_bitrate, 14400);
    run(8000L * 3);
    CHECK(a_chk.bits > 14400L * 2); CHECK(c_chk.bits > 14400L * 2);
    CHECK_EQ_I(a_chk.errs, 0); CHECK_EQ_I(c_chk.errs, 0);
    printf("  V.8, then V.32bis: %d bit/s; %ld / %ld bits, %ld / %ld bad\n", A.bitrate, c_chk.bits, a_chk.bits, c_chk.errs, a_chk.errs);
    /* our retrain */
    CHECK_EQ_I(answer_retrain(&A), 0);
    run(2000);
    CHECK_EQ_I(A.connected, 1); CHECK_EQ_I(A.retraining, 1); CHECK_EQ_I(A.retrains, 1);
    for (t = 0; t < 10000 && A.retraining; t += 10) run(80);
    CHECK_EQ_I(A.retraining, 0); CHECK_EQ_I(A.phase, ANS_V32);
    /* nothing to say good-bye with: the owner just stops */
    CHECK_EQ_I(answer_cleardown(&A), -1);
    /* the caller goes away */
    mute = 1;
    for (t = 0; t < 3000 && A.phase != ANS_FAILED; t += 10) run(80);
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(A.connected, 0);

    /* ceiling: one rate both ways, the lower of the two limits */
    start(ALL, 1, 12000, 9600);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS); CHECK_EQ_I(A.bitrate, 9600); CHECK_EQ_I(A.rx_bitrate, 9600);

    /* a caller without V.8: AA during our answer tone */
    start(ALL, 0, 0, 0);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(A.phase, ANS_V32); CHECK_EQ_I(A.used_v8, 0);
    CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS); CHECK_EQ_I(A.bitrate, 14400);
    run(8000L * 2);
    CHECK(a_chk.bits > 14400L); CHECK_EQ_I(a_chk.errs, 0); CHECK_EQ_I(c_chk.errs, 0);
    printf("  no V.8, AA: V.32bis data at %.2f s\n", (now - 16000) / 8000.0);

    /* a caller that comes after the answer tone (V.32bis Annex A, Figure A-3):
     * unscrambled ones for 3 s, then AC, which it answers; nobody there:
     * the ones again after that, and the call goes on as without V.32 */
    start(ALL, 0, 0, 0); c_wait = 8000L * 6;
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(A.phase, ANS_V32); CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS); CHECK_EQ_I(A.bitrate, 14400);
    run(8000L * 2);
    CHECK(a_chk.bits > 14400L); CHECK_EQ_I(a_chk.errs, 0); CHECK_EQ_I(c_chk.errs, 0);
    printf("  no V.8, late AA: V.32bis data at %.2f s\n", (now - 16000) / 8000.0);
    start(ALL, 0, 0, 0); mute = 1;
    {
        long t22 = 0, t32 = 0, t32_at = 0;
        while (now < 8000L * 30 && A.phase != ANS_V21) {
            run(8);
            if (A.phase == ANS_V22) t22 += 8;
            if (A.phase == ANS_V32) { if (!t32) t32_at = t22; t32 += 8; }
        }
        CHECK_EQ_I(A.phase, ANS_V21);
        CHECK_NEAR(t32_at / 8.0, 3000, 50); CHECK_NEAR(t32 / 8.0, 900, 5); CHECK_NEAR(t22 / 8.0, 8000, 50);
    }

    /* V.32bis not offered: V.8 picks V.22bis for this caller, AA is not listened for */
    start(ALL & ~V8_MOD_V32, 1, 0, 0);
    for (t = 0; t < 8000 && A.phase == ANS_V8; t += 10) run(80);
    CHECK_EQ_I(A.phase, ANS_V22);
    start(ALL & ~V8_MOD_V32, 0, 0, 0);
    run(8000L * 4);
    CHECK(A.phase != ANS_V32); CHECK_EQ_I(A.connected, 0);

    /* V.32terbo: offered with ANS_V8_OPT_V32TERBO, to a terbo caller */
    {
        const unsigned TB = V32_RALL | V32_RTERBO;
        CHECK_EQ_I(terbo("V.32terbo, V.8", 1, 0, ANS_V8_OPT_V32TERBO, TB, 19200), (int)TB);
        terbo("V.32terbo, no V.8 from the caller (AA)", 0, 0, ANS_V8_OPT_V32TERBO, TB, 19200);
        terbo("V.32terbo, no V.8 at all (ANS_V8_OPT_NO_V8)", 0, 0, ANS_V8_OPT_V32TERBO | ANS_V8_OPT_NO_V8, TB, 19200);
        /* the ceiling: 16800; 14400, where terbo is not offered at all */
        CHECK_EQ_I(terbo("V.32terbo, ceiling 16800", 1, 16800, ANS_V8_OPT_V32TERBO, TB, 16800), (int)(V32_RALL | V32_R16800));
        CHECK_EQ_I(terbo("V.32terbo, ceiling 14400", 1, 14400, ANS_V8_OPT_V32TERBO, TB, 14400), (int)V32_RALL);
        /* fall-back: either end without it */
        CHECK_EQ_I(terbo("V.32terbo caller, our answerer without it", 1, 0, 0, TB, 14400), (int)V32_RALL);
        terbo("our V.32terbo answerer, a V.32bis caller", 1, 0, ANS_V8_OPT_V32TERBO, V32_RALL, 14400);
        CHECK_EQ_I(A.u.v32.r2_rates & V32_RTERBO, 0);
    }
    /* V.32terbo on our side falls back to what the caller has: V.32bis at
     * 14400, V.32 at 9600, with V.8, AA or no V.8 at all; and when the
     * caller misses our first reversal (we send it again) */
    fallback("terbo answerer, V.32bis caller, V.8", 1, 0, 0, 0, 14400);
    fallback("terbo answerer, V.32bis caller, AA", 0, 0, 0, 0, 14400);
    fallback("terbo answerer, V.32bis caller, no V.8 at all", 0, ANS_V8_OPT_NO_V8, 0, 0, 14400);
    fallback("terbo answerer, V.32 caller, V.8", 1, 0, 1, 0, 9600);
    fallback("terbo answerer, V.32 caller, AA", 0, 0, 1, 0, 9600);
    fallback("terbo answerer, V.32 caller, no V.8 at all", 0, ANS_V8_OPT_NO_V8, 1, 0, 9600);
    fallback("terbo answerer, V.32bis caller missing our first reversal", 1, 0, 0, 1, 14400);
    fallback("terbo answerer, V.32 caller missing our first reversal", 0, 0, 1, 1, 9600);
    fallback("terbo answerer, V.32 caller missing our first two", 0, ANS_V8_OPT_NO_V8, 1, 2, 9600);
    never_reverses("terbo answerer, a V.32bis caller that never reverses", 0);
    never_reverses("terbo answerer, a V.32 caller that never reverses", 1);
    T_REPORT("answer_v32");
}
