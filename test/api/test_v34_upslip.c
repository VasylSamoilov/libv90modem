/* V.34's own slip watch (0.9.0, #68: V90M_OPT_UP_SLIP_REPAIR) through the
 * public API: our caller against our answerer in V.34 over sim/impair's
 * packet bearer (test/bearerrun.h's V.34), 60 s of data; the option off and
 * on at both ends, each end's receiver watching its own direction.
 *   - each drift (sim/impair: a sample dropped or repeated every 6.25 s at
 *     20 ppm, 2.08 s at 60, 1.25 s at 100) towards the answerer alone,
 *     towards the caller alone, and both ways, from the start of the call:
 *     off, no repair; on, the slips repaired by the end that receives them
 *     (each a record: rule v34_slip, action repair, cause rx_frames, not
 *     shadow; none at the other end, and no v90d_slip), the call up with no
 *     retrain and no renegotiation but one to a higher rate, at least 950
 *     per mille delivered right and more bits right than off;
 *   - clean, loss, dup and ht802v2-wrap: on, no repair at all and the same
 *     bits as off (the watch reads no slip where there is none);
 *   - with the echo search at both ends too (the default since #69; the
 *     cases above have it off, V90M_OPT_NO_ECHO_SEARCH), drift+60
 *     both ways: the same as without it (the search finds no echo moved,
 *     and stands aside).
 * Printed per case: per mille delivered right, bits checked and wrong,
 * renegotiations, retrains, each end's receive rate and its repairs.
 * Linked with the development archive alone (sim/impair, sim/bert). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "bearerrun.h"

#define WITH V90M_OPT_UP_SLIP_REPAIR
/* (#69) the echo search off, as before #69 made it the default: the "+es"
 * case below has it */
#define ES_OFF V90M_OPT_NO_ECHO_SEARCH

/* which way the drift goes: the other is clean */
enum { TO_ANS, TO_CALL, BOTH };
static const char *const way_name[] = { "ans", "call", "both" };

typedef struct {
    br_res_t r;
    int      slips[2];      /* v34_slip records: the answerer's, the caller's */
    int      bad_rec;       /* v34_slip records not as described above, and v90d_slip ones */
    unsigned ups;           /* renegotiations to a higher rate, both ends' */
} run_t;

static void drain(v90m_t *m, int *slips, int *bad, unsigned *ups)
{
    v90m_decision d;
    while (v90m_get_decision(m, &d, sizeof d) > 0) {
        if (d.rule == V90M_RULE_V90D_SLIP) (*bad)++;
        if (d.rule == V90M_RULE_UP_STEP && d.action == V90M_ACT_RATE_UP && !d.shadow) (*ups)++;
        if (d.rule != V90M_RULE_V34_SLIP) continue;
        (*slips)++;
        if (d.action != V90M_ACT_REPAIR || d.cause != V90M_CAUSE_RX_FRAMES || d.shadow) (*bad)++;
    }
}

/* br_run's call (bearerrun.h), the records read as it goes. a answers:
 * bc.ab is the way to the caller, bc.ba the way to the answerer */
