/* The page modulations' receiver: V.17, V.29, V.27 ter, half duplex.
 *
 * Front end: the line's samples brought to baseband, a bank of
 * fractional-delay matched filters (root raised cosine) evaluated twice a
 * symbol where the timing loop asks. Timing: band-edge recovery, as v32/'s
 * receiver has it: two narrow resonators at the carrier -+ half the symbol
 * rate, whose product turns at the symbol rate and whose phase is the timing
 * error; it needs no decisions and no carrier.
 *
 * Every training begins with alternations of two points, so:
 *   HUNT   the line is watched for them: a signal whose alternating part,
 *          half the difference of samples a symbol apart, turns over every
 *          symbol. Then the timing is set at once from the band edges'
 *          phase, and the gain from the power.
 *   ALT    the two points are averaged as they arrive, until the
 *          alternation turns over: segment 2 of every one of them starts
 *          with the opposites. Which symbol did is where the summed
 *          likeness to the averages was largest.
 *   TRAIN  the T/2 equaliser starts from one tap, scaled and turned by the
 *          averages (or from the last good training's taps), and learns the
 *          known sequence; the carrier loop runs with it.
 *   DATA   from the last segment, scrambled ones, on: decisions; V.17's by
 *          v32/'s Viterbi decoder. The ones say whether the rate is right.
 *
 * The signal gone (a quarter of its power left): nothing is learnt, decided
 * bits are held back. Back within 30 ms, a gap: they are handed on, and all
 * is still in step. Not back: the end, and they are dropped. */
#include <stddef.h>
#include "fpump.h"
#include "fp_tabs.h"
#include "../modem/sintab.h"
#include "../modem/fixmath.h"

#define U         V32_UNIT
#define TARGET    ((int32_t)40 * U * U)         /* mean |point|^2 */
#define SAMPLE    (FP_RXQ * 256)
#define RES_SHIFT 8
#define Q24       (1 << 24)
/* |y|^2 of alternations at -47 dBm0 (RMS 70 on the line): y has 4
 * fractional bits, and V.27 ter's have half the power left */
#define PW_MIN    ((int64_t)70 * 70 * 256)
#define LOST_MS   30

enum { HUNT, ALT, TRAIN, DATA };

/* what each family's alternations look like: the least their alternating
 * part has of the power (in 16ths; V.17's 1/3 on a flat line, V.29's 5/8 or
 * 5/7, V.27 ter's all), how long before they are believed (T/2), the
 * smoothing, and the T/2 samples the gain is measured over */
static const struct { uint8_t part, run, sh, agc; } hunt[3] = {
    { 3, 48, 4, 48 }, { 7, 40, 4, 32 }, { 11, 20, 3, 12 },
};

static void restart(fp_rxq *q)
{
    int i;
    q->step = HUNT;
    for (i = 0; i < 4; i++) q->yr[i] = q->yi[i] = 0;
    q->yp = 0;
    q->pw = q->ap = q->am = q->ax = 0; q->run = 0;
    q->gain = 0; q->t_integ = q->kept ? q->gclock : 0;
}

void fp_rxq_init(fp_rx_t *r, const fp_mod *m, int brief, int keep)
{
    fp_rxq *q = &r->u.q;
    uint32_t e;
    int i;
    q->kept = keep && q->good && q->gfam == (fp_fam)m->fam && q->gshape == m->shape;
    if (!q->kept) { q->good = 0; q->gstart = 0; }
    q->m = m; q->s = &fp_shapes[m->shape]; q->brief = brief;
    for (i = 0; i < 2 * FP_RING; i++) q->bi[i] = q->bq[i] = 0;
    q->pos = 0;
    q->cph = 0; q->dph = fp_carrier(m);
    q->tnext = q->s->half; q->half = 0;
    q->lr = q->li = q->ur = q->ui = 0;
    e = (uint32_t)(((uint64_t)q->s->baud << 31) / 8000u);       /* half the symbol rate */
    q->lc = tab_cos(q->dph - e); q->ls = tab_sin(q->dph - e);
    q->uc = tab_cos(q->dph + e); q->us = tab_sin(q->dph + e);
    q->level = 0; q->low = q->freeze = 0; q->mse = 0;
    restart(q);
}

/* ---- small arithmetic ---- */

static int32_t clip(int32_t v, int32_t lim) { return v > lim ? lim : v < -lim ? -lim : v; }

