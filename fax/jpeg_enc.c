/* The fax JPEG coder (jpeg.h): T.81's sequential DCT with Huffman coding, one
 * scan, laid out as T.4 E.6.2.1 shows it. */
#include <string.h>
#include "jpeg_priv.h"

/* ---- octets and bits ---- */

static void flush(jpeg_enc_t *e)
{
    if (e->nout) e->put(e->user, e->out, (size_t)e->nout);
    e->nout = 0;
}
static void put8(jpeg_enc_t *e, int v)
{
    if (e->nout == (int)sizeof e->out) flush(e);
    e->out[e->nout++] = (uint8_t)v;
}
static void put16(jpeg_enc_t *e, int v) { put8(e, v >> 8); put8(e, v & 0xff); }

/* the first bit is the octet's highest; after X'FF' a zero octet, so that it
 * is no marker (T.81 F.1.2.3) */
static void put_bits(jpeg_enc_t *e, unsigned v, int len)
{
    e->acc = e->acc << len | v;
    e->nbits += len;
    while (e->nbits >= 8) {
        int o = (int)(e->acc >> (e->nbits - 8) & 0xff);
        e->nbits -= 8;
        put8(e, o);
        if (o == 0xff) put8(e, 0);
    }
}
static void pad_bits(jpeg_enc_t *e)     /* T.81 B.1.1.5 */
{
    if (e->nbits) put_bits(e, (1u << (8 - e->nbits)) - 1, 8 - e->nbits);
}

/* ---- tables and headers ---- */

/* which of jpeg_huff_vals: cls 0 DC, 1 AC; chroma 0, 1 */
static const uint8_t *huff_of(const jpeg_enc_t *e, int cls, int chroma, const uint8_t **bits, int *n)
{
    int t = (e->cfg.bits > 8 ? 4 : 0) + 2 * cls + chroma, i, j;
    const uint8_t *v = jpeg_huff_vals;
    for (i = 0; ; i++) {
        for (*n = 0, j = 0; j < 16; j++) *n += jpeg_huff_bits[i][j];
        if (i == t) break;
        v += *n;
    }
    *bits = jpeg_huff_bits[t];
    return v;
}

static void huff_make(const jpeg_enc_t *e, jpeg_ehuff *h, int cls, int chroma)  /* T.81 C.2 */
{
    const uint8_t *bits, *v;
    unsigned code = 0;
    int n, len, i;
    v = huff_of(e, cls, chroma, &bits, &n);
    for (len = 1; len <= 16; len++, code <<= 1)
        for (i = 0; i < bits[len-1]; i++, v++) {
            h->code[*v] = (uint16_t)code++;
            h->len[*v] = (uint8_t)len;
        }
}

/* The steps of quality 50 are T.81's. Above, they shrink in a straight line
 * to all ones at 100; below, they grow, sixfold at 1 */
static void quant_make(jpeg_enc_t *e)
{
    int q = e->cfg.quality, wide = e->cfg.bits > 8, t, k;
    int32_t percent = q >= 50 ? 2 * (100 - q) : 100 + 10 * (50 - q);
    for (t = 0; t < 2; t++)
        for (k = 0; k < 64; k++) {
            int32_t v = (jpeg_quant[t][k] * percent * (wide ? 16 : 1) + 50) / 100;
            if (v < 1) v = 1;
            if (!wide && v > 255) v = 255;
            e->quant[t][k] = (uint16_t)v;
        }
}

static void g3fax(jpeg_enc_t *e, int id, int octets)
{
    static const char name[5] = { 'G', '3', 'F', 'A', 'X' };
    int i;
    put16(e, 0xffe1); put16(e, 2 + 6 + octets);
    for (i = 0; i < 5; i++) put8(e, name[i]);
    put8(e, id);
}

