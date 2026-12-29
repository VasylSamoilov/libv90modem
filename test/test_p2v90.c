/* V.90 Phase 2, analogue modem (modem/p2call in its V.90 mode, 9.2.2)
 * against the library's digital modem (modem/p2d, 9.2.1) over a delayed,
 * attenuated, noisy, echoing path: the INFO exchange, INFO1a of Table 10 as
 * the digital modem reads it, the round trip as both ends measure it (each
 * end's figure depends on the other's 40 ms turn-round), the upstream
 * symbol rate from INFO1d, the recovery procedures, and the time-outs. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/p2call.h"
#include "../modem/p2d.h"

#define MAXD 4096

typedef struct {
    int d_ad, d_da;             /* one-way delays: analogue -> digital, digital -> analogue */
    double g_ad, g_da;          /* gains */
    double echo;                /* each end's own signal into its receiver */
    double noise;               /* RMS at each receiver */
    int io;                     /* the analogue modem's own sample path, out and back (samples) */
    int dio;                    /* the digital modem's, the same */
    int mute_ad_to;             /* analogue -> digital dead until this sample */
    int digital_dead_from;      /* the digital modem stops (silent) from this sample, 0 = never */
    int up_sr_mask;             /* the digital modem's INFO1d offer */
    const info0_t *retrain;     /* the analogue modem in a retrain's Phase 2, this the first INFO0d */
    int d_reinit;               /* the digital modem starts over each time it leaves P2D_INFO0 */
    int drop_info1d;            /* this many of the digital modem's INFO1d lost; after each the
                                   analogue modem starts Phase 2 again, INFO0a repeated (ack 0)
                                   until INFO0d is in: the caller of an ISP call (cc260f5a) */
    int restart_in;             /* != 0: the analogue modem starts over (as above) once, 20 ms
                                   into this state of the digital modem's */
    int mute_ad_in;             /* != 0: analogue -> digital dead while the digital modem is in
                                   this state, until it has gone back to INFO0 once */
    int v92;                    /* both ends V.92, PCM upstream allowed (Table 17 / 18/V.92) */
    const info1a_t *info1a;     /* the analogue modem sends this INFO1a instead of its own */
    int mute_first_in;          /* != 0: analogue -> digital dead while the digital modem is in
                                   this state before its first retrain within Phase 2 */
    int quiet_info1d;           /* the digital modem's first INFO1d lost (2: every one); the caller
                                   does not start over (9.2.2.2.4) */
    int lost_rev3;              /* digital -> analogue dead over the digital modem's reversal before
                                   its L1 (9.2.1.1.6), the first time (2: every time) */
    int dead_info1d;            /* the digital modem gone from its INFO1d on */
    int a_rt_ms;                /* the caller, done with Phase 2 while the digital modem waits
                                   for INFO1a, retrains (Tone A, 9.5.2.1) this many ms later */
    int marks;                  /* the caller sends INFOMARKSa from 100 ms into its wait for
                                   INFO1d, in place of Tone A (9.2.2.2.4's, early) */
    int a_quiet;                /* the caller silent once our INFO1d has gone out */
    int a_gives_up;             /* the caller silent for good where it would retrain within Phase 2
                                   (9.2.2.2.4), as a caller that ends the call there */
    int answer_rt;              /* the caller answers our retrain (9.5.2.2): Tone B again */
    int mute_rev2_after_rt;     /* analogue -> digital dead in every P2D_WAIT_REV2 after our
                                   retrain within Phase 2 (its second reversal lost) */
    int seconds;
} scen_t;

typedef struct { p2d_t d; p2call_t a; int a_done, d_done; int l12_samples; int d_inits; int tone_at; int a_inits;
                 int a_rt, marks_ms, rt_sil, rev3s; } run_t;

/* noise without the C library's maths (its log and sqrt differ in the last
 * bit between libraries, and so would this test's output): the sum of four
 * uniform integers, about Gaussian, unit RMS */
static uint32_t nz;
static double noise1(void)
{
    int32_t a = 0;
    int i;
    for (i = 0; i < 4; i++) { nz = nz * 1664525u + 1013904223u; a += (int32_t)(nz >> 16) - 32768; }
    return a / 37837.2;         /* 32768 * sqrt(4 / 3) */
}

static int16_t clip16(double v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : floor(v + 0.5)); }

