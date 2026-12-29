/* The primary channel of V.34's half-duplex mode: phase 3's training
 * (12.3), then blocks of data, each behind its own S, S-bar, PP and B1
 * (12.5). The signal is V.34's own, so the modulator, receiver, encoder and
 * decoder are the library's; here are the two symbol rates its duplex modems
 * do not use, and a receiver that is left and taken up again block by block:
 * the taps, level and clock rate found at the end of a training are kept,
 * and every block starts from them, whatever the one before ended in. */
#include <string.h>
#include "fp34_priv.h"
#include "fp34_tabs.h"
#include "../modem/v34sr.h"
#include "../modem/p2common.h"

static const v34_cfg_t no_cfg;

static int mod_init(v34mod_t *m, const fp34_line *l, int level)
{
    int s = p2_sr[l->sr], d = p2_car[l->sr][l->hi][0], e = p2_car[l->sr][l->hi][1], g;
    if (s != 2743 && s != 2800) return v34mod_init(m, s, d, e, l->preemph, level, l->pwr_red);
    /* the carriers are those of 3000 (Table 2): begin with that */
    if (v34mod_init(m, 3000, d, e, 0, level, l->pwr_red) != 0 || l->preemph > 10) return -1;
    m->sym_rate = s;
    m->dph = (uint32_t)((((uint64_t)v34sr_num(s) * (uint32_t)d) << 32) / ((uint64_t)8000 * (uint32_t)v34sr_den(s) * (uint32_t)e));
    if (s == 2743) { m->rrc = &fp34_rrc_2743[0][0]; m->a = 12; m->b = 35; }
    else { m->rrc = &fp34_rrc_2800[0][0]; m->a = 7; m->b = 20; }
    m->acc = m->b;
    if (l->preemph) {
        m->pre = s == 2743 ? fp34_pre_2743[l->preemph - 1] : fp34_pre_2800[l->preemph - 1];
        g = s == 2743 ? fp34_pre_gain_2743[l->preemph - 1][l->hi] : fp34_pre_gain_2800[l->preemph - 1][l->hi];
        m->gain = (int32_t)(((int64_t)m->gain * g) >> 12);
    }
    return 0;
}

unsigned fp34_ratemask(int sr, int max, int c1664)
{
    unsigned m = 0;
    int n;
    for (n = 1; n <= 14 && n * 2400 <= max; n++) {
        v34_map_t map;
        if (v34_map_params((unsigned)p2_sr[sr], (unsigned)n * 2400, 0, &map) == 0 && (c1664 || map.L <= 960))
            m |= 1u << (n - 1);
    }
    return m;
}

/* ---- transmitter ---- */

static void go(fp34_pctx_t *t, int sig) { t->sig = sig; t->n = 0; }

/* the block's bits, and scrambled ones behind its end */
static int next_bit(void *user)
{
    fp34_pctx_t *t = user;
    int b = t->ending ? -1 : t->get(t->user);
    if (b < 0) { t->ending = 1; return 1; }
    return b;
}

int fp34_pctx_start(fp34_pctx_t *t, const fp34_line *l, int level, int trn_syms, const v34_cfg_t *c,
                    int (*get)(void *), void *user)
{
    int s = p2_sr[l->sr];
    memset(t, 0, sizeof *t);
    if (mod_init(&t->mod, l, level) != 0) return -1;
    t->trn_syms = trn_syms; t->poly = c->scrambler;
    t->get = get; t->user = user;
    t->ones_end = (int32_t)((int64_t)35 * v34sr_num(s) / (1000 * v34sr_den(s))) + 1;    /* 12.5.3.1 */
    t->gain = 16384;
    if (!trn_syms) {
        if (v34_params_init(&t->par, c) != 0) return -1;
        t->gain = (int32_t)v34_gain_q14(t->par.energy_tx_q8);
    } else if (l->trn16) t->gain = (int32_t)v34_gain_q14(V34_ENERGY_16PT_Q8);
    v34_tmod_init(&t->tmod, t->poly, trn_syms && l->trn16 ? 16 : 4);
    t->sil = FP34_MS(70) - v34mod_lead(s, l->preemph);          /* 70 ms on the line */
    t->sig = PCT_SIL;
    return 0;
}

