/* V.90's downstream slip watch (0.9.0, #61: V90M_OPT_V90_SLIP_REPAIR)
 * through the public API: our caller against our answerer over sim/impair's
 * packet bearer (test/bearerrun.h's V.90), 60 s of data, the option off and
 * on at both ends (the answerer has no use for it).
 *   - each drift (sim/impair: a sample dropped or repeated every 6.25 s at
 *     20 ppm, 2.08 s at 60, 1.25 s at 100) on the downstream alone, from
 *     the start of the call: off, no repair, and at 60 and 100 ppm no
 *     data or under 950 per mille; on, every slip repaired by the caller
 *     (each a record: rule v90a_slip, action repair, cause rx_frames, not
 *     shadow; the answerer none), the call up with no retrain and at least
 *     950 per mille delivered right;
 *   - drift+60 both ways: on, the call up with no retrain, the caller
 *     receiving at least 900 per mille of its rate, and both directions
 *     together at least BOTH_GOOD bits right (off: no data). The answerer
 *     renegotiates for the upstream's slips, which stops the downstream
 *     too (docs/limits.md);
 *   - clean, loss and ht802v2-wrap: on, no repair at all and the same bits
 *     as off (the watch reads no slip where there is none);
 *   - V.34 over drift+60: the option changes nothing.
 * Printed per case: per mille delivered right, bits checked and wrong,
 * renegotiations, retrains, and each end's slip repairs. Linked with the
 * development archive alone (sim/impair, sim/bert). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "bearerrun.h"

/* bits right in 60 s of data, both directions together, that release 0.10.4
 * delivers in the drift+60 call below */
#define BOTH_GOOD 3318238L

typedef struct {
    br_res_t r;
    int      slips[2];      /* v90a_slip records: the answerer's, the caller's */
    br_res_t down;          /* the caller's receiver alone */
    int      bad_rec;       /* v90a_slip records not as described above */
} run_t;

static void drain(v90m_t *m, int *slips, int *bad)
{
    v90m_decision d;
    while (v90m_get_decision(m, &d, sizeof d) > 0) {
        if (d.rule != V90M_RULE_V90A_SLIP) continue;
        (*slips)++;
        if (d.action != V90M_ACT_REPAIR || d.cause != V90M_CAUSE_RX_FRAMES || d.shadow) (*bad)++;
    }
}

/* br_run's call (bearerrun.h), the records read as it goes; down_only: the
 * upstream clean */
static void run(const char *mod, const char *profile, int down_only, uint32_t opts, run_t *x)
{
    static cpair_t p;
    const br_mod_t *m = br_mod(mod);
    bearer_cfg bc;
    cp_ber_t ta, tb;
    v90m_stats sa, sb;
    long first = 8000L * 15, shift = 1, k_end;
    br_res_t *r = &x->r;
    memset(x, 0, sizeof *x);
    CHECK(m != NULL);
    if (!m) return;
    bearer_cfg_clear(&bc);
    CHECK(impair_profile(&bc.ab, profile, first + shift) == 0);
    CHECK(impair_profile(&bc.ba, down_only ? "clean" : profile, first + shift + 8000L * 3) == 0);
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
    x->down = *r;
    x->down.bits = tb.bits; x->down.errs = tb.errs; x->down.expect = (long)(r->b_bps * r->secs);
    v90m_get_stats(p.a.m, &sa); v90m_get_stats(p.b.m, &sb);
    r->retrains = sa.retrains + sb.retrains; r->renegs = sa.renegotiations + sb.renegotiations;
    cp_free(&p);
}

static void show(const char *mod, const char *profile, const char *way, const char *arm, const run_t *x)
{
    printf("  %-5s %-12s %-4s %-3s %s %4ld per mille, down %4ld; checked %ld, wrong %ld; renegotiations %u, retrains %u;"
           " slip repairs %d / %d\n", mod, profile, way, arm, !x->r.data ? "no data" : x->r.up ? "up  " : "LOST",
           br_good_permille(&x->r), br_good_permille(&x->down), x->r.bits, x->r.errs, x->r.renegs, x->r.retrains, x->slips[0], x->slips[1]);
}

int main(void)
{
    static const char *const drift[] = { "drift+20", "drift+60", "drift-60", "drift+100", "drift-100" };
    static const char *const none[] = { "clean", "loss", "ht802v2-wrap" };
    run_t off, on;
    int j;
    printf("v90_slip: V.90's downstream slip watch (V90M_OPT_V90_SLIP_REPAIR) off and on, both ends\n");
    for (j = 0; j < 5; j++) {
        run("V.90", drift[j], 1, 0, &off);
        run("V.90", drift[j], 1, V90M_OPT_V90_SLIP_REPAIR, &on);
        show("V.90", drift[j], "down", "off", &off); show("V.90", drift[j], "down", "on", &on);
        CHECK_EQ_I(off.slips[0] + off.slips[1], 0);
        if (j > 0) CHECK(!off.r.data || br_good_permille(&off.r) < 950);
        CHECK_EQ_I(on.slips[0], 0);
        CHECK(on.slips[1] > 0);
        CHECK_EQ_I(on.bad_rec, 0);
        CHECK(on.r.data); CHECK(on.r.up);
        CHECK_EQ_I(on.r.retrains, 0);
        CHECK(br_good_permille(&on.r) >= 950);
        CHECK(on.r.bits - on.r.errs > off.r.bits - off.r.errs);
    }
    run("V.90", "drift+60", 0, 0, &off);
    run("V.90", "drift+60", 0, V90M_OPT_V90_SLIP_REPAIR, &on);
    show("V.90", "drift+60", "both", "off", &off); show("V.90", "drift+60", "both", "on", &on);
    CHECK(!off.r.data);
    CHECK(on.r.data); CHECK(on.r.up);
    CHECK_EQ_I(on.bad_rec, 0);
    CHECK_EQ_I(on.r.retrains, 0);
    CHECK(br_good_permille(&on.down) >= 900);
    CHECK(on.r.bits - on.r.errs >= BOTH_GOOD);
    for (j = 0; j < 3; j++) {
        run("V.90", none[j], 0, 0, &off);
        run("V.90", none[j], 0, V90M_OPT_V90_SLIP_REPAIR, &on);
        show("V.90", none[j], "both", "on", &on);
        CHECK(on.r.data);
        CHECK_EQ_I(on.slips[0] + on.slips[1], 0);
        CHECK_EQ_I(on.r.bits, off.r.bits); CHECK_EQ_I(on.r.errs, off.r.errs);
        CHECK_EQ_I(on.r.renegs, off.r.renegs); CHECK_EQ_I(on.r.retrains, off.r.retrains);
    }
    run("V.34", "drift+60", 0, 0, &off);
    run("V.34", "drift+60", 0, V90M_OPT_V90_SLIP_REPAIR, &on);
    show("V.34", "drift+60", "both", "on", &on);
    CHECK_EQ_I(on.slips[0] + on.slips[1], 0);
    CHECK_EQ_I(on.r.bits, off.r.bits); CHECK_EQ_I(on.r.errs, off.r.errs);
    CHECK_EQ_I(on.r.renegs, off.r.renegs); CHECK_EQ_I(on.r.retrains, off.r.retrains);
    T_REPORT("v90_slip");
}
