/* V.90 and V.92 on the calling side: retrains and rate renegotiations, the
 * library's caller (modem/orig, modem/v90a) against the library's answerer
 * (modem/answer) over test/v90link.h's line (2 km, the echo at -16 dB, the
 * upstream as test_orig_v90 / test_orig_v92 have it).
 *
 * Each case: the call to data mode, 2 s of data, then the event; the time
 * from the event until data moves both ways again, the rates before and
 * after, then 5 s of data both ways that must pass the check (2^23 - 1,
 * self-synchronising: a wrong bit fails it three times) without a failure.
 *   the answerer retrains (answer_retrain: 70 ms of silence, Tone B, 9.5.1.1
 *     V.90, 9.7.1.1 V.92): we follow (9.5.2.2 / 9.7.2.2)
 *   we retrain (orig_retrain, 9.5.2.1 / 9.7.2.1)
 *   the line changes under the call: noise 15 dB up (a rate renegotiation
 *     down is enough; when the noise goes again, back up), the level 10 dB
 *     down, a 6 dB pad put in (the DIL's levels no longer hold: a retrain)
 *   our rate renegotiation (9.6.2.1 / 9.8.2.1) down with a ceiling, and back
 *     up without it; the answerer's (9.6.1.1 / 9.8.1.1) as before
 *   the receiver collapses (its channel estimate and equaliser wiped; and a
 *     burst of loud noise): a retrain brings it back
 *   the answerer's engine (p34d / v92d) retrains of its own accord, not
 *     through answer_retrain(): V.92 must come back with PCM upstream
 *   the answerer retrains with INFO0d in its Phase 2 (a digital modem that
 *     reads 9.7/V.92's "full Phase 2" so): we answer with INFO0a
 *   our renegotiation after 8 samples of the downstream were doubled: the
 *     data frames have moved, no Rd is found, and it gives way to a retrain
 * Then the limits: three retrains in a minute are allowed, a fourth refused,
 * and the receiver lost after them clears the call down (ORIG_END_RETRAIN,
 * the answerer told); a retrain that the answerer never answers ends the call
 * (ORIG_END_RETRAIN) with our transmitter silent.
 * Then the start-up: the downstream lost for a moment at chosen points of
 * Phases 2, 3 and 4 gives a retrain and data mode, not the call's end; a
 * line on which no rate fits, an answerer gone and one never heard in Phase
 * 3 still end the call, and when. Host: everything; TEST_SHORT (32-bit ARM under
 * qemu): V.90's cases and the limits. */
#include <stdio.h>
#include <inttypes.h>
#include "test.h"
#include "v90link.h"
/* the old cleared flag, from the end reason: 1 the caller's cleardown, 2 ours */
static int cleared_of(const answer_t *a)
{
    int e = answer_end(a);
    return e == ANS_END_CLEARDOWN_FAR ? 1 : e == ANS_END_CLEARDOWN_OURS ? 2 : 0;
}

#define MS(x) ((int64_t)(x) * 8)

static vl_t L;

enum { K_ANS_RETRAIN, K_OUR_RETRAIN, K_NOISE, K_LEVEL, K_PAD, K_RENEG, K_ANS_RENEG, K_WIPE, K_BURST, K_ANS_OWN, K_ANS_INFO0, K_SLIP, K_N };
static const char *const kname[K_N] = {
    "the answerer retrains", "we retrain", "noise +15 dB", "level -10 dB", "a 6 dB pad put in",
    "we renegotiate, ceiling 40000", "the answerer renegotiates", "receiver wiped", "noise burst 300 ms",
    "the answerer's own retrain", "answerer retrains with INFO0d", "we renegotiate, 8 doubled"
};

typedef struct {
    int ok;                     /* data both ways again, and still at the end */
    int down0, up0, down1, up1; /* rates before and after */
    int32_t back_ms;            /* from the event to data both ways again; -1 never */
    int64_t bd, fd, bu, fu;     /* 5 s after it: bits and check failures */
    int rt_o, rt_a, rn_o;       /* retrains (as we count them, as the answerer does), renegotiations */
    int rt_ours, mod0, mod1;    /* retrains we began; the modulation before and after */
    int info0a;                 /* K_ANS_INFO0: the answerer's Phase 2 got our INFO0a */
    int down2, fd2, fu2;        /* K_NOISE, K_RENEG: after the second step */
    int32_t back2_ms;
    int cev1, cev2;             /* K_NOISE: who began the first step's retrain (v90m_get_restarts' record),
                                   and the second step's renegotiation (orig_reneg_cev) */
    int cev1r;                  /* K_NOISE: the first step's renegotiation, when it was one (orig_reneg_cev) */
} res_t;

static void line(vl_cfg *c, int v92, uint32_t seed)
{
    memset(c, 0, sizeof *c);
    c->loop_km = 2; c->noise_dbm0 = -75; c->ppm = 20; c->phase = 0.17 * (seed % 5);
    c->echo_db = -16; c->up_loss_db = 6; c->up_noise_dbm0 = -70; c->full = 1; c->caller_orig = 1; c->seed = seed;
    if (v92) { c->v92 = 1; c->caller_v92 = 1; c->up_line = 1; }
}

/* the receiver's channel estimate and equaliser gone: decisions on nothing
 * (and the next symbol's sums its last steps formed from them) */
static void wipe(vl_t *l)
{
    v90arx_t *r = &l->org.e.v90.rx;
    memset(r->h, 0, sizeof r->h);
    memset(r->f, 0, sizeof r->f);
    memset(r->b, 0, sizeof r->b);
    r->hnext_m0 = -1; r->eqnext_m = -1;
}

static int both(vl_t *l) { return orig_moving(&l->org) && answer_moving(&l->ans); }
static void run_ms(vl_t *l, int ms) { int64_t e = l->k + MS(ms); while (l->k < e) vl_tick(l); }

