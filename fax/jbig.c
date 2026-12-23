/* T.82 (JBIG) as T.85 has it for fax (jbig.h). */
#include <string.h>
#include "jbig_priv.h"

enum { M_NEWLEN = 5, M_ATMOVE = 6, M_COMMENT = 7, M_STUFF = 0, M_SDNORM = 2, M_SDRST = 3, M_ABORT = 4, ESC = 0xff };

/* ---- the arithmetic coder (6.8) ---- */

/* Table 24: LSZ, NMPS, and NLPS with SWTCH in the top bit */
static const struct { uint16_t lsz; uint8_t nmps, nlps; } prob[113] = {
    {0x5a1d,  1,129}, {0x2586,  2, 14}, {0x1114,  3, 16}, {0x080b,  4, 18}, {0x03d8,  5, 20},
    {0x01da,  6, 23}, {0x00e5,  7, 25}, {0x006f,  8, 28}, {0x0036,  9, 30}, {0x001a, 10, 33},
    {0x000d, 11, 35}, {0x0006, 12,  9}, {0x0003, 13, 10}, {0x0001, 13, 12}, {0x5a7f, 15,143},
    {0x3f25, 16, 36}, {0x2cf2, 17, 38}, {0x207c, 18, 39}, {0x17b9, 19, 40}, {0x1182, 20, 42},
    {0x0cef, 21, 43}, {0x09a1, 22, 45}, {0x072f, 23, 46}, {0x055c, 24, 48}, {0x0406, 25, 49},
    {0x0303, 26, 51}, {0x0240, 27, 52}, {0x01b1, 28, 54}, {0x0144, 29, 56}, {0x00f5, 30, 57},
    {0x00b7, 31, 59}, {0x008a, 32, 60}, {0x0068, 33, 62}, {0x004e, 34, 63}, {0x003b, 35, 32},
    {0x002c,  9, 33}, {0x5ae1, 37,165}, {0x484c, 38, 64}, {0x3a0d, 39, 65}, {0x2ef1, 40, 67},
    {0x261f, 41, 68}, {0x1f33, 42, 69}, {0x19a8, 43, 70}, {0x1518, 44, 72}, {0x1177, 45, 73},
    {0x0e74, 46, 74}, {0x0bfb, 47, 75}, {0x09f8, 48, 77}, {0x0861, 49, 78}, {0x0706, 50, 79},
    {0x05cd, 51, 48}, {0x04de, 52, 50}, {0x040f, 53, 50}, {0x0363, 54, 51}, {0x02d4, 55, 52},
    {0x025c, 56, 53}, {0x01f8, 57, 54}, {0x01a4, 58, 55}, {0x0160, 59, 56}, {0x0125, 60, 57},
    {0x00f6, 61, 58}, {0x00cb, 62, 59}, {0x00ab, 63, 61}, {0x008f, 32, 61}, {0x5b12, 65,193},
    {0x4d04, 66, 80}, {0x412c, 67, 81}, {0x37d8, 68, 82}, {0x2fe8, 69, 83}, {0x293c, 70, 84},
    {0x2379, 71, 86}, {0x1edf, 72, 87}, {0x1aa9, 73, 87}, {0x174e, 74, 72}, {0x1424, 75, 72},
    {0x119c, 76, 74}, {0x0f6b, 77, 74}, {0x0d51, 78, 75}, {0x0bb6, 79, 77}, {0x0a40, 48, 77},
    {0x5832, 81,208}, {0x4d1c, 82, 88}, {0x438e, 83, 89}, {0x3bdd, 84, 90}, {0x34ee, 85, 91},
    {0x2eae, 86, 92}, {0x299a, 87, 93}, {0x2516, 71, 86}, {0x5570, 89,216}, {0x4ca9, 90, 95},
    {0x44d9, 91, 96}, {0x3e22, 92, 97}, {0x3824, 93, 99}, {0x32b4, 94, 99}, {0x2e17, 86, 93},
    {0x56a8, 96,223}, {0x4f46, 97,101}, {0x47e5, 98,102}, {0x41cf, 99,103}, {0x3c3d,100,104},
    {0x375e, 93, 99}, {0x5231,102,105}, {0x4c0f,103,106}, {0x4639,104,107}, {0x415e, 99,103},
    {0x5627,106,233}, {0x50e7,107,108}, {0x4b85,103,109}, {0x5597,109,110}, {0x504f,107,111},
    {0x5a10,111,238}, {0x5522,109,112}, {0x59eb,111,240},
};

