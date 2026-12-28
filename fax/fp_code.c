/* The page modulations' coding: V.17, V.29, V.27 ter. Scramblers, training
 * sequences, signal points and the way back. V.17's trellis code, its
 * differential encoder and its points are V.32 bis's (its Figures 1 to 5 and
 * Table 1 are the same, checked point by point in test/test_fpump.c):
 * v32/v32_code.c does them. */
#include <stddef.h>
#include "fpump.h"
#include "fp_tabs.h"

#define U V32_UNIT

const fp_shape fp_shapes[3] = {
    { 2400, 3, 10, 12, 5 * FP_RXQ * 256 / 3,  1288490189u, 17895697, 32, &fp_txp2400[0][0], &fp_rxb2400[0][0] },
    { 1600, 1,  5,  8, 5 * FP_RXQ * 256 / 2,  858993459u,  26843546, 24, &fp_txp1600[0][0], &fp_rxb1600[0][0] },
    { 1200, 3, 20,  8, 10 * FP_RXQ * 256 / 3, 644245094u,  35791394, 24, &fp_txp1200[0][0], &fp_rxb1200[0][0] },
};

/* Every constellation has the mean power V.32 bis's have at V32_UNIT a unit,
 * 40 units^2, so that one receiver's constants serve all: V.29's points are
 * 881 units of its figure at 9600 (mean 13.5), 1381 at 7200 (5.5), V.27
 * ter's circle has radius 512 sqrt(40).
 * alt_pw: the alternations through both shaping filters are their mean, all
 * the time, and half their difference as a cosine: |mean|^2 + |diff|^2 / 2 */
#define PW(units) ((int32_t)((units) * U * (U / 16)))
#define V17(b, r, p)      { FP_FAM_V17, b, 0, r, U, p, { 256, 256 }, { 2976, 38 }, { 64, 0 }, 48, PW(30) }
#define V29(b, k, pw)     { FP_FAM_V29, b, 0, 0, k, 4096, { 128, 128 }, { 384, 384 }, { 0, 0 }, 48, pw }
#define V27(b, s)         { FP_FAM_V27, b, s, 0, 3238, 4096, { 50, 14 }, { 1074, 58 }, { 0, 0 }, 8, PW(20) }
static const fp_mod mods[] = {
    V27(2, 2), V27(3, 1),
    V29(3, 1381, 402288),                       /* 3.375 x 1381^2 / 16 */
    V29(4, 881, 382026),                        /* 7.875 x 881^2 / 16 */
    V17(3, 1, 4096), V17(4, 2, 4096), V17(5, 3, 4197), V17(6, 4, 4147),
};

const fp_mod *fp_mod_of(fp_mode mode)
{
    if (mode < FP_V27_2400 || mode >= FP_NMODES) return NULL;
    return &mods[mode - FP_V27_2400];
}

int fp_train_syms(const fp_mod *m, int brief)
{
    brief = brief != 0;
    return m->alt[brief] + m->eq[brief] + m->bridge[brief] + m->ones;
}

uint32_t fp_carrier(const fp_mod *m)
{
    return (uint32_t)(((uint64_t)(m->fam == FP_FAM_V29 ? 1700 : 1800) << 32) / 8000u);
}

/* ---- scramblers ---- */

/* what is added to a bit: 1 + x^-18 + x^-23 (V.29 9, V.17 4), or V.27 ter's
 * 1 + x^-6 + x^-7 and its guard. The guard is Figures I-1 and I-2: a counter
 * runs while the scrambled bit equals the one 8, 9 or 12 before it, any of
 * them; the first such bit is not counted (its Note 3), so the 32nd count is
 * the 33rd bit; the next bit is then inverted, and the counter held at 0
 * meanwhile. */
