/* The x2 calling side (modem/x2c through orig_t) against the library's own
 * x2 answerer (answer_t, ANS_MODE_X2), closed loop on a digital line: the
 * answerer's octets reach the caller as the codec's values (through the
 * network's pad when a test puts one in, a transcoder, white noise), the
 * caller's samples reach the answerer through the network codec. Data both
 * ways is HDLC frames with their FCS (a V.42 link's framing), counted good
 * or bad at each end. 0.8.0 C2 (Phase 1 and 2), C3 (to data). */
#include "test.h"
#include "origpair.h"
#include "../modem/x2c.h"
#include "../modem/v21.h"
#include "../modem/v8msg.h"

/* ---- C2: Phase 1 and Phase 2 ---- */

/* our CM: ten marks of carrier first, then each CM's carrier the opposite
 * of the last one's, turned over ten marks after the CM's last stop bit: the
 * caller's samples against a modulator of the same bits that never inverts
 * (the test's own reference), correlated per CM and over those marks */
static void cm_inverted(void)
{
    v21mod_t ref;
    long k, at, n_cm;
    int bitn = 0, done, ncm = 0, flips = 0;
    uint8_t cmb[V8O_MAXBITS];
    double corr = 0;
    int prev = 0;
    lc_reset();
    start(ANS_MODE_V90 | V8_MOD_V34 | ANS_MODE_X2, V8_MOD_V34 | ORIG_MODE_X2, 0, 0);
    while (L.n < TXN && O.v8.state != V8O_CJ && O.phase == ORIG_V8) step();
    CHECK(O.v8.state == V8O_CJ || O.phase != ORIG_V8);
    at = O.v8.at_cm;                    /* our CM's lead begins here (start_cm) */
    {
        /* CM's bits as v8orig frames them (its bits[] hold CJ's by now) */
        uint8_t oct[V8_MAX_OCTETS];
        int no = v8_encode_cm(&O.v8.cfg.local, oct, V8_MAX_OCTETS);
        n_cm = v8_frame(V8_SYNC_CM_JM, oct, no, cmb, (int)sizeof cmb);
    }
    /* the reference: 10 marks, then CM over and over, from the same phase */
    v21mod_init(&ref, V21L_MARK, V21L_SPACE, 8000, 300, (int16_t)(3000 * 181 / 128));
    /* the lead: 10 bits of mark, the same sign as the reference */
    for (k = at; k < TXN; k++) {
        /* ten marks, the CM, ten marks */
        int per = 20 + (int)n_cm, j = bitn % per, bit = j < 10 || j >= 10 + n_cm ? 1 : cmb[j - 10];
        int16_t r = v21mod_tick(&ref, bit, &done);
        corr += (double)r * otx[k];
        if (done) {
            bitn++;
            if (bitn == 10) {
                CHECK(corr > 0);        /* ten marks, the first CM's sign */
                corr = 0;
            } else if (bitn > 10 && bitn % per == 0) {
                CHECK(corr * prev > 0);         /* the marks before the turn */
                corr = 0;
            } else if (bitn > 10 && bitn % per == 10) {
                corr = 0;                       /* the marks after it */
            } else if (bitn > 10 && bitn % per == 10 + n_cm) {
                int sgn = corr > 0 ? 1 : -1;
                /* only whole CMs: CJ cuts the last one short */
                if (k >= O.v8.at_cj) break;
                if (ncm > 0 && sgn != prev) flips++;
                if (ncm == 0) CHECK(sgn == 1);
                prev = sgn; ncm++; corr = 0;
            }
        }
    }
    printf("  CM sent %d times after the 10-mark lead; the carrier turned over %d times\n", ncm, flips);
    CHECK(ncm >= 2);
    CHECK_EQ_I(flips, ncm - 1);
}