/* the angle of re + j im, 2^32 a turn (to 1 / 4096 of one) */
static uint32_t angle(int64_t re, int64_t im)
{
    static const uint32_t at[12] = {            /* atan 2^-i */
        536870912u, 316933406u, 167458907u, 85004756u, 42667331u, 21354465u,
        10679838u, 5340245u, 2670163u, 1335087u, 667544u, 333772u,
    };
    uint32_t a = 0;
    int64_t m = (re < 0 ? -re : re) + (im < 0 ? -im : im);
    int32_t x, y, t;
    int i;
    if (!m) return 0;
    while (m >= (int64_t)1 << 28) { re /= 2; im /= 2; m >>= 1; }
    while (m < (int64_t)1 << 26) { re *= 2; im *= 2; m *= 2; }
    x = (int32_t)re; y = (int32_t)im;
    if (x < 0) { x = -x; y = -y; a = 0x80000000u; }
    for (i = 0; i < 12; i++) {
        t = x;
        if (y >= 0) { x += y >> i; y -= t >> i; a += at[i]; }
        else { x -= y >> i; y += t >> i; a -= at[i]; }
    }
    return a;
}

/* ---- timing ---- */

/* the phase of the band edges' beat at the instant p / 48 sample back,
 * through the filter's 16 samples: 0 when that instant is a symbol's middle;
 * positive when it is late. 0 in *ok when there is nothing on the edges */
static uint32_t beat(const fp_rxq *q, int p, int *ok)
{
    int64_t re = (int64_t)q->ur * q->lr + (int64_t)q->ui * q->li;
    int64_t im = (int64_t)q->ui * q->lr - (int64_t)q->ur * q->li;
    uint32_t turn = q->s->turn;
    *ok = re > 1024 || re < -1024 || im > 1024 || im < -1024;
    return angle(re, im) - 16 * turn - turn / FP_RXQ * (uint32_t)p;
}

static void timing(fp_rxq *q, int p)
{
    int ok;
    /* 1024 a quarter turn, as v32_rx.c's, no more than that */
    int32_t e = clip((int32_t)beat(q, p, &ok) >> 20, 1024);
    if (!ok) return;
    if (q->step == ALT) { q->tnext -= e * 2; return; }
    if (q->step == TRAIN && !q->kept && q->m->fam == FP_FAM_V17 && !q->brief) {
        /* at the data's pace 100 ppm take 2500 symbols to settle. (V.29's
         * training is too short to average its own pattern's noise out) */
        q->t_integ = clip(q->t_integ + e * 4, 400000);
        q->tnext -= e >> 4;
    } else {
        /* what the data itself puts on the edges is noise here, and most of
         * the error there is on a line that takes them down: slowly, then,
         * once the clock is known */
        int slow = q->kept || q->k > 4096;
        q->t_integ = clip(q->t_integ + (slow ? e >> 2 : e), 400000);
        q->tnext -= slow ? e >> 6 : e >> 5;
    }
    q->tnext -= q->t_integ >> 14;
}

/* ---- the equaliser and the carrier loop ---- */

static void equalise(const fp_rxq *q, int32_t *zr, int32_t *zi)
{
    const int16_t *xr = q->xr + q->xp, *xi = q->xi + q->xp;
    int64_t ar = 0, ai = 0;
    int k, n = q->s->eqn;
    for (k = 0; k < n; k++) {
        ar += (int64_t)q->wr[k] * xr[k] - (int64_t)q->wi[k] * xi[k];
        ai += (int64_t)q->wr[k] * xi[k] + (int64_t)q->wi[k] * xr[k];
    }
    *zr = clip((int32_t)(ar >> 24), 16 * U);
    *zi = clip((int32_t)(ai >> 24), 16 * U);
}

/* one step against the point (dx, dy) for the output (pr, pi) after the
 * carrier (c, s); 2^-sh the equaliser's step (6: a third of the error gone
 * with every symbol at 32 taps), fast: the carrier loop's */
static void learn(fp_rxq *q, int32_t pr, int32_t pi, int dx, int dy, int32_t c, int32_t s, int sh, int fast)
{
    const int16_t *xr = q->xr + q->xp, *xi = q->xi + q->xp;
    int32_t er = pr - dx, ei = pi - dy, fr, fi, im, perr, rnd = 1 << (sh - 1);
    int k, n = q->s->eqn;
    /* the phase error in radians, Q12, as the mean point sees it: im / 2560
     * is im 4096 / TARGET. The outer points weigh more, as they should */
    im = pi * dx - pr * dy;
    perr = clip(im / 2560, 2048);
    /* (a kept frequency is right already: a short train must not move it) */
    q->freq = clip(q->freq + perr * (fast && !q->kept ? 326 : 20), q->s->fmax);
    q->theta += (uint32_t)(perr * (fast ? 20861 : 5215) + q->freq);
    fr = (er * c - ei * s) >> 15;
    fi = (ei * c + er * s) >> 15;
    for (k = 0; k < n; k++) {
        q->wr[k] -= (fr * xr[k] + fi * xi[k] + rnd) >> sh;
        q->wi[k] -= (fi * xr[k] - fr * xi[k] + rnd) >> sh;
    }
    /* a line gone mad must not run them over: 32 steps add less than 2^30 */
    if (!(q->k & 31))
        for (k = 0; k < n; k++) { q->wr[k] = clip(q->wr[k], 8 * Q24); q->wi[k] = clip(q->wi[k], 8 * Q24); }
}

