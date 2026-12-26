/* V.90's and V.92's V.34 upstream at 3429 symbols a second (0.9.0, on by
 * default; V.90 5.2 makes it the digital modem's optional rate, 6.2 the
 * analogue modem's): the library's caller (modem/orig, V.90 offered, its
 * modem/v90a) against the library's answerer (modem/answer, its p2d and
 * p34d) over test/v90link.h's line. INFO0d's bit 40 says our receiver has
 * 3429, INFO0a's bits 14 and 19 that the caller has it and may send it,
 * INFO1d projects the rate for it, INFO1a chooses it.
 *
 *   1, 2  every upstream rate 4800 ... 33600 at 3429 through G.711 mu-law
 *         and A-law (the answerer's ceiling at the rate; 33600, past TRN2d's
 *         rule through the codec, with our MP set to it), every bit right
 *         both ways
 *   3     V.92 at both ends with the V.34 upstream (the answerer's PCM
 *         upstream off), mu-law and A-law
 *   4     lines: the clock 100 ppm either way for 20 s of data, a long
 *         loop, and the p2d + p34d pair (test/v90link.h's other answerer)
 *   5     a renegotiation of either side and a retrain of either side at
 *         3429, which a retrain's Phase 2 keeps (p2d_retrain_3429)
 *   6     the opt-out (ANS_MODE_V34_NO_3429, ORIG_OPT_V34_NO_3429:
 *         V90M_OPT_V34_NO_3429) against the hashes of calls made before
 *         0.9.0 (origin/main 9a2e56b, the same lines and seeds): with both
 *         ends opted out, every sample the caller sends the same, and what
 *         it hears but for INFO0d's bit 25 and INFO1d's projection (same());
 *         with one end, every sample after the INFO0 exchange (INFO0a's bits
 *         14 and 19, or INFO0d's bits 40, 14 and 19, are the difference),
 *         and 3200
 *   7     INFO1d's projection (p2d_project) on a flat line and on lines 6
 *         and 10.8 dB down at 3750 Hz: 3000, 3200 and 3429 each from the
 *         band model (p2common's band), 33600 only with 1664 points, and
 *         what P2D_3429_TILT_DB10 (or a bench's P2D_3429_FORCE) makes of
 *         3429
 *   8     a caller whose CP enables only rates its symbol rate does not
 *         carry (#176: 3200 and 33600 alone): a retrain that offers the
 *         symbol rates that do, 3429 here; the end when there is none */
#include <stdio.h>
#include <inttypes.h>
#include "test.h"
#include "v90link.h"

#define MS(x) ((int64_t)(x) * 8)

#define NCASES 8
#define CASE_RATES_MU 1
#define CASE_RATES_A  2
#define CASE_V92      3
#define CASE_LINES    4
#define CASE_RENEG    5
#define CASE_SAME     6
#define CASE_PROJ     7
#define CASE_ONE_RATE 8

static vl_t L;

/* FNV-1a over 16-bit samples; `after` from the caller's first Tone A
 * reversal (the INFO0 exchange over at both ends) */
typedef struct { uint32_t all, after; int on; } hh_t;
static void hh_init(hh_t *h) { h->all = h->after = 2166136261u; h->on = 0; }
static void hh(hh_t *h, int16_t s)
{
    h->all = (h->all ^ (uint16_t)s) * 16777619u;
    if (h->on) h->after = (h->after ^ (uint16_t)s) * 16777619u;
}

/* what a call came to */
typedef struct { int ok, sr_a, sr_o, up, down; int64_t bu, bd, fu, fd; } res_t;

/* 33600 past the rule: our MP's ceiling set to it (as v34dx's tests set
 * theirs, test_v34_3429 force_n), between TRN2d's measure and the MP's
 * second sequence; 0: the rule's */
static int force_n;