static void marker(void)
{
    lc_reset();
    start(ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_X2, V8_MOD_V34 | ORIG_MODE_X2, 0, 0);
    while (L.n < 8000L * 20 && A.phase != ANS_X2 && A.phase != ANS_FAILED) step();
    printf("  answerer phase %d at %.2f s, marker %02x; caller phase %d (x2 state %d)\n",
           (int)A.phase, L.n / 8000.0, A.v34.p2.x2_marker, (int)O.phase, O.phase == ORIG_X2 ? (int)O.e.x2.state : -1);
    CHECK(O.phase == ORIG_X2);
    CHECK_EQ_I(A.phase, ANS_X2);
    CHECK_EQ_I(A.v34.p2.x2_marker, X2C_MARKER_BODY);
}

static void not_x2_server(void)
{
    lc_reset();
    start(ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21, V8_MOD_V34 | ORIG_MODE_X2, 0, 0);
    while (L.n < 8000L * 30 && !(O.connected && A.connected)) step();
    printf("  caller phase %d, modulation %d, %d bit/s up, at %.2f s\n", (int)O.phase, O.modulation, O.bitrate, L.n / 8000.0);
    CHECK_EQ_I(O.phase, ORIG_V34);
    CHECK_EQ_I(O.modulation, ORIG_MOD_V34);
    CHECK(A.connected && A.modulation == ANS_MOD_V34);
}

/* the decision on the server's INFO0a [OURS]: bit 24 (CME) needed; bit 23
 * (symmetric) alone is not ours; A-law also bit 21 and our option */
static void symmetric_only(void)
{
    info0_t i;
    memset(&i, 0, sizeof i);
    i.max_sr_diff = 4;                          /* bit 23 alone */
    CHECK_EQ_I(x2c_server_is_x2(&i, 0, 0), 0);
    i.cme = 1;                                  /* and 24: ours */
    CHECK_EQ_I(x2c_server_is_x2(&i, 0, 0), 1);
    i.max_sr_diff = 0;                          /* 24 alone */
    CHECK_EQ_I(x2c_server_is_x2(&i, 0, 0), 1);
    CHECK_EQ_I(x2c_server_is_x2(&i, 1, X2C_OPT_ALAW), 0);    /* A-law: no bit 21 */
    i.max_sr_diff = 5;                          /* 21 and 23 */
    CHECK_EQ_I(x2c_server_is_x2(&i, 1, 0), 0);  /* A-law without the option */
    CHECK_EQ_I(x2c_server_is_x2(&i, 1, X2C_OPT_ALAW), 1);
}


/* ---- C3: to data, the rate change, retrains, A-law ---- */

#define X2A (ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_X2)
#define X2O (V8_MOD_V34 | ORIG_MODE_X2)

static void report(const char *what)
{
    printf("  %s: caller phase %d x2 %d err %d, %d down / %d up; answerer %d x2d %d err %d %d/%d; "
           "frames caller %ld/%ld bad, answerer %ld/%ld bad; %.2f s\n", what, (int)O.phase,
           O.phase == ORIG_X2 ? (int)O.e.x2.state : -1, O.phase == ORIG_X2 || O.modulation == ORIG_MOD_X2 ? O.e.x2.error : 0,
           O.rx_bitrate, O.bitrate, (int)A.phase, A.phase == ANS_X2 ? (int)A.u.x2.state : -1,
           A.phase == ANS_X2 ? A.u.x2.error : 0, A.bitrate, A.rx_bitrate, HO.good, HO.bad, HA.good, HA.bad, L.n / 8000.0);
}

/* data for ms: frames counted from here; returns the good frames each way */
static void data_for(long ms, long *good_o, long *good_a, long *bad_o, long *bad_a)
{
    long go = HO.good, ga = HA.good, bo = HO.bad, ba = HA.bad;
    run(ms);
    *good_o = HO.good - go; *good_a = HA.good - ga; *bad_o = HO.bad - bo; *bad_a = HA.bad - ba;
}