static void headers(jpeg_enc_t *e)
{
    const jpeg_cfg *c = &e->cfg;
    int i, k, wide = c->bits > 8, tabs = e->ncomp > 1 ? 2 : 1, len = 2;
    put16(e, 0xffd8);
    if (c->space != JPEG_YCC) {
        g3fax(e, 0, 4);
        put16(e, 0x07ca); put16(e, c->res);
        if (c->gamut[1]) {
            g3fax(e, 1, 12);
            for (i = 0; i < 6; i++) put16(e, c->gamut[i] & 0xffff);
        }
    }
    for (i = 0; i < 2 * tabs; i++) {
        const uint8_t *bits;
        int n;
        huff_of(e, i & 1, i >> 1, &bits, &n);
        len += 17 + n;
    }
    put16(e, 0xffc4); put16(e, len);
    for (i = 0; i < 2 * tabs; i++) {
        const uint8_t *bits, *v;
        int n;
        v = huff_of(e, i & 1, i >> 1, &bits, &n);
        put8(e, (i & 1) << 4 | i >> 1);
        for (k = 0; k < 16; k++) put8(e, bits[k]);
        for (k = 0; k < n; k++) put8(e, v[k]);
    }
    put16(e, 0xffdb); put16(e, 2 + tabs * (1 + 64 * (1 + wide)));
    for (i = 0; i < tabs; i++) {
        put8(e, wide << 4 | i);
        for (k = 0; k < 64; k++) if (wide) put16(e, e->quant[i][k]); else put8(e, e->quant[i][k]);
    }
    if (c->restart) { put16(e, 0xffdd); put16(e, 4); put16(e, c->restart); }
    put16(e, wide ? 0xffc1 : 0xffc0); put16(e, 8 + 3 * e->ncomp);
    put8(e, c->bits); put16(e, c->height); put16(e, c->width); put8(e, e->ncomp);
    for (i = 0; i < e->ncomp; i++) { put8(e, i); put8(e, i ? 0x11 : e->h * 0x11); put8(e, i > 0); }
    put16(e, 0xffda); put16(e, 6 + 2 * e->ncomp); put8(e, e->ncomp);
    for (i = 0; i < e->ncomp; i++) { put8(e, i); put8(e, i ? 0x11 : 0); }
    put8(e, 0); put8(e, 63); put8(e, 0);
}

/* ---- blocks ---- */

/* the category of a difference or coefficient and its bits (Tables F.1, F.2) */
static int category(int32_t v)
{
    int n = 0;
    if (v < 0) v = -v;
    while (v) { n++; v >>= 1; }
    return n;
}
static void put_value(jpeg_enc_t *e, const jpeg_ehuff *h, int run, int32_t v)
{
    int n = category(v);
    put_bits(e, h->code[run << 4 | n], h->len[run << 4 | n]);
    if (n) put_bits(e, (unsigned)(v < 0 ? v - 1 : v) & ((1u << n) - 1), n);
}

static int sample(const jpeg_enc_t *e, int c, int32_t at)
{
    return e->cfg.bits > 8 ? ((const uint16_t *)e->plane[c])[at] : ((const uint8_t *)e->plane[c])[at];
}
static void set_sample(jpeg_enc_t *e, int c, int32_t at, int v)
{
    if (e->cfg.bits > 8) ((uint16_t *)e->plane[c])[at] = (uint16_t)v;
    else ((uint8_t *)e->plane[c])[at] = (uint8_t)v;
}