static void tick(vl_t *l, hh_t *ho, hh_t *hr)
{
    vl_tick(l);
    if (force_n && (l->ans.phase == ANS_P3 || l->ans.phase == ANS_V90) && l->ans.p34.state == P34_MP
        && !l->ans.p34.in_reneg && l->ans.p34.mp.max_rate != force_n) {
        l->ans.p34.mp.max_rate = (uint8_t)force_n;
        (void)v90tx_set_mp(&l->ans.p34.tx, &l->ans.p34.mp);
    }
    if (ho) {
        if (!ho->on && l->org.phase == ORIG_V90 && l->org.e.v90.p2.state != P2L_A_INFO0) ho->on = hr->on = 1;   /* (orig_t) */
        hh(ho, l->last_tx); hh(hr, l->last_rx);
    }
}

/* the digital modem in data mode: answer_t, or p2d + p34d (cfg.full 0) */
static int d_moving(vl_t *l) { return l->cfg.full ? answer_moving(&l->ans) : l->dstate == 1 && l->p34.state == P34_DATA; }
static const p34d_t *d_p34(const vl_t *l) { return l->cfg.full ? &l->ans.p34 : &l->p34; }
/* the caller: orig_t (V.8 first), or v90a_t alone (cfg.caller_orig 0: with
 * p2d + p34d, which have no V.8) */
static int c_failed(const vl_t *l) { return l->cfg.caller_orig ? l->org.phase == ORIG_FAILED : l->va.state == V90A_ENDED; }
static int c_moving(vl_t *l) { return l->cfg.caller_orig ? orig_moving(&l->org) && l->org.phase == ORIG_V90 : l->va.state == V90A_DATA; }
static const v90a_t *c_v90(const vl_t *l) { return l->cfg.caller_orig ? &l->org.e.v90 : &l->va; }

static void base(vl_cfg *c, uint32_t seed)
{
    memset(c, 0, sizeof *c);
    c->loop_km = 2; c->noise_dbm0 = -75; c->ppm = 20; c->phase = 0.3; c->echo_db = -16;
    c->up_loss_db = 6; c->up_noise_dbm0 = -70; c->full = 1; c->caller_orig = 1; c->seed = seed;
}

/* c's call to data mode (limit 40 s), then data_ms of data both ways,
 * every bit checked; ans_cfg: the answerer's PCM upstream off (V.92 with
 * the V.34 upstream) when no_pcm_up */
static void call(const vl_cfg *c, int no_pcm_up, int32_t data_ms, res_t *o, hh_t *ho, hh_t *hr)
{
    vl_t *l = &L;
    int64_t d0, u0, f0d, f0u, e;
    memset(o, 0, sizeof *o);
    vl_init(l, c);
    if (no_pcm_up) l->ans.pcm_up = 0;
    if (ho) { hh_init(ho); hh_init(hr); }
    while (l->k < MS(40000) && !(c_moving(l) && d_moving(l)) && !c_failed(l))
        tick(l, ho, hr);
    if (!c_moving(l) || !d_moving(l)) return;
    o->sr_a = d_p34(l)->cfg.sym_rate; o->sr_o = c_v90(l)->p2.sym_rate;
    o->up = c_v90(l)->up_rate; o->down = c_v90(l)->down_rate;
    e = l->k + MS(300); while (l->k < e) tick(l, ho, hr);       /* the first bits settle in */
    d0 = l->down.got; u0 = l->up.got; f0d = l->down.fails; f0u = l->up.fails;
    e = l->k + MS(data_ms); while (l->k < e && !c_failed(l)) tick(l, ho, hr);
    o->bd = l->down.got - d0; o->bu = l->up.got - u0;
    o->fd = l->down.fails - f0d; o->fu = l->up.fails - f0u;
    o->ok = c_moving(l) && d_moving(l);
}

static void print_res(const char *name, const res_t *o)
{
    printf("  %-34s %4d %4d %6d %6d  %8" PRId64 " %3" PRId64 "  %8" PRId64 " %3" PRId64 "\n",
           name, o->sr_o, o->sr_a, o->up, o->down, o->bu, o->fu, o->bd, o->fd);
}

/* data mode at 3429 both ends, every bit right, for data_ms */
static void good_3429(const res_t *o, int32_t data_ms)
{
    CHECK(o->ok);
    CHECK_EQ_I(o->sr_a, 3429);
    CHECK_EQ_I(o->sr_o, 3429);
    CHECK(o->bu > (int64_t)o->up * (data_ms / 1000 - 1));
    CHECK(o->bd > (int64_t)o->down * (data_ms / 1000 - 1));
    CHECK_EQ_I(o->fu, 0);
    CHECK_EQ_I(o->fd, 0);
}