/* a call to data and some seconds of it; the frames each way checked */
static int call_ok(const char *what, long ms_data, int want_down, int want_up)
{
    long go, ga, bo, ba;
    int ok = to_data(40000);
    CHECK(ok);
    if (!ok) { report(what); return 0; }
    run(200);                       /* a frame cut by the restart ends here */
    data_for(ms_data, &go, &ga, &bo, &ba);
    report(what);
    printf("    in %ld ms of data: caller got %ld good / %ld bad, answerer %ld good / %ld bad\n", ms_data, go, bo, ga, ba);
    CHECK(orig_moving(&O) && answer_moving(&A));
    CHECK(go >= 100 && ga >= 100);
    CHECK(bo == 0 && ba == 0);
    if (want_down) CHECK_EQ_I(O.rx_bitrate, want_down);
    if (want_up) CHECK_EQ_I(O.bitrate, want_up);
    CHECK_EQ_I(A.bitrate, O.rx_bitrate);
    CHECK_EQ_I(A.rx_bitrate, O.bitrate);
    return 1;
}

static void data_index1(void)
{
    lc_reset(); LC.max_rx = 32000;          /* index 1 and no rate change */
    start(X2A, X2O, 0, 0);
    call_ok("index 1", 3000, 32000, 28800);
    CHECK_EQ_I(O.modulation, ORIG_MOD_X2);
    CHECK_EQ_I(A.modulation, ANS_MOD_X2);
}

/* 0.8.2: with x2 offered our INFO0a says 3429 too (bits 14 and 19), as a V.34
 * caller may yet turn out to be no x2 client. Our x2 client tests bits 23
 * and 24 of it (x2c_server_is_x2; the Courier's own test reads 18 of its
 * INFO0 and 23 / 24 of ours, x2-facts.md "Phase 2 marker") and sends its
 * marker: the x2 call differs by our INFO0a's samples alone. Of
 * data_index1's call for 20 s: the hash (FNV-1a) of the answerer's octets,
 * all (with ANS_MODE_V34_NO_3429) and from the end of its INFO0 state on
 * (with or without), of the caller's samples, and the frames each end got.
 * With 2743 and 2800 offered by both ends (sr_on) bits 12 and 13 of both
 * INFO0s differ as well, and nothing after them. */
#define X3_A_ALL   0xcfe8dfd7u
#define X3_A_AFTER 0xc1f647f5u
#define X3_O_ALL   0x53c5d674u
#define X3_GOOD_O  1008L
#define X3_GOOD_A  954L

typedef struct { uint32_t a_all, a_after, o_all; int on; } x3h_t;
static void fnv(uint32_t *h, unsigned v) { *h = (*h ^ v) * 16777619u; }

static void x3_call(unsigned amodes, int sr_on, x3h_t *h)
{
    lc_reset(); LC.max_rx = 32000;
    start(X2A | amodes, X2O, 0, 0);
    A.cfg.v34_sr_on = O.cfg.v34_sr_on = (uint8_t)sr_on;
    h->a_all = h->a_after = h->o_all = 2166136261u; h->on = 0;
    while (L.n < 8000L * 20 && O.phase != ORIG_FAILED && A.phase != ANS_FAILED) {
        step();
        if ((A.phase == ANS_V34 && A.v34.state == V34A_PHASE2 && A.v34.p2.state != P2N_INFO0) || A.phase == ANS_X2)
            h->on = 1;
        fnv(&h->a_all, L.down[(L.n - 1) & (DL - 1)]);
        if (h->on) fnv(&h->a_after, L.down[(L.n - 1) & (DL - 1)]);
        fnv(&h->o_all, (uint16_t)L.up[(L.n - 1) & (DL - 1)]);
    }
    printf("  x2 call%s: A %08x after %08x, O %08x; frames caller %ld good %ld bad, answerer %ld good %ld bad;"
           " %d down / %d up, INFO0a %s 3429\n", amodes ? " (opt-out)" : sr_on ? " (2743 and 2800 on)" : "", (unsigned)h->a_all, (unsigned)h->a_after,
           (unsigned)h->o_all, HO.good, HO.bad, HA.good, HA.bad, O.rx_bitrate, O.bitrate,
           (A.v34.p2.cfg.sr_mask & P2N_SR_3429) ? "with" : "without");
    CHECK_EQ_I(O.modulation, ORIG_MOD_X2); CHECK_EQ_I(A.modulation, ANS_MOD_X2);
    CHECK_EQ_I(A.v34.p2.x2_marker, X2C_MARKER_BODY);
    CHECK(orig_moving(&O) && answer_moving(&A));
    CHECK_EQ_I(O.rx_bitrate, 32000); CHECK_EQ_I(O.bitrate, 28800);
    CHECK_EQ_I(HO.bad, 0); CHECK_EQ_I(HA.bad, 0);
    CHECK_EQ_I(HO.good, X3_GOOD_O); CHECK_EQ_I(HA.good, X3_GOOD_A);
    CHECK_EQ_I(h->o_all == X3_O_ALL, !sr_on);
}

