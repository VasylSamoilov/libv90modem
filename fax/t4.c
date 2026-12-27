/* T.4 and T.6 coding, see t4.h. Clause numbers are T.4's (07/2003) unless
 * T.6 is named. a0, a1, a2, b1 and b2 are the changing elements of 4.2.1.3.1. */
#include <string.h>
#include "t4.h"

/* the shortest row asked for has to fit T4_ENC_MAX with its EOL */
#define MIN_BITS_MAX ((T4_ENC_MAX - 8) * 8)

static int args_ok(t4_coding coding, int width)
{
    return (coding == T4_MH || coding == T4_MR || coding == T4_MMR)
        && width >= 1 && width <= T4_MAX_WIDTH;
}

static void end_changes(uint16_t *c, int n, int width)
{
    c[n] = c[n+1] = c[n+2] = (uint16_t)width;
}

/* b1's index for a new a0 (short of the width) and its colour: the first
 * change above to the right of a0, to the other colour. An even index is a
 * change to black. from: no later than it, and of the right parity */
static int find_b1(const uint16_t *ref, int from, int a0)
{
    while (ref[from] <= a0) from += 2;
    return from;
}

/* a0 went to a1 by a vertical mode, the colour changed: up to three pixels
 * back of b1, the change before it may be in play again */
static int next_b(int b)
{
    return b ? b - 1 : 1;
}

/* ---- to send ---- */

typedef struct {
    uint32_t acc;
    int      n;
    uint8_t *out;
    size_t   len, room;
    int      full;
    long     bits;
} wr_t;

/* the line takes a word's first bit first, and an octet's lowest first */
static uint8_t flip(unsigned x)
{
    x = (x & 0x0f) << 4 | (x >> 4 & 0x0f);
    x = (x & 0x33) << 2 | (x >> 2 & 0x33);
    x = (x & 0x55) << 1 | (x >> 1 & 0x55);
    return (uint8_t)x;
}

static void put(wr_t *w, unsigned word, int len)
{
    w->acc = w->acc << len | word;
    w->n += len;
    w->bits += len;
    while (w->n >= 8) {
        w->n -= 8;
        if (w->len < w->room) w->out[w->len++] = flip(w->acc >> w->n & 0xff);
        else w->full = 1;
    }
}

static void put_run(wr_t *w, int black, int run)
{
    const uint16_t *t = t4_enc_tab[black];
    for (; run >= 2560 + 64; run -= 2560) put(w, t[T4_ENC_TAB-1] & 0xff, t[T4_ENC_TAB-1] >> 8);
    if (run >= 64) {
        unsigned e = t[63 + (run >> 6)];
        put(w, e & 0xff, (int)(e >> 8));
        run &= 63;
    }
    put(w, t[run] & 0xff, t[run] >> 8);
}

static void put_eol(wr_t *w, t4_coding coding, int one_dim)
{
    put(w, 1, 12);
    if (coding == T4_MR) put(w, one_dim ? 1 : 0, 1);
}

static wr_t open_wr(const t4_enc_t *e, uint8_t *out, size_t room)
{
    wr_t w;
    memset(&w, 0, sizeof w);
    w.acc = e->acc; w.n = e->n;
    w.out = out; w.room = room;
    return w;
}

/* The changes of a row of pixels. Most octets hold none */
static int changes(const uint8_t *row, int width, uint16_t *c)
{
    int n = 0, x;
    unsigned prev = 0;                  /* the pixel before the first is white */
    for (x = 0; x < width; x += 8) {
        unsigned v = *row++, t = (v ^ (v >> 1 | prev << 7)) & 0xff;
        int at = x;
        prev = v & 1;
        for (; t; t = t << 1 & 0xff, at++)
            if (t & 0x80 && at < width) c[n++] = (uint16_t)at;
    }
    end_changes(c, n, width);
    return n;
}

static void code_1d(wr_t *w, const uint16_t *c, int width)
{
    int at = 0, black = 0;
    do {
        put_run(w, black, *c - at);
        at = *c++;
        black ^= 1;
    } while (at < width);
}

/* 4.2.1.3.3 */
static void code_2d(wr_t *w, const uint16_t *c, const uint16_t *ref, int width)
{
    /* V(-3) to V(3): length, word */
    static const uint8_t vert[7][2] = { {7,2}, {6,2}, {3,2}, {1,1}, {3,3}, {6,3}, {7,3} };
    int a0 = -1, b = 0, black = 0;
    while (a0 < width) {
        int a1 = *c, d = a1 - ref[b];
        if (ref[b+1] < a1) {            /* pass */
            put(w, 1, 4);
            a0 = ref[b+1];
            b += 2;
        } else if (d >= -3 && d <= 3) {
            put(w, vert[d+3][1], vert[d+3][0]);
            a0 = a1;
            c++;
            black ^= 1;
            b = next_b(b);
        } else {                        /* horizontal */
            put(w, 1, 3);
            put_run(w, black, a1 - (a0 < 0 ? 0 : a0));
            put_run(w, !black, c[1] - a1);
            a0 = c[1];
            c += 2;
        }
        if (a0 < width) b = find_b1(ref, b, a0);
    }
}

