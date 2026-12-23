/* The fax JPEG decoder (jpeg.h): T.81's sequential DCT with Huffman coding,
 * 8 and 12 bits, one or three components in one scan, any sampling factors.
 * Octets may come in pieces of any size, so every loop below can stop where
 * its octets or bits run out and go on from there. */
#include <string.h>
#include "jpeg_priv.h"

enum {
    ST_FF,                              /* a marker is due: its X'FF' */
    ST_CODE,                            /* its second octet */
    ST_LEN1, ST_LEN2, ST_SEG,           /* a segment's length, its octets */
    ST_SCAN,                            /* entropy-coded data */
    ST_DONE, ST_ERR
};

enum { M_SOF0 = 0xc0, M_SOF1 = 0xc1, M_DHT = 0xc4, M_RST0 = 0xd0, M_SOI = 0xd8, M_EOI = 0xd9, M_SOS = 0xda,
       M_DQT = 0xdb, M_DNL = 0xdc, M_DRI = 0xdd, M_APP0 = 0xe0, M_APP1 = 0xe1, M_COM = 0xfe };

static int fail(jpeg_dec_t *d, int err)
{
    d->state = ST_ERR;
    d->err = err;
    return err;
}

static int be16(const uint8_t *p) { return p[0] << 8 | p[1]; }

/* ---- Huffman tables ---- */

/* T.81 C.2 and F.2.2.3. 0: more words than their lengths have room for, or
 * the one of all ones */
static int huff_make(jpeg_dhuff *h, const uint8_t bits[16])
{
    int32_t code = 0;
    int len, i, j, p = 0;
    memset(h->look, 0, sizeof h->look);
    for (len = 1; len <= 16; len++, code <<= 1) {
        h->valptr[len] = p;
        h->mincode[len] = (int)code;
        for (i = 0; i < bits[len-1]; i++, p++, code++)
            if (len <= 8 && code < 1l << len)
                for (j = 0; j < 1 << (8 - len); j++)
                    h->look[(code << (8 - len)) + j] = (uint16_t)(len << 8 | h->val[p]);
        if (code >= 1l << len) return 0;
        h->maxcode[len] = i ? code - 1 : -1;
    }
    h->ok = 1;
    return 1;
}

/* the next bits as a word: its length, 0 if there are too few bits, -1 if it
 * is none. No word starts another, so a word found with zeros for the bits
 * that are missing is a real one if it needs none of them */
static int huff_find(const jpeg_dhuff *h, uint32_t acc, int nbits, int *val)
{
    uint32_t v = (nbits >= 16 ? acc >> (nbits - 16) : acc << (16 - nbits)) & 0xffff;
    int len = h->look[v >> 8] >> 8;
    *val = h->look[v >> 8] & 0xff;
    if (!len) {
        for (len = 9; len <= 16; len++) {
            int32_t code = (int32_t)(v >> (16 - len));
            if (code <= h->maxcode[len]) {
                *val = h->val[h->valptr[len] + code - h->mincode[len]];
                break;
            }
        }
        if (len > 16) return nbits < 16 ? 0 : -1;
    }
    return len <= nbits ? len : 0;
}

/* ---- rows ---- */

