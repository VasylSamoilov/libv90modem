/* V.34's echo search (unless V90M_OPT_NO_ECHO_SEARCH: modem/sup34.c, modem/ecfind,
 * qamrx_put_back), the library's two ends over test/line34.h: our echo moves
 * during data mode as a VoIP ATA moves it, or packets towards us are lost,
 * which brings the echo forward and the far end's data with it. The
 * answering modem must find the echo and go on, and both directions must
 * carry data without an error after it. What an ATA does is as recorded
 * behind a Grandstream HT802V2: it jumps, and puts part of it back where our
 * signal is periodic, the S of a renegotiation or a retrain's tones; a lost
 * packet of 20 ms is the whole of what else there was.
 *
 * Will Sowerbutts's test (voip-fixes 690d636, 3ebd21f, 9e5b9f6), with the
 * cases that tested his own answers where the echo stayed (a retrain for a
 * step, held off and remembered; his rate raise) left out: here the
 * supervisor's V.34 rules of 0.8.0 answer those (sup34.c), which the other
 * tests check. Where the search cannot help (an echo farther than it looks),
 * those rules keep the call. One case without the search, for the A/B: the
 * same jump, the rules alone.
 *
 * The data is x^7 + x^6 + 1, which the receiver checks by itself: a sequence
 * of its own would lose its place in a slip. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../modem/answer.h"
#include "../modem/orig.h"
#include "line34.h"

typedef struct { unsigned tx, rx; long n, bad; } prbs_t;
static int p_get(void *u)
{
    prbs_t *p = (prbs_t *)u;
    int b = ((p->tx >> 6) ^ (p->tx >> 5)) & 1;
    p->tx = ((p->tx << 1) | (unsigned)b) & 127;
    return b;
}
static void p_put(void *u, int bit)
{
    prbs_t *p = (prbs_t *)u;
    int want = ((p->rx >> 6) ^ (p->rx >> 5)) & 1;
    if (p->n >= 7 && want != (bit & 1)) p->bad++;
    p->rx = ((p->rx << 1) | (unsigned)(bit & 1)) & 127;
    p->n++;
}

static answer_t A; static orig_t O; static line34_t L; static prbs_t PA, PO;
static int a_fill, io_unknown, owe, periodic, a_search = 1, o_search = 1, sr3429;
/* (sr3429: off, the calls at 3200 baud, where a lost packet of 10 ms is whole
 * symbols and the receiver can be put back; at 3429 it is not, and the search
 * renegotiates: one case below) */

static int16_t a_tick(void *u, int16_t rx)
{
    if (a_fill > 0) { a_fill--; rx = 0; }       /* a slot the host filled */
    return answer_tick((answer_t *)u, rx);
}
static int16_t o_tick(void *u, int16_t rx) { return orig_tick((orig_t *)u, rx); }

#define MODES (V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21)
#define S (&A.u.v34w.srch)                           /* the answerer's search */

/* an ATA's echo some 290 ms away, far_a strong */
static void line_cfg(line34_cfg *lc, double far_a)
{
    memset(lc, 0, sizeof *lc);
    lc->law = 1; lc->gain = 0.5; lc->echo_a = 0.3; lc->echo_c = 0.3; lc->noise = 1500.0 / 316.0; lc->ppm = 30;
    lc->far_a = far_a; lc->d_ac = lc->d_ca = 1160; lc->far_lag = 56;
}

