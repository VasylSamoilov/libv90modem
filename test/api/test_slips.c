/* Repeated slips of a packet bearer, and the rate after them (0.7.8 and
 * 0.8.0's review of the frames renegotiation, C1 / I1 / I2 / I3).
 *
 * A late packet played late (zero fill, the stream that much later) every
 * `spacing` s, heard by the answerer: its V.34 receiver (V.34) or its V.34
 * upstream receiver (V.90). 0.7.7 retrained on each (its frame watch);
 * 0.7.8's first port renegotiated at the same rate, but the error watch,
 * reading the slip's error as a bad line, dropped the rate first, and the
 * restore was timed from the last renegotiation, which every slip reset:
 * slips 6 to 8 s apart parked the call at 4800 bit/s. Here, on a clean
 * line for 120 s of data, spacings of 6, 7, 8, 9, 12 and 15 s, slips of 20
 * and 40 ms:
 *   - the call up, and the bits checked at the hearing end at least
 *     0.7.7's (BASE, measured with this program linked against 0.7.7);
 *   - the receive rate back to the start's within MAX_LOW_S of each time
 *     it fell (the longest stretch below it).
 * Printed per case: bits checked and wrong, renegotiations (ours / far)
 * and retrains of each end, the time below the start's rate and its
 * longest stretch, the rate at the end, and the bits delivered while the
 * answerer's data was stopped (which can also count data after a
 * renegotiation's B1, before the far end's: the engines' own check of nothing
 * delivered from a frames event to the new B1 is test_p34's frames_rd).
 *
 * Then three cases of the restore itself:
 *   far      a noise burst drops the answerer's rate; 2 s after it a burst
 *            heard by the caller makes its error watch renegotiate:
 *            the answerer's ceiling comes back with that renegotiation
 *            (capped by its measure of the caller's training), within
 *            FAR_S of the caller's burst (V.34; the calling V.90 modem
 *            retrains on such a burst: printed only);
 *   grace    the same drop, then a late packet heard by the answerer every
 *            15 s: the rate comes back (a renegotiation for the frames
 *            raises the ceiling a step once the grace has run, and up-steps
 *            where there are any) within GRACE_S;
 *   one      a single late packet heard by the answerer: one renegotiation
 *            of ours, nothing delivered while its data was stopped, the
 *            rate kept.
 * Linked with the development archive alone (sim/impair, sim/bert), and
 * with 0.7.7's for BASE. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

typedef struct { const char *name; unsigned mods; v90m_conn conn; } mod_t;
static const mod_t MODS[] = {
    { "V.34", V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34 },
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90 },
};
static const int SPACING[] = { 6, 7, 8, 9, 12, 15 };
static const int LEN[] = { 20, 40 };
#define NSP 6
#define RUN_S 120
#define MAX_LOW_S 25
#define FAR_S 6
#ifndef GRACE_S
#define GRACE_S 60      /* (0.7.8, without up-steps: one step per slip, 150) */
#endif
/* 0.7.7's bits checked at the answerer, [mod][spacing][len]: this program
 * linked against 0.7.7 (its retrain on each slip; many of these calls were
 * lost before the 120 s, which is why some are low) */
static const long BASE[2][NSP][2] = {
    { { 1327361, 1122512 }, { 1417456, 1039683 }, { 1636493, 1359074 }, { 866440, 164744 },
      { 1423714, 1353141 }, { 1660049, 1606548 } },
    { { 537471, 527277 }, { 735970, 752999 }, { 996651, 677234 }, { 675302, 658803 },
      { 601370, 841474 }, { 921551, 1584232 } },
};

