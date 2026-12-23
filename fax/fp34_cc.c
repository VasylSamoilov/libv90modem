/* The control channel of V.34's half-duplex mode (10.2.4): 600 symbols a
 * second both ways at once, the call modem on 1200 Hz, the answer modem on
 * 2400 Hz with a guard tone, 4 points (1200 bit/s; all of the start-up) or 16
 * (2400 bit/s). V.22 bis's line signal, so its pulses: modem/v22_tabs.h.
 *
 * The receiver. The band-pass matched filters of v22_tabs.h, evaluated twice
 * a symbol; the baseband's own period tells what is there: Sh and AC repeat
 * every 2 symbols, PPh every 8, the scrambled signals do not.
 *   PPh: one period of it is the channel's impulse response, once correlated
 *        with the sequence: timing, phase and symbol count at once. The
 *        equaliser is then taught on that same period, over and over.
 *   Sh:  a line at the carrier and one half a symbol rate to each side of it:
 *        the outer two give the timing, the middle one the phase, through
 *        the equaliser kept from before. No symbol count is needed: ALT and
 *        E, which follow, are scrambled and differentially encoded.
 * PPh, 10-2: the formula as printed has the digit 1 where PP's has the index
 * I. With I the sequence is one whose spectrum is flat, as PP's; with 1 it is
 * a square wave, which teaches an equaliser nothing. I is meant. */
#include <string.h>
#include "fp34_priv.h"
#include "../modem/v22_tabs.h"
#include "../modem/sintab.h"
#include "../modem/fixmath.h"

#define REF    4096             /* a 4-point symbol is (+-REF, +-REF) */
#define P2REF  ((int64_t)2 * REF * REF)
#define SAMPLE (V22_RXP * 256)  /* a sample in the receiver's clock */
#define HALF   (20 * SAMPLE / 3)        /* half a symbol */
#define CEN    (FP34_EQN / 2)

static int32_t cosq(uint32_t ph) { return sintab[((ph >> 22) + SIN_N / 4) & SIN_MASK]; }
static int32_t sinq(uint32_t ph) { return sintab[(ph >> 22) & SIN_MASK]; }

/* PPh(i) as eighths of a turn: (2k(k - I) + 1) / 8, i = 2k + I */
static const uint8_t pph8[8] = { 1, 1, 3, 1, 1, 5, 3, 5 };
/* PPh(i), of the 4-point signals' power */
static void pph(int i, int32_t *re, int32_t *im)
{
    int a = pph8[i & 7];                    /* all odd: the 4 points */
    *re = a == 1 || a == 7 ? REF : -REF;
    *im = a == 1 || a == 3 ? REF : -REF;
}

/* ---- transmitter ---- */

void fp34_cctx_init(fp34_cctx_t *t, int calling, int level, int (*get)(void *), void *user)
{
    memset(t, 0, sizeof *t);
    /* 1200 and 2400 Hz, 1800 Hz: turns a sample */
    t->dph = calling ? 0x26666666u : 0x4CCCCCCDu;
    /* 10.2.4: the answerer 1 dB below nominal, its guard tone 7 dB below */
    if (!calling) {
        t->gamp = (int32_t)(((int64_t)level * 41400) >> 16);    /* 10^(-7/20) sqrt 2 */
        level = (int)(((int64_t)level * 58409) >> 16);          /* 10^(-1/20) */
    }
    /* V22_TX_RMS_Q12 is for a mean |a|^2 of 10 */
    t->gain = (int32_t)(((int64_t)level * 4096 * 65536) / ((int64_t)V22_TX_RMS_Q12 * 29309));
    t->poly = (uint8_t)(calling ? V34_GPC : V34_GPA);
    t->pts = 4; t->sig = CCT_OFF; t->acc = 40;
    t->get = get; t->user = user;
}

void fp34_cctx_start(fp34_cctx_t *t, int sil, fp34_cctsig sig, fp34_cctsig after, int go)
{
    if (sil > 0) { t->sil = sil; t->then = sig; t->sig = CCT_SIL; }
    else t->sig = sig;
    t->n = 0; t->after = (uint8_t)after; t->go = (uint8_t)go; t->got_mph = 0;
}

static void tx_go(fp34_cctx_t *t, fp34_cctsig s) { t->sig = s; t->n = 0; }