#define GUARD 33
static int scr_mask(const fp_mod *m, const fp_coder *c)
{
    if (m->fam != FP_FAM_V27) return (int)((c->reg >> 17 ^ c->reg >> 22) & 1);
    return (int)((c->reg >> 5 ^ c->reg >> 6) & 1) ^ (c->run >= GUARD);
}
/* bit: the scrambled one, into the register */
static void scr_push(const fp_mod *m, fp_coder *c, int bit)
{
    if (m->fam == FP_FAM_V27) {
        uint32_t same = bit ? c->reg : ~c->reg;         /* bit n - 1: the bit n back is equal */
        if (c->run < GUARD && (same & (1u << 7 | 1u << 8 | 1u << 11))) c->run++;
        else c->run = 0;
    }
    c->reg = (c->reg << 1 | (uint32_t)bit) & 0x7FFFFFu;
}
int fp_scramble(const fp_mod *m, fp_coder *c, int bit)
{
    int s = (bit & 1) ^ scr_mask(m, c);
    scr_push(m, c, s);
    return s;
}
int fp_descramble(const fp_mod *m, fp_coder *c, int bit)
{
    int d = (bit & 1) ^ scr_mask(m, c);
    scr_push(m, c, bit & 1);
    return d;
}

/* ---- signal points ---- */

/* V.29 Table 1, V.27 ter Table 1: phase change of three bits, eighths of a
 * turn; and back */
static const uint8_t dph_of[8] = { 1, 0, 2, 3, 6, 7, 5, 4 }, bits_of[8] = { 1, 0, 2, 3, 7, 6, 4, 5 };
static const int8_t dir[8][2] = { { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 } };

/* the point at phase ph; V.29's amplitude bit q1 (Table 2: 3 or 5 on the
 * axes, 1 or 3 on each coordinate between them) */
static void point(const fp_mod *m, int ph, int q1, int *x, int *y)
{
    int a;
    if (m->fam == FP_FAM_V29) a = ((ph & 1) ? 1 + 2 * q1 : 3 + 2 * q1) * m->scale;
    else a = (ph & 1) ? 2290 : m->scale;                /* 3238 / sqrt 2 */
    *x = dir[ph][0] * a; *y = dir[ph][1] * a;
}

static void abcd(int s, int *x, int *y)
{
    v32_state_point(s, x, y);
    *x *= U; *y *= U;
}

void fp_encode(const fp_mod *m, fp_coder *c, int q, int *x, int *y)
{
    if (m->fam == FP_FAM_V17) {
        v32_encode(&c->enc, m->rate, q, x, y);
        *x *= U / V32_PQ; *y *= U / V32_PQ;
        return;
    }
    c->ph = (c->ph + (m->bits == 2 ? dph_of[q << 1 | !((q >> 1 ^ q) & 1)] : dph_of[q & 7])) & 7;
    point(m, c->ph, m->bits == 4 ? q >> 3 : 0, x, y);
}

int fp_slice(const fp_mod *m, fp_coder *c, int32_t zr, int32_t zi, int *x, int *y)
{
    int ph, q1, best = 0, bq = 0, d, step = m->bits == 2 ? 2 : 1;
    int64_t bd = INT64_MAX;
    for (q1 = 0; q1 <= (m->bits == 4); q1++)
        for (ph = 0; ph < 8; ph += step) {
            int px, py;
            int64_t e;
            point(m, ph, q1, &px, &py);
            e = (int64_t)(zr - px) * (zr - px) + (int64_t)(zi - py) * (zi - py);
            if (e < bd) { bd = e; best = ph; bq = q1; *x = px; *y = py; }
        }
    d = bits_of[(best - c->ph) & 7];
    c->ph = best;
    /* V.27 ter Table 2 is Table 1's even phases without the last bit */
    return m->bits == 2 ? d >> 1 : bq << 3 | d;
}

int fp_slice4(int32_t zr, int32_t zi, int *x, int *y)
{
    /* times (2 + j) the regions are the quadrants */
    int32_t a = 2 * zr - zi, b = 2 * zi + zr;
    int s = a >= 0 ? (b >= 0 ? 2 : 1) : (b >= 0 ? 3 : 0);
    abcd(s, x, y);
    return s;
}