typedef struct {
    cp_ber_t ber;
    long low, low_max, cur_low;     /* samples below the start's rate; the longest stretch */
    long stopped_bits;              /* delivered to the answerer while its data was stopped */
    int r0, rate;
    v90m_restarts ra, rb;
    int ended, end_a, end_b;      /* (v90m_state.end of each, once ended) */
    int dec;                      /* the call made with V90M_OPT_DECISION_EVENTS (start: cp_options) */
    int noisy, noisy_bad;         /* the answerer's noisy_training records (V90M_OPT_DECISION_EVENTS);
                                     those not a retrain of cause rate_up, not shadow */
} run_t;

/* the answerer's decision records, with V90M_OPT_DECISION_EVENTS */
static void drain(cpair_t *p, run_t *r)
{
    v90m_decision d;
    if (!r->dec) return;
    while (v90m_get_decision(p->a.m, &d, sizeof d) > 0) {
        if (d.rule != V90M_RULE_NOISY_TRAINING) continue;
        r->noisy++;
        if (d.action != V90M_ACT_RETRAIN || d.cause != V90M_CAUSE_RATE_UP || d.shadow) r->noisy_bad++;
    }
}

/* n samples; the answerer watched */
static void run(cpair_t *p, long n, run_t *r)
{
    long k_end = p->k + n;
    while (p->k < k_end) {
        long before = p->a.k.bits + p->a.k.unlocked;
        int up = cp_step(p);
        drain(p, r);
        if (!up) { r->ended = 1; r->end_a = p->a.s.end; r->end_b = p->b.s.end; break; }
        if (p->a.s.moving) r->rate = p->a.s.rx_bps;
        else r->stopped_bits += p->a.k.bits + p->a.k.unlocked - before;
        if (r->rate < r->r0) { r->low++; if (++r->cur_low > r->low_max) r->low_max = r->cur_low; }
        else r->cur_low = 0;
    }
}

static int start(cpair_t *p, int mi, run_t *r)
{
    bearer_cfg bc;
    bearer_cfg_clear(&bc);
    memset(r, 0, sizeof *r);
    r->dec = (cp_options & V90M_OPT_DECISION_EVENTS) != 0;
    if (cp_init(p, MODS[mi].mods, MODS[mi].mods, MODS[mi].conn, &bc)) return -1;
    if (cp_to_data(p, 8000L * 40)) { cp_free(p); return -1; }
    run(p, 8000L * 2, r);
    r->r0 = r->rate = p->a.s.rx_bps;
    r->ber = cp_ber(&p->a);
    return 0;
}

static void finish(cpair_t *p, run_t *r)
{
    v90m_get_restarts(p->a.m, &r->ra); v90m_get_restarts(p->b.m, &r->rb);
    r->ber = cp_ber_since(&p->a, r->ber);     /* (r->ber: the counts at the start) */
}

static void print_run(const run_t *r)
{
    printf("checked %ld, wrong %ld; answerer reneg %u/%u retrain %u/%u, caller reneg %u/%u retrain %u/%u;"
           " below %d: %ld.%ld s (longest %ld.%ld s), at the end %d; delivered while stopped %ld%s\n",
           r->ber.bits, r->ber.errs, r->ra.reneg_ours, r->ra.reneg_far, r->ra.retrain_ours, r->ra.retrain_far,
           r->rb.reneg_ours, r->rb.reneg_far, r->rb.retrain_ours, r->rb.retrain_far, r->r0,
           r->low / 8000, r->low / 800 % 10, r->low_max / 8000, r->low_max / 800 % 10, r->rate, r->stopped_bits,
           r->ended ? "; ENDED" : "");
    if (r->ended) printf("      ends: answerer %d, caller %d\n", r->end_a, r->end_b);
    printf("      last: answerer %s %s, caller %s %s\n", r->ra.last_retrain ? "retrain" : "reneg", v90m_cause_name(r->ra.last),
           r->rb.last_retrain ? "retrain" : "reneg", v90m_cause_name(r->rb.last));
}