int t4_enc_init(t4_enc_t *e, t4_coding coding, int width, int k, int min_bits)
{
    if (!e || !args_ok(coding, width) || (coding == T4_MR && k < 1)
        || min_bits < 0 || min_bits > MIN_BITS_MAX) return -1;
    memset(e, 0, sizeof *e);
    e->coding = coding;
    e->width = width;
    e->k = k;
    e->min_bits = coding == T4_MMR ? 0 : min_bits;
    end_changes(e->chg[0], 0, width);   /* above the first row is a white one */
    return 0;
}

/* The EOL goes ahead of its row: only so does RTC follow the last row with
 * nothing between, and only then is the tag of that EOL known (Figure 9) */
int t4_enc_row(t4_enc_t *e, const uint8_t *row, uint8_t *out, size_t room)
{
    wr_t w = open_wr(e, out, room);
    const uint16_t *ref = e->chg[e->ref];
    uint16_t *cur = e->chg[!e->ref];
    int one_dim = e->coding == T4_MH || (e->coding == T4_MR && e->left == 0);
    int eol = e->coding == T4_MH ? 12 : 13;

    changes(row, e->width, cur);
    if (e->coding != T4_MMR) put_eol(&w, e->coding, one_dim);
    w.bits = 0;
    if (one_dim) code_1d(&w, cur, e->width);
    else code_2d(&w, cur, ref, e->width);
    while (w.bits + eol < e->min_bits) {
        long fill = e->min_bits - eol - w.bits;
        put(&w, 0, fill > 8 ? 8 : (int)fill);
    }
    if (w.full) return -1;              /* nothing has changed: the row can come again */
    e->acc = w.acc & 0xff; e->n = w.n;
    e->ref = !e->ref;
    if (e->coding == T4_MR) e->left = one_dim ? e->k - 1 : e->left - 1;
    return (int)w.len;
}

int t4_enc_end(t4_enc_t *e, uint8_t *out, size_t room)
{
    wr_t w = open_wr(e, out, room);
    int i;
    for (i = 0; i < (e->coding == T4_MMR ? 2 : 6); i++) put_eol(&w, e->coding, 1);
    if (w.n) put(&w, 0, 8 - w.n);
    if (w.full) return -1;
    /* the next row would be a new page's first */
    e->acc = 0; e->n = 0;
    e->left = 0;
    end_changes(e->chg[e->ref], 0, e->width);
    return (int)w.len;
}

/* ---- to receive ---- */

enum { ST_RUN, ST_MODE, ST_TAG, ST_EOL, ST_DONE };
/* of the row between two EOLs: nothing yet; a part, or all of it with
 * nothing wrong so far; it did not decode */
enum { HAVE_NONE, HAVE_ROW, HAVE_BAD };

/* the zeros ahead of the next one, 8 for 8 and more */
static int zeros8(uint32_t acc)
{
    static const uint8_t z4[16] = { 4,0,1,0,2,0,1,0,3,0,1,0,2,0,1,0 };
    int z = z4[acc & 15];
    return z < 4 ? z : 4 + z4[acc >> 4 & 15];
}

static void take(t4_dec_t *d, int len)
{
    d->last = (unsigned)(d->acc & ((1u << len) - 1)) << (16 - len);
    d->acc >>= len;
    d->n -= len;
}

static void start_row(t4_dec_t *d, int two_dim)
{
    d->state = two_dim ? ST_MODE : ST_RUN;
    d->a0 = two_dim ? -1 : 0;
    d->colour = d->b = d->runs = d->nchg = 0;
    d->have = HAVE_NONE;
    d->last = 0x8000;
}

static void black_run(uint8_t *line, int from, int to)
{
    int i = from >> 3, j = to >> 3;
    unsigned a = 0xffu >> (from & 7), z = 0xff00u >> (to & 7) & 0xff;
    if (i == j) { line[i] |= (uint8_t)(a & z); return; }
    line[i] |= (uint8_t)a;
    if (j > i + 1) memset(line + i + 1, 0xff, (size_t)(j - i - 1));
    if (z) line[j] |= (uint8_t)z;       /* line[j] may be past the row if not */
}