static void run(const scen_t *s, run_t *r)
{
    static double ba[MAXD], bd[MAXD];
    static int16_t aio[MAXD], dib[MAXD];
    p2d_cfg dc;
    p2call_cfg ac;
    int n, dropping = 0, drops = s->drop_info1d, marks_on = 0, sent1d = 0;
    static dpsktx_t mk;
    uint8_t ones[64];
    memset(ones, 1, sizeof ones);
    memset(ba, 0, sizeof ba); memset(bd, 0, sizeof bd); memset(aio, 0, sizeof aio); memset(dib, 0, sizeof dib);
    memset(r, 0, sizeof *r);
    nz = 3;
    memset(&dc, 0, sizeof dc);
    dc.tx_dbm0 = -12; dc.max_tx_code = 23; dc.io_delay = s->dio; dc.up_sr_mask = s->up_sr_mask ? s->up_sr_mask : (1 << 3) | (1 << 4);
    p2d_init(&r->d, &dc);
    if (s->v92) p2d_offer_v92(&r->d, 1);
    memset(&ac, 0, sizeof ac);
    ac.level = 4000; ac.io_delay = s->io; ac.uinfo = 90; ac.md_len = 15; ac.v92 = s->v92;
    if (s->retrain) p2call_init_v90_retrain(&r->a, &ac, s->retrain);
    else p2call_init_v90(&r->a, &ac);
    r->a_done = r->d_done = -1;
    for (n = 0; n < s->seconds * 8000; n++) {
        double xa, xd;
        int16_t ta, td, rxa;
        int prev_d;
        /* what reaches each receiver now */
        xd = s->g_ad * ba[(n - s->d_ad + MAXD) % MAXD] + s->echo * bd[(n - 1 + MAXD) % MAXD] + s->noise * noise1();
        xa = s->g_da * bd[(n - s->d_da + MAXD) % MAXD] + s->echo * ba[(n - 1 + MAXD) % MAXD] + s->noise * noise1();
        if (n < s->mute_ad_to || (s->mute_ad_in && !r->d.n_restart && r->d.state == (p2d_state)s->mute_ad_in))
            xd = s->echo * bd[(n - 1 + MAXD) % MAXD];
        if (s->mute_rev2_after_rt && r->rt_sil > 0 && r->d.state == P2D_WAIT_REV2)
            xd = s->echo * bd[(n - 1 + MAXD) % MAXD];
        if (s->mute_first_in && !r->d.n_recover && !r->a_rt && r->d.state == (p2d_state)s->mute_first_in)
            xd = s->echo * bd[(n - 1 + MAXD) % MAXD];
        /* the analogue modem's own path: io / 2 out, io / 2 back */
        aio[n % MAXD] = clip16(xa);
        rxa = aio[(n - s->io / 2 + MAXD) % MAXD];
        prev_d = r->d.state;
        /* the digital modem's: dio / 2 back, dio - dio / 2 out */
        dib[n % MAXD] = clip16(xd);
        td = (s->digital_dead_from && n >= s->digital_dead_from) ? 0 : p2d_tick(&r->d, dib[(n - s->dio / 2 + MAXD) % MAXD]);
        if (r->d.state == P2D_INFO1D) sent1d = 1;
        if (s->quiet_info1d && (!r->d.n_recover || s->quiet_info1d == 2) && r->d.state == P2D_INFO1D) td = 0;
        if (s->dead_info1d && sent1d) td = 0;
        if (r->d.state == P2D_REPLY3) {
            if (prev_d != P2D_REPLY3) r->rev3s++;
            if (s->lost_rev3 == 2 || (s->lost_rev3 && r->rev3s == 1)) td = 0;
        }
        if (r->d.state == P2D_RT_SIL && prev_d != P2D_RT_SIL) r->rt_sil++;
        if ((s->answer_rt && prev_d == P2D_RT_SIL && r->d.state == P2D_WAIT_REV1)
            || (s->a_rt_ms && !r->a_rt && r->a.state == P2L_DONE && r->d.state == P2D_WAIT_INFO1A
                && r->a_done >= 0 && n - r->a_done >= 8 * s->a_rt_ms)) {
            /* the caller in a retrain's Phase 2 (9.5.2): Tone A, and on Tone B
             * its reversal (p2call_init_v90_retrain) */
            info0_t i0 = r->a.info0d;
            p2call_init_v90_retrain(&r->a, &ac, &i0);
            r->a_rt++; marks_on = 0; r->a_done = -1;
        }
        if (s->marks && !marks_on && !r->a_rt && r->a.state == P2L_A_WAIT_INFO1D && r->a.t == 8 * 100) {
            /* INFOMARKSa until Tone B (9.2.2.2.4's, here 100 ms into the wait) */
            marks_on = 1; r->marks_ms = n / 8; r->a_done = -1;
            dpsktx_init(&mk, DPSK_FC_A, ac.level, 1);
        }
        if (s->d_reinit && r->d.state != P2D_INFO0) { p2d_init(&r->d, &dc); r->d_inits++; }
        if (drops && r->d.state == P2D_INFO1D) dropping = 1;
        if (dropping) td = 0;
        if (dropping && r->d.state != P2D_INFO1D && r->d.t >= 8 * 100) {
            /* 100 ms after the lost INFO1d: the caller starts over */
            dropping = 0; drops--;
            p2call_init_v90(&r->a, &ac);
            r->a_inits++;
        }
        if (s->restart_in && !r->a_inits && r->d.state == (p2d_state)s->restart_in && r->d.t == 8 * 20) {
            p2call_init_v90(&r->a, &ac);
            r->a_inits++;
        }
        /* the ISP's caller repeated INFO0a (ack 0) every 82 ms until INFO0d came;
         * p2call by itself sends one, then Tone A, as it hears only silence */
        if (r->a_inits && r->a.state == P2L_A_INFO0 && !r->a.got0d) r->a.resend = 1;
        {
            int was = r->a.state;
            ta = p2call_tick(&r->a, rxa);
            if (marks_on) { if (!dpsktx_busy(&mk)) dpsktx_send(&mk, ones, (int)sizeof ones); ta = dpsktx_tick(&mk); }
            if (s->a_quiet && sent1d && !r->a_rt && (r->a.state == P2L_A_WAIT_INFO1D || r->a.state == P2L_FAILED || r->a.restarts)) ta = 0;
            if (s->a_gives_up && r->a.restarts) ta = 0;
            if (s->info1a && was != P2L_A_INFO1A && r->a.state == P2L_A_INFO1A) {
                /* in the tick that queued p2call's own INFO1a: ours instead, the same length */
                uint8_t bits[INFO_MAX_BITS];
                int nb = info1a_build(s->info1a, bits);
                dpsktx_send(&r->a.tx, bits, nb);
            }
        }
        bd[(n + s->dio - s->dio / 2) % MAXD] = td;
        ba[(n + s->io - s->io / 2) % MAXD] = ta;         /* on the line io - io/2 samples later */
        ba[(n + 1 + s->io - s->io / 2) % MAXD] = 0;
        if (r->a.probing) r->l12_samples++;
        if (r->a.state == P2L_A_WAIT_INFO1D && !r->tone_at) r->tone_at = n;     /* our Tone A (9.2.2.1.8) */
        if (r->a_done < 0 && (r->a.state == P2L_DONE || r->a.state == P2L_FAILED)) r->a_done = n;
        if (r->d_done < 0 && (r->d.state == P2D_DONE || r->d.state == P2D_FAILED)) r->d_done = n;
        if (r->a_done >= 0 && (r->d_done >= 0 || s->d_reinit)) break;
    }
}