static void out_rows(jpeg_dec_t *d)
{
    const int octets = jpeg_col_octets(&d->col), wide = d->info.bits > 8, w = d->info.width, ncomp = d->ncomp, hmax = d->hmax;
    int y, x, c, h[3] = { 1, 1, 1 };
    if (!d->held) return;
    d->held = 0;
    for (y = 0; y < 8 * d->vmax && (!d->info.height || d->rows < d->info.height); y++) {
        int at[3] = { 0, 0, 0 }, acc[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 }, was[3] = { -1, 0, 0 };
        uint8_t *px = d->rowbuf;
        const void *line[3] = { NULL, NULL, NULL };
        for (c = 0; c < d->ncomp; c++) {
            const jpeg_comp *k = &d->comp[c];
            size_t from = (size_t)(y * k->v / d->vmax) * (size_t)k->stride;
            h[c] = k->h;
            line[c] = wide ? (const void *)((const uint16_t *)k->plane + from) : (const void *)((const uint8_t *)k->plane + from);
        }
        for (x = 0; x < w; x++, px += octets) {
            for (c = 0; c < ncomp; c++) {
                n[c] = wide ? ((const uint16_t *)line[c])[at[c]] : ((const uint8_t *)line[c])[at[c]];
                acc[c] += h[c];         /* the sample over this pixel, floor(x h / hmax) */
                if (acc[c] >= hmax) { acc[c] -= hmax; at[c]++; }
            }
            /* as the pixel before it: most of a page of text is */
            if (n[0] == was[0] && n[1] == was[1] && n[2] == was[2]) {
                for (c = 0; c < octets; c++) px[c] = px[c-octets];
                continue;
            }
            for (c = 0; c < 3; c++) was[c] = n[c];
            jpeg_col_out(&d->col, n, px);
        }
        d->rows++;
        if (d->row) d->row(d->user, d->rowbuf);
    }
}

/* ---- marker segments ---- */

static int frame(jpeg_dec_t *d)         /* T.81 B.2.2 */
{
    static const int16_t t42[6] = { 0, 100, 128, 170, 96, 200 };
    const uint8_t *s = d->seg;
    int i, j, sum = 0;
    size_t need = 0, octets;
    uint8_t *w = d->work;
    d->info.bits = s[0];
    d->info.height = be16(s + 1);
    d->info.width = be16(s + 3);
    if ((s[0] != 8 && s[0] != 12) || (s[0] == 12 && d->marker == M_SOF0) || !d->info.width) return JPEG_EDATA;
    d->hmax = d->vmax = 1;
    for (i = 0; i < d->ncomp; i++) {
        jpeg_comp *c = &d->comp[i];
        const uint8_t *p = s + 6 + 3 * i;
        c->id = p[0]; c->h = p[1] >> 4; c->v = p[1] & 15; c->tq = p[2];
        for (j = 0; j < i; j++) if (d->comp[j].id == c->id) return JPEG_EDATA;
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->tq > 3) return JPEG_EDATA;
        if (d->ncomp == 1) c->h = c->v = 1;     /* A.2.2: then they mean nothing */
        sum += c->h * c->v;
        if (c->h > d->hmax) d->hmax = c->h;
        if (c->v > d->vmax) d->vmax = c->v;
    }
    if (sum > 10) return JPEG_EDATA;
    d->info.colour = d->ncomp > 1;
    d->info.subsample = d->ncomp == 1 || (sum == 3 && d->hmax == 1) ? 0
                      : d->comp[0].h == 2 && d->comp[0].v == 2 && sum == 6 && d->comp[1].v == 1 && d->comp[1].h == 1 ? 1 : -1;
    if (!d->info.gamut[1]) memcpy(d->info.gamut, t42, sizeof t42);
    if ((i = jpeg_col_init(&d->col, d->space, d->info.colour, d->info.bits, d->info.gamut, d->info.illum, 1)) != 0) return i;
    d->mcus = (d->info.width + 8 * d->hmax - 1) / (8 * d->hmax);
    for (i = 0; i < d->ncomp; i++) {
        jpeg_comp *c = &d->comp[i];
        c->stride = d->mcus * 8 * c->h;
        c->plane = w + need;            /* need stays even for 12 bits: work is aligned */
        octets = (size_t)c->stride * 8 * (size_t)c->v * (d->info.bits > 8 ? 2 : 1);
        if (octets > d->size - need) return JPEG_ENOMEM;
        need += octets;
    }
    octets = (size_t)d->info.width * (size_t)jpeg_col_octets(&d->col);
    if (octets > d->size - need) return JPEG_ENOMEM;
    d->rowbuf = w + need;
    return 0;
}