static void tx_symbol(fp34_pctx_t *t, int32_t *re, int32_t *im)
{
    v34_pt_t pt;
    int32_t n = t->n++;
    *re = *im = 0;
    switch (t->sig) {
    case PCT_S:
        v34_s(n, V34_S_LEN, re, im);
        if (n == V34_S_LEN - 1) go(t, PCT_SBAR);
        return;
    case PCT_SBAR:
        v34_sbar(n, re, im);
        if (n == V34_SBAR_LEN - 1) go(t, PCT_PP);
        return;
    case PCT_PP:
        v34_pp(n, re, im);
        if (n < V34_PP_LEN - 1) return;
        if (t->trn_syms) go(t, PCT_TRN);
        else { v34_tx_init(&t->vtx, &t->par, next_bit, t); go(t, PCT_DATA); }
        return;
    case PCT_TRN:
        pt = v34_tmod_trn(&t->tmod);
        if (n >= t->trn_syms - 1) go(t, PCT_TAIL);
        break;
    case PCT_DATA:
        if (!v34_tx_in_b1(&t->vtx)) t->began = 1;
        v34_tx_symbol(&t->vtx, &pt, NULL);
        if (t->ending && ++t->ones >= t->ones_end) go(t, PCT_TAIL);
        break;
    case PCT_TAIL:              /* the pulse filter runs out */
        if (n >= V34MOD_NT / 2 + 5) go(t, PCT_OFF);
        return;
    default:
        return;
    }
    *re = (pt.re * t->gain) / 512; *im = (pt.im * t->gain) / 512;
}

int16_t fp34_pctx_tick(fp34_pctx_t *t)
{
    if (t->sig == PCT_OFF) return 0;
    if (t->sig == PCT_SIL) {
        if (--t->sil > 0) return 0;
        go(t, PCT_S);
    }
    if (v34mod_due(&t->mod)) {
        int32_t re, im;
        tx_symbol(t, &re, &im);
        v34mod_put(&t->mod, re, im);
    }
    return v34mod_tick(&t->mod);
}

/* ---- receiver ---- */

void fp34_pcrx_init(fp34_pcrx_t *r, const fp34_line *l, int src_calling, void (*put)(void *, int), void *user)
{
    memset(r, 0, sizeof *r);
    r->sr = p2_sr[l->sr];
    r->car_num = p2_car[l->sr][l->hi][0]; r->car_den = p2_car[l->sr][l->hi][1];
    r->trn_syms = (int32_t)((int64_t)l->trn_len * 35 * v34sr_num(r->sr) / (1000 * v34sr_den(r->sr)));
    r->poly = (uint8_t)(src_calling ? V34_GPC : V34_GPA);
    r->c = no_cfg; r->put = put; r->user = user;
    r->mode = PCR_OFF;
}

/* S comes after 70 ms of silence, and before that is the far end's tone,
 * which must not be taken for it: the silence is waited for first. level:
 * that tone's */
void fp34_pcrx_wait(fp34_pcrx_t *r, int level)
{
    qamrx_init(&r->up.rx, r->sr, r->car_num, r->car_den);
    r->fast = r->loud = (int32_t)((int64_t)level * level / 64);
    r->quiet = 0; r->armed = 0;
    r->mode = PCR_WAIT_S;
}

void fp34_pcrx_block(fp34_pcrx_t *r, const v34_cfg_t *c)
{
    qamrx_t *q = &r->up.rx;
    r->c = *c;
    q->pw = r->kpw;
    qamrx_sync_eq(q, 0, r->kcr, r->kci, r->kfreq);
    q->t_integ = r->kt;
    r->up.zpw = 0;
    sres_init(&r->sres);
    sdet_init(&r->sdet, r->sr, r->car_num, r->car_den);
    r->late = 0; r->slow = 0; r->b1_bad = 0; r->quiet = 0; r->dmse = r->smse = r->nmse = 0; r->got_data = 0; r->n = 0;
    r->mode = PCR_SRES;
}