static void give_row(t4_dec_t *d, int bad)
{
    d->rows++;
    if (bad) {
        d->bad++;
        if (++d->run > d->bad_run) d->bad_run = d->run;
        d->need_1d = 1;
    } else {
        uint16_t *c = d->chg[!d->ref];
        int i;
        end_changes(c, d->nchg, d->width);
        memset(d->line, 0, (size_t)(d->width + 7) >> 3);
        for (i = 0; i < d->nchg; i += 2) black_run(d->line, c[i], c[i+1]);
        d->ref = !d->ref;
        d->run = 0;
        d->need_1d = 0;
    }
    if (d->row) d->row(d->user, d->line, bad);
}

/* The colour changes at a0. A run of no pixels is no change: it takes the
 * one before it away again */
static void change(t4_dec_t *d)
{
    uint16_t *c = d->chg[!d->ref];
    d->colour ^= 1;
    if (d->a0 >= d->width) return;
    if (d->nchg && c[d->nchg-1] == d->a0) d->nchg--;
    else c[d->nchg++] = (uint16_t)d->a0;
}

/* This row is over, does not decode, or there is none: on to the EOL. MMR
 * has them in EOFB only: a row is whole when its pixels are, and after an
 * error nothing is known */
static void leave_row(t4_dec_t *d, int have)
{
    d->have = have;
    d->zeros = 0;
    d->state = ST_EOL;
    if (d->coding != T4_MMR || have == HAVE_NONE) return;
    give_row(d, have == HAVE_BAD);
    if (have == HAVE_BAD) d->state = ST_DONE;
    else start_row(d, 1);
}

/* Each step uses what it can of d->acc: 0 if it needs more bits first, never
 * more than 24. A word found with the missing bits taken as zeros is a real
 * one if it is no longer than the bits there are: no word starts another. */

static int step_run(t4_dec_t *d)
{
    int z = zeros8(d->acc), len;
    unsigned e;
    if (z == 8) {                       /* only fill and EOL have so many */
        if (d->n < 8) return 0;
        leave_row(d, d->have == HAVE_NONE ? HAVE_NONE : HAVE_BAD);
        return 1;
    }
    e = t4_dec_tab[t4_dec_base[d->colour][z] + (d->acc >> (z + 1) & t4_dec_mask[d->colour][z])];
    len = (int)(e & 15);
    if (e == 0 ? d->n < 13 : d->n < len) return 0;
    d->have = HAVE_ROW;
    if (e == 0) { leave_row(d, HAVE_BAD); return 1; }
    take(d, len);
    e >>= 4;
    d->a0 += (int)e;
    if (d->a0 > d->width) { leave_row(d, HAVE_BAD); return 1; }
    if (e >= 64) return 1;              /* make-up codes in any order are taken */
    change(d);
    if (d->runs) {
        if (--d->runs) return 1;
        d->state = ST_MODE;
        if (d->a0 < d->width) d->b = find_b1(d->chg[d->ref], d->b, d->a0);
    }
    if (d->a0 == d->width) leave_row(d, HAVE_ROW);
    return 1;
}

static int step_mode(t4_dec_t *d)
{
    const uint16_t *ref = d->chg[d->ref];
    int z = zeros8(d->acc), a1;
    if (z >= 7) {
        if (d->n < 7) return 0;
        leave_row(d, d->have == HAVE_NONE ? HAVE_NONE : HAVE_BAD);
        return 1;
    }
    /* V(0) 1, V(1) 01x, V(2) 00001x, V(3) 000001x, H 001, P 0001 */
    if (d->n < (z == 0 || z == 2 || z == 3 ? z + 1 : z + 2)) return 0;
    d->have = HAVE_ROW;
    switch (z) {
    case 2:
        take(d, 3);
        if (d->a0 < 0) d->a0 = 0;
        d->runs = 2;
        d->state = ST_RUN;
        return 1;
    case 3:
        take(d, 4);
        d->a0 = ref[d->b+1];
        /* a1 is right of b2, so b2 is in the row */
        if (d->a0 >= d->width) { leave_row(d, HAVE_BAD); return 1; }
        d->b = find_b1(ref, d->b + 2, d->a0);
        return 1;
    case 6:                             /* an extension: we have none */
        leave_row(d, HAVE_BAD);
        return 1;
    case 0:
        a1 = ref[d->b];
        take(d, 1);
        break;
    default: {
        int dist = z == 1 ? 1 : z - 2;
        a1 = ref[d->b] + (d->acc >> (z + 1) & 1 ? dist : -dist);
        take(d, z + 2);
    }
    }
    if (a1 <= d->a0 || a1 > d->width) { leave_row(d, HAVE_BAD); return 1; }
    d->a0 = a1;
    change(d);
    if (a1 == d->width) leave_row(d, HAVE_ROW);
    else d->b = find_b1(ref, next_b(d->b), a1);
    return 1;
}