static void put8(jbig_ac_enc *e, int v)
{
    if (e->nout == (int)sizeof e->out) { e->put(e->user, e->out, sizeof e->out); e->nout = 0; }
    e->out[e->nout++] = (uint8_t)v;
}

/* an octet of SCD, as PSCD. The first is not sent, nor are zeros at the end:
 * the decoder reads zeros when there is no more (6.8.2.10) */
static void scd(jbig_ac_enc *e, int v)
{
    if (e->first) { e->first = 0; return; }
    if (!v) { e->zeros++; return; }
    for (; e->zeros; e->zeros--) put8(e, 0);
    put8(e, v);
    if (v == ESC) put8(e, M_STUFF);
}

void jbig_ac_start(jbig_ac_enc *e)      /* Figure 27 */
{
    e->a = 0x10000;
    e->c = 0;
    e->ct = 11;
    e->buffer = 0;
    e->first = 1;
    e->sc = e->zeros = 0;
}

static void settle(jbig_ac_enc *e, int carry)
{
    scd(e, e->buffer + carry);
    for (; e->sc; e->sc--) scd(e, carry ? 0 : 0xff);
}

static void renorm(jbig_ac_enc *e)      /* Figures 25 and 26 */
{
    do {
        e->a <<= 1;
        e->c <<= 1;
        if (--e->ct == 0) {
            uint32_t t = e->c >> 19;
            if (t > 0xff) { settle(e, 1); e->buffer = (int)(t & 0xff); }
            else if (t == 0xff) e->sc++;
            else { settle(e, 0); e->buffer = (int)t; }
            e->c &= 0x7ffff;
            e->ct = 8;
        }
    } while (e->a < 0x8000);
}

void jbig_ac_bit(jbig_ac_enc *e, uint8_t *cx, int bit)  /* Figures 22 to 24 */
{
    int s = *cx & 127, mps = *cx >> 7;
    uint32_t lsz = prob[s].lsz;
    e->a -= lsz;
    if (bit == mps) {
        if (e->a >= 0x8000) return;
        if (e->a < lsz) { e->c += e->a; e->a = lsz; }
        *cx = (uint8_t)(mps << 7 | prob[s].nmps);
    } else {
        if (e->a >= lsz) { e->c += e->a; e->a = lsz; }
        *cx = (uint8_t)(mps << 7 ^ prob[s].nlps);
    }
    renorm(e);
}

/* Figures 28 to 30. (Figure 30 has BUFFER + 1 on both its sides; without a
 * carry it is BUFFER, as Figure 26 has it) */
void jbig_ac_flush(jbig_ac_enc *e)
{
    uint32_t t = (e->a - 1 + e->c) & 0xffff0000u;
    e->c = t < e->c ? t + 0x8000 : t;
    e->c <<= e->ct;
    settle(e, e->c > 0x7ffffff);
    scd(e, (int)(e->c >> 19 & 0xff));
    scd(e, (int)(e->c >> 11 & 0xff));
}

static void byte_in(jbig_ac_dec *d)     /* Figure 36 */
{
    if (d->n) {
        d->c += (uint32_t)d->in[d->at] << 8;
        d->at = (d->at + 1) & 7;
        d->n--;
    }
    d->ct = 8;
}

void jbig_ac_open(jbig_ac_dec *d)       /* Figure 37 */
{
    d->c = 0;
    byte_in(d);
    d->c <<= 8;
    byte_in(d);
    d->c <<= 8;
    byte_in(d);
    d->a = 0x10000;
}