/* ---- training ---- */

/* V.17's segment 2 must begin 00 01 00 01 .. (Table 4): the scrambler that
 * does it with ones going in, found by running it backwards from the table */
#define V17_START 0x2ECDD5u
/* V.27 ter Appendix I: stages 1 to 7 hold 0 0 1 1 1 1 0 */
#define V27_START 0x3Cu
/* V.29 Appendix I: stages 1 to 7 hold 0 1 0 1 0 1 0 */
#define V29_START 0x2Au

void fp_train_point(const fp_mod *m, fp_coder *c, int brief, int k, int *x, int *y)
{
    static const uint8_t tab4[4] = { 2, 3, 1, 0 };      /* 00 C, 01 D, 10 B, 11 A */
    static const uint8_t turn[4] = { 1, 0, 2, 3 };      /* Table 6 */
    int i, q, b, alt = m->alt[brief], eq = alt + m->eq[brief], br = eq + m->bridge[brief];

    if (k < alt) {                                      /* A B A B .. */
        switch (m->fam) {
        case FP_FAM_V17: abcd(k & 1, x, y); break;
        case FP_FAM_V29: point(m, (k & 1) ? 7 : 4, (k & 1) && m->bits == 4, x, y); break;
        /* reversals: the last one's phase is 0 */
        default: c->ph = (k & 1) ? 0 : 4; point(m, c->ph, 0, x, y); break;
        }
        return;
    }
    if (k == alt) {
        c->reg = m->fam == FP_FAM_V17 ? (c->start ? c->start : V17_START) : m->fam == FP_FAM_V29 ? V29_START : V27_START;
        c->run = 0;
        if (m->fam == FP_FAM_V27) c->ph = 0;
    }
    if (k < eq) {
        switch (m->fam) {
        case FP_FAM_V17:
            q = fp_scramble(m, c, 1) << 1; q |= fp_scramble(m, c, 1);
            c->ph = tab4[q];
            abcd(c->ph, x, y);
            break;
        case FP_FAM_V29:                                /* 0: C, 1: D, opposite to A and B */
            b = (int)(c->reg >> 6 & 1);
            c->reg = (c->reg << 1 | ((c->reg >> 5 & 1) ^ (uint32_t)b)) & 0x7Fu;
            c->ph = b ? 3 : 0;
            point(m, c->ph, b && m->bits == 4, x, y);
            break;
        default:                                        /* the first of every three bits turns it over */
            b = fp_scramble(m, c, 1);
            fp_scramble(m, c, 1); fp_scramble(m, c, 1);
            if (b) c->ph ^= 4;
            point(m, c->ph, 0, x, y);
            break;
        }
        return;
    }
    if (k < br) {
        /* V.17's bridge: Table 5's 16 bits, scrambled, each dibit a turn of
         * the state before */
        i = (k - eq) * 2 & 15;
        q = fp_scramble(m, c, 0x0111 >> (15 - i) & 1) << 1;
        q |= fp_scramble(m, c, 0x0111 >> (14 - i) & 1);
        c->ph = (c->ph + turn[q]) & 3;
        /* 5.1.4: segment 4's differential encoder starts from this
         * segment's first symbol */
        if (k == eq) c->enc.y = c->ph;
        abcd(c->ph, x, y);
        return;
    }
    if (k == br) {
        if (m->fam == FP_FAM_V29) c->reg = 0;           /* Appendix II: zeros fed in until now */
        if (m->fam == FP_FAM_V17) {
            static const uint8_t y12[4] = { 0, 1, 3, 2 };       /* Figure 2-5/V.32 bis: A 00, B 01, C 11, D 10 */
            c->enc.y = y12[m->bridge[brief] ? c->enc.y : c->ph];
            c->enc.st = 0;
        }
    }
    for (q = 0, i = 0; i < m->bits; i++) q = q << 1 | fp_scramble(m, c, 1);
    fp_encode(m, c, q, x, y);
}