/* V.17's segment 2 from another start of the scrambler than Table 4's. Its
 * bits still follow the scrambler's rule, so its state can be read from them.
 * FIND_NOT: the reference is Table 4's. FIND_DONE: it is the sender's own.
 * FIND_CIRCLE: the four points have one distance from the middle, and the
 *   equaliser learns that alone, whatever the carrier's phase.
 * FIND_BITS: decisions, right but for a quarter turn or more. Of the four
 *   turns the one whose bits descramble to ones is the sender's. */
enum { FIND_NOT, FIND_DONE, FIND_CIRCLE, FIND_BITS };
#define FIND_AFTER  256         /* symbols the reference gets to explain the signal */
#define FIND_LEARN  512         /* symbols on the circle */
#define FIND_ONES   64          /* ones in a row that settle it; the state is 23 bits */

static void find_begin(fp_rxq *q)
{
    int i;
    for (i = 0; i < FP_EQN; i++) q->wr[i] = q->wi[i] = 0;
    q->wr[q->s->eqn / 2] = q->w0;
    q->freq = q->f0;
    for (i = 0; i < 4; i++) { q->found[i] = 0; q->nfound[i] = 0; }
    q->k0 = q->k;
    q->blind = FIND_CIRCLE;
}

/* the point to learn from, for the output (pr, pi) */
static void find_point(fp_rxq *q, int32_t pr, int32_t pi, int *dx, int *dy)
{
    static const uint8_t dibit[4] = { 3, 2, 0, 1 };     /* Table 4: A 11, B 10, C 00, D 01 */
    int s, turn, i;
    if (q->blind == FIND_CIRCLE) {
        int32_t a = (int32_t)isqrt_u64((uint64_t)((int64_t)pr * pr + (int64_t)pi * pi)), r = (int32_t)isqrt_u64((uint64_t)TARGET);
        if (a < 1) a = 1;
        *dx = (int)((int64_t)pr * r / a); *dy = (int)((int64_t)pi * r / a);
        if (q->k - q->k0 >= FIND_LEARN) q->blind = FIND_BITS;
        return;
    }
    s = fp_slice4(pr, pi, dx, dy);
    for (turn = 0; turn < 4; turn++) {
        fp_coder c = q->ref;
        c.reg = q->found[turn];
        for (i = 1; i >= 0; i--)
            q->nfound[turn] = fp_descramble(q->m, &c, dibit[(s + turn) & 3] >> i & 1) ? q->nfound[turn] + 1 : 0;
        q->found[turn] = c.reg;
        if (q->nfound[turn] < FIND_ONES) continue;
        q->ref.reg = c.reg;
        q->ref.ph = (s + turn) & 3;
        q->theta -= (uint32_t)turn << 30;
        q->blind = FIND_DONE;
        return;
    }
}

/* Where the bridge began. Another start than Table 4's need not begin with the
 * opposites of A and B, and then the alternations' last symbol was taken some
 * symbols late. The segment before is the scrambler fed with ones, the bridge
 * is Table 5's 16 bits: the boundary both fit best gives the symbol count */
static void find_bridge(fp_rxq *q)
{
    static const uint8_t tab4[4] = { 2, 3, 1, 0 }, turned[4] = { 1, 0, 2, 3 };  /* Tables 4 and 6 */
    int at, i, j, best = 0, slip = 0;
    for (at = 0; at <= FP_EARLY + 2; at++) {
        fp_coder c = q->ref;
        int same = 0;
        c.reg = q->tail_reg;
        for (i = 0; i < FP_TAIL; i++) {
            int in = 3, d, s;
            if (i >= at) { j = (i - at) * 2 & 15; in = 0x0111 >> (14 - j) & 3; }
            d = fp_scramble(q->m, &c, in >> 1) << 1; d |= fp_scramble(q->m, &c, in & 1);
            s = i < at ? tab4[d] : i ? (q->tail[i - 1] + turned[d]) & 3 : -1;
            same += s == q->tail[i];
        }
        if (same > best) { best = same; slip = FP_EARLY - at; }
    }
    if (best >= FP_TAIL * 3 / 4) {
        uint32_t reg = q->tail_reg;
        q->k += slip;
        /* the scrambler run back to its start: the short trainings to come
         * begin from the same one */
        for (i = 2 * (q->m->eq[0] - FP_EARLY + slip); i > 0; i--)
            reg = reg >> 1 | (~(reg ^ reg >> 18) & 1) << 22;
        q->gstart = reg;
    }
    q->blind = FIND_NOT;                                /* looked for once */
}

