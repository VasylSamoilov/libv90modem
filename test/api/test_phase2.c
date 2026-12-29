/* v90m_get_phase2 (0.9.0): the answerer's V.90 / V.92 Phase 2 through the
 * public API, between two of the library's modems (test/callpair.h).
 *
 *   - before the Phase 2 is done V90M_ESTATE, the calling side
 *     V90M_ENOTSUP, NULL m or p and a size under sizeof(size_t)
 *     V90M_EINVAL, nothing written on any of them;
 *   - V.90: INFO0 both ways (our bits 40, 14, 19 and 25, the caller's 14,
 *     19 and 25 as our caller sends them, and the raw words agreeing with
 *     the flags),
 *     INFO1d member for member what p2d_project makes again from the
 *     probing the answerer kept, INFO1a's upstream the rate data mode runs
 *     at and INFO1d's entry for it, the MP's ceiling and the data rates
 *     as v90m_state has them, the 3429 gate as built (build_tilt_db10)
 *     applied to the tilt the getter reports;
 *   - V90M_OPT_V34_NO_3429: INFO0d without bits 40, 14 and 19, still 25;
 *   - V.92 (PCM upstream): Table 17's form, bit 70, INFO1a's 6; then our
 *     retrain: V90M_ESTATE while its Phase 2 runs, after it no INFO0
 *     exchange and the caller's INFO0a as the first one left it (V.92,
 *     3429, 1664 points);
 *   - versioned by size: a cut size gets its prefix and nothing past it,
 *     a larger one zeros past the library's sizeof;
 *   - built with P2D_3429_FORCE (make check builds it so in BUILD/force,
 *     with P2D_3429_TILT_DB10 -1000, as the bench's image): 3429 projected
 *     strictly over every other rate, on this flat line and on the
 *     probing made again with its top 10.8 dB down, and our caller (which
 *     takes the highest) at 3429. */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "v90modem.h"
#include "test.h"
#include "../../api/v90modem_priv.h"
#include "callpair.h"

/* the INFO0 word's bit n (n from 12) */
static int bit_of(const v90m_info0 *i, int n) { return (int)((i->bits >> (n - 12)) & 1); }

/* the flags against the raw word they were decoded from */
static void info0_agree(const v90m_info0 *i, int ours)
{
    CHECK_EQ_I(bit_of(i, 12), i->sr2743); CHECK_EQ_I(bit_of(i, 13), i->sr2800);
    CHECK_EQ_I(bit_of(i, 14), i->sr3429); CHECK_EQ_I(bit_of(i, 19), i->allow3429);
    CHECK_EQ_I((int)((i->bits >> (21 - 12)) & 7), i->max_sr_diff);
    CHECK_EQ_I(bit_of(i, 25), i->c1664);
    CHECK_EQ_I(bit_of(i, ours ? 27 : 26), i->v92);
    if (ours) CHECK_EQ_I(bit_of(i, 40), i->up3429);
    else CHECK_EQ_I(i->bits >> 17, 0u);     /* INFO0a's 12..28 */
}

/* 3429 the one highest of INFO1d's rates */
static int top_3429(const v90m_p2_rate *r)
{
    int k, ok = r[5].max_rate > 0;
    for (k = 0; k < 5; k++) ok &= r[k].max_rate < r[5].max_rate;
    return ok;
}