/* the level of everything the far codec sends, at our A/D, by db */
static void line_gain(vl_t *l, double db)
{
    double g = pow(10, db / 20);
    int i;
    for (i = 0; i < (int)(sizeof l->ch.pulse / sizeof l->ch.pulse[0]); i++) l->ch.pulse[i] *= g;
}

/* after an event at t0: wait until data has stopped (a retrain or a
 * renegotiation; or not at all) and moves both ways again; ms, or -1 */
static int back_cev;    /* the stop a renegotiation of ours or the far end's: who began it (orig_reneg_cev, CEV_*), else 0 */
/* samples with a modulation that is not the engine's in use: orig_t.modulation
 * says which member of the union the API reads */
static int misnamed;
static void tick_named(vl_t *l)
{
    int m;
    vl_tick(l);
    m = l->org.modulation;
    if (m && ((l->org.phase == ORIG_V34 && m != ORIG_MOD_V34) || (l->org.phase == ORIG_V90 && m != ORIG_MOD_V90 && m != ORIG_MOD_V92))) misnamed++;
}

static int32_t back(vl_t *l, int64_t t0, int limit_ms)
{
    int stopped = 0;
    back_cev = 0;
    while (l->k < t0 + MS(limit_ms) && l->org.phase != ORIG_FAILED) {
        tick_named(l);
        /* as v90m_get_restarts reads it on the sample the data stops */
        if (!stopped && !orig_moving(&l->org) && l->org.phase == ORIG_V90 && l->org.e.v90.state == V90A_RENEG)
            back_cev = orig_reneg_cev(&l->org);
        if (!both(l)) stopped = 1;
        else if (stopped) return (int32_t)((l->k - t0) / 8);
    }
    return -1;
}

/* still connected at the end, data moving (or about to: the receiver's watch
 * may take the rate back up after a retrain for the line) */
static int still(vl_t *l)
{
    int64_t e = l->k + MS(10000);
    while (l->k < e && !both(l) && l->org.phase != ORIG_FAILED) vl_tick(l);
    return both(l);
}

/* 300 ms to settle, then 5 s of data counted */
static void count(vl_t *l, int64_t *bd, int64_t *fd, int64_t *bu, int64_t *fu)
{
    int64_t d0, u0, f0d, f0u;
    run_ms(l, 300);
    d0 = l->down.got; u0 = l->up.got; f0d = l->down.fails; f0u = l->up.fails;
    { int64_t e = l->k + MS(5000); while (l->k < e && l->org.phase != ORIG_FAILED) vl_tick(l); }
    *bd = l->down.got - d0; *bu = l->up.got - u0; *fd = l->down.fails - f0d; *fu = l->up.fails - f0u;
}

static int connect_w(vl_t *l, int v92, uint32_t seed, int words)
{
    vl_cfg c;
    line(&c, v92, seed);
    vl_init(l, &c);
    if (words) { l->words = 1; l->wdown.gen = (uint16_t)(0x5a00 + 77 * seed); l->wup.gen = (uint16_t)(0x2c00 + 59 * seed); }
    while (l->k < MS(40000) && !both(l) && l->org.phase != ORIG_FAILED) vl_tick(l);
    if (!both(l)) return 0;
    run_ms(l, 2000);
    return both(l);
}
static int connect(vl_t *l, int v92, uint32_t seed) { return connect_w(l, v92, seed, 0); }

static void run(int v92, int kind, uint32_t seed, res_t *o)
{
    vl_t *l = &L;
    int64_t t0;
    memset(o, 0, sizeof *o);
    o->back_ms = o->back2_ms = -1;
    if (!connect(l, v92, seed)) return;
    o->down0 = l->org.rx_bitrate; o->up0 = l->org.bitrate; o->mod0 = l->org.modulation;
    t0 = l->k;
    switch (kind) {
    case K_ANS_RETRAIN: CHECK_EQ_I(answer_retrain(&l->ans), 0); break;
    case K_OUR_RETRAIN: CHECK_EQ_I(orig_retrain(&l->org), 0); break;
    case K_NOISE: l->ch.nrms *= pow(10, 15 / 20.0); break;
    case K_LEVEL: line_gain(l, -10); break;
    case K_PAD: l->ch.cfg.pad_db = 6; break;
    case K_RENEG: CHECK_EQ_I(orig_renegotiate(&l->org, 40000), 0); break;
    case K_ANS_RENEG:
        if (v92) CHECK_EQ_I(v92d_renegotiate(&l->ans.u.v92), 0);
        else CHECK_EQ_I(p34d_renegotiate(&l->ans.p34), 0);
        break;
    case K_WIPE:
        wipe(l);
        break;
    case K_ANS_OWN:
        /* the answerer's engine retrains of its own accord (its checks of
         * the upstream, a renegotiation that stalls), not through
         * answer_retrain() */
        if (v92) CHECK_EQ_I(v92d_retrain(&l->ans.u.v92), 0);
        else CHECK_EQ_I(p34d_retrain(&l->ans.p34), 0);
        break;
    case K_ANS_INFO0:
        /* a digital modem whose retrain is the whole of Phase 2 from INFO0d
         * on (ours sends no INFO0, 9.7.1.1 read as 9.5.1.1/V.90; a server
         * may read "the full Phase 2" otherwise): its Phase 2 restarted as
         * at the start of the call, with INFO0d */
        CHECK_EQ_I(answer_retrain(&l->ans), 0);
        while (l->ans.phase != ANS_P2 && l->k < t0 + MS(1000)) vl_tick(l);
        CHECK_EQ_I(l->ans.phase, ANS_P2);
        p2d_init(&l->ans.p2, &l->ans.p2cfg);
        if (v92) p2d_offer_v92(&l->ans.p2, l->ans.pcm_up);
        break;
    case K_BURST: {
        double n0 = l->ch.nrms;
        l->ch.nrms = l->ch.tone_rms * pow(10, -10 / 20.0);   /* -10 dBm0 */
        run_ms(l, 300);
        l->ch.nrms = n0;
        break;
    }
    case K_SLIP: l->rx_dly = 8; CHECK_EQ_I(orig_renegotiate(&l->org, 40000), 0); break;
    default: break;
    }
    o->back_ms = back(l, t0, 30000);
    o->cev1 = l->org.ev.last;   /* (a retrain: orig_tick's count, ours for the receiver's errors) */
    o->cev1r = back_cev;
    o->down1 = l->org.rx_bitrate; o->up1 = l->org.bitrate; o->mod1 = l->org.modulation;
    o->info0a = l->ans.p2.got0a;
    count(l, &o->bd, &o->fd, &o->bu, &o->fu);
    o->ok = still(l);
    if (kind == K_NOISE || kind == K_RENEG) {
        /* the second step: the noise goes again / no ceiling */
        t0 = l->k;
        if (kind == K_NOISE) l->ch.nrms /= pow(10, 15 / 20.0);
        else CHECK_EQ_I(orig_renegotiate(&l->org, 56000), 0);
        o->back2_ms = back(l, t0, 40000);
        o->cev2 = back_cev;
        o->down2 = l->org.rx_bitrate;
        { int64_t a, b; count(l, &a, &b, &a, &a); o->fd2 = (int)b; }
        o->ok = o->ok && still(l);
    }
    o->rt_o = orig_retrains(&l->org); o->rt_a = l->ans.retrains; o->rn_o = l->org.e.v90.renegs;
    o->rt_ours = l->org.e.v90.retrains_ours;
}