/* the training's steps: large first, small when it has to be good */
static int train_step(const fp_rxq *q)
{
    int n = q->k - q->k0, left = q->m->alt[q->brief] + q->m->eq[q->brief] - q->k;
    if (q->kept) return 8;
    if (n < 64 || q->brief) return 5;
    if (left > 1000) return 6;
    return left > 100 ? 7 : 8;
}

static void failed(fp_rx_t *r) { r->state = FP_RX_FAILED; }

/* what a short training can start from: this one's result (first), then what
 * a good page makes of it, a quarter at a time: the equaliser and the clock
 * go on settling long after the training */
static void remember(fp_rxq *q, int first)
{
    int k;
    for (k = 0; k < FP_EQN; k++) {
        int32_t r = clip((q->wr[k] + 1024) / 2048, 32767), i = clip((q->wi[k] + 1024) / 2048, 32767);
        q->gwr[k] = (int16_t)(first ? r : q->gwr[k] + (r - q->gwr[k]) / 4);
        q->gwi[k] = (int16_t)(first ? i : q->gwi[k] + (i - q->gwi[k]) / 4);
    }
    q->gfreq = first ? q->freq : q->gfreq + (q->freq - q->gfreq) / 4;
    q->gclock = first ? q->t_integ : q->gclock + (q->t_integ - q->gclock) / 4;
    q->good = 1; q->gfam = (fp_fam)q->m->fam; q->gshape = q->m->shape;
}

/* a symbol's bits, scrambled, the first on top; n: which symbol it is */
static void bits(fp_rx_t *r, int v, int n)
{
    fp_rxq *q = &r->u.q;
    int i, b, hold = q->low > (q->m->fam == FP_FAM_V17 ? FP_LOW_HOLD17 : FP_LOW_HOLD);
    for (i = q->m->bits - 1; i >= 0; i--) {
        b = fp_descramble(q->m, &q->c, v >> i & 1);
        if (n >= q->kend) fp_bit(r, hold, b);
        /* the descrambler needs 23 bits before it is right */
        else if (q->m->fam == FP_FAM_V27 || n >= q->kend - 40) { q->nones++; q->ones += b; }
    }
    if (n == q->kend - 1) {
        /* the ones of the last segment: half of them if this is another rate
         * or no training at all */
        if (q->ones * 8 < q->nones * 5) { failed(r); return; }
        remember(q, 1);
        r->state = FP_RX_DATA;
    }
}