/* ---- 1, 2: every upstream rate ---- */
static void rates(int alaw)
{
    int n;
    printf("every upstream rate at 3429, %s, 3 s of data (sym: caller, answerer)\n", alaw ? "A-law" : "mu-law");
    printf("  %-34s %4s %4s %6s %6s  %8s %3s  %8s %3s\n", "ceiling", "sym", "", "up", "down", "bits up", "bad", "bits dn", "bad");
    for (n = 2; n <= 14; n++) {
        vl_cfg c;
        res_t o;
        char name[48];
        base(&c, (uint32_t)(40 + n));
        c.alaw = alaw;
        c.max_up = n < 14 ? n * 2400 : 0;
        force_n = n == 14 ? 14 : 0;
        call(&c, 0, 3000, &o, NULL, NULL);
        force_n = 0;
        snprintf(name, sizeof name, "%d%s", n * 2400, n == 14 ? " (our MP past the rule)" : "");
        print_res(name, &o);
        good_3429(&o, 3000);
        CHECK_EQ_I(o.up, n * 2400);
    }
}

/* ---- 3: V.92 with the V.34 upstream ---- */
static void v92(void)
{
    int alaw;
    printf("V.92 both ends, the V.34 upstream (the answerer's PCM upstream off), 3 s of data\n");
    for (alaw = 0; alaw <= 1; alaw++) {
        vl_cfg c;
        res_t o;
        base(&c, 61 + (uint32_t)alaw);
        c.alaw = alaw; c.v92 = 1; c.caller_v92 = 1;
        call(&c, 1, 3000, &o, NULL, NULL);
        print_res(alaw ? "A-law" : "mu-law", &o);
        good_3429(&o, 3000);
        CHECK(L.ans.v92_both);
        CHECK(o.up >= 26400);
    }
}