static int scan(jpeg_dec_t *d)          /* T.81 B.2.3 */
{
    const uint8_t *s = d->seg;
    int i, n = d->ncomp;
    if (!d->ncomp) return JPEG_EDATA;
    if (d->scanned || s[0] != n) return JPEG_EUNSUP;     /* one scan has them all (T.4 E.6.2.2) */
    if (d->seglen != 4 + 2 * n || s[1+2*n] != 0 || s[2+2*n] != 63 || s[3+2*n] != 0) return JPEG_EDATA;
    for (i = 0; i < n; i++) {
        jpeg_comp *c = &d->comp[i];
        c->td = s[2+2*i] >> 4;
        c->ta = s[2+2*i] & 15;
        if (s[1+2*i] != c->id || c->td > 3 || c->ta > 3) return JPEG_EDATA;
        if (!d->huff[0][c->td].ok || !d->huff[1][c->ta].ok || !d->quant_ok[c->tq]) return JPEG_EDATA;
        c->pred = 0;
    }
    d->acc = 0;
    d->nbits = d->ff = d->pending = 0;
    d->left = d->info.restart;
    d->rst = 0;
    d->mcu_x = d->mcu_y = d->c = d->bh = d->bv = d->k = 0;
    d->more = -1;
    d->only_dc = 1;
    memset(d->f, 0, sizeof d->f);
    d->scanned = 1;
    d->state = ST_SCAN;
    return 0;
}

static int app1(jpeg_dec_t *d)          /* T.4 E.6.5 to E.6.7 */
{
    const uint8_t *s = d->seg;
    int i;
    if (d->seglen < 6 || memcmp(s, "G3FAX", 5) != 0) return 0;
    if (s[5] == 0 && d->seglen >= 10) {
        d->info.g3fax = 1;
        d->info.res = be16(s + 8);
    } else if (s[5] == 1 && d->seglen >= 18) {
        for (i = 0; i < 6; i++) {
            int v = be16(s + 6 + 2 * i);
            d->info.gamut[i] = (int16_t)(v > 32767 ? v - 65536 : v);
        }
        if (d->info.gamut[1] <= 0) return JPEG_EDATA;
    } else if (s[5] == 2 && d->seglen >= 10) {
        if (!jpeg_illum_known(s + 6)) return d->space == JPEG_LAB ? JPEG_EUNSUP : 0;
        memcpy(d->info.illum, s + 6, 4);
    }
    return 0;
}

/* an octet of a DQT or DHT segment: any number of tables, one after the
 * other. tabpos: -1 before a table's first octet */
static int quant_octet(jpeg_dec_t *d, int v)
{
    if (d->tabpos < 0) {
        if (v >> 4 > 1 || (v & 15) > 3) return JPEG_EDATA;
        d->tab = v & 15;
        d->tabsum = v >> 4;             /* two octets an element */
        d->quant_ok[d->tab] = 0;
        d->tabpos = 0;
        return 0;
    }
    if (d->tabsum) {
        uint16_t *q = &d->quant[d->tab][d->tabpos >> 1];
        *q = (uint16_t)(d->tabpos & 1 ? *q | v : v << 8);
        if (d->tabpos & 1 && !*q) return JPEG_EDATA;
    } else {
        if (!v) return JPEG_EDATA;
        d->quant[d->tab][d->tabpos] = (uint16_t)v;
    }
    if (++d->tabpos == 64 << d->tabsum) { d->quant_ok[d->tab] = 1; d->tabpos = -1; }
    return 0;
}

static int huff_octet(jpeg_dec_t *d, int v)
{
    jpeg_dhuff *h = &d->huff[d->tab >> 4 & 1][d->tab & 3];
    if (d->tabpos < 0) {
        if (v >> 4 > 1 || (v & 15) > 3) return JPEG_EDATA;
        d->tab = v;
        d->huff[v >> 4][v & 3].ok = 0;
        d->tabpos = d->tabsum = 0;
        return 0;
    }
    if (d->tabpos < 16) {
        d->bits[d->tabpos++] = (uint8_t)v;
        d->tabsum += v;
        if (d->tabsum > 256) return JPEG_EDATA;
    } else {
        if (!(d->tab >> 4) && v > 15) return JPEG_EDATA;        /* DC: a number of bits */
        h->val[d->tabpos++ - 16] = (uint8_t)v;
    }
    if (d->tabpos == 16 + d->tabsum) {
        if (!huff_make(h, d->bits)) return JPEG_EDATA;
        d->tabpos = -1;
    }
    return 0;
}

