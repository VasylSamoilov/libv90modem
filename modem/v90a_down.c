/* V.90 analogue modem: the downstream sequences. See v90a.h, v90a_priv.h. */
#include <string.h>
#include "v90a_priv.h"

/* ---- the symbols as octets (v90a_octet) ---- */

void v90a_octet(v90a_t *a, uint8_t octet)
{
    a->ox_run = a->ox_at == a->now ? clk_sat_inc(a->ox_run) : 1;
    a->ox_at = a->now + 1;                  /* the tick it belongs to */
    a->ox[a->ox_at & (V90A_OX - 1)] = octet;
}

/* the octet of clock at as Ucode and sign; 0 when it is not kept */
static int ox_symbol(const v90a_t *a, uint32_t at, int *u, int *pos)
{
    int32_t age = clk_diff(a->now, at);
    uint8_t o;
    if (a->ox_at != a->now || age < 0 || age >= V90A_OX || age >= a->ox_run) return 0;
    o = a->ox[at & (V90A_OX - 1)];
    *u = (int)v90_octet_ucode(a->alaw, o);
    *pos = v90_octet_sign(o) ^ a->clr_inv;
    return 1;
}

/* symbol m from its octet, on a transparent path */
static int ox_known(const v90a_t *a, int32_t m, int *u, int *pos, int32_t *lev)
{
    uint32_t at = (uint32_t)m + a->clr_off;
    int32_t l;
    if (a->clr != 2) return 0;
    if (!ox_symbol(a, at, u, pos)) return 0;
    l = v90_ucode_linear(a->alaw, (unsigned)*u) * (1 << YF);
    *lev = *pos ? l : -l;
    return 1;
}

/* the DIL symbols m - CLR_MATCH + 1 .. m among the octets: every one equal
 * at one place (either sign for all of them), or not found */
static void ox_find(v90a_t *a, int32_t m)
{
    int lag, inv, j;
    for (inv = 0; inv < 2; inv++)
        for (lag = 0; lag + CLR_MATCH <= V90A_OX; lag++) {
            a->clr_inv = inv;
            for (j = 0; j < CLR_MATCH; j++) {
                int u, p, i = (m - j) & 63;
                if (!ox_symbol(a, a->now - (uint32_t)(lag + j), &u, &p) || u != a->dsu[i] || p != a->dsp[i]) break;
            }
            if (j < CLR_MATCH) continue;
            a->clr_off = a->now - (uint32_t)lag - (uint32_t)m;
            a->clr_n = CLR_MATCH; a->clr = 1;
            return;
        }
    a->clr_inv = 0; a->clr = -1;
}

/* DIL symbol m as octet against the one asked for. A segment counts when
 * the next one begins: Ri may have taken the place of its last symbols */
static void ox_dil(v90a_t *a, int32_t m)
{
    int u, p, i = m & 63;
    if (a->clr_no || a->clr < 0) return;
    if (a->clr == 0) {
        if (m == a->dil_m0 + CLR_MATCH - 1) ox_find(a, m);
        return;
    }
    if (a->dsf[i] && a->clr_seg) { a->clr = -1; return; }
    if (!ox_symbol(a, (uint32_t)m + a->clr_off, &u, &p) || u != a->dsu[i] || p != a->dsp[i]) a->clr_seg = 1;
    else a->clr_n++;
}

/* a data frame in data mode, bad when it is none the encoder can have sent.
 * One octet changed on the way spoils one frame, a lost packet of 20 ms 27;
 * a path no longer transparent, most of them. A line that has gone idle
 * is the loss watch's (frame_dec), a held one says nothing */
static void ox_frame(v90a_t *a, int bad)
{
    int k;
    if (v90arx_fill(&a->rx)) return;
    if (bad) {
        for (k = 0; k < 6 && a->fu[k] <= 1; k++) ;
        if (k == 6) return;
        a->clr_bad += CLR_LEAK;
        if (a->clr_bad > CLR_BAD * CLR_LEAK) { a->clr_no = 1; a->rt_due = 1; }
    } else if (a->clr_bad > 0) a->clr_bad--;
}

/* ---- the DIL as known symbols for the receiver ---- */

/* the level Ucode u arrives at in interval s, as far as the DIL has measured it */
static int32_t dil_level(const v90a_t *a, int s, int u)
{
    return a->acc.cnt[s][u] ? v90dil_acc_mean(&a->acc, s, u) : v90_ucode_linear(a->alaw, (unsigned)u) * (1 << YF);
}

int v90a__dil_known(void *ctx, int32_t m, int *u, int *pos, int32_t *lev)
{
    v90a_t *a = (v90a_t *)ctx;
    int32_t l;
    if (a->dil_m0 < 0 || m < a->dil_m0 || (a->dil_end >= 0 && m >= a->dil_end)) return ox_known(a, m, u, pos, lev);
    while (a->dil_mnext <= m) {
        int uu, pp, f = v90dil_next(&a->dil, &a->dcur, &uu, &pp);
        int i = a->dil_mnext & 63;
        a->dsu[i] = (uint8_t)uu; a->dsp[i] = (uint8_t)pp; a->dsf[i] = (uint8_t)f;
        a->dil_mnext++;
    }
    if (a->dsf[m & 63]) a->cb_seg = m;
    /* after we asked for the end of the DIL: a segment's fourth symbol is a
     * positive training symbol, Ri's is -UINFO (v90dil.h). The third one's
     * output is known by now, from this tick or an earlier one. */
    if (a->ds == D_DILEND && m == a->cb_seg + 4) {
        int32_t L = v90_ucode_linear(a->alaw, (unsigned)a->cfg.uinfo) * (1 << YF), y3;
        y3 = a->rx.nout > 0 && a->rx.out[a->rx.nout - 1].m == m - 1 ? a->rx.out[a->rx.nout - 1].y : a->ry[(m - 1) & 63];
        if (y3 < -L / 2) {
            a->ri_m0 = a->cb_seg; a->dil_end = a->cb_seg; a->t_ri = a->now;
            a->hold_until = m + V90ARX_NB;          /* until the DIL's levels have left the feedback line */
            v90arx_refeed(&a->rx, 0, -dil_level(a, (int)((m - 1) % 6), a->cfg.uinfo));      /* the fourth symbol came as Ri's */
            v90arx_hold(&a->rx, 1);
            a->ri_units = 0;
            a->ds = D_RI;
            return ox_known(a, m, u, pos, lev);
        }
    }
    *u = a->dsu[m & 63]; *pos = a->dsp[m & 63];
    /* the level it arrives at, as far as it has been measured: what the
     * decision feedback cancels (Table 1's would leave the error of a pad
     * or a robbed bit in every later symbol) */
    l = dil_level(a, (int)(m % 6), *u);
    *lev = *pos ? l : -l;
    return 1;
}