int jbig_ac_read(jbig_ac_dec *d, uint8_t *cx)           /* Figures 32 to 35 */
{
    int s = *cx & 127, bit = *cx >> 7, lps;
    uint32_t lsz = prob[s].lsz;
    d->a -= lsz;
    if (d->c >> 16 < d->a) {
        if (d->a >= 0x8000) return bit;
        lps = d->a < lsz;
    } else {
        lps = d->a >= lsz;
        d->c -= d->a << 16;
        d->a = lsz;
    }
    if (lps) {
        *cx = (uint8_t)((*cx & 128) ^ prob[s].nlps);
        bit ^= 1;
    } else {
        *cx = (uint8_t)((*cx & 128) | prob[s].nmps);
    }
    do {
        if (d->ct == 0) byte_in(d);
        d->a <<= 1;
        d->c <<= 1;
        d->ct--;
    } while (d->a < 0x8000);
    if (d->ct == 0) byte_in(d);
    return bit;
}

/* ---- the templates (6.7.1) ----
 * Three lines: the pixels x - 1 to x + 1 two rows up, x - 2 to x + 1 in the
 * row above, the adaptive one (x + 2 there, unless it was moved), x - 2 and
 * x - 1; from the context's top bit down. Two lines: x - 3 to x + 1 above,
 * the adaptive one, x - 4 to x - 1. Outside the page all is white */

#define SLNTP_CX3 0x0e5                 /* Figure 11 */
#define SLNTP_CX2 0x195                 /* Figure 12 */

static unsigned px(const uint8_t *line, int x)
{
    x += 8 * JBIG_LEFT;
    return line[x >> 3] >> (7 - (x & 7)) & 1u;
}

/* A line's pixels around those of octet i, for context(): 8 to the left, 8 to
 * the right */
static uint32_t near(const uint8_t *line, int i)
{
    return (uint32_t)line[i-1] << 16 | (uint32_t)line[i] << 8 | line[i+1];
}

/* the context of pixel x: l2 and l1 are near() of the lines above, w0 the
 * pixels before it */
static unsigned context(uint32_t l2, uint32_t l1, unsigned w0, int two_line, int at, const uint8_t *cur, int x)
{
    const int s = 13 - (x & 7);         /* to x + 2 */
    unsigned cx = two_line ? (l1 >> s & 63) << 4 | (w0 & 15) : (l2 >> (s + 1) & 7) << 7 | (l1 >> s & 31) << 2 | (w0 & 3);
    if (at) {
        int b = two_line ? 4 : 2;
        cx = (cx & ~(1u << b)) | px(cur, x - at) << b;
    }
    return cx;
}

/* Eight white pixels with white around them, most of a page, need but one
 * look: context 0 eight times over, and neither coder renormalizes. What it
 * takes from A; 0: one by one */
static uint32_t eight_white(const uint8_t *cx, uint32_t a)
{
    const uint32_t all = 8 * (uint32_t)prob[cx[0] & 127].lsz;
    return !(cx[0] >> 7) && a >= 0x8000 + all ? all : 0;
}

/* the nearest place in the row at hand that is no fixed pixel */
static int at_from(int two_line) { return two_line ? 5 : 3; }

/* ---- to send ---- */

static void put32(jbig_ac_enc *e, uint32_t v)
{
    put8(e, (int)(v >> 24)); put8(e, (int)(v >> 16 & 255)); put8(e, (int)(v >> 8 & 255)); put8(e, (int)(v & 255));
}