static void print(const char *name, const res_t *o)
{
    printf("  %-30s %5d %6d/%5d %6d/%5d%s %d %d %d %d %9" PRId64 " %4" PRId64 " %9" PRId64 " %4" PRId64, name, (int)o->back_ms,
           o->down0, o->up0, o->down1, o->up1, o->mod1 != o->mod0 ? (o->mod1 == ORIG_MOD_V90 ? " V.90" : " V.92") : "     ",
           o->rt_o, o->rt_ours, o->rt_a, o->rn_o, o->bd, o->fd, o->bu, o->fu);
    if (o->down2) printf("  then %d ms %d, fail %d", (int)o->back2_ms, o->down2, o->fd2);
    printf("\n");
}

static void cases(int v92)
{
    int k;
    printf("%s: case, ms back, down/up before, after (the modulation if it changed), retrains (ours, of them ours, the\n"
           "  answerer's), renegotiations; 5 s: bits down, fail, bits up, fail\n",
           v92 ? "V.92" : "V.90");
    for (k = 0; k < K_N; k++) {
        res_t o;
        run(v92, k, (uint32_t)(60 + 10 * v92 + k), &o);
        print(kname[k], &o);
        CHECK(o.ok);
        CHECK(o.back_ms > 0);
        CHECK(o.bd > (int64_t)o.down1 * 4);
        CHECK(o.bu > (int64_t)o.up1 * 4);
        CHECK_EQ_I(o.fd, 0);
        CHECK_EQ_I(o.fu, 0);
        CHECK_EQ_I(o.mod1, o.mod0);                     /* V.92 stays V.92 */
        switch (k) {
        case K_ANS_INFO0:
            /* the answerer heard our INFO0a in the retrain's Phase 2 */
            CHECK_EQ_I(o.info0a, 1);
            CHECK_EQ_I(o.rt_o, 1); CHECK_EQ_I(o.rt_a, 1); CHECK_EQ_I(o.rt_ours, 0);
            CHECK(o.back_ms < 12000);
            break;
        case K_ANS_RETRAIN: case K_OUR_RETRAIN: case K_ANS_OWN:
            CHECK_EQ_I(o.rt_o, 1); CHECK_EQ_I(o.rt_a, 1);
            CHECK_EQ_I(o.rt_ours, k == K_OUR_RETRAIN);
            CHECK(o.down1 >= o.down0 - 4000);
            CHECK(o.back_ms < 12000);
            break;
        case K_NOISE:
            /* v90m_get_restarts: the retrain for the receiver's errors, the
             * renegotiation up again ours (not the receiver's errors) */
            /* (the first step a retrain, or, V.90 with the upstream at 3429
             * since 0.9.0, where the noise stands less far over what our
             * receiver designed on, a renegotiation: either for its errors) */
            printf("    the receiver's watch: the %s %s, the renegotiation up %s\n", o.cev1 ? "retrain" : "renegotiation",
                   (o.cev1 ? o.cev1 : o.cev1r) == CEV_OF(WHY_RX_ERRORS) ? "rx_errors" : "?", o.cev2 == CEV_OF(WHY_OURS) ? "ours" : "?");
            CHECK_EQ_I(o.cev1 ? o.cev1 : o.cev1r, CEV_OF(WHY_RX_ERRORS)); CHECK_EQ_I(o.cev2, CEV_OF(WHY_OURS));
            CHECK(o.down1 < o.down0);                   /* a lower rate */
            CHECK(o.down2 > o.down1);                   /* and back up */
            CHECK(o.back2_ms > 0);
            CHECK_EQ_I(o.fd2, 0);
            break;
        case K_SLIP:
            CHECK_EQ_I(o.rt_o, 1); CHECK_EQ_I(o.rt_ours, 1);
            CHECK(o.back_ms < 11000);
            break;
        case K_LEVEL: case K_PAD: case K_WIPE: case K_BURST:
            CHECK(o.rt_ours >= 1);                      /* ours: our receiver saw it */
            break;
        case K_RENEG:
            CHECK(o.down1 <= 40000 && o.down1 < o.down0);
            CHECK(o.down2 > 40000);
            CHECK_EQ_I(o.fd2, 0);
            CHECK_EQ_I(o.rt_o, 0);
            break;
        case K_ANS_RENEG:
            CHECK_EQ_I(o.rt_o, 0); CHECK_EQ_I(o.rt_a, 0);
            break;
        default: break;
        }
    }
}