/* the receiver's constellations for a CPt / CP: its points at the levels the
 * DIL measured */
void v90a__set_cons(v90a_t *a, const v90_cp_t *cp, int32_t m)
{
    v90arx_cons_t c;
    int s, u, n;
    memset(&c, 0, sizeof c);
    for (s = 0; s < 6; s++) {
        const uint8_t *mk = cp->mask[cp->idx[s] > 5 ? 0 : cp->idx[s]];
        for (n = 0, u = 0; u < 128; u++)
            if ((mk[u >> 3] >> (u & 7)) & 1) {
                c.u[s][n] = (uint8_t)u;
                c.lv[s][n] = a->res.lv[s][u] >= 0 ? a->res.lv[s][u] : v90_ucode_linear(a->alaw, (unsigned)u) * (1 << YF);
                n++;
            }
        c.n[s] = (uint8_t)n;
    }
    v90arx_set_cons(&a->rx, &c, m);
}

/* ---- downstream ---- */

/* Jd, Jd' (V.92: Jd, Jp, Jp'): the sign of UINFO, differentially, through the
 * GPC descrambler that has run since TRN1d began (8.4.2, 8.4.3) */
int v90a__jd_sign(v90a_t *a, const v90arx_dec_t *d)
{
    int c = d->sign ^ a->jprev;
    a->jprev = d->sign;
    return v90_descramble_gpc(&a->jscr, c);
}

/* the hunt for the first sequence: its sync, then the rest of its n bits */
int v90a__jd_collect(v90a_t *a, int bit, int n)
{
    if (a->jbn == 0) {
        if (seqhunt_bit(&a->jsh, bit)) { memset(a->jb, 1, 17); a->jb[17] = 0; a->jbn = 18; }
        return 0;
    }
    a->jb[a->jbn++] = (uint8_t)bit;
    if (a->jbn < n) return 0;
    a->jbn = 0; a->jsh.ones = 0;
    return 1;
}

/* in step with the sequences, which begin with ones: 12 zeros where one
 * would begin (may: where they can come) are the end of them */
int v90a__jdp_bit(v90a_t *a, const v90arx_dec_t *d, int bit, int may)
{
    int s;
    if (a->jbn == 0 && !bit && may) {
        a->jdp_m = d->m; a->jdp_zeros = 1;
        /* the DIL begins 12 symbols on, at a data frame boundary: known from
         * here, nothing learnt while it runs */
        a->dil_m0 = d->m + 12; a->dil_mnext = a->dil_m0; a->dil_end = -1;
        v90dil_cur_init(&a->dcur);
        v90arx_hold(&a->rx, 1);
        return 0;
    }
    if (a->jdp_zeros == 0) return 0;
    if (bit) { a->jdp_zeros = 0; a->dil_m0 = -1; v90arx_hold(&a->rx, 0); return 0; }    /* a sequence after all */
    if (++a->jdp_zeros < 12) return 0;
    v90a__jdp_check(a);
    a->t_jdp = a->now;
    for (s = 0; s < 6; s++) a->sig_jd[s] = (uint32_t)v90arx_mse_slot(&a->rx, s);
    v90dil_acc_init(&a->acc);
    a->acc_on = 1;
    a->off_e = a->off_p = 0; a->off_n = a->off_run = 0;
    a->ds = D_DIL;
    return 1;
}

static void jd_bit(v90a_t *a, const v90arx_dec_t *d)
{
    int bit = v90a__jd_sign(a, d);
    if (!a->jd_ok) {
        if (v90a__jd_collect(a, bit, V90_JD_BITS) && v90_jd_parse(a->jb, V90_JD_BITS, &a->jd) == V90_JD_BITS) {
            a->jd_ok = 1; a->t_jd = a->now; a->jdp_zeros = 0;
            if (a->us == U_QUIET) ugo(a, U_SJ);                 /* 9.3.2.7: S */
        }
        return;
    }
    if (v90a__jdp_bit(a, d, bit, 1)) return;
    if (++a->jbn >= V90_JD_BITS) a->jbn = 0;
}

/* a CP of V.90 as the CPt / CPu of V.92 (Table 23: the same fields) */
void v90a__cp_to_cpu(const v90_cp_t *cp, int type, v92_cpu_t *u)
{
    memset(u, 0, sizeof *u);
    u->type = (uint8_t)type;
    u->drn = cp->drn; u->sr = cp->sr; u->ack = cp->ack; u->alaw = cp->alaw; u->ld = cp->ld;
    u->rms_ratio = cp->rms_ratio;
    u->a1 = cp->a1; u->a2 = cp->a2; u->b1 = cp->b1; u->b2 = cp->b2;
    memcpy(u->idx, cp->idx, sizeof u->idx);
    u->codec_differs = cp->codec_differs;
    memcpy(u->mask, cp->mask, sizeof u->mask);
    memcpy(u->codec_mask, cp->codec_mask, sizeof u->codec_mask);
}