int jbig_enc_init(jbig_enc_t *e, const jbig_cfg *c, jbig_put_fn put, void *user)
{
    if (!e || !c || !put || c->width < 1 || c->width > T4_MAX_WIDTH || c->height < 0 || c->height > 0x7fffffff
        || c->stripe < 0 || c->stripe > 0x7fffffff || c->mx < 0 || c->mx > 127) return JBIG_EARG;
    memset(e, 0, sizeof *e);
    e->cfg = *c;
    if (!e->cfg.stripe) e->cfg.stripe = 128;
    else if (c->height && c->stripe > c->height) e->cfg.stripe = c->height;    /* T.85: 1 to YD */
    e->ac.put = put;
    e->ac.user = user;
    e->lntp = 1;
    put8(&e->ac, 0); put8(&e->ac, 0); put8(&e->ac, 1); put8(&e->ac, 0);         /* DL, D, P, fill */
    put32(&e->ac, (uint32_t)c->width);
    put32(&e->ac, c->height ? (uint32_t)c->height : 0xffffffffu);
    put32(&e->ac, (uint32_t)e->cfg.stripe);
    put8(&e->ac, c->mx); put8(&e->ac, 0); put8(&e->ac, 0);
    put8(&e->ac, (c->two_line ? 0x40 : 0) | (c->newlen || !c->height ? 0x20 : 0) | (c->tp ? 0x08 : 0));
    return 0;
}

static void marker(jbig_enc_t *e, int m) { put8(&e->ac, ESC); put8(&e->ac, m); }

static int ones(unsigned v)
{
    v = (v & 0x55) + (v >> 1 & 0x55);
    v = (v & 0x33) + (v >> 2 & 0x33);
    return (int)((v & 15) + (v >> 4));
}

/* how many pixels x of a, from <= x < to, are the same as b's x - back */
static int32_t alike(const uint8_t *a, const uint8_t *b, int back, int from, int to)
{
    int32_t n = 0;
    int i, first = from >> 3, last = (to - 1) >> 3;
    for (i = first; i <= last; i++) {
        int x = 8 * (i + JBIG_LEFT) - back;
        unsigned v = ((unsigned)b[x >> 3] << 8 | b[(x >> 3) + 1]) >> (8 - (x & 7)) & 0xff;
        v = ~(v ^ a[i + JBIG_LEFT]) & 0xff;
        if (i == first) v &= 0xffu >> (from & 7);
        if (i == last) v &= 0xff00u >> (((to - 1) & 7) + 1);
        n += ones(v);
    }
    return n;
}

/* T.82 Annex C: the first rows of each stripe show which place would have
 * told most about the pixel to be coded; if it is much better than the one
 * in use the next stripe has the adaptive pixel there. (Figure C.2 prints
 * the third condition with a < that no switch could pass, the one of Table
 * 28 included; it is a >) */
static void look(jbig_enc_t *e, const uint8_t *cur, const uint8_t *up)
{
    int n, from = at_from(e->cfg.two_line), mx = e->cfg.mx, to = e->cfg.width - 2, best = 0;
    int32_t all, max, min, lmax = 0, lmin, old;
    if (e->checked || mx < from || to <= mx) return;
    e->all += to - mx;
    e->same[0] += alike(cur, up, -2, mx, to);
    for (n = from; n <= mx; n++) e->same[n] += alike(cur, cur, n, mx, to);
    if (e->all < 2048) return;
    e->checked = 1;
    all = e->all;
    max = min = e->same[0];
    lmin = all;
    for (n = from; n <= mx; n++) {
        int32_t s = e->same[n];
        if (s > max) { max = s; best = n; }
        if (s < min) min = s;
        if (s > lmax) lmax = s;
        if (s < lmin) lmin = s;
    }
    old = e->same[e->at];
    if (all - max < all >> 3 && max - old > all - max && max - old > all >> 4
        && max - (all - old) > all - max && max - (all - old) > all >> 4
        && max - min > all >> 2 && (e->at || lmax - lmin > all >> 3)) e->want = best;
}