/* the answerer's rate renegotiation, no V.42: the data both ways is counter
 * words. Downstream none is lost or repeated, and no bit, at its Rd
 * (9.6.1.1 / 9.8.1.1: the frames before Rd are data, every one of them).
 * Upstream, across V.90's S: we send the mapping frame under way whole, and
 * the answerer delivers the frames its decoder still held
 * (v34_rx_flush_before): nothing is lost, repeated or wrong. V.92's Ru (on a data frame
 * boundary, 9.8.2.1.1) cuts off what the caller's prefilter still held
 * (about dly samples: those frames never reach the far end), and the
 * answerer keeps a data frame of margin too: whole data frames are lost,
 * no more than dly / 12 + 3 of them, nothing wrong */
static void words_reneg(int v92)
{
    vl_t *l = &L;
    int64_t t0, w0, lost0, brk0, u0, ulost0, ubrk0, ugap0, gap, K = 0, dly = 0;
    int32_t ms;
    CHECK(connect_w(l, v92, 80 + 2 * v92, 1));
    if (v92) { K = l->ans.u.v92.cpd.map.K; dly = l->ans.u.v92.dsn.dly; }
    w0 = l->wdown.words; lost0 = l->wdown.lost; brk0 = l->wdown.breaks;
    u0 = l->wup.words; ulost0 = l->wup.lost; ubrk0 = l->wup.breaks; ugap0 = l->wup.gap_bits;
    t0 = l->k;
    if (v92) CHECK_EQ_I(v92d_renegotiate(&l->ans.u.v92), 0);
    else CHECK_EQ_I(p34d_renegotiate(&l->ans.p34), 0);
    ms = back(l, t0, 30000);
    run_ms(l, 2000);
    gap = l->wup.gap_bits - ugap0;
    printf("%s: the answerer renegotiates, counter words: back %d ms, words before %" PRId64 ", after %" PRId64 ", lost %" PRId64 "\n",
           v92 ? "V.92" : "V.90", (int)ms, w0, l->wdown.words - w0, l->wdown.lost - lost0);
    printf("  upstream: words before %" PRId64 ", after %" PRId64 ", lost %" PRId64 ", again %" PRId64 "; breaks down %" PRId64 ", up %" PRId64 " (%" PRId64 " bits missing)\n",
           u0, l->wup.words - u0, l->wup.lost - ulost0, l->wup.again, l->wdown.breaks - brk0, l->wup.breaks - ubrk0, gap);
    CHECK(ms > 0);
    CHECK(w0 > 1000);
    CHECK(l->wdown.words - w0 > 1000);
    CHECK_EQ_I(l->wdown.lost - lost0, 0);              /* (one frame, 21..42 bits, was) */
    CHECK_EQ_I(l->wdown.breaks - brk0, 0);
    CHECK_EQ_I(l->wdown.locked, 1);
    CHECK(u0 > 1000);
    CHECK(l->wup.words - u0 > 1000);
    CHECK_EQ_I(l->wup.again, 0);
    CHECK_EQ_I(l->wup.breaks - ubrk0, v92);
    if (!v92) {
        CHECK_EQ_I(gap, 0);
        CHECK_EQ_I(l->wup.lost - ulost0, 0);
    } else {
        /* whole data frames, within the bound (672 bits, 14 frames, were) */
        printf("  V.92: %" PRId64 " data frames of %d bits lost, the bound %d (dly %d)\n", gap / K, (int)K,
               (int)(dly / V92_DFRAME + 3), (int)dly);
        CHECK(gap > 0 && gap % K == 0);
        CHECK(gap / K <= dly / V92_DFRAME + 3);
    }
    CHECK_EQ_I(l->wup.locked, 1);
}

/* three retrains in a minute, the fourth refused; one never answered */
static void limits(int v92)
{
    vl_t *l = &L;
    int i;
    int64_t t0;
    printf("%s: limits\n", v92 ? "V.92" : "V.90");
    CHECK(connect(l, v92, 90 + v92));
    for (i = 0; i < 3; i++) {
        int32_t ms;
        t0 = l->k;
        CHECK_EQ_I(orig_retrain(&l->org), 0);
        ms = back(l, t0, 20000);
        printf("  retrain %d: %d ms, down %d\n", i + 1, (int)ms, l->org.rx_bitrate);
        CHECK(ms > 0);
        run_ms(l, 500);
    }
    CHECK_EQ_I(orig_retrain(&l->org), -1);
    run_ms(l, 1000);
    CHECK(both(l));
    CHECK_EQ_I(orig_retrains(&l->org), 3);
    /* past the limit the receiver lost is a cleardown (9.7 / 9.11), not a retrain */
    t0 = l->k;
    wipe(l);
    while (l->k < t0 + MS(10000) && l->org.phase != ORIG_FAILED) vl_tick(l);
    run_ms(l, 500);
    printf("  lost past the limit: end %d after %d ms, answerer cleared %d, retrains %d\n", l->org.end,
           (int)((l->k - t0) / 8) - 500, cleared_of(&l->ans), orig_retrains(&l->org));
    CHECK_EQ_I(l->org.end, ORIG_END_RETRAIN);
    CHECK_EQ_I(answer_end(&l->ans), ANS_END_CLEARDOWN_FAR);
    CHECK_EQ_I(orig_retrains(&l->org), 3);

    CHECK(connect(l, v92, 95 + v92));
    t0 = l->k;
    CHECK_EQ_I(orig_retrain(&l->org), 0);
    l->dmute = 1;                       /* the answerer is gone */
    while (l->k < t0 + MS(40000) && l->org.phase != ORIG_FAILED) vl_tick(l);
    printf("  never answered: phase %d, end %d after %d ms, retrains %d\n", l->org.phase, l->org.end,
           (int)((l->k - t0) / 8), orig_retrains(&l->org));
    CHECK_EQ_I(l->org.phase, ORIG_FAILED);
    CHECK_EQ_I(l->org.end, ORIG_END_RETRAIN);
    CHECK_EQ_I(l->org.connected, 0);
    run_ms(l, 100);
    CHECK_EQ_I(l->last_tx, 0);
}

/* ---- the start-up ---- */