static int seg_octet(jpeg_dec_t *d, int v)
{
    if (d->marker == M_DQT) return quant_octet(d, v);
    if (d->marker == M_DHT) return huff_octet(d, v);
    if (d->segpos < (int)sizeof d->seg) d->seg[d->segpos] = (uint8_t)v;
    return 0;
}

static int height_is(jpeg_dec_t *d, int rows)
{
    int each = 8 * d->vmax;
    return rows > 0 && (rows + each - 1) / each == d->mcu_y;
}

static int seg_start(jpeg_dec_t *d)     /* the length is there */
{
    d->segpos = 0;
    d->tabpos = -1;
    if (d->seglen < 0) return JPEG_EDATA;
    if (d->marker == M_DRI || d->marker == M_DNL) return d->seglen == 2 ? 0 : JPEG_EDATA;
    if (d->marker == M_SOS) return d->seglen >= 6 && d->seglen <= 12 ? 0 : JPEG_EDATA;
    if ((d->marker == M_SOF0 || d->marker == M_SOF1) && d->seglen < 9) return JPEG_EDATA;
    return 0;
}

static int seg_end(jpeg_dec_t *d)
{
    d->state = ST_FF;
    switch (d->marker) {
    case M_DQT: case M_DHT:
        return d->tabpos < 0 ? 0 : JPEG_EDATA;
    case M_DRI:
        d->info.restart = be16(d->seg);
        return 0;
    case M_APP1:
        return d->ncomp ? 0 : app1(d);
    case M_SOF0: case M_SOF1: {
        int n = d->seg[5];
        if (d->ncomp || d->seglen != 6 + 3 * n) return JPEG_EDATA;
        if (n != 1 && n != 3) return JPEG_EUNSUP;
        d->ncomp = n;
        return frame(d);
    }
    case M_SOS:
        return scan(d);
    case M_DNL:                         /* B.2.5: the rows of MCUs there are, no more, no less */
        if (!height_is(d, be16(d->seg))) return JPEG_EDATA;
        d->info.height = be16(d->seg);
        return 0;
    default:                            /* COM, APPn: skipped */
        return 0;
    }
}

/* a marker's second octet; state is ST_CODE's successor when it returns 0 */
static int marker(jpeg_dec_t *d, int m)
{
    d->marker = m;
    if (d->segpos < 0) {                /* the first of all */
        d->segpos = 0;
        d->state = ST_FF;
        return m == M_SOI ? 0 : JPEG_EDATA;
    }
    if (m == M_EOI) {
        if (!d->scanned || !height_is(d, d->info.height)) return JPEG_EDATA;
        out_rows(d);
        d->state = ST_DONE;
        return 0;
    }
    d->state = ST_LEN1;
    if (m == M_DQT || m == M_DHT || m == M_DRI || m == M_COM || (m >= M_APP0 && m <= 0xef)) return 0;
    if (m == M_SOF0 || m == M_SOF1 || m == M_SOS) return 0;
    if (m == M_DNL) return d->scanned ? 0 : JPEG_EDATA;
    /* the other frames, DAC, DHP, EXP */
    return (m >= 0xc2 && m <= 0xcf && m != 0xc8) || m == 0xde || m == 0xdf ? JPEG_EUNSUP : JPEG_EDATA;
}

/* ---- the scan ---- */

static void take(jpeg_dec_t *d, int n) { d->nbits -= n; }
static uint32_t top(const jpeg_dec_t *d, int n) { return d->acc >> (d->nbits - n) & ((1u << n) - 1); }