static void keep(fp34_pcrx_t *r)
{
    const qamrx_t *q = &r->up.rx;
    qamrx_get_eq(q, r->kcr, r->kci, &r->kfreq);
    r->kt = q->t_integ; r->kmse = q->mse > 0 ? q->mse : 1;    /* (a line without noise rounds to 0) */
}

/* in samples x 256 */
static int32_t syms_q8(const fp34_pcrx_t *r, int half_syms)
{
    return (int32_t)(((int64_t)half_syms * 4000 * 256 * v34sr_den(r->sr)) / v34sr_num(r->sr));
}

/* S leaves the clock and the carrier a few degrees out, which the loops would
 * take most of PP to mend, their rates disturbed. PP is known, repeats every
 * 48 symbols and is flat over the band: over one period the received symbols
 * against its upper and its lower half give two phases, whose difference is
 * the timing (the halves' centres are half a symbol rate apart) and whose
 * mean is the carrier's. Both put right at once */
static void pp_correct(fp34_pcrx_t *r)
{
    qamrx_t *q = &r->up.rx;
    int64_t a[4];
    int32_t tau;
    uint32_t pu, pv;
    int k;
    a[0] = r->ur; a[1] = r->ui; a[2] = r->vr; a[3] = r->vi;
    for (k = 0; k < 4; k += 2)
        while (a[k] > 0x3fffffff || a[k] < -0x3fffffff || a[k + 1] > 0x3fffffff || a[k + 1] < -0x3fffffff) {
            a[k] /= 2; a[k + 1] /= 2;
        }
    pu = v34_angle((int32_t)a[0], (int32_t)a[1]); pv = v34_angle((int32_t)a[2], (int32_t)a[3]);
    tau = (int32_t)(pu - pv);           /* late by tau / 2^31 of a symbol */
    q->tnext -= (int32_t)(((int64_t)tau * 3 * q->step) >> 31);
    /* the mean phase, less what the clock's move takes from it */
    q->theta += pv + (uint32_t)(tau / 2) - (uint32_t)(((int64_t)q->dcar * tau) >> 31);
    r->ur = r->ui = r->vr = r->vi = 0;
}

#define PP_HOLD 144             /* measured over 0..47 and 72..119; from here on the loops */

static void pp_symbol(fp34_pcrx_t *r)
{
    qamrx_t *q = &r->up.rx;
    int32_t dr, di, n = r->n, zr = q->zr, zi = q->zi;
    v34_pp(n, &dr, &di);
    if (n < PP_HOLD) {
        int32_t from = r->fell ? 96 : n < 60 ? 0 : 72;
        if (n >= from && n < from + 48 && zr < 65536 && zr > -65536 && zi < 65536 && zi > -65536) {
            int32_t ur = fp34_pp_hi[n % 48][0], ui = fp34_pp_hi[n % 48][1], vr = dr - ur, vi = di - ui;
            r->ur += (int64_t)zr * ur + (int64_t)zi * ui; r->ui += (int64_t)zi * ur - (int64_t)zr * ui;
            r->vr += (int64_t)zr * vr + (int64_t)zi * vi; r->vi += (int64_t)zi * vr - (int64_t)zr * vi;
        }
        /* the clock and carrier go on at the rates kept */
        qamrx_update(q, dr, di, 0, 12);
        qamrx_coast(q);
        if (n == from + 47) pp_correct(r);
    } else {
        /* (24 symbols after the correction the equaliser holds none from before) */
        qamrx_update(q, dr, di, QRX_CARRIER | QRX_TIMING | (n >= PP_HOLD + 24 ? QRX_EQ : 0), 12);
    }
    if (++r->n < V34_PP_LEN) return;
    if (q->mse >= 65536 / 16) { r->mode = PCR_OFF; return; }    /* that was not PP */
    keep(r);
    if (v34up_data_begin(&r->up, &r->c, r->put, r->user) != 0) { r->mode = PCR_OFF; return; }
    r->up.mse_m = 0;
    r->mode = PCR_DATA; r->n = 0; r->got_data = 1;
}