static void run(const char *profile, int way, uint32_t opts, run_t *x)
{
    static cpair_t p;
    const br_mod_t *m = br_mod("V.34");
    bearer_cfg bc;
    cp_ber_t ta, tb;
    v90m_stats sa, sb;
    long first = 8000L * 15, shift = 1, k_end;
    br_res_t *r = &x->r;
    memset(x, 0, sizeof *x);
    CHECK(m != NULL);
    if (!m) return;
    bearer_cfg_clear(&bc);
    CHECK(impair_profile(&bc.ab, way == TO_ANS ? "clean" : profile, first + shift) == 0);
    CHECK(impair_profile(&bc.ba, way == TO_CALL ? "clean" : profile, first + shift + 8000L * 3) == 0);
    bc.ab.seed = 12; bc.ba.seed = 24; bc.seed = 4322;
    cp_options = opts;
    CHECK(cp_init(&p, m->mods, m->mods, m->conn, &bc) == 0);
    cp_options = 0;
    while (p.t_data < 0 && p.k < 8000L * 60) {
        if (!cp_step(&p)) break;
        drain(p.a.m, &x->slips[0], &x->bad_rec, &x->ups); drain(p.b.m, &x->slips[1], &x->bad_rec, &x->ups);
    }
    if (p.t_data >= 0) {
        r->data = 1;
        ta = cp_ber(&p.a); tb = cp_ber(&p.b);
        k_end = p.k + 8000L * 60;
        while (p.k < k_end) {
            int on = cp_step(&p);
            drain(p.a.m, &x->slips[0], &x->bad_rec, &x->ups); drain(p.b.m, &x->slips[1], &x->bad_rec, &x->ups);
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
           " rates %d / %d; slip repairs %d / %d\n", profile, way, arm, !x->r.data ? "no data" : x->r.up ? "up  " : "LOST",
           br_good_permille(&x->r), x->r.bits, x->r.errs, x->r.renegs, x->r.retrains, x->r.a_bps, x->r.b_bps,
           x->slips[0], x->slips[1]);
}

/* the option changes nothing: no repair, the same bits */
static void same(const run_t *off, const run_t *on)
{
    CHECK_EQ_I(on->slips[0] + on->slips[1], 0);
    CHECK_EQ_I(on->bad_rec, 0);
    CHECK_EQ_I(on->r.data, off->r.data);
    CHECK_EQ_I(on->r.bits, off->r.bits); CHECK_EQ_I(on->r.errs, off->r.errs);
    CHECK_EQ_I(on->r.renegs, off->r.renegs); CHECK_EQ_I(on->r.retrains, off->r.retrains);
}

/* on: the receiving ends repaired; up with no retrain, and no renegotiation
 * but those to a higher rate (each counted at both ends); 950 per mille */
static void held(int way, const run_t *off, const run_t *on)
{
    CHECK_EQ_I(off->slips[0] + off->slips[1], 0);
    CHECK_EQ_I(on->bad_rec, 0);
    if (way == TO_CALL) CHECK_EQ_I(on->slips[0], 0); else CHECK(on->slips[0] > 0);
    if (way == TO_ANS) CHECK_EQ_I(on->slips[1], 0); else CHECK(on->slips[1] > 0);
    CHECK(on->r.data); CHECK(on->r.up);
    CHECK(on->r.renegs <= 2 * on->ups); CHECK_EQ_I(on->r.retrains, 0);
    CHECK(br_good_permille(&on->r) >= 950);
    CHECK(on->r.bits - on->r.errs > off->r.bits - off->r.errs);
}

int main(void)
{
    static const char *const drift[] = { "drift+20", "drift+60", "drift-60", "drift+100", "drift-100" };
    static const char *const none[] = { "clean", "loss", "dup", "ht802v2-wrap" };
    run_t off, on, both;
    int j, w;
    printf("v34_upslip: V.34's slip watch (V90M_OPT_UP_SLIP_REPAIR) off and on, both ends\n");
    for (j = 0; j < 5; j++)
        for (w = TO_ANS; w <= BOTH; w++) {
            run(drift[j], w, ES_OFF, &off);
            run(drift[j], w, WITH | ES_OFF, &on);
            show(drift[j], way_name[w], "off", &off); show(drift[j], way_name[w], "on", &on);
            held(w, &off, &on);
        }
    for (j = 0; j < 4; j++) {
        run(none[j], BOTH, ES_OFF, &off);
        run(none[j], BOTH, WITH | ES_OFF, &on);
        show(none[j], "both", "on", &on);
        CHECK(on.r.data);
        same(&off, &on);
    }
    run("drift+60", BOTH, WITH | ES_OFF, &on);
    run("drift+60", BOTH, WITH, &both);             /* (the echo search on: the default since #69) */
    show("drift+60", "both", "+es", &both);
    CHECK_EQ_I(both.bad_rec, 0);
    CHECK_EQ_I(both.slips[0], on.slips[0]); CHECK_EQ_I(both.slips[1], on.slips[1]);
    CHECK_EQ_I(both.r.bits, on.r.bits); CHECK_EQ_I(both.r.errs, on.r.errs);
    CHECK_EQ_I(both.r.renegs, on.r.renegs); CHECK_EQ_I(both.r.retrains, on.r.retrains);
    T_REPORT("v34_upslip");
}
