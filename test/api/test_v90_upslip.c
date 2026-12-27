/* The V.90 upstream's slip watch (0.9.0, #68: V90M_OPT_UP_SLIP_REPAIR)
 * through the public API: our caller against our answerer over sim/impair's
 * packet bearer (test/bearerrun.h's V.90), 60 s of data. Both arms with
 * the downstream's slip watch (V90M_OPT_V90_SLIP_REPAIR, #61) on at both
 * ends; the upstream's off and on at both ends (the caller has no use for
 * it).
 *   - each drift (sim/impair: a sample dropped or repeated every 6.25 s at
 *     20 ppm, 2.08 s at 60, 1.25 s at 100) on the upstream alone, from the
 *     start of the call: off, no repair, and renegotiations, retrains or no
 *     data; on, every slip repaired by the answerer (each a record: rule
 *     v90d_slip, action repair, cause rx_frames, not shadow; the caller
 *     none), the call up with no renegotiation or retrain and at least 950
 *     per mille delivered right;
 *   - each drift both ways: on, data mode reached and more bits right than
 *     off; at 20 and 60 ppm up with no renegotiation or retrain and at
 *     least 950 per mille. 100 ppm both ways is past what the downstream's
 *     own watch always holds (#61's, docs/limits.md): more bits right than
 *     off over five rates from 91 to 111 ppm;
 *   - clean, loss and ht802v2-wrap: on, no repair at all and the same bits
 *     as off (the watch reads no slip where there is none);
 *   - V.34 over drift+60: no v90d_slip record (V.34's own watch's are
 *     v34_slip: test_v34_upslip), more bits right than off;
 *   - V.92 over drift+60: its PCM upstream holds (test_v92_upslip), no
 *     V.90 repair and no more retrains or fewer bits right than off.
 * Printed per case: per mille delivered right, bits checked and wrong,
 * renegotiations, retrains, and each end's upstream slip repairs. Linked
 * with the development archive alone (sim/impair, sim/bert). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "bearerrun.h"

#define BASE V90M_OPT_V90_SLIP_REPAIR
#define WITH (V90M_OPT_V90_SLIP_REPAIR | V90M_OPT_UP_SLIP_REPAIR)

static long every;      /* a sample slipped every so many, both ways, in place of the profile's (0: the profile's) */

typedef struct {
    br_res_t r;
    int      slips[2];      /* v90d_slip records: the answerer's, the caller's */
    int      bad_rec;       /* v90d_slip records not as described above */
} run_t;

static void drain(v90m_t *m, int *slips, int *bad)
{
    v90m_decision d;
    while (v90m_get_decision(m, &d, sizeof d) > 0) {
        if (d.rule != V90M_RULE_V90D_SLIP) continue;
        (*slips)++;
        if (d.action != V90M_ACT_REPAIR || d.cause != V90M_CAUSE_RX_FRAMES || d.shadow) (*bad)++;
    }
}

/* br_run's call (bearerrun.h), the records read as it goes; up_only: the
 * downstream clean */
static void run(const char *mod, const char *profile, int up_only, uint32_t opts, run_t *x)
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
    CHECK(impair_profile(&bc.ab, up_only ? "clean" : profile, first + shift) == 0);
    CHECK(impair_profile(&bc.ba, profile, first + shift + 8000L * 3) == 0);
    if (every) bc.ab.slip_every = bc.ba.slip_every = every;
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

static void show(const char *mod, const char *profile, const char *way, const char *arm, const run_t *x)
{
    printf("  %-5s %-12s %-4s %-3s %s %4ld per mille; checked %ld, wrong %ld; renegotiations %u, retrains %u;"
           " slip repairs %d / %d\n", mod, profile, way, arm, !x->r.data ? "no data" : x->r.up ? "up  " : "LOST",
           br_good_permille(&x->r), x->r.bits, x->r.errs, x->r.renegs, x->r.retrains, x->slips[0], x->slips[1]);
}

static long good(const run_t *x) { return x->r.bits - x->r.errs; }

/* the option changes nothing: no repair, the same bits */
static void same(const run_t *off, const run_t *on)
{
    CHECK_EQ_I(on->slips[0] + on->slips[1], 0);
    CHECK_EQ_I(on->r.data, off->r.data);
    CHECK_EQ_I(on->r.bits, off->r.bits); CHECK_EQ_I(on->r.errs, off->r.errs);
    CHECK_EQ_I(on->r.renegs, off->r.renegs); CHECK_EQ_I(on->r.retrains, off->r.retrains);
}

