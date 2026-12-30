/* The answering modem with V.92 enabled (ANS_MODE_V92), at its G.711
 * interface, against whole simulated callers (sim/v92call: V.8, Phase 2,
 * then V.92 with PCM upstream through sim/v92a and sim/v92chan, or V.90
 * through sim/p34a):
 *   - a V.92 caller that selects PCM upstream: data both ways, mu-law and
 *     A-law, a rate renegotiation, retrains from either side, cleardown from
 *     either side, the status getters;
 *   - a V.92 start-up that fails: the retrain of V.92 9.5.1.2 with bit 70 of
 *     INFO1d cleared, and V.90 from there;
 *   - a V.92 caller with PCM upstream switched off, a V.90 caller, a V.34
 *     caller: served as before; what changes on the wire for them is
 *     measured here (INFO0d bit 27 and its CRC, nothing else for a V.90 caller);
 *   - V.92 not enabled: a V.92 caller gets V.90. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../modem/answer.h"
#include "../modem/ans_scheme.h"   /* ans_enter: a phase put in place by hand */
#include "../modem/info.h"
#include "../sim/v92call.h"
#include "../sim/v34peer.h"
#include "line34.h"

/* x^7 + x^6 + 1 sent; the receiver predicts each bit from the seven before */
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

#define V90  (ANS_MODE_V90 | V8_MOD_V22 | V8_MOD_V21)
#define V92  (V90 | ANS_MODE_V92)
#define RECN (30 * 8000)

static answer_t A; static v92call_t C; static prbs_t UA, UC;
static uint8_t atx;                 /* the octet we send */
static int deaf;                    /* the caller no longer hears us: it gets the idle code */
static long now;
static uint8_t rec[2][RECN]; static int rec_to = -1;    /* what we sent, for comparisons */

typedef struct {
    unsigned modes; int alaw, echo_delay, max_down, max_up;     /* the answerer; echo_delay as answer_v90_line */
    int c_v92, c_pcm, dil_n, mute_pcm, shape; double noise;     /* the caller */
} scen_t;

/* the caller's octets one late from when it is set (a slip of one sample) */
static int up_late; static uint8_t up_was;

static void start(const scen_t *s)
{
    answer_cfg ac; v92call_cfg cc;
    memset(&UA, 0, sizeof UA); memset(&UC, 0, sizeof UC); UA.tx = 1; UC.tx = 77; up_late = 0;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = s->modes; ac.getbit = p_get; ac.putbit = p_put; ac.user = &UA;
    answer_init(&A, &ac);
    if (s->alaw) { p2d_cfg pc = A.p2cfg; pc.alaw = 1; answer_v90_cfg(&A, &pc); }
    answer_v90_line(&A, s->echo_delay, s->max_down, s->max_up);
    memset(&cc, 0, sizeof cc);
    cc.alaw = s->alaw; cc.v92 = s->c_v92; cc.pcm_up = s->c_pcm; cc.lapm = 1;
    cc.echo_gain = 0.1; cc.echo_delay = 21;
    cc.shape = s->shape; cc.up_noise = s->noise; cc.dil_n = s->dil_n; cc.mute_pcm = s->mute_pcm;
    cc.getbit = p_get; cc.putbit = p_put; cc.user = &UC;
    v92call_init(&C, &cc);
    atx = v90_pcm_octet(s->alaw, 0, 1); now = 0;
}

/* the caller behind a packet network (an ATA's jitter buffers): far_d
 * samples each way, so the echo of its line's hybrid (v92call's, 20 dB down)
 * comes back a round trip late; 0: no such delay */
#define FARN 4096
static int far_d; static uint8_t far_dn[FARN], far_up[FARN];
/* the caller's signal replaced by the idle code from hole_at for hole_n
 * samples (packets lost on its way to us); hole_n 0: no hole */
static long hole_at, hole_n;
static void run(long samples)
{
    while (samples-- > 0) {
        uint8_t to_c = deaf ? v90_pcm_octet(A.p2cfg.alaw, 0, 1) : atx, from_c;
        if (rec_to >= 0 && now < RECN) rec[rec_to][now] = atx;
        if (far_d) { far_dn[now & (FARN - 1)] = to_c; to_c = far_dn[(now - far_d) & (FARN - 1)]; }
        from_c = v92call_tick(&C, to_c);
        if (far_d) { far_up[now & (FARN - 1)] = from_c; from_c = far_up[(now - far_d) & (FARN - 1)]; }
        { uint8_t o = from_c; if (up_late) from_c = up_was; up_was = o; }
        if (hole_n && now >= hole_at && now < hole_at + hole_n) from_c = v90_pcm_octet(A.p2cfg.alaw, 0, 1);
        atx = answer_tick_pcm(&A, from_c);
        now++;
    }
}

static int moving(void)
{
    if (!A.connected || A.retraining || !v92call_data(&C)) return 0;
    if (A.phase == ANS_V92) return A.u.v92.state == V92D_DATA;
    return A.phase == ANS_V90 && A.p34.state == P34_DATA;
}

static int to_data(int max_ms)
{
    long end = now + 8L * max_ms;
    while (now < end) {
        run(8);
        if (moving()) return 1;
        if (A.phase == ANS_FAILED || C.stage == VCL_FAILED || C.hung) return 0;
    }
    return 0;
}

/* three seconds of data, both ways, without an error */
static void data_ok(const char *what, int mod)
{
    run(400);                           /* what was in the pipes when the pumps (re)started */
    UA.n = UA.bad = UC.n = UC.bad = 0;
    run(8000L * 3);
    CHECK_EQ_I(A.connected, 1); CHECK_EQ_I(A.retraining, 0);
    CHECK_EQ_I(A.modulation, mod);
    CHECK_EQ_I(A.phase, mod == ANS_MOD_V92 ? ANS_V92 : ANS_V90);
    CHECK(UA.n > 2L * A.rx_bitrate); CHECK(UC.n > 2L * A.bitrate);
    CHECK(UA.bad <= 7); CHECK(UC.bad <= 7);     /* the predictor takes 7 bits to lock */
    printf("  %-44s %s: %d bit/s down, %d bit/s up; %ld / %ld bits, %ld / %ld bad; SNR %d.%d dB, rtd %d\n",
           what, mod == ANS_MOD_V92 ? "V.92" : "V.90", A.bitrate, A.rx_bitrate, UC.n, UA.n, UC.bad, UA.bad,
           answer_snr_db10(&A) / 10, answer_snr_db10(&A) % 10, answer_rtd(&A));
}

static void failed_why(void)
{
    if (A.phase == ANS_FAILED || !A.connected)
        printf("    not in data mode at %.2f s: phase %d, p2 state %d err %d mode %d, v92 state %d err %d, p34 state %d err %d, caller stage %d\n",
               now / 8000.0, (int)A.phase, (int)A.p2.state, A.p2.error, A.p2.mode, (int)A.u.v92.state, A.u.v92.error,
               (int)A.p34.state, A.p34.error, (int)C.stage);
}

static int16_t t8_a(void *u, int16_t rx) { return answer_tick((answer_t *)u, rx); }
static int16_t t8_c(void *u, int16_t rx) { return v34peer_tick((v34peer_t *)u, rx); }

static void scen(scen_t *s, unsigned modes, int alaw, int c_v92, int c_pcm)
{
    memset(s, 0, sizeof *s);
    s->modes = modes; s->alaw = alaw; s->c_v92 = c_v92; s->c_pcm = c_pcm; s->echo_delay = -1;
}

/* T21.10 (0.8.0 finish F5): a V.92 caller on a line with noise of RMS nz at
 * the codec, its upstream noise raised by rise_db 2 s into data mode, then
 * secs of line. What came of it: the rate before, the first drop of ours
 * (s after the rise, -1 none) and data moving again after it (-1 never),
 * our drops, the rate, and the upstream's bits checked from 2 s after data
 * moved again (or over the last 3 s when there was no drop) */