static void errors(void)
{
    v90m_cfg c; v90m_t *m; int err;
    v90m_phase2_t p;
    printf("errors\n");
    v90m_cfg_default(&c);
    c.role = V90M_ROLE_ANSWER;
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    memset(&p, 0xA5, sizeof p);
    CHECK_EQ_I(v90m_get_phase2(m, &p, sizeof p), V90M_ESTATE);
    CHECK_EQ_I(v90m_get_phase2(m, &p, sizeof p.size - 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_phase2(m, NULL, sizeof p), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_phase2(NULL, &p, sizeof p), V90M_EINVAL);
    CHECK_EQ_I(((const uint8_t *)&p)[0], 0xA5);
    CHECK_EQ_I(((const uint8_t *)&p)[sizeof p - 1], 0xA5);
    v90m_destroy(m);
    c.role = V90M_ROLE_ORIGINATE;
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    CHECK_EQ_I(v90m_get_phase2(m, &p, sizeof p), V90M_ENOTSUP);
    v90m_destroy(m);
    printf("  before Phase 2 V90M_ESTATE, calling V90M_ENOTSUP, NULL and a short size V90M_EINVAL\n");
}

/* a call to data mode; the answerer's v90m_phase2_t in *ph, 0 or -1 */
static int call(cpair_t *p, unsigned mods, v90m_conn conn, v90m_phase2_t *ph)
{
    bearer_cfg bc;
    int seen_estate = 0, r;
    bearer_cfg_clear(&bc);
    if (cp_init(p, mods, mods, conn, &bc)) return -1;
    while (p->t_data < 0 && p->k < 8000L * 40) {
        if (!cp_step(p)) break;
        if (v90m__answer(p->a.m)->p2.state != P2D_DONE && v90m_get_phase2(p->a.m, ph, sizeof *ph) == V90M_ESTATE) seen_estate = 1;
    }
    CHECK(p->t_data >= 0);
    CHECK(seen_estate);
    r = v90m_get_phase2(p->a.m, ph, sizeof *ph);
    CHECK_EQ_I(r, (int)sizeof *ph);
    CHECK_EQ_I(ph->size, sizeof *ph);
    return p->t_data >= 0 && r == (int)sizeof *ph ? 0 : -1;
}

static void print_p2(const v90m_phase2_t *ph)
{
    int k;
    printf("  mode %d short %d exchanged %d; INFO0d 0x%08x (14 %d 19 %d 25 %d 40 %d), INFO0a 0x%05x (14 %d 19 %d 25 %d)\n",
           (int)ph->mode, (int)ph->short_p2, (int)ph->info0_exchanged, (unsigned)ph->ours.bits, (int)ph->ours.sr3429,
           (int)ph->ours.allow3429, (int)ph->ours.c1664, (int)ph->ours.up3429, (unsigned)ph->peer.bits,
           (int)ph->peer.sr3429, (int)ph->peer.allow3429, (int)ph->peer.c1664);
    printf("  INFO1d (rate carrier filter):");
    for (k = 0; k < 6; k++) printf(" %d/%d/%d", (int)ph->info1d[k].max_rate, (int)ph->info1d[k].hi_carrier, (int)ph->info1d[k].preemph);
    printf("; table 17 %d pcm_up %d; tilt %d (valid %d), gate %d, force %d\n", (int)ph->info1d_table17,
           (int)ph->info1d_pcm_up, (int)ph->tilt_db10, (int)ph->tilt_valid, (int)ph->build_tilt_db10, (int)ph->build_force3429);
    printf("  INFO1a up_sr %d (%d) carrier %d filter %d rate %d, down_sr %d; up %d down %d; MP %d 0x%04x, CP %d 0x%04x\n",
           (int)ph->up_sr, (int)ph->up_sym_rate, (int)ph->up_hi_carrier, (int)ph->up_preemph, (int)ph->up_max_rate,
           (int)ph->down_sr, (int)ph->up_bps, (int)ph->down_bps, (int)ph->mp_up_max_bps, (unsigned)ph->mp_up_rates,
           (int)ph->cp_down_bps, (unsigned)ph->cp_up_rates);
}

static void v90(void)
{
    static cpair_t p;
    v90m_phase2_t ph;
    v90m_status st;
    const p2d_t *d;
    info1d_t again;
    int k;
    printf("V.90 between two of ours\n");
    if (call(&p, V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, &ph)) { cp_free(&p); return; }
    print_p2(&ph);
    d = &v90m__answer(p.a.m)->p2;
    CHECK_EQ_I(ph.mode, V90M_P2_V90);
    CHECK_EQ_I(ph.short_p2, 0); CHECK_EQ_I(ph.info0_exchanged, 1); CHECK_EQ_I(ph.probed, 1);
    info0_agree(&ph.ours, 1); info0_agree(&ph.peer, 0);
    /* INFO0d's bits 40, 14 and 19 (3429) and 25 (1664 points) */
    CHECK_EQ_I(ph.ours.up3429, 1); CHECK_EQ_I(ph.ours.sr3429, 1); CHECK_EQ_I(ph.ours.allow3429, 1);
    CHECK_EQ_I(ph.ours.c1664, 1);
    CHECK_EQ_I(ph.peer.sr3429, 1); CHECK_EQ_I(ph.peer.allow3429, 1); CHECK_EQ_I(ph.peer.c1664, 1);
    /* bits 12 and 13: V.90's upstream is not at 2743 or 2800 */
    CHECK_EQ_I(ph.ours.sr2743, 0); CHECK_EQ_I(ph.ours.sr2800, 0); CHECK_EQ_I(ph.peer.sr2743, 0); CHECK_EQ_I(ph.peer.sr2800, 0);
    /* INFO1d: what the projection makes again of the probing kept */
    memset(&again, 0, sizeof again);
    p2d_project(&d->cfg, &d->info0a, d->snr, d->rx_level, &again);
    for (k = 0; k < 6; k++) {
        CHECK_EQ_I(ph.info1d[k].max_rate, again.sr[k].max_rate);
        CHECK_EQ_I(ph.info1d[k].hi_carrier, again.sr[k].hi_carrier);
        CHECK_EQ_I(ph.info1d[k].preemph, again.sr[k].preemph);
    }
    CHECK_EQ_I(ph.info1d_table17, 0);
    CHECK(ph.info1d[3].max_rate > 0 && ph.info1d[4].max_rate > 0 && ph.info1d[5].max_rate > 0);
    CHECK_EQ_I(ph.tilt_valid, 1);
    if (ph.build_force3429) {
        CHECK(top_3429(ph.info1d));
    } else {
        int best = ph.info1d[3].max_rate > ph.info1d[4].max_rate ? ph.info1d[3].max_rate : ph.info1d[4].max_rate;
        /* the gate as built: under the threshold, 3429 under the best */
        if (ph.tilt_db10 < ph.build_tilt_db10) CHECK(ph.info1d[5].max_rate < best);
    }
    /* INFO1a: our caller takes the highest (on a tie the higher symbol
     * rate), and data mode runs there */
    memset(&st, 0, sizeof st);
    v90m_get_status(p.a.m, &st, sizeof st);
    CHECK_EQ_I(ph.up_sym_rate, st.rx_sym_rate);
    CHECK(ph.up_sr >= 3 && ph.up_sr <= 5);
    for (k = 3; k <= 5; k++) CHECK(ph.info1d[k].max_rate <= ph.up_max_rate);
    CHECK_EQ_I(ph.up_max_rate, ph.info1d[ph.up_sr].max_rate);
    CHECK_EQ_I(ph.up_hi_carrier, ph.info1d[ph.up_sr].hi_carrier);
    CHECK_EQ_I(ph.down_sr, 6);
    if (ph.build_force3429) CHECK_EQ_I(ph.up_sym_rate, 3429);
    CHECK_EQ_I(ph.up_bps, st.state.rx_bps); CHECK_EQ_I(ph.down_bps, st.state.tx_bps);
    CHECK(ph.mp_up_max_bps >= ph.up_bps);
    CHECK(ph.cp_down_bps > 0);
    CHECK_EQ_I(ph.reserved0, 0);
    /* versioned by size: a cut at info1d gets the prefix alone */
    {
        size_t cut = offsetof(v90m_phase2_t, info1d), i;
        v90m_phase2_t s;
        int ok;
        memset(&s, 0xA5, sizeof s);
        CHECK_EQ_I(v90m_get_phase2(p.a.m, &s, cut), (int)sizeof s);
        CHECK_EQ_I(s.size, cut);
        ok = memcmp((const uint8_t *)&s + sizeof s.size, (const uint8_t *)&ph + sizeof s.size, cut - sizeof s.size) == 0;
        for (i = cut; i < sizeof s; i++) ok &= ((const uint8_t *)&s)[i] == 0xA5;
        CHECK(ok);
        printf("  a size cut at info1d: the prefix, nothing past it: %s\n", ok ? "yes" : "no");
    }
    {
        static union { v90m_phase2_t s; uint8_t b[sizeof(v90m_phase2_t) + 32]; } big;
        size_t i;
        int ok;
        memset(big.b, 0xA5, sizeof big.b);
        CHECK_EQ_I(v90m_get_phase2(p.a.m, &big.s, sizeof big.b), (int)sizeof ph);
        CHECK_EQ_I(big.s.size, sizeof ph);
        ok = memcmp(big.b + sizeof big.s.size, (const uint8_t *)&ph + sizeof ph.size, sizeof ph - sizeof ph.size) == 0;
        for (i = sizeof ph; i < sizeof big.b; i++) ok &= big.b[i] == 0;
        CHECK(ok);
        printf("  a larger size: the library's own, zeros past it: %s\n", ok ? "yes" : "no");
    }
    /* the projection on this probing with its top 10.8 dB down (the
     * recorded Conexant line's tilt): under the force, 3429 still the one
     * highest; else as the gate has it */
    {
        int lvl[PROBE_NBIN + 1], m, tilt;
        info1d_t t;
        for (m = 0; m <= PROBE_NBIN; m++) {
            int f = 150 * m, dd = f > 3300 ? -108 * (f - 3300) / 450 : 0;
            lvl[m] = (int)(d->rx_level[m] * pow(10.0, dd / 200.0) + 0.5);
        }
        memset(&t, 0, sizeof t);
        p2d_project(&d->cfg, &d->info0a, d->snr, lvl, &t);
        CHECK_EQ_I(p2d_tilt_db10(lvl, &tilt), 1);
        printf("  the same probing 10.8 dB down at 3750 Hz (tilt %d): INFO1d 3000 %d, 3200 %d, 3429 %d\n",
               tilt, t.sr[3].max_rate, t.sr[4].max_rate, t.sr[5].max_rate);
        if (ph.build_force3429) {
            int ok = t.sr[5].max_rate > 0;
            for (k = 0; k < 5; k++) ok &= t.sr[k].max_rate < t.sr[5].max_rate;
            CHECK(ok);
        } else if (tilt < ph.build_tilt_db10) {
            CHECK(t.sr[5].max_rate < t.sr[4].max_rate);
        }
    }
    cp_free(&p);
}

/* V90M_OPT_V34_NO_3429 (both ends): INFO0d without bits 40, 14 and 19,
 * still with 25; INFO1d nothing for 3429; the upstream at 3000 or 3200 */
static void opt_out(void)
{
    static cpair_t p;
    v90m_phase2_t ph;
    printf("V.90, V90M_OPT_V34_NO_3429 both ends\n");
    if (call(&p, V90M_MOD_V90 | V90M_MOD_V34 | V90M_OPT_V34_NO_3429, V90M_CONN_V90, &ph)) { cp_free(&p); return; }
    print_p2(&ph);
    info0_agree(&ph.ours, 1); info0_agree(&ph.peer, 0);
    CHECK_EQ_I(ph.ours.up3429, 0); CHECK_EQ_I(ph.ours.sr3429, 0); CHECK_EQ_I(ph.ours.allow3429, 0);
    CHECK_EQ_I(ph.ours.c1664, 1);
    CHECK_EQ_I(ph.peer.sr3429, 0); CHECK_EQ_I(ph.peer.allow3429, 0);
    CHECK_EQ_I(ph.info1d[5].max_rate, 0);
    CHECK(ph.up_sym_rate == 3000 || ph.up_sym_rate == 3200);
    cp_free(&p);
}

static void v92(void)
{
    static cpair_t p;
    v90m_phase2_t ph;
    printf("V.92 (PCM upstream) between two of ours\n");
    if (call(&p, V90M_MOD_V90 | V90M_MOD_V92 | V90M_MOD_V34, V90M_CONN_V92, &ph)) { cp_free(&p); return; }
    print_p2(&ph);
    CHECK_EQ_I(ph.mode, V90M_P2_V92);
    info0_agree(&ph.ours, 1); info0_agree(&ph.peer, 0);
    CHECK_EQ_I(ph.ours.v92, 1); CHECK_EQ_I(ph.peer.v92, 1);
    if (!ph.short_p2) {
        CHECK_EQ_I(ph.info1d_table17, 1);
        CHECK_EQ_I(ph.info1d_pcm_up, 1);
    }
    CHECK_EQ_I(ph.up_sr, 6); CHECK_EQ_I(ph.up_sym_rate, 8000);
    CHECK_EQ_I(ph.up_max_rate, 0);
    CHECK_EQ_I(ph.mp_up_max_bps, 0);
    /* our retrain: V90M_ESTATE while its Phase 2 runs, then that Phase 2,
     * which has no INFO0 exchange: the caller's INFO0a as the first one
     * left it (V.92, 3429 and 1664 points), the rest 0 */
    {
        int r, gone = 0;
        long k_end;
        CHECK_EQ_I(v90m_retrain(p.a.m), V90M_OK);
        k_end = p.k + 8000L * 30;
        while (p.k < k_end && cp_step(&p)) {
            r = v90m_get_phase2(p.a.m, &ph, sizeof ph);
            if (r == V90M_ESTATE) gone = 1;
            else if (gone && r == (int)sizeof ph) break;
        }
        CHECK(gone);
        CHECK_EQ_I(v90m_get_phase2(p.a.m, &ph, sizeof ph), (int)sizeof ph);
        printf("  after our retrain:\n");
        print_p2(&ph);
        CHECK_EQ_I(ph.info0_exchanged, 0);
        CHECK_EQ_I(ph.peer.v92, 1); CHECK_EQ_I(ph.peer.sr3429, 1); CHECK_EQ_I(ph.peer.allow3429, 1);
        CHECK_EQ_I(ph.peer.c1664, 1);
        CHECK_EQ_I(ph.ours.v92, 1); CHECK_EQ_I(ph.ours.c1664, 1);
        CHECK_EQ_I(ph.info1d_table17, 1);
        info0_agree(&ph.peer, 0);
    }
    cp_free(&p);
}

int main(void)
{
    errors();
    v90();
    opt_out();
    v92();
    T_REPORT("phase2");
}
