/* The V.92 PCM upstream's slip watch (0.9.0, #68: V90M_OPT_UP_SLIP_REPAIR)
 * through the public API: our caller against our answerer over sim/impair's
 * packet bearer (test/bearerrun.h's V.92), 60 s of data. Both arms with
 * the downstream's slip watch (V90M_OPT_V90_SLIP_REPAIR, #61) on at both
 * ends; the upstream's off and on at both ends (the caller has no use for
 * it).
 *   - each drift (sim/impair: a sample dropped or repeated every 6.25 s at
 *     20 ppm, 2.08 s at 60, 1.25 s at 100) on the upstream alone, from the
 *     start of the call: off, no repair and under 950 per mille delivered
 *     right; on, the slips of data mode repaired by the answerer (each a
 *     record: rule v92d_slip, action repair, cause rx_frames, not shadow;
 *     the caller none), the call up with no renegotiation or retrain (on
 *     the PCM upstream it trained) and at least 950 per mille, more bits
 *     right than off. But drift+100: a slip in the start-up decides whether
 *     data mode comes (the watch is data mode's alone: docs/limits.md); on,
 *     no fewer bits right than off;
 *   - each drift both ways: on, no repair at the caller and at least as
 *     many bits right as off; drift+60 and drift-60 up with no
 *     renegotiation or retrain and at least 950 per mille. The others
 *     retrain or fail through the downstream (#61's, docs/limits.md);
 *   - clean, loss, dup and ht802v2-wrap: on, no repair at all and the same
 *     bits as off (the watch reads no slip where there is none).
 * Printed per case: per mille delivered right, bits checked and wrong,
 * renegotiations, retrains, the upstream rate and each end's repairs.
 * Linked with the development archive alone (sim/impair, sim/bert). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "bearerrun.h"

#define BASE V90M_OPT_V90_SLIP_REPAIR
#define WITH (V90M_OPT_V90_SLIP_REPAIR | V90M_OPT_UP_SLIP_REPAIR)

typedef struct {
    br_res_t r;
    int      slips[2];      /* v92d_slip records: the answerer's, the caller's */
    int      bad_rec;       /* v92d_slip records not as described above */
} run_t;

static void drain(v90m_t *m, int *slips, int *bad)
{
    v90m_decision d;
    while (v90m_get_decision(m, &d, sizeof d) > 0) {
        if (d.rule != V90M_RULE_V92D_SLIP) continue;
        (*slips)++;
        if (d.action != V90M_ACT_REPAIR || d.cause != V90M_CAUSE_RX_FRAMES || d.shadow) (*bad)++;
    }
}

/* br_run's call (bearerrun.h), the records read as it goes; up_only: the
 * downstream clean */
static void run(const char *profile, int up_only, uint32_t opts, run_t *x)
{
    static cpair_t p;
    const br_mod_t *m = br_mod("V.92");
    bearer_cfg bc;
    cp_ber_t ta, tb;
    v90m_stats sa, sb;
    long first = 8000L * 15, shift = 1, k_end;
    br_res_t *r = &x->r;
    memset(x, 0, sizeof *x);
    CHECK(m != NULL);
    if (!m) return;
    bearer_cfg_clear(&bc);
    CHECK(impair_profile(&bc.ab, up_only ? "clean" : profile, first + shift) == 0);
    CHECK(impair_profile(&bc.ba, profile, first + shift + 8000L * 3) == 0);
    bc.ab.seed = 12; bc.ba.seed = 24; bc.seed = 4322;
    cp_options = opts;
    CHECK(cp_init(&p, m->mods, m->mods, m->conn, &bc) == 0);
    cp_options = 0;
    while (p.t_data < 0 && p.k < 8000L * 60) {
        if (!cp_step(&p)) break;
        drain(p.a.m, &x->slips[0], &x->bad_rec); drain(p.b.m, &x->slips[1], &x->bad_rec);
    }
    if (p.t_data >= 0) {
        r->data = 1;
        ta = cp_ber(&p.a); tb = cp_ber(&p.b);
        k_end = p.k + 8000L * 60;
        while (p.k < k_end) {
            int on = cp_step(&p);
            drain(p.a.m, &x->slips[0], &x->bad_rec); drain(p.b.m, &x->slips[1], &x->bad_rec);
            if (!on) break;
        }
        r->secs = (p.k - p.t_data) / 8000.0;
        ta = cp_ber_since(&p.a, ta); tb = cp_ber_since(&p.b, tb);
        r->bits = ta.bits + tb.bits; r->errs = ta.errs + tb.errs;
    }
    r->up = p.a.s.end == V90M_END_NONE && p.b.s.end == V90M_END_NONE;
    r->a_bps = p.a.s.rx_bps; r->b_bps = p.b.s.rx_bps;
    r->expect = (long)((r->a_bps + r->b_bps) * r->secs);
    v90m_get_stats(p.a.m, &sa); v90m_get_stats(p.b.m, &sb);
    r->retrains = sa.retrains + sb.retrains; r->renegs = sa.renegotiations + sb.renegotiations;
    cp_free(&p);
}