static void stripe_start(jbig_enc_t *e)
{
    if (e->cfg.reset) {                 /* as at the top of a page (6.2.5) */
        memset(e->cx, 0, sizeof e->cx);
        memset(e->line, 0, sizeof e->line);
        e->lntp = 1;
        e->at = 0;
    }
    if (e->want != e->at) {
        marker(e, M_ATMOVE);
        put32(&e->ac, 0);
        put8(&e->ac, e->want); put8(&e->ac, 0);
        e->at = e->want;
    }
    e->checked = 0;
    e->all = 0;
    memset(e->same, 0, sizeof e->same);
    jbig_ac_start(&e->ac);
}

static void stripe_end(jbig_enc_t *e)
{
    jbig_ac_flush(&e->ac);
    marker(e, e->cfg.reset ? M_SDRST : M_SDNORM);
    e->in_stripe = 0;
}

int jbig_enc_row(jbig_enc_t *e, const uint8_t *row)
{
    uint8_t *cur;
    const uint8_t *up, *up2;
    int x, w = e->cfg.width, octets = (w + 7) / 8, two = e->cfg.two_line, typical;
    unsigned w0 = 0;
    if (!row || e->done || e->rows == (e->cfg.height ? e->cfg.height : 0x7fffffff)) return JBIG_EARG;
    if (e->in_stripe == 0) stripe_start(e);
    cur = e->line[e->cur];
    up = e->line[(e->cur + 2) % 3];
    up2 = e->line[(e->cur + 1) % 3];
    memcpy(cur + JBIG_LEFT, row, (size_t)octets);
    if (w & 7) cur[JBIG_LEFT + octets - 1] &= (uint8_t)(0xff00 >> (w & 7));
    typical = e->cfg.tp && !memcmp(cur, up, sizeof(jbig_line));
    if (e->cfg.tp) {                    /* 6.5.1: SLNTP, whether LNTP is the row above's */
        jbig_ac_bit(&e->ac, &e->cx[two ? SLNTP_CX2 : SLNTP_CX3], typical != e->lntp);
        e->lntp = !typical;
    }
    if (!typical) {
        for (x = 0; x < w; ) {
            const int i = JBIG_LEFT + (x >> 3), to = x + 8 < w ? x + 8 : w;
            const uint32_t l2 = near(up2, i), l1 = near(up, i);
            uint32_t all;
            if (!e->at && !(l2 | l1 | cur[i] | (w0 & 15)) && to - x == 8 && (all = eight_white(e->cx, e->ac.a)) != 0) {
                e->ac.a -= all;
                x = to;
                continue;
            }
            for (; x < to; x++) {
                const unsigned bit = cur[i] >> (7 - (x & 7)) & 1u;
                uint8_t *cx = &e->cx[context(l2, l1, w0, two, e->at, cur, x)];
                const uint32_t left = e->ac.a - prob[*cx & 127].lsz;
                if (bit == *cx >> 7 && left >= 0x8000) e->ac.a = left;  /* jbig_ac_bit()'s most frequent way */
                else jbig_ac_bit(&e->ac, cx, (int)bit);
                w0 = w0 << 1 | bit;
            }
        }
        look(e, cur, up);
    }
    e->cur = (e->cur + 1) % 3;
    e->rows++;
    if (++e->in_stripe == e->cfg.stripe || e->rows == e->cfg.height) stripe_end(e);
    return 0;
}

int jbig_enc_end(jbig_enc_t *e)
{
    if (e->done || !e->rows) return JBIG_EARG;
    if (e->rows != e->cfg.height) {
        if (e->cfg.height && !e->cfg.newlen) return JBIG_EARG;
        if (e->in_stripe) stripe_end(e);
        marker(e, M_NEWLEN);            /* about the stripe before it: an empty one follows (6.2.6.2) */
        put32(&e->ac, (uint32_t)e->rows);
        marker(e, e->cfg.reset ? M_SDRST : M_SDNORM);
    }
    if (e->ac.nout) e->ac.put(e->ac.user, e->ac.out, (size_t)e->ac.nout);
    e->ac.nout = 0;
    e->done = 1;
    return 0;
}

/* ---- to receive ---- */