static void symbol(fp_rx_t *r)
{
    fp_rxq *q = &r->u.q;
    int32_t zr, zi, c, s, pr, pi, er, ei;
    int dx = 0, dy = 0, sh, v = -1, i, n = q->k, eqend = q->m->alt[q->brief] + q->m->eq[q->brief];
    int ones = q->kend - q->m->ones;

    equalise(q, &zr, &zi);
    s = tab_sin(q->theta); c = tab_cos(q->theta);
    pr = (zr * c + zi * s) >> 15;
    pi = (zi * c - zr * s) >> 15;

    if (n < eqend) {
        /* not three quarters of the signal explained by the reference */
        if (q->m->fam == FP_FAM_V17 && !q->kept && !q->brief && q->blind == FIND_NOT
            && n == q->k0 + FIND_AFTER && q->mse > 40 * 4096 / 4) find_begin(q);
        if (q->blind == FIND_DONE && n == eqend - FP_EARLY) q->tail_reg = q->ref.reg;
        if (q->blind > FIND_DONE) find_point(q, pr, pi, &dx, &dy);
        else if (q->blind == FIND_DONE && n >= eqend - FP_EARLY) q->tail[n - eqend + FP_EARLY] = (uint8_t)fp_slice4(pr, pi, &dx, &dy);
        else fp_train_point(q->m, &q->ref, q->brief, n, &dx, &dy);
        sh = train_step(q);
    } else if (n < ones) {
        /* V.17's bridge: some set bits in it that ours has not */
        i = fp_slice4(pr, pi, &dx, &dy);
        sh = 8;
        if (q->blind == FIND_DONE && n < eqend + FP_AFTER) {
            q->tail[n - eqend + FP_EARLY] = (uint8_t)i;
            if (n == eqend + FP_AFTER - 1) find_bridge(q);
        }
    } else {
        if (n == ones) {
            q->step = DATA;
            q->c = q->ref;                              /* V.29's and V.27 ter's descrambler and phase */
            if (q->m->fam == FP_FAM_V29) q->c.reg = 0;
            q->ones = q->nones = 0; q->yprev = 0;
            if (q->m->fam == FP_FAM_V17) v32_vit_init(&q->vit, q->m->rate);
            /* not half of the signal's power explained: no training of ours */
            if (q->mse > 40 * 4096 / 4) { failed(r); return; }
        }
        if (q->m->fam == FP_FAM_V17) {
            int hard, l = v32_vit_step(&q->vit, pr, pi, &hard);
            v32_point(q->m->rate, hard, &dx, &dy);
            dx *= U; dy *= U;
            n -= V32_VDEPTH - 1;
            if (l >= 0) v = v32_decode_bits(q->m->rate, l, &q->yprev);
        } else v = fp_slice(q->m, &q->c, pr, pi, &dx, &dy);
        sh = q->k < q->kend ? 8 : 10;
    }
    er = (pr - dx) >> 3; ei = (pi - dy) >> 3;
    if (q->freeze) { q->theta += (uint32_t)q->freq; if (!q->low) q->freeze--; }
    else {
        q->mse += (er * er + ei * ei - q->mse) >> 5;
        learn(q, pr, pi, dx, dy, c, s, sh, q->step == TRAIN);
    }
    /* (20 dB, and not in the fading end) */
    if (q->k > q->kend && !(q->k & 255) && !q->freeze && q->pw * 2 > q->level && q->mse < 40 * 4096 / 100) remember(q, 0);
    if (q->k < 1 << 30) q->k++;
    if (v >= 0) bits(r, v, n);
}

/* ---- the alternations ---- */

/* whether they are seen through the kept equaliser. V.27 ter's 14 are fewer
 * than it holds */
static int through(const fp_rxq *q) { return q->kept && q->m->fam != FP_FAM_V27; }

/* With the scrambler's start known, which of the last symbols was segment 2's
 * first: the one with which the alternations and what follows them are most
 * like what came, whatever the phase */
static void find_start(fp_rxq *q)
{
    int px[2], py[2], ex[FP_SEEN], ey[FP_SEEN], s, j, x, y, n = q->m->eq[1];
    int64_t best = -1;
    fp_coder c = q->ref;
    c.start = q->gstart;
    for (j = 0; j < 2; j++) fp_train_point(q->m, &c, 1, j, &px[j], &py[j]);
    for (j = 0; j < n; j++) fp_train_point(q->m, &c, 1, q->m->alt[1] + j, &ex[j], &ey[j]);
    for (s = 1; s <= n; s++) {
        int64_t re = 0, im = 0;
        for (j = 0; j < FP_SEEN && j <= q->nalt; j++) {         /* j symbols ago */
            int at = (q->nalt - j) & (FP_SEEN - 1);
            if (j < s) { x = ex[s - 1 - j]; y = ey[s - 1 - j]; }
            else { x = px[~(j - s) & 1]; y = py[~(j - s) & 1]; }        /* the last is a B */
            re += (int64_t)q->sr[at] * x + (int64_t)q->si[at] * y;
            im += (int64_t)q->si[at] * x - (int64_t)q->sr[at] * y;
        }
        re >>= 12; im >>= 12;
        if (re * re + im * im > best) { best = re * re + im * im; q->since = s; }
    }
}