static void slips(int mi, int si, int li)
{
    static cpair_t p;
    run_t r;
    impair_t *st;
    if (start(&p, mi, &r)) { printf("  %s: no data mode\n", MODS[mi].name); CHECK(0); return; }
    st = &p.line.ba;
    st->c.fill = IMP_FILL_ZERO;
    st->c.late_at = st->n + 8000L; st->c.late_period = 8000L * SPACING[si]; st->c.late_len = LEN[li] * 8;
    r.ber = cp_ber(&p.a);
    run(&p, 8000L * RUN_S, &r);
    finish(&p, &r);
    printf("  %s slips %2d s / %d ms: ", MODS[mi].name, SPACING[si], LEN[li]);
    print_run(&r);
    CHECK(!r.ended);
    if (BASE[mi][si][li]) CHECK(r.ber.bits >= BASE[mi][si][li]);
    CHECK(r.low_max <= 8000L * MAX_LOW_S);
    cp_free(&p);
}

/* a noise burst heard by the answerer (about 26 dB under the signal for 4 s):
 * its error watch drops the rate. (noise_a: RMS against a signal of some
 * 5000, about -11 dBm0) */
static void burst(cpair_t *p, run_t *r)
{
    p->line.c.noise_a = 250;
    run(p, 8000L * 4, r);
    p->line.c.noise_a = 0;
}

static void far_restore(int mi)
{
    static cpair_t p;
    run_t r;
    int dropped;
    long k_slip, k_back = -1;   /* (k_slip: the caller's burst) */
    if (start(&p, mi, &r)) { CHECK(0); return; }
    burst(&p, &r);
    run(&p, 8000L * 2, &r);
    dropped = r.rate < r.r0;
    /* the caller's own renegotiation: a noise burst at its receiver (its
     * error watch drops its receive rate, V.34 and V.90's PCM downstream
     * alike), the answerer's direction clean */
    p.line.c.noise_b = 250;
    k_slip = p.k;
    while (p.k < k_slip + 8000L * 20 && !r.ended) {
        if (p.k >= k_slip + 8000L * 3) p.line.c.noise_b = 0;
        run(&p, 80, &r);
        if (k_back < 0 && r.rate >= r.r0) k_back = p.k;
    }
    finish(&p, &r);
    printf("  %s far: dropped to %s, back %s%ld.%ld s after the caller's burst began; ", MODS[mi].name,
           dropped ? "yes" : "no", k_back < 0 ? "never " : "", k_back < 0 ? 0 : (k_back - k_slip) / 8000,
           k_back < 0 ? 0 : (k_back - k_slip) / 800 % 10);
    print_run(&r);
    CHECK(dropped); CHECK(!r.ended);
    /* (the calling V.90 modem retrains on its downstream's burst, not a
     * renegotiation: printed only; p34d's restore on the caller's S is the
     * same code as v34dx's) */
    if (mi == 0) CHECK(k_back >= 0 && k_back - k_slip <= 8000L * FAR_S);
    cp_free(&p);
}


/* After a noise burst at the answerer (burst != 0) or none, late packets
 * heard by the answerer: every `spacing` ms, or (spacing 0) at exponential
 * gaps of mean 8 s from seed `seed` (an irregular bearer), for run_s s.
 * Counts the rises of the answerer's rate in a renegotiation of ours for
 * the frames and those of more than one step (2400 bit/s), and when the
 * rate was first back at the start's after falling */