typedef struct { int up0, up1, drops, retrains, pcm_up, phase; double drop_s, back_s; long n, bad; } rise_t;
static void noise_rise(double nz, double rise_db, int secs, rise_t *o)
{
    scen_t s;
    long t, t0, back = -1, chk = -1;
    int drops0;
    memset(o, 0, sizeof *o);
    o->drop_s = o->back_s = -1;
    scen(&s, V92, 0, 1, 1);
    s.noise = nz;
    start(&s);
    if (!to_data(30000)) { failed_why(); CHECK(0); return; }
    run(8000L * 2);
    o->up0 = A.rx_bitrate; drops0 = A.u.v92.rate_drops;
    C.vch.cfg.noise = nz * pow(10.0, rise_db / 20);
    t0 = now;
    for (t = 0; t < 8000L * secs && A.phase != ANS_FAILED; t += 8) {
        run(8);
        if (o->drop_s < 0 && A.phase == ANS_V92 && A.u.v92.rate_drops > drops0) o->drop_s = (now - t0) / 8000.0;
        if (o->drop_s >= 0 && back < 0 && moving()) { back = now; o->back_s = (now - t0) / 8000.0; }
        if (chk < 0 && ((back >= 0 && now >= back + 16000) || (o->drop_s < 0 && t >= 8000L * (secs - 3)))) {
            chk = now; UA.n = UA.bad = 0;
        }
    }
    o->drops = A.phase == ANS_V92 ? A.u.v92.rate_drops - drops0 : -1;
    o->up1 = A.rx_bitrate; o->retrains = A.retrains; o->pcm_up = A.pcm_up; o->phase = (int)A.phase;
    o->n = chk < 0 ? 0 : UA.n; o->bad = chk < 0 ? 0 : UA.bad;
    printf("  noise RMS %.0f, +%.0f dB 2 s into data: %d bit/s up, then drop at %.2f s, data again at %.2f s;"
           " %d drop(s), %d retrain(s), phase %d, PCM upstream %d, %d bit/s up; %ld bits %ld bad after\n",
           nz, rise_db, o->up0, o->drop_s, o->back_s, o->drops, o->retrains, o->phase, o->pcm_up, o->up1, o->n, o->bad);
}

/* #31: a V.92 caller on a line with noise of RMS nz at the codec, its
 * upstream noise raised by rise_db for burst_ms 2 s into data mode (and
 * again every period_ms, 0: once; burst_ms 0: for good), secs of line from
 * the first. With the rate-up (rate_up: ANS_V8_OPT_V92_RATE_UP) or
 * without. What came of it: the rate before, our drops, the rate after the
 * first, the first time the rate was back where it was (s after the burst
 * began, -1 never), the rate at the end, the time spent under the rate
 * before, our renegotiations and retrains; the upstream's bits over the
 * whole run and the last 5 s, and those wrong; the engine's note at the end
 * (its count of decisions and the last's rule) */
typedef struct {
    int up0, low, up1, drops, retrains, renegs, phase, pcm_up, nseq, nrule; double back_s, under_s;
    long all, all_bad, n, bad;
} burst_t;
static void noise_burst(double nz, double rise_db, int burst_ms, int period_ms, int secs, int rate_up, burst_t *o)
{
    scen_t s;
    long t, t0, under = 0;
    int drops0, renegs0;
    memset(o, 0, sizeof *o);
    o->back_s = -1;
    scen(&s, V92, 0, 1, 1);
    s.noise = nz;
    start(&s);
    if (rate_up) A.cfg.v8_opts |= ANS_V8_OPT_V92_RATE_UP;
    if (!to_data(30000)) { failed_why(); CHECK(0); return; }
    run(8000L * 2);
    o->up0 = A.rx_bitrate; drops0 = A.u.v92.rate_drops; renegs0 = A.u.v92.renegs;
    t0 = now;
    UA.n = UA.bad = 0;
    for (t = 0; t < 8000L * secs && A.phase != ANS_FAILED; t += 8) {
        long in = period_ms ? t % (8L * period_ms) : t;
        C.vch.cfg.noise = !burst_ms || in < 8L * burst_ms ? nz * pow(10.0, rise_db / 20) : nz;
        run(8);
        if (A.rx_bitrate < o->up0) under += 8;
        if (!o->low && A.rx_bitrate < o->up0 && moving()) o->low = A.rx_bitrate;
        if (o->low && o->back_s < 0 && A.rx_bitrate >= o->up0 && moving()) o->back_s = (now - t0) / 8000.0;
        if (t == 8000L * (secs - 5)) { o->all = UA.n; o->all_bad = UA.bad; UA.n = UA.bad = 0; }
    }
    o->all += UA.n; o->all_bad += UA.bad;
    o->drops = A.phase == ANS_V92 ? A.u.v92.rate_drops - drops0 : -1;
    o->renegs = A.phase == ANS_V92 ? A.u.v92.renegs - renegs0 : -1;
    o->nseq = A.phase == ANS_V92 ? A.u.v92.note.seq : -1;
    o->nrule = A.phase == ANS_V92 ? A.u.v92.note.rule : -1;
    o->up1 = A.rx_bitrate; o->retrains = A.retrains; o->pcm_up = A.pcm_up; o->phase = (int)A.phase;
    o->under_s = under / 8000.0; o->n = UA.n; o->bad = UA.bad;
    printf("  noise RMS %.0f, +%.0f dB", nz, rise_db);
    if (burst_ms) printf(" for %d ms", burst_ms);
    if (period_ms) printf(" every %d ms", period_ms);
    printf(" from 2 s into data, %d s%s: %d bit/s up, %d drop(s), first to %d, back at %.2f s; %d reneg(s), %d retrain(s),"
           " phase %d, PCM upstream %d; %d bit/s up at the end, %.1f s under; %ld bits (%ld bad), the last 5 s %ld (%ld bad)\n",
           secs, rate_up ? ", the rate-up on" : "", o->up0, o->drops, o->low, o->back_s, o->renegs, o->retrains, o->phase,
           o->pcm_up, o->up1, o->under_s, o->all, o->all_bad, o->n, o->bad);
}

/* ms of silence on the caller's way to us, 2 s into V.92 data on a line of
 * noise nz (after it rise_db more): the rates, what we did about it, and the
 * upstream's bits from 0.1 to 0.5 s after it and over the last 4 s of secs */
typedef struct { int up0, up1, drops, retrains, phase, pcm_up, floor; long n, bad, n4, bad4; } quiet_t;
static void quiet(double nz, int alaw, int ms, double rise_db, int secs, quiet_t *o)
{
    scen_t s;
    memset(o, 0, sizeof *o);
    scen(&s, V92, alaw, 1, 1);
    s.noise = nz;
    start(&s);
    if (!to_data(30000)) { failed_why(); CHECK(0); return; }
    run(8000L * 2);
    o->up0 = A.rx_bitrate;
    hole_at = now; hole_n = 8L * ms;
    run(8L * ms);
    hole_n = 0;
    C.vch.cfg.noise = nz * pow(10.0, rise_db / 20);
    run(800);
    UA.n = UA.bad = 0;
    run(3200);
    o->n = UA.n; o->bad = UA.bad;
    run(8000L * (secs - 4) - 4000);
    UA.n = UA.bad = 0;
    run(8000L * 4);
    o->n4 = UA.n; o->bad4 = UA.bad;
    o->up1 = A.rx_bitrate; o->retrains = A.retrains; o->phase = (int)A.phase; o->pcm_up = A.pcm_up;
    o->drops = A.phase == ANS_V92 ? A.u.v92.rate_drops : -1;
    o->floor = A.phase == ANS_V92 ? A.u.v92.up_floor : -1;
    printf("  %s, noise RMS %.0f, %d ms of silence, then +%.0f dB: %d bit/s up, then %d; %d drop(s), %d retrain(s), PCM upstream %d;"
           " %ld bits (%ld bad) soon after, %ld (%ld bad) in the last 4 s of %d\n",
           alaw ? "A-law" : "mu-law", nz, ms, rise_db, o->up0, o->up1, o->drops, o->retrains, o->pcm_up, o->n, o->bad, o->n4, o->bad4, secs);
}

/* ms of silence at 8 places over the supervisor's 1.024 s (p->t mod 8192),
 * each from the same call, 2 s into its data: how many of them cost the rate
 * (*drops), and how many V.92 (*lost) */