static void tx_symbol(fp34_cctx_t *t, int32_t *re, int32_t *im)
{
    v34_pt_t pt = { 0, 0 };
    int32_t g = 1 << 14, n = t->n++;
    unsigned b = 0;
    int k, nb;
    *re = *im = 0;
    switch (t->sig) {
    case CCT_SH:                /* 24T, ending on point 0 turned by 90 degrees */
        v34_s(n, 24, re, im);
        if (n == 23) tx_go(t, CCT_SHB);
        return;
    case CCT_SHB:
        v34_sbar(n, re, im);
        if (n == 7) { v34_tmod_init(&t->mod, t->poly, 4); tx_go(t, CCT_ALT); }
        return;
    case CCT_PPH:
        pph(n, re, im);
        if (n == 31) { v34_tmod_init(&t->mod, t->poly, 4); tx_go(t, CCT_ALT); }
        return;
    case CCT_AC:
        *re = *im = n & 1 ? -REF : REF;
        return;
    case CCT_ALT:               /* 0, 1, 0, 1 ... */
        pt = v34_tmod_put(&t->mod, 2);
        /* 16T to 120T. Before E 24T: BinModem's source often misses an E that
         * comes after 16T, on a line without delay after a change of rates */
        if (n >= (t->after == CCT_E ? 23 : 15) && t->go) tx_go(t, (fp34_cctsig)t->after);
        break;
    case CCT_MPH:
        pt = v34_tmod_put(&t->mod, (unsigned)(t->mphbits[2 * n] | t->mphbits[2 * n + 1] << 1));
        if (2 * n + 2 >= t->mphlen) tx_go(t, t->got_mph ? CCT_E : CCT_MPH);
        break;
    case CCT_E:
        pt = v34_tmod_put(&t->mod, 3);
        if (n == 9) { v34_tmod_set_points(&t->mod, t->pts); tx_go(t, CCT_DATA); }
        break;
    case CCT_DATA:
    case CCT_ONES:
        nb = t->pts == 16 ? 4 : 2;
        for (k = 0; k < nb; k++) b |= (unsigned)(t->sig == CCT_ONES || t->get(t->user) != 0) << k;
        pt = v34_tmod_put(&t->mod, b);
        if (nb == 4) g = (int32_t)v34_gain_q14(V34_ENERGY_16PT_Q8);
        break;
    default:
        return;
    }
    *re = (pt.re * g) / 512; *im = (pt.im * g) / 512;       /* Q7 to REF units */
}

int16_t fp34_cctx_tick(fp34_cctx_t *t)
{
    int32_t br = 0, bi = 0, y;
    int k;
    if (t->sig == CCT_SIL && --t->sil <= 0) tx_go(t, t->then);
    if (t->acc >= 40) {
        for (k = 5; k > 0; k--) { t->sr[k] = t->sr[k - 1]; t->si[k] = t->si[k - 1]; }
        {
            int32_t re, im;
            tx_symbol(t, &re, &im);
            t->sr[0] = (int16_t)re; t->si[0] = (int16_t)im;
        }
        t->acc -= 40;
    }
    for (k = 0; k < 6; k++) {
        int32_t h = v22_txh[t->acc + 40 * k];
        br += (t->sr[k] * h) / 16; bi += (t->si[k] * h) / 16;
    }
    br /= 1024; bi /= 1024;
    t->acc += 3;
    y = (int32_t)(((int64_t)br * cosq(t->cph) - (int64_t)bi * sinq(t->cph)) / 32768);
    y = (int32_t)(((int64_t)y * t->gain) / 4096);
    t->cph += t->dph;
    if (t->gamp && t->sig != CCT_OFF && t->sig != CCT_SIL) y += (t->gamp * sinq(t->gph)) / 32768;
    t->gph += 0x3999999Au;
    return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}

/* ---- receiver ---- */

void fp34_ccrx_init(fp34_ccrx_t *r, int calling, void (*bits)(void *, unsigned, int), void *user)
{
    memset(r, 0, sizeof *r);
    r->bank = calling ? v22_rx_hi : v22_rx_lo;      /* the far end's */
    /* 2^32 f / 8000 / 6144, Q8 */
    r->cstep = r->cnom = calling ? 53687091 : 26843546;
    r->tnext = SAMPLE; r->pts = 4;
    v34_tdem_init(&r->dem, calling ? V34_GPA : V34_GPC, 4);
    r->bits = bits; r->user = user;
}

