/* The K56flex calling side (V.8bis as the responding station, V.8, V.34's
 * Phase 2 with the client's INFO1c flag; modem/k56c through orig_t)
 * against the library's own K56flex answerer (answer_t, ANS_MODE_K56),
 * closed loop on a digital line (test/origpair.h). 0.8.0 C5 (Phase 1 and
 * 2), C6 (to data), C7 (58000 and 60000). */
#include "test.h"
#include "origpair.h"
#include "../modem/k56c.h"

#define K56A (ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_K56)
#define K56O (V8_MOD_V34 | ORIG_MODE_K56)

static void say(const char *what)
{
    printf("  %s: caller phase %d, V.8bis %d (version %d), modulation %d; answerer phase %d, k56 %02x; %.2f s\n",
           what, (int)O.phase, O.k56_res, O.k56_ver, O.modulation, (int)A.phase, A.k56, L.n / 8000.0);
}

/* ---- C5: V.8bis, V.8, Phase 2 ---- */

/* until the caller's V.8bis has ended (or ms) */
static void to_v8bis_end(long ms)
{
    long lim = L.n + 8L * ms;
    while (L.n < lim && O.phase == ORIG_V8 && O.k56_res == 0) step();
}

static void v8bis(void)
{
    lc_reset();
    start(K56A, K56O, 0, 0);
    to_v8bis_end(10000);
    say("V.8bis");
    CHECK_EQ_I(O.k56_res, V8R_RES_AGREED);
    CHECK_EQ_I(O.k56_ver, 2);
    CHECK(ANS_K56_AGREED_OF(&A));
    CHECK_EQ_I((A.k56 & ANS_K56_VER_MASK) >> ANS_K56_VER_SHIFT, 2);
    CHECK(!O.e.k56r.mre);                       /* our answerer sends CRe (its ruling C1) */
}

/* K8: a gateway mutes the start of our CRd: 40 ms of its pair are left */
static void crd_clipped(void)
{
    lc_reset();
    start(K56A, K56O, 0, 0);
    O.e.k56r.crd_mute = 360 * 8;
    to_v8bis_end(10000);
    say("CRd's first 360 ms muted");
    CHECK_EQ_I(O.k56_res, V8R_RES_AGREED);
    CHECK(ANS_K56_AGREED_OF(&A));
}

static void info1c(void)
{
    lc_reset();
    start(K56A, K56O, 0, 0);
    while (L.n < 8000L * 30 && O.phase != ORIG_K56 && O.phase != ORIG_FAILED && A.phase != ANS_FAILED) step();
    run(100);
    say("Phase 2");
    CHECK_EQ_I(O.phase, ORIG_K56);
    CHECK_EQ_I(A.phase, ANS_K56);
    CHECK_EQ_I(A.v34.p2.info1c.freq_off, K56C_INFO1C_MU);
    CHECK_EQ_I(O.e.k56.cfg.alaw, 0);
    CHECK_EQ_I(O.e.k56.cfg.sym_rate, 3200);
    /* our CM offered V.34 and no PCM, and was not an x2 client's */
    CHECK(!O.v8.cfg.local.has_pcm);
    CHECK(!O.v8.cfg.x2_cm);
}

/* an answerer without K56flex: no CRe; V.8 and V.34 */
static void no_v8bis_server(void)
{
    lc_reset();
    start(K56A & ~ANS_MODE_K56, K56O, 0, 0);
    to_data(30000);
    say("no K56flex answerer");
    CHECK_EQ_I(O.k56_res, V8R_RES_NO_CL);
    CHECK_EQ_I(O.phase, ORIG_V34);
    CHECK(O.connected && O.modulation == ORIG_MOD_V34);
    CHECK(A.connected && A.modulation == ANS_MOD_V34);
}

/* our MS selecting version 1 alone: our answerer (its CL offers 1 and 2)
 * declines it with NAK(3), and V.34 follows; with V90M_OPT_K56_V2_ONLY its
 * CL offers version 2 alone, we have none in common and send no MS, and
 * V.34 follows */
static void v1_only_server(void)
{
    lc_reset();
    start(K56A, K56O, K56C_OPT_V1_ONLY, 0);
    to_v8bis_end(10000);
    say("our MS version 1, answerer's default");
    CHECK_EQ_I(O.k56_res, V8R_RES_NAK);
    CHECK_EQ_I(O.e.k56r.nak, 0x1a);             /* NAK(3) */
    CHECK(A.k56 & ANS_K56_DECLINED);
    to_data(30000);
    CHECK(O.connected && O.modulation == ORIG_MOD_V34);
    lc_reset();
    start(K56A | ANS_MODE_K56_V2_ONLY, K56O, K56C_OPT_V1_ONLY, 0);
    to_v8bis_end(10000);
    say("our MS version 1, answerer version 2 only");
    CHECK_EQ_I(O.k56_res, V8R_RES_NO_COMMON);
    to_data(30000);
    CHECK(O.connected && O.modulation == ORIG_MOD_V34);
    CHECK(!ANS_K56_AGREED_OF(&A));
}