/* ---- 4: lines ---- */
static void lines(void)
{
    vl_cfg c;
    res_t o;
    printf("lines at 3429\n");
    base(&c, 71); c.ppm = 100;
    call(&c, 0, 20000, &o, NULL, NULL);
    print_res("+100 ppm, 20 s of data", &o);
    good_3429(&o, 20000);
    base(&c, 72); c.ppm = -100; c.alaw = 1;
    call(&c, 0, 20000, &o, NULL, NULL);
    print_res("-100 ppm, A-law, 20 s of data", &o);
    good_3429(&o, 20000);
    base(&c, 73); c.loop_km = 6; c.noise_dbm0 = -65;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("6 km, -65 dBm0", &o);
    CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    CHECK_EQ_I(o.sr_a, o.sr_o);
    /* a line that falls off at the top (sim/v92chan's response, its 3750
     * Hz tone 8.7 dB under the band): INFO1d projects 3429 under 3200
     * (p2d.c, P2D_3429_TILT_DB10), the caller takes 3200, and the call is
     * the opt-out's but for the INFO0 bits and INFO1d's 3429 entry */
    {
        res_t o3;
        base(&c, 76); c.up_line = 1;
        call(&c, 0, 3000, &o, NULL, NULL);
        print_res("v92chan's response up", &o);
        CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
        CHECK_EQ_I(o.sr_a, 3200);
        CHECK(L.ans.p2.info1d.sr[5].max_rate > 0 && L.ans.p2.info1d.sr[5].max_rate < L.ans.p2.info1d.sr[4].max_rate);
        c.no3429 = 3;
        call(&c, 0, 3000, &o3, NULL, NULL);
        print_res("  ... opted out", &o3);
        CHECK_EQ_I(o.up, o3.up); CHECK_EQ_I(o.down, o3.down);
    }
    /* the same top, the line so noisy (-28 dBm0 upstream) that 3000 and
     * 3200 project the lowest, 2 (4800): 3429 projects 0, "cannot be
     * used", where 2 would be a tie the caller breaks for 3429 (review of
     * 0.9.0) */
    {
        vl_t *l = &L;
        base(&c, 77); c.up_line = 1; c.up_noise_dbm0 = -28; c.full = 0; c.caller_orig = 0; c.d3429 = 1;
        vl_init(l, &c);
        while (l->k < MS(30000) && l->p2.state != P2D_DONE && l->p2.state != P2D_FAILED && l->va.state != V90A_ENDED) vl_tick(l);
        printf("  v92chan's response, upstream noise -28 dBm0: INFO1d 3000 %d, 3200 %d, 3429 %d; INFO1a's rate %d\n",
               l->p2.info1d.sr[3].max_rate, l->p2.info1d.sr[4].max_rate, l->p2.info1d.sr[5].max_rate, l->va.p2.sym_rate);
        CHECK_EQ_I(l->p2.state, P2D_DONE);
        CHECK_EQ_I(l->p2.info1d.sr[4].max_rate, P2D_MIN_RATE);
        CHECK_EQ_I(l->p2.info1d.sr[5].max_rate, 0);
        CHECK(l->va.p2.sym_rate == 3000 || l->va.p2.sym_rate == 3200);
    }
    /* the p2d + p34d pair: 3429 offered (d3429), and not (their mask as
     * before 0.9.0: 3000 and 3200, INFO0d's bit 40 0) */
    base(&c, 74); c.full = 0; c.caller_orig = 0; c.d3429 = 1;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("p2d + p34d, 3429 offered", &o);
    good_3429(&o, 3000);
    CHECK_EQ_I(L.va.p2.info0d.up3429, 1);
    CHECK(L.p2.info1d.sr[5].max_rate > 0);
    base(&c, 74); c.full = 0; c.caller_orig = 0;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("p2d + p34d, 3429 not offered", &o);
    CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    CHECK_EQ_I(o.sr_a, 3200); CHECK_EQ_I(o.sr_o, 3200);
    CHECK_EQ_I(L.va.p2.info0d.up3429, 0);
    CHECK_EQ_I(L.p2.info1d.sr[5].max_rate, 0);
    /* a caller that has 3429 but says neither bit 14 nor 19: INFO1d
     * projects nothing for it, and 3200 */
    base(&c, 75); c.full = 0; c.caller_orig = 0; c.d3429 = 1; c.no3429 = 2;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("p2d + p34d, the caller without 3429", &o);
    CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    CHECK_EQ_I(o.sr_a, 3200);
    CHECK_EQ_I(L.va.p2.info0d.up3429, 1);
    CHECK_EQ_I(L.p2.info1d.sr[5].max_rate, 0);
}

/* ---- 5: renegotiation and retrain at 3429 ---- */
static void renegs(void)
{
    static const char *const what[4] = { "our renegotiation", "the caller's renegotiation",
                                         "our retrain", "the caller's retrain" };
    int k;
    printf("renegotiation and retrain at 3429, 3 s of data after\n");
    for (k = 0; k < 4; k++) {
        vl_cfg c;
        vl_t *l = &L;
        res_t o;
        int64_t t0, d0, u0, f0d, f0u, e;
        base(&c, 81 + (uint32_t)k);
        call(&c, 0, 1000, &o, NULL, NULL);
        CHECK(o.ok);
        CHECK_EQ_I(o.sr_a, 3429);
        switch (k) {
        case 0: CHECK_EQ_I(p34d_renegotiate(&l->ans.p34), 0); break;
        case 1: CHECK_EQ_I(orig_renegotiate(&l->org, 0), 0); break;
        case 2: CHECK_EQ_I(p34d_retrain(&l->ans.p34), 0); break;
        default: CHECK_EQ_I(orig_retrain(&l->org), 0); break;
        }
        t0 = l->k;
        /* out of data mode, and back */
        while (l->k < t0 + MS(2000) && orig_moving(&l->org) && answer_moving(&l->ans)) tick(l, NULL, NULL);
        while (l->k < t0 + MS(40000) && !(orig_moving(&l->org) && answer_moving(&l->ans)) && l->org.phase != ORIG_FAILED)
            tick(l, NULL, NULL);
        e = l->k + MS(300); while (l->k < e) tick(l, NULL, NULL);
        d0 = l->down.got; u0 = l->up.got; f0d = l->down.fails; f0u = l->up.fails;
        e = l->k + MS(3000); while (l->k < e && l->org.phase != ORIG_FAILED) tick(l, NULL, NULL);
        o.ok = orig_moving(&l->org) && answer_moving(&l->ans) && l->org.phase == ORIG_V90;
        o.sr_a = l->ans.p34.cfg.sym_rate; o.sr_o = l->org.e.v90.p2.sym_rate;
        o.up = l->org.bitrate; o.down = l->org.rx_bitrate;
        o.bd = l->down.got - d0; o.bu = l->up.got - u0; o.fd = l->down.fails - f0d; o.fu = l->up.fails - f0u;
        print_res(what[k], &o);
        good_3429(&o, 3000);
        CHECK_EQ_I(orig_retrains(&l->org), k >= 2 ? 1 : 0);
    }
}