void fp34_ccrx_hunt(fp34_ccrx_t *r)
{
    r->mode = CCR_HUNT; r->cnt = 0; r->ac_run = 0; r->pph_run = 0;
    memset(r->hr, 0, sizeof r->hr); memset(r->hi, 0, sizeof r->hi);
    fp34_ccrx_points(r, 4);
}

void fp34_ccrx_points(fp34_ccrx_t *r, int pts) { r->pts = pts; v34_tdem_set_points(&r->dem, pts); }

int fp34_ccrx_silent(const fp34_ccrx_t *r) { return r->pw < r->pw_ref / 16; }

static uint32_t turn(const fp34_ccrx_t *r, int32_t dt) { return (uint32_t)(((int64_t)r->cstep * dt) / 256); }

/* the baseband f / 6144 of a sample before the newest one; ph: the carrier then */
static void baseband(const fp34_ccrx_t *r, int32_t f, uint32_t ph, int32_t *re, int32_t *im)
{
    const int16_t (*h)[2] = r->bank[(f % SAMPLE) / 256];
    int32_t ar = 0, ai = 0, c = cosq(ph), s = sinq(ph);
    int k, at = r->rpos - 1 - f / SAMPLE;
    /* the sums fit: the taps' magnitudes add up to under 2^16 */
    for (k = 0; k < V22_RXN; k++) {
        int32_t x = r->ring[(at - k) & 255];
        ar += (x * h[k][0]) >> 4; ai += (x * h[k][1]) >> 4;
    }
    ar >>= 11; ai >>= 11;
    *re = (int32_t)(((int64_t)ar * c + (int64_t)ai * s) >> 15);
    *im = (int32_t)(((int64_t)ai * c - (int64_t)ar * s) >> 15);
}

static int32_t clip(int64_t v, int32_t m) { return (int32_t)(v > m ? m : v < -m ? -m : v); }

static void eq_push(fp34_ccrx_t *r, int32_t re, int32_t im)
{
    memmove(r->xr + 1, r->xr, sizeof r->xr - sizeof r->xr[0]);
    memmove(r->xi + 1, r->xi, sizeof r->xi - sizeof r->xi[0]);
    r->xr[0] = (int16_t)clip(((int64_t)re * r->gain) >> 12, 32767);
    r->xi[0] = (int16_t)clip(((int64_t)im * r->gain) >> 12, 32767);
}

static void eq_out(const fp34_ccrx_t *r, const int16_t *xr, const int16_t *xi, int32_t *re, int32_t *im)
{
    int64_t a = 0, b = 0;
    int k;
    for (k = 0; k < FP34_EQN; k++) {
        a += (int64_t)r->wr[k] * xr[k] - (int64_t)r->wi[k] * xi[k];
        b += (int64_t)r->wr[k] * xi[k] + (int64_t)r->wi[k] * xr[k];
    }
    *re = clip(a >> 24, 1 << 20); *im = clip(b >> 24, 1 << 20);
}

/* e: the error in the equaliser's frame; the taps move by e x* / 2^(1 + mu),
 * so that 1 / 2^mu is the step over the power of a symbol */
static void eq_learn(fp34_ccrx_t *r, const int16_t *xr, const int16_t *xi, int32_t er, int32_t ei, int mu)
{
    int k;
    er = clip(er, 32767); ei = clip(ei, 32767);
    for (k = 0; k < FP34_EQN; k++) {
        int64_t a = (int64_t)er * xr[k] + (int64_t)ei * xi[k], b = (int64_t)ei * xr[k] - (int64_t)er * xi[k];
        r->wr[k] = clip(r->wr[k] + (a >> (1 + mu)), 1 << 27);
        r->wi[k] = clip(r->wi[k] + (b >> (1 + mu)), 1 << 27);
    }
}

/* the symbol clock: the next output is due dt after the last, and lies
 * between symbols (half) or on one */
static void clock_to(fp34_ccrx_t *r, int32_t dt, int half)
{
    r->tnext += dt - HALF;      /* (output() has moved both on by HALF) */
    r->cph += turn(r, dt - HALF);
    r->half = half;
}

/* PPh is here, its newest 8 symbols and a half in the ring: r->tnext is the
 * newest output's instant (<= 0), r->cph its carrier */