typedef struct { int dropped, rises, big; long back; } after_t;
static uint32_t xs;
static double xs_unit(void)
{
    xs ^= xs << 13; xs ^= xs >> 17; xs ^= xs << 5;
    return ((xs >> 8) + 0.5) / 16777216.0;
}
static void after(int mi, int burst_on, int spacing, uint32_t seed, int run_s, run_t *r, after_t *o)
{
    static cpair_t p;
    impair_t *st;
    long k0, k_next, fell = -1;
    int last = 0;
    memset(o, 0, sizeof *o); o->back = -1;
    if (start(&p, mi, r)) { CHECK(0); r->ended = 1; return; }
    if (burst_on) burst(&p, r);
    o->dropped = r->rate < r->r0;
    if (o->dropped) fell = p.k;
    st = &p.line.ba;
    st->c.fill = IMP_FILL_ZERO;
    xs = 2463534242u ^ (seed * 2654435761u);
    k0 = p.k;
    k_next = k0 + (spacing ? 8000L * 2 : (long)(-8.0 * log(xs_unit()) * 8000));
    last = r->rate;
    while (p.k < k0 + 8000L * run_s && !r->ended) {
        if (p.k >= k_next) {
            st->c.late_at = st->n; st->c.late_len = 20 * 8;
            k_next += spacing ? 8L * spacing : (long)(-8.0 * log(xs_unit()) * 8000) + 1;
        }
        run(&p, 80, r);
        if (fell < 0 && r->rate < r->r0) fell = p.k;
        if (fell >= 0 && o->back < 0 && r->rate >= r->r0) o->back = p.k - fell;
        if (r->rate > last) {
            v90m_restarts ra;
            v90m_get_restarts(p.a.m, &ra);
            if (!ra.last_retrain && !strcmp(v90m_cause_name(ra.last), "rx_frames")) {
                o->rises++;
                if (r->rate - last > 2400) o->big++;
            }
        }
        last = r->rate;
    }
    finish(&p, r);
    cp_free(&p);
}

static void print_after(const char *what, int mi, const run_t *r, const after_t *o)
{
    printf("  %s %s: dropped %s, back %s%ld.%ld s after falling; restores for the frames %d (more than a step %d); ",
           MODS[mi].name, what, o->dropped ? "yes" : "no", o->back < 0 ? "never " : "", o->back < 0 ? 0 : o->back / 8000,
           o->back < 0 ? 0 : o->back / 800 % 10, o->rises, o->big);
    print_run(r);
}


/* the grace restore and its kin (0.8.0 re-review): a noise burst drops the
 * answerer's rate, late packets every 15 s (the grace restore), 7 s (a
 * slip on a retrain's or up-step's renegotiation must not park the rate:
 * a Phase 4 below the call's earlier rate is a drop from it), 6 s and 5 s
 * (the grace from t_rate: renegotiations for the frames do not restart
 * it); each: the rate back within GRACE_S of every fall (the last one's
 * stretch too, if the call ends below); a
 * renegotiation for the frames raises it one step at a time (I2); at 5 s,
 * the rate at the end 28800 or more (the bypass cap counts only resyncs
 * that relapsed: 0.8.0 follow-up). Then
 * irregular late packets (exponential gaps, mean 8 s, 300 s, seed 5: six
 * slips in 9 s ended a call RETRAIN_FAILED): the call up, the rate back
 * within GRACE_S of every fall */
static void restores(int mi)
{
    static const int SP[] = { 15000, 7000, 6000, 5000, 5035, 5070, 6900, 7100 };        /* ms */
    run_t r; after_t o;
    char what[32];
    int i, in_time = 0, in7 = 0, rises = 0;
    for (i = 0; i < 8; i++) {
        after(mi, 1, SP[i], 0, i == 0 ? GRACE_S + 10 : 150, &r, &o);
        snprintf(what, sizeof what, "burst, slips %d.%03d s", SP[i] / 1000, SP[i] % 1000);
        print_after(what, mi, &r, &o);
        CHECK(o.dropped); CHECK(!r.ended);
        CHECK_EQ_I(o.big, 0);
        if (i == 1 || i >= 6) { in7 += o.back >= 0 && o.back <= 8000L * GRACE_S && r.low_max <= 8000L * GRACE_S; continue; }
        if (i < 3) {
            CHECK(o.back >= 0 && o.back <= 8000L * GRACE_S);
            CHECK(r.low_max <= 8000L * GRACE_S);    /* each fall back within GRACE_S, the last one too */
            continue;
        }
        /* some 5 s: a slip whose error run a few good symbols broke is taken
         * for noise and drops the rate again. That is chance, 1 run in 100
         * or so (0.9.8 and 0.9.9 alike, over 400 spacings of 4.5 to 6.5 s),
         * and any change of the receiver's timing moves it to another
         * spacing: two of these three in time */
        in_time += o.back >= 0 && o.back <= 8000L * GRACE_S && r.low_max <= 8000L * GRACE_S;
        rises += o.rises;
        /* and the rate held once back (0.8.0 follow-up: real slips spent
         * the cap of bypassed resyncs and parked V.34 at 12000) */
        CHECK(r.rate >= 28800);
    }
    CHECK(in_time >= 2);
    CHECK(in7 >= 2);        /* (the same chance some 7 s) */
    CHECK(rises >= 1);      /* (the one-step restore is exercised: I2) */
}