/* 11 zeros or more and a one, twice for EOFB, six times for RTC. When a row went wrong the code words were
 * perhaps read out of step, and the last one took some of the EOL's zeros:
 * they count for finding the EOL, not for calling the row good. (No word
 * ends in more than 3 zeros, and none begins with 8, so the EOL's one is
 * never lost.) */
static int step_eol(t4_dec_t *d)
{
    while (d->n) {
        int z = zeros8(d->acc);
        if (z >= d->n || z == 8) {
            if (z > d->n) z = d->n;
            if (d->zeros < 11) d->zeros += z;       /* fill has no end */
            d->acc >>= z;
            d->n -= z;
            continue;
        }
        d->zeros += z;
        d->acc >>= z + 1;
        d->n -= z + 1;
        if (d->coding == T4_MMR) {      /* EOFB, or it was a row after all */
            if (d->zeros < 11) leave_row(d, HAVE_BAD);
            else if (++d->eols == 2) { d->ended = 1; d->state = ST_DONE; }
            d->zeros = 0;
            return 1;
        }
        if (d->zeros < 11) {
            d->have = HAVE_BAD;
            for (; d->last && !(d->last & 0x8000); d->last <<= 1) d->zeros++;
        }
        d->last = 0x8000;
        if (d->zeros < 11) { d->zeros = 0; continue; }
        /* what does not decode ahead of the page's first EOL is no row: the
         * end of the training, which a modem may hand over with the page */
        if (d->have == HAVE_ROW || (d->have == HAVE_BAD && (d->rows || d->eols))) {
            give_row(d, d->have == HAVE_BAD);
            d->eols = 0;
        }
        if (++d->eols == 6) { d->ended = 1; d->state = ST_DONE; }
        else if (d->coding == T4_MR) { d->have = HAVE_NONE; d->state = ST_TAG; }
        else start_row(d, 0);
        return 1;
    }
    return 0;
}

static int step_tag(t4_dec_t *d)
{
    int one_dim;
    if (!d->n) return 0;
    one_dim = (int)(d->acc & 1);
    take(d, 1);
    start_row(d, !one_dim);
    return 1;
}

/* a two-dimensional row under one that is not known. An EOL here is still
 * an empty row, so that RTC is found after an error too */
static int step_lost(t4_dec_t *d)
{
    if (zeros8(d->acc) == 8 && d->n < 8) return 0;
    leave_row(d, zeros8(d->acc) == 8 ? HAVE_NONE : HAVE_BAD);
    return 1;
}

int t4_dec_init(t4_dec_t *d, t4_coding coding, int width, t4_row_fn row, void *user)
{
    if (!d || !args_ok(coding, width)) return -1;
    memset(d, 0, sizeof *d);
    d->coding = coding;
    d->width = width;
    d->row = row;
    d->user = user;
    d->need_1d = coding == T4_MR;
    end_changes(d->chg[0], 0, width);
    /* the first EOL may be missing: its row is a one-dimensional one */
    start_row(d, coding == T4_MMR);
    return 0;
}

int t4_dec_bits(t4_dec_t *d, const uint8_t *data, size_t octets)
{
    while (d->state != ST_DONE) {
        int went = 0;
        for (; d->n <= 24 && octets; octets--, d->n += 8) d->acc |= (uint32_t)*data++ << d->n;
        switch (d->state) {
        case ST_RUN:  went = step_run(d); break;
        case ST_MODE: went = d->need_1d ? step_lost(d) : step_mode(d); break;
        case ST_TAG:  went = step_tag(d); break;
        case ST_EOL:  went = step_eol(d); break;
        }
        if (!went && !octets) break;
    }
    return d->ended;
}

long t4_dec_end(t4_dec_t *d)
{
    /* no whole row after two EOLs in a row: the rest of a broken RTC */
    if (d->coding != T4_MMR && d->eols > 1 && !(d->state == ST_EOL && d->have == HAVE_ROW)) d->state = ST_DONE;
    if (d->state == ST_RUN || d->state == ST_MODE) {
        /* cut off in a row; zeros alone are none */
        if (d->have != HAVE_NONE || d->acc) give_row(d, 1);
    } else if (d->state == ST_EOL && d->have != HAVE_NONE) {
        give_row(d, d->have == HAVE_BAD);
    }
    d->state = ST_DONE;
    return d->rows;
}

long t4_dec_rows(const t4_dec_t *d) { return d->rows; }
long t4_dec_bad(const t4_dec_t *d) { return d->bad; }
int  t4_dec_bad_run(const t4_dec_t *d) { return d->bad_run; }