static int lock_pph(fp34_ccrx_t *r, uint32_t rot8)
{
    int32_t yr[32], yi[32], hr[32], hi[32], vr[16], vi[16], f0 = -r->tnext;
    int64_t e[32], best = -1, a = 0, b = 0, sr = 0, si = 0, pw = 0;
    int i, j, cm = 0, d, sym, pass;
    int32_t dev, t4, toff;
    uint32_t psi;
    /* what is left of the carrier: rot8, the turn in 8 symbols (64 quarters
     * of T/2 ... 32 of T/4), goes into the carrier for good, within 12 Hz */
    dev = (int32_t)rot8;
    dev = clip(dev, 0x28000000);
    r->cstep += (int32_t)(((int64_t)dev * 256) / (16 * HALF));
    r->cstep = r->cnom + clip(r->cstep - r->cnom, 335544);  /* within 15 Hz of nominal in all */
    for (j = 0; j < 32; j++) {          /* oldest first, T/4 apart */
        int32_t back = (31 - j) * (HALF / 2);
        baseband(r, f0 + back, r->cph - turn(r, back), &yr[j], &yi[j]);
    }
    for (d = 0; d < 32; d++) {
        int64_t ar = 0, ai = 0;
        for (i = 0; i < 8; i++) {
            int32_t p, q;
            j = (4 * i + d) & 31;
            pph(i, &p, &q);
            p /= 512; q /= 512;
            ar += (int64_t)yr[j] * p + (int64_t)yi[j] * q; ai += (int64_t)yi[j] * p - (int64_t)yr[j] * q;
        }
        hr[d] = (int32_t)(ar / 64); hi[d] = (int32_t)(ai / 64);
        e[d] = (int64_t)hr[d] * hr[d] + (int64_t)hi[d] * hi[d];
        if (e[d] > best) { best = e[d]; cm = d; }
    }
    /* a flat sequence gives one peak: half of the energy within a symbol of it */
    for (d = 0; d < 32; d++) {
        int k = (d - cm + 36) & 31;
        a += e[d]; if (k <= 8) b += e[d];
    }
    if (2 * b < a) return 0;
    a = b = 0;
    for (d = 0; d < 32; d += 4) { a += e[d] - e[d + 2]; b -= e[d + 1] - e[d + 3]; }
    while (a > 0x3fffffff || a < -0x3fffffff || b > 0x3fffffff || b < -0x3fffffff) { a /= 2; b /= 2; }
    psi = 0u - v34_angle((int32_t)a, (int32_t)b);       /* the pulse's centre, in turns of T */
    /* that centre as an index: the place congruent to psi nearest to cm */
    t4 = (int32_t)(psi - ((uint32_t)(cm & 3) << 30)) / 65536;       /* T/65536 past cm, +-T/2 */
    toff = (int32_t)(((int64_t)t4 * (2 * HALF)) / 65536);
    /* symbol i lies at (cm + 4 i) T/4 + toff; the newest not after index 31 */
    for (sym = 0; (cm + 4 * sym + 4) * (HALF / 2) + toff <= 31 * (HALF / 2); sym++) { }
    while ((cm + 4 * sym) * (HALF / 2) + toff > 31 * (HALF / 2)) sym--;
    dev = 31 * (HALF / 2) - ((cm + 4 * sym) * (HALF / 2) + toff);   /* its age, 0 .. T */
    for (j = 0; j < 16; j++) baseband(r, f0 + dev + j * HALF, r->cph - turn(r, dev + j * HALF), &vr[j], &vi[j]);
    for (j = 0; j < 8; j++) pw += (int64_t)vr[2 * j] * vr[2 * j] + (int64_t)vi[2 * j] * vi[2 * j];
    {
        int32_t rms = (int32_t)isqrt_u64((uint64_t)(pw / 8));
        if (rms < 4) return 0;
        r->gain = clip(((int64_t)5793 * 4096) / rms, 1 << 22);      /* sqrt 2 REF */
    }
    for (j = 0; j < 8; j++) {
        int32_t p, q;
        pph(sym - j + 8, &p, &q);
        sr += (int64_t)vr[2 * j] * p + (int64_t)vi[2 * j] * q; si += (int64_t)vi[2 * j] * p - (int64_t)vr[2 * j] * q;
    }
    while (sr > 0x3fffffff || sr < -0x3fffffff || si > 0x3fffffff || si < -0x3fffffff) { sr /= 2; si /= 2; }
    r->theta = v34_angle((int32_t)sr, (int32_t)si); r->freq = 0;
    for (j = 0; j < FP34_EQN; j++) r->wr[j] = r->wi[j] = 0;
    r->wr[CEN] = 1 << 24;
    for (j = 0; j < 16; j++) {
        vr[j] = clip(((int64_t)vr[j] * r->gain) >> 12, 32767); vi[j] = clip(((int64_t)vi[j] * r->gain) >> 12, 32767);
    }
    for (pass = 0; pass < 24; pass++) for (i = 7; i >= 0; i--) {
        int16_t xr[FP34_EQN], xi[FP34_EQN];
        int32_t zr, zi, p, q, c = cosq(r->theta), s = sinq(r->theta);
        for (j = 0; j < FP34_EQN; j++) {
            xr[j] = (int16_t)vr[(2 * i + j - CEN) & 15]; xi[j] = (int16_t)vi[(2 * i + j - CEN) & 15];
        }
        eq_out(r, xr, xi, &zr, &zi);
        pph(sym - i + 8, &p, &q);
        eq_learn(r, xr, xi, (p * c - q * s) / 32768 - zr, (q * c + p * s) / 32768 - zi, 5);
    }
    /* the line as if it had run at this timing all along; the next output is
     * the one after the newest symbol, or the first of them still to come */
    for (j = 0; j < FP34_EQN; j++) { r->xr[j] = (int16_t)vr[j]; r->xi[j] = (int16_t)vi[j]; }
    if (dev >= HALF) {
        int32_t re, im;
        baseband(r, f0 + dev - HALF, r->cph - turn(r, dev - HALF), &re, &im);
        eq_push(r, re, im);
        clock_to(r, 2 * HALF - dev, 0);
    } else clock_to(r, HALF - dev, 1);
    r->t_integ = 0; r->mse = 0; r->nsym = 0;
    r->trained = 1; r->mode = CCR_SEQ; r->pw_ref = r->pw; r->ac_run = 0;
    return 1;
}