/* the block is whole: into its plane, and on to the next */
static void block_end(jpeg_dec_t *d)
{
    jpeg_comp *c = &d->comp[d->c];
    int16_t s[64];
    int x, y, bits = d->info.bits, max = (1 << bits) - 1, one = d->ncomp == 1;
    size_t at = (size_t)(d->bv * 8) * (size_t)c->stride + (size_t)((d->mcu_x * c->h + d->bh) * 8);
    jpeg_idct(d->f, s, bits, d->only_dc);
    for (y = 0; y < 8; y++, at += (size_t)c->stride)
        for (x = 0; x < 8; x++) {
            int v = s[8*y+x] + (1 << (bits - 1));
            v = v < 0 ? 0 : v > max ? max : v;
            if (bits > 8) ((uint16_t *)c->plane)[at + (size_t)x] = (uint16_t)v;
            else ((uint8_t *)c->plane)[at + (size_t)x] = (uint8_t)v;
        }
    if (!d->only_dc) memset(d->f, 0, sizeof d->f);
    d->only_dc = 1;
    d->k = 0;
    if (++d->bh < c->h) return;
    d->bh = 0;
    if (++d->bv < c->v) return;
    d->bv = 0;
    if (!one && ++d->c < d->ncomp) return;
    d->c = 0;
    if (d->left) d->left--;
    if (++d->mcu_x < d->mcus) return;
    d->mcu_x = 0;
    d->mcu_y++;
    d->held = 1;
}

/* before an MCU: 1 go on, 0 octets are needed, or an error. The rows of the
 * last row of MCUs wait until it is sure that there is another, or how many
 * the page has: a DNL may cut them short */
static int mcu_start(jpeg_dec_t *d)
{
    int over = d->info.height && (d->info.height + 8 * d->vmax - 1) / (8 * d->vmax) == d->mcu_y;
    int due = d->info.restart && d->left == 0;
    /* what fills up the last octet is ones, and no word is all ones */
    int spent = d->nbits < 8 && top(d, d->nbits) == (1u << d->nbits) - 1;
    if (spent && d->pending) {
        int m = d->marker;
        d->nbits = 0;
        d->pending = 0;
        if (due && !over && m == M_RST0 + d->rst) {
            int i;
            for (i = 0; i < d->ncomp; i++) d->comp[i].pred = 0;
            d->rst = (d->rst + 1) & 7;
            d->left = d->info.restart;
            return 1;
        }
        if (d->mcu_x) return JPEG_EDATA;
        m = marker(d, m);               /* DNL, EOI and what may come before it */
        return m;
    }
    if (over || due) return d->nbits >= 8 || d->pending ? JPEG_EDATA : 0;
    if (d->nbits == 0 && !d->pending) return 0;
    if (!d->info.height && d->mcu_y * 8 * d->vmax >= 65535) return JPEG_EDATA;
    return 1;
}

/* the next word, or the bits that follow it: 1, 0 or an error as above */
static int symbol(jpeg_dec_t *d)
{
    jpeg_comp *c = &d->comp[d->c];
    int32_t v = 0;
    if (d->more < 0) {
        int len, rs;
        len = huff_find(d->k ? &d->huff[1][c->ta] : &d->huff[0][c->td], d->acc, d->nbits, &rs);
        if (len <= 0) return len ? JPEG_EDATA : 0;
        take(d, len);
        if (d->held) out_rows(d);
        d->run = rs >> 4;
        d->more = rs & 15;
        if (d->k && d->more == 0) {
            d->more = -1;
            if (d->run == 0) { block_end(d); return 1; }        /* EOB */
            d->k += 16;                                         /* ZRL; no other run has no value */
            return d->run == 15 && d->k < 64 ? 1 : JPEG_EDATA;
        }
    }
    if (d->nbits < d->more) return 0;
    if (d->more) {                      /* F.2.2.1's EXTEND */
        v = (int32_t)top(d, d->more);
        take(d, d->more);
        if (v < 1l << (d->more - 1)) v -= (1l << d->more) - 1;
    }
    d->more = -1;
    if (d->k == 0) {
        c->pred += (int)v;
        if (c->pred > 65535 || c->pred < -65535) return JPEG_EDATA;
        v = c->pred;
    } else {
        d->k += d->run;
        if (d->k > 63) return JPEG_EDATA;
        d->only_dc = 0;
    }
    {
        int64_t f = (int64_t)v * d->quant[c->tq][d->k];
        d->f[jpeg_zigzag[d->k]] = (int16_t)(f > 32767 ? 32767 : f < -32767 ? -32767 : f);
    }
    if (++d->k == 64) block_end(d);
    return 1;
}