/* ---- the DIL's analysis and the CPt / CP designs, as jobs ----
 *
 * Each runs a step a tick (v90dil_analyse_step, v90dil_design_step: some
 * tens of thousands of ARM instructions each; done whole they made one
 * tick of 9 M, later 1.1 M, and of 0.6 to 0.9 M): the DIL's end asks for S
 * at once, as before, and the analysis and CPt's design follow in the next
 * ticks (some 60, 8 ms); CP's design likewise from TRN2d's noise. Where a
 * result is wanted before its job is done (our S, S-bar has gone out; Ri-bar
 * has come; our SCR waited 2 s) the rest runs at once. A tick in which the
 * receiver took a step of its equaliser's design takes none. */
static void job_cpt(v90a_t *a);

void v90a__job_step(v90a_t *a)
{
    switch (a->job) {
    case JOB_DIL:
        if (v90dil_analyse_step(&a->jw.an, &a->res)) job_cpt(a);
        break;
    case JOB_CPT:
        if (v90dil_design_step(&a->jw.cp, &a->res, &a->cpt, &a->cpt_ch)) {
            a->job = JOB_NONE;
            if (a->jw.cp.k == 0 || v90_map_from_cp(&a->tmap, &a->cpt) != 0) { v90a__end(a, V90A_ERR_RATE); return; }
            if (a->pcm) { v90a__cp_to_cpu(&a->cpt, V92_UP_CPT, &a->cpt92); a->cpt_ready = 1; }   /* V.92: CPt goes out next */
        }
        break;
    case JOB_CP:
        if (v90dil_design_step(&a->jw.cp, &a->res, &a->cp, &a->cp_ch)) {
            a->job = JOB_NONE;
            if (a->jw.cp.k == 0 || v90_map_from_cp(&a->dmap, &a->cp) != 0) {
                if (rate_again(a) || v34_next(a)) { v90a__end(a, V90A_ERR_RATE); return; }
                /* nothing fits: CP with drn = 0 is the cleardown (8.5.2; V.92: CPu, 9.11) */
                a->clearing = 1; a->clear_err = V90A_ERR_RATE; a->cpus_left = CLEAR_CPS;
            }
            a->cp_ready = 1;
        }
        break;
    default:
        a->job = JOB_NONE;
        break;
    }
}

/* the rest of a job (and of the CPt design after the analysis), now */
void v90a__job_finish(v90a_t *a, int kind)
{
    while (a->job != JOB_NONE && (kind == JOB_NONE || a->job <= kind) && a->state != V90A_ENDED) v90a__job_step(a);
}

/* the analysis done: what it says, then CPt's design */
static void job_cpt(v90a_t *a)
{
    v90dil_req_t q;
    int s;
    int32_t L = v90_ucode_linear(a->alaw, (unsigned)a->cfg.uinfo) * (1 << YF);
    a->job = JOB_NONE;
    if (a->cfg.table1 || a->clr == 2) {
        int u;
        for (s = 0; s < 6; s++) for (u = 0; u < V90DIL_NU; u++) a->res.lv[s][u] = v90_ucode_linear(a->alaw, (unsigned)u) * (1 << YF);
    }
    /* UINFO itself must have arrived where training put it */
    for (s = 0; s < 6; s++) {
        int32_t d = a->res.lv[s][a->cfg.uinfo] - L;
        if (d < 0) d = -d;
        if (d > L / 4) { v90a__end(a, V90A_ERR_DIL); return; }
    }
    memset(&q, 0, sizeof q);
    q.alaw = a->alaw; q.is_cp = 0; q.z_q4 = V90A_Z_CPT;
    q.max_k = 16;                       /* CPt carries MP: 29333 bit/s at most, wide apart */
    q.max_tx_code = a->p2.info0d.max_tx_power;
    for (s = 0; s < 6; s++) q.sigma2_q8[s] = a->clr == 2 ? 0 : a->sig_jd[s];
    q.up_rates = a->up_rates;
    v90dil_design_begin(&a->jw.cp, &a->res, &q, &a->cpt, &a->cpt_ch);
    a->job = JOB_CPT;
}

/* enough of the DIL: S, S-bar to end it (9.3.2.10), and what it says, CPt
 * (as jobs) */
void v90a__dil_finish(v90a_t *a)
{
    a->acc_on = 0;
    if (a->clr != 1 || a->clr_seg || a->clr_n < V90DIL_PASS) a->clr = -1;
    else a->clr = 2;
    a->dil_passes = v90dil_acc_min(&a->acc);
    v90dil_analyse_begin(&a->jw.an, &a->acc, a->alaw, a->cfg.uinfo, &a->res);
    a->job = JOB_DIL; a->job_new = 1;
    a->t_dil_end = a->now;
    a->ds = D_DILEND;
}

/* Some digital peers send Ri before hearing our S/S-bar. A click can
 * invert the fourth symbol, so keep learning normally until the next
 * +++--- unit confirms the transition. Leave the first three references
 * (identical in DIL and Ri) and remove only samples we counted. */