/* Sh is here: c0, cp, cm its lines (the carrier's, half a symbol rate above
 * and below) against the newest output's instant */
static void lock_sh(fp34_ccrx_t *r, const int64_t *c0, const int64_t *cp, const int64_t *cm)
{
    int64_t a = cm[0] * cp[0] + cm[1] * cp[1], b = cm[1] * cp[0] - cm[0] * cp[1], wr = 0, wi = 0;
    int32_t t0, zr, zi;
    int k;
    while (a > 0x3fffffff || a < -0x3fffffff || b > 0x3fffffff || b < -0x3fffffff) { a /= 2; b /= 2; }
    t0 = (int32_t)v34_angle((int32_t)a, (int32_t)b) / 65536;    /* T/65536, +-T/2: a symbol's instant */
    t0 = (int32_t)(((int64_t)t0 * (2 * HALF)) / 65536);
    if (!r->trained) {
        int32_t rms = (int32_t)isqrt_u64((uint64_t)(r->pw > 0 ? r->pw : 1));
        r->gain = clip(((int64_t)5793 * 4096) / (rms < 4 ? 4 : rms), 1 << 22);
        for (k = 0; k < FP34_EQN; k++) r->wr[k] = r->wi[k] = 0;
        r->wr[CEN] = 1 << 24; r->t_integ = 0; r->freq = 0;
    }
    /* the carrier's line through the equaliser belongs at 90 degrees */
    for (k = 0; k < FP34_EQN; k++) { wr += r->wr[k]; wi += r->wi[k]; }
    a = c0[0]; b = c0[1];
    while (a > 65535 || a < -65535 || b > 65535 || b < -65535) { a /= 2; b /= 2; }
    wr >>= 12; wi >>= 12;
    zr = clip((a * wr - b * wi) >> 6, 0x3fffffff); zi = clip((a * wi + b * wr) >> 6, 0x3fffffff);
    r->theta = v34_angle(zr, zi) - 0x40000000u;
    clock_to(r, t0 + HALF, 1);
    r->mode = CCR_LOCK; r->cnt = 0; r->nsym = 0; r->pw_ref = r->pw; r->ac_run = 0;
}