/* the downstream lost once, for len ms from at ms into Phase 2 (ph 2) or 3,
 * or after the answerer begins Ed and B1d (ph 4) */
typedef struct { const char *what; int v92, ph, at, len, rt; uint32_t seed; } gap_t;

static int in_p2(const vl_t *l) { return l->org.phase == ORIG_V90 && l->org.e.v90.state == V90A_P2; }
static int in_p34(const vl_t *l)
{
    return l->org.phase == ORIG_V90 && (l->org.e.v90.state == V90A_P3 || l->org.e.v90.state == V90A_P4);
}
static int in_b1(const vl_t *l)
{
    return in_p34(l) && (l->ans.phase == ANS_P3X ? l->ans.u.v92.state == V92D_ED : l->ans.p34.state == P34_ED);
}

static void gap(const gap_t *g)
{
    vl_cfg c;
    vl_t *l = &L;
    int64_t t0 = -1, fd, fu;
    line(&c, g->v92, g->seed);
    vl_init(l, &c);
    while (l->k < MS(60000) && !both(l) && l->org.phase != ORIG_FAILED) {
        if (t0 < 0 && (g->ph == 2 ? in_p2(l) : g->ph == 4 ? in_b1(l) : in_p34(l))) t0 = l->k;
        l->dmute = t0 >= 0 && l->k >= t0 + MS(g->at) && l->k < t0 + MS(g->at + g->len);
        vl_tick(l);
    }
    printf("  %s %-34s %4d ms lost %4d ms into Phase %d: %s at %d ms, end %d, %d/%d, retrains %d (ours %d)\n",
           g->v92 ? "V.92" : "V.90", g->what, g->len, g->at, g->ph, both(l) ? "data" : "no data", (int)(l->k / 8),
           l->org.end, l->org.rx_bitrate, l->org.bitrate, l->org.e.v90.retrains, l->org.e.v90.retrains_ours);
    CHECK(both(l));
    /* (our answerer offers no PCM upstream again after a V.92 training that
     * failed before data mode: V.90 then) */
    CHECK_EQ_I(l->org.modulation, g->v92 && !g->rt ? ORIG_MOD_V92 : ORIG_MOD_V90);
    CHECK_EQ_I(l->org.e.v90.retrains_ours, g->rt);
    run_ms(l, 300);
    fd = l->down.fails; fu = l->up.fails;
    run_ms(l, 1000);
    CHECK(both(l));
    CHECK_EQ_I(l->down.fails - fd, 0); CHECK_EQ_I(l->up.fails - fu, 0);
}

/* A start-up that cannot succeed: how it ends and when. K_S_NORATE: noise
 * (dBm0) on which no downstream rate fits. K_S_GONE: the answerer silent
 * from the caller's Phase 3 on. K_S_DEAF: every Phase 2 works, no Phase 3 is
 * heard. K_S_FAR: a retrain of the answerer's 2 s into every Phase 3 */
enum { K_S_NORATE, K_S_GONE, K_S_DEAF, K_S_FAR };
static void hopeless(int v92, int kind, double noise, int err, int rt, int ans_end, int lo, int hi)
{
    static const char *const what[] = { "no rate fits", "the answerer gone from Phase 3 on", "no Phase 3 heard",
                                        "a retrain of the answerer's in every Phase 3" };
    vl_cfg c;
    vl_t *l = &L;
    int64_t t0 = -1, tv = -1;
    int ms;
    line(&c, v92, 1);
    if (kind == K_S_NORATE) { c.noise_dbm0 = noise; c.caller_no_v34 = 1; }
    vl_init(l, &c);
    while (l->k < MS(90000) && !both(l) && l->org.phase != ORIG_FAILED) {
        if (tv < 0 && l->org.phase == ORIG_V90) tv = l->k;
        if (t0 < 0 && in_p34(l)) t0 = l->k;
        l->dmute = kind == K_S_GONE ? t0 >= 0 : kind == K_S_DEAF && in_p34(l);
        if (kind == K_S_FAR && l->org.phase == ORIG_V90 && l->org.e.v90.state == V90A_P3 && l->org.e.v90.t == MS(2000))
            l->org.e.v90.rt_due = 2;
        vl_tick(l);
    }
    ms = (int)((l->k - t0) / 8);
    run_ms(l, 1500);
    printf("  %s %s", v92 ? "V.92" : "V.90", what[kind]);
    if (kind == K_S_NORATE) printf(" (noise %d dBm0)", (int)noise);
    printf(": end %d %d ms after Phase 3 began (%d ms after V.8), error %d (Phase 2's %d), retrains %d; the answerer's end %d\n",
           l->org.end, ms, (int)(ms + (t0 - tv) / 8), l->org.e.v90.error, l->org.e.v90.p2.error, l->org.e.v90.retrains, answer_end(&l->ans));
    CHECK_EQ_I(l->org.phase, ORIG_FAILED);
    CHECK_EQ_I(l->org.end, ORIG_END_NO_CARRIER);
    CHECK_EQ_I(l->org.connected, 0);
    CHECK_EQ_I(l->org.e.v90.error, err);
    CHECK_EQ_I(l->org.e.v90.retrains, rt);
    CHECK(ms >= lo && ms <= hi);
    CHECK(ms + (t0 - tv) / 8 < 60000);          /* (its own limits, not the start-up's 60 s) */
    if (ans_end >= 0) CHECK_EQ_I(answer_end(&l->ans), ans_end);
    CHECK_EQ_I(l->last_tx, 0);
}

/* Connected, and the noise up by 30 dB as a retrain of ours begins, or on
 * the TRN2d of a renegotiation of ours, for good, so that no rate fits any
 * more: every retrain left is tried, then the far end is told (9.7, 9.11),
 * and the end is the retrain's, not our cleardown */