static scen_t base(void)
{
    scen_t s;
    memset(&s, 0, sizeof s);
    s.d_ad = 80; s.d_da = 80; s.g_ad = 0.5; s.g_da = 0.5; s.echo = 0.1; s.noise = 2; s.seconds = 12;
    return s;
}

static void report(const char *name, const scen_t *s, const run_t *r)
{
    printf("  %-44s analogue %d (err %d) at %d ms, digital %d at %d ms; rtd %d / %d (line %d); up %d, INFO1a: v90 %d, UINFO %d, MD %d, up_sr %d\n",
           name, r->a.state, r->a.error, r->a_done / 8, r->d.state, r->d_done / 8, r->a.rtd, r->d.rtd,
           s->d_ad + s->d_da, r->a.sym_rate, r->d.info1a.v90, r->d.info1a.uinfo, r->d.info1a.md_len, r->d.info1a.up_sr);
}

static void check_ok(const scen_t *s, const run_t *r)
{
    CHECK_EQ_I(r->a.state, P2L_DONE);
    CHECK_EQ_I(r->d.state, P2D_DONE);
    CHECK_EQ_I(r->d.info1a.v90, 1);
    CHECK_EQ_I(r->d.info1a.uinfo, 90);
    CHECK_EQ_I(r->d.info1a.md_len, 15);
    CHECK_EQ_I(r->d.info1a.up_sr, r->a.sym_idx);
    CHECK_NEAR(r->a.rtd, s->d_ad + s->d_da, 3);
    CHECK_NEAR(r->d.rtd, s->d_ad + s->d_da, 3);
    /* what INFO1d asked of our transmitter at that rate */
    CHECK_EQ_I(r->a.tx_hi_carrier, r->d.info1d.sr[r->a.sym_idx].hi_carrier);
    CHECK_EQ_I(r->a.tx_preemph, r->d.info1d.sr[r->a.sym_idx].preemph);
    CHECK_EQ_I(r->a.tx_pwr_red, r->d.info1d.min_pwr_red);
    CHECK(r->d.info1d.sr[r->a.sym_idx].max_rate > 0);
}