int main(void)
{
    static const char *const drift[] = { "drift+20", "drift+60", "drift-60", "drift+100", "drift-100" };
    static const char *const none[] = { "clean", "loss", "ht802v2-wrap" };
    run_t off, on;
    int j;
    printf("v90_upslip: the V.90 upstream's slip watch (V90M_OPT_UP_SLIP_REPAIR) off and on, both ends,"
           " the downstream's on\n");
    for (j = 0; j < 5; j++) {
        run("V.90", drift[j], 1, BASE, &off);
        run("V.90", drift[j], 1, WITH, &on);
        show("V.90", drift[j], "up", "off", &off); show("V.90", drift[j], "up", "on", &on);
        CHECK_EQ_I(off.slips[0] + off.slips[1], 0);
        CHECK(!off.r.data || off.r.renegs + off.r.retrains > 0);
        CHECK(on.slips[0] > 0);
        CHECK_EQ_I(on.slips[1], 0);
        CHECK_EQ_I(on.bad_rec, 0);
        CHECK(on.r.data); CHECK(on.r.up);
        CHECK_EQ_I(on.r.renegs, 0); CHECK_EQ_I(on.r.retrains, 0);
        CHECK(br_good_permille(&on.r) >= 950);
        CHECK(on.r.bits - on.r.errs > off.r.bits - off.r.errs);
    }
    for (j = 0; j < 5; j++) {
        run("V.90", drift[j], 0, BASE, &off);
        run("V.90", drift[j], 0, WITH, &on);
        show("V.90", drift[j], "both", "off", &off); show("V.90", drift[j], "both", "on", &on);
        CHECK_EQ_I(off.slips[0] + off.slips[1], 0);
        CHECK(on.slips[0] > 0);
        CHECK_EQ_I(on.slips[1], 0);
        CHECK_EQ_I(on.bad_rec, 0);
        CHECK(on.r.data);
        if (j >= 3) {
            /* past what the downstream's watch holds (#61): how far one call
             * gets is chance (0.9.9), so over 91 to 111 ppm together */
            static const long EVERY[] = { 9000, 9500, 10500, 11000 };
            long gon = good(&on), goff = good(&off);
            int i;
            for (i = 0; i < 4; i++) {
                every = EVERY[i];
                run("V.90", drift[j], 0, BASE, &off); run("V.90", drift[j], 0, WITH, &on);
                gon += good(&on); goff += good(&off);
            }
            every = 0;
            printf("  V.90  %s and four rates about it, both: right bits off %ld, on %ld\n", drift[j], goff, gon);
            CHECK(gon > goff);
            continue;
        }
        CHECK(good(&on) > good(&off));
        CHECK(on.r.up);
        CHECK_EQ_I(on.r.renegs, 0); CHECK_EQ_I(on.r.retrains, 0);
        CHECK(br_good_permille(&on.r) >= 950);
    }
    for (j = 0; j < 3; j++) {
        run("V.90", none[j], 0, BASE, &off);
        run("V.90", none[j], 0, WITH, &on);
        show("V.90", none[j], "both", "on", &on);
        CHECK(on.r.data);
        same(&off, &on);
    }
    run("V.34", "drift+60", 0, BASE, &off);
    run("V.34", "drift+60", 0, WITH, &on);
    show("V.34", "drift+60", "both", "on", &on);
    CHECK_EQ_I(off.slips[0] + off.slips[1], 0); CHECK_EQ_I(on.slips[0] + on.slips[1], 0);
    CHECK(on.r.data); CHECK(on.r.bits - on.r.errs > off.r.bits - off.r.errs);
    run("V.92", "drift+60", 0, BASE, &off);
    run("V.92", "drift+60", 0, WITH, &on);
    show("V.92", "drift+60", "both", "off", &off); show("V.92", "drift+60", "both", "on", &on);
    CHECK_EQ_I(off.slips[0] + off.slips[1], 0);
    CHECK_EQ_I(on.slips[0] + on.slips[1], 0);
    CHECK(on.r.data); CHECK(on.r.retrains <= off.r.retrains);
    CHECK(on.r.bits - on.r.errs >= off.r.bits - off.r.errs);
    T_REPORT("v90_upslip");
}