enum { ST_HEAD, ST_DATA, ST_ESC, ST_SEG, ST_SKIP, ST_DONE, ST_ERR };

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int header(jbig_dec_t *d)        /* 6.2.2, T.85 Table 1 */
{
    const uint8_t *h = d->buf;
    uint32_t xd = be32(h + 4);
    d->yd = be32(h + 8);
    d->l0 = be32(h + 12);
    if (h[0] > h[1] || !h[2] || !xd || !d->yd || !d->l0 || h[16] > 127) return JBIG_EDATA;
    if (h[1] || h[2] != 1 || xd > T4_MAX_WIDTH) return JBIG_EUNSUP;
    if ((h[19] & 7) == 6) return JBIG_EUNSUP;           /* a table for deterministic prediction follows */
    d->info.width = (int)xd;
    d->info.two_line = h[19] >> 6 & 1;
    d->info.newlen = h[19] >> 5 & 1;
    d->info.tp = h[19] >> 3 & 1;
    d->info.mx = h[16];
    d->info.stripe = d->l0 > 0x7fffffff ? 0x7fffffff : (long)d->l0;
    if (!d->info.newlen) {
        if (d->yd > d->max_rows) return JBIG_EDATA;
        d->info.height = (long)d->yd;
    }
    return 0;
}

static void row_out(jbig_dec_t *d)
{
    if (d->row) d->row(d->user, d->line[d->cur] + JBIG_LEFT);
    d->cur = (d->cur + 1) % 3;
    d->rows++;
    d->in_stripe++;
    d->x = 0;
    d->tp_read = 0;
}

/* the rest of the row at hand, as far as run() may go: 1 if that is all of it */
static int pixels(jbig_dec_t *d, uint8_t *cur, const uint8_t *up, const uint8_t *up2)
{
    const int w = d->info.width, two = d->info.two_line, at = d->at;
    int x = d->x;
    unsigned w0 = d->w0;
    uint32_t a = d->ac.a, c = d->ac.c;  /* d->ac has them when an octet may be taken */
    while (x < w) {
        const int i = JBIG_LEFT + (x >> 3), to = (x | 7) + 1 < w ? (x | 7) + 1 : w;
        const uint32_t l2 = near(up2, i), l1 = near(up, i);
        uint32_t all;
        if (!at && !(l2 | l1 | (w0 & 15)) && to - x == 8 && (all = eight_white(d->cx, a)) != 0 && c >> 16 < a - all) {
            a -= all;
            x = to;
            continue;
        }
        for (; x < to; x++) {
            uint8_t *cx = &d->cx[context(l2, l1, w0, two, at, cur, x)];
            const uint32_t left = a - prob[*cx & 127].lsz;
            unsigned bit = *cx >> 7;
            if (left >= 0x8000 && c >> 16 < left) {     /* jbig_ac_read()'s most frequent way */
                a = left;
            } else {
                d->ac.a = a;
                bit = (unsigned)jbig_ac_read(&d->ac, cx);
                a = d->ac.a; c = d->ac.c;
            }
            cur[i] |= (uint8_t)(bit << (7 - (x & 7)));
            w0 = w0 << 1 | bit;
            if (d->ac.n < 2 && !d->ended && x + 1 < w) {
                d->ac.a = a;
                d->x = x + 1;
                d->w0 = w0;
                return 0;
            }
        }
    }
    d->ac.a = a;
    d->x = x;
    return 1;
}

/* Decodes what the octets that are here allow. A pixel needs two of them at
 * the most, and is decoded only when they are here or the stripe's data are
 * over. That makes sure of the pixel as well: when a coder has flushed its
 * last pixel, the decoder has read every octet of the stripe before it
 * decodes that one. So with two octets left there are more pixels to come,
 * and no NEWLEN can take back a row that was handed on */