static void info0a_3429(void)
{
    x3h_t h;
    x3_call(0, 0, &h);
    CHECK((A.v34.p2.cfg.sr_mask & P2N_SR_3429) != 0);
    CHECK(h.a_all != X3_A_ALL); CHECK_EQ_I(h.a_after, X3_A_AFTER);
    x3_call(ANS_MODE_V34_NO_3429, 0, &h);
    CHECK_EQ_I(A.v34.p2.cfg.sr_mask & P2N_SR_3429, 0);
    CHECK_EQ_I(h.a_all, X3_A_ALL); CHECK_EQ_I(h.a_after, X3_A_AFTER);
    x3_call(0, P2N_SR_27XX, &h);
    CHECK_EQ_I(A.v34.p2.cfg.sr_mask & P2N_SR_27XX, P2N_SR_27XX);
    CHECK(h.a_all != X3_A_ALL); CHECK_EQ_I(h.a_after, X3_A_AFTER);
}

static void fall_forward(void)
{
    lc_reset(); LC.max_rx = 54666;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(3000);                               /* our rate change 2 s into data */
    CHECK(to_data(10000));
    call_ok("fall forward", 3000, 54666, 28800);
    CHECK_EQ_I(O.e.x2.renegs, 1);
    CHECK_EQ_I(O.e.x2.index, 14);
}

static void pad3(void)
{
    lc_reset(); LC.pad = 1; LC.max_rx = 48000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000)); run(3000); CHECK(to_data(10000));
    call_ok("pad 3 dB", 3000, 0, 28800);
    CHECK_EQ_I(O.e.x2.pad, 1);
    CHECK_EQ_I(A.u.x2.pad_mode, 1);
}

static void pad6(void)
{
    lc_reset(); LC.pad = 2; LC.max_rx = 48000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000)); run(3000); CHECK(to_data(10000));
    call_ok("pad 6 dB", 3000, 0, 28800);
    CHECK_EQ_I(O.e.x2.pad, 2);
    CHECK_EQ_I(A.u.x2.pad_mode, 2);
}

static void up28800_default(void)
{
    lc_reset(); LC.max_rx = 32000; LC.oopts = X2C_OPT_UP31200;   /* ours asks; the record (F33C) holds it */
    start(X2A, X2O, 0, 0);
    call_ok("F33C, our option", 2000, 32000, 28800);
    CHECK_EQ_I(O.e.x2.rec_up_n, 12);
}

static void up31200(void)
{
    lc_reset(); LC.max_rx = 32000; LC.up31 = 1; LC.oopts = X2C_OPT_UP31200; LC.noise = 42;
    start(X2A, X2O, 0, 0);
    call_ok("F37C, our option, 42 dB", 2000, 32000, 31200);
    printf("    the line by our measure: N %d\n", O.e.x2.line_n);
    lc_reset(); LC.max_rx = 32000; LC.up31 = 1; LC.noise = 42;
    start(X2A, X2O, 0, 0);
    call_ok("F37C, without our option", 2000, 32000, 28800);
    lc_reset(); LC.max_rx = 32000; LC.up31 = 1; LC.oopts = X2C_OPT_UP31200; LC.noise = 35;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    report("F37C, our option, 35 dB");
    printf("    the line by our measure: N %d (%d bit/s)\n", O.e.x2.line_n, O.e.x2.line_n * 2400);
    CHECK(O.bitrate > 0 && O.bitrate <= O.e.x2.line_n * 2400);
    CHECK(O.bitrate < 31200);
}