static int early_ri(v90a_t *a)
{
    int32_t m = a->seg_m;
    int32_t h = v90_ucode_linear(a->alaw, (unsigned)a->cfg.uinfo) * (1 << YF) / 2;
    int k;
    if (m - a->dil_m0 < V90DIL_PASS || a->ry[(m + 3) & 63] >= -h) return 0;
    for (k = 0; k < 3; k++) if (a->ry[(m + k) & 63] <= h) return 0;
    for (k = 6; k < 12; k++) if ((a->ry[(m + k) & 63] > 0) != (k < 9)) return 0;
    for (k = 3; k < 11; k++) {
        int i = (m + k) & 63;
        if (a->cfg.slip_watch) {
            int j = (m + k) & (V90A_SWR - 1);
            if (!(a->swr_k[j] & V90A_SWR_ON)) continue;
            a->swr_k[j] = 0;
        }
        v90dil_acc_sub(&a->acc, (m + k) % 6, a->dsu[i], a->dsp[i], a->ry[i]);
    }
    return v90dil_acc_min(&a->acc) >= 2;
}

/* The DIL's signs are the ones asked for (V.90 8.4.1), and a segment begins
 * with three positive references at UINFO. The first of all negative, and
 * all three at their level with the receiver turned round: TRN1d (8.4.5),
 * which the receiver learnt the line's polarity from, came inverted (Jd is
 * differential and does not show it). */
static void dil_polarity(v90a_t *a)
{
    int32_t h = v90_ucode_linear(a->alaw, (unsigned)a->cfg.uinfo) * (1 << YF) / 2, y[4], old;
    int32_t m0 = a->dil_m0;
    int k, n;
    if (!a->rx.hold || a->ry[m0 & 63] >= -h) return;
    for (k = 0; k < 3; k++) if (a->dsu[(m0 + k) & 63] != a->cfg.uinfo || !a->dsp[(m0 + k) & 63]) return;
    n = v90arx_invert(&a->rx, m0, h / 2, y, 4);
    for (k = 0; k < 3 && k < n; k++) {
        int32_t mm = m0 + k;
        int i = mm & 63, s = (int)(mm % 6);
        old = a->ry[i]; a->ry[i] = y[k];
        if (a->acc.cnt[s][a->cfg.uinfo] == 0) continue;     /* (left out by the slip watch) */
        v90dil_acc_sub(&a->acc, s, a->cfg.uinfo, 1, old);
        (void)v90dil_acc_add(&a->acc, s, a->cfg.uinfo, 1, y[k]);
        if (a->cfg.slip_watch) a->swr_y[mm & (V90A_SWR - 1)] = y[k];
    }
}

/* The far end sends something else than the DIL asked for (Ri, MP): the
 * symbols are as far from the ones asked for as from nothing. A pad of 6 dB
 * makes a quarter of the power, a click or a lost packet passes */
static int dil_off(v90a_t *a, int32_t m, int32_t y)
{
    int32_t l = v90_ucode_linear(a->alaw, a->dsu[m & 63]) * (1 << YF);
    int64_t e = (int64_t)y - (a->dsp[m & 63] ? l : -l);
    a->off_e += (uint64_t)(e * e); a->off_p += (uint64_t)((int64_t)l * l);
    if (++a->off_n < DIL_OFF_SYMS) return 0;
    a->off_run = 2 * a->off_e > a->off_p ? a->off_run + 1 : 0;
    a->off_e = a->off_p = 0; a->off_n = 0;
    return a->off_run >= DIL_OFF_RUN;
}

static void dil_dec(v90a_t *a, const v90arx_dec_t *d)
{
    int32_t m = d->m;
    if (a->cfg.slip_watch) a->swr_k[m & (V90A_SWR - 1)] = 0;     /* (below: what it counts) */
    if (a->dil_m0 < 0 || m < a->dil_m0 || (a->dil_end >= 0 && m >= a->dil_end)) return;
    if (a->acc_on) ox_dil(a, m);
    if (a->dsf[m & 63]) {
        int mn = a->acc_on ? v90dil_acc_min(&a->acc) : 0;
        a->seg_m = m;
        /* every level measured twice: the receiver may learn again, on
         * those levels (at 100 ppm what the band edge aliases turns by a
         * fifth of a sample in one pass) */
        if (a->acc_on && mn >= 2 && a->rx.hold) v90arx_hold(&a->rx, 0);
        if (a->acc_on && (mn >= DIL_MIN || (a->clr == 1 && a->clr_n >= V90DIL_PASS && mn >= 2))) { v90a__dil_finish(a); if (a->state == V90A_ENDED) return; }
    }
    if (a->acc_on && dil_off(a, m, d->y)) { v90a__end(a, V90A_ERR_DIL); return; }
    if (a->acc_on && !a->pcm && m == a->seg_m + 11 && early_ri(a)) {
        int k;
        for (k = 3; k < 12; k++) {      /* the DIL's symbols were fed back, Ri's came (+++---) */
            int32_t l = dil_level(a, (int)((a->seg_m + k) % 6), a->cfg.uinfo);
            v90arx_refeed(&a->rx, 11 - k, k % 6 < 3 ? l : -l);
        }
        a->clr_seg = 0;
        v90a__dil_finish(a);
        a->ri_m0 = a->dil_end = a->seg_m; a->t_ri = a->now;
        a->hold_until = m + V90ARX_NB;
        v90arx_hold(&a->rx, 1);
        a->ri_units = 1;    /* the second unit, as in ri_dec */
        a->ds = D_RI;
        return;
    }
    /* the slip watch on: a symbol off by more than its level and far off
     * (8 sigma: the other sign, a slip the watch has yet to find, some 24
     * symbols) is not counted, or the level its next symbols are known at
     * would be the slip's (a 6 dB pad, the most a line takes off, is half
     * a level) */
    if (a->cfg.slip_watch) {
        int64_t e2 = (int64_t)d->e * d->e, l = (int64_t)d->y - d->e;
        if (e2 > l * l && e2 > 64 * v90arx_sw_gate(&a->rx)) return;
    }
    if (a->acc_on && v90dil_acc_add(&a->acc, d->slot, a->dsu[m & 63], a->dsp[m & 63], d->y) && a->cfg.slip_watch) {
        int i = (int)(m & (V90A_SWR - 1));
        a->swr_y[i] = d->y;
        a->swr_k[i] = (uint16_t)(V90A_SWR_ON | (unsigned)d->slot << 8 | (a->dsp[m & 63] ? 0x80u : 0u) | a->dsu[m & 63]);
    }
    if (a->acc_on && m == a->dil_m0 + 2) dil_polarity(a);
}