static void quiet_grid(double nz, int alaw, int max_up, int ms, int up, int *drops, int *lost)
{
    static answer_t a0; static v92call_t c0;
    prbs_t ua0, uc0; uint8_t atx0; long now0;
    scen_t s;
    int i, up0;
    *drops = *lost = 0;
    scen(&s, V92, alaw, 1, 1);
    s.noise = nz; s.max_up = max_up;
    start(&s);
    if (!to_data(30000)) { failed_why(); CHECK(0); return; }
    run(8000L * 2);
    while (A.phase == ANS_V92 && (A.u.v92.t & 8191) != 1) run(1);
    up0 = A.rx_bitrate;
    CHECK_EQ_I(up0, up);
    for (i = 0; i < 8; i++) {
        a0 = A; c0 = C; ua0 = UA; uc0 = UC; atx0 = atx; now0 = now;
        hole_at = now; hole_n = 8L * ms;
        run(8L * ms);
        hole_n = 0;
        run(8192 + 2400);
        if (A.phase != ANS_V92 || !A.pcm_up) ++*lost;
        else if (A.u.v92.rate_drops || A.u.v92.state != V92D_DATA || A.rx_bitrate != up0) ++*drops;
        A = a0; C = c0; UA = ua0; UC = uc0; atx = atx0; now = now0;
        run(1024);
    }
    printf("  %s, noise RMS %.0f, %d bit/s up, %d ms of silence at 8 places over the supervisor's second: %d cost the rate, %d V.92\n",
           alaw ? "A-law" : "mu-law", nz, up0, ms, *drops, *lost);
}

/* ms of silence every `every` ms for 10 s of V.92 data, the line otherwise as
 * it was: 1 = still V.92 at its rate, with no move of ours */
static int quiet_holes(double nz, int alaw, int max_up, int ms, int every)
{
    scen_t s;
    int k, up0, kept;
    scen(&s, V92, alaw, 1, 1);
    s.noise = nz; s.max_up = max_up;
    start(&s);
    if (!to_data(30000)) { failed_why(); CHECK(0); return 0; }
    run(8000L * 2);
    up0 = A.rx_bitrate;
    for (k = 0; k < 10000; k += every) {
        hole_at = now; hole_n = 8L * ms;
        run(8L * every);
    }
    hole_n = 0;
    run(8000);
    kept = A.phase == ANS_V92 && A.pcm_up && !A.retrains && A.u.v92.state == V92D_DATA && !A.u.v92.rate_drops
           && !A.u.v92.renegs && A.rx_bitrate == up0;
    printf("  %s, noise RMS %.0f, %d ms of silence every %d ms for 10 s: %d bit/s up, then %d; %d retrain(s), PCM upstream %d\n",
           alaw ? "A-law" : "mu-law", nz, ms, every, up0, A.rx_bitrate, A.retrains, A.pcm_up);
    return kept;
}

/* a line at its lowest rate that gets 8 dB worse and also loses 20 ms every
 * `every` ms: the longest, from n starts over the supervisor's second, until
 * we do something about it, ms (20 s: nothing) */
static int bad_and_holes(int alaw, int every, int n)
{
    static answer_t a0; static v92call_t c0;
    prbs_t ua0, uc0; uint8_t atx0; long now0;
    scen_t s;
    int i, k, worst = 0;
    scen(&s, V92, alaw, 1, 1);
    s.noise = 120; s.max_up = 24000;
    start(&s);
    if (!to_data(30000)) { failed_why(); CHECK(0); return 20000; }
    run(8000L * 2);
    while (A.phase == ANS_V92 && (A.u.v92.t & 8191) != 1) run(1);
    CHECK_EQ_I(A.rx_bitrate, 24000);
    a0 = A; c0 = C; ua0 = UA; uc0 = UC; atx0 = atx; now0 = now;
    for (i = 0; i < n; i++) {
        A = a0; C = c0; UA = ua0; UC = uc0; atx = atx0; now = now0;
        run(8192L / n * i);
        C.vch.cfg.noise = 120 * pow(10.0, 8 / 20.0);
        for (k = 0; k < 20000; k++) {
            if (k % every == every / 2) { hole_at = now; hole_n = 160; }
            run(8);
            if (A.phase != ANS_V92 || A.u.v92.state != V92D_DATA) break;
        }
        hole_n = 0;
        if (k > worst) worst = k;
    }
    printf("  %s, 24000 bit/s up, then +8 dB and 20 ms of silence every %d ms: our move within %.1f s from %d starts\n",
           alaw ? "A-law" : "mu-law", every, worst / 1000.0, n);
    return worst;
}

/* a V.92 call on a line of noise 40, 1 s into its data */
static void v92_call(void)
{
    scen_t s;
    scen(&s, V92, 0, 1, 1);
    s.noise = 40;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    CHECK_EQ_I(A.modulation, ANS_MOD_V92);
    run(8000);
}

/* the caller's rate renegotiation with ms of silence from at ms into it
 * (n > 0), then data again, or the call's end. Returns to_data's */
static int reneg_hole(int at, int ms)
{
    CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
    hole_at = now + 8L * at; hole_n = 8L * ms;
    run(8L * (at + ms) + 800);
    hole_n = 0;
    return to_data(40000);
}

/* a retrain is under way: until its start-up with PCM upstream has begun,
 * then ms of silence from at ms into it (ms 0: the caller's own Tone A
 * there), and on to data mode or the call's end. Returns to_data's */
static int startup_fault(int at, int ms)
{
    long end = now + 8000L * 10;
    while (A.phase != ANS_P3X && A.phase != ANS_FAILED && now < end) run(1);
    CHECK_EQ_I(A.phase, ANS_P3X);
    run(8L * at);
    if (ms) { hole_at = now; hole_n = 8L * ms; run(hole_n); hole_n = 0; }
    else v92call_retrain(&C);
    return to_data(60000);
}

/* to the next start-up's B1u with fewer than `left` of its data frames to be
 * decoded (the decoder is 104 symbols behind the line) and n samples of
 * silence there, until that start-up has ended. The rate of that B1u in *up */
static void b1u_hole(int n, int left, int *up)
{
    const v92d_t *m = &A.u.v92;
    long end = now + 8000L * 30;
    while ((A.phase != ANS_P3X || m->state != V92D_ED) && A.phase != ANS_FAILED && now < end) run(1);
    CHECK_EQ_I(A.phase, ANS_P3X);
    while (A.phase == ANS_P3X && now < end
           && !(m->b1_left > 0 && m->b1_left < left * (int32_t)m->cpd.map.K)) run(1);
    *up = m->up_rate;
    hole_at = now; hole_n = n; run(n); hole_n = 0;
    while (A.phase == ANS_P3X && now < end) run(1);
}

/* ... and on to data mode or the call's end. Returns to_data's */
static int b1u_fault(int n, int left, int *up)
{
    b1u_hole(n, left, up);
    return to_data(60000);
}