static void irregular(int mi, uint32_t seed)
{
    run_t r; after_t o;
    char what[32];
    after(mi, 0, 0, seed, 300, &r, &o);
    snprintf(what, sizeof what, "irregular seed %u", (unsigned)seed);
    print_after(what, mi, &r, &o);
    CHECK(!r.ended);
    CHECK(r.low_max <= 8000L * GRACE_S);
    CHECK_EQ_I(o.big, 0);
}

/* noise bursts with no slip (0.8.0 re-review of 0cee445): RMS 250 for 1.5 s
 * every 7 s, 1.5 s every 6.8 s and 1.8 s every 7 s, 200 s: a failed
 * up-step's retrain re-armed a 10 s grace in the
 * new start-up and the next up-step failed alike, until the call ended
 * RETRAIN_FAILED (V.90, 82-105 s). The call up, at most 5 retrains of ours
 * (4 here; with the grace not carried or not doubled, V.34 7, V.90 ended).
 * watched: the training watch on (V90M_OPT_RETRAIN_CLEAN, 0.9.0 #30), which
 * must add no retrain where every burst comes back: at most its three */
static void noise_bursts(int mi, int burst_ms, int period_ms, int watched)
{
    static cpair_t p;
    run_t r;
    long k0;
    cp_options = watched ? V90M_OPT_RETRAIN_CLEAN | V90M_OPT_DECISION_EVENTS : 0;
    if (start(&p, mi, &r)) { cp_options = 0; CHECK(0); return; }
    cp_options = 0;
    k0 = p.k;
    while (p.k < k0 + 8000L * 200 && !r.ended) {
        p.line.c.noise_a = (p.k - k0) % (8L * period_ms) < 8L * burst_ms ? 250 : 0;
        run(&p, 80, &r);
    }
    finish(&p, &r);
    printf("  %s noise %d ms every %d ms%s: ", MODS[mi].name, burst_ms, period_ms, watched ? ", the training watch on" : "");
    print_run(&r);
    CHECK(!r.ended); CHECK(r.ra.retrain_ours <= 5 + (watched ? 3 : 0));   /* (the grace doubled at each: 4 here; not carried, 7 and V.90 ended) */
    CHECK(r.noisy <= 3); CHECK_EQ_I(r.noisy_bad, 0);
    cp_free(&p);
}

/* our retrain in a noise burst (v90m_retrain, the burst at RMS 250 from 1 s
 * before to 5 s after): its Phase 4 measures the noisy line. The burst
 * over, the rate comes back to the start's (a Phase 4 below the call's
 * best is a drop from it, v34dx_init / p34d_init; without that the rate
 * stays down for good) */