static int run(jbig_dec_t *d)
{
    const int two = d->info.two_line;
    int i;
    if (!d->primed) {
        if (d->ac.n < 3 && !d->ended) return 0;
        jbig_ac_open(&d->ac);
        d->primed = 1;
    }
    while (d->rows < d->stripe_end) {
        uint8_t *cur = d->line[d->cur];
        const uint8_t *up = d->line[(d->cur + 2) % 3], *up2 = d->line[(d->cur + 1) % 3];
        if (d->ac.n < 2 && !d->ended) return 0;
        if (d->rows >= d->max_rows) return JBIG_EDATA;
        if (d->x == 0) {
            for (i = 0; i < d->nmove; i++) if (d->move[i].y == d->in_stripe) d->at = d->move[i].tx;
            if (d->info.tp && !d->tp_read) {
                int slntp = jbig_ac_read(&d->ac, &d->cx[two ? SLNTP_CX2 : SLNTP_CX3]);
                d->lntp = slntp ? d->lntp : !d->lntp;   /* (6) */
                d->tp_read = 1;
            }
            if (d->info.tp && !d->lntp) {
                memcpy(cur, up, sizeof(jbig_line));
                row_out(d);
                continue;
            }
            memset(cur, 0, sizeof(jbig_line));
            d->w0 = 0;
        }
        if ((d->ac.n < 2 && !d->ended) || !pixels(d, cur, up, up2)) return 0;       /* SLNTP may have taken one */
        row_out(d);
    }
    return 0;
}

static void set_stripe_end(jbig_dec_t *d)
{
    uint32_t start = d->rows - d->in_stripe;
    d->stripe_end = d->yd - start > d->l0 ? start + d->l0 : d->yd;
}

/* the stripe that is over: all its rows */
static int stripe_over(jbig_dec_t *d)
{
    int r = run(d);
    d->waiting = 0;
    if (r) return r;
    if (d->rows == d->yd) {
        d->info.height = (long)d->yd;
        d->state = ST_DONE;
    }
    return 0;
}

static int stripe_open(jbig_dec_t *d)
{
    if (d->waiting) {                   /* another one follows: its rows are all real */
        int r = stripe_over(d);
        if (r || d->state == ST_DONE) return r;
    }
    if (d->reset) {
        memset(d->cx, 0, sizeof d->cx);
        memset(d->line, 0, sizeof d->line);
        d->lntp = 1;
        d->at = 0;
        d->reset = 0;
    }
    d->nmove = d->nnext;
    memcpy(d->move, d->next, sizeof d->move);
    d->nnext = 0;
    d->in_stripe = 0;
    set_stripe_end(d);
    d->open = 1;
    d->ended = d->primed = 0;
    d->ac.n = d->ac.at = 0;
    return 0;
}

static int stripe_close(jbig_dec_t *d, int reset)
{
    d->open = 0;
    d->ended = 1;
    d->reset = reset;
    if (d->info.newlen && !d->newlen_seen) { d->waiting = 1; return 0; }
    return stripe_over(d);
}

static int scd_octet(jbig_dec_t *d, int v)
{
    if (!d->open) {
        int r = stripe_open(d);
        if (r || d->state == ST_DONE) return r;
    }
    if (d->ended) return JBIG_EDATA;    /* after a NEWLEN inside */
    if (d->rows == d->stripe_end) return 0;     /* spare zeros */
    d->ac.in[(d->ac.at + d->ac.n) & 7] = (uint8_t)v;
    d->ac.n++;
    return run(d);
}

static int new_length(jbig_dec_t *d)
{
    uint32_t yd = be32(d->buf);
    if (!d->info.newlen || !yd || yd > d->yd || yd < d->rows + (d->x > 0 || d->tp_read)) return JBIG_EDATA;
    d->yd = yd;
    d->newlen_seen = 1;
    if (d->open) {                      /* between the data and SDNORM: 6.2.6.2's Note 2 */
        d->ended = 1;
        set_stripe_end(d);
        return 0;
    }
    if (!d->waiting) return 0;
    set_stripe_end(d);
    return stripe_over(d);
}