void v90a__slip_found(v90a_t *a, int32_t m0, int n)
{
    int32_t m;
    for (m = m0; a->acc_on && m < m0 + n; m++) {     /* (the DIL's sums, while it counts) */
        int i = (int)(m & (V90A_SWR - 1));
        unsigned k = a->swr_k[i];
        if (!(k & V90A_SWR_ON)) continue;
        v90dil_acc_sub(&a->acc, (int)(k >> 8) & 7, (int)(k & 127), (k & 0x80u) != 0, a->swr_y[i]);
        a->swr_k[i] = 0;
    }
    supnote(&a->note, SUPR_V90A_SLIP, SUPA_REPAIR, CEV_FRAMES, 0);
}

void v90a__jdp_check(v90a_t *a)
{
    int c;
    if (!a->cfg.slip_watch) return;
    memset(a->swr_k, 0, sizeof a->swr_k);      /* the DIL's records begin */
    c = (int)(((a->dil_m0 % 6) + 6) % 6);
    if (c == 0) return;
    c = c > 3 ? 6 - c : -c;             /* (-3 .. 2, as v90arx_renumber takes it) */
    v90arx_renumber(&a->rx, c);
    a->jdp_m += c; a->dil_m0 += c; a->dil_mnext = a->dil_m0;
    supnote(&a->note, SUPR_V90A_SLIP, SUPA_REPAIR, CEV_FRAMES, 0);
}

static void ri_dec(v90a_t *a, const v90arx_dec_t *d)
{
    int32_t m = d->m;
    int k, r = 0;
    if (a->hold_until >= 0 && m >= a->hold_until) { v90arx_hold(&a->rx, 0); a->hold_until = -1; }
    if ((m - a->ri_m0) % 6 != 5 || m < a->ri_m0 + 11) return;   /* the first unit had a DIL symbol fed back */
    for (k = 0; k < 6; k++) r += a->rsg[(m - 5 + k) & 63] == (k < 3);
    if (r >= 5) { if (++a->ri_units >= 2 && a->pcm) a->ri_seen = 1; return; }
    if (r <= 1 && a->ri_units >= 2) {
        /* Ri-bar, 24 T; TRN2d after it with CPt's constellations (8.6.5) */
        v90a__job_finish(a, JOB_CPT);
        if (a->state == V90A_ENDED) return;
        a->ribar_m0 = m - 5; a->m_trn2d = a->ribar_m0 + 24; a->t_ribar = a->now;
        a->ribar_seen = 1;
        v90a__set_cons(a, &a->cpt, a->m_trn2d);
        /* the DIL's levels are measured: from here the equaliser leaves the
         * band edge's turning image out (v90arx_edge), TRN2d's noise, which
         * CP is designed on, included */
        v90arx_edge(&a->rx, 1);
        v90arx_timing_hold(&a->rx, 0);
        v90adec_init(&a->dec, &a->tmap);
        v90_scr_init(&a->dscr);
        a->mbn = a->msh.ones = 0; a->got_mp = a->got_mpa = a->after_mp = a->got_ed = 0;
        a->trn2d_syms = 0;
        if (a->pcm) {
            /* a Phase 4: its first CPd must carry all three parts */
            v92aseq_init(&a->aseq); a->got_suvd = a->got_cpd = a->got_ack = 0;
        }
        a->ds = D_TRAIN;
    }
}

/* CP from the noise the receiver shows on TRN2d (a job) */
static void design_cp(v90a_t *a)
{
    v90dil_req_t q;
    int s;
    memset(&q, 0, sizeof q);
    q.alaw = a->alaw; q.is_cp = 1; q.z_q4 = a->cfg.z_q4;
    q.max_tx_code = a->p2.info0d.max_tx_power;
    q.max_power = a->cpt_ch.power > 0x7fffffffu ? 0xffffffffu : 2 * a->cpt_ch.power;    /* 8.5.2: 3 dB */
    /* data mode shows up to 1.4 times the error of TRN2d (measured): the noise
     * taken as 5/3 of what TRN2d shows */
    for (s = 0; s < 6; s++) {
        uint64_t v = (uint64_t)v90arx_mse_slot(&a->rx, s) * 5 / 3;
        q.sigma2_q8[s] = v > 0xffffffffu ? 0xffffffffu : (uint32_t)v;
        a->dsn[s] = q.sigma2_q8[s];         /* what the receiver's watch compares with */
    }
    /* (transparent: any two codes are told apart, without a sign for level 0) */
    if (a->clr == 2) { q.z_q4 = 1; for (s = 0; s < 6; s++) q.sigma2_q8[s] = 0; }
    q.rates = a->jd.rates; q.max_bps = a->cfg.max_rx_bps; q.up_rates = a->up_rates;
    v90a__job_finish(a, JOB_NONE);            /* (none is under way by now) */
    if (a->state == V90A_ENDED) return;
    v90dil_design_begin(&a->jw.cp, &a->res, &q, &a->cp, &a->cp_ch);
    a->job = JOB_CP; a->job_new = 1;
}