/* what the last 8 symbols are; one output at T/2 has just come */
static int classify(fp34_ccrx_t *r)
{
    int64_t p = 0, r2r = 0, r2i = 0, r8r = 0, r8i = 0, c0[2] = { 0, 0 }, cp[2] = { 0, 0 }, cm[2] = { 0, 0 };
    int64_t e0, e1;
    int k, ev = 0;
    for (k = 0; k < 16; k++) {
        int n = (r->hpos - 1 - k) & 31, m = (n - 4) & 31, q = (n - 16) & 31;
        int32_t a = r->hr[n], b = r->hi[n];
        p += a * a + (int64_t)b * b;
        r2r += (int64_t)a * r->hr[m] + (int64_t)b * r->hi[m];
        r2i += (int64_t)b * r->hr[m] - (int64_t)a * r->hi[m];
        r8r += (int64_t)a * r->hr[q] + (int64_t)b * r->hi[q];
        r8i += (int64_t)b * r->hr[q] - (int64_t)a * r->hi[q];
        c0[0] += a; c0[1] += b;
        switch (k & 3) {        /* output -k: e^(+-j pi k / 2) */
        case 0: cp[0] += a; cp[1] += b; cm[0] += a; cm[1] += b; break;
        case 1: cp[0] -= b; cp[1] += a; cm[0] += b; cm[1] -= a; break;
        case 2: cp[0] -= a; cp[1] -= b; cm[0] -= a; cm[1] -= b; break;
        default: cp[0] += b; cp[1] -= a; cm[0] -= b; cm[1] += a; break;
        }
    }
    if (p < 16 * 2 * 60 * 60) { r->ac_run = r->pph_run = 0; r->cnt = 0; return 0; }    /* under -47 dBm0 */
    e0 = (c0[0] * c0[0] + c0[1] * c0[1]) / 16;
    e1 = (cp[0] * cp[0] + cp[1] * cp[1] + cm[0] * cm[0] + cm[1] * cm[1]) / 16;
    /* AC: only the outer lines. 100 ms of it (12.8.2) */
    if (r2r * 5 > p * 4 && e1 * 5 > p * 4 && e0 * 10 < p) { if (++r->ac_run == 104) ev |= CCRX_AC; }
    else r->ac_run = 0;
    if (r->mode != CCR_HUNT) return ev;
    /* Sh: all three lines, the middle one with half to nine tenths */
    if (r2r * 6 > p * 5 && (e0 + e1) * 6 > p * 5 && e0 * 3 > p && e1 * 14 > p) {
        if (++r->cnt >= 4) { lock_sh(r, c0, cp, cm); return ev; }
    } else r->cnt = 0;
    /* PPh: repeats after 8 symbols and not after 2 */
    {
        /* (p is under 2^36, the others are no larger: above 2^31, some
         * -3 dBm0, the squares would not fit) */
        const int64_t d = p >> 31 ? 32 : 1;
        int64_t m2, l2, q;
        p /= d; r8r /= d; r8i /= d; r2r /= d; r2i /= d;
        m2 = r8r * r8r / 65536 + r8i * r8i / 65536; l2 = r2r * r2r / 65536 + r2i * r2i / 65536; q = p * p / 65536;
        if (m2 * 3 > q * 2 && l2 * 4 < q) {
            /* (this begins with some four fifths of the window filled; its
             * phase is the carrier's only with all of it, 6 symbols on) */
            if (++r->pph_run >= 14) {
                while (r8r > 0x3fffffff || r8r < -0x3fffffff || r8i > 0x3fffffff || r8i < -0x3fffffff) { r8r /= 2; r8i /= 2; }
                r->pph_run = 0;
                if (lock_pph(r, v34_angle((int32_t)r8r, (int32_t)r8i))) ev |= CCRX_PPH;
            }
        } else r->pph_run = 0;
    }
    return ev;
}