/* Review Focus 3: a server that ends its record 45 ms after it began,
 * whether it has heard our E or not; 50 ms each way */
static void record_switch(void)
{
    lc_reset(); LC.max_rx = 32000; LC.sw45 = 1; LC.d_ac = 400; LC.d_ca = 400;
    start(X2A, X2O, 0, 0);
    call_ok("the switch without our E", 3000, 32000, 28800);
    CHECK(L.sw_done);
    CHECK_EQ_I(L.sw_got_e, 0);          /* the server had not heard our E */
    printf("    the server switched at %.3f s without our E\n", L.sw_at / 8000.0);
}

static void our_retrain(void)
{
    lc_reset(); LC.max_rx = 32000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(1000);
    CHECK_EQ_I(orig_retrain(&O), 0);
    run(200);
    CHECK(orig_retraining(&O));
    call_ok("after our retrain", 3000, 32000, 28800);
    CHECK_EQ_I(O.e.x2.retrains, 1); CHECK_EQ_I(O.e.x2.retrains_ours, 1);
    CHECK_EQ_I(A.u.x2.rt_far, 1);
}

static void server_retrain(void)
{
    lc_reset(); LC.max_rx = 32000; LC.amodes = ANS_MODE_X2_SERVER_RT; LC.mute_up = 3000;     /* past the loss limit, 2.5 s */
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(4000);
    call_ok("after the server's retrain", 3000, 32000, 28800);
    CHECK_EQ_I(O.e.x2.retrains, 1); CHECK_EQ_I(O.e.x2.retrains_ours, 0);
    CHECK_EQ_I(A.u.x2.rt_ours, 1);
}

static void retrain_third(void)
{
    int k;
    lc_reset(); LC.max_rx = 32000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    for (k = 0; k < 2; k++) { run(1000); CHECK_EQ_I(orig_retrain(&O), 0); run(200); CHECK(to_data(30000)); }
    run(1000);
    CHECK_EQ_I(orig_retrain(&O), 0);
    run(2000);
    report("the third retrain");
    CHECK_EQ_I(O.phase, ORIG_FAILED);
    CHECK_EQ_I(O.end, ORIG_END_RETRAIN);
    CHECK_EQ_I(O.e.x2.error, X2C_ERR_RETRAINS);
}

static void reneg_bad_b1(void)
{
    lc_reset(); LC.max_rx = 48000; LC.corrupt_rstart = 1;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(3000);                       /* the rate change, its start corrupted: our retrain */
    LC.corrupt_rstart = 0;
    CHECK(O.e.x2.retrains_ours == 1);
    /* back at index 1, and 2 s later our rate change again, clean now */
    CHECK(to_data(30000));
    run(3000);
    call_ok("after the bad start", 2000, 48000, 28800);
    CHECK_EQ_I(O.e.x2.renegs, 1);
}

/* a server that answers our S with its marker, before our MP, and repeats
 * its record until it has our E: more than 43 of them */
static x2tx_t early;
static hdlc_t HS;
static int early_on, early_recs;
static int early_down(uint8_t o)
{
    (void)o;
    if (!early_on) {
        if (O.phase != ORIG_X2 || O.e.x2.state != X2CL_RENEG || A.phase != ANS_X2 || A.u.x2.tx.fpos != X2MAP_N) return -1;
        early = A.u.x2.tx;
        x2tx_data(&early, O.e.x2.new_index, 0, h_get, &HS);
        x2tx_go(&early);
        early_on = 1;
        return -1;                  /* the frame's last octet; the marker from the next */
    }
    if (early.seg == X2TX_RREC && early.records == X2TX_RREC_N && early.rec_frame == 1 && early_recs < 100) {
        early.records--; early_recs++;
    }
    return x2tx_tick(&early);
}