static void deliver(v90a_t *a, const uint8_t *bits, int n)
{
    linecopy_t *copy = a->cfg.copy;
    int i, e;
    if (!a->cfg.putbit) return;
    if (copy && copy->lag) {                    /* (known only between samples: the same for the frame) */
        for (i = 0; i < n; i++) a->cfg.putbit(a->cfg.user, linecopy_bit(copy, bits[i]));
        return;
    }
    for (i = 0; copy && i < n; i = e) {
        uint32_t w = 0;                         /* bit 0 the last */
        int j;
        e = n - i < 32 ? n : i + 32;
        for (j = i; j < e; j++) w = w << 1 | bits[j];
        linecopy_word(copy, w, e - i);
    }
    for (i = 0; i < n; i++) a->cfg.putbit(a->cfg.user, bits[i]);
}

/* one MP bit (TRN2d, MP, MP', Ed: descrambled) */
static void mp_bit(v90a_t *a, int bit)
{
    if (a->mbn > 0) {
        a->mb[a->mbn++] = (uint8_t)bit;
        if (a->mbn == V90_MP0_BITS || a->mbn == V90_MP1_BITS) {
            v90_mp_t mp;
            int r = v90_mp_parse(a->mb, a->mbn, &mp);
            if (r > 0) {
                a->mp = mp;
                if (mp.ack) a->got_mpa = 1; else a->got_mp = 1;
                a->after_mp = 1;
                if (a->t_mp == CLK_NONE) a->t_mp = a->now;
                a->mbn = 0; a->msh.ones = 0;
                if (mp.max_rate == 0) v90a__end(a, a->clearing ? V90A_ERR_HANGUP : V90A_ERR_CLEARDOWN);   /* 9.7 */
            } else if (r != V90_ERR_SHORT || a->mbn >= V90_MP1_BITS) {
                a->mbn = 0; a->msh.ones = 0;
            }
        }
        return;
    }
    if (seqhunt_bit(&a->msh, bit)) { memset(a->mb, 1, 17); a->mb[17] = 0; a->mbn = 18; }
}

/* ---- the data frame found again after a slip (v90a_ff_t) ---- */

#define FF_ONES    7                /* never in HDLC but in an abort; random bits: once in 256 */
#define FF_ARMED   32768            /* so many bits without them: the data is HDLC */
#define FF_LOOK    2048             /* FF_HITS of them in so many bits: out of step, or a burst of errors */
#define FF_HITS    3
#define FF_BITS    4096             /* judged by so many bits a place: 16 expected at a wrong one,
                                       none with a probability of 1.1E-7 */
#define FF_WRONG   4                /* at least so many at each of the five others */
#define FF_ROUNDS  8                /* then it is something else */
#define FF_SETTLE  18               /* symbols: three frames for the sign rules and the descrambler */

/* the seven ones among n bits; *run the ones in a row so far */
static int ff_count(const uint8_t *bits, int n, int16_t *run)
{
    int i, c = 0, r = *run;
    for (i = 0; i < n; i++) {
        r = bits[i] ? r + 1 : 0;
        if (r == FF_ONES) c++;
    }
    *run = (int16_t)(r > 2 * FF_ONES ? FF_ONES + 1 : r);
    return c;
}

static void ff_round(v90a_ff_t *f)
{
    memset(f->hits, 0, sizeof f->hits);
    f->n = 0;
}

/* a data frame as decoded at our place */
static void ff_own(v90a_t *a, const uint8_t *bits, int D)
{
    v90a_ff_t *f = &a->ff;
    int c = ff_count(bits, D, &f->run_own);
    if (f->on) return;
    if (c == 0 && f->hits_own == 0) { if (f->clean < FF_ARMED) f->clean += D; return; }
    if (f->clean < FF_ARMED) { f->clean = 0; return; }
    f->hits_own = (int16_t)(f->hits_own + c); f->n_own += D;
    if (f->hits_own >= FF_HITS) {
        f->hits_own = 0; f->n_own = 0;
        f->on = FF_ROUNDS; f->skip = FF_SETTLE;
        memset(f->st, 0, sizeof f->st); memset(f->run, 0, sizeof f->run);
        for (c = 0; c < 6; c++) v90_scr_init(&f->dscr[c]);
        ff_round(f);
    } else if (f->n_own >= FF_LOOK) { f->hits_own = 0; f->n_own = 0; }
}

/* our frames begin at place s from the next symbol on */
static void ff_move(v90a_t *a, int s)
{
    int c = s <= 3 ? -s : 6 - s;    /* the numbers move, so that a frame begins at a multiple of six as before */
    v90arx_renumber(&a->rx, c);
    a->clr_off -= (uint32_t)c;
    v90adec_state(&a->dec, a->ff.st[s], 1);
    a->dscr = a->ff.dscr[s];
    a->dly_cnt = 0; a->rd_frames = 0; a->clr_bad = 0;
    a->deg_frames = a->col_frames = 0;
    supnote(&a->note, SUPR_V90A_SLIP, SUPA_REPAIR, CEV_FRAMES, 0);
}

/* a symbol of data mode while the search is on: it ends a frame of one of
 * the six places. 1: our frames have moved, the next symbol begins one */