static void no_rate(int v92, int reneg)
{
    vl_t *l = &L;
    int64_t t0;
    int told = 0, up = 0;
    CHECK(connect(l, v92, 1));
    l->org.e.v90.cfg.v34 = 0;
    t0 = l->k;
    if (reneg) CHECK_EQ_I(orig_renegotiate(&l->org, 0), 0);
    else CHECK_EQ_I(orig_retrain(&l->org), 0);
    while (l->k < t0 + MS(60000) && l->org.phase != ORIG_FAILED) {
        const v90a_t *a = &l->org.e.v90;
        if (!up && (!reneg || (a->state == V90A_RENEG && !a->cp_ready && a->trn2d_syms > 0 && a->trn2d_syms < 100))) {
            l->ch.nrms *= pow(10, 30 / 20.0);
            up = 1;
        }
        vl_tick(l);
        told |= a->clearing;
    }
    CHECK_EQ_I(up, 1);
    printf("  %s connected, no rate fits in a %s: end %d after %d ms, error %d, retrains %d, cleared down %d\n", v92 ? "V.92" : "V.90",
           reneg ? "renegotiation" : "retrain", l->org.end, (int)((l->k - t0) / 8), l->org.e.v90.error, orig_retrains(&l->org), told);
    run_ms(l, 1500);
    CHECK_EQ_I(l->org.phase, ORIG_FAILED);
    CHECK_EQ_I(l->org.end, ORIG_END_RETRAIN);
    CHECK_EQ_I(l->org.e.v90.error, V90A_ERR_RATE);
    CHECK_EQ_I(orig_retrains(&l->org), V90A_MAX_RETRAINS);
    CHECK_EQ_I(told, 1);
    CHECK_EQ_I(answer_end(&l->ans), ANS_END_CLEARDOWN_FAR);
}

/* The same with V.34 allowed (9.2.2.1.9/V.90): the retrain's INFO1a chooses
 * it and the call goes on; a retrain within the minute stays in V.34, one
 * after it, on a line grown quiet, goes back to V.90 by itself */
static void to_v34(int v92, int reneg, int start)
{
    vl_t *l = &L;
    int64_t t0 = 0, bd, fd, bu, fu;
    int32_t ms;
    int mod = v92 ? ORIG_MOD_V92 : ORIG_MOD_V90;
    misnamed = 0;
    if (start) {
        vl_cfg c;
        line(&c, v92, 1); c.noise_dbm0 = -42;
        vl_init(l, &c);
    } else {
        CHECK(connect(l, v92, 1));
        CHECK_EQ_I(l->org.modulation, mod);
        l->ch.nrms *= pow(10, 30 / 20.0);
        CHECK_EQ_I(reneg ? orig_renegotiate(&l->org, 0) : orig_retrain(&l->org), 0);
        t0 = l->k;
    }
    while (l->k < t0 + MS(60000) && !(both(l) && l->org.modulation == ORIG_MOD_V34) && l->org.phase != ORIG_FAILED) tick_named(l);
    ms = (int32_t)((l->k - t0) / 8);
    count(l, &bd, &fd, &bu, &fu);
    printf("  %s, no PCM rate fits in a %s: V.34 %d/%d after %d ms, retrains %d, bits %d/%d, failures %d/%d\n", v92 ? "V.92" : "V.90",
           start ? "start-up" : reneg ? "renegotiation" : "retrain", l->org.rx_bitrate, l->org.bitrate, (int)ms, orig_retrains(&l->org),
           (int)bd, (int)bu, (int)fd, (int)fu);
    CHECK_EQ_I(l->org.phase, ORIG_V34); CHECK(both(l)); CHECK_EQ_I(l->org.modulation, ORIG_MOD_V34);
    CHECK(bd > 0 && bu > 0); CHECK_EQ_I(fd, 0); CHECK_EQ_I(fu, 0);
    if (l->org.phase != ORIG_V34) return;
    CHECK_EQ_I(orig_retrain(&l->org), 0);
    t0 = l->k; ms = back(l, t0, 40000);
    printf("    a retrain at once: %s after %d ms\n", l->org.modulation == ORIG_MOD_V34 ? "V.34" : "V.90 or V.92", (int)ms);
    CHECK(ms > 0); CHECK_EQ_I(l->org.modulation, ORIG_MOD_V34); CHECK_EQ_I(misnamed, 0);
    if (l->org.phase != ORIG_V34) return;
    l->ch.nrms *= pow(10, -33 / 20.0);
    if (reneg || start) return;
    /* (V.34 may first go up a rate, which stops the data too) */
    t0 = l->k;
    do ms = back(l, t0, 150000); while (ms > 0 && l->org.modulation == ORIG_MOD_V34);
    count(l, &bd, &fd, &bu, &fu);
    printf("    the line quiet again: %s %d/%d after %d ms, failures %d/%d\n",
           l->org.modulation != ORIG_MOD_V34 ? "V.90 or V.92" : "V.34", l->org.rx_bitrate, l->org.bitrate, (int)ms, (int)fd, (int)fu);
    /* (V.90 also after V.92: two start-ups that failed withdraw the PCM upstream, v92_again) */
    CHECK(ms > 0); CHECK(l->org.modulation == mod || l->org.modulation == ORIG_MOD_V90); CHECK_EQ_I(fd, 0); CHECK_EQ_I(fu, 0);
    CHECK_EQ_I(misnamed, 0);
}

/* The noise up in data mode, V.34, the noise gone, and a digital modem that
 * does not go back to V.90: after Phase 2 nothing comes from it. The call
 * goes on in V.34 at a better rate, and V.90 is not tried again */