static void early_marker(void)
{
    long good, bad;
    int k;
    lc_reset(); LC.max_rx = 54666; LC.down = early_down;
    memset(&HS, 0, sizeof HS); early_on = early_recs = 0;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    for (k = 0; k < 400 && O.phase == ORIG_X2 && !O.e.x2.renegs; k++) run(10);
    CHECK(early_on && early_recs == 100);
    CHECK_EQ_I(O.e.x2.renegs, 1);
    run(100);
    good = HO.good; bad = HO.bad;
    run(2000);
    printf("  a marker before our MP, %d records: %d down, %ld good / %ld bad frames in 2 s\n",
           X2TX_RREC_N + early_recs, O.rx_bitrate, HO.good - good, HO.bad - bad);
    CHECK_EQ_I(O.rx_bitrate, 54666); CHECK_EQ_I(O.e.x2.retrains, 0);
    CHECK(HO.good - good >= 100); CHECK_EQ_I(HO.bad - bad, 0);
}

/* A server that repeats 09B0 until it hears our S: 40 words (a short line)
 * and 300 (some 350 ms of round trip) in place of 99, and 099F with a wrong
 * octet */
static int jw_hurt;
static int jw_down(uint8_t o)
{
    if (jw_hurt && A.phase == ANS_X2 && A.u.x2.tx.seg == X2TX_JW && A.u.x2.tx.n == 99 * 12 + 4) { jw_hurt = 0; return o ^ 0x80; }
    return o;
}
static void j_words(void)
{
    static const struct { int words, hurt; } J[] = { { 40, 0 }, { 300, 0 }, { 99, 1 } };
    int i;
    for (i = 0; i < 3; i++) {
        long lim;
        int more = J[i].words - 99;
        lc_reset(); LC.max_rx = 32000; LC.down = jw_down; jw_hurt = J[i].hurt;
        start(X2A, X2O, 0, 0);
        for (lim = L.n + 8L * 40000; L.n < lim && O.phase != ORIG_FAILED && more != 0; step()) {
            x2tx_t *t = &A.u.x2.tx;
            if (A.phase != ANS_X2 || t->seg != X2TX_JW || t->n != 12) continue;
            /* at the second word: past the words left out, or over it again */
            if (more < 0) { t->n -= 12 * more; more = 0; }
            else { t->n = 0; more--; }
        }
        CHECK_EQ_I(more, 0);
        call_ok(J[i].hurt ? "099F damaged" : J[i].words < 99 ? "40 J words" : "300 J words", 2000, 32000, 28800);
        CHECK_EQ_I(jw_hurt, 0); CHECK_EQ_I(O.e.x2.retrains, 0);
    }
}

/* D-C1, Review Focus 4: A-law at both ends */
static void alaw(void)
{
    long go, ga, bo, ba;
    lc_reset(); LC.max_rx = 48000; LC.amodes = ANS_MODE_X2_ALAW;
    start(X2A, X2O, X2C_OPT_ALAW, 1);
    CHECK(to_data(40000));
    run(3000);
    CHECK(to_data(10000));
    data_for(6000, &go, &ga, &bo, &ba);
    report("A-law");
    printf("    caller got %ld good / %ld bad frames, answerer %ld / %ld\n", go, bo, ga, ba);
    CHECK_EQ_I(O.modulation, ORIG_MOD_X2);
    CHECK(go >= 200 && ga >= 200);
    CHECK(bo == 0 && ba == 0);
    CHECK(O.e.x2.cfg.alaw);
}

/* an A -> mu -> A transcoder: the call ends in bounded time, or never
 * reports data with the downstream undecodable */
static void alaw_transcoded(void)
{
    long go, ga, bo, ba;
    lc_reset(); LC.max_rx = 48000; LC.amodes = ANS_MODE_X2_ALAW; LC.transcode = 1;
    start(X2A, X2O, X2C_OPT_ALAW, 1);
    run(60000);
    report("A-law transcoded");
    if (O.phase == ORIG_FAILED) {
        printf("    ended: %d (x2 error %d)\n", O.end, O.e.x2.error);
        CHECK(O.end == ORIG_END_X2_FAILED || O.end == ORIG_END_LOST || O.end == ORIG_END_RETRAIN);
    } else {
        data_for(2000, &go, &ga, &bo, &ba);
        printf("    still up: %ld good / %ld bad frames down\n", go, bo);
        CHECK(bo == 0);         /* data reported: it must be decodable */
    }
}