static int ff_symbol(v90a_t *a, int k)
{
    v90a_ff_t *f = &a->ff;
    uint8_t bits[V90_MAX_D], u[6], p[6], own[8];
    int D = a->dec.D, s = (k + 1) % 6, i, good = -1, wrong = 0;
    for (i = 0; i < 6; i++) { u[i] = f->u[(s + i) % 6]; p[i] = f->p[(s + i) % 6]; }
    v90adec_state(&a->dec, own, 0);
    v90adec_state(&a->dec, f->st[s], 1);
    (void)v90adec_frame(&a->dec, u, p, bits);
    v90adec_state(&a->dec, f->st[s], 0);
    v90adec_state(&a->dec, own, 1);
    v90_descramble_gpc_bits(&f->dscr[s], bits, D);
    i = ff_count(bits, D, &f->run[s]);
    if (f->skip > 0) { f->skip--; return 0; }
    f->hits[s] = (int16_t)(f->hits[s] + i);
    if (s == 0) f->n += D;
    if (f->n < FF_BITS) return 0;
    for (i = 0; i < 6; i++) {
        if (f->hits[i] == 0) good = good < 0 ? i : 6;
        else if (f->hits[i] >= FF_WRONG) wrong++;
    }
    if (good == 0 && wrong == 5) { f->on = 0; return 0; }           /* errors only, no slip */
    if (good > 0 && good < 6 && wrong == 5) {
        if (good != s) return 0;                                    /* (at the end of a frame of its own) */
        f->on = 0;
        ff_move(a, s);
        return 1;
    }
    ff_round(f);
    if (--f->on == 0) f->clean = 0;
    return 0;
}

/* a whole data frame of the downstream */
static void frame(v90a_t *a, int32_t m0)
{
    uint8_t bits[V90_MAX_D];
    int D = a->dec.D, i, ones = 0;
    int bad = v90adec_frame(&a->dec, a->fu, a->fp, bits) < 0;
    v90_descramble_gpc_bits(&a->dscr, bits, D);
    if (a->ds != D_DATA) for (i = 0; i < D; i++) ones += bits[i];
    switch (a->ds) {
    case D_TRAIN:
        if (a->pcm && a->after_mp != 3) { v90a__train92(a, bits, D, m0); break; }
        if (a->after_mp == 2) {
            if (ones == 0) {
                /* Ed (8.6.2): two frames of zeros after an MP, acknowledging or not; B1d after them */
                a->got_ed = 1; a->t_ed = a->now;
                a->m_b1d = m0 + 12;
                v90a__set_cons(a, &a->cp, a->m_b1d);
                a->after_mp = 3;
                return;
            }
            a->after_mp = 0;
        } else if (a->after_mp == 3) {
            /* the second frame of Ed: B1d next, everything from zero (8.6.1) */
            v90adec_init(&a->dec, &a->dmap);
            v90_scr_init(&a->dscr);
            a->b1d_frames = a->b1d_bad = 0;
            a->ds = D_B1D;
            return;
        }
        for (i = 0; i < D && a->state != V90A_ENDED; i++) mp_bit(a, bits[i]);
        if (a->t_mp == CLK_NONE && a->mbn == 0) {
            /* TRN2d: scrambled ones, the descrambler in step from the start */
            a->trn2d_frames++;
            if (ones != D) a->trn2d_bad++;
        }
        if (a->after_mp == 1) a->after_mp = 2;
        break;
    case D_B1D:
        /* data mode's input power: TRN2d's, which came at CPt's power, by the
         * two designs' own powers. The mean itself holds TRN2d's beyond B1d */
        if (a->b1d_frames == 0)
            a->mse_ref = (uint64_t)a->rx.pq * (a->cpt_ch.power ? ((uint64_t)a->cp_ch.power << 16) / a->cpt_ch.power : 1u << 16) >> 16;
        a->b1d_bad += D - ones;
        if (++a->b1d_frames >= 48) {
            if (a->b1d_bad * 8 > 48 * D) { a->clr_no |= a->clr == 2; v90a__end(a, V90A_ERR_B1D); return; }
            a->ds = D_DATA; a->rx_ready = 1;
            a->down_rate = (a->cp.drn + 20) * 4000 / 3;
            if (a->state == V90A_P4) a->since_auto = AUTO_GRACE;
            if (a->down_rate > a->best_rate) a->best_rate = a->down_rate;
            a->rd_frames = 0; a->bad_syms = 0;
            a->deg_frames = a->good_frames = 0;
            a->dly_cnt = 0;
            memset(&a->ff, 0, sizeof a->ff);
        }
        break;
    case D_DATA: {
        /* Rd (8.6.4): the largest point of every interval, + + + - - - or
         * the inverse. Delivery runs two frames late so that Rd is never
         * handed on as data. */
        int k, pol = 0;
        if (a->clr == 2) ox_frame(a, bad);
        ff_own(a, bits, D);
        for (k = 0; k < 6; k++) if (a->fu[k] != a->dmap.C[k][0]) break;
        if (k == 6) {
            int p = 1, q = 1;
            for (k = 0; k < 6; k++) { if (a->fp[k] != (k < 3)) p = 0; if (a->fp[k] != (k >= 3)) q = 0; }
            pol = p ? 1 : q ? -1 : 0;
        }
        if (pol && (a->rd_frames == 0 || pol == a->rd_pol)) { a->rd_pol = pol; a->rd_frames++; }
        else a->rd_frames = 0;
        /* (a lost receiver decides anything; #29: the hunt found Rd) */
        if (a->rd_frames >= 2 && (a->reneg_ours == 4 ? a->rx.hunt_got != 0 : !a->col_frames)) {
            /* 9.6.2.2: the digital modem renegotiates; S, S-bar, CP from us.
             * V.92 (9.8.2.2): our Ru waits for its Rd-bar. Of the two frames
             * held back the newer is the first Rd; the older is data (unless
             * Rd ran on while the receiver was lost, rd_frames > 2) and goes
             * on now, as B1d starts the delay afresh */
            if (a->rd_frames == 2 && a->dly_cnt >= 2) {
                k = a->dly_pos & 1;
                deliver(a, a->dly[k], a->dly_n[k]);
            }
            a->rx_ready = 0; a->tx_ready = 0;
            a->rd_units = 2;
            if (!a->pcm && a->reneg_ours) { if (a->state != V90A_RENEG) { a->state = V90A_RENEG; a->t = 0; } }
            else if (!a->pcm) { a->state = V90A_RENEG; a->t = 0; go_s(a); }
            else if (a->state != V90A_RENEG) { a->state = V90A_RENEG; a->t = 0; }
            a->ds = D_RD;
            return;
        }
        k = a->dly_pos & 1;
        if (a->dly_cnt >= 2) deliver(a, a->dly[k], a->dly_n[k]);
        memcpy(a->dly[k], bits, (size_t)D);
        a->dly_n[k] = (uint8_t)D;
        a->dly_pos ^= 1;
        if (a->dly_cnt < 2) a->dly_cnt++;
        break;
    }
    default:
        break;
    }
}