/* ---- 6: the opt-out ---- */
/* origin/main 9a2e56b's calls (before 0.9.0) on these lines and seeds:
 * the caller's transmit and what it heard, every sample and after the
 * INFO0 exchange; mu-law, A-law. What it heard is no longer 9a2e56b's:
 * INFO1d's projection is p2common's band model (0.9.0), where 9a2e56b's
 * was the tones' mean SNR (3000 11 where it was 12, so the INFO1d bits
 * differ); nothing else of the digital modem's reads INFO1d. And INFO0d
 * has bit 25 (1664 points) and bits 21:23 0 whatever the opt-out (0.9.0),
 * so all that was heard differs from the INFO0 exchange on. The heard
 * hashes are this build's; the caller's transmit, which shows that it
 * decided all as before, is still 9a2e56b's */
static const uint32_t OLD[2][4] = {
    { 0x572d34afu, 0xc86bfa6fu, 0xfa5d62afu, 0x6a0e6c3eu },
    { 0xb888c764u, 0x3f3b428fu, 0xe1e5fd64u, 0x8d2353acu },
};

static void same(void)
{
    static const char *const who[4] = { "default (3429)", "the answerer opted out", "the caller opted out", "both opted out" };
    int alaw, w;
    printf("the opt-out against 9a2e56b's calls (hashes: caller tx, heard; all, after INFO0)\n");
    for (alaw = 0; alaw <= 1; alaw++) {
        for (w = 0; w < 4; w++) {
            vl_cfg c;
            res_t o;
            hh_t ho, hr;
            base(&c, 91 + (uint32_t)alaw);
            c.alaw = alaw; c.no3429 = w;
            call(&c, 0, 3000, &o, &ho, &hr);
            printf("  %-6s %-24s %4d %6d %6d  %08" PRIx32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 "  INFO1d %d %d %d\n",
                   alaw ? "A-law" : "mu-law", who[w], o.sr_a, o.up, o.down, ho.all, hr.all, ho.after, hr.after,
                   L.ans.p2.info1d.sr[3].max_rate, L.ans.p2.info1d.sr[4].max_rate, L.ans.p2.info1d.sr[5].max_rate);
            CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
            CHECK_EQ_I(o.sr_a, w ? 3200 : 3429);
            CHECK_EQ_I(o.sr_o, o.sr_a);
            if (w == 0) continue;
            if (w == 3) { CHECK_EQ_I(ho.all, OLD[alaw][0]); CHECK_EQ_I(hr.all, OLD[alaw][1]); }
            else { CHECK(ho.all != OLD[alaw][0] || hr.all != OLD[alaw][1]); }
            CHECK_EQ_I(ho.after, OLD[alaw][2]);
            CHECK_EQ_I(hr.after, OLD[alaw][3]);
        }
    }
}

/* ---- 7: INFO1d's projection (p2d_project) ---- */
/* a probing result: every tone at level 1000 and a noise-limited SNR of
 * 45 dB up to 3300 Hz, from there falling in a straight line (in dB) to
 * tilt (0.1 dB, <= 0) at 3750 Hz, the SNR with the level (the noise
 * flat). The 3750 Hz tone so stands tilt from the tones' mean from 600 to
 * 3300 Hz, what P2D_3429_TILT_DB10 is set against */