/* review I2: the server silent in data mode at index 14 (silence decodes
 * as frames there): our retrain on the downstream's level */
static void lost_index14(void)
{
    long at;
    lc_reset(); LC.max_rx = 54666;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000)); run(3000); CHECK(to_data(10000));
    CHECK_EQ_I(O.e.x2.index, 14);
    at = L.n; L.dn_mute_from = at; L.dn_mute_to = at + 8000L * 2;
    while (L.n < at + 8000L * 2 && O.e.x2.retrains_ours == 0) step();
    report("the server silent at index 14");
    printf("    our retrain %.3f s after the silence began\n", (L.n - at) / 8000.0);
    CHECK_EQ_I(O.e.x2.retrains_ours, 1);
    CHECK(L.n - at < 8000L * 1);
}

/* review I3: the waits that orig's 60 s guard does not bound once a call
 * has been connected, checked on the engine alone: a retrain's L1 that
 * never ends, an MP that never gets its acknowledged record */
static void bounded_waits(void)
{
    static x2c_t c;
    x2c_cfg cfg;
    long k;
    uint32_t ph = 0;
    memset(&cfg, 0, sizeof cfg);
    cfg.level = 3000;
    x2c_init(&c, &cfg);
    c.state = X2CL_RT; c.rt = X2CL_RT_L1; c.rt_at = c.now; c.connected = 1;
    dpskrx_init(&c.rx, DPSK_FC_B);         /* (rt_start's, which this skips) */
    for (k = 0; k < 8000L * 30 && c.state != X2CL_ENDED; k++) {
        ph += 0x0CCCCCCDu;                              /* 500 Hz, loud: an L1 that never stops */
        (void)x2c_tick(&c, (int16_t)(8000.0 * sin((double)ph / 4294967296.0 * 6.283185307179586)));
    }
    printf("  an endless L1: ended after %.2f s, error %d\n", k / 8000.0, c.error);
    CHECK_EQ_I(c.error, X2C_ERR_RETRAIN);
    CHECK(k < 8000L * 16);
    x2c_init(&c, &cfg);
    c.state = X2CL_MP; c.t_mp = c.now; c.recs = 1; c.connected = 1;
    for (k = 0; k < 8000L * 30 && c.state != X2CL_ENDED; k++) (void)x2c_tick(&c, 0);
    printf("  records without the acknowledge: ended after %.2f s, error %d\n", k / 8000.0, c.error);
    CHECK_EQ_I(c.error, X2C_ERR_NO_RECORD);
    CHECK(k < 8000L * 13);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } cases[] = {
        { "cm_inverted", cm_inverted }, { "marker", marker }, { "not_x2_server", not_x2_server },
        { "symmetric_only", symmetric_only },
        { "data_index1", data_index1 }, { "fall_forward", fall_forward }, { "pad3", pad3 }, { "pad6", pad6 },
        { "up28800_default", up28800_default }, { "up31200", up31200 }, { "record_switch", record_switch },
        { "our_retrain", our_retrain }, { "server_retrain", server_retrain }, { "retrain_third", retrain_third },
        { "reneg_bad_b1", reneg_bad_b1 }, { "early_marker", early_marker }, { "j_words", j_words }, { "alaw", alaw }, { "alaw_transcoded", alaw_transcoded },
        { "lost_index14", lost_index14 }, { "bounded_waits", bounded_waits }, { "info0a_3429", info0a_3429 },
    };
    int ncases = (int)(sizeof cases / sizeof cases[0]), only = t_case_arg(argc, argv, ncases), i;
    for (i = 0; i < ncases; i++) {
        if (!T_CASE(only, i + 1)) continue;
        printf("%s:\n", cases[i].name);
        cases[i].fn();
    }
    T_REPORT("test_orig_x2");
}