static void block(jpeg_enc_t *e, int c, int bx, int by)
{
    int16_t s[64];
    int32_t f[64], at = (int32_t)by * 8 * e->stride[c] + bx * 8, dc = 0;
    const uint16_t *q = e->quant[c > 0];
    /* the steps are at least 1, so nothing exceeds the categories there are */
    int32_t most = (1l << (e->cfg.bits + 2)) - 1;
    int x, y, k, run = 0;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++)
            s[8*y+x] = (int16_t)(sample(e, c, at + (int32_t)y * e->stride[c] + x) - (1 << (e->cfg.bits - 1)));
    jpeg_fdct(s, f, e->cfg.bits);
    for (k = 0; k < 64; k++) {
        int32_t v = f[jpeg_zigzag[k]], a = v < 0 ? -v : v, half = 4 * (int32_t)q[k];
        if (a < half) a = 0;            /* most of them: no division */
        else a = (a + half) / (2 * half);
        if (a > most) a = most;
        v = v < 0 ? -a : a;
        if (k == 0) {
            dc = v;
            put_value(e, &e->dc[c > 0], 0, dc - e->pred[c]);
            e->pred[c] = (int)dc;
        } else if (v == 0) {
            run++;
        } else {
            for (; run > 15; run -= 16) put_bits(e, e->ac[c > 0].code[0xf0], e->ac[c > 0].len[0xf0]);
            put_value(e, &e->ac[c > 0], run, v);
            run = 0;
        }
    }
    if (run) put_bits(e, e->ac[c > 0].code[0], e->ac[c > 0].len[0]);
}

static void mcu_row(jpeg_enc_t *e)
{
    int m, x, y, c;
    for (m = 0; m < e->mcus; m++) {
        if (e->cfg.restart && e->left == 0) {
            pad_bits(e);
            put16(e, 0xffd0 + e->rst);
            e->rst = (e->rst + 1) & 7;
            e->left = e->cfg.restart;
            memset(e->pred, 0, sizeof e->pred);
        }
        e->left--;
        for (y = 0; y < e->h; y++)
            for (x = 0; x < e->h; x++) block(e, 0, m * e->h + x, y);
        for (c = 1; c < e->ncomp; c++) block(e, c, m, 0);
    }
    e->row_in = 0;
}

/* ---- rows ---- */

static int cfg_ok(const jpeg_cfg *c)
{
    int i, own = 0;
    if ((unsigned)c->space > JPEG_RAW || c->width < 1 || c->width > 65535 || c->height < 0 || c->height > 65535
        || (c->bits != 0 && c->bits != 8 && c->bits != 12) || (c->space == JPEG_YCC && c->bits == 12)
        || c->quality < 1 || c->quality > 100 || c->restart < 0 || c->restart > 65535
        || c->res < 0 || c->res > 65535) return 0;
    for (i = 0; i < 6; i++) own |= c->gamut[i];
    return !own || (c->gamut[1] > 0 && c->gamut[3] > 0 && c->gamut[5] > 0);
}

/* a component's samples, and how wide a row of it is */
static void layout(const jpeg_cfg *c, int stride[3], size_t octets[3], size_t *half)
{
    int h = c->colour && c->subsample ? 2 : 1, mcus = (c->width + 8 * h - 1) / (8 * h), i;
    for (i = 0; i < 3; i++) {
        int k = i ? 1 : h;
        stride[i] = i && !c->colour ? 0 : mcus * 8 * k;
        octets[i] = (size_t)stride[i] * 8 * (size_t)k * (c->bits > 8 ? 2 : 1);
    }
    *half = h == 2 ? (size_t)stride[1] * 2 * sizeof(uint16_t) : 0;
}

size_t jpeg_enc_work(const jpeg_cfg *c)
{
    int stride[3];
    size_t octets[3], half;
    if (!c || !cfg_ok(c)) return 0;
    layout(c, stride, octets, &half);
    return octets[0] + octets[1] + octets[2] + half;
}