static void retrain_in_burst(int mi)
{
    static cpair_t p;
    run_t r;
    int low = 0, stopped = 0;
    if (start(&p, mi, &r)) { CHECK(0); return; }
    p.line.c.noise_a = 250;
    run(&p, 8000L, &r);
    CHECK_EQ_I(v90m_retrain(p.a.m), V90M_OK);
    while (!r.ended && p.k < 8000L * 120) {
        if (p.line.c.noise_a > 0 && stopped && p.a.s.moving) p.line.c.noise_a = 0;     /* the burst ends with the retrain's data */
        run(&p, 80, &r);
        if (!p.a.s.moving) stopped = 1;
        else if (stopped && !low) low = r.rate;
        if (low && p.k > 8000L * 120 - 80) break;
    }
    run(&p, 8000L * (GRACE_S + 10), &r);
    finish(&p, &r);
    printf("  %s retrain in a burst: data again at %d bit/s, at the end %d; ", MODS[mi].name, low, r.rate);
    print_run(&r);
    CHECK(!r.ended); CHECK(r.ra.retrain_ours >= 1);
    CHECK(low > 0 && low < r.r0);           /* (the retrain's Phase 4 measured the burst) */
    {
        /* and the rate came back up from it, to what our receiver's
         * measure of the clean line supports (Phase 4's rule, as up_watch)
         * or one step under it, at most the start's: after a retrain in
         * a burst that measure stays some dB under the start's (V.34 about
         * 30 dB on a line that gave 37 before), so 21600 / 26400 is what is
         * left to recover, not a cap from the bad measure */
        v90m_stats st; int supports;
        v90m_get_stats(p.a.m, &st);
        supports = (int)(((st.snr_db10 - 90) * 10 / 30) * 3200L / 10 / 2400) * 2400;
        if (supports > r.r0) supports = r.r0;
        printf("      its SNR now %d.%d dB, which supports %d bit/s\n", st.snr_db10 / 10, st.snr_db10 % 10, supports);
        CHECK(r.rate > low); CHECK(r.rate >= supports - 2400);
    }
    cp_free(&p);
}

/* (0.9.0, #30) the same with the training watch (V90M_OPT_RETRAIN_CLEAN):
 * the burst over, the watch retrains once (10 s of the line clean but
 * short of the best's rate), and that retrain's start-up, on the clean
 * line, brings back the start's rate; one noisy_training record, a
 * retrain of cause rate_up. With the burst staying (stays), the line never
 * gets clean: no record, no retrain but the host's */
static void retrain_in_burst_watched(int mi, int stays)
{
    static cpair_t p;
    run_t r;
    int low = 0, stopped = 0;
    long clean_at = -1, back_at = -1;
    cp_options = V90M_OPT_RETRAIN_CLEAN | V90M_OPT_DECISION_EVENTS;
    if (start(&p, mi, &r)) { cp_options = 0; CHECK(0); return; }
    cp_options = 0;
    p.line.c.noise_a = 250;
    run(&p, 8000L, &r);
    CHECK_EQ_I(v90m_retrain(p.a.m), V90M_OK);
    while (!r.ended && p.k < 8000L * 120) {
        if (!stays && p.line.c.noise_a > 0 && stopped && p.a.s.moving) { p.line.c.noise_a = 0; clean_at = p.k; }
        run(&p, 80, &r);
        if (!p.a.s.moving) stopped = 1;
        else if (stopped && !low) low = r.rate;
        if (clean_at >= 0 && back_at < 0 && p.a.s.moving && r.rate >= r.r0) back_at = p.k;
    }
    finish(&p, &r);
    printf("  %s retrain in a burst, the training watch on%s: data again at %d bit/s, at the end %d", MODS[mi].name,
           stays ? ", the burst staying" : "", low, r.rate);
    if (back_at >= 0) printf(", back to %d %ld.%ld s after the burst", r.r0, (back_at - clean_at) / 8000, (back_at - clean_at) / 800 % 10);
    printf("; noisy_training records %d; ", r.noisy);
    print_run(&r);
    CHECK(!r.ended);
    CHECK(low > 0 && low < r.r0);
    CHECK_EQ_I(r.noisy_bad, 0);
    if (stays) {
        CHECK_EQ_I(r.noisy, 0);
        CHECK_EQ_I(r.ra.retrain_ours, 1);           /* (the host's alone) */
    } else {
        CHECK_EQ_I(r.noisy, 1);
        CHECK_EQ_I(r.ra.retrain_ours, 2);           /* (the host's, the watch's) */
        CHECK_EQ_I(r.rate, r.r0);
        CHECK(back_at >= 0 && back_at - clean_at <= 8000L * 40);
    }
    cp_free(&p);
}