static void show(const char *profile, const char *way, const char *arm, const run_t *x)
{
    printf("  %-12s %-4s %-3s %s %4ld per mille; checked %ld, wrong %ld; renegotiations %u, retrains %u;"
           " upstream %d; slip repairs %d / %d\n", profile, way, arm, !x->r.data ? "no data" : x->r.up ? "up  " : "LOST",
           br_good_permille(&x->r), x->r.bits, x->r.errs, x->r.renegs, x->r.retrains, x->r.a_bps,
           x->slips[0], x->slips[1]);
}

/* the option changes nothing: no repair, the same bits */
static void same(const run_t *off, const run_t *on)
{
    CHECK_EQ_I(on->slips[0] + on->slips[1], 0);
    CHECK_EQ_I(on->r.data, off->r.data);
    CHECK_EQ_I(on->r.bits, off->r.bits); CHECK_EQ_I(on->r.errs, off->r.errs);
    CHECK_EQ_I(on->r.renegs, off->r.renegs); CHECK_EQ_I(on->r.retrains, off->r.retrains);
}

/* on: up with no renegotiation or retrain (so on the PCM upstream it
 * trained), 950 per mille */
static void held(const run_t *on)
{
    CHECK(on->r.data); CHECK(on->r.up);
    CHECK_EQ_I(on->r.renegs, 0); CHECK_EQ_I(on->r.retrains, 0);
    CHECK(br_good_permille(&on->r) >= 950);
}

int main(void)
{
    static const char *const drift[] = { "drift+20", "drift+60", "drift-60", "drift+100", "drift-100" };
    static const char *const none[] = { "clean", "loss", "dup", "ht802v2-wrap" };
    run_t off, on;
    int j;
    printf("v92_upslip: the V.92 PCM upstream's slip watch (V90M_OPT_UP_SLIP_REPAIR) off and on, both ends,"
           " the downstream's on\n");
    for (j = 0; j < 5; j++) {
        run(drift[j], 1, BASE, &off);
        run(drift[j], 1, WITH, &on);
        show(drift[j], "up", "off", &off); show(drift[j], "up", "on", &on);
        CHECK_EQ_I(off.slips[0] + off.slips[1], 0);
        CHECK(br_good_permille(&off.r) < 950);
        CHECK_EQ_I(on.slips[1], 0);
        CHECK_EQ_I(on.bad_rec, 0);
        if (j == 3) { CHECK(on.r.bits - on.r.errs >= off.r.bits - off.r.errs); continue; }
        CHECK(on.slips[0] > 0);
        held(&on);
        CHECK(on.r.bits - on.r.errs > off.r.bits - off.r.errs);
    }
    for (j = 0; j < 5; j++) {
        run(drift[j], 0, BASE, &off);
        run(drift[j], 0, WITH, &on);
        show(drift[j], "both", "off", &off); show(drift[j], "both", "on", &on);
        CHECK_EQ_I(off.slips[0] + off.slips[1], 0);
        CHECK_EQ_I(on.slips[1], 0);
        CHECK_EQ_I(on.bad_rec, 0);
        CHECK(on.r.bits - on.r.errs >= off.r.bits - off.r.errs);
        if (j != 1 && j != 2) continue;
        CHECK(on.slips[0] > 0);
        held(&on);
    }
    for (j = 0; j < 4; j++) {
        run(none[j], 0, BASE, &off);
        run(none[j], 0, WITH, &on);
        show(none[j], "both", "on", &on);
        CHECK(on.r.data);
        same(&off, &on);
    }
    T_REPORT("v92_upslip");
}