static void run(long samples)
{
    while (samples-- > 0) {
        /* the ATA: what it owes, 50 samples at a time, 50 ms into each periodic stretch */
        int p = A.phase == ANS_V34 && (A.v34.state == V34A_RETRAIN || A.v34.state == V34A_PHASE2 || A.v34.dx.txsig == DXS_S);
        periodic = p ? periodic + 1 : 0;
        if (periodic % 1200 == 400 && (owe > 60 || owe < -60)) {
            int c = owe > 0 ? -50 : 50;
            L.c.d_ac += c; owe += c;
        }
        (void)line34_step(&L, a_tick, &A, o_tick, &O);
    }
}
static int moving(void) { return O.connected && orig_moving(&O) && A.connected && answer_moving(&A); }
static int to_data(int max_ms)
{
    long end = L.n + 8L * max_ms;
    while (L.n < end) {
        run(8);
        if (moving()) return 1;
        if (A.phase == ANS_FAILED || O.phase == ORIG_FAILED) return 0;
    }
    return 0;
}
static int up(const line34_cfg *lc)
{
    answer_cfg ac; orig_cfg oc;
    int ok;
    memset(&PA, 0, sizeof PA); memset(&PO, 0, sizeof PO); PA.tx = 1; PO.tx = 77;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = MODES; ac.getbit = p_get; ac.putbit = p_put; ac.user = &PA;
    if (a_search) ac.v8_opts |= ANS_V8_OPT_V34_ECHO_SEARCH;
    if (!sr3429) ac.modes |= ANS_MODE_V34_NO_3429;
    answer_init(&A, &ac);
    answer_v90_line(&A, io_unknown ? -1 : lc->io_delay, 0, 0);
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = MODES; oc.getbit = p_get; oc.putbit = p_put; oc.user = &PO;
    if (o_search) oc.opts |= ORIG_OPT_ECHO_SEARCH;
    if (!sr3429) oc.opts |= ORIG_OPT_V34_NO_3429;
    orig_init(&O, &oc);
    line34_init(&L, lc);
    a_fill = owe = periodic = 0;
    ok = to_data(30000);
    CHECK_EQ_I(ok, 1);
    if (ok) run(8000L * 5);
    return ok;
}
/* three seconds both ways without an error */
static void data_ok(void)
{
    PA.n = PA.bad = PO.n = PO.bad = 0;
    run(8000L * 3);
    CHECK_EQ_I(moving(), 1);
    CHECK(PA.n > 2L * A.rx_bitrate); CHECK(PO.n > 2L * A.bitrate);
    CHECK_EQ_I(PA.bad, 0); CHECK_EQ_I(PO.bad, 0);
}

/* towards: 0 the path from us grows by (an ATA's buffer), 1 the path to us
 * (packets lost, by < 0, or repeated) */
typedef struct { const char *name; int n; struct { double t; int by, towards; } m[6]; } event_t;
static const event_t EV[] = {
    { "jump -160", 1, { { 0, -160, 0 } } }, { "jump +76", 1, { { 0, 76, 0 } } }, { "jump +199", 1, { { 0, 199, 0 } } },
    { "jump +44", 1, { { 0, 44, 0 } } }, { "jump -83", 1, { { 0, -83, 0 } } }, { "jump +80", 1, { { 0, 80, 0 } } },
    { "jump -160, and back 0.4 s later", 2, { { 0, -160, 0 }, { 0.4, 160, 0 } } },
    { "lost 20 ms", 1, { { 0, -160, 1 } } }, { "lost 40 ms", 1, { { 0, -320, 1 } } }, { "lost 10 ms", 1, { { 0, -80, 1 } } },
    { "repeated 20 ms", 1, { { 0, 160, 1 } } },
    { "lost 20 ms five times, 4 s apart", 5, { { 0, -160, 1 }, { 4, -160, 1 }, { 8, -160, 1 }, { 12, -160, 1 }, { 16, -160, 1 } } },
    { "lost 20 ms, 8 s later jump +80", 2, { { 0, -160, 1 }, { 8, 80, 0 } } },
};

/* one event's run: the counts after it, printed */
static void event_run(const event_t *ev, double far_a, int *stopped)
{
    int i = 0, rx0 = A.rx_bitrate, tx0 = A.bitrate;
    long t, bad = 0;
    *stopped = 0;
    for (t = 0; t < 8000L * (12 + (long)ev->m[ev->n - 1].t); t++) {
        while (i < ev->n && t >= (long)(8000 * ev->m[i].t)) {
            if (ev->m[i].towards) L.c.d_ca += ev->m[i].by;
            else { L.c.d_ac += ev->m[i].by; owe += ev->m[i].by; }
            i++;
        }
        run(1);
        if (!moving()) (*stopped)++;
        if (A.v34.dx.state == DX_DATA && A.v34.dx.up.q_bad) bad++;
    }
    printf("  %-32s far echo %.2f: %d retrains, %d renegotiations, canceller moved %d times, %d / %d bit/s (was %d / %d), stopped %.1f s, bad %.1f s\n",
           ev->name, far_a, A.retrains, A.v34.dx.n_reneg, a_search ? S->finds : 0, A.rx_bitrate, A.bitrate, rx0, tx0,
           *stopped / 8000.0, bad / 8000.0);
}