/* ---- C6: to data ---- */

static void report(const char *what)
{
    printf("  %s: caller phase %d k56c %d err %d ds %d us %d, %d down / %d up; answerer %d k56d %d err %d %d/%d; "
           "frames caller %ld/%ld bad, answerer %ld/%ld bad; pad %d rbs %02x rate %d; %.2f s\n", what, (int)O.phase,
           O.k56_ran ? (int)O.e.k56.state : -1, O.k56_ran ? O.e.k56.error : 0, O.k56_ran ? O.e.k56.ds : -1,
           O.k56_ran ? O.e.k56.us : -1, O.rx_bitrate, O.bitrate, (int)A.phase, A.phase == ANS_K56 ? (int)A.u.k56.state : -1,
           A.phase == ANS_K56 ? A.u.k56.error : 0, A.bitrate, A.rx_bitrate, HO.good, HO.bad, HA.good, HA.bad,
           O.k56_ran ? O.e.k56.pad : -1, O.k56_ran ? O.e.k56.rbs : -1, O.k56_ran ? O.e.k56.rate : -1, L.n / 8000.0);
}

static int call_ok(const char *what, long ms_data, int want_down)
{
    long go, ga, bo, ba;
    int ok = to_data(60000);
    CHECK(ok);
    if (!ok) { report(what); return 0; }
    run(200);
    go = HO.good; ga = HA.good; bo = HO.bad; ba = HA.bad;
    run(ms_data);
    go = HO.good - go; ga = HA.good - ga; bo = HO.bad - bo; ba = HA.bad - ba;
    report(what);
    printf("    in %ld ms of data: caller got %ld good / %ld bad, answerer %ld good / %ld bad\n", ms_data, go, bo, ga, ba);
    CHECK_EQ_I(O.modulation, ORIG_MOD_K56);
    CHECK(orig_moving(&O) && answer_moving(&A));
    CHECK(go >= 100 && ga >= 50);
    CHECK(bo == 0 && ba == 0);
    if (want_down) CHECK_EQ_I(O.rx_bitrate, want_down);
    CHECK_EQ_I(A.bitrate, O.rx_bitrate);
    CHECK_EQ_I(A.rx_bitrate, O.bitrate);
    return 1;
}

static void data_52000(void)
{
    lc_reset(); LC.max_rx = 52000;
    start(K56A, K56O, 0, 0);
    call_ok("52000", 3000, 52000);
    printf("    TRN1C %d symbols, Js %d words, TRN1B %d\n", (int)O.e.k56.trn1c_n, O.e.k56.js_words, O.e.k56.trn1b);
    CHECK(O.e.k56.trn1b);
    CHECK_EQ_I(O.e.k56.trn1c_n, 8448);
    CHECK_EQ_I(O.e.k56.js_words, 4);
}


static void rbs24(void)
{
    lc_reset(); LC.max_rx = 48000; LC.rbs = 0x24;
    start(K56A, K56O, 0, 0);
    call_ok("robbed bits 0x24", 3000, 0);
    CHECK_EQ_I(O.e.k56.rbs == 0x24 || O.e.k56.rbs == 0x12 || O.e.k56.rbs == 0x09, 1);   /* two places, 3 apart */
}

static void pad6(void)
{
    lc_reset(); LC.max_rx = 48000; LC.pad = 2;
    start(K56A, K56O, 0, 0);
    call_ok("pad 6 dB", 3000, 0);
    CHECK_EQ_I(O.e.k56.pad, 2);
}

static void real_profile(void)
{
    lc_reset(); LC.max_rx = 52000; LC.k56_opts = ANS_K56_OPT_REAL;
    start(K56A, K56O, 0, 0);
    call_ok("the real server's profile", 3000, 52000);
    printf("    TRN1C %d symbols, Js %d words\n", (int)O.e.k56.trn1c_n, O.e.k56.js_words);
    CHECK_EQ_I(O.e.k56.trn1c_n, 16416);
    CHECK(O.e.k56.js_words > 4);
}

static void v1_no_trn1b(void)
{
    lc_reset(); LC.max_rx = 52000; LC.k56_opts = ANS_K56_OPT_V1_NO_TRN1B;
    start(K56A | ANS_MODE_K56_V1, K56O, K56C_OPT_V1_ONLY, 0);
    call_ok("version 1, no TRN1B", 3000, 52000);
    CHECK_EQ_I(O.k56_ver, 1);
    CHECK_EQ_I(O.e.k56.trn1b, 0);
}