/* on to the training: `since` symbols ago was the alternation's last */
static void start_training(fp_rx_t *r)
{
    fp_rxq *q = &r->u.q;
    fp_coder t;
    int64_t re = 0, im = 0;
    int32_t pw = 0, g, k;
    int32_t vr[2], vi[2];
    int px[2], py[2], i, x, y, n = q->s->eqn, last, age;
    if (q->gstart) find_start(q);
    t.start = q->gstart;
    t.reg = 0; t.run = 0; t.ph = 0; t.enc.y = 0; t.enc.st = 0;
    last = q->nalt - q->since;
    /* A and B against what came: gain and phase together */
    for (i = 0; i < 2; i++) {
        int p = (last + 1 + i) & 1;                     /* the last is a B */
        fp_train_point(q->m, &t, q->brief, i, &px[i], &py[i]);
        vr[i] = q->ar[p]; vi[i] = q->ai[p];
        re += (int64_t)vr[i] * px[i] + (int64_t)vi[i] * py[i];
        im += (int64_t)vi[i] * px[i] - (int64_t)vr[i] * py[i];
        pw += (px[i] >> 4) * (px[i] >> 4) + (py[i] >> 4) * (py[i] >> 4);
    }
    g = (int32_t)isqrt_u64((uint64_t)((re >> 8) * (re >> 8) + (im >> 8) * (im >> 8)));       /* |G| pw */
    if ((int64_t)g * g < (int64_t)q->e_alt * 2 * pw * 5 / 8 && q->m->fam != FP_FAM_V27) {
        /* not alike. Their mean is the carrier, half their difference the
         * band's edges, and a line's group delay turns the one against the
         * other: then the carrier's alone, the band's middle */
        x = px[0] + px[1]; y = py[0] + py[1];
        re = (int64_t)(vr[0] + vr[1]) * x + (int64_t)(vi[0] + vi[1]) * y;
        im = (int64_t)(vi[0] + vi[1]) * x - (int64_t)(vr[0] + vr[1]) * y;
        pw = (x >> 4) * (x >> 4) + (y >> 4) * (y >> 4);
        g = (int32_t)isqrt_u64((uint64_t)((re >> 8) * (re >> 8) + (im >> 8) * (im >> 8)));
    }
    /* less than a quarter of what the gain was set for: nothing of ours */
    if (g < pw / 4 || g < 1) { restart(q); return; }
    q->theta = angle(re, im);
    q->freq = q->kept ? q->gfreq : 0;
    if (!q->kept && q->m->shape == 0) {
        /* over 14 symbols: 100 Hz off (V.17 for V.29 and back) shows as
         * well over ours */
        int32_t f = (int32_t)angle(q->fr, q->fi) / 14;
        if (f > q->s->fmax * 3 / 2 || f < -(q->s->fmax * 3 / 2)) { restart(q); return; }
        q->freq = clip(f, q->s->fmax);
    }
    /* the averages are old: half a symbol and `since`, and what smoothing by
     * 2^-sh every other symbol lags. The equaliser's next output is n / 4
     * behind the line, or the next of what they were taken from */
    age = q->since + 1 + 2 * ((1 << (q->m->fam == FP_FAM_V27 ? 2 : 3)) - 1) - (through(q) ? 0 : n / 4);
    q->theta += (uint32_t)q->freq * (uint32_t)age;
    for (i = 0; i < FP_EQN; i++) {
        q->wr[i] = q->kept ? q->gwr[i] * 2048 : 0;
        q->wi[i] = q->kept ? q->gwi[i] * 2048 : 0;
    }
    if (!q->kept) {
        k = (int32_t)(((int64_t)pw << 24) / g);
        q->wr[n / 2] = clip(k, 4 * Q24);
    }
    q->ref = t;
    q->mse = 0;
    /* the first of segment 2 came since - 1 symbols ago; the equaliser's
     * centre is n / 4 behind that. (Or the likeness was seen at its output.) */
    q->k = q->m->alt[q->brief] + q->since - (through(q) ? 0 : n / 4);
    /* the reference from there: segment 2 has to be run through from its start */
    for (i = q->m->alt[q->brief]; i < q->k; i++) fp_train_point(q->m, &q->ref, q->brief, i, &x, &y);
    if (q->kept && !through(q)) {
        /* the phase behind the kept taps: from the point there now */
        equalise(q, &vr[0], &vi[0]);
        fp_train_point(q->m, &t, q->brief, q->k - 1, &x, &y);
        q->theta = angle((int64_t)vr[0] * x + (int64_t)vi[0] * y, (int64_t)vi[0] * x - (int64_t)vr[0] * y)
            + (uint32_t)q->freq;
    }
    q->k0 = q->k;
    q->w0 = q->wr[n / 2]; q->f0 = q->freq;
    q->blind = FIND_NOT;
    q->kend = fp_train_syms(q->m, q->brief);
    q->step = TRAIN;
    q->freeze = 0;
    r->state = FP_RX_TRAIN;
}

