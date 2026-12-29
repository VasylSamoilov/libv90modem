/* The host's line events (0.8.0 finish F7, the jitter gap/slip API; Review
 * Focus 3: a host must not be able to make the call worse):
 * v90m_line_gap, v90m_line_slip, v90m_line_hint.
 *
 * Two of this library's modems through test/callpair.h's clean bearer, one
 * end hearing through a jitter buffer of the test's own (jb_t) that does
 * what nsdiald's does: a lost or late frame filled in its own slot (the
 * count never moves), and whole frames inserted (+F) or dropped (-F). Each
 * end's sample count is the step count, so the positions the test reports
 * are the ones the library counts.
 *
 *   1. ranges and states: every bound each way, NULL, no data mode, the
 *      counters (v90m_status.line) moving on V90M_OK only;
 *   2. gaps: comfort noise (-50 dBm0, 20 ms) heard by the V.90 and V.92
 *      caller (the PCM downstream, the one receiver the report reaches),
 *      with the receiver's own fill watch at work and forced off (line
 *      E2's detector; v90arx_fill_auto): reported, the fill is held (no
 *      retrain, no renegotiation, the data on); a report at the wrong
 *      sample costs no more than no report; one on live data changes
 *      nothing;
 *   3. slips, every modulation, the answerer hearing (nsdiald's side) and
 *      the caller hearing (V.34, and the V.90 / V.92 PCM downstream), V.34
 *      at 3429 and at 3200: +-1, +-40, +-160, +-240, +-480 samples 15 s
 *      apart, each reported (an insertion before its samples are given, a
 *      drop 60 ms after), with a false slip, a false gap and two hints (one
 *      of them 0: alignment lost) reported before them where nothing
 *      happened. Where the receiver acts on a report (V.34 either way, the
 *      V.34 upstream of V.90 / V.92: 0.8.0 follow-up; the V.90 / V.92 PCM
 *      downstream, 0.9.0: section 5) the slips reported
 *      cost no more restarts than unreported and fewer bits wrong (80 % in
 *      a row at most, 60 % in all), and the
 *      false reports at most one renegotiation; elsewhere the call with the
 *      reports and the call without them are the same call, sample for
 *      sample. What each slip cost is printed against the plan's bar (data
 *      on, no more bits wrong than the slip's): rows that miss it wait for
 *      in-place re-alignment (line E9, E10; docs/limits.md);
 *   4. report spam: a slip report and an alignment-lost hint every 100 ms
 *      for 60 s, V.34 and V.90 answering, on a clean line (at most one
 *      renegotiation), with real +-40 slips every 6 s, and with noise bursts
 *      of 250 ms and 100 ms (no more restarts
 *      than unreported and one more at most, the rate within a step); the
 *      V.90 and V.92 caller hearing, clean and with the slips (no restart
 *      more than unreported, 2 % of the bits at most on a clean line);
 *   5. the PCM downstream's slips in place (0.9.0, line E11): see there.
 * Linked with the development archive (the fill watch's test switch). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"
#include "../../api/v90modem_priv.h"

#define SEC 8000L
#define JB_CAP 4096                 /* the test's jitter buffer: 2 x 480 and more */
#define CN_RMS 50.0                 /* comfort noise, about -50 dBm0 (sim/impair's) */

/* ------------------------------------------------ the test's jitter buffer */
typedef struct {
    int16_t q[JB_CAP]; long r, w;   /* w - r: samples waiting */
    long ins_left;                  /* zero fill to play before the stream goes on */
    long gap_at, gap_n;             /* the end's samples [gap_at, gap_at + gap_n) played as
                                       comfort noise in their own slot */
    rng_t rng;
} jb_t;

static void jb_init(jb_t *j) { memset(j, 0, sizeof *j); j->gap_at = -1; rng_seed(&j->rng, 0x5eed); }

/* in: what the bearer delivers now; c: the end's count (the sample it is
 * given next) */
static int16_t jb_play(jb_t *j, int16_t in, long c)
{
    int16_t out;
    j->q[j->w++ % JB_CAP] = in;
    if (j->ins_left > 0) { j->ins_left--; out = 0; }
    else out = j->q[j->r++ % JB_CAP];
    if (j->gap_at >= 0 && c >= j->gap_at && c < j->gap_at + j->gap_n) out = cp_clip(CN_RMS * rng_gauss(&j->rng));
    return out;
}
/* a whole frame dropped before the next sample: the stream that much earlier */
static int jb_drop(jb_t *j, long f)
{
    if (j->w - j->r < f) return -1;
    j->r += f;
    return 0;
}

/* ------------------------------------------------ the call */
typedef struct {
    cpair_t p;
    jb_t jb;
    int hear_b;                     /* 1: the caller (B) hears through jb; 0: the answerer (A) */
    uint32_t hash;                  /* every sample either end sent */
    long bk;                        /* B's count (its samples given): p.k but behind sim/dschan */
} lt_t;

static cp_end_t *hearer(lt_t *t) { return t->hear_b ? &t->p.b : &t->p.a; }
/* the hearing end's count: the sample it is given next */
static long hk(const lt_t *t) { return t->hear_b ? t->bk : t->p.k; }

/* law: the bearer's codec (-1 none, 0 mu-law, 1 A-law); dc: B behind
 * sim/dschan (NULL: the clean bearer) */
static int lt_init_line(lt_t *t, unsigned mods_a, unsigned mods_b, v90m_conn conn, int hear_b, int law, const dschan_cfg *dc)
{
    bearer_cfg bc;
    memset(t, 0, sizeof *t);
    bearer_cfg_clear(&bc);
    bc.law = law;
    if (cp_init(&t->p, mods_a, mods_b, conn, &bc)) return -1;
    if (dc) cp_set_dschan(&t->p, dc);
    jb_init(&t->jb);
    t->hear_b = hear_b;
    t->hash = 2166136261u;
    return 0;
}
static int lt_init(lt_t *t, unsigned mods_a, unsigned mods_b, v90m_conn conn, int hear_b)
{
    return lt_init_line(t, mods_a, mods_b, conn, hear_b, -1, NULL);
}

/* one sample both ends (test/callpair.h's cp_step, the jitter buffer on one
 * way in; behind sim/dschan the caller hears through it); 1 while both go on */
static int lt_step(lt_t *t)
{
    cpair_t *p = &t->p;
    int16_t a_in = p->a_rx, b_in = p->b_rx, a_tx, b_tx;
    long steps = 1;
    if (p->use_ch) {
        /* (test/callpair.h's cp_step): B's samples until A has made one */
        long a0 = p->a_steps;
        while (p->a_steps == a0) {
            double u[4];
            int j, m;
            p->b_rx = jb_play(&t->jb, dschan_tick(&p->ch, p->b_last), t->bk);
            v90m_process_linear(p->b.m, &p->b_rx, &b_tx, 1);
            t->bk++;
            t->hash = (t->hash ^ (uint16_t)b_tx) * 16777619u;
            m = sresamp_push(&p->ru, b_tx, u, 4);
            for (j = 0; j < m && p->uq_n < 16; j++) p->upq[(p->uq_r + p->uq_n++) & 15] = cp_clip(u[j]);
            p->b_last = b_tx;
        }
        steps = p->a_steps - a0;
    } else {
        if (t->hear_b) b_in = jb_play(&t->jb, b_in, p->k);
        else a_in = jb_play(&t->jb, a_in, p->k);
        v90m_process_linear(p->a.m, &a_in, &a_tx, 1);
        v90m_process_linear(p->b.m, &b_in, &b_tx, 1);
        t->bk++;
        t->hash = (t->hash ^ (uint16_t)a_tx) * 16777619u;
        t->hash = (t->hash ^ (uint16_t)b_tx) * 16777619u;
        bearer_step(&p->line, a_tx, b_tx, &p->a_rx, &p->b_rx);
    }
    cp_watch(&p->a, p->t_data >= 0); cp_watch(&p->b, p->t_data >= 0);
    if (p->t_data < 0 && p->a.s.moving && p->b.s.moving && p->a.s.modulation == p->conn && p->b.s.modulation == p->conn)
        p->t_data = p->k;
    p->k += steps;
    return p->a.s.end == V90M_END_NONE && p->b.s.end == V90M_END_NONE;
}