/* Review Focus 2: our answerer's data start at every shift mod 24 */
static void shift_any(void)
{
    int sh, ok = 0;
    for (sh = 0; sh < 24; sh++) {
        long go, bo;
        lc_reset(); LC.max_rx = 52000; LC.k56_shift = sh;
        start(K56A, K56O, 0, 0);
        if (!to_data(60000)) { printf("  shift %d: no data\n", sh); report("shift"); continue; }
        run(200); go = HO.good; bo = HO.bad; run(1000);
        if (HO.good - go >= 50 && HO.bad == bo && HA.bad == 0) ok++;
        else { printf("  shift %d: %ld good / %ld bad\n", sh, HO.good - go, HO.bad - bo); report("shift"); }
    }
    printf("  shifts 0..23: %d of 24 to data, the frames intact\n", ok);
    CHECK_EQ_I(ok, 24);
}

/* K1 seen from the client: 125 ms each way, the server's B1 after our E */
static void rt250(void)
{
    lc_reset(); LC.max_rx = 52000; LC.d_ac = 1000; LC.d_ca = 1000;
    start(K56A, K56O, 0, 0);
    call_ok("250 ms round trip", 3000, 52000);
}

/* D-C1, Review Focus 4: A-law at both ends, MICA's data sign */
static void alaw(void)
{
    lc_reset(); LC.max_rx = 52000; LC.k56_opts = ANS_K56_OPT_ALAW;
    start(K56A, K56O, K56C_OPT_ALAW, 1);
    call_ok("A-law", 3000, 52000);
    CHECK_EQ_I(O.e.k56.cfg.alaw, 1);
    CHECK_EQ_I(O.e.k56.b1_bad, 0);
}

static void alaw_sign_wrong(void)
{
    lc_reset(); LC.max_rx = 52000; LC.k56_opts = ANS_K56_OPT_ALAW;
    start(K56A, K56O, K56C_OPT_ALAW | K56C_OPT_SIGN_FLIP, 1);
    run(40000);
    report("A-law, our data sign flipped");
    CHECK(!O.connected);
    CHECK_EQ_I(O.phase, ORIG_FAILED);
    CHECK_EQ_I(O.end, ORIG_END_K56_FAILED);
    CHECK_EQ_I(O.e.k56.error, K56C_ERR_B1);
}


/* ---- C7: 58000 and 60000, our own pair only ---- */

static void r58(void)
{
    lc_reset(); LC.max_rx = 58000; LC.k56_opts = ANS_K56_OPT_58_60;
    start(K56A, K56O, K56C_OPT_58_60, 0);
    call_ok("58000", 3000, 58000);
}

static void r60(void)
{
    lc_reset(); LC.k56_opts = ANS_K56_OPT_58_60;
    start(K56A, K56O, K56C_OPT_58_60, 0);
    call_ok("60000", 3000, 60000);
    /* behind 6 dB: what is reached */
    lc_reset(); LC.k56_opts = ANS_K56_OPT_58_60; LC.pad = 2;
    start(K56A, K56O, K56C_OPT_58_60, 0);
    call_ok("60000 asked, 6 dB pad", 3000, 0);
    printf("    behind 6 dB: %d bit/s down\n", O.rx_bitrate);
    /* behind 3 dB 60000 has no constellation: 58000 */
    lc_reset(); LC.k56_opts = ANS_K56_OPT_58_60; LC.pad = 1;
    start(K56A, K56O, K56C_OPT_58_60, 0);
    call_ok("60000 asked, 3 dB pad", 3000, 0);
    printf("    behind 3 dB: %d bit/s down\n", O.rx_bitrate);
    CHECK(O.rx_bitrate <= 58000);
}

/* our client asking 60000 of an answerer without the option: 56000, as
 * before (the answering side unchanged without it) */
static void r14_no_opt(void)
{
    lc_reset();
    start(K56A, K56O, K56C_OPT_58_60, 0);
    call_ok("15 asked, no option at the answerer", 2000, 56000);
    CHECK_EQ_I(O.e.k56.rate, 15);
}

/* review I2: the server silent in data mode at 56000 (silence decodes as
 * frames at the top rates): the client ends on the downstream's level */
static void lost_56000(void)
{
    long at;
    lc_reset();
    start(K56A, K56O, 0, 0);
    if (!to_data(60000)) { report("lost_56000"); CHECK(0); return; }
    run(1000);
    at = L.n; L.dn_mute_from = at; L.dn_mute_to = at + 8000L * 10;
    while (L.n < at + 8000L * 5 && O.phase != ORIG_FAILED) step();
    report("the server silent at 56000");
    printf("    ended %.3f s after the silence began\n", (L.n - at) / 8000.0);
    CHECK_EQ_I(O.rx_bitrate, 56000);
    CHECK_EQ_I(O.phase, ORIG_FAILED);
    CHECK_EQ_I(O.end, ORIG_END_LOST);
    CHECK_EQ_I(O.e.k56.error, K56C_ERR_CARRIER);
    CHECK(L.n - at < 8000L * 1);
}