static void alternations(fp_rx_t *r)
{
    fp_rxq *q = &r->u.q;
    const int16_t *xr = q->xr + q->xp, *xi = q->xi + q->xp;
    int32_t vr = xr[0], vi = xi[0], like;
    int p = q->nalt & 1, sh = q->m->fam == FP_FAM_V27 ? 2 : 3;
    if (q->nalt >= 16) {
        q->fr += (int64_t)xr[0] * xr[28] + (int64_t)xi[0] * xi[28];
        q->fi += (int64_t)xi[0] * xr[28] - (int64_t)xr[0] * xi[28];
    }
    if (through(q)) {
        equalise(q, &vr, &vi);
        if (q->nalt < q->s->eqn / 2) { q->nalt++; return; }     /* not full yet */
    }
    q->sr[q->nalt & (FP_SEEN - 1)] = (int16_t)clip(vr, 32767); q->si[q->nalt & (FP_SEEN - 1)] = (int16_t)clip(vi, 32767);
    if (q->agc_n < 2) { q->ar[p] = vr; q->ai[p] = vi; q->agc_n++; q->nalt++; return; }
    like = (vr >> 4) * (q->ar[p] >> 4) + (vi >> 4) * (q->ai[p] >> 4);
    if (like > 0) {
        q->ar[p] += (vr - q->ar[p]) >> sh; q->ai[p] += (vi - q->ai[p]) >> sh;
        q->e_alt = (q->ar[0] >> 4) * (q->ar[0] >> 4) + (q->ai[0] >> 4) * (q->ai[0] >> 4);
        q->e_alt = q->e_alt / 2 + ((q->ar[1] >> 4) * (q->ar[1] >> 4) + (q->ai[1] >> 4) * (q->ai[1] >> 4)) / 2;
    }
    q->cum += like; q->since++; q->nalt++;
    if (q->cum >= q->top) { q->top = q->cum; q->since = 0; }
    if (q->top - q->cum > 3 * (int64_t)q->e_alt) {
        q->nalt--;                                      /* this symbol's number */
        start_training(r);
    }
    /* longer than anyone's: something else, or their end went by */
    else if (q->nalt > q->m->alt[q->brief] + q->m->alt[q->brief] / 2 + 40) restart(q);
}

/* the watch for them: 1 when they are there */
static int watch(fp_rxq *q, int32_t yr, int32_t yi)
{
    int f = q->m->fam, sh = q->brief && f == FP_FAM_V27 ? 2 : hunt[f].sh;
    int32_t dr, di, er, ei;
    /* halves of differences a symbol apart: now, and a symbol ago */
    dr = (yr - q->yr[(q->yp + 2) & 3]) / 2; di = (yi - q->yi[(q->yp + 2) & 3]) / 2;
    er = (q->yr[(q->yp + 2) & 3] - q->yr[q->yp & 3]) / 2; ei = (q->yi[(q->yp + 2) & 3] - q->yi[q->yp & 3]) / 2;
    q->yr[q->yp & 3] = yr; q->yi[q->yp & 3] = yi; q->yp = (q->yp + 1) & 3;
    q->ap += ((int64_t)dr * dr + (int64_t)di * di - q->ap) >> sh;
    q->am += ((int64_t)dr * er + (int64_t)di * ei - q->am) >> sh;
    q->ax += ((int64_t)di * er - (int64_t)dr * ei - q->ax) >> sh;
    /* turned over each symbol, and by just that: 100 Hz off is 15 degrees */
    if (q->pw > PW_MIN && q->ap * 16 > q->pw * hunt[f].part && -q->am * 8 > q->ap * 7
        && q->ax * 6 < -q->am && -q->ax * 6 < -q->am) q->run++;
    else q->run = 0;
    return q->run >= (q->brief && f == FP_FAM_V27 ? 6 : hunt[f].run);
}