int main(void)
{
    scen_t s;
    long t;
    /* ---- 1. a V.92 caller, mu-law, echo delay not known (as on the box) ---- */
    scen(&s, V92, 0, 1, 1);
    start(&s);
    CHECK_EQ_I(answer_snr_db10(&A), -1); CHECK_EQ_I(answer_rtd(&A), -1);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    printf("  V.92 caller, mu-law: data mode at %.2f s\n", now / 8000.0);
    /* Phase 1 is V.90's (V.92 9.1): the same JM */
    CHECK_EQ_I(A.v8.selected, V8_SEL_V90);
    CHECK(A.v8.jm.has_pcm && (A.v8.jm.pcm & V8_PCM_DIGITAL));
    CHECK(A.v8.jm.has_access && (A.v8.jm.access & V8_ACC_DIGITAL));
    /* Phase 2 (9.3): both sides V.92, INFO1d of Table 17 with bit 70, INFO1a of Table 18 */
    CHECK_EQ_I(C.p2.info0d.v92, 1); CHECK_EQ_I(A.p2.info0a.v92, 1);
    CHECK_EQ_I(C.p2.info1d.sr[5].hi_carrier, 1);
    CHECK_EQ_I(A.p2.mode, P2D_MODE_V92); CHECK_EQ_I(A.v92_both, 1); CHECK_EQ_I(A.pcm_up, 1);
    CHECK_EQ_I(C.pcm_starts, 1); CHECK_EQ_I(C.v90_starts, 0);
    CHECK_EQ_I(A.phase, ANS_V92); CHECK_EQ_I(A.modulation, ANS_MOD_V92);
    CHECK_EQ_I(A.bitrate, 50666);
    CHECK(A.rx_bitrate > 33600 && A.rx_bitrate <= 48000);
    CHECK_EQ_I(A.rx_bitrate, C.va.up_rate);
    CHECK_EQ_I(A.retrains, 0);
    /* the echo delay was measured (the line has 21 samples) */
    CHECK(A.u.v92.ecd.delay >= 21 - 12 && A.u.v92.ecd.delay <= 21 + 2);
    data_ok("V.92 caller", ANS_MOD_V92);
    CHECK(answer_snr_db10(&A) >= 250 && answer_snr_db10(&A) <= 600);
    CHECK(answer_rtd(&A) >= 0 && answer_rtd(&A) < 80);
    CHECK_EQ_I(A.u.v92.dec.bad_frames, 0);
    /* the echo delay the stats give: the engine of the phase, not of the
     * modulation (after a retrain that withdrew PCM upstream, V.90's Phase 3
     * runs with the modulation still V.92) */
    CHECK_EQ_I(answer_echo_delay(&A), A.u.v92.ecd.delay);
    {
        static answer_t E;
        E = A;
        ans_enter(&E, ANS_P3); E.p34.ecd.delay = 123; E.u.v92.ecd.delay = 77;
        CHECK_EQ_I(answer_echo_delay(&E), 123);
        ans_enter(&E, ANS_RETRAIN);
        CHECK_EQ_I(answer_echo_delay(&E), 77);      /* between engines: the modulation's */
        ans_enter(&E, ANS_FAILED);
        CHECK_EQ_I(answer_echo_delay(&E), 77);
    }

    /* the caller renegotiates the rate (9.8): connected throughout, data again */
    CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
    run(800);
    CHECK_EQ_I(A.connected, 1); CHECK_EQ_I(A.retraining, 0); CHECK_EQ_I(A.phase, ANS_V92);
    CHECK(!(A.u.v92.tx_ready && A.u.v92.rx_ready));
    CHECK_EQ_I(to_data(8000), 1);
    CHECK_EQ_I(A.u.v92.renegs, 1); CHECK_EQ_I(C.va.renegs, 1); CHECK_EQ_I(A.retrains, 0);
    CHECK_EQ_I(A.rx_bitrate, C.va.up_rate);
    data_ok("after the caller's rate renegotiation", ANS_MOD_V92);

    /* our retrain (9.7.1.1): silence, Tone B, Phase 2 of V.92 without INFO0, PCM upstream again */
    CHECK_EQ_I(answer_retrain(&A), 0);
    run(2000);
    CHECK_EQ_I(A.connected, 1); CHECK_EQ_I(A.retraining, 1); CHECK_EQ_I(A.retrains, 1);
    CHECK_EQ_I(answer_retrain(&A), -1);                 /* not from here */
    CHECK_EQ_I(answer_cleardown(&A), -1);
    CHECK_EQ_I(to_data(20000), 1); failed_why();
    CHECK_EQ_I(C.retrains, 1); CHECK_EQ_I(C.pcm_starts, 2);
    CHECK_EQ_I(A.p2.n_info0d, 0);
    CHECK_EQ_I(C.p2.info1d.sr[5].hi_carrier, 1);        /* Table 17 again, bit 70 still set */
    data_ok("after our retrain", ANS_MOD_V92);

    /* the caller's retrain: its Tone A in data mode (9.7.1.2) */
    v92call_retrain(&C);
    run(2000);
    CHECK_EQ_I(A.connected, 1); CHECK_EQ_I(A.retraining, 1); CHECK_EQ_I(A.retrains, 2);
    CHECK_EQ_I(to_data(20000), 1); failed_why();
    CHECK_EQ_I(C.pcm_starts, 3); CHECK_EQ_I(A.pcm_up, 1);
    data_ok("after the caller's retrain", ANS_MOD_V92);

    /* our cleardown (9.11) */
    CHECK_EQ_I(answer_cleardown(&A), 0);
    for (t = 0; t < 9000 && A.phase != ANS_FAILED; t += 10) run(80);     /* (the CPd design is paced) */
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_CLEARDOWN_OURS); CHECK_EQ_I(A.connected, 0);
    CHECK(C.va.clear_seen);
    CHECK_EQ_I(answer_snr_db10(&A), -1); CHECK_EQ_I(answer_rtd(&A), -1);

    /* ---- 2. A-law, a DIL, a long line, the echo delay given; the caller clears down ---- */
    scen(&s, V92, 1, 1, 1);
    s.dil_n = 40; s.shape = 1; s.echo_delay = 21;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    CHECK_EQ_I(A.modulation, ANS_MOD_V92);
    CHECK_EQ_I(A.u.v92.ecd.delay, 21);
    CHECK_EQ_I(A.bitrate, 50666); CHECK(A.rx_bitrate >= 24000 && A.rx_bitrate <= 48000);
    data_ok("V.92 caller, A-law, DIL, long line", ANS_MOD_V92);
    CHECK_EQ_I(A.u.v92.dec.bad_frames, 0);
    CHECK_EQ_I(v92call_renegotiate(&C, 1), 0);
    for (t = 0; t < 9000 && A.phase != ANS_FAILED; t += 10) run(80);     /* (the CPd design is paced) */
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_CLEARDOWN_FAR); CHECK_EQ_I(A.connected, 0);

    /* ---- 3. rate ceilings hold: max_up applies to the PCM upstream ---- */
    scen(&s, V92, 0, 1, 1);
    s.max_down = 44000; s.max_up = 33600;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    CHECK_EQ_I(A.modulation, ANS_MOD_V92);
    /* Jd (Table 21/V.92) names the downstream rates up to the ceiling: bits 0..12,
     * (21 + 12) * 8000 / 6 = 44000 (the simulated caller does not read them) */
    CHECK_EQ_I(A.u.v92.jd.rates, 0x1FFF);
    CHECK_EQ_I(A.rx_bitrate, 33333);
    data_ok("V.92 caller, ceilings 44000 / 33600", ANS_MOD_V92);
    /* ---- 3b. our cleardown when the caller no longer hears us (it goes on
     * sending data, but our Rd never reaches it, nor its Ru us): Rd,
     * TRN2d and SUVd go out all the same, no SUVu comes, and the call ends
     * as our cleardown at the cleardown's limit; no retrain ---- */
    deaf = 1;
    run(800);
    CHECK_EQ_I(answer_cleardown(&A), 0);
    {
        int retrain_seen = 0, retrains = A.retrains;
        for (t = 0; t < 8L * 20000 && A.phase != ANS_FAILED; t++) {
            run(1);
            if (A.phase == ANS_RETRAIN || A.phase == ANS_P2) retrain_seen = 1;
        }
        printf("  our cleardown, the caller deaf to us: over after %ld ms, end %d, retrain %d\n", t / 8, answer_end(&A), retrain_seen);
        CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_CLEARDOWN_OURS);
        CHECK_EQ_I(retrain_seen, 0); CHECK_EQ_I(A.retrains, retrains);
        CHECK(t < 8L * 4000);
    }
    deaf = 0;

    /* ---- 4. the V.92 start-up fails (the caller's Ru never arrives): the
     * recovery of 9.5.1.2 is a retrain; its INFO1d says "no PCM upstream"
     * (bit 70 = 0) and the call goes on as V.90 ---- */
    scen(&s, V92, 0, 1, 1);
    s.mute_pcm = 1;
    start(&s);
    for (t = 0; t < 30000 && A.phase != ANS_P3X && A.phase != ANS_FAILED; t += 10) run(80);
    CHECK_EQ_I(A.phase, ANS_P3X); CHECK_EQ_I(A.connected, 0);
    CHECK_EQ_I(to_data(40000), 1); failed_why();
    printf("  V.92 start-up without the caller's Ru: V.90 data mode at %.2f s, %d retrain(s)\n", now / 8000.0, A.retrains);
    CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 0); CHECK_EQ_I(A.v92_both, 1);
    CHECK_EQ_I(C.pcm_starts, 1); CHECK_EQ_I(C.v90_starts, 1);
    CHECK_EQ_I(C.p2.info1d.sr[5].hi_carrier, 0);        /* bit 70 of Table 17 */
    CHECK_EQ_I(A.p2.mode, P2D_MODE_V90);
    CHECK_EQ_I(A.bitrate, 50666); CHECK(A.rx_bitrate >= 19200 && A.rx_bitrate <= 33600);
    data_ok("V.90 after the failed V.92 start-up", ANS_MOD_V90);
    /* and it stays that way through a later retrain */
    CHECK_EQ_I(answer_retrain(&A), 0);
    CHECK_EQ_I(to_data(20000), 1); failed_why();
    CHECK_EQ_I(C.pcm_starts, 1); CHECK_EQ_I(C.v90_starts, 2);
    data_ok("and after a retrain of that call", ANS_MOD_V90);

    /* ---- 5. a V.92 modem with PCM upstream switched off: V.90, with the
     * V.92 form of INFO1d (9.3) ---- */
    scen(&s, V92, 0, 1, 0);
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    CHECK_EQ_I(A.v92_both, 1); CHECK_EQ_I(A.p2.mode, P2D_MODE_V90);
    CHECK_EQ_I(C.p2.info1d.sr[5].hi_carrier, 1); CHECK_EQ_I(C.pcm_starts, 0);
    data_ok("V.92 caller, PCM upstream off", ANS_MOD_V90);
    CHECK(answer_snr_db10(&A) >= 200);

    /* ---- 6. a V.90 caller: with V.92 enabled here and without. The two
     * calls are the same simulation, so what we send can be compared octet
     * by octet: it differs while INFO0d is on the line and nowhere else ---- */
    {
        long k, ndiff = 0, first = -1, last = -1, p2_at[2], data_at[2];
        int up[2];
        for (rec_to = 0; rec_to < 2; rec_to++) {
            scen(&s, rec_to ? V92 : V90, 0, 0, 0);
            start(&s);
            for (t = 0; t < 30000 && A.phase != ANS_P2 && A.phase != ANS_FAILED; t += 1) run(8);
            p2_at[rec_to] = now;
            CHECK_EQ_I(to_data(30000), 1); failed_why();
            data_at[rec_to] = now; up[rec_to] = A.rx_bitrate;
            CHECK_EQ_I(C.p2.info0d.v92, rec_to);            /* INFO0d bit 27 as the caller received it */
            CHECK_EQ_I(A.v92_both, 0); CHECK_EQ_I(A.p2.mode, P2D_MODE_V90);
            CHECK_EQ_I(C.p2.info1d.sr[5].hi_carrier, 0);    /* INFO1d of V.90: our 3429 carrier bit */
            data_ok(rec_to ? "V.90 caller, V.92 enabled here" : "V.90 caller, V.92 not enabled", ANS_MOD_V90);
            run(RECN - now > 0 ? RECN - now : 0);
        }
        rec_to = -1;
        for (k = 0; k < RECN; k++)
            if (rec[0][k] != rec[1][k]) { ndiff++; if (first < 0) first = k; last = k; }
        printf("  V.90 caller, V.92 enabled against not enabled: %ld of %d octets sent differ, all between %.3f s and %.3f s "
               "(Phase 2 began at %.3f s; INFO0d is its first %d ms)\n",
               ndiff, RECN, first / 8000.0, last / 8000.0, p2_at[0] / 8000.0, INFO0D_BITS * 1000 / 600 + 1);
        CHECK_EQ_I(p2_at[0], p2_at[1]); CHECK_EQ_I(data_at[0], data_at[1]); CHECK_EQ_I(up[0], up[1]);
        CHECK(ndiff > 0);
        CHECK(first >= p2_at[0]);
        /* INFO0d: 62 bits at 600 bit/s, plus the tails of the transmit filter */
        CHECK(last < p2_at[0] + (INFO0D_BITS + 8) * 8000 / 600);
    }
    /* the bits: INFO0d with and without the V.92 bit differ in bit 27 and in the CRC (42:57) */
    {
        info0_t i; uint8_t b0[INFO_MAX_BITS], b1[INFO_MAX_BITS]; int k, n, other = 0, crc = 0;
        memset(&i, 0, sizeof i);
        i.lo3000 = i.hi3000 = i.lo3200 = i.hi3200 = 1; i.max_sr_diff = 5; i.tx_power = 6; i.max_tx_power = 23;
        n = info0d_build(&i, b0);
        i.v92 = 1;
        CHECK_EQ_I(info0d_build(&i, b1), n);
        for (k = 0; k < n; k++)
            if (b0[k] != b1[k]) { if (k >= 42 && k < 58) crc++; else if (k != 27) other++; }
        CHECK_EQ_I(b0[27], 0); CHECK_EQ_I(b1[27], 1); CHECK_EQ_I(other, 0); CHECK(crc > 0);
    }

    /* ---- 7. V.92 not enabled here: a V.92 caller that would like PCM
     * upstream gets V.90, and INFO0d does not carry the bit ---- */
    scen(&s, V90, 0, 1, 1);
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    CHECK_EQ_I(C.p2.info0d.v92, 0); CHECK_EQ_I(A.v92_both, 0);
    CHECK_EQ_I(C.p2.info1d.sr[5].hi_carrier, 0);
    CHECK_EQ_I(C.pcm_starts, 0); CHECK_EQ_I(C.v90_starts, 1);
    data_ok("V.92 caller, V.92 not enabled here", ANS_MOD_V90);

    /* ---- 8. a V.34 caller (no PCM in its CM): the JM and the call are what
     * they are without V.92 ---- */
    {
        static v34peer_t P; static line34_t L; static answer_t B;
        v8_menu_t jm[2]; int rate[2][2], k;
        for (k = 0; k < 2; k++) {
            answer_cfg ac; v34peer_cfg pc; line34_cfg lc;
            long end;
            memset(&lc, 0, sizeof lc);
            lc.law = 1; lc.d_ca = 24; lc.d_ac = 20; lc.gain = 0.5; lc.echo_a = 0.3; lc.echo_c = 0.3;
            memset(&UA, 0, sizeof UA); memset(&UC, 0, sizeof UC); UA.tx = 1; UC.tx = 77;
            memset(&ac, 0, sizeof ac);
            ac.level = 3000; ac.modes = (k ? V92 : V90) | V8_MOD_V34; ac.getbit = p_get; ac.putbit = p_put; ac.user = &UA;
            v34peer_default(&pc, 3000);
            pc.dx.getbit = p_get; pc.dx.putbit = p_put; pc.dx.user = &UC;
            answer_init(&B, &ac);
            answer_v90_line(&B, 0, 0, 0);
            v34peer_init(&P, &pc); line34_init(&L, &lc);
            end = 8000L * 30;
            while (L.n < end && !(B.connected && P.state == VP_DATA) && B.phase != ANS_FAILED && P.state != VP_ENDED) {
                (void)line34_step(&L, t8_a, &B, t8_c, &P);
            }
            CHECK_EQ_I(B.connected, 1); CHECK_EQ_I(B.phase, ANS_V34); CHECK_EQ_I(B.modulation, ANS_MOD_V34);
            jm[k] = B.v8.jm; rate[k][0] = B.bitrate; rate[k][1] = B.rx_bitrate;
            if (k) printf("  V.34 caller, V.92 enabled here: data mode at %.2f s, %d / %d bit/s\n", L.n / 8000.0, B.bitrate, B.rx_bitrate);
        }
        CHECK(memcmp(&jm[0], &jm[1], sizeof jm[0]) == 0);
        CHECK_EQ_I(rate[0][0], rate[1][0]); CHECK_EQ_I(rate[0][1], rate[1][1]);
    }

    /* ---- 9. the caller is gone in the middle of V.92 data (no cleardown):
     * the call must not stay "connected" on a dead line ---- */
    scen(&s, V92, 0, 1, 1);
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    run(8000);
    v92call_hangup(&C);
    for (t = 0; t < 60000 && A.phase != ANS_FAILED; t += 10) run(80);
    printf("  V.92 caller gone in data mode: over after %ld ms, %d retrain(s)\n", t, A.retrains);
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(A.connected, 0); CHECK(answer_end(&A) != ANS_END_CLEARDOWN_FAR && answer_end(&A) != ANS_END_CLEARDOWN_OURS);
    CHECK(t < 4000);

    /* ---- 10. the line goes dead in V.92 data (the caller hung up, the
     * network sends the idle code): what the canceller gives out is its own
     * estimate of our echo; the call ends as a carrier loss, in the 2.5
     * seconds the carrier watch allows, with no rate renegotiation ---- */
    scen(&s, V92, 0, 1, 1);
    start(&s);
    CHECK_EQ_I(to_data(30000), 1); failed_why();
    run(8000);
    {
        int reneg = 0;
        for (t = 0; t < 8L * 60000 && A.phase != ANS_FAILED; t++) {
            atx = answer_tick_pcm(&A, 0xFF);
            if (A.phase == ANS_V92 && A.u.v92.state == V92D_RENEG) reneg = 1;
        }
        printf("  V.92 line dead in data mode: over after %ld ms, end %d, %d retrain(s), renegotiation %d\n",
               t / 8, answer_end(&A), A.retrains, reneg);
        CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_LOST);
        CHECK_EQ_I(reneg, 0); CHECK_EQ_I(A.retrains, 0);
        CHECK(t > 8L * 2400 && t < 8L * 2750);
    }

    /* ---- 11. the caller behind an ATA or a VoIP gateway (ISP calls of
     * 2026-11-23: a Cisco IOS FXS port's hybrid at 302 ms, 19.5 dB down):
     * the echo a round trip late, measured (as on the box). V.92 and V.90
     * find it near the round trip of Phase 2 and cancel it: the upstream as
     * clean as on a short path. And a round trip of 100 ms, inside the
     * search as it always was ---- */
    {
        static const int ms[3] = { 300, 400, 100 };
        int k, v;
        for (v = 0; v < 2; v++)
            for (k = 0; k < 3; k++) {
                char what[64];
                int e, d;
#ifdef TEST_SHORT
                if (k > 0) break;
#endif
                scen(&s, V92, 0, !v, !v);
                far_d = ms[k] * 4; e = 2 * far_d + 21;  /* (v92call's echo path: 21 samples) */
                memset(far_dn, v90_pcm_octet(0, 0, 1), sizeof far_dn); memset(far_up, v90_pcm_octet(0, 0, 1), sizeof far_up);
                start(&s);
                CHECK_EQ_I(to_data(40000), 1); failed_why();
                d = v ? A.p34.ecd.delay : A.u.v92.ecd.delay;
                snprintf(what, sizeof what, "far echo %d ms, 20 dB down (echo delay %d)", ms[k], d);
                data_ok(what, v ? ANS_MOD_V90 : ANS_MOD_V92);
                CHECK_EQ_I(A.retrains, 0);
                CHECK(d >= e - 12 && d <= e + 2);
                CHECK(answer_snr_db10(&A) > 300);      /* V.90: the upstream error below -30 dB */
                if (!v) CHECK_EQ_I(A.u.v92.dec.bad_frames, 0);
            }
        far_d = 0;
    }

    /* ---- 12. T21.10 (0.8.0 finish F5): our rate drop in data mode. Before,
     * the decisions' watch asked for it only below 9/16 of the decisions
     * near their points (in 5 of 16 windows), and its design took the noise
     * measured at the start-up: a drop came late or not at all, and the
     * lower rate could fail B1u, a retrain to V.90 then. Now the design
     * takes the noise of the last half second of data mode, and fewer than 13/16 in
     * 8 of 16 windows asks for a drop of one step (4000 bit/s) first.
     *   - drop_noise_rise: +10 dB (RMS 50 to 158; before: the drop 6.2 s
     *     after the rise, then B1u failed, V.90 at 28800): a drop within
     *     3 s, data again with PCM upstream, no retrain, the upstream clean;
     *     and +10 dB from RMS 40 (before: 29 % of the bits wrong until a
     *     drop 19.5 s later);
     *   - drop_mild: +5 dB from RMS 60 (before: no drop, a bit in 3000
     *     wrong): one drop of one step, then no other;
     *   - no drop on steady lines of RMS 20, 60 and 100 (at the rates they
     *     train to) ---- */
    {
        rise_t o;
#ifndef TEST_SHORT
        noise_rise(50, 10, 20, &o);
        CHECK(o.drop_s >= 0 && o.drop_s <= 3.0);
        CHECK(o.back_s > o.drop_s); CHECK_EQ_I(o.retrains, 0);
        CHECK_EQ_I(o.phase, ANS_V92); CHECK_EQ_I(o.pcm_up, 1); CHECK(o.up1 < o.up0);
        CHECK(o.n > 8000L * 3 * o.up1 / 8000 / 2); CHECK(o.bad <= 7);
#endif
        noise_rise(40, 10, 20, &o);
        CHECK(o.drop_s >= 0 && o.drop_s <= 3.0);
        CHECK(o.back_s > o.drop_s); CHECK_EQ_I(o.retrains, 0);
        CHECK_EQ_I(o.phase, ANS_V92); CHECK_EQ_I(o.pcm_up, 1); CHECK(o.up1 < o.up0);
        CHECK(o.bad <= 7);
        noise_rise(60, 5, 20, &o);
        CHECK_EQ_I(o.drops, 1); CHECK(o.back_s > o.drop_s); CHECK_EQ_I(o.retrains, 0);
        CHECK_EQ_I(o.phase, ANS_V92); CHECK_EQ_I(o.pcm_up, 1);
        CHECK(o.up1 < o.up0 && o.up1 >= o.up0 - 4000);
        CHECK(o.bad <= 7);
#ifndef TEST_SHORT
        {
            static const double nz[3] = { 20, 60, 100 };
            int k;
            for (k = 0; k < 3; k++) {
                noise_rise(nz[k], 0, 20, &o);
                CHECK_EQ_I(o.drops, 0); CHECK_EQ_I(o.retrains, 0); CHECK_EQ_I(o.bad, 0);
            }
        }
#endif
    }

    /* ---- (0.9.0, #31) the rate-up: a burst of noise, then the line as before ---- */
    printf("the rate-up after a burst (#31)\n");
    {
        burst_t o;
        /* without it, as in 0.8.0: a burst of 0.8 s, 5 dB, and the step
         * dropped is lost for the rest of the call; the drop noted (#71: the
         * supervisor's rule, with or without the rate-up) */
        noise_burst(60, 5, 800, 0, 30, 0, &o);
        CHECK_EQ_I(o.drops, 1); CHECK_EQ_I(o.renegs, 1); CHECK(o.up1 < o.up0); CHECK(o.back_s < 0);
        CHECK_EQ_I(o.nseq, 1); CHECK_EQ_I(o.nrule, SUPR_V92_MILD);
        /* with it: back to the rate before within 20 s, with one
         * renegotiation of ours more; the drop and the raise noted; the data
         * since right */
        noise_burst(60, 5, 800, 0, 30, 1, &o);
        CHECK_EQ_I(o.drops, 1); CHECK_EQ_I(o.renegs, 2); CHECK_EQ_I(o.retrains, 0);
        CHECK(o.back_s > 10 && o.back_s < 20); CHECK_EQ_I(o.up1, o.up0);
        CHECK_EQ_I(o.phase, ANS_V92); CHECK_EQ_I(o.pcm_up, 1);
        CHECK_EQ_I(o.nseq, 2); CHECK_EQ_I(o.nrule, SUPR_UP_STEP);
        CHECK(o.n > 5L * o.up0 * 9 / 10); CHECK_EQ_I(o.bad, 0);
        /* a line that has really got worse (5 dB for good) is not raised */
        noise_burst(60, 5, 0, 0, 30, 1, &o);
        CHECK_EQ_I(o.drops, 1); CHECK_EQ_I(o.renegs, 1); CHECK(o.up1 < o.up0);
        CHECK_EQ_I(o.nseq, 1); CHECK_EQ_I(o.nrule, SUPR_V92_MILD);
#ifndef TEST_SHORT
        /* bursts every 7 s: the room never holds for the grace, and the call
         * rides them out at the rate the drop chose, as without it */
        noise_burst(60, 5, 800, 7000, 60, 1, &o);
        CHECK_EQ_I(o.drops, 1); CHECK_EQ_I(o.renegs, 1); CHECK(o.up1 < o.up0);
        /* RMS 80: one raise, back to the rate before the burst, and more
         * bits than without the rate-up */
        {
            burst_t off;
            noise_burst(80, 5, 800, 0, 50, 0, &off);
            noise_burst(80, 5, 800, 0, 50, 1, &o);
            CHECK_EQ_I(o.drops, 1); CHECK_EQ_I(o.renegs, 2); CHECK_EQ_I(o.retrains, 0);
            CHECK(o.up1 > o.low); CHECK_EQ_I(o.up1, o.up0); CHECK_EQ_I(o.bad, 0);
            CHECK(o.all > off.all + off.all / 20);
        }
        /* bursts every 20 s: one raise the next burst takes down again,
         * then the doubled wait outlasts the bursts */
        noise_burst(60, 5, 800, 20000, 90, 1, &o);
        CHECK_EQ_I(o.drops, 2); CHECK_EQ_I(o.renegs, 3); CHECK_EQ_I(o.retrains, 0);
#endif
    }

    /* ---- the caller's signal silent for a moment in data mode, shorter than
     * the carrier watch's half second (packets lost with no fill): the line
     * is as it was, and so are the call and its rate. The baseline used to
     * follow the silence off the points, the symbols after it were decided
     * against that, and the decisions' watch took them for a worse line: 380
     * ms cost PCM upstream for the rest of the call (a drop, its B1u failed,
     * a retrain to V.90), 100 ms a rate step ---- */
    printf("silence in data mode\n");
    {
        static const struct { double nz; int alaw, ms; } c[] = {
            { 120, 0, 380 }, { 3, 0, 100 },
#ifndef TEST_SHORT
            { 120, 1, 380 }, { 40, 0, 300 }, { 80, 1, 460 },
#endif
        };
        quiet_t o;
        unsigned k;
        for (k = 0; k < sizeof c / sizeof c[0]; k++) {
            quiet(c[k].nz, c[k].alaw, c[k].ms, 0, 8, &o);
            CHECK_EQ_I(o.phase, ANS_V92); CHECK_EQ_I(o.pcm_up, 1); CHECK_EQ_I(o.retrains, 0);
            CHECK_EQ_I(o.drops, 0); CHECK_EQ_I(o.up1, o.up0); CHECK_EQ_I(o.floor, 0);
            CHECK(o.n > o.up0 / 4); CHECK(o.bad <= 7); CHECK(o.n4 > 3L * o.up0); CHECK(o.bad4 <= 7);
        }
        /* wherever it falls: the decoder's bad frames of a silence over the
         * end of a supervisor's second counted as two bad seconds (the frames
         * watch), a rate step, or under 28000 bit/s V.92 for good */
        {
            static const struct { double nz; int alaw, max_up, ms, up; } g[] = {
                { 120, 0, 24000, 490, 24000 }, { 3, 1, 25333, 490, 25333 },
#ifndef TEST_SHORT
                { 120, 0, 24000, 200, 24000 }, { 3, 1, 25333, 200, 25333 },
                { 3, 0, 0, 490, 38666 }, { 3, 1, 0, 490, 40000 },
#endif
            };
            for (k = 0; k < sizeof g / sizeof g[0]; k++) {
                int drops, lost;
                quiet_grid(g[k].nz, g[k].alaw, g[k].max_up, g[k].ms, g[k].up, &drops, &lost);
                CHECK_EQ_I(drops, 0); CHECK_EQ_I(lost, 0);
            }
        }
        /* again and again: each pair of bad seconds was a drop, and the next
         * hole in its renegotiation V.90 for good */
        CHECK(quiet_holes(3, 1, 0, 20, 150));
#ifndef TEST_SHORT
        CHECK(quiet_holes(3, 1, 0, 60, 700));
        CHECK(quiet_holes(3, 0, 32000, 20, 400));
        CHECK(quiet_holes(120, 0, 24000, 40, 400));
#endif
        /* a line that did get worse with it still gets its step down (a
         * caller gone is noticed as ever: 10 above) */
        quiet(60, 0, 200, 5, 12, &o);
        CHECK_EQ_I(o.phase, ANS_V92); CHECK_EQ_I(o.pcm_up, 1); CHECK_EQ_I(o.retrains, 0);
        CHECK_EQ_I(o.drops, 1); CHECK_EQ_I(o.up1, o.up0 - 4000); CHECK(o.bad4 <= 7);
        /* ... and at the lowest rate, where only the frames watch sees 8 dB,
         * the bad frames of before a silence still count */
        CHECK(bad_and_holes(1, 1000, 4) < 6000);
#ifndef TEST_SHORT
        CHECK(bad_and_holes(0, 1000, 4) < 6000);
        CHECK(bad_and_holes(0, 2000, 4) < 6000);
#endif
    }

    /* ---- CPus, the short CPu of a rate renegotiation that leaves our
     * modulation parameters as they are (V.92 8.7.3, Table 24): refused, so
     * the renegotiation ran into its time limit and a retrain ---- */
    printf("CPus in the caller's rate renegotiation\n");
    {
        int k;
        for (k = 1; k <= 2; k++) {                      /* the same rate; one step lower */
            int down, up;
            v92_call();
            down = A.bitrate; up = A.rx_bitrate;
            C.va.cfg.reneg_cpus = k;
            CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
            t = now;
            run(1600);
            CHECK_EQ_I(to_data(30000), 1); failed_why();
            printf("  %s: data again after %.2f s, %d bit/s down (%d before), %d up; %d renegotiation(s), %d retrain(s)\n",
                   k == 1 ? "the same rate" : "one step lower", (now - t) / 8000.0, A.bitrate, down, A.rx_bitrate,
                   A.phase == ANS_V92 ? A.u.v92.renegs : -1, A.retrains);
            CHECK_EQ_I(A.retrains, 0); CHECK(now - t < 8000L * 4);
            CHECK_EQ_I(A.u.v92.renegs, 1);
            CHECK_EQ_I(A.bitrate, k == 1 ? down : down - 1333); CHECK(A.rx_bitrate >= up - 1334);
            CHECK_EQ_I(C.va.down_rate, A.bitrate); CHECK_EQ_I(C.va.b1d_bad, 0);
            data_ok("CPus", ANS_MOD_V92);
        }
        /* cleared down with it (drn 0) */
        v92_call();
        C.va.cfg.reneg_cpus = 1;
        CHECK_EQ_I(v92call_renegotiate(&C, 1), 0);
        run(8000L * 6);
        CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_CLEARDOWN_FAR);