static void no_way_back(int v92)
{
    vl_t *l = &L;
    double pulse[sizeof l->ch.pulse / sizeof l->ch.pulse[0]];
    int64_t t0, bd, fd, bu, fu;
    int low, tries = 0, was = 0, off = 0;
    CHECK(connect(l, v92, 1));
    l->ch.nrms *= pow(10, 30 / 20.0);
    CHECK_EQ_I(orig_retrain(&l->org), 0);
    t0 = l->k;
    while (l->k < t0 + MS(60000) && !(both(l) && l->org.modulation == ORIG_MOD_V34) && l->org.phase != ORIG_FAILED) vl_tick(l);
    CHECK_EQ_I(l->org.phase, ORIG_V34);
    if (l->org.phase != ORIG_V34) return;
    low = l->org.rx_bitrate;
    l->ch.nrms *= pow(10, -30 / 20.0);
    memcpy(pulse, l->ch.pulse, sizeof pulse);
    t0 = l->k;
    while (l->k < t0 + MS(100000) && l->org.phase != ORIG_FAILED) {
        int p3 = l->org.phase == ORIG_V90 && l->org.e.v90.state == V90A_P3;
        if (p3 != off) {
            if (p3) memset(l->ch.pulse, 0, sizeof l->ch.pulse); else memcpy(l->ch.pulse, pulse, sizeof pulse);
            off = p3;
        }
        if (p3 && !was) tries++;
        was = p3;
        vl_tick(l);
    }
    count(l, &bd, &fd, &bu, &fu);
    printf("  %s, noise, V.34 at %d; quiet, no Sd in the return: %s %d/%d, tries of V.90 %d, retrains %d, failures %d/%d\n", v92 ? "V.92" : "V.90",
           low, l->org.phase == ORIG_V34 ? "V.34" : "not V.34", l->org.rx_bitrate, l->org.bitrate, tries, orig_retrains(&l->org), (int)fd, (int)fu);
    CHECK_EQ_I(l->org.phase, ORIG_V34); CHECK(both(l)); CHECK(l->org.rx_bitrate > low);
    CHECK_EQ_I(tries, 1); CHECK_EQ_I(fd, 0); CHECK_EQ_I(fu, 0);
}

/* A line that carries V.34 below 28800 and never a PCM rate: V.90 is tried
 * three times in the call, the fourth would come after some 940 s */
static void bad_for_good(void)
{
    vl_t *l = &L;
    int64_t t0;
    int stops = 0, was = 1;
    CHECK(connect(l, 0, 1));
    l->ch.nrms *= pow(10, 30 / 20.0);
    CHECK_EQ_I(orig_retrain(&l->org), 0);
    t0 = l->k;
    while (l->k < t0 + MS(60000) && !(both(l) && l->org.modulation == ORIG_MOD_V34) && l->org.phase != ORIG_FAILED) vl_tick(l);
    CHECK_EQ_I(l->org.phase, ORIG_V34);
    t0 = l->k;
    while (l->k < t0 + MS(1000000) && l->org.phase != ORIG_FAILED) {
        int up;
        vl_tick(l); up = both(l);
        if (was && !up) stops++;
        was = up;
    }
    printf("  V.90, noise for good, 1000 s in V.34 at %d: %d interruptions, end %d\n", l->org.rx_bitrate, stops, l->org.end);
    CHECK_EQ_I(l->org.phase, ORIG_V34); CHECK(both(l)); CHECK_EQ_I(stops, 3);
}

/* Data moving, and the noise up by db dB for ms milliseconds: the receiver is lost, and
 * the retrain measures the line while it is still bad, so that no rate fits.
 * The line is good again after that: another retrain finds it so */
static void noise_in_data(int v92, int db, int ms)
{
    vl_t *l = &L;
    int64_t t0, bd, fd, bu, fu;
    double n0;
    int stopped = 0;
    CHECK(connect(l, v92, 1));
    t0 = l->k; n0 = l->ch.nrms;
    l->ch.nrms *= pow(10, db / 20.0);
    while (l->k < t0 + MS(60000) && l->org.phase != ORIG_FAILED && !(stopped && both(l))) {
        if (l->k == t0 + MS(ms)) l->ch.nrms = n0;
        vl_tick(l);
        if (!both(l)) stopped = 1;
    }
    printf("  %s connected, noise +%d dB for %d ms: %s after %d ms, end %d, error %d, retrains %d\n", v92 ? "V.92" : "V.90", db, ms,
           both(l) ? "data" : "no data", (int)((l->k - t0) / 8), l->org.end, l->org.e.v90.error, orig_retrains(&l->org));
    CHECK(stopped && both(l));
    CHECK_EQ_I(orig_retrains(&l->org), 2);
    count(l, &bd, &fd, &bu, &fu);
    CHECK(both(l));
    CHECK(bd > 0 && bu > 0);
    CHECK_EQ_I(fd, 0); CHECK_EQ_I(fu, 0);
}

/* our INFO1a lost once, at a round trip of 0 and 400 ms: the caller finds
 * out by the missing Sd, and the answerer still listens when its Tone A
 * comes (P2D_INFO1A_LISTEN_MS; V.90 9.2.1.2.6, 9.3.2.4) */
static void lost_info1a(int v92)
{
    int r;
    for (r = 0; r <= 200; r += 200) {
        vl_cfg c; vl_t *l = &L; double g; int data;
        line(&c, v92, 1); c.net_ms = r;
        vl_init(l, &c); g = l->up_gain;
        while (l->k < MS(40000) && l->org.phase != ORIG_FAILED && !answer_end(&l->ans)
               && !(orig_moving(&l->org) && answer_moving(&l->ans))) {
            const v90a_t *a = &l->org.e.v90;
            l->up_gain = l->org.phase == ORIG_V90 && a->state == V90A_P2 && a->p2.state == P2L_A_INFO1A && a->retrains == 0 ? 0 : g;
            vl_tick(l);
        }
        data = orig_moving(&l->org) && answer_moving(&l->ans);
        printf("  INFO1a lost once, round trip %d ms: %s after %d ms, retrains %d\n", 2 * r, data ? "data" : "no data",
               (int)(l->k / 8), l->org.e.v90.retrains);
        CHECK(data); CHECK_EQ_I(l->org.e.v90.retrains, 1);
    }
}

/* V.34 alone, noise (+db dB) from before the start-up to 5 s into data, or
 * swinging by 6 dB about that for good (every 120 s): the receive rate goes
 * up on the line grown quiet, and up and down a few times only on the other */