static void probing(int tilt, int *snr, int *lvl)
{
    int m;
    for (m = 0; m <= PROBE_NBIN; m++) {
        int f = 150 * m, d = f > 3300 ? tilt * (f - 3300) / 450 : 0;
        snr[m] = lvl[m] = 0;
        if (!probe_has_tone(m)) continue;
        snr[m] = 450 + d;
        lvl[m] = (int)(1000.0 * pow(10.0, d / 200.0) + 0.5);
    }
}

/* INFO1d's 3000, 3200, 3429 for mask (bits 3..5) and a caller with or
 * without 1664 points; out[0..2] */
static void proj(int tilt, int mask, int c1664, int *out)
{
    p2d_cfg cfg;
    info0_t i0;
    info1d_t d;
    int snr[PROBE_NBIN + 1], lvl[PROBE_NBIN + 1], k;
    memset(&cfg, 0, sizeof cfg); memset(&i0, 0, sizeof i0); memset(&d, 0, sizeof d);
    cfg.up_sr_mask = mask; cfg.up_hi_carrier = 1 << 4;
    i0.sr3429 = i0.allow3429 = 1; i0.c1664 = (uint8_t)c1664;
    probing(tilt, snr, lvl);
    p2d_project(&cfg, &i0, snr, lvl, &d);
    for (k = 0; k < 3; k++) out[k] = d.sr[3 + k].max_rate;
    CHECK_EQ_I(d.sr[0].max_rate, 0); CHECK_EQ_I(d.sr[1].max_rate, 0); CHECK_EQ_I(d.sr[2].max_rate, 0);
}