#ifndef TEST_SHORT
        /* refused as ever: a rate the last CPu's constellations cannot carry */
        v92_call();
        C.va.cfg.reneg_cpus = 1; C.va.cpu.drn = 22;
        CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
        run(1600);
        CHECK_EQ_I(to_data(30000), 1); failed_why();
        CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 1);
        data_ok("a CPus with too high a rate: a retrain", ANS_MOD_V92);
        /* ... and in a start-up, with no CPu before it */
        scen(&s, V92, 0, 1, 1); s.noise = 40; start(&s);
        for (t = 0; t < 8L * 20000 && A.phase != ANS_P3X; t++) run(1);
        for (t = 0; t < 8L * 1000 && C.stage != VCL_PCM; t++) run(1);
        C.va.cfg.reneg_cpus = 3;
        CHECK_EQ_I(to_data(60000), 1); failed_why();
        CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("a CPus in a start-up: V.90", ANS_MOD_V90);
#endif
    }

    printf("the caller's Tone A in place of Ru\n");
    {
        /* V.92 9.5.1.2: Tone A anywhere in Phase 3 is a retrain. Where its Ru
         * was due it went unheard until the wait ended, 6 s in. In a first
         * start-up, and in one after a retrain (whose later Tone A, in
         * data mode, is heard as soon as ever) */
        int k, t_ru[2], t_data[2];
        for (k = 0; k < 2; k++) {
            if (k) {
                v92_call();
                C.cfg.mute_pcm = C.pcm_starts + 1;
                CHECK_EQ_I(answer_retrain(&A), 0);
            } else {
                scen(&s, V92, 0, 1, 1); s.mute_pcm = 1; start(&s);
            }
            for (t = 0; t < 8L * 20000 && A.phase != ANS_P3X; t++) run(1);
            CHECK_EQ_I(A.phase, ANS_P3X);
            run(1600);
            CHECK_EQ_I(A.u.v92.state, V92D_WAIT_RU);
            v92call_retrain(&C);
            for (t = 0; t < 8L * 8000 && A.phase == ANS_P3X; t++) run(1);
            t_ru[k] = (int)(t / 8);
            CHECK_EQ_I(A.phase, ANS_RETRAIN); CHECK_EQ_I(A.u.v92.state, V92D_RETRAIN);
            CHECK(t < 8L * 200);
            CHECK_EQ_I(to_data(30000), 1); failed_why();
            CHECK_EQ_I(A.modulation, k ? ANS_MOD_V92 : ANS_MOD_V90);
            run(8000);
            v92call_retrain(&C);
            for (t = 0; t < 8L * 8000 && A.phase != ANS_RETRAIN; t++) run(1);
            t_data[k] = (int)(t / 8);
            CHECK(t < 8L * 200);
        }
        printf("  our retrain after the caller's begins: in place of Ru %d and %d ms, in data mode %d and %d ms\n",
               t_ru[0], t_ru[1], t_data[0], t_data[1]);
    }

    /* ---- a call that has had V.92 data gets one more start-up with PCM
     * upstream after a failure: 20 ms of silence in a rate renegotiation (the
     * design spoiled; B1u wrong) used to cost V.92 for the rest of the call ---- */
    printf("one more V.92 start-up after a failed renegotiation\n");
    {
        static const int at[] = { 20, 1520 };
        unsigned k;
        for (k = 0; k < sizeof at / sizeof at[0]; k++) {
            v92_call();
            CHECK_EQ_I(reneg_hole(at[k], 20), 1);
            CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 1); CHECK_EQ_I(A.v92_norate, 0);
            data_ok("20 ms lost in a renegotiation", ANS_MOD_V92);
        }
        /* a second one soon after: the try is spent, V.90 for the rest of
         * the call, which goes on */
        CHECK_EQ_I(reneg_hole(60, 20), 1);
        CHECK_EQ_I(A.retrains, 2); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("... and again: V.90", ANS_MOD_V90);
        /* a slip of one sample in the data: the renegotiation is our watch's,
         * for data gone bad, and it fails too. Not a fault of a moment: V.90,
         * which the next slip does not leave garbled unseen */
        v92_call();
        up_late = 1;
        for (t = 0; t < 8L * 20000 && A.phase != ANS_RETRAIN; t++) run(1);
        CHECK_EQ_I(to_data(30000), 1); failed_why();
        CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("a slip, then a renegotiation of ours: V.90", ANS_MOD_V90);