/* re-review: the client's MP receiver on a Type 1 MP (a real server's;
 * our answerer sends Type 0), built by v34_mp_build: its MP, MP' and E */
static void mp_type1(void)
{
    static k56c_t c;
    k56c_cfg cfg;
    v34_mp_t m;
    uint8_t b[V34_MP1_BITS];
    int n, k, r;
    memset(&cfg, 0, sizeof cfg);
    k56c_init(&c, &cfg);
    memset(&m, 0, sizeof m);
    m.type = 1; m.max_ca = 12; m.max_ac = 13; m.rates = 0x0fff; m.asym = 1;
    m.h[0][0] = 1000; m.h[1][1] = -500;
    n = v34_mp_build(&m, b);
    CHECK_EQ_I(n, V34_MP1_BITS);
    for (k = 0; k < 40; k++) k56c_p4_bit(&c, k & 1);           /* TRN2B: a one, a zero */
    for (r = 0; r < 2; r++) for (k = 0; k < n; k++) k56c_p4_bit(&c, b[k]);
    CHECK(c.got_mp); CHECK(!c.got_mpa);
    CHECK_EQ_I(c.far_mp.type, 1); CHECK_EQ_I(c.far_mp.max_ca, 12); CHECK_EQ_I(c.far_mp.max_ac, 13);
    CHECK_EQ_I(c.far_mp.h[0][0], 1000); CHECK_EQ_I(c.far_mp.h[1][1], -500);
    m.ack = 1; n = v34_mp_build(&m, b);
    for (k = 0; k < n; k++) k56c_p4_bit(&c, b[k]);
    CHECK(c.got_mpa);
    for (k = 0; k < 24; k++) k56c_p4_bit(&c, 1);               /* E */
    CHECK_EQ_I(c.ds, 5);                                         /* D_DATA: the data start */
    printf("  Type 1 MP: taken (rate_ca %d, rate_ac %d, h %d %d), MP' and E\n", c.far_mp.max_ca, c.far_mp.max_ac,
           c.far_mp.h[0][0], c.far_mp.h[1][1]);
}

/* the server's MP' damaged each time it comes, its E heard: that E says as
 * much (it follows our MP' heard, V.34 11.4.1.2.2), so ours must go out */
static void mpa_lost(void)
{
    const long lim = 8000L * 60;
    int hit = 0, was = 0;
    lc_reset(); LC.max_rx = 52000;
    start(K56A, K56O, 0, 0);
    while (L.n < lim && O.phase != ORIG_FAILED && A.phase != ANS_FAILED && !(orig_moving(&O) && answer_moving(&A))) {
        step();
        /* a server that sends its E after so many MP', not waiting for ours */
        if (hit == 60 && A.phase == ANS_K56 && A.u.k56.tx.mpa_hold) k56tx_release_mpa(&A.u.k56.tx);
        if (O.phase != ORIG_K56) continue;
        /* one bit of every frame the client collects after its first MP */
        if (O.e.k56.got_mp && was < 60 && O.e.k56.mpbn >= 60) { O.e.k56.mpb[40] ^= 1; hit++; }
        was = O.e.k56.mpbn;
    }
    call_ok("the server's MP' never whole", 3000, 52000);
    printf("    frames damaged %d\n", hit);
    CHECK(hit > 0);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } cases[] = {
        { "v8bis", v8bis }, { "crd_clipped", crd_clipped }, { "info1c", info1c },
        { "no_v8bis_server", no_v8bis_server }, { "v1_only_server", v1_only_server },
        { "data_52000", data_52000 }, { "rbs24", rbs24 }, { "pad6", pad6 }, { "real_profile", real_profile },
        { "v1_no_trn1b", v1_no_trn1b }, { "shift_any", shift_any }, { "rt250", rt250 }, { "alaw", alaw },
        { "alaw_sign_wrong", alaw_sign_wrong }, { "r58", r58 }, { "r60", r60 }, { "r14_no_opt", r14_no_opt },
        { "lost_56000", lost_56000 }, { "mp_type1", mp_type1 }, { "mpa_lost", mpa_lost },
    };
    int ncases = (int)(sizeof cases / sizeof cases[0]), only = t_case_arg(argc, argv, ncases), i;
    for (i = 0; i < ncases; i++) {
        if (!T_CASE(only, i + 1)) continue;
        printf("%s:\n", cases[i].name);
        cases[i].fn();
    }
    T_REPORT("test_orig_k56");
}