/* The first Tone A reversal of a retrain (9.5.2, then 9.2.2.1.3): time from
 * the start of the digital modem's Tone B to the reversal, both at the
 * analogue modem's line, in samples. -1: none within a second. Tone A has
 * run for 200 ms when Tone B begins, as when the retrain is ours. */
static int retrain_reversal(int v92)
{
    p2call_cfg ac;
    p2call_t a;
    dpsktx_t tb;
    dpskrx_t ra;
    info0_t i0d;
    int n, from = 8 * 200;
    int16_t x;
    memset(&ac, 0, sizeof ac);
    ac.level = 4000; ac.uinfo = 90; ac.md_len = 15; ac.v92 = v92;
    memset(&i0d, 0, sizeof i0d);
    p2call_init_v90_retrain(&a, &ac, &i0d);
    dpsktx_init(&tb, DPSK_FC_B, 4000, 0);
    dpskrx_init(&ra, DPSK_FC_A);
    for (n = 0; n < from + 8000; n++) {
        int16_t y;
        if (n == from) dpsktx_on(&tb);
        x = dpsktx_tick(&tb);
        y = p2call_tick(&a, x);
        if (dpskrx_tick(&ra, y) & DPSK_EV_REVERSAL) return n - DPSK_RX_REV_DELAY - (from + DPSK_TX_DELAY);
    }
    return -1;
}