static int symbol(fp34_ccrx_t *r)
{
    int32_t yr, yi, dr, di, er, ei, c = cosq(r->theta), s = sinq(r->theta), lev, phi;
    v34_pt_t pt;
    int ev = 0, fast;
    eq_out(r, r->xr, r->xi, &yr, &yi);
    r->zr = (int32_t)(((int64_t)yr * c + (int64_t)yi * s) >> 15);
    r->zi = (int32_t)(((int64_t)yi * c - (int64_t)yr * s) >> 15);
    if (r->mode == CCR_LOCK) {
        /* the rest of Sh, then S-bar: the filters settle at the new timing */
        r->theta += (uint32_t)r->freq;
        if (++r->nsym >= 14) { r->mode = CCR_SEQ; r->nsym = 0; ev = CCRX_SH; }
        return ev;
    }
    if (r->nsym < 100000) r->nsym++;
    fast = r->nsym < 24;
    if (r->pts == 16) {
        int qr, qi;
        lev = (int32_t)(((int64_t)REF * (int32_t)v34_gain_q14(V34_ENERGY_16PT_Q8)) >> 14);
        qr = r->zr >= 2 * lev ? 3 : r->zr >= 0 ? 1 : r->zr >= -2 * lev ? -1 : -3;
        qi = r->zi >= 2 * lev ? 3 : r->zi >= 0 ? 1 : r->zi >= -2 * lev ? -1 : -3;
        dr = qr * lev; di = qi * lev;
        pt.re = (int16_t)(qr * V34_ONE); pt.im = (int16_t)(qi * V34_ONE);
    } else {
        dr = r->zr < 0 ? -REF : REF; di = r->zi < 0 ? -REF : REF;
        pt.re = (int16_t)(r->zr < 0 ? -V34_ONE : V34_ONE); pt.im = (int16_t)(r->zi < 0 ? -V34_ONE : V34_ONE);
    }
    er = dr - r->zr; ei = di - r->zi;
    {
        int64_t m = ((int64_t)er * er + (int64_t)ei * ei) / (P2REF >> 16);
        r->mse += (clip(m, 1 << 18) - r->mse) / 32;
    }
    /* nothing is learnt from silence */
    if (!fp34_ccrx_silent(r)) {
        phi = clip(((int64_t)r->zi * dr - (int64_t)r->zr * di) / (P2REF >> 16), 32768);     /* rad, Q16 */
        r->theta += (uint32_t)(phi * (fast ? 2700 : 1360));     /* 1/4, 1/8 of it: Q16 rad to turns is x 10430 */
        r->freq = clip(r->freq + (int64_t)phi * 85, 90000000);  /* within 12 Hz */
        eq_learn(r, r->xr, r->xi, (int32_t)(((int64_t)er * c - (int64_t)ei * s) >> 15),
                 (int32_t)(((int64_t)ei * c + (int64_t)er * s) >> 15), fast ? 6 : 7);
    }
    r->theta += (uint32_t)r->freq;
    r->bits(r->user, v34_tdem_put(&r->dem, pt), r->pts == 16 ? 4 : 2);
    return ev;
}

/* Gardner's detector on the input, so that the equaliser does not work
 * against it: positive when the instants are late */
static void timing(fp34_ccrx_t *r)
{
    int64_t g = (int64_t)(r->xr[0] - r->xr[2]) * r->xr[1] + (int64_t)(r->xi[0] - r->xi[2]) * r->xi[1];
    int32_t e = clip(g / (P2REF >> 12), 4096);          /* Q12 */
    if (r->mode != CCR_SEQ || fp34_ccrx_silent(r)) return;
    r->t_integ = clip(r->t_integ + (int64_t)e, 1 << 16);
    r->tnext -= e / 4 + r->t_integ / 512;
    r->cph -= turn(r, e / 4 + r->t_integ / 512);
}

static int output(fp34_ccrx_t *r)
{
    int32_t re, im;
    int ev, half = r->half, mode = r->mode;
    baseband(r, -r->tnext, r->cph, &re, &im);
    r->pw += (clip((int64_t)re * re + (int64_t)im * im, 0x3fffffff) - r->pw) / 12;
    r->hr[r->hpos] = (int16_t)clip(re, 32767); r->hi[r->hpos] = (int16_t)clip(im, 32767);
    r->hpos = (r->hpos + 1) & 31;
    if (mode != CCR_HUNT) eq_push(r, re, im);
    ev = classify(r);
    r->tnext += HALF; r->cph += turn(r, HALF);
    if (mode == CCR_HUNT) return ev;            /* (a lock set r->half) */
    r->half = !half;
    /* the centre tap is an odd number of halves old: it holds a symbol when
     * the newest sample lies between two */
    if (half) ev |= symbol(r); else timing(r);
    return ev;
}

int fp34_ccrx_tick(fp34_ccrx_t *r, int16_t x)
{
    int ev = 0;
    r->ring[r->rpos & 255] = x; r->rpos = (r->rpos + 1) & 255;
    r->tnext -= SAMPLE;
    while (r->tnext <= 0) ev |= output(r);
    return ev;
}