static void half_symbol(fp_rx_t *r, int32_t yr, int32_t yi, int p)
{
    fp_rxq *q = &r->u.q;
    int64_t pw = (int64_t)yr * yr + (int64_t)yi * yi;
    int32_t gr, gi;
    int ok, n = q->s->eqn;
    q->pw += (pw - q->pw) >> 3;
    q->half ^= 1;

    if (q->step == HUNT) {
        if (!watch(q, yr, yi)) return;
        /* this instant becomes a symbol's middle: the next one half a symbol
         * after where that should have been */
        q->tnext -= (int32_t)(((int64_t)(int32_t)beat(q, p, &ok) * (2 * q->s->half)) / ((int64_t)1 << 32));
        if (q->tnext <= SAMPLE / 4) q->tnext += 2 * q->s->half;
        q->half = 0;
        q->step = ALT;
        q->agc = 0; q->agc_n = 0;
        return;
    }
    if (q->gain == 0) {
        uint64_t avg;
        int want = q->brief && q->m->fam == FP_FAM_V27 ? 0 : hunt[q->m->fam].agc, i;
        q->agc += pw;
        if (++q->agc_n < want || q->half) return;       /* ends on a symbol's middle */
        avg = want ? (uint64_t)(q->agc / q->agc_n) : (uint64_t)q->pw;
        if (avg < 1) avg = 1;
        /* alt_pw is in 16ths, avg has 4 fractional bits: the root of
         * alt_pw 2^4 2^32 / avg */
        q->gain = clip((int32_t)isqrt_u64(((uint64_t)q->m->alt_pw << 36) / avg), 1 << 24);
        if (q->gain < 1) q->gain = 1;
        for (i = 0; i < 2 * FP_EQN; i++) q->xr[i] = q->xi[i] = 0;
        q->xp = 0;
        q->agc_n = 0; q->nalt = 0; q->since = 0;
        q->cum = q->top = q->fr = q->fi = 0; q->e_alt = 1;
        if (q->kept) for (i = 0; i < FP_EQN; i++) { q->wr[i] = q->gwr[i] * 2048; q->wi[i] = q->gwi[i] * 2048; }
        q->level = q->pw; q->low = 0;
    }
    gr = (int32_t)(((int64_t)yr * q->gain) >> 16);
    gi = (int32_t)(((int64_t)yi * q->gain) >> 16);
    q->xp = q->xp ? q->xp - 1 : n - 1;
    q->xr[q->xp] = q->xr[q->xp + n] = (int16_t)clip(gr, 32 * U - 1);
    q->xi[q->xp] = q->xi[q->xp + n] = (int16_t)clip(gi, 32 * U - 1);

    /* the signal there or not */
    if (q->pw * 4 < q->level) {
        q->low++;
        q->freeze = n / 2 + 2;                          /* until the equaliser is full again */
        if (q->low * q->s->half >= LOST_MS * 8 * SAMPLE) {
            if (q->step == ALT) restart(q);
            else r->state = r->state == FP_RX_DATA ? FP_RX_LOST : FP_RX_FAILED;
            return;
        }
    } else {
        if (q->low) { q->low = 0; if (r->nheld) fp_release(r); }
        /* the first of the data's symbols set it, the rest move it slowly */
        q->level += (q->pw - q->level) >> (q->step == DATA ? 8 : 5);
    }
    if (q->half) return;
    if (!q->low) timing(q, p);
    if (q->step == ALT) alternations(r); else symbol(r);
}

void fp_rxq_tick(fp_rx_t *r, int16_t x)
{
    fp_rxq *q = &r->u.q;
    int32_t t, c, s;
    int64_t v = (int64_t)x;

    /* the band's edges: y = (1 - 2^-8) e^jw y + x */
    t = (int32_t)(((int64_t)q->lr * q->lc - (int64_t)q->li * q->ls) >> 15);
    q->li = (int32_t)(((int64_t)q->li * q->lc + (int64_t)q->lr * q->ls) >> 15);
    q->lr = t - (t >> RES_SHIFT) + (int32_t)v; q->li -= q->li >> RES_SHIFT;
    t = (int32_t)(((int64_t)q->ur * q->uc - (int64_t)q->ui * q->us) >> 15);
    q->ui = (int32_t)(((int64_t)q->ui * q->uc + (int64_t)q->ur * q->us) >> 15);
    q->ur = t - (t >> RES_SHIFT) + (int32_t)v; q->ui -= q->ui >> RES_SHIFT;

    /* to baseband */
    q->cph += q->dph;
    c = tab_cos(q->cph); s = tab_sin(q->cph);
    q->pos = q->pos ? q->pos - 1 : FP_RING - 1;
    q->bi[q->pos] = q->bi[q->pos + FP_RING] = (int16_t)((x * c + 16384) >> 15);
    q->bq[q->pos] = q->bq[q->pos + FP_RING] = (int16_t)((-x * s + 16384) >> 15);

    q->tnext -= SAMPLE;
    if (q->tnext <= 0) {
        int p = -q->tnext / 256, i;
        const int16_t *h, *bi = q->bi + q->pos, *bq = q->bq + q->pos;
        int32_t ar = 0, ai = 0;
        if (p >= FP_RXQ) p = FP_RXQ - 1;
        if (p <= FP_RXQ / 2) {
            h = q->s->rx + p * FP_RXN;
            for (i = 0; i < FP_RXN; i++) { ar += bi[i] * h[i]; ai += bq[i] * h[i]; }
        } else {                                        /* the mirrored half of the bank */
            h = q->s->rx + (FP_RXQ - p) * FP_RXN + FP_RXN - 1;
            bi++; bq++;
            for (i = 0; i < FP_RXN; i++) { ar += bi[i] * h[-i]; ai += bq[i] * h[-i]; }
        }
        q->tnext += q->s->half;
        half_symbol(r, ar >> 10, ai >> 10, p);          /* 4 fractional bits, times 2: the analytic signal */
        if (q->tnext <= 0) q->tnext = 1;
    }
}