int jpeg_enc_init(jpeg_enc_t *e, const jpeg_cfg *c, void *work, size_t size, jpeg_put_fn put, void *user)
{
    static const int16_t t42[6] = { 0, 100, 128, 170, 96, 200 };
    uint8_t *w = work;
    size_t octets[3], half;
    int i;
    if (!e || !c || !work || !put || !cfg_ok(c)) return JPEG_EARG;
    if (size < jpeg_enc_work(c)) return JPEG_ENOMEM;
    memset(e, 0, sizeof *e);
    e->cfg = *c;
    if (!e->cfg.bits) e->cfg.bits = 8;
    if (!e->cfg.res) e->cfg.res = 200;
    e->put = put; e->user = user;
    e->ncomp = c->colour ? 3 : 1;
    e->h = c->colour && c->subsample ? 2 : 1;
    layout(&e->cfg, e->stride, octets, &half);
    e->mcus = e->stride[0] / (8 * e->h);
    e->half = (uint16_t *)(void *)w;    /* first: work is aligned */
    w += half;
    for (i = 0; i < 3; i++) { e->plane[i] = w; w += octets[i]; }
    if (e->half) memset(e->half, 0, half);
    if (jpeg_col_init(&e->col, c->space, e->ncomp > 1, e->cfg.bits, c->gamut[1] ? c->gamut : t42, jpeg_illum[0], 0))
        return JPEG_EARG;
    quant_make(e);
    for (i = 0; i < 2; i++) { huff_make(e, &e->dc[i], 0, i); huff_make(e, &e->ac[i], 1, i); }
    e->left = c->restart;
    headers(e);
    return 0;
}

/* The row's last pixel fills it up to whole MCUs, as T.81 A.2.4 has it. a*
 * and b*, when subsampled, are the mean of their four pixels (T.4 E.6.3) */
int jpeg_enc_row(jpeg_enc_t *e, const uint8_t *row)
{
    int x, c, n[3] = { 0, 0, 0 }, y = e->row_in, octets;
    if (!row || e->done || e->rows == (e->cfg.height ? e->cfg.height : 65535)) return JPEG_EARG;
    octets = jpeg_col_octets(&e->col);
    for (x = 0; x < e->stride[0]; x++) {
        if (x < e->cfg.width) {         /* as the pixel before it: most of a page of text is */
            for (c = 0; x && c < octets && row[c] == row[c-octets]; c++) ;
            if (c < octets) jpeg_col_in(&e->col, row, n);
            row += octets;
        }
        set_sample(e, 0, (int32_t)y * e->stride[0] + x, n[0]);
        for (c = 1; c < e->ncomp; c++) {
            if (e->h == 1) { set_sample(e, c, (int32_t)y * e->stride[c] + x, n[c]); continue; }
            e->half[(c - 1) * e->stride[1] + (x >> 1)] = (uint16_t)(e->half[(c - 1) * e->stride[1] + (x >> 1)] + n[c]);
        }
    }
    if (e->h == 2 && y & 1) {
        for (c = 1; c < 3; c++)
            for (x = 0; x < e->stride[1]; x++) {
                uint16_t *s = &e->half[(c - 1) * e->stride[1] + x];
                set_sample(e, c, (int32_t)(y >> 1) * e->stride[c] + x, (*s + 2) >> 2);
                *s = 0;
            }
    }
    e->rows++;
    if (++e->row_in == 8 * e->h) mcu_row(e);
    return 0;
}

/* the last row again, down to the end of the MCUs */
static void fill_down(jpeg_enc_t *e)
{
    int c, x, y = e->row_in;
    if (e->h == 2 && y & 1)             /* a* and b*: the same pixels twice */
        for (c = 1; c < 3; c++)
            for (x = 0; x < e->stride[1]; x++)
                set_sample(e, c, (int32_t)(y >> 1) * e->stride[c] + x, (e->half[(c - 1) * e->stride[1] + x] + 1) >> 1);
    for (c = 0; c < e->ncomp; c++) {
        int have = c && e->h == 2 ? (y + 1) >> 1 : y, all = c ? 8 : 8 * e->h, i;
        for (i = have; i < all; i++)
            for (x = 0; x < e->stride[c]; x++)
                set_sample(e, c, (int32_t)i * e->stride[c] + x, sample(e, c, (int32_t)(have - 1) * e->stride[c] + x));
    }
}

int jpeg_enc_end(jpeg_enc_t *e)
{
    if (e->done || !e->rows) return JPEG_EARG;
    if (e->row_in) { fill_down(e); mcu_row(e); }
    pad_bits(e);
    if (e->rows != e->cfg.height) { put16(e, 0xffdc); put16(e, 4); put16(e, e->rows); }
    put16(e, 0xffd9);
    flush(e);
    e->done = 1;
    return 0;
}