static int at_move(jbig_dec_t *d)       /* for the stripe that follows (6.2.6.1) */
{
    uint32_t y = be32(d->buf);
    int tx = d->buf[4], n = d->nnext;
    if (d->buf[5]) return JBIG_EUNSUP;  /* T.85: MY is 0 */
    if (n == 4 || y >= d->l0 || (n && y <= d->next[n-1].y)) return JBIG_EDATA;
    if (tx > d->info.mx || (tx && tx < at_from(d->info.two_line))) return JBIG_EDATA;
    d->next[n].y = y;
    d->next[n].tx = tx;
    d->nnext++;
    return 0;
}

/* the octet after ESC */
static int marker_in(jbig_dec_t *d, int m)
{
    int r;
    d->state = ST_DATA;
    switch (m) {
    case M_STUFF:
        return scd_octet(d, ESC);
    case M_SDNORM: case M_SDRST:
        if (!d->open) {                 /* a stripe without an octet */
            r = stripe_open(d);
            if (r || d->state == ST_DONE) return r;
        }
        return stripe_close(d, m == M_SDRST);
    case M_ABORT:
        return JBIG_EABORT;
    case M_ATMOVE: case M_COMMENT:
        if (d->open) return JBIG_EDATA;
        /* fall through */
    case M_NEWLEN:
        d->marker = m;
        d->pos = 0;
        d->state = ST_SEG;
        return 0;
    default:
        return JBIG_EDATA;
    }
}

int jbig_dec_init(jbig_dec_t *d, long max_rows, jbig_row_fn row, void *user)
{
    if (!d || max_rows < 0 || max_rows > 0x7fffffff) return JBIG_EARG;
    memset(d, 0, sizeof *d);
    d->max_rows = max_rows ? (uint32_t)max_rows : 65535;
    d->row = row;
    d->user = user;
    d->lntp = 1;
    return 0;
}

int jbig_dec_data(jbig_dec_t *d, const uint8_t *data, size_t octets)
{
    int r = 0, v;
    while (octets && d->state < ST_DONE) {
        if (d->state == ST_SKIP) {
            uint32_t n = octets < d->skip ? (uint32_t)octets : d->skip;
            data += n;
            octets -= n;
            d->skip -= n;
            if (!d->skip) d->state = ST_DATA;
            continue;
        }
        v = *data++;
        octets--;
        switch (d->state) {
        case ST_HEAD:
            d->buf[d->pos] = (uint8_t)v;
            if (++d->pos < 20) break;
            d->state = ST_DATA;
            r = header(d);
            break;
        case ST_DATA:
            if (v == ESC) d->state = ST_ESC;
            else r = scd_octet(d, v);
            break;
        case ST_ESC:
            r = marker_in(d, v);
            break;
        default:
            d->buf[d->pos] = (uint8_t)v;
            if (++d->pos < (d->marker == M_ATMOVE ? 6 : 4)) break;
            d->state = ST_DATA;
            if (d->marker == M_NEWLEN) r = new_length(d);
            else if (d->marker == M_ATMOVE) r = at_move(d);
            else if ((d->skip = be32(d->buf)) != 0) d->state = ST_SKIP;
        }
        if (r) { d->state = ST_ERR; return d->err = r; }
    }
    return d->state == ST_ERR ? d->err : d->state == ST_DONE;
}

int jbig_dec_sure(jbig_dec_t *d)
{
    if (d->state < ST_DONE && d->waiting) {
        int r = stripe_over(d);
        if (r) { d->state = ST_ERR; d->err = r; }
    }
    return d->state == ST_ERR ? d->err : 0;
}

int jbig_dec_end(jbig_dec_t *d)
{
    int r = jbig_dec_sure(d);
    return r ? r : d->state == ST_DONE ? 0 : JBIG_ETRUNC;
}

const jbig_info *jbig_dec_info(const jbig_dec_t *d) { return &d->info; }
long jbig_dec_rows(const jbig_dec_t *d) { return (long)d->rows; }