int main(void)
{
    scen_t s;
    run_t r;
    int i;

    printf("V.90 Phase 2: the analogue modem (p2call) against the digital modem (p2d)\n");
    s = base();
    run(&s, &r);
    report("10 ms each way, echo, noise", &s, &r);
    check_ok(&s, &r);
    CHECK_EQ_I(r.a.sym_rate, 3200);
    /* L1 160 ms and L2 until Tone B: the digital modem listens to 460 ms of L2 */
    printf("    our probing lasted %d ms\n", r.l12_samples / 8);
    CHECK(r.l12_samples > 8 * 500 && r.l12_samples < 8 * 800);
    /* 9.2.2.1.8 lets us read the digital modem's L2 for up to 500 ms; we
     * read it for no more than 300 ms from its start (it began 10 ms before
     * probe_from), so that a far end waiting 600 ms plus a round trip from
     * the start of its L2 hears our Tone A with time to spare */
    printf("    our Tone A %d ms after the start of the digital modem's L2\n", (r.tone_at - (r.a.probe_from - 80)) / 8);
    CHECK(r.tone_at - (r.a.probe_from - 80) <= 8 * 300);

    s = base(); s.d_ad = 300; s.d_da = 250; s.g_ad = 0.2; s.g_da = 0.15; s.echo = 0.3; s.noise = 10;
    run(&s, &r);
    report("69 ms round trip, 14 / 16 dB loss, strong echo", &s, &r);
    check_ok(&s, &r);

    s = base(); s.io = 96;
    run(&s, &r);
    report("our own sample path 12 ms (io_delay)", &s, &r);
    check_ok(&s, &r);

    /* slower than the turn-round leaves room for (over 202 samples): the
     * reversal is due before the other's is heard, and goes out at once
     * (v90d's HT813 FXO: 295 samples) */
    s = base(); s.io = 300;
    run(&s, &r);
    report("our own sample path 37.5 ms (io_delay)", &s, &r);
    CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
    CHECK_NEAR(r.a.rtd, s.d_ad + s.d_da, 3);
    CHECK_NEAR(r.d.rtd, s.d_ad + s.d_da + 300 - 202, 3);    /* our reversal as late as that */

    s = base(); s.dio = 300;
    run(&s, &r);
    report("the digital modem's own path 37.5 ms", &s, &r);
    CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
    CHECK_NEAR(r.d.rtd, s.d_ad + s.d_da, 3);
    CHECK_NEAR(r.a.rtd, s.d_ad + s.d_da + 300 - 202, 3);

    /* the boundary, 203 samples: 0.7.7 lost the reversal from here (it is due
     * at the tick before the state that sends it begins); one sample late */
    s = base(); s.io = 203;
    run(&s, &r);
    report("our own sample path 203 samples (io_delay)", &s, &r);
    CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
    CHECK_NEAR(r.a.rtd, s.d_ad + s.d_da, 3);
    CHECK_NEAR(r.d.rtd, s.d_ad + s.d_da + 1, 3);

    s = base(); s.dio = 203;
    run(&s, &r);
    report("the digital modem's own path 203 samples", &s, &r);
    CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
    CHECK_NEAR(r.d.rtd, s.d_ad + s.d_da, 3);
    CHECK_NEAR(r.a.rtd, s.d_ad + s.d_da + 1, 3);

    s = base(); s.up_sr_mask = 1 << 3;
    run(&s, &r);
    report("the digital modem offers 3000 only", &s, &r);
    check_ok(&s, &r);
    CHECK_EQ_I(r.a.sym_rate, 3000);

    printf("recovery\n");
    s = base(); s.mute_ad_to = 8 * 400;
    run(&s, &r);
    report("our first INFO0a lost (9.2.2.2.1)", &s, &r);
    check_ok(&s, &r);
    CHECK(r.a.n_info0c >= 2);

    s = base(); s.drop_info1d = 1; s.seconds = 30;
    run(&s, &r);
    report("INFO1d lost, the caller back at INFO0a (9.2.1.2.1)", &s, &r);
    printf("    caller restarted %d times, digital back to INFO0 %d times, INFO0d sent %d\n",
           r.a_inits, r.d.n_restart, r.d.n_info0d);
    check_ok(&s, &r);
    CHECK_EQ_I(r.a_inits, 1);
    CHECK_EQ_I(r.d.n_restart, 1);
    CHECK_EQ_I(r.a.info0d.ack, 1);      /* the caller heard our INFO0d with bit 28 set */

    s = base(); s.restart_in = P2D_WAIT_REV2;
    run(&s, &r);
    report("the caller back at INFO0a in WAIT_REV2 (9.2.1.2.1)", &s, &r);
    check_ok(&s, &r);
    CHECK_EQ_I(r.a_inits, 1);
    CHECK_EQ_I(r.d.n_restart, 1);

    /* A caller restarting during probe reception. Even with 305 ms
     * round trip, no extra reversal timeout should precede our reply. */
    s = base(); s.d_ad = s.d_da = 1220; s.restart_in = P2D_PROBE_RX;
    run(&s, &r);
    report("caller back at INFO0a during probing", &s, &r);
    check_ok(&s, &r);
    CHECK_EQ_I(r.a_inits, 1);
    CHECK_EQ_I(r.d.n_restart, 1);
    CHECK_EQ_I(r.d.n_recover, 0);
    CHECK(r.d_done > 0 && r.d_done < 6 * 8000);

    /* the restart unheard in WAIT_REV2: its 2 s run out, and the INFO0a
     * still repeated reaches us in RECOVER (9.2.1.2.3) */
    s = base(); s.mute_ad_in = P2D_WAIT_REV2; s.restart_in = P2D_WAIT_REV2;
    run(&s, &r);
    report("the caller back at INFO0a in RECOVER (9.2.1.2.1)", &s, &r);
    check_ok(&s, &r);
    CHECK_EQ_I(r.a_inits, 1);
    CHECK_EQ_I(r.d.n_restart, 1);
    CHECK(r.d.n_recover >= 1);

    /* 9.2.1.2.5: the caller's Tone A after our L2 not heard (before 0.8.0:
     * P2D_ERR_TONE_A); we retrain (9.5.1.1), the caller answers: re-made in
     * a retrain's Phase 2 (test answer_rt) */
    s = base(); s.mute_first_in = P2D_L2; s.answer_rt = 1; s.seconds = 20;
    run(&s, &r);
    report("no Tone A after our L2: our retrain (9.2.1.2.5)", &s, &r);
    printf("    our retrains in Phase 2 %d, the caller's %d, recoveries %d\n", r.rt_sil, r.a_rt, r.d.n_recover);
    check_ok(&s, &r);
    CHECK_EQ_I(r.rt_sil, 1); CHECK_EQ_I(r.a_rt, 1); CHECK_EQ_I(r.d.n_recover, 1);

    /* ... our caller by itself: its Tone A on for INFO1d, it takes our Tone
     * B after its 9.2.2.2.4 limit, within the window we give it */
    s = base(); s.mute_first_in = P2D_L2; s.seconds = 20;
    run(&s, &r);
    report("... answered by the caller's 9.2.2.2.4", &s, &r);
    CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
    CHECK_EQ_I(r.rt_sil, 1); CHECK_EQ_I(r.a.restarts, 1);

    /* ... and a caller that does not answer our retrain (its Tone A on, no
     * reversal, then gone): the error that began it, P2D_ERR_TONE_A, once the
     * caller's 9.2.2.2.4 window is past (P2D_RT_REV1_MS + 2 RTD + 300 ms
     * in WAIT_REV1), not P2D_ERR_REV 10 s on */
    s = base(); s.mute_first_in = P2D_L2; s.a_gives_up = 1; s.seconds = 20;
    run(&s, &r);
    printf("  no Tone A after our L2, our retrain unanswered: digital %d, error %d at %d ms, retrains in Phase 2 %d\n",
           r.d.state, r.d.error, r.d_done / 8, r.rt_sil);
    CHECK_EQ_I(r.d.state, P2D_FAILED); CHECK_EQ_I(r.d.error, P2D_ERR_TONE_A); CHECK_EQ_I(r.rt_sil, 1);
    CHECK(r.d_done > 0 && r.d_done < 8 * 6500);

    /* ... a caller that answers our retrain (its reversal heard), then
     * whose second reversal is lost every time: 9.2.1.2.3's recoveries,
     * each WAIT_REV1 with its own 10 s, and the end is that recovery's
     * P2D_ERR_REV, not the retrain's cause (the retrain was answered) */
    s = base(); s.mute_first_in = P2D_L2; s.answer_rt = 1; s.mute_rev2_after_rt = 1; s.seconds = 40;
    run(&s, &r);
    printf("  our retrain answered, then the second reversal lost: digital %d, error %d at %d ms, "
           "retrains in Phase 2 %d, recoveries %d\n", r.d.state, r.d.error, r.d_done / 8, r.rt_sil, r.d.n_recover);
    CHECK_EQ_I(r.d.state, P2D_FAILED); CHECK_EQ_I(r.d.error, P2D_ERR_REV); CHECK_EQ_I(r.rt_sil, 1);
    CHECK_EQ_I(r.d.rt_cause, 0);

    /* 9.2.1.2.6: INFO1a lost; the caller, its Phase 3 never begun, retrains
     * (Tone A, 9.5.2.1) 1.2 s after it: we answer it (9.5.1.2) */
    s = base(); s.mute_first_in = P2D_WAIT_INFO1A; s.a_rt_ms = 1200; s.seconds = 20;
    run(&s, &r);
    report("INFO1a lost, the caller's Tone A (9.2.1.2.6)", &s, &r);
    printf("    our retrains in Phase 2 %d, the caller's %d, recoveries %d\n", r.rt_sil, r.a_rt, r.d.n_recover);
    check_ok(&s, &r);
    CHECK_EQ_I(r.rt_sil, 1); CHECK_EQ_I(r.a_rt, 1);

    /* 9.2.1.2.6: our INFO1d lost; the caller waits for it with its Tone A
     * on (9.2.2.1.8): past INFO1a's time-out that Tone A is a retrain to
     * answer (9.5.1.2); the caller takes our Tone B (9.2.2.2.4) */
    s = base(); s.quiet_info1d = 1; s.answer_rt = 1; s.seconds = 20;
    run(&s, &r);
    report("INFO1d lost, the caller's Tone A (9.2.1.2.6)", &s, &r);
    printf("    our retrains in Phase 2 %d, the caller's %d\n", r.rt_sil, r.a_rt);
    check_ok(&s, &r);
    CHECK_EQ_I(r.rt_sil, 1); CHECK_EQ_I(r.a_rt, 1);

    /* 9.2.1.2.6: the same with INFOMARKSa from the caller in place of its
     * Tone A: we retrain (9.5.1.1), it answers (re-made, as above) */
    s = base(); s.quiet_info1d = 1; s.marks = 1; s.answer_rt = 1; s.seconds = 20;
    run(&s, &r);
    report("INFO1d lost, the caller's INFOMARKSa (9.2.1.2.6)", &s, &r);
    printf("    INFOMARKSa from %d ms; our retrains in Phase 2 %d, the caller's %d\n", r.marks_ms, r.rt_sil, r.a_rt);
    check_ok(&s, &r);
    CHECK(r.marks_ms > 0);
    CHECK_EQ_I(r.rt_sil, 1); CHECK_EQ_I(r.a_rt, 1);

    /* and nothing at all after INFO1d: the error, 2 s and a round trip
     * past INFO1a's time-out */
    s = base(); s.quiet_info1d = 1; s.a_quiet = 1; s.seconds = 20;
    run(&s, &r);
    printf("  INFO1d lost, the caller silent: digital %d, error %d at %d ms, retrains in Phase 2 %d\n",
           r.d.state, r.d.error, r.d_done / 8, r.rt_sil);
    CHECK_EQ_I(r.d.state, P2D_FAILED); CHECK_EQ_I(r.d.error, P2D_ERR_INFO1A); CHECK_EQ_I(r.rt_sil, 0);

    /* every L2 unheard: bounded by P2D_MAX_RECOVER */
    s = base(); s.mute_ad_in = P2D_L2; s.answer_rt = 1; s.seconds = 30;
    run(&s, &r);
    printf("  Tone A never heard after L2: digital %d, error %d at %d ms, retrains in Phase 2 %d\n",
           r.d.state, r.d.error, r.d_done / 8, r.rt_sil);
    CHECK_EQ_I(r.d.state, P2D_FAILED);
    CHECK(r.d.error == P2D_ERR_TONE_A || r.d.error == P2D_ERR_TIME);
    CHECK(r.rt_sil <= P2D_MAX_RECOVER);

    /* the caller's own recovery (9.2.2.2.4): no INFO1d within 2000 ms and
     * two round trips, its retrain (9.5.2.1: 70 ms of silence, Tone A),
     * which the digital modem takes as one (9.2.1.2.6) */
    for (i = 0; i < 2; i++) {
        s = base(); s.quiet_info1d = 1; s.v92 = i; s.seconds = 20;
        run(&s, &r);
        report(i ? "V.92: INFO1d lost, the caller's retrain" : "INFO1d lost, the caller's retrain (9.2.2.2.4)", &s, &r);
        printf("    the caller's restarts %d\n", r.a.restarts);
        CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
        CHECK_EQ_I(r.a.restarts, 1);
        CHECK_EQ_I(r.a.pcm_up, i);
        CHECK_NEAR(r.a.rtd, s.d_ad + s.d_da, 3);
        CHECK(r.a_done < 8 * 8000);
    }
    /* the digital modem's reversal before its L1 lost: 9.2.2.2 has no
     * procedure for it, so the same retrain */
    for (i = 0; i < 2; i++) {
        s = base(); s.lost_rev3 = 1; s.v92 = i; s.seconds = 20;
        run(&s, &r);
        report(i ? "V.92: the reversal before L1 lost" : "the reversal before L1 lost (9.2.2.1.7)", &s, &r);
        printf("    the caller's restarts %d\n", r.a.restarts);
        CHECK_EQ_I(r.a.state, P2L_DONE); CHECK_EQ_I(r.d.state, P2D_DONE);
        CHECK_EQ_I(r.a.restarts, 1);
        CHECK_NEAR(r.a.rtd, s.d_ad + s.d_da, 3);
        CHECK(r.a_done < 8 * 10000);
    }
    /* bounded: every one lost, and a digital modem that is gone */
    s = base(); s.quiet_info1d = 2; s.seconds = 60;
    run(&s, &r);
    printf("  every INFO1d lost: the caller %d, error %d at %d ms, restarts %d\n", r.a.state, r.a.error, r.a_done / 8, r.a.restarts);
    CHECK_EQ_I(r.a.state, P2L_FAILED);
    CHECK(r.a.restarts <= 4 && r.a_done > 0 && r.a_done < 8 * 40000);
    s = base(); s.lost_rev3 = 2; s.seconds = 60;
    run(&s, &r);
    printf("  every reversal before L1 lost: the caller %d, error %d at %d ms, restarts %d\n", r.a.state, r.a.error, r.a_done / 8, r.a.restarts);
    CHECK_EQ_I(r.a.state, P2L_FAILED);
    CHECK(r.a.restarts <= 4 && r.a_done > 0 && r.a_done < 8 * 40000);
    s = base(); s.dead_info1d = 1; s.seconds = 60;
    run(&s, &r);
    printf("  the digital modem gone from INFO1d on: the caller %d, error %d at %d ms, restarts %d\n", r.a.state, r.a.error, r.a_done / 8, r.a.restarts);
    CHECK_EQ_I(r.a.state, P2L_FAILED); CHECK_EQ_I(r.a.error, P2L_ERR_REV);
    CHECK(r.a_done > 0 && r.a_done < 8 * 13000);

    s = base(); s.drop_info1d = 1000; s.seconds = 40;
    run(&s, &r);
    printf("  every INFO1d lost: digital %d, error %d at %d ms, caller restarted %d times, digital back to INFO0 %d times\n",
           r.d.state, r.d.error, r.d_done / 8, r.a_inits, r.d.n_restart);
    CHECK_EQ_I(r.d.n_restart, P2D_MAX_RESTART);
    CHECK_EQ_I(r.d.state, P2D_FAILED);
    CHECK_EQ_I(r.d.error, P2D_ERR_INFO1A);
    CHECK(r.d_done > 0 && r.d_done < 8 * P2D_EXCHANGE_MS);

    printf("V.92 INFO1a whose first 33 payload bits pass INFO0a's CRC\n");
    {
        /* Table 18/V.92, one of the 16 parameter sets that do: INFO1a must win */
        info1a_t f;
        memset(&f, 0, sizeof f);
        f.v90 = 1; f.pcm = 1; f.up_sr = 6; f.down_sr = 6;
        f.sections = 2; f.ltot_code = 2; f.lmax_code = 2; f.md_len = 22; f.uinfo = 88;
        s = base(); s.v92 = 1; s.info1a = &f;
        run(&s, &r);
        printf("  sections 2, Ltot 2, Lmax 2, MD 22, UINFO 88: digital %d (err %d, mode %d) at %d ms, back to INFO0 %d times;"
               " INFO1a: pcm %d sections %d ltot %d lmax %d md %d uinfo %d\n",
               r.d.state, r.d.error, r.d.mode, r.d_done / 8, r.d.n_restart, r.d.info1a.pcm, r.d.info1a.sections,
               r.d.info1a.ltot_code, r.d.info1a.lmax_code, r.d.info1a.md_len, r.d.info1a.uinfo);
        CHECK_EQ_I(r.d.state, P2D_DONE);
        CHECK_EQ_I(r.d.mode, P2D_MODE_V92);
        CHECK_EQ_I(r.d.n_restart, 0);
        CHECK_EQ_I(r.d.info1a.sections, 2);
        CHECK_EQ_I(r.d.info1a.ltot_code, 2);
        CHECK_EQ_I(r.d.info1a.lmax_code, 2);
        CHECK_EQ_I(r.d.info1a.md_len, 22);
        CHECK_EQ_I(r.d.info1a.uinfo, 88);

        /* at low SNR (noise 700, about 9 dB) a hunter one symbol phase off
         * may see the first 41 bits clean and the rest not: its INFO0a must
         * still wait for the hunter that has the whole INFO1a */
        s = base(); s.v92 = 1; s.info1a = &f; s.noise = 700; s.d_ad = 100;
        run(&s, &r);
        printf("  the same at noise 700, 100 samples a -> d: digital %d (err %d, mode %d) at %d ms, back to INFO0 %d times\n",
               r.d.state, r.d.error, r.d.mode, r.d_done / 8, r.d.n_restart);
        CHECK_EQ_I(r.d.state, P2D_DONE);
        CHECK_EQ_I(r.d.mode, P2D_MODE_V92);
        CHECK_EQ_I(r.d.n_restart, 0);
    }

    printf("time-outs\n");
    s = base(); s.digital_dead_from = 1;
    run(&s, &r);
    printf("  no digital modem: analogue %d, error %d at %d ms\n", r.a.state, r.a.error, r.a_done / 8);
    CHECK_EQ_I(r.a.state, P2L_FAILED);
    CHECK_EQ_I(r.a.error, P2L_ERR_INFO0);
    CHECK(r.a_done > 0 && r.a_done <= 8 * 8100);
    s = base(); s.digital_dead_from = 8 * 900;          /* gone after the INFO0 exchange */
    run(&s, &r);
    printf("  digital modem gone after INFO0: analogue %d, error %d at %d ms\n", r.a.state, r.a.error, r.a_done / 8);
    CHECK_EQ_I(r.a.state, P2L_FAILED);
    CHECK(r.a_done > 0 && r.a_done < 8 * 11000);

    printf("a retrain's first reversal\n");
    {
        int v92;
        for (v92 = 0; v92 < 2; v92++) {
            int d = retrain_reversal(v92);
            /* 9.2.2.1.3 gives no upper limit. A digital modem that begins to
             * listen 100 ms and a round trip after its retrain began is
             * ready 60 ms after its Tone B for the round trip of 130 ms that
             * a packet network makes: 80 ms and more is in time for it */
            printf("  %s: %.1f ms after Tone B began\n", v92 ? "V.92" : "V.90", d / 8.0);
            CHECK(d >= 8 * 80 && d <= 8 * 130);
        }
    }
    printf("a retrain's Phase 2 bounded (spec D5)\n");
    {
        info0_t i0d;
        s = base();
        run(&s, &r);
        i0d = r.a.info0d;
        /* a digital modem that keeps sending INFO0d: each one sends us back
         * to 9.2.2.1.3, counted as a restart */
        s = base(); s.retrain = &i0d; s.d_reinit = 1; s.seconds = 120;
        run(&s, &r);
        printf("  INFO0d for ever: analogue %d, error %d at %d ms, restarts %d, INFO0a sent %d, digital started %d times\n",
               r.a.state, r.a.error, r.a_done / 8, r.a.restarts, r.a.n_info0c, r.d_inits);
        CHECK_EQ_I(r.a.state, P2L_FAILED);
        CHECK_EQ_I(r.a.error, P2L_ERR_REV);
        CHECK(r.a_done > 0 && r.a_done <= 8 * (4 * 8000 + 1000));
    }
    T_REPORT("p2v90");
}