static void pp_begin(fp34_pcrx_t *r, int n)
{
    r->mode = PCR_PP; r->n = n; r->fell = n != 0;
    r->ur = r->ui = r->vr = r->vi = 0;
    r->up.rx.freq = r->kfreq; r->up.rx.t_integ = r->kt;
}

void fp34_pcrx_tick(fp34_pcrx_t *r, int16_t x)
{
    v34up_t *u = &r->up;
    int ev;
    switch (r->mode) {
    case PCR_WAIT_S:
        (void)v34up_tick(u, x, 0);
        if (!r->armed) {
            r->fast += (int32_t)(((int64_t)x * x / 64 - r->fast) / 32);
            if (r->fast > r->loud) r->loud = r->fast;
            r->quiet = r->fast < r->loud / 16 ? r->quiet + 1 : 0;
            if (r->quiet >= FP34_MS(15)) { r->armed = 1; sdet_init(&r->sdet, r->sr, r->car_num, r->car_den); }
        } else if (sdet_tick(&r->sdet, x)) {
            r->kpw = u->rx.pw;
            v34up_sync_pp(u, &r->sdet, r->sr);
            v34trn_init(&u->ref, r->poly);
            r->mode = PCR_TRAIN;
        }
        return;

    case PCR_TRAIN:
        if (v34up_tick(u, x, 0) && v34up_known(u, r->trn_syms, 0)) {
            keep(r);
            r->mode = PCR_TRAINED;
        }
        return;

    case PCR_SRES:
        ev = sdet_tick(&r->sdet, x);
        if (ev && !r->late) r->late = 1;
        else if (r->late) r->late++;
        if (v34up_tick(u, x, 0) && sres_symbol(&r->sres, &u->rx)) {
            pp_begin(r, 0);
            return;
        }
        /* the S / S-bar boundary was seen and the symbols did not follow it
         * (S cut short, or a jump inside it): into PP by the clock, at its
         * third period (the symbols themselves need some 40 to say so) */
        if (r->late * 256 >= syms_q8(r, 2 * 50)) {
            int32_t d = syms_q8(r, 2 * (16 + 96) + 1) - (SDET_DELAY(&r->sdet) + r->late) * 256;
            u->rx.pw = r->kpw;
            qamrx_sync_eq(&u->rx, d, r->kcr, r->kci, r->kfreq);
            pp_begin(r, 96);
        }
        return;

    case PCR_PP:
        if (v34up_tick(u, x, 0)) pp_symbol(r);
        return;

    case PCR_DATA:
        if (!v34up_tick(u, x, 1)) return;
        /* silence: the block's end, or a hole in it. Nothing is learnt from
         * it, and it holds no bits */
        if (u->zpw < (int64_t)QRX_REF * QRX_REF / 8) {
            r->quiet++;
            qamrx_update(&u->rx, u->rx.zr, u->rx.zi, 0, 13);
            return;
        }
        r->quiet = 0;
        ev = v34up_data(u, 0, 1);
        if (++r->n == 400) r->dmse = u->rx.mse;         /* the line's own error */
        if (r->n % 400 == 0) { r->smse = r->nmse; r->nmse = u->rx.mse; }
        if (ev == V34UP_SLOW) r->slow = 1;
        else if (ev == V34UP_B1_BAD) { r->b1_bad = 1; u->rx_ready = 1; }    /* the frames' own FCS judge it */
        return;

    default:
        return;
    }
}

int fp34_pcrx_snr_db10(const fp34_pcrx_t *r)
{
    /* some hundred symbols old: the error as the block dies away is not the line's */
    int32_t m = r->mode == PCR_DATA && r->smse > 0 ? r->smse : r->kmse;
    return m > 0 ? (int)v34up_snr_db10(m) : -1;
}