static void v34_noise(int db, int swing)
{
    vl_t *l = &L;
    vl_cfg c;
    orig_cfg oc;
    int64_t t0;
    double n0, u0;
    int first, stops = 0, was = 1;
    line(&c, 0, 1); vl_init(l, &c);
    oc = l->org.cfg; oc.modes &= ~(unsigned)ORIG_MODE_V90; orig_init(&l->org, &oc);
    n0 = l->ch.nrms; u0 = l->up_nrms;
    l->ch.nrms = n0 * pow(10, db / 20.0); l->up_nrms = u0 * pow(10, db / 20.0);
    while (l->k < MS(40000) && !both(l) && l->org.phase != ORIG_FAILED) vl_tick(l);
    CHECK_EQ_I(l->org.phase, ORIG_V34); CHECK(both(l));
    if (!both(l)) return;
    first = l->org.rx_bitrate; t0 = l->k;
    while (l->k < t0 + MS(swing ? 600000 : 20000) && l->org.phase != ORIG_FAILED) {
        int up;
        if (!swing && l->k == t0 + MS(5000)) { l->ch.nrms = n0; l->up_nrms = u0; }
        if (swing && l->k % 800 == 0) {
            double g = pow(10, (db + 6 * cos(2 * 3.14159265358979 * (double)(l->k - t0) / MS(120000))) / 20.0);
            l->ch.nrms = n0 * g; l->up_nrms = u0 * g;
        }
        vl_tick(l); up = both(l);
        if (was && !up) stops++;
        was = up;
    }
    printf("  V.34, noise +%d dB %s: %d received at first, then %d; %d interruptions, retrains %d\n", db, swing ? "swinging by 6 dB" : "until 5 s into data",
           first, l->org.rx_bitrate, stops, orig_retrains(&l->org));
    CHECK_EQ_I(l->org.phase, ORIG_V34);
    CHECK(stops <= 30);
    if (!swing) { CHECK(both(l)); CHECK(l->org.rx_bitrate >= first + 7200); CHECK(stops <= 3); CHECK_EQ_I(orig_retrains(&l->org), 0); }
}

static void startup(int v92)
{
    static const gap_t G[] = {
        { "Phase 2, the reversal before L1", 0, 2, 975, 60, 0, 1 },
        { "Phase 2, INFO1d", 0, 2, 1600, 60, 0, 1 },
        { "Sd", 0, 3, 500, 2000, 1, 1 },
        { "TRN1d", 0, 3, 1600, 100, 1, 1 },
        { "the DIL", 0, 3, 2800, 100, 1, 1 },
        { "B1d", 0, 4, 0, 100, 1, 1 },
        { "Phase 2, the reversal before L1", 1, 2, 1050, 60, 0, 1 },
        { "Phase 2, INFO1d", 1, 2, 1650, 60, 0, 1 },
        { "Sd", 1, 3, 1000, 100, 1, 1 },
        { "the DIL", 1, 3, 2200, 100, 1, 1 },
        { "B1d", 1, 4, 20, 100, 1, 5 },
        /* Jd: the start-up goes on */
        { "Jd", 0, 3, 2400, 100, 0, 1 },
        /* Jd and the DIL's end: no rate fits what was measured, the first time */
        { "the DIL (no rate from it)", 0, 3, 3300, 100, 1, 1 },
        { "Jd (no rate from it)", 1, 3, 1300, 100, 1, 1 },
        { "the DIL (no rate from it)", 1, 3, 2500, 100, 1, 1 } };
    int i;
    printf("%s: the start-up\n", v92 ? "V.92" : "V.90");
    for (i = 0; i < (int)(sizeof G / sizeof G[0]); i++) if (G[i].v92 == v92) gap(&G[i]);
    lost_info1a(v92);
    /* (-42: found on the DIL, CPt; -45: on TRN2d, CP, where the far end is told) */
    hopeless(v92, K_S_NORATE, -42, V90A_ERR_RATE, 1, -1, 7000, 13000);
    hopeless(v92, K_S_NORATE, -45, V90A_ERR_RATE, 1, ANS_END_CLEARDOWN_FAR, 7000, 13000);
    no_rate(v92, 0);
    no_rate(v92, 1);
    to_v34(v92, 0, 0);
    to_v34(v92, 1, 0);
    to_v34(v92, 0, 1);
    no_way_back(v92);
    if (!v92) { bad_for_good(); v34_noise(30, 0); v34_noise(36, 0); v34_noise(30, 1); }
    hopeless(v92, K_S_GONE, 0, V90A_ERR_PHASE2, 1, -1, 10000, 13000);
    hopeless(v92, K_S_DEAF, 0, V90A_ERR_SD, V90A_MAX_RETRAINS, -1, 17000, 22000);
    hopeless(v92, K_S_FAR, 0, V90A_ERR_RETRAINS, V90A_MAX_RETRAINS, -1, 10000, 20000);
}

/* the cases of the ARM runner (SPLIT_TESTS): under TEST_SHORT those of V.92
 * print nothing */
#define NCASES 8
int main(int argc, char **argv)
{
    const int only = t_case_arg(argc, argv, NCASES);
    if (T_CASE(only, 1)) {
        cases(0);
        noise_in_data(0, 30, 6200);     /* found on TRN2d, CP */
        noise_in_data(0, 36, 5000);     /* found on the DIL, CPt */
    }
#ifndef TEST_SHORT
    if (T_CASE(only, 2)) {
        cases(1);
        noise_in_data(1, 30, 6200);     /* found on TRN2d, CP */
        noise_in_data(1, 36, 5000);     /* found on the DIL, CPt */
    }
#endif
    if (T_CASE(only, 3)) words_reneg(0);
#ifndef TEST_SHORT
    if (T_CASE(only, 4)) words_reneg(1);
#endif
    if (T_CASE(only, 5)) limits(0);
#ifndef TEST_SHORT
    if (T_CASE(only, 6)) limits(1);
#endif
    if (T_CASE(only, 7)) startup(0);
#ifndef TEST_SHORT
    if (T_CASE(only, 8)) startup(1);
#endif
    T_REPORT("orig_retrain");
}