/* uses up octets and bits until one of them runs out, or the scan ends */
static int scan_data(jpeg_dec_t *d, const uint8_t **p, size_t *n)
{
    for (;;) {
        int r;
        while (d->nbits <= 24 && !d->pending && *n) {
            int o = *(*p)++;
            --*n;
            if (d->ff) {
                if (o == 0xff) continue;        /* fill before a marker (B.1.1.2) */
                d->ff = 0;
                if (o) { d->marker = o; d->pending = 1; break; }
                o = 0xff;
            } else if (o == 0xff) { d->ff = 1; continue; }
            d->acc = d->acc << 8 | (uint32_t)o;
            d->nbits += 8;
        }
        r = d->k == 0 && d->more < 0 && !d->c && !d->bh && !d->bv ? mcu_start(d) : 1;
        if (r < 0 || d->state != ST_SCAN) return r;
        if (r) r = symbol(d);
        if (r < 0) return r;
        if (!r) {
            if (d->pending) return JPEG_EDATA;  /* the marker cuts a word off */
            if (!*n) return 0;
        }
    }
}

/* ---- */

size_t jpeg_dec_work(int width, int bits)
{
    size_t w, bps = bits > 8 ? 2 : 1;
    if (width < 1 || width > 65535 || (bits != 8 && bits != 12)) return 0;
    w = ((size_t)width + 15) / 16 * 16;
    return (24 * w + 3 * (size_t)width) * bps;
}

int jpeg_dec_init(jpeg_dec_t *d, jpeg_space space, void *work, size_t size, jpeg_row_fn row, void *user)
{
    if (!d || !work || (unsigned)space > JPEG_RAW) return JPEG_EARG;
    memset(d, 0, sizeof *d);
    d->space = space;
    d->work = work; d->size = size;
    d->row = row; d->user = user;
    d->segpos = -1;
    memcpy(d->info.illum, jpeg_illum[0], 4);
    return 0;
}

int jpeg_dec_data(jpeg_dec_t *d, const uint8_t *data, size_t octets)
{
    int r = 0, v;
    while (octets && d->state < ST_DONE) {
        if (d->state == ST_SCAN) {
            r = scan_data(d, &data, &octets);
            if (r < 0) return fail(d, r);
            continue;
        }
        v = *data++;
        octets--;
        switch (d->state) {
        case ST_FF:
            if (v != 0xff) return fail(d, JPEG_EDATA);
            d->state = ST_CODE;
            break;
        case ST_CODE:
            if (v != 0xff) r = marker(d, v);
            break;
        case ST_LEN1:
            d->seglen = v << 8;
            d->state = ST_LEN2;
            break;
        case ST_LEN2:
            d->seglen = (d->seglen | v) - 2;
            d->state = ST_SEG;
            r = seg_start(d);
            if (!r && !d->seglen) r = seg_end(d);
            break;
        default:
            r = seg_octet(d, v);
            if (!r && ++d->segpos == d->seglen) r = seg_end(d);
        }
        if (r < 0) return fail(d, r);
    }
    return d->state == ST_ERR ? d->err : d->state == ST_DONE;
}

int jpeg_dec_end(const jpeg_dec_t *d)
{
    return d->state == ST_DONE ? 0 : d->state == ST_ERR ? d->err : JPEG_ETRUNC;
}

const jpeg_info *jpeg_dec_info(const jpeg_dec_t *d) { return &d->info; }
long jpeg_dec_rows(const jpeg_dec_t *d) { return d->rows; }