static void frame_dec(v90a_t *a, const v90arx_dec_t *d)
{
    int32_t mref = a->ds == D_TRAIN ? a->m_trn2d : a->m_b1d, k;
    if (d->m < mref) return;
    k = (d->m - mref) % 6;
    a->fu[k] = d->ucode; a->fp[k] = d->sign;
    if (a->ds == D_TRAIN && ++a->trn2d_syms == TRN2D_MEAS && !a->cp_ready) {
        /* (#29) the click renegotiation: the line as it was, CP as it was */
        if (a->reneg_ours == 4) a->cp_ready = 1; else design_cp(a);
    }
    if (a->ds == D_DATA && !a->clearing) {
        /* the downstream gone: the equaliser's input 12 dB under what it was
         * for 0.5 s (its error says nothing: with nothing coming in, the
         * decision feedback goes on deciding its own echo). Our cleardown
         * takes about 0.65 s and still ends CLEARDOWN_OURS when the far
         * signal is already gone (CALL-B3) */
        if ((uint64_t)a->rx.pq < a->mse_ref / 16) { if (++a->bad_syms > LOSS_SYMS) a->rt_due = 3; }
        else a->bad_syms = 0;
    }
    if (a->ds == D_DATA) {
        a->ff.u[k] = d->ucode; a->ff.p[k] = d->sign;
        if (a->ff.on && ff_symbol(a, k)) return;
    }
    if (k == 5) {
        frame(a, d->m - 5);
        if (a->ds == D_DATA && a->state == V90A_DATA) v90a__line_watch(a);
        else if (a->reneg_ours == 4 && a->state == V90A_RENEG) v90a__click_watch(a);     /* (#29) */
    }
}

/* the digital modem's Rd, Rd-bar in a renegotiation: TRN2d (CPt's points),
 * then MP ... as in Phase 4 */
static void rd_dec(v90a_t *a, const v90arx_dec_t *d)
{
    int32_t m = d->m;
    int k, p = 0, q = 0;
    if ((m - a->m_b1d) % 6 != 5) return;
    for (k = 0; k < 6; k++) {
        int s = a->rsg[(m - 5 + k) & 63];
        p += s == (k < 3); q += s == (k >= 3);
    }
    if ((a->rd_pol > 0 ? q : p) >= 5) {
        a->m_trn2d = m - 5 + 24;
        v90a__set_cons(a, &a->cpt, a->m_trn2d);
        v90adec_init(&a->dec, &a->tmap);
        v90_scr_init(&a->dscr);
        a->mbn = a->msh.ones = 0; a->got_mp = a->got_mpa = a->after_mp = a->got_ed = 0;
        a->trn2d_syms = TRN2D_MEAS;     /* CP stays as it was */
        if (a->reneg_ours) { a->trn2d_syms = 0; a->cp_ready = 0; }   /* ours: designed on TRN2d's noise */
        if (a->pcm) {
            /* 9.8.2.2.2: Ru on our next data frame boundary; the CPd in
             * use stays (v92aseq_restart) */
            v92aseq_restart(&a->aseq); a->got_suvd = a->got_cpd = a->got_ack = 0;
            if (a->us == P_DATA) a->ru_due = 1;
        }
        a->ds = D_TRAIN;
    }
}

/* 2^30 symbols into the call: the symbol numbers back (v90arx_rebase) */
void v90a__rebase(v90a_t *a)
{
    v90arx_rebase(&a->rx);
    a->clr_off += CLK_REBASE;
    a->jdp_m = clk_back(a->jdp_m);
    a->dil_m0 = clk_back(a->dil_m0); a->dil_end = clk_back(a->dil_end); a->dil_mnext = clk_back(a->dil_mnext);
    a->seg_m = clk_back(a->seg_m); a->cb_seg = clk_back(a->cb_seg);
    a->ri_m0 = clk_back(a->ri_m0); a->ribar_m0 = clk_back(a->ribar_m0);
    a->m_trn2d = clk_back(a->m_trn2d); a->m_b1d = clk_back(a->m_b1d); a->hold_until = clk_back(a->hold_until);
}

void v90a__on_dec(v90a_t *a, const v90arx_dec_t *d)
{
    a->ry[d->m & 63] = d->y; a->rsg[d->m & 63] = d->sign;
    switch (a->ds) {
    case D_JD: if (a->pcm) v90a__jd92_bit(a, d); else jd_bit(a, d); break;
    case D_DIL: case D_DILEND: dil_dec(a, d); break;
    case D_RI: ri_dec(a, d); break;
    case D_TRAIN: case D_B1D: case D_DATA: frame_dec(a, d); break;
    case D_RD: rd_dec(a, d); break;
    default: break;
    }
}