static void one_slip(int mi)
{
    static cpair_t p;
    run_t r;
    if (start(&p, mi, &r)) { CHECK(0); return; }
    p.line.ba.c.fill = IMP_FILL_ZERO;
    p.line.ba.c.late_at = p.line.ba.n; p.line.ba.c.late_len = 20 * 8;
    run(&p, 8000L * 12, &r);
    finish(&p, &r);
    printf("  %s one: ", MODS[mi].name);
    print_run(&r);
    CHECK(!r.ended);
    CHECK(r.ra.reneg_ours + r.ra.retrain_ours >= 1);
    CHECK_EQ_I(r.ber.errs, 0);
    CHECK(r.stopped_bits <= r.rate / 400);      /* one mapping frame at most */
    CHECK(r.rate >= r.r0);
    cp_free(&p);
}

/* (0.9.0, #31) the V.92 answerer's rate-up through the API: a burst of
 * noise heard by the answerer (RMS nz for burst_ms, 2 s into data), then
 * the line as before for 40 s, with V90M_OPT_V92_RATE_UP and
 * V90M_OPT_DECISION_EVENTS on (on) or neither. Its PCM upstream drops; with
 * the option it comes back to the start's rate, and the records say so:
 * one drop (v92_*, a rate down of cause rx_errors) and one up_step (a rate
 * up, its rate the start's); without it, no record */
static void v92_rate_up(int nz, int burst_ms, int on)
{
    static cpair_t p;
    bearer_cfg bc;
    v90m_decision d;
    long k0, back_at = -1;
    int r0, low = 0, drops = 0, drops_bad = 0, ups = 0, ups_bad = 0, other = 0, rate;
    bearer_cfg_clear(&bc);
    cp_options = on ? V90M_OPT_V92_RATE_UP | V90M_OPT_DECISION_EVENTS : 0;
    if (cp_init(&p, V90M_MOD_V90 | V90M_MOD_V92 | V90M_MOD_V34, V90M_MOD_V90 | V90M_MOD_V92 | V90M_MOD_V34, V90M_CONN_V92, &bc)) {
        cp_options = 0; CHECK(0); return;
    }
    cp_options = 0;
    if (cp_to_data(&p, 8000L * 40)) { cp_free(&p); CHECK(0); return; }
    while (p.k < p.t_data + 8000L * 2 && cp_step(&p)) ;
    r0 = rate = p.a.s.rx_bps;
    k0 = p.k;
    while (p.k < k0 + 8000L * 40) {
        p.line.c.noise_a = p.k - k0 < 8L * burst_ms ? nz : 0;
        if (!cp_step(&p)) break;
        if (p.a.s.moving) rate = p.a.s.rx_bps;
        if (rate < r0 && !low) low = rate;
        if (low && back_at < 0 && rate >= r0) back_at = p.k;
        while (v90m_get_decision(p.a.m, &d, sizeof d) > 0) {     /* (with the option or without: #71) */
            if (d.shadow) continue;
            if (d.rule == V90M_RULE_V92_OFF || d.rule == V90M_RULE_V92_MILD || d.rule == V90M_RULE_V92_FRAMES) {
                drops++;
                if (d.action != V90M_ACT_RATE_DOWN || d.cause != V90M_CAUSE_RX_ERRORS) drops_bad++;
            } else if (d.rule == V90M_RULE_UP_STEP) {
                ups++;
                if (d.action != V90M_ACT_RATE_UP || d.cause != V90M_CAUSE_RATE_UP) ups_bad++;
            } else other++;
        }
    }
    printf("  V.92 noise RMS %d for %d ms%s: %d bit/s up, dropped to %d, at the end %d", nz, burst_ms,
           on ? ", the rate-up on" : "", r0, low, rate);
    if (back_at >= 0) printf(", back %ld.%ld s after the burst", (back_at - k0) / 8000, (back_at - k0) / 800 % 10);
    printf("; records: %d drop(s), %d up_step, %d other; call %s\n", drops, ups, other, p.a.s.end == V90M_END_NONE ? "up" : "ended");
    CHECK_EQ_I(p.a.s.end, V90M_END_NONE);
    CHECK(low > 0 && low < r0);                 /* (the burst took the upstream down) */
    if (on) {
        CHECK_EQ_I(rate, r0); CHECK(back_at >= 0);
        CHECK(drops >= 1); CHECK_EQ_I(drops_bad, 0); CHECK(ups >= 1); CHECK_EQ_I(ups_bad, 0); CHECK_EQ_I(other, 0);
    } else {
        CHECK(rate < r0); CHECK(back_at < 0);
        CHECK(drops >= 1); CHECK_EQ_I(drops_bad, 0); CHECK_EQ_I(ups, 0); CHECK_EQ_I(other, 0);
    }
    cp_free(&p);
}