static void projection(void)
{
    /* the lines, and each one's own projection (3000, 3200 and 3429 each
     * alone: neither 3429's gate nor the bench's force in it) with 1664
     * points. The noise that follows the signal (36 dB under the whole)
     * holds every band near 37 dB, so 3000 and 3200 project 11.8 and 12.4
     * (11, 12) on all three; 3429 13.2 flat (13: where the mean of the
     * tones' SNRs gave 12, the cap, to both), 12.9 with the top 6 dB
     * down and 12.2 with it 10.8 dB down (12 both: the 3750 Hz tone, the
     * band's witness past 3673 Hz, takes 0.2 and 0.7 off). 10.8 dB down,
     * 3000 has 12.0: less of the codec's noise left for the tones under
     * 3300 Hz when those above are weaker */
    static const struct { const char *name; int tilt, raw[3]; } L7[3] = {
        { "flat", 0, { 11, 12, 13 } },
        { "6 dB down at 3750 Hz", -60, { 11, 12, 12 } },
        { "10.8 dB down at 3750 Hz", -108, { 12, 12, 12 } },
    };
    int i;
    printf("INFO1d's projection: 3000 3200 3429 (each alone; all three, as sent)\n");
    for (i = 0; i < 3; i++) {
        int raw[3], all[3], all12[3], best, gate;
        proj(L7[i].tilt, 1 << 3, 1, raw);
        proj(L7[i].tilt, 1 << 4, 1, all); raw[1] = all[1];
        proj(L7[i].tilt, 1 << 5, 1, all); raw[2] = all[2];
        proj(L7[i].tilt, (1 << 3) | (1 << 4) | (1 << 5), 1, all);
        proj(L7[i].tilt, (1 << 3) | (1 << 4) | (1 << 5), 0, all12);
        printf("  %-24s %2d %2d %2d;  %2d %2d %2d;  without 1664 points %2d %2d %2d\n", L7[i].name,
               raw[0], raw[1], raw[2], all[0], all[1], all[2], all12[0], all12[1], all12[2]);
        CHECK_EQ_I(raw[0], L7[i].raw[0]); CHECK_EQ_I(raw[1], L7[i].raw[1]); CHECK_EQ_I(raw[2], L7[i].raw[2]);
        best = raw[0] > raw[1] ? raw[0] : raw[1];
        /* the 3750 Hz tone against the mean from 600 to 3300 Hz is the
         * line's tilt here (probing) */
        gate = L7[i].tilt < P2D_3429_TILT_DB10;
        if (P2D_3429_FORCE) {
            /* the bench's build: 3429 strictly the best, as projected
             * (28800 at most without 1664 points) */
            CHECK_EQ_I(all[2], raw[2]);
            CHECK(all[0] < all[2] && all[1] < all[2]);
            CHECK_EQ_I(all12[2], 12);
            CHECK(all12[0] < 12 && all12[1] < 12);
        } else {
            CHECK_EQ_I(all[0], raw[0]); CHECK_EQ_I(all[1], raw[1]);
            CHECK_EQ_I(all[2], gate && raw[2] >= best ? best - 1 : raw[2]);
            /* without 1664 points, 28800 at most (Table 9 NOTE 1): 3200
             * and 3429 at that cap, 3429 under P2D_3429_TILT_DB10's gate */
            CHECK_EQ_I(all12[1], 12);
            CHECK_EQ_I(all12[2], gate ? 11 : 12);
        }
    }
    /* the gate at its default: flat, 3429 over 3200, the caller's to take;
     * 6 and 10.8 dB down, 3429 a step under (with the gate off, a bench's
     * P2D_3429_TILT_DB10 -1000, a tie at 12 there: P2D_3429_FORCE is what
     * makes a caller that breaks ties low take 3429) */
    if (!P2D_3429_FORCE && P2D_3429_TILT_DB10 == -30) {
        int o[3];
        proj(0, (1 << 3) | (1 << 4) | (1 << 5), 1, o); CHECK(o[2] > o[1]);
        proj(-60, (1 << 3) | (1 << 4) | (1 << 5), 1, o); CHECK(o[2] < o[1]);
        proj(-108, (1 << 3) | (1 << 4) | (1 << 5), 1, o); CHECK(o[2] < o[1]);
    }
    /* 3429 not allowed by INFO0a (bits 14, 19): 0, whatever the build */
    {
        p2d_cfg cfg;
        info0_t i0;
        info1d_t d;
        int snr[PROBE_NBIN + 1], lvl[PROBE_NBIN + 1];
        memset(&cfg, 0, sizeof cfg); memset(&i0, 0, sizeof i0); memset(&d, 0, sizeof d);
        cfg.up_sr_mask = (1 << 3) | (1 << 4) | (1 << 5); i0.c1664 = 1; i0.sr3429 = 1;
        probing(0, snr, lvl);
        p2d_project(&cfg, &i0, snr, lvl, &d);
        CHECK_EQ_I(d.sr[5].max_rate, 0); CHECK_EQ_I(d.sr[4].max_rate, 12); CHECK_EQ_I(d.sr[3].max_rate, 11);
        /* a dead probing (nothing heard): every offered rate the lowest, 2
         * (4800), and the one step under it "cannot be used" (0): 3429
         * under 3000 and 3200, or (forced) they under 3429 */
        memset(snr, 0, sizeof snr); memset(lvl, 0, sizeof lvl);
        i0.allow3429 = 1;
        p2d_project(&cfg, &i0, snr, lvl, &d);
        CHECK_EQ_I(d.sr[5].max_rate, P2D_3429_FORCE ? P2D_MIN_RATE : 0);
        CHECK_EQ_I(d.sr[4].max_rate, P2D_3429_FORCE ? 0 : P2D_MIN_RATE);
        CHECK_EQ_I(d.sr[3].max_rate, P2D_3429_FORCE ? 0 : P2D_MIN_RATE);
    }
}

/* ---- 8: no common upstream rate at the caller's symbol rate ---- */
/* CP's rates (bits 36:48) held to these, whatever the symbol rate; 0: the
 * caller's own */
static unsigned cp_rates;
/* 1: the caller goes on to data all the same, and it is we who find no rate
 * (P34_ERR_RATE); 0: it finds out as it starts data, and retrains */
static int cp_only;