static int lt_to_data(lt_t *t)
{
    while (t->p.t_data < 0 && t->p.k < 90 * SEC) if (!lt_step(t)) return -1;
    return t->p.t_data >= 0 ? 0 : -1;
}
/* to sample `until` of the count: 1 while both go on */
static int lt_run(lt_t *t, long until)
{
    while (t->p.k < until) if (!lt_step(t)) return 0;
    return 1;
}

static v90m_line_events line_of(v90m_t *m)
{
    v90m_status s;
    v90m_get_status(m, &s, sizeof s);
    return s.line;
}
static unsigned restarts_of(v90m_t *m)
{
    v90m_restarts r;
    v90m_get_restarts(m, &r);
    return r.retrain_ours + r.retrain_far + r.reneg_ours + r.reneg_far;
}

/* ------------------------------------------------ 1. ranges and states */
static void ranges_states(void)
{
    v90m_cfg c;
    v90m_t *m;
    v90m_line_events le;
    lt_t t;
    uint32_t now;
    int err;
    printf("1. ranges and states\n");
    CHECK_EQ_I(v90m_line_gap(NULL, 0, 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(NULL, 1, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_hint(NULL, 0, 0), V90M_EINVAL);
    v90m_cfg_default(&c);
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    /* out of range: V90M_EINVAL before the state is looked at */
    CHECK_EQ_I(v90m_line_gap(m, 0, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_gap(m, 0, V90M_LINE_GAP_MAX + 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_gap(m, 8001, 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_gap(m, (uint32_t)-8001, 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(m, 0, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(m, V90M_LINE_SLIP_MAX + 1, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(m, -V90M_LINE_SLIP_MAX - 1, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(m, 1, 8001), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(m, 1, (uint32_t)-8001), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_hint(m, V90M_LINE_SLIP_MAX + 1, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_hint(m, -V90M_LINE_SLIP_MAX - 1, 0), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_hint(m, 0, 8001), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_hint(m, 0, (uint32_t)-40001), V90M_EINVAL);
    /* in range, no data mode: V90M_ESTATE, nothing counted */
    CHECK_EQ_I(v90m_line_gap(m, 0, V90M_LINE_GAP_MAX), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_gap(m, 8000, 1), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_gap(m, (uint32_t)-8000, 1), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_slip(m, V90M_LINE_SLIP_MAX, 8000), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_slip(m, -V90M_LINE_SLIP_MAX, (uint32_t)-8000), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_hint(m, 0, (uint32_t)-40000), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_hint(m, -V90M_LINE_SLIP_MAX, 8000), V90M_ESTATE);
    le = line_of(m);
    CHECK_EQ_I(le.gaps_host, 0); CHECK_EQ_I(le.slips_host, 0); CHECK_EQ_I(le.hints, 0);
    v90m_destroy(m);

    /* data mode: taken and counted; then a rate renegotiation, and the end */
    if (lt_init(&t, V90M_MOD_V34 | V90M_MOD_V22, V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34, 0)) { CHECK(0); return; }
    if (lt_to_data(&t) || !lt_run(&t, t.p.t_data + SEC)) { printf("  V.34: no data mode\n"); CHECK(0); cp_free(&t.p); return; }
    now = (uint32_t)t.p.k;
    CHECK_EQ_I(v90m_line_gap(t.p.a.m, now + 8000, 1), V90M_OK);
    CHECK_EQ_I(v90m_line_gap(t.p.a.m, now - 8000, V90M_LINE_GAP_MAX), V90M_OK);
    CHECK_EQ_I(v90m_line_gap(t.p.a.m, now + 8001, 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_slip(t.p.a.m, V90M_LINE_SLIP_MAX, now - 8000), V90M_OK);
    CHECK_EQ_I(v90m_line_slip(t.p.a.m, -1, now + 8000), V90M_OK);
    CHECK_EQ_I(v90m_line_slip(t.p.a.m, -1, now + 8001), V90M_EINVAL);
    CHECK_EQ_I(v90m_line_hint(t.p.a.m, 0, now - 40000), V90M_OK);
    CHECK_EQ_I(v90m_line_hint(t.p.a.m, -V90M_LINE_SLIP_MAX, now + 8000), V90M_OK);
    CHECK_EQ_I(v90m_line_hint(t.p.a.m, 0, now - 40001), V90M_EINVAL);
    le = line_of(t.p.a.m);
    CHECK_EQ_I(le.gaps_host, 2); CHECK_EQ_I(le.slips_host, 2); CHECK_EQ_I(le.hints, 2);
    le = line_of(t.p.b.m);
    CHECK_EQ_I(le.gaps_host, 0); CHECK_EQ_I(le.slips_host, 0); CHECK_EQ_I(le.hints, 0);
    /* a renegotiation of ours: no data moving, V90M_ESTATE until it does */
    CHECK_EQ_I(orig_renegotiate(v90m__orig(t.p.b.m), 0), 0);
    while (t.p.b.s.moving && lt_step(&t)) {}
    CHECK(!t.p.b.s.moving);
    now = (uint32_t)t.p.k;
    CHECK_EQ_I(v90m_line_slip(t.p.b.m, 1, now), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_gap(t.p.b.m, now, 1), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_hint(t.p.b.m, 1, now), V90M_ESTATE);
    while (!t.p.b.s.moving && lt_step(&t)) {}
    CHECK(t.p.b.s.moving);
    CHECK_EQ_I(v90m_line_hint(t.p.b.m, 1, (uint32_t)t.p.k), V90M_OK);
    /* the end */
    CHECK_EQ_I(v90m_cleardown(t.p.a.m), V90M_OK);
    while (lt_step(&t) && t.p.k < t.p.t_data + 20 * SEC) {}
    CHECK(t.p.a.s.end != V90M_END_NONE);
    now = (uint32_t)t.p.k;
    CHECK_EQ_I(v90m_line_slip(t.p.a.m, 1, now), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_gap(t.p.a.m, now, 1), V90M_ESTATE);
    CHECK_EQ_I(v90m_line_hint(t.p.a.m, 0, now), V90M_ESTATE);
    le = line_of(t.p.a.m);
    CHECK_EQ_I(le.gaps_host, 2); CHECK_EQ_I(le.slips_host, 2); CHECK_EQ_I(le.hints, 2);
    le = line_of(t.p.b.m);
    CHECK_EQ_I(le.hints, 1);
    /* v90m_reset: a new call, the counts from 0 */
    v90m_cfg_default(&c);
    CHECK_EQ_I(v90m_reset(t.p.a.m, &c), V90M_OK);
    le = line_of(t.p.a.m);
    CHECK_EQ_I(le.gaps_host, 0); CHECK_EQ_I(le.slips_host, 0); CHECK_EQ_I(le.hints, 0);
    cp_free(&t.p);
}

/* ------------------------------------------------ 2. gaps */
typedef struct { long errs, bits; unsigned restarts; long stops; int ended; uint32_t hash; int held; } gap_res;

enum { REP_NONE, REP_AT, REP_LATE80, REP_LATE400, REP_LIVE, REP_SPLIT, NREP };
static const char *const REP_NAME[] = { "not reported", "reported", "reported 80 late", "reported 400 late",
                                         "no gap; reported on live data",
                                         "reported as two frames, and a third 0.5 s on over live data" };

/* the caller hears 20 ms of comfort noise 3 s into data mode (or nothing,
 * REP_LIVE); the fill watch on or forced off; the report as rep says */
static gap_res gap_call(unsigned mods, v90m_conn conn, int auto_on, int rep)
{
    gap_res g;
    lt_t t;
    cp_ber_t b0, d;
    long at, n = 160;
    unsigned r0;
    long s0;
    memset(&g, 0, sizeof g);
    if (lt_init(&t, mods, mods, conn, 1) || lt_to_data(&t) || !lt_run(&t, t.p.t_data + 3 * SEC)) {
        g.ended = -1;
        return g;
    }
    at = t.p.k + 400;
    if (!auto_on) v90arx_fill_auto(&v90m__orig(t.p.b.m)->e.v90.rx, 0);
    if (rep != REP_LIVE) { t.jb.gap_at = at; t.jb.gap_n = n; }
    switch (rep) {
    case REP_AT: case REP_LIVE: CHECK_EQ_I(v90m_line_gap(t.p.b.m, (uint32_t)at, (uint32_t)n), V90M_OK); break;
    case REP_LATE80: CHECK_EQ_I(v90m_line_gap(t.p.b.m, (uint32_t)(at + 80), (uint32_t)n), V90M_OK); break;
    case REP_LATE400: CHECK_EQ_I(v90m_line_gap(t.p.b.m, (uint32_t)(at + 400), (uint32_t)n), V90M_OK); break;
    case REP_SPLIT:
        /* one span of the three (api/v90modem.c line_gap_add), the live
         * data between them in it */
        CHECK_EQ_I(v90m_line_gap(t.p.b.m, (uint32_t)at, (uint32_t)(n / 2)), V90M_OK);
        CHECK_EQ_I(v90m_line_gap(t.p.b.m, (uint32_t)(at + n / 2), (uint32_t)(n / 2)), V90M_OK);
        CHECK_EQ_I(v90m_line_gap(t.p.b.m, (uint32_t)(at + 4000), 80), V90M_OK);
        break;
    default: break;
    }
    b0 = cp_ber(&t.p.b);
    r0 = restarts_of(t.p.b.m);
    s0 = t.p.b.stops;
    while (t.p.k < at + 6 * SEC) {
        if (!lt_step(&t)) break;
        if (v90arx_fill(&v90m__orig(t.p.b.m)->e.v90.rx)) g.held++;
    }
    d = cp_ber_since(&t.p.b, b0);
    g.errs = d.errs + d.unlocked; g.bits = d.bits;
    g.restarts = restarts_of(t.p.b.m) - r0;
    g.stops = t.p.b.stops - s0;
    g.ended = t.p.b.s.end != V90M_END_NONE || t.p.a.s.end != V90M_END_NONE;
    g.hash = t.hash;
    cp_free(&t.p);
    return g;
}

static void gaps(void)
{
    static const struct { const char *name; unsigned mods; v90m_conn conn; } M[] = {
        { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90 },
        { "V.92", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V92 },
    };
    size_t i;
    int a, r;
    printf("2. gaps: 20 ms of comfort noise (-50 dBm0) heard by the caller, 6 s after it\n");
    for (i = 0; i < sizeof M / sizeof M[0]; i++) {
        gap_res g[2][NREP];
        for (a = 0; a < 2; a++)
            for (r = 0; r < NREP; r++) {
                g[a][r] = gap_call(M[i].mods, M[i].conn, a, r);
                printf("  %s, fill watch %s, %s: held %d samples; restarts %u, stops %ld, ended %d; %ld of %ld bits wrong\n",
                       M[i].name, a ? "on" : "forced off", REP_NAME[r], g[a][r].held, g[a][r].restarts, g[a][r].stops,
                       g[a][r].ended, g[a][r].errs, g[a][r].bits);
                CHECK(g[a][r].ended == 0);
            }
        for (a = 0; a < 2; a++) {
            /* reported: held, nothing restarted, the data on */
            CHECK(g[a][REP_AT].held > 0);
            CHECK_EQ_I(g[a][REP_AT].restarts, 0);
            CHECK_EQ_I(g[a][REP_AT].stops, 0);
            /* no worse than not reported, however wrong the position */
            CHECK(g[a][REP_AT].errs <= g[a][REP_NONE].errs);
            CHECK(g[a][REP_LATE80].restarts <= g[a][REP_NONE].restarts);
            CHECK(g[a][REP_LATE80].errs <= g[a][REP_NONE].errs || g[a][REP_LATE80].restarts == 0);
            /* a report clear of the fill (its span and tail past) changes
             * nothing: the same call as without it */
            CHECK_EQ_I(g[a][REP_LATE400].hash, g[a][REP_NONE].hash);
            /* on live data: nothing held, nothing lost */
            CHECK_EQ_I(g[a][REP_LIVE].held, 0);
            CHECK_EQ_I(g[a][REP_LIVE].restarts, 0);
            CHECK_EQ_I(g[a][REP_LIVE].errs, 0);
            /* reported in pieces, with live data inside the span: the same
             * call as reported whole */
            CHECK_EQ_I(g[a][REP_SPLIT].hash, g[a][REP_AT].hash);
        }
        /* with the watch at work the report adds nothing to a fill it finds
         * itself (comfort noise 30 dB or more under the data); with it off,
         * the report holds just what the watch would have, sample for sample */
        CHECK_EQ_I(g[1][REP_AT].errs, g[1][REP_NONE].errs);
        CHECK_EQ_I(g[0][REP_AT].held, g[1][REP_NONE].held);
        CHECK_EQ_I(g[0][REP_AT].hash, g[1][REP_NONE].hash);
    }
}

/* ------------------------------------------------ 3. slips */
static const int SLIP[] = { 1, -1, 40, -40, 160, -160, 240, -240, 480, -480 };
#define NSLIP 10
#define SLIP_SP (15 * SEC)          /* past a retrain's 7 to 11 s */

typedef struct {
    uint32_t hash;
    cp_ber_t ba, bb;
    unsigned ra, rb;
    int end_a, end_b;
    long n_slips;                   /* slips made before the end */
    long reported;                  /* slip reports taken (V90M_OK) */
    unsigned false_rst;             /* restarts from the false reports to the first slip */
    long errs[NSLIP], bits[NSLIP];  /* at the hearing end, from each slip to the next */
    unsigned rst[NSLIP];            /* its restarts in the same */
    long stops[NSLIP];
    int up[NSLIP];                  /* the call still up at the next */
    int rx_bps;
    v90m_line_events le;
} slip_res;

static int slip_call(const char *name, unsigned ma, unsigned mb, v90m_conn conn, int hear_b, int report, slip_res *o)
{
    lt_t t;
    cp_end_t *h;
    long t0;
    int i, up = 1;
    unsigned rf0;
    memset(o, 0, sizeof *o);
    if (lt_init(&t, ma, mb, conn, hear_b)) return -1;
    if (lt_to_data(&t) || !lt_run(&t, t.p.t_data + 3 * SEC)) { printf("  %s: no data mode\n", name); cp_free(&t.p); return -1; }
    h = hearer(&t);
    o->rx_bps = h->s.rx_bps;
    if (report) {
        /* nothing happened at any of these */
        uint32_t now = (uint32_t)t.p.k;
        CHECK_EQ_I(v90m_line_slip(h->m, 160, now), V90M_OK);
        CHECK_EQ_I(v90m_line_slip(h->m, -480, now + 100), V90M_OK);
        CHECK_EQ_I(v90m_line_hint(h->m, 0, now), V90M_OK);
        CHECK_EQ_I(v90m_line_hint(h->m, 40, now - 24000), V90M_OK);
        CHECK_EQ_I(v90m_line_gap(h->m, now + 200, 160), V90M_OK);
    }
    t0 = t.p.k + 2 * SEC;
    rf0 = restarts_of(h->m);
    for (i = 0; i < NSLIP && up; i++) {
        long at = t0 + i * SLIP_SP;
        cp_ber_t b0, d;
        unsigned r0;
        long s0;
        up = lt_run(&t, at);
        if (!up) break;
        if (i == 0) o->false_rst = restarts_of(h->m) - rf0;
        /* the slip before sample `at`; reported before it is given (+) or
         * once its frame has gone by (-): the same either way */
        if (SLIP[i] > 0) t.jb.ins_left = SLIP[i];
        else if (jb_drop(&t.jb, -SLIP[i])) { CHECK(0); break; }
        if (report && SLIP[i] > 0) {
            /* (V90M_ESTATE: still in the retrain the last one brought) */
            int e = v90m_line_slip(h->m, SLIP[i], (uint32_t)at);
            CHECK(e == (h->s.moving ? V90M_OK : V90M_ESTATE));
            if (e == V90M_OK) o->reported++;
        }
        b0 = cp_ber(h); r0 = restarts_of(h->m); s0 = h->stops;
        o->n_slips++;
        up = lt_run(&t, at + (SLIP[i] < 0 ? 480 : 0));
        if (up && report && SLIP[i] < 0) {
            /* 60 ms late: the receiver may have stopped the data for it by
             * then (V90M_ESTATE, nothing done) */
            int e = v90m_line_slip(h->m, SLIP[i], (uint32_t)at);
            CHECK(e == (h->s.moving ? V90M_OK : V90M_ESTATE));
            if (e == V90M_OK) o->reported++;
        }
        if (up) up = lt_run(&t, at + SLIP_SP);
        d = cp_ber_since(h, b0);
        o->errs[i] = d.errs + d.unlocked; o->bits[i] = d.bits;
        o->rst[i] = restarts_of(h->m) - r0;
        o->stops[i] = h->stops - s0;
        o->up[i] = up;
    }
    o->hash = t.hash;
    o->ba = cp_ber(&t.p.a); o->bb = cp_ber(&t.p.b);
    o->ra = restarts_of(t.p.a.m); o->rb = restarts_of(t.p.b.m);
    o->end_a = t.p.a.s.end; o->end_b = t.p.b.s.end;
    o->le = line_of(h->m);
    cp_free(&t.p);
    return 0;
}

static void slips(void)
{
    /* hook: the receiver hearing acts on a report (0.8.0 follow-up: V.34's
     * either way, V.90's V.34 upstream); elsewhere the report is counted
     * and the call is the call without it, sample for sample. 2: the data
     * in HDLC */
    static const struct { const char *name; unsigned ma, mb; v90m_conn conn; int hear_b, hook; } M[] = {
        { "V.22bis, answerer hearing", V90M_MOD_V22, V90M_MOD_V22, V90M_CONN_V22BIS, 0, 0 },
        { "V.32bis, answerer hearing", V90M_MOD_V32BIS, V90M_MOD_V32BIS, V90M_CONN_V32BIS, 0, 0 },
        { "V.34, answerer hearing", V90M_MOD_V34 | V90M_MOD_V22, V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34, 0, 1 },
        { "V.34 at 3200, answerer hearing", V90M_MOD_V34 | V90M_MOD_V22 | V90M_OPT_V34_NO_3429,
          V90M_MOD_V34 | V90M_MOD_V22 | V90M_OPT_V34_NO_3429, V90M_CONN_V34, 0, 1 },
        { "V.34, caller hearing", V90M_MOD_V34 | V90M_MOD_V22, V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34, 1, 1 },
        { "V.34 at 3200, caller hearing", V90M_MOD_V34 | V90M_MOD_V22 | V90M_OPT_V34_NO_3429,
          V90M_MOD_V34 | V90M_MOD_V22 | V90M_OPT_V34_NO_3429, V90M_CONN_V34, 1, 1 },
        { "V.90, answerer hearing", V90M_MOD_V90 | V90M_MOD_V34, V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, 0, 1 },
        { "V.92, answerer hearing", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34,
          V90M_CONN_V92, 0, 2 },
        { "V.92, answerer hearing, random bits", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34,
          V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V92, 0, 1 },
        { "x2, answerer hearing", V90M_MOD_V34 | V90M_MOD_X2, V90M_MOD_V34 | V90M_MOD_X2, V90M_CONN_X2, 0, 0 },
        { "K56flex, answerer hearing", V90M_MOD_V34 | V90M_MOD_K56, V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_K56,
          V90M_CONN_K56FLEX, 0, 0 },
        { "V.90, caller hearing", V90M_MOD_V90 | V90M_MOD_V34, V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, 1, 1 },
        { "V.92, caller hearing", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34,
          V90M_CONN_V92, 1, 1 },
    };
    size_t i;
    long tot_r = 0, tot_u = 0;
    int k;
    printf("3. slips: +-1, +-40, +-160, +-240, +-480 samples 15 s apart, each reported; false reports before them\n");
    for (i = 0; i < sizeof M / sizeof M[0]; i++) {
        slip_res u, r;
        int blind = M[i].conn == V90M_CONN_V92 && !M[i].hear_b && M[i].hook == 1;
        cp_hdlc = M[i].hook == 2;
        if (slip_call(M[i].name, M[i].ma, M[i].mb, M[i].conn, M[i].hear_b, 0, &u)
            || slip_call(M[i].name, M[i].ma, M[i].mb, M[i].conn, M[i].hear_b, 1, &r)) { CHECK(0); continue; }
        printf("  %s (%d bit/s received):\n", M[i].name, u.rx_bps);
        for (k = 0; k < r.n_slips; k++) {
            int pcm_row = M[i].hear_b && (M[i].conn == V90M_CONN_V90 || M[i].conn == V90M_CONN_V92);
            long slip_bits = (long)u.rx_bps * abs(SLIP[k]) / 8000 + 1;
            int bar = r.up[k] && r.stops[k] == 0 && r.errs[k] <= slip_bits;
            printf("    %+4d: %ld of %ld bits wrong (the slip's: %ld), restarts %u, stops %ld, %s; %s\n", SLIP[k], r.errs[k],
                   r.bits[k], slip_bits, r.rst[k], r.stops[k], r.up[k] ? "up" : "ENDED",
                   bar ? "within the slip" : pcm_row ? (SLIP[k] < 0 ? "beyond the slip's bits (60 ms out of step before the report)" : "beyond the slip's bits")
                                       : "beyond the slip (no in-place re-alignment: E9, E10)");
            if (M[i].hook && k < u.n_slips)
                printf("          unreported: %ld wrong, restarts %u, stops %ld, %s\n", u.errs[k], u.rst[k], u.stops[k],
                       u.up[k] ? "up" : "ENDED");
        }
        if (M[i].hook) {
            /* the slips reported: no more restarts than unreported, up
             * wherever it was up, and in all fewer bits wrong: at most 80 %
             * of unreported's in the row, 60 % over every row (a slip
             * the receiver rides out partly, or one the frame watch
             * catches, can cost less unreported than a reported one's
             * RESYNC_SLIP_HOST_MS wait); the false reports before them cost a
             * renegotiation at most */
            long sr = 0, su = 0;
            CHECK(r.false_rst <= 1);
            CHECK(r.n_slips >= u.n_slips);
            for (k = 0; k < u.n_slips; k++) {
                sr += r.errs[k]; su += u.errs[k];
                CHECK(r.rst[k] <= u.rst[k]);
                CHECK(r.up[k] >= u.up[k]);
            }
            printf("      false reports: restarts %u; bits wrong reported %ld, unreported %ld\n", r.false_rst, sr, su);
            /* a slip can leave V.92's PCM upstream a part of a data frame
             * out, points and moduli as valid as before: only the bits
             * tell, by runs of ones HDLC never has. Random bits have none to
             * miss, and the call goes on garbled, reported or not */
            if (blind) { CHECK(su > r.bits[4]); CHECK(u.up[4]); CHECK_EQ_I(u.rst[4], 0); continue; }
            CHECK(sr * 5 <= su * 4);
            /* the PCM downstream (0.9.0, line E11): every slip, all ten,
             * in place: no restart, no stop, an insertion (reported before
             * it) within its own bits, a drop (60 ms late) within 125 ms
             * more; the false reports undone or standing, no restart */
            if (M[i].hear_b && (M[i].conn == V90M_CONN_V90 || M[i].conn == V90M_CONN_V92)) {
                CHECK_EQ_I(r.false_rst, 0);
                CHECK_EQ_I(r.n_slips, NSLIP);
                for (k = 0; k < r.n_slips; k++) {
                    long slip_bits = (long)u.rx_bps * abs(SLIP[k]) / 8000 + 1;
                    CHECK(r.up[k]); CHECK_EQ_I(r.rst[k], 0); CHECK_EQ_I(r.stops[k], 0);
                    CHECK(r.errs[k] <= slip_bits + (SLIP[k] < 0 ? (long)u.rx_bps * (480 + SEC / 8) / 8000 : 0));
                }
            }
            tot_r += sr; tot_u += su;
        } else {
            /* the call with the reports is the call without them */
            CHECK_EQ_I(r.hash, u.hash);
            CHECK_EQ_I(r.n_slips, u.n_slips);
            CHECK_EQ_I(r.ba.bits, u.ba.bits); CHECK_EQ_I(r.ba.errs, u.ba.errs);
            CHECK_EQ_I(r.bb.bits, u.bb.bits); CHECK_EQ_I(r.bb.errs, u.bb.errs);
            CHECK_EQ_I(r.ra, u.ra); CHECK_EQ_I(r.rb, u.rb);
            CHECK_EQ_I(r.end_a, u.end_a); CHECK_EQ_I(r.end_b, u.end_b);
        }
        /* K56flex: a one-sample slip leaves its upstream receiver out of
         * lock, unseen by the frame watch; its deaf watch ends the call
         * (K56D_ERR_DEAF, 0.8.0 follow-up), not 120 s of garbled data */
        if (M[i].conn == V90M_CONN_K56FLEX) {
            CHECK(!u.up[0]); CHECK_EQ_I(u.end_a, V90M_END_LOST);
            CHECK(u.errs[0] <= (long)u.rx_bps * 6);
        }
        /* and counted: the false ones, then each slip made */
        CHECK_EQ_I(r.le.slips_host, 2 + r.reported);
        CHECK(r.reported >= 1);
        CHECK_EQ_I(r.le.hints, 2);
        CHECK_EQ_I(r.le.gaps_host, 1);
        CHECK_EQ_I(u.le.slips_host, 0);
    }
    cp_hdlc = 0;
    printf("  the rows that act on reports: bits wrong reported %ld, unreported %ld\n", tot_r, tot_u);
    CHECK(tot_r * 5 <= tot_u * 3);
}

/* ------------------------------------------------ 4. report spam */
/* A host reporting a slip (and alignment lost) every 100 ms whatever
 * happens, for 60 s, the answerer hearing: on a clean line; with real
 * slips of +-40 every 6 s; with noise bursts (RMS 250, some 26 dB under
 * the signal) of 250 ms every 2.5 s and of 100 ms every 3 s, no slip.
 * Each against the same call unreported. Clean: at most one
 * renegotiation. Otherwise no more than one restart more than unreported,
 * and the rate at the end within a step (2400 bit/s) of unreported's:
 * reports never make a resync the receiver's own runs do not call for,
 * and never hold up a drop the line calls for (0.8.0 follow-up review) */
typedef struct { unsigned rst; int ended, rx_end; long n_rep, errs, bits, len; /* len: samples it lasted */ } spam_res;
enum { SP_CLEAN, SP_SLIPS, SP_B250, SP_B100, NSP };
static const char *const SP_NAME[] = { "clean line", "+-40 every 6 s", "250 ms bursts every 2.5 s",
                                         "100 ms bursts every 3 s" };
/* draw 0: the clean bearer, a slip every 6 s, the first at 2 s. Above 0: line
 * noise of RMS 4 both ways from a seed of its own, the first slip 0 to 5.5 s
 * later and the time between slips 5.5 to 6.6 s */
static void spam_call(unsigned mods, v90m_conn conn, int hear_b, int what, int report, int draw, spam_res *o)
{
    lt_t t;
    long t0, next_rep, next_slip, period = 6 * SEC, first = 2 * SEC;
    int sign = 1;
    unsigned r0;
    cp_end_t *h;
    cp_ber_t b0, d;
    memset(o, 0, sizeof *o);
    if (lt_init(&t, mods, mods, conn, hear_b)) { o->ended = -1; return; }
    if (draw) {
        t.p.line.c.noise_a = t.p.line.c.noise_b = 4;
        rng_seed(&t.p.line.rng, 1000u + (uint32_t)draw);
        first += (draw * 5 % 12) * (SEC / 2);
        period = 11 * SEC / 2 + (draw - 1) * (SEC / 10);
    }
    if (lt_to_data(&t) || !lt_run(&t, t.p.t_data + 3 * SEC)) { o->ended = -1; return; }
    h = hearer(&t);
    b0 = cp_ber(h);
    r0 = restarts_of(h->m);
    t0 = t.p.k; next_rep = t0; next_slip = t0 + first;
    while (t.p.k < t0 + 60 * SEC) {
        long ph = t.p.k - t0 - 2 * SEC;
        if (report && t.p.k >= next_rep) {
            uint32_t now = (uint32_t)t.p.k;
            if (v90m_line_slip(h->m, (o->n_rep & 1) ? -480 : 1, now) == V90M_OK) o->n_rep++;
            (void)v90m_line_hint(h->m, 0, now);
            next_rep += SEC / 10;
        }
        if (what == SP_SLIPS && t.p.k >= next_slip) {
            if (sign > 0) t.jb.ins_left = 40; else if (jb_drop(&t.jb, 40)) CHECK(0);
            sign = -sign; next_slip += period;
        }
        if (what == SP_B250) t.p.line.c.noise_a = ph >= 0 && ph % (SEC * 5 / 2) < SEC / 4 ? 250 : 0;
        if (what == SP_B100) t.p.line.c.noise_a = ph >= 0 && ph % (3 * SEC) < SEC / 10 ? 250 : 0;
        if (!lt_step(&t)) { o->ended = 1; break; }
    }
    o->rst = restarts_of(h->m) - r0;
    o->len = t.p.k - t0;
    d = cp_ber_since(h, b0);
    o->errs = d.errs + d.unlocked; o->bits = d.bits;
    o->rx_end = h->s.rx_bps;
    cp_free(&t.p);
}

static void spam(void)
{
    /* hear_b: the caller hearing (the PCM downstream, 0.9.0): on a clean
     * line and with the real slips, the bits its hold and undoing of each
     * report taken cost (at most V90ARX_SLIP_TOKENS, then one every 5 s) */
    static const struct { const char *name; unsigned mods; v90m_conn conn; int hear_b; } M[] = {
        { "V.34", V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34, 0 },
        { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, 0 },
        { "V.90 caller hearing", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, 1 },
        { "V.92 caller hearing", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V92, 1 },
    };
    size_t i;
    int w;
    printf("4. report spam: a slip report and a hint every 100 ms for 60 s, the answerer hearing (and the caller)\n");
    for (i = 0; i < sizeof M / sizeof M[0]; i++)
        for (w = 0; w < (M[i].hear_b ? SP_B250 : NSP); w++) {
            spam_res s, u;
            spam_call(M[i].mods, M[i].conn, M[i].hear_b, w, 1, 0, &s);
            spam_call(M[i].mods, M[i].conn, M[i].hear_b, w, 0, 0, &u);
            printf("  %s %s: %ld reports taken, restarts %u (unreported %u), %s, %d bit/s at the end (unreported %d)",
                   M[i].name, SP_NAME[w], s.n_rep, s.rst, u.rst, s.ended ? "ENDED" : "up", s.rx_end, u.rx_end);
            if (M[i].hear_b) printf("; %ld of %ld bits wrong (unreported %ld of %ld)", s.errs, s.bits, u.errs, u.bits);
            printf("\n");
            if (M[i].conn == V90M_CONN_V92 && w == SP_SLIPS) continue;     /* many calls, below */
            CHECK_EQ_I(s.ended, u.ended);
            if (w == SP_CLEAN) CHECK(s.rst <= 1);
            CHECK(s.rst <= u.rst + 1);
            CHECK(s.rx_end >= u.rx_end - 2400 && s.rx_end <= u.rx_end + 2400);
            if (!M[i].hear_b || w == SP_CLEAN) CHECK(s.n_rep >= 400);
            /* the caller: no restart for the reports, and 2 % of the bits at most */
            if (M[i].hear_b) { CHECK(s.rst <= u.rst); if (w == SP_CLEAN) CHECK(s.errs * 50 <= s.bits); }
        }
    /* The V.92 caller with a slip every 6 s: a retrain takes longer than
     * that, so each one is hit, and which of them succeeds hangs on where in
     * it the slip falls. Nearly every such call comes to its limit of
     * retrains within the 60 s, reported or not. Twelve calls with noise and
     * slips of their own, each with the reports and without: the reports may
     * not shorten them on average by more than twice the standard error of
     * that average (and 1 s, should all twelve pairs be alike). */
    for (i = 0; i < sizeof M / sizeof M[0]; i++) if (M[i].conn == V90M_CONN_V92) {
        enum { NC = 12 };
        int k, r, ended[2] = { 0, 0 };
        double sum[2] = { 0, 0 }, dd = 0, mean, var;
        for (k = 0; k < NC; k++) {
            double len[2];
            for (r = 0; r < 2; r++) {
                spam_res o;
                spam_call(M[i].mods, M[i].conn, 1, SP_SLIPS, r, k + 1, &o);
                len[r] = (double)o.len / SEC;
                ended[r] += o.ended != 0; sum[r] += len[r];
            }
            dd += (len[1] - len[0]) * (len[1] - len[0]);
        }
        mean = (sum[1] - sum[0]) / NC;
        var = (dd / NC - mean * mean) / (NC - 1);
        printf("  %s with slips every 5.5 to 6.6 s, %d calls: %d ended (unreported %d), %.1f s on average (%.1f s), difference %.1f s, standard error %.1f s\n",
               M[i].name, NC, ended[1], ended[0], sum[1] / NC, sum[0] / NC, mean, sqrt(var));
        CHECK(mean >= -1 - 2 * sqrt(var));
    }
}

/* ------------------------------------------------ 5. the PCM downstream's slips in place */
/* Line E11 (0.9.0): the V.90 and V.92 caller hearing slips, each reported
 * (v90m_line_slip), the slip played by the test's jitter buffer in front of
 * the caller: on the clean bearer (the caller a softmodem on the PCM
 * stream), through mu-law and A-law, and behind sim/dschan (2 km of loop,
 * noise at -65 dBm0, the hybrid's echo at -16 dB, all ahead of the host's
 * buffer: the echo moves with a slip as the rest does) with a 3 dB pad and
 * with a robbed bit. Rows:
 *   a. +1, -1, +40, -40, +160 15 s apart, round again, 9 of them (120 s
 *      from the first to the last), each reported as section 3 reports
 *      them: an insertion before its samples are given, a drop 60 ms after;
 *   b. +1, -1, +40, -40, +160, -160, +480, -480, each reported at its place
 *      (a drop before the samples after it are given);
 *   c. +1, -1, +40, -40, +480, -480 each reported 20, 60 and 100 ms after
 *      (an insertion's report after its samples: the +480 20 ms late still
 *      under way, the others over);
 *   d. two drops of one sample, each reported 60 ms late, the second just
 *      after the first's hold, at five distances (500 to 980 samples on
 *      from the first report): its report finds the snapshots of before the
 *      first slip, never one taken out of step after it (v90arx_slip sets
 *      both at a restore);
 *   e. reports of slips that did not happen: -480 (a multiple of 6: no
 *      check can see it, so it stands: no zeros, but the canceller's
 *      reference moved by 480, so on a line with echo behind the loop it
 *      costs as a slip would), +6, +1 and -1; on the clean bearer and
 *      behind the 2 km loop with its echo; and the canceller back where
 *      it was after a false drop undone: from delay 0 a false -1, from
 *      20 a false -40 (the move clamped at 0, the undo exact);
 *   f. a slip next to a bearer's fill: +40, then 20 ms of comfort noise
 *      (reported) 50 ms on; 20 ms of comfort noise, then -40 50 ms after it.
 * Each slip: the call up, no restart, the data never stopped, its wrong
 * bits within the bound: an insertion at its place, none but the slip's
 * own (the plan's bar: the bits of the samples moved; left out exactly,
 * none); anything else those of 125 ms after the report (the samples
 * decided out of step before it, which the receiver cannot have back, the
 * decisions made again, the descrambler's and the checker's resync) plus
 * the report's lateness. Behind the loop a drop, reported or not, still
 * runs the decision feedback away (docs/limits.md): one retrain, the call
 * up, the data on again 15 s on; so does V.92 at 53333 at some places
 * of a call when the report is 60 ms or more late (rows c2, c3, d; an
 * insertion 5 s into data mode, among others: docs/limits.md). The far
 * end's bits: none wrong
 * on the clean bearer, our transmitter taking nothing of a slip (V.92's PCM
 * upstream runs on this receiver's clock). On the clean bearer row a
 * unreported: the receiver retrains on each slip and the call ends at the
 * fourth, as before (printed). */
typedef struct { const char *name; int law, dsch, rbs; double pad; } line5_t;
static const line5_t L5[] = {
    { "clean bearer", -1, 0, 0, 0 },
    { "mu-law", 0, 0, 0, 0 },
    { "A-law", 1, 0, 0, 0 },
    { "2 km, 3 dB pad", 0, 1, 0, 3 },
    { "2 km, robbed bit", 0, 1, 1, 0 },
};
static const struct { const char *name; unsigned mods; v90m_conn conn; } M5[] = {
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90 },
    { "V.92", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V92 },
};
enum { EV_SLIP, EV_FALSE, EV_GAP };
typedef struct { int what, delta; long late; long dt; } ev5_t;   /* dt: samples after the event before */

static int s5_start(lt_t *t, int mi, const line5_t *L)
{
    dschan_cfg dc;
    memset(&dc, 0, sizeof dc);
    dc.loop_km = 2; dc.level_db = -6; dc.noise_dbm0 = -65; dc.echo_db = -16; dc.phase = 0.3; dc.seed = 7;
    dc.pad_db = L->pad; dc.rbs = L->rbs;
    if (lt_init_line(t, M5[mi].mods, M5[mi].mods, M5[mi].conn, 1, L->law, L->dsch ? &dc : NULL) || lt_to_data(t)
        || !lt_run(t, t->p.t_data + 3 * SEC)) {
        printf("  %s, %s: no data mode\n", M5[mi].name, L->name);
        CHECK(0);
        cp_free(&t->p);
        return -1;
    }
    return 0;
}

/* one row: the events in turn, each dt after the one before (the first 2 s
 * into data mode); the slips' costs measured from each to the next */
static void s5_row(int mi, const line5_t *L, const char *row, const ev5_t *ev, int nev, int report, int lax)
{
    lt_t t;
    cp_end_t *h;
    cp_ber_t a0, da;
    long at_k, rx, worst = 0;
    int i, up = 1, n = 0;
    if (s5_start(&t, mi, L)) return;
    h = &t.p.b;
    rx = h->s.rx_bps;
    printf("  %s, %s, %s (%ld bit/s received)%s:\n", M5[mi].name, L->name, row, rx, report ? "" : ", unreported");
    at_k = t.p.k + 2 * SEC;
    a0 = cp_ber(&t.p.a);
    for (i = 0; i < nev && up; i++) {
        const ev5_t *v = &ev[i];
        long at, bound, e, next = at_k + v->dt, s0, stop_k;
        cp_ber_t b0, d;
        unsigned r0;
        int s = v->delta;
        up = lt_run(&t, at_k);
        if (!up) break;
        at = hk(&t);                    /* the event before the caller's next sample */
        b0 = cp_ber(h); r0 = restarts_of(h->m); s0 = h->stops;
        if (v->what == EV_GAP) {
            t.jb.gap_at = at; t.jb.gap_n = 160;
            CHECK_EQ_I(v90m_line_gap(h->m, (uint32_t)at, 160), V90M_OK);
        } else if (v->what == EV_SLIP) {
            if (s > 0) t.jb.ins_left = s;
            else if (jb_drop(&t.jb, -s)) { CHECK(0); break; }
        }
        if (v->what != EV_GAP && report && v->late == 0) CHECK_EQ_I(v90m_line_slip(h->m, s, (uint32_t)at), V90M_OK);
        if (v->what != EV_GAP && report && v->late > 0) {
            up = lt_run(&t, at_k + v->late);
            if (up) CHECK_EQ_I(v90m_line_slip(h->m, s, (uint32_t)at), V90M_OK);
        }
        stop_k = i + 1 < nev ? next : at_k + 15 * SEC;
        if (up) up = lt_run(&t, stop_k);
        d = cp_ber_since(h, b0);
        e = d.errs + d.unlocked;
        if (v->what == EV_SLIP && s > 0 && v->late == 0) bound = rx * s / 8000 + 1;
        else bound = rx * (v->late + SEC / 8) / 8000;
        if (v->what == EV_SLIP) n++;
        printf("    %-5s %+4d%s: %ld of %ld bits wrong (bound %ld), restarts %u, stops %ld, %s\n",
               v->what == EV_GAP ? "fill" : v->what == EV_FALSE ? "false" : "slip", v->what == EV_GAP ? 160 : s,
               v->late ? (v->late == 160 ? " 20 ms late" : v->late == 480 ? " 60 ms late" : " 100 ms late") : "",
               e, d.bits, bound, restarts_of(h->m) - r0, h->stops - s0, up ? "up" : "ENDED");
        if (report) {
            /* behind the loop a drop (or a false report, which moves the
             * stream as one) runs the feedback away (docs/limits.md); V.92
             * reported 60 ms or more late at some places (rows c2, c3, lax):
             * at most one retrain, the call up, the data on again */
            int strict = !lax && (!L->dsch || (v->what == EV_SLIP && s > 0));
            CHECK(up);
            if (strict) { CHECK_EQ_I(restarts_of(h->m) - r0, 0); CHECK_EQ_I(h->stops - s0, 0); CHECK(e <= bound); }
            else { CHECK(restarts_of(h->m) - r0 <= 1); CHECK(h->s.moving); }
        }
        if (e > worst) worst = e;
        at_k = next;
    }
    da = cp_ber_since(&t.p.a, a0);
    printf("    %d slips, %s; the far end: %ld of %ld bits wrong\n", n, up ? "up" : "ENDED", da.errs + da.unlocked, da.bits);
    if (report) { CHECK(up); if (!L->dsch && !lax) CHECK_EQ_I(da.errs + da.unlocked, 0); }
    cp_free(&t.p);
}

/* row d: two late reports, the second slip just after the first's hold */
/* (V.92 at 53333, lax: one retrain allowed, a report then refused while it
 * lasts; its late reports' limit, docs/limits.md) */
static void s5_two_late(int mi, int lax)
{
    static const long OFF[] = { 500, 620, 740, 860, 980 };
    lt_t t;
    cp_end_t *h;
    size_t j;
    int up = 1;
    if (s5_start(&t, mi, &L5[0])) return;
    h = &t.p.b;
    printf("  %s, clean bearer, d (%d bit/s received): -1, then -1 after the first report, each 60 ms late:\n",
           M5[mi].name, h->s.rx_bps);
    for (j = 0; j < sizeof OFF / sizeof OFF[0] && up; j++) {
        long t0 = t.p.k + 2 * SEC, t1, t2, at1, at2, e;
        cp_ber_t b0, d;
        unsigned r0;
        long s0;
        up = lt_run(&t, t0);
        if (!up) break;
        at1 = hk(&t); t.jb.ins_left = 2;           /* to drop from: reported at its place */
        { int rc = v90m_line_slip(h->m, 2, (uint32_t)at1); CHECK(rc == V90M_OK || (lax && rc == V90M_ESTATE)); }
        up = lt_run(&t, t0 + 5 * SEC);
        if (!up) break;
        b0 = cp_ber(h); r0 = restarts_of(h->m); s0 = h->stops;
        t1 = t.p.k; at1 = hk(&t);
        if (jb_drop(&t.jb, 1)) { CHECK(0); break; }
        up = lt_run(&t, t1 + 480);
        if (up) { int rc = v90m_line_slip(h->m, -1, (uint32_t)at1); CHECK(rc == V90M_OK || (lax && rc == V90M_ESTATE)); }
        t2 = t1 + 480 + OFF[j];
        if (up) up = lt_run(&t, t2);
        at2 = hk(&t);
        if (up && jb_drop(&t.jb, 1)) { CHECK(0); break; }
        if (up) up = lt_run(&t, t2 + 480);
        if (up) { int rc = v90m_line_slip(h->m, -1, (uint32_t)at2); CHECK(rc == V90M_OK || (lax && rc == V90M_ESTATE)); }
        if (up) up = lt_run(&t, t2 + 5 * SEC);
        d = cp_ber_since(h, b0);
        e = d.errs + d.unlocked;
        printf("    the second %4ld after the first report: %ld of %ld bits wrong, restarts %u, stops %ld, %s\n", OFF[j], e, d.bits,
               restarts_of(h->m) - r0, h->stops - s0, up ? "up" : "ENDED");
        CHECK(up);
        if (lax) { CHECK(restarts_of(h->m) - r0 <= 1); continue; }
        CHECK_EQ_I(restarts_of(h->m) - r0, 0); CHECK_EQ_I(h->stops - s0, 0);
        CHECK(e <= (long)h->s.rx_bps * 2 * (480 + SEC / 8) / 8000);
    }
    cp_free(&t.p);
}

/* row e's canceller: from delay d0 a false drop, undone: the delay back */
static void s5_ec_undo(int mi)
{
    static const int D0[] = { 0, 20 }, FD[] = { -1, -40 };
    int j;
    for (j = 0; j < 2; j++) {
        lt_t t;
        cp_end_t *h;
        orig_t *o;
        int moved = -1;
        long t0;
        if (s5_start(&t, mi, &L5[0])) return;
        h = &t.p.b;
        o = v90m__orig(h->m);
        lt_run(&t, t.p.k + SEC);
        t0 = t.p.k;
        o->e.v90.ecd.delay = D0[j];
        CHECK_EQ_I(v90m_line_slip(h->m, FD[j], (uint32_t)hk(&t)), V90M_OK);
        while (t.p.k < t0 + SEC / 2 && lt_step(&t)) if (moved < 0 && o->e.v90.rx.slip_owed == 0 && o->e.v90.rx.ec_move == 0) moved = o->e.v90.ecd.delay;
        lt_run(&t, t0 + 2 * SEC);
        printf("  %s, clean bearer, e: the canceller's delay %d, a false %+d: moved to %d, %d after its undo, %s\n", M5[mi].name,
               D0[j], FD[j], moved, o->e.v90.ecd.delay, h->s.moving ? "data on" : "data stopped");
        CHECK_EQ_I(o->e.v90.ecd.delay, D0[j]);
        CHECK(h->s.moving);
        cp_free(&t.p);
    }
}

static void pcm_slips(void)
{
    static const int SA[] = { 1, -1, 40, -40, 160 }, SB[] = { 1, -1, 40, -40, 160, -160, 480, -480 },
                     SC[] = { 1, -1, 40, -40, 480, -480 };
    static const long LC[] = { 160, 480, 800 };
    ev5_t ev[12];
    size_t mi, li;
    int i, k;
    printf("5. the PCM downstream's slips in place, reported (0.9.0, line E11)\n");
    for (mi = 0; mi < sizeof M5 / sizeof M5[0]; mi++) {
        /* a: insertions at their place, drops 60 ms late, 9 over 120 s */
        for (i = 0; i < 9; i++) { ev[i].what = EV_SLIP; ev[i].delta = SA[i % 5]; ev[i].late = SA[i % 5] < 0 ? 480 : 0; ev[i].dt = 15 * SEC; }
        for (li = 0; li < sizeof L5 / sizeof L5[0]; li++) s5_row((int)mi, &L5[li], "a", ev, 9, 1, 0);
        s5_row((int)mi, &L5[0], "a", ev, 9, 0, 0);
        /* b: each at its place */
        for (i = 0; i < 8; i++) { ev[i].what = EV_SLIP; ev[i].delta = SB[i]; ev[i].late = 0; ev[i].dt = 15 * SEC; }
        for (li = 0; li < sizeof L5 / sizeof L5[0]; li++) if (li == 0 || L5[li].dsch) s5_row((int)mi, &L5[li], "b", ev, 8, 1, 0);
        /* c: each 20, 60, 100 ms late */
        for (k = 0; k < 3; k++) {
            char nm[8];
            for (i = 0; i < 6; i++) { ev[i].what = EV_SLIP; ev[i].delta = SC[i]; ev[i].late = LC[k]; ev[i].dt = 15 * SEC; }
            snprintf(nm, sizeof nm, "c%d", k + 1);
            s5_row((int)mi, &L5[0], nm, ev, 6, 1, mi == 1 && LC[k] >= 480);
        }
        /* d: two late reports, the second after the first's hold */
        s5_two_late((int)mi, mi == 1);
        /* e: false reports */
        {
            static const int SE[] = { -480, 6, 1, -1 };
            for (i = 0; i < 4; i++) { ev[i].what = EV_FALSE; ev[i].delta = SE[i]; ev[i].late = 0; ev[i].dt = 15 * SEC; }
            s5_row((int)mi, &L5[0], "e", ev, 4, 1, 0);
            s5_row((int)mi, &L5[3], "e", ev, 4, 1, 0);
            s5_ec_undo((int)mi);
        }
        /* f: a slip and a fill 50 ms apart either way */
        ev[0].what = EV_SLIP; ev[0].delta = 40; ev[0].late = 0; ev[0].dt = 400;
        ev[1].what = EV_GAP; ev[1].delta = 0; ev[1].late = 0; ev[1].dt = 15 * SEC;
        ev[2].what = EV_GAP; ev[2].delta = 0; ev[2].late = 0; ev[2].dt = 560;
        ev[3].what = EV_SLIP; ev[3].delta = -40; ev[3].late = 0; ev[3].dt = 15 * SEC;
        s5_row((int)mi, &L5[0], "f", ev, 4, 1, 0);
    }
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, 5);
    if (T_CASE(only, 1)) ranges_states();
    if (T_CASE(only, 2)) gaps();
    if (T_CASE(only, 3)) slips();
    if (T_CASE(only, 4)) spam();
    if (T_CASE(only, 5)) pcm_slips();
    T_REPORT("line_events");
}