int main(int argc, char **argv)
{
    int mi, si, li;
    if (argc == 2 && argv[1][0] == 'v') {  /* vRMS: the V.92 rate-up cases only, its burst at RMS */
        v92_rate_up(atoi(argv[1] + 1), 800, 0); v92_rate_up(atoi(argv[1] + 1), 800, 1);
        T_REPORT("slips");
    }
    if (argc == 2 && argv[1][0] == 'r') {  /* r: the retrain-in-a-burst cases only */
        for (mi = 0; mi < 2; mi++) { retrain_in_burst(mi); retrain_in_burst_watched(mi, 0); retrain_in_burst_watched(mi, 1); }
        T_REPORT("slips");
    }
    if (argc == 2 && argv[1][0] == 'n') {  /* n: the noise-burst and retrain cases only */
        for (mi = 0; mi < 2; mi++) {
            noise_bursts(mi, 1500, 7000, 0); noise_bursts(mi, 1500, 6800, 0); noise_bursts(mi, 1800, 7000, 0);
            retrain_in_burst(mi);
            noise_bursts(mi, 1500, 6800, 1); retrain_in_burst_watched(mi, 0); retrain_in_burst_watched(mi, 1);
        }
        T_REPORT("slips");
    }
    if (argc == 3) {    /* irregular: MOD SEED */
        irregular(atoi(argv[1]), (uint32_t)atoi(argv[2]));
        T_REPORT("slips");
    }
    if (argc == 4) {    /* one case: MOD SPACING-INDEX LEN-INDEX */
        slips(atoi(argv[1]), atoi(argv[2]), atoi(argv[3]));
        T_REPORT("slips");
    }
    printf("slips: the V.92 answerer's rate-up through the API (#31)\n");
    v92_rate_up(100, 800, 0); v92_rate_up(100, 800, 1);
    printf("slips: repeated late packets heard by the answerer, and its rate\n");
    for (mi = 0; mi < 2; mi++) {
        one_slip(mi);
        far_restore(mi);
        restores(mi);
        irregular(mi, 5);
        noise_bursts(mi, 1500, 7000, 0); noise_bursts(mi, 1500, 6800, 0); noise_bursts(mi, 1800, 7000, 0);
        retrain_in_burst(mi);
        noise_bursts(mi, 1500, 6800, 1); retrain_in_burst_watched(mi, 0); retrain_in_burst_watched(mi, 1);
        if (argc > 1) continue;     /* (any argument: the restore cases only) */
        for (si = 0; si < NSP; si++)
            for (li = 0; li < 2; li++) slips(mi, si, li);
    }
    T_REPORT("slips");
}