static void one_rate_call(const vl_cfg *c, res_t *o)
{
    vl_t *l = &L;
    int64_t d0, u0, f0d, f0u, e;
    memset(o, 0, sizeof *o);
    vl_init(l, c);
    while (l->k < MS(40000) && !(c_moving(l) && d_moving(l)) && !c_failed(l) && l->ans.phase != ANS_FAILED) {
        if (l->org.phase == ORIG_V90 && !cp_only) l->org.e.v90.up_rates = (uint16_t)cp_rates;
        if (l->ans.phase == ANS_P3 && cp_only && l->ans.p34.peer_up_rates) l->ans.p34.peer_up_rates = (uint16_t)cp_rates;
        tick(l, NULL, NULL);
    }
    o->sr_a = l->ans.p34.cfg.sym_rate; o->sr_o = l->org.e.v90.p2.sym_rate;
    if (!c_moving(l) || !d_moving(l)) return;
    o->up = l->org.e.v90.up_rate; o->down = l->org.e.v90.down_rate;
    e = l->k + MS(300); while (l->k < e) tick(l, NULL, NULL);
    d0 = l->down.got; u0 = l->up.got; f0d = l->down.fails; f0u = l->up.fails;
    e = l->k + MS(3000); while (l->k < e && !c_failed(l)) tick(l, NULL, NULL);
    o->bd = l->down.got - d0; o->bu = l->up.got - u0;
    o->fd = l->down.fails - f0d; o->fu = l->up.fails - f0u;
    o->ok = c_moving(l) && d_moving(l);
}

static void one_rate(void)
{
    vl_cfg c;
    res_t o;
    printf("a caller at 3200 (v92chan's response) whose CP enables one rate\n");
    /* 33600: not at 3200. The retrain's INFO1d has 3429 alone */
    for (cp_only = 0; cp_only <= 1; cp_only++) {
        base(&c, 101); c.up_line = 1;
        cp_rates = 1u << 12; force_n = 14;
        one_rate_call(&c, &o);
        print_res(cp_only ? "33600 alone, our retrain" : "33600 alone, the caller's retrain", &o);
        printf("    retrains %d, INFO1d %d %d %d\n", L.ans.retrains,
               L.ans.p2.info1d.sr[3].max_rate, L.ans.p2.info1d.sr[4].max_rate, L.ans.p2.info1d.sr[5].max_rate);
        CHECK(o.ok); CHECK_EQ_I(o.sr_a, 3429); CHECK_EQ_I(o.up, 33600); CHECK_EQ_I(L.ans.retrains, 1);
        CHECK_EQ_I(L.ans.p2.info1d.sr[3].max_rate, 0); CHECK_EQ_I(L.ans.p2.info1d.sr[4].max_rate, 0);
        CHECK(L.ans.p2.info1d.sr[5].max_rate > 0);
    }
    force_n = 0;
    cp_only = 0;
    /* 26400: 3200 has it, no retrain */
    base(&c, 102); c.up_line = 1;
    cp_rates = 1u << 9;
    one_rate_call(&c, &o);
    print_res("26400 alone", &o);
    CHECK(o.ok); CHECK_EQ_I(o.sr_a, 3200); CHECK_EQ_I(o.up, 26400); CHECK_EQ_I(L.ans.retrains, 0);
    CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    /* 33600 from a caller without 3429: nothing carries it, INFO1d offers
     * all it did, and the call ends */
    base(&c, 103); c.up_line = 1; c.no3429 = 2;
    cp_rates = 1u << 12; cp_only = 1;
    one_rate_call(&c, &o);
    printf("  33600 alone, no 3429: phase %d, error %d, mask %02x\n", (int)L.ans.phase, L.ans.p34.error, (unsigned)L.ans.p2cfg.up_sr_mask);
    CHECK(!o.ok); CHECK_EQ_I(L.ans.p2cfg.up_sr_mask, (1 << 3) | (1 << 4) | (1 << 5));
    CHECK_EQ_I(L.ans.phase, ANS_FAILED); CHECK_EQ_I(L.ans.p34.error, P34_ERR_RATE);
    cp_rates = 0; cp_only = 0;
}

int main(int argc, char **argv)
{
    const int only = t_case_arg(argc, argv, NCASES);
    if (T_CASE(only, CASE_RATES_MU)) rates(0);
    if (T_CASE(only, CASE_RATES_A)) rates(1);
    if (T_CASE(only, CASE_V92)) v92();
    if (T_CASE(only, CASE_LINES)) lines();
    if (T_CASE(only, CASE_RENEG)) renegs();
    if (T_CASE(only, CASE_SAME)) same();
    if (T_CASE(only, CASE_PROJ)) projection();
    if (T_CASE(only, CASE_ONE_RATE)) one_rate();
    T_REPORT("test_v90_3429");
}