int main(void)
{
    static const double strong[2] = { 0.06, 0.2 };
    line34_cfg lc;
    v34dx_echo_t e0, e;
    unsigned k, f;
    long t;
    int rx0, tx0, stopped;

    for (f = 0; f < 2; f++) for (k = 0; k < sizeof EV / sizeof EV[0]; k++) {
        const event_t *ev = &EV[k];
        int lost = 1, i;
        for (i = 0; i < ev->n; i++) if (!ev->m[i].towards) lost = 0;
        line_cfg(&lc, strong[f]);
        if (!up(&lc)) continue;
        rx0 = A.rx_bitrate; tx0 = A.bitrate;
        event_run(ev, strong[f], &stopped);
        CHECK_EQ_I(A.retrains, 0);
        if (ev->n == 1 || ev->m[1].t > 1) CHECK(S->finds >= ev->n);      /* (gone and back: it need not) */
        CHECK_EQ_I(A.rx_bitrate, rx0); CHECK_EQ_I(A.bitrate, tx0);
        /* what was lost on its way to us is nothing to the far end */
        if (lost) { CHECK_EQ_I(A.v34.dx.n_reneg, 0); CHECK_EQ_I(stopped, 0); }
        data_ok();
    }

    /* at 3429 baud no lost packet is whole symbols (skipped(), sup34.c): the
     * receiver cannot be put back, and the search renegotiates at the same
     * rates, in under a second, where the rules alone retrain */
    sr3429 = 1;
    line_cfg(&lc, 0.2);
    if (up(&lc)) {
        rx0 = A.rx_bitrate; tx0 = A.bitrate;
        CHECK_EQ_I(A.v34.dx.cfg.sym_rate, 3429);
        printf("  (3429 baud) ");
        event_run(&EV[7], 0.2, &stopped);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.v34.dx.n_reneg, 1); CHECK(S->finds >= 1);
        CHECK_EQ_I(A.rx_bitrate, rx0); CHECK_EQ_I(A.bitrate, tx0); CHECK(stopped < 8000);
        data_ok();
    }
    sr3429 = 0;

    /* the bearer slips by a sample or two: the echo is that far off, which no
     * training takes off (up to 0.10.6 it counted as stayed: the resync's B1
     * failed, and the rate went to 7200 to 14400). Now the canceller
     * follows, and the resync brings the same rate back */
    for (sr3429 = 0; sr3429 < 2; sr3429++) for (k = 0; k < 4; k++) {
        static const int by[4] = { -2, -1, 1, 2 };
        event_t ev = { "slip of the path to us", 1, { { 0, 0, 1 } } };
        ev.m[0].by = by[k];
        line_cfg(&lc, 0.2);
        if (!up(&lc)) continue;
        rx0 = A.rx_bitrate; tx0 = A.bitrate;
        printf("  (%d baud, %+d) ", (int)A.v34.dx.cfg.sym_rate, by[k]);
        event_run(&ev, 0.2, &stopped);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(S->finds, 1); CHECK_EQ_I(S->find_by, by[k]);
        CHECK_EQ_I(A.rx_bitrate, rx0); CHECK_EQ_I(A.bitrate, tx0); CHECK(stopped < 16000);
        data_ok();
    }
    sr3429 = 0;

    /* the A/B: the same jump, and a loss, with the rules alone (no search
     * at either end). Printed, and what the rules do checked loosely: the
     * call goes on, and carries data afterwards */
    a_search = o_search = 0;
    for (k = 0; k < 2; k++) {
        const event_t *ev = &EV[k ? 7 : 0];
        line_cfg(&lc, 0.2);
        if (!up(&lc)) continue;
        printf("  (without the search) ");
        event_run(ev, 0.2, &stopped);
        run(8000L * 30);
        CHECK_EQ_I(A.phase, ANS_V34);
        data_ok();
    }
    a_search = o_search = 1;

    /* the path from us grows by whole symbols and the echo with it, as a
     * jitter buffer does: the far end's receiver stays locked, but out of
     * step with our frames, and one that does not look (no search: a
     * Sportster) decodes its data wrong for good. A renegotiation of ours
     * begins the frames again (sup34.c skipped: SUPR_ECHO_TX_SLIP) */
    for (k = 0; k < 2; k++) {
        static const int by[2] = { 80, -80 };
        line_cfg(&lc, 0.06);
        o_search = 0;
        if (!up(&lc)) { o_search = 1; continue; }
        rx0 = A.rx_bitrate; tx0 = A.bitrate;
        L.c.d_ac += by[k]; owe += by[k];
        run(8000L * 12);
        printf("  jump %+d, a far end that does not look: %d retrains, %d renegotiations, canceller moved %d times, %d / %d bit/s (was %d / %d)\n",
               by[k], A.retrains, A.v34.dx.n_reneg, S->finds, A.rx_bitrate, A.bitrate, rx0, tx0);
        CHECK_EQ_I(A.retrains, 0); CHECK(A.v34.dx.n_reneg >= 1); CHECK_EQ_I(S->finds >= 1, 1);
        CHECK_EQ_I(S->slipped, 1);
        data_ok();
        o_search = 1;
    }

    /* a far end's clock that differs by as much as V.34 allows, and the loss
     * anywhere in the 0.3 s between two snapshots of the receiver */
    for (k = 0; k < 8; k++) {
        line_cfg(&lc, 0.06);
        lc.ppm = k & 1 ? 90 : -90;
        if (!up(&lc)) continue;
        rx0 = A.rx_bitrate;
        run(900L * k);
        L.c.d_ca -= 160;
        run(8000L * 10);
        if (k < 2) printf("  lost 20 ms, far end's clock %+.0f ppm: %d retrains, %d renegotiations, moved %d times\n", lc.ppm, A.retrains, A.v34.dx.n_reneg, S->finds);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.v34.dx.n_reneg, 0); CHECK_EQ_I(S->finds, 1); CHECK_EQ_I(A.rx_bitrate, rx0);
        data_ok();
    }

    /* a snapshot of the receiver taken after the loss and before its error shows */
    for (k = 0; k < 4; k++) {
        line_cfg(&lc, 0.2);
        if (!up(&lc)) continue;
        for (t = 0; t < 8000 && S->keep_n != 1024 - 10 - 30 * (int)k; t++) run(1);
        L.c.d_ca -= 160;
        run(8000L * 8);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.v34.dx.n_reneg, 0); CHECK_EQ_I(S->finds, 1);
        data_ok();
    }
    /* what it decodes is not data, though its error is small: a symbol too
     * many (the shell mapper's check, sup34.c sane_tick), or half a data
     * frame (the frame watch: this tree's decoder has no check of the
     * trellis's inversions, which Will's used) */
    for (k = 0; k < 2; k++) {
        line_cfg(&lc, 0.06);
        if (!up(&lc)) continue;
        rx0 = A.rx_bitrate;
        L.c.d_ca -= 160;
        for (t = 0; t < 8000L * 4 && !(S->finds && !S->find.on); t++) run(1);
        CHECK_EQ_I(A.v34.dx.n_reneg, 0);
        if (k) v34_rx_skip(&A.v34.dx.up.vrx, 64);
        else { v34_pt_t z = { 0, 0 }; v34_rx_put(&A.v34.dx.up.vrx, z, NULL); }
        run(8000L * 8);
        printf("  out of step by %d symbols: %d retrains, %d renegotiations\n", k ? 64 : 1, A.retrains, A.v34.dx.n_reneg);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.v34.dx.n_reneg, 1); CHECK_EQ_I(A.rx_bitrate, rx0);
        data_ok();
    }

    /* the far end renegotiates just after the jump, before we have found it, and
     * in its course the ATA puts part of it back */
    for (f = 0; f < 2; f++) {
        line_cfg(&lc, strong[f]);
        if (!up(&lc)) continue;
        rx0 = A.rx_bitrate;
        L.c.d_ac += 160; owe = 160;
        run(2400);
        CHECK_EQ_I(orig_renegotiate(&O, 0), 0);
        run(8000L * 12);
        printf("  jump +160, the far end renegotiates 0.3 s later, far echo %.2f: %d retrains, %d renegotiations, moved %d times\n",
               strong[f], A.retrains, A.v34.dx.n_reneg, S->finds);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.rx_bitrate, rx0);
        data_ok();
    }
    /* its S is answered, and the ATA moves the echo 0.25 s later, in the training:
     * B1 fails, and the receiver is resumed from there (SUPR_ECHO_B1_RESUME). The
     * rate: what the renegotiation's own measure gives (sup34_reneg_limits,
     * line E), one step on this line with no move and no search too (26400
     * from 28800, traced): measured before the move, so no lower than that */
    line_cfg(&lc, 0.2);
    if (up(&lc)) {
        rx0 = A.rx_bitrate;
        CHECK_EQ_I(orig_renegotiate(&O, 0), 0);
        for (t = 0; t < 8000L * 2 && A.v34.dx.txsig != DXS_S; t++) run(1);
        run(2000);
        L.c.d_ac += 100;
        run(8000L * 8);
        printf("  the echo moves during a renegotiation: %d retrains, %d renegotiations, moved %d times\n", A.retrains, A.v34.dx.n_reneg, S->finds);
        CHECK_EQ_I(A.retrains, 0); CHECK(S->finds >= 1); CHECK(A.rx_bitrate >= rx0 - 2400);
        data_ok();
    }

    /* noise: the echo is where it was, and the search moves nothing. A
     * short burst costs no retrain; noise that stays, a lower rate (the
     * rules') */
    line_cfg(&lc, 0.06);
    if (up(&lc)) {
        rx0 = A.rx_bitrate;
        for (k = 0; k < 3; k++) { L.c.noise = 60; run(4000); L.c.noise = lc.noise; run(8000L * 8); }
        printf("  noise for 0.5 s, three times: %d retrains, %d renegotiations, moved %d times, %d bit/s (was %d)\n",
               A.retrains, A.v34.dx.n_reneg, S->finds, A.rx_bitrate, rx0);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(S->finds, 0);
        data_ok();
        L.c.noise = 60; run(8000L * 30);
        /* (one retrain in it is chance: 1 call in 3, 0.9.8 and 0.9.9 alike, over 93 timings and levels) */
        printf("  noise that stays: %d retrains, %d / %d bit/s (was %d)\n", A.retrains, A.rx_bitrate, A.bitrate, rx0);
        CHECK(A.retrains <= 1); CHECK_EQ_I(S->finds, 0); CHECK(A.rx_bitrate < rx0); CHECK(A.rx_bitrate >= 9600);
        data_ok();
    }
    /* the program's cleardown while the search runs */
    line_cfg(&lc, 0.06);
    if (up(&lc)) {
        L.c.d_ac += 160;
        for (t = 0; t < 8000 && !S->find.on; t++) run(1);
        CHECK_EQ_I(S->find.on, 1);
        CHECK_EQ_I(answer_cleardown(&A), 0);
        CHECK_EQ_I(S->find.on, 0);
        run(8000L * 4);
        CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_CLEARDOWN_OURS);
    }
    /* the near echo moves (the driver's buffers), under a far one that does not:
     * the second pass finds it, and the far canceller stays */
    line_cfg(&lc, 0.06);
    if (up(&lc)) {
        rx0 = A.rx_bitrate;
        CHECK_EQ_I(answer_v34_echo(&A, &e0), 0);
        L.c.io_delay += 30; L.c.d_ac -= 30;
        run(8000L * 12);
        CHECK_EQ_I(answer_v34_echo(&A, &e), 0);
        printf("  near echo +30 samples: near canceller %d -> %d, far %d -> %d; %d retrains\n",
               e0.near_delay, e.near_delay, e0.far_delay, e.far_delay, A.retrains);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(e.near_delay - e0.near_delay, 30); CHECK_EQ_I(e.far_delay, e0.far_delay);
        CHECK_EQ_I(A.rx_bitrate, rx0);
        data_ok();
    }
    /* as a soft modem behind an ATA: the near canceller finds the ATA's echo, and
     * there is no far one */
    line_cfg(&lc, 0.06);
    lc.d_ac = lc.d_ca = 560; lc.echo_a = 0; io_unknown = 1;
    if (up(&lc)) {
        int was;
        rx0 = A.rx_bitrate;
        CHECK_EQ_I(answer_v34_echo(&A, &e0), 0); CHECK_EQ_I(e0.far_delay, -1);
        L.c.d_ca -= 160;
        run(8000L * 6);
        CHECK_EQ_I(answer_v34_echo(&A, &e), 0);
        CHECK_EQ_I(e.near_delay - e0.near_delay, -160);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.v34.dx.n_reneg, 0); CHECK_EQ_I(A.rx_bitrate, rx0);
        data_ok();
        /* the caller, which has no echo to speak of: noise is no echo that moved */
        was = A.v34.dx.n_reneg;
        for (t = 0; t < 8000L * 3; t++) { L.c.noise = 60; run(1); }
        L.c.noise = lc.noise; run(8000L * 40);                 /* (and the rate back up: the rules' up-step) */
        printf("  no echo at the far end, noise: %d retrains, %d renegotiations, %d bit/s (was %d)\n", A.retrains, A.v34.dx.n_reneg - was, A.rx_bitrate, rx0);
        CHECK_EQ_I(A.retrains, 0);
        data_ok();
    }
    io_unknown = 0;
    /* the path to us one packet longer (an ATA late with one, then steady), its
     * slot filled with silence by the host, while a search begun on noise just
     * before runs: the step starts it again, and the gap says where to look
     * (a Courier behind an HT802V2, whose far echo the search alone cannot
     * find in time) */
    for (f = 0; f < 2; f++) {
        static const double weak[2] = { 0.03, 0.06 };
        line_cfg(&lc, weak[f]);
        if (!up(&lc)) continue;
        rx0 = A.rx_bitrate; tx0 = A.bitrate; stopped = 0;
        L.c.noise = 60;
        for (t = 0; t < 8000 && !S->find.on; t++) run(1);
        CHECK_EQ_I(S->find.on, 1);
        run(2000);
        L.c.noise = lc.noise;
        L.c.d_ca += 160; a_fill = 160;
        for (t = 0; t < 8000L * 12; t++) { run(1); if (!moving()) stopped++; }
        printf("  one packet later to us, filled, a search running, far echo %.2f: %d retrains, %d renegotiations, moved %d times, %d / %d bit/s (was %d / %d), stopped %.1f s\n",
               weak[f], A.retrains, A.v34.dx.n_reneg, S->finds, A.rx_bitrate, A.bitrate, rx0, tx0, stopped / 8000.0);
        CHECK_EQ_I(A.retrains, 0); CHECK(S->finds >= 1);
        CHECK_EQ_I(A.rx_bitrate, rx0); CHECK_EQ_I(A.bitrate, tx0);
        data_ok();
    }
    /* farther than it searches: the rules answer, the search moves nothing */
    line_cfg(&lc, 0.06);
    if (up(&lc)) {
        rx0 = A.rx_bitrate;
        L.c.d_ac += 800;
        run(8000L * 40);
        printf("  an echo 800 samples later: %d retrains, %d renegotiations, moved %d times, %d bit/s (was %d)\n",
               A.retrains, A.v34.dx.n_reneg, S->finds, A.rx_bitrate, rx0);
        CHECK_EQ_I(S->finds, 0);
        CHECK_EQ_I(A.phase, ANS_V34);
        /* a retrain, or lower rates until one holds: 3 s without an error within 30 s */
        for (k = 0; k < 10; k++) {
            PA.n = PA.bad = PO.n = PO.bad = 0;
            run(8000L * 3);
            if (moving() && !PA.bad && !PO.bad && PA.n > 2L * A.rx_bitrate && PO.n > 2L * A.bitrate) break;
        }
        CHECK(k < 10);
    }
    T_REPORT("echo_search");
}