#ifndef TEST_SHORT
        /* a minute of V.92 data gives it back */
        v92_call();
        CHECK_EQ_I(reneg_hole(20, 20), 1); CHECK_EQ_I(A.pcm_up, 1);
        run(8000L * 61);
        CHECK_EQ_I(reneg_hole(60, 20), 1); CHECK_EQ_I(A.pcm_up, 1); CHECK_EQ_I(A.retrains, 2);
        data_ok("... and a minute on: V.92", ANS_MOD_V92);
#endif
    }

    /* ---- the same try for the start-up after a retrain that fails before
     * data: 40 ms lost in it, or the caller's own Tone A, used to cost V.92
     * for the rest of the call (a call without V.92 data yet: 4 above, as
     * ever) ---- */
    printf("one more V.92 start-up after one that failed\n");
    {
        static const struct { int at, ms; const char *what; } c[] = {
            { 1400, 40, "40 ms lost in a retrain's start-up" },
            { 1500, 0, "the caller's Tone A in it" },
#ifndef TEST_SHORT
            { 3700, 40, "40 ms lost late in it" },
#endif
        };
        unsigned k;
        long t0;
        for (k = 0; k < sizeof c / sizeof c[0]; k++) {
            v92_call();
            CHECK_EQ_I(answer_retrain(&A), 0);
            CHECK_EQ_I(startup_fault(c[k].at, c[k].ms), 1);
            CHECK_EQ_I(A.retrains, 2); CHECK_EQ_I(A.pcm_up, 1);
            data_ok(c[k].what, ANS_MOD_V92);
        }
        /* the try is one for both: a renegotiation that fails, then its
         * retrain's start-up, is V.90 */
        v92_call();
        CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
        hole_at = now + 160; hole_n = 160; run(1120); hole_n = 0;
        CHECK_EQ_I(startup_fault(1400, 40), 1);
        CHECK_EQ_I(A.retrains, 2); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("a renegotiation, then its start-up: V.90", ANS_MOD_V90);
        /* a line that carries PCM upstream no more (no Ru comes): two
         * start-ups, then V.90 */
        v92_call();
        C.cfg.mute_pcm = 1000;
        CHECK_EQ_I(answer_retrain(&A), 0);
        t0 = now;
        CHECK_EQ_I(to_data(90000), 1); failed_why();
        printf("  no PCM upstream any more: V.90 data %.1f s after our retrain, %d retrains\n", (now - t0) / 8000.0, A.retrains);
        CHECK_EQ_I(A.retrains, 3); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("no PCM upstream any more: V.90", ANS_MOD_V90);
#ifndef TEST_SHORT
        /* with two retrains just before it, the try would take V.90's last:
         * not given, and the call goes on */
        v92_call();
        CHECK_EQ_I(answer_retrain(&A), 0); CHECK_EQ_I(to_data(20000), 1);
        CHECK_EQ_I(answer_retrain(&A), 0);
        CHECK_EQ_I(startup_fault(1400, 40), 1);
        CHECK_EQ_I(A.retrains, 3); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("the third retrain in a row: V.90", ANS_MOD_V90);
        /* and data mode reached and lost again and again cannot go on for
         * ever: the fourth retrain in a row ends the call */
        v92_call();
        for (k = 0; k < 10 && A.phase != ANS_FAILED; k++) {
            v92call_retrain(&C);
            run(2000);
            (void)to_data(40000);
        }
        CHECK_EQ_I(k, 4); CHECK_EQ_I(A.retrains, 3);
        CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(answer_end(&A), ANS_END_RETRAIN_FAILED);
#endif
    }

    /* ---- a first start-up whose B1u has some wrong bits: with enough right
     * frames after them it is accepted. With too few, PCM upstream is tried
     * once more, at a lower rate; many wrong bits, or some in the second one
     * too, and it is V.90 ---- */
    printf("B1u with wrong bits\n");
    {
        int up, up2;
        scen(&s, V92, 0, 1, 1);
        s.noise = 40;
        start(&s);
        CHECK_EQ_I(b1u_fault(8, 24, &up), 1);
        CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.rx_bitrate, up);
        CHECK(A.u.v92.b1_bad_tail > 8);
        data_ok("8 samples lost in the middle of B1u: V.92", ANS_MOD_V92);
        start(&s);
        CHECK_EQ_I(b1u_fault(8, 15, &up), 1);
        CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 1);
        CHECK(A.rx_bitrate < up);
        data_ok("8 samples lost near its end: V.92, a lower rate", ANS_MOD_V92);
        printf("    B1u at %d bit/s, then %d\n", up, A.rx_bitrate);
        start(&s);
        CHECK_EQ_I(b1u_fault(160, 24, &up), 1);
        CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("160 samples lost in B1u: V.90", ANS_MOD_V90);
        start(&s);
        b1u_hole(8, 15, &up);
        CHECK_EQ_I(b1u_fault(8, 15, &up2), 1);
        CHECK(up2 < up);
        CHECK_EQ_I(A.retrains, 2); CHECK_EQ_I(A.pcm_up, 0);
        data_ok("8 samples lost near its end twice: V.90", ANS_MOD_V90);
    }

    T_REPORT("answer_v92");
}
