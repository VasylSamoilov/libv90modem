/* T.43: colour and grey pages as bit planes (t43.h). Each plane has a JBIG
 * coder of its own, as T.82 has its state; here is what is around them: the
 * entries of the header, the order of the planes' stripes, and the pixels. */
#include <string.h>
#include "t43_priv.h"

enum { M_STUFF = 0, M_SDNORM = 2, M_SDRST = 3, M_ABORT = 4, M_NEWLEN = 5, M_ATMOVE = 6, M_COMMENT = 7, ESC = 0xff };
enum { M_START = 0xa8, M_END = 0xa9, M_ENTRY = 0xe1, M_LONG = 0xe3 };

static const int16_t t42_gamut[6] = { 0, 100, 128, 170, 96, 200 };
static const uint8_t d50[4] = { 0, 'D', '5', '0' };

static int is_pal(int type) { return type == T43_PAL8 || type == T43_PAL12; }
static int is_known(int type) { return (type >= T43_RGB1 && type <= T43_CMYK1) || is_pal(type) || type == T43_GREY || type == T43_LAB; }
static int clamp(int32_t v, int max) { return v < 0 ? 0 : v > max ? max : (int)v; }
static int be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- pixels ---- */

/* what follows from the type and the bits; 0: there is no such page */
static int pix_set(t43_pix *p, t43_space space, int type, const int bits[3])
{
    int i, max = is_pal(type) ? 16 : 12;
    if (!is_known(type)) return 0;
    memset(p, 0, sizeof *p);
    p->space = space;
    p->type = type;
    p->ncomp = type == T43_LAB ? 3 : 1;
    if (type <= T43_CMYK1) {
        p->planes = p->bits[0] = type == T43_CMYK1 ? 4 : 3;
        return 1;
    }
    p->col8 = 1;
    for (i = 0; i < p->ncomp; i++) {
        if (bits[i] < 1 || bits[i] > max) return 0;
        p->bits[i] = bits[i];
        p->planes += bits[i];
        if (bits[i] > 8) p->wide = 1;
        if (bits[i] != 8) p->col8 = 0;
    }
    if (is_pal(type)) p->col8 = type == T43_PAL8;       /* of the palette's colours */
    return 1;
}

static int32_t bound(int64_t v)
{
    const int32_t most = (int32_t)1 << 30;
    return v > most ? most : v < -most ? -most : (int32_t)v;
}

/* T.42's N = v (2^n - 1) / range + offset 2^(n-8), for n bits and for 12: to
 * decode, N12 = (N mul + add) / 2^16; to code, N = (N12 mul + add) / 2^18 */
static int pix_col(t43_pix *p, const int16_t gamut[6], const uint8_t illum[4], int decode)
{
    int i;
    if (p->type < T43_PAL8 || p->space == T43_RAW) return 0;
    for (i = 0; !p->col8 && !is_pal(p->type) && i < p->ncomp; i++) {
        t43_depth *t = &p->depth[i];
        int32_t max = (1 << p->bits[i]) - 1;
        int64_t off = gamut[2*i] * ((int64_t)1 << p->bits[i]);          /* 256 times the offset for n bits */
        int64_t off12 = gamut[2*i] * 16;
        if (decode) {
            t->mul = (((int32_t)4095 << 16) + max / 2) / max;
            t->add = bound(off12 * 65536 - off * t->mul / 256 + 32768);
        } else {
            t->mul = (int32_t)((((int64_t)max << 18) + 2047) / 4095);
            t->add = bound(off * 1024 - off12 * t->mul + 131072);
        }
    }
    i = jpeg_col_init(&p->col, JPEG_LAB, p->ncomp == 3 || is_pal(p->type), p->col8 ? 8 : 12, gamut, illum, decode);
    return !i ? 0 : i == JPEG_EUNSUP ? T43_EUNSUP : T43_EDATA;
}

static void to_srgb(const t43_pix *p, const int v[3], uint8_t *px)
{
    int i, n[3] = { 0, 0, 0 };
    for (i = 0; i < p->ncomp; i++)
        n[i] = p->col8 ? v[i] : clamp((v[i] * p->depth[i].mul + p->depth[i].add) >> 16, 4095);
    jpeg_col_out(&p->col, n, px);
}

static void from_srgb(const t43_pix *p, const uint8_t *px, int v[3])
{
    int i;
    jpeg_col_in(&p->col, px, v);
    for (i = 0; !p->col8 && i < p->ncomp; i++)
        v[i] = clamp((v[i] * p->depth[i].mul + p->depth[i].add) >> 18, (1 << p->bits[i]) - 1);
}

/* 7.3.1.1 */
static unsigned to_gray(unsigned v) { return v ^ v >> 1; }

/* eight planes' octets, the first highest, to eight pixels' values, the first
 * highest, or back: a bit's row and column change places */
static uint64_t turn(uint64_t x)
{
    uint64_t t;
    t = (x ^ x >> 7) & 0x00aa00aa00aa00aau;
    x ^= t ^ t << 7;
    t = (x ^ x >> 14) & 0x0000cccc0000ccccu;
    x ^= t ^ t << 14;
    t = (x ^ x >> 28) & 0x00000000f0f0f0f0u;
    return x ^ t ^ t << 28;
}

/* ---- to send ---- */

static int enc_pix(const t43_cfg *c, t43_pix *p)
{
    static const int eight[3] = { 8, 8, 8 };
    if (c->space != T43_SRGB && c->space != T43_RAW) return 0;
    if (!pix_set(p, c->space, (int)c->type, c->bits[0] ? c->bits : eight)) return 0;
    if (is_pal(p->type) && (!c->palette || c->entries < 1 || c->entries > 1l << p->bits[0])) return 0;
    return c->width >= 1 && c->width <= T4_MAX_WIDTH && c->height >= 0 && c->height <= 0x7fffffff
        && c->stripe >= 0 && c->stripe <= 0x7fffffff && (c->height || !c->plane_interleave)
        && c->res >= 0 && c->res <= 65535;
}

/* rows that wait until all planes can be coded */
static long enc_cap(const t43_cfg *c)
{
    long n = c->stripe ? c->stripe : 128;
    return c->height && (c->plane_interleave || n > c->height) ? c->height : n;
}

size_t t43_enc_work(const t43_cfg *c)
{
    t43_pix p;
    size_t row, coders;
    if (!c || !enc_pix(c, &p)) return 0;
    row = (size_t)p.planes * (size_t)((c->width + 7) / 8);
    coders = (size_t)p.planes * sizeof(jbig_enc_t);
    if ((size_t)enc_cap(c) > ((size_t)-1 / 2 - coders) / row) return 0;
    return coders + (size_t)enc_cap(c) * row;
}

static void put8(t43_enc_t *e, int v) { uint8_t o = (uint8_t)v; e->put(e->user, &o, 1); }
static void put16(t43_enc_t *e, int v) { put8(e, v >> 8 & 255); put8(e, v & 255); }
static void put32(t43_enc_t *e, uint32_t v) { put16(e, (int)(v >> 16)); put16(e, (int)(v & 0xffff)); }

/* an entry's marker, length and name (7.2.2.1) */
static void put_entry(t43_enc_t *e, int marker, uint32_t length, int n)
{
    put16(e, 0xff00 | marker);
    if (marker == M_LONG) put32(e, length); else put16(e, (int)length);
    e->put(e->user, (const uint8_t *)"G3FAX", 5);
    put8(e, n);
}

static void palette_out(t43_enc_t *e)   /* 7.2.2.4.1 */
{
    const t43_cfg *c = &e->cfg;
    int i, each = c->type == T43_PAL12 ? 6 : 3;
    long k;
    put_entry(e, M_LONG, 16 + (uint32_t)(c->entries * each), 3);
    put16(e, each == 6 ? 4 : 0);
    put32(e, (uint32_t)c->entries);
    if (c->space == T43_RAW) { e->put(e->user, c->palette, (size_t)(c->entries * each)); return; }
    for (k = 0; k < c->entries; k++) {
        int v[3];
        jpeg_col_in(&e->pix.col, c->palette + 3 * k, v);
        for (i = 0; i < 3; i++) { if (each == 6) put16(e, v[i]); else put8(e, v[i]); }
    }
}

static void headers_out(t43_enc_t *e)
{
    const t43_cfg *c = &e->cfg;
    int i;
    put16(e, 0xff00 | M_START);
    put_entry(e, M_ENTRY, 18, 0);       /* 7.2.2.2 */
    put16(e, 0x07cd);
    put16(e, c->res ? c->res : 200);
    put8(e, 0);
    put8(e, (int)c->type);
    put8(e, e->pix.bits[0]);            /* all planes, but for CIELAB */
    put8(e, e->pix.bits[1]);
    put8(e, e->pix.bits[2]);
    put8(e, 0);
    if (c->type >= T43_PAL8 && memcmp(c->gamut, t42_gamut, sizeof t42_gamut) != 0) {
        put_entry(e, M_ENTRY, 20, 1);   /* T.4 E.6.6 */
        for (i = 0; i < 6; i++) put16(e, c->gamut[i] & 0xffff);
    }
    if (is_pal((int)c->type)) palette_out(e);
    put_entry(e, M_ENTRY, 8, 255);      /* 7.2.2.3 */
    put16(e, 0); put8(e, e->pix.planes); put8(e, 0);    /* JBIG's, Table 7: DL, D, P, fill */
    put32(e, (uint32_t)c->width);
    put32(e, c->height ? (uint32_t)c->height : 0xffffffffu);
    put32(e, (uint32_t)c->stripe);
    put8(e, c->mx); put8(e, 0);
    put8(e, c->plane_interleave ? 2 : 3);               /* ILEAVE, SMID */
    put8(e, (c->two_line ? 0x40 : 0) | (c->height ? 0 : 0x20) | (c->tp ? 0x08 : 0));
}

int t43_enc_init(t43_enc_t *e, const t43_cfg *c, void *work, size_t size, t43_put_fn put, void *user)
{
    t43_pix p;
    jbig_cfg j;
    size_t need;
    int i;
    if (!e || !c || !put || !work || (need = t43_enc_work(c)) == 0 || !enc_pix(c, &p)) return T43_EARG;
    if (size < need) return T43_ENOMEM;
    memset(e, 0, sizeof *e);
    e->cfg = *c;
    e->pix = p;
    e->put = put;
    e->user = user;
    if (!c->gamut[1]) memcpy(e->cfg.gamut, t42_gamut, sizeof t42_gamut);
    for (i = 1; i < 6; i += 2) if (e->cfg.gamut[i] <= 0 && (i == 1 || p.type != T43_GREY)) return T43_EARG;
    if (pix_col(&e->pix, e->cfg.gamut, d50, 0)) return T43_EARG;
    e->cap = enc_cap(c);
    if (!c->stripe) e->cfg.stripe = 128;
    if (c->height && e->cfg.stripe > c->height) e->cfg.stripe = c->height;
    e->plane = (jbig_enc_t *)work;
    e->buf = (uint8_t *)work + (size_t)p.planes * sizeof(jbig_enc_t);
    e->octets = (size_t)((c->width + 7) / 8);
    memset(&j, 0, sizeof j);
    j.width = c->width; j.height = c->height; j.stripe = e->cfg.stripe;
    j.two_line = c->two_line; j.tp = c->tp; j.mx = c->mx;
    for (i = 0; i < p.planes; i++) {
        if (jbig_enc_init(&e->plane[i], &j, put, user)) return T43_EARG;
        e->plane[i].ac.nout = 0;        /* its header: the page has one for all */
    }
    headers_out(e);
    e->cfg.palette = NULL;
    return 0;
}

static uint8_t *enc_line(const t43_enc_t *e, int p, long row)
{
    return e->buf + ((size_t)p * (size_t)e->cap + (size_t)row) * e->octets;
}

/* the rows that wait, plane by plane: a stripe, or with plane interleave the
 * page, whose stripes each plane's coder makes */
static void stripe_out(t43_enc_t *e)
{
    int p;
    long y;
    for (p = 0; p < e->pix.planes; p++) {
        jbig_enc_t *j = &e->plane[p];
        for (y = 0; y < e->held; y++) jbig_enc_row(j, enc_line(e, p, y));
        if (j->ac.nout) e->put(e->user, j->ac.out, (size_t)j->ac.nout);
        j->ac.nout = 0;
    }
    e->held = 0;
}

int t43_enc_row(t43_enc_t *e, const uint8_t *row)
{
    const t43_pix *k = &e->pix;
    int x, i, j, b, p, v[3] = { 0, 0, 0 }, lab = k->type >= T43_GREY;
    if (!row || e->done || e->rows == (e->cfg.height ? e->cfg.height : 0x7fffffff)) return T43_EARG;
    if (is_pal(k->type))
        for (x = 0; x < e->cfg.width; x++)
            if (((k->wide ? be16(row + 2 * x) : row[x]) & ((1l << k->bits[0]) - 1)) >= e->cfg.entries) return T43_EARG;
    if (e->held == e->cap) stripe_out(e);               /* only now is it sure that it is not the last */
    for (x = 0; x < e->cfg.width; x += 8) {
        uint64_t hi[3] = { 0, 0, 0 }, lo[3] = { 0, 0, 0 };      /* eight pixels' values */
        for (j = 0; j < 8; j++) for (i = 0; i < k->ncomp; i++) {
            unsigned g = 0;
            if (x + j < e->cfg.width) {
                if (!i && !(lab && k->space == T43_SRGB)) {
                    for (b = 0; b < k->ncomp; b++, row += k->wide ? 2 : 1) v[b] = k->wide ? be16(row) : *row;
                } else if (!i) {        /* as the pixel before it: most of a page of text is */
                    if (!(x + j) || row[0] != row[-k->ncomp] || (k->ncomp == 3 && (row[1] != row[-2] || row[2] != row[-1]))) from_srgb(k, row, v);
                    row += k->ncomp;
                }
                g = (unsigned)v[i] & ((1u << k->bits[i]) - 1);
                if (lab) g = to_gray(g);
            }
            hi[i] = hi[i] << 8 | g >> 8;
            lo[i] = lo[i] << 8 | (g & 0xff);
        }
        for (i = p = 0; i < k->ncomp; i++) {
            hi[i] = k->bits[i] > 8 ? turn(hi[i]) : 0;
            lo[i] = turn(lo[i]);
            for (b = k->bits[i] - 1; b >= 0; b--, p++)
                enc_line(e, p, e->held)[x >> 3] = (uint8_t)(b > 7 ? hi[i] >> 8 * (b - 8) : lo[i] >> 8 * b);
        }
    }
    e->held++;
    e->rows++;
    return 0;
}

int t43_enc_end(t43_enc_t *e)
{
    int p;
    if (e->done || !e->rows || (e->cfg.height && e->rows != e->cfg.height)) return T43_EARG;
    if (!e->cfg.height) {               /* the last stripe still waits: each plane learns how long it is */
        put16(e, ESC << 8 | M_NEWLEN);
        put32(e, (uint32_t)e->rows);
        for (p = 0; p < e->pix.planes; p++) e->plane[p].cfg.height = e->rows;
    }
    stripe_out(e);
    put16(e, 0xff00 | M_END);
    e->done = 1;
    return 0;
}

/* ---- to receive ---- */

enum {
    ST_FF, ST_CODE,                     /* a marker of the header is due: its X'FF', its second octet */
    ST_LEN, ST_SEG,                     /* an entry's length, its octets */
    ST_BIH,                             /* JBIG's header */
    ST_DATA, ST_ESC,                    /* the planes; after an X'FF' there */
    ST_NEWLEN, ST_ATMOVE, ST_COMMENT, ST_SKIP,          /* the segments between them */
    ST_DONE, ST_ERR
};

static int fail(t43_dec_t *d, int err)
{
    d->state = ST_ERR;
    d->err = err;
    return err;
}

/* G3FAX0 (7.2.2.2) */
static int page_entry(t43_dec_t *d)
{
    const uint8_t *s = d->seg + 6;      /* version, resolution, method, type, bits */
    int bits[3], i;
    if (d->info.planes || d->pos < 16) return T43_EDATA;
    for (i = 0; i < 3; i++) bits[i] = s[6+i];
    if (s[4] != 0 || !is_known(s[5])) return T43_EUNSUP;
    if (!pix_set(&d->pix, d->pix.space, s[5], bits) || s[9]) return T43_EDATA;
    if (d->pix.ncomp == 1 && (bits[0] != d->pix.planes || bits[1] || bits[2])) return T43_EDATA;
    d->info.type = s[5];
    d->info.planes = d->pix.planes;
    for (i = 0; i < d->pix.ncomp; i++) d->info.bits[i] = s[5] <= T43_CMYK1 ? 1 : bits[i];
    d->info.res = be16(s + 2);
    d->coders = (size_t)d->pix.planes * sizeof(jbig_dec_t);
    return 0;
}

/* G3FAX3's table and tentries are here; its colours go into work */
static int palette_entry(t43_dec_t *d)
{
    const uint8_t *s = d->seg + 6;
    uint32_t n = be32(s + 2), each = d->info.type == T43_PAL8 ? 3 : 6;
    if (!is_pal(d->info.type)) return 0;                /* no use for it */
    if (d->pal_octets || be16(s) != (each == 3 ? 0 : 4)) return T43_EDATA;
    if (!n || n > (uint32_t)1 << d->pix.bits[0] || d->left != n * each) return T43_EDATA;
    if (d->coders > d->size || n * each > d->size - d->coders) return T43_ENOMEM;
    d->pal_octets = n * each;
    d->info.entries = (long)n;
    return 0;
}

static int header_end(t43_dec_t *d)     /* 7.2.2.3 */
{
    int i, r;
    long k;
    if (is_pal(d->info.type) && !d->pal_octets) return T43_EDATA;
    if ((r = pix_col(&d->pix, d->info.gamut, d->info.illum, 1)) != 0) return r;
    if (d->pal_octets) {
        uint8_t *pal = d->work + d->coders;
        int each = d->info.type == T43_PAL8 ? 3 : 6;
        for (k = 0; d->pix.space == T43_SRGB && k < d->info.entries; k++) {
            const uint8_t *in = pal + each * k;         /* in place: none gets longer */
            int n[3];
            for (i = 0; i < 3; i++) n[i] = each == 3 ? in[i] : be16(in + 2 * i) & 4095;
            jpeg_col_out(&d->pix.col, n, pal + 3 * k);
        }
        d->info.palette = pal;
    }
    d->state = ST_BIH;
    d->pos = 0;
    return 0;
}

static int entry_end(t43_dec_t *d)
{
    const uint8_t *s = d->seg + 6;
    int i;
    d->state = ST_FF;
    switch (d->id) {
    case 0:
        return page_entry(d);
    case 1:                             /* T.4 E.6.6 */
        if (d->pos < 18) return T43_EDATA;
        for (i = 0; i < 6; i++) {
            int v = be16(s + 2 * i);
            d->info.gamut[i] = (int16_t)(v > 32767 ? v - 65536 : v);
        }
        return 0;
    case 2:                             /* E.6.7 */
        if (d->pos < 10) return T43_EDATA;
        if (!jpeg_illum_known(s) && d->pix.space == T43_SRGB) return T43_EUNSUP;
        memcpy(d->info.illum, s, 4);
        return 0;
    case 3:
        return is_pal(d->info.type) && d->pos < 12 ? T43_EDATA : 0;
    case 255:
        return header_end(d);
    default:
        return 0;
    }
}

static int entry_octet(t43_dec_t *d, int v)
{
    int r = 0;
    d->left--;
    if (d->id == 3 && d->pos == 12 && d->pal_at < d->pal_octets) {
        d->work[d->coders + d->pal_at++] = (uint8_t)v;
    } else if (d->pos < (int)sizeof d->seg) {
        d->seg[d->pos++] = (uint8_t)v;
        if (d->pos == 6) {
            const uint8_t *s = d->seg;
            d->id = s[0] == 'G' && (s[1] == '3' || s[1] == '4') && s[2] == 'F' && s[3] == 'A' && s[4] == 'X' ? s[5] : -1;
            /* the palette alone has the long form */
            if ((d->id == 3) != (d->marker == M_LONG)) d->id = -1;
            if (!d->info.planes && d->id != 0) return T43_EDATA;
        }
        if (d->pos == 12 && d->id == 3) r = palette_entry(d);
    }
    return r || d->left ? r : entry_end(d);
}

/* a row of the plane `into` */
static void plane_row(void *user, const uint8_t *row)
{
    t43_dec_t *d = (t43_dec_t *)user;
    uint32_t y = (uint32_t)jbig_dec_rows(&d->plane[d->into]);
    if (!d->info.plane_interleave) y %= d->l0;
    if (y >= d->cap) { d->full = 1; return; }
    memcpy(d->buf + ((size_t)d->into * d->cap + y) * d->octets, row, d->octets);
}

static int from_jbig(const t43_dec_t *d, int r)
{
    return d->full ? T43_ENOMEM : r >= 0 ? 0 : r == JBIG_EUNSUP ? T43_EUNSUP : T43_EDATA;
}

static int feed(t43_dec_t *d, int p, const uint8_t *s, size_t n)
{
    d->into = p;
    return from_jbig(d, jbig_dec_data(&d->plane[p], s, n));
}

/* JBIG's header (Table 7), and where everything lies in work */
static int planes_open(t43_dec_t *d)
{
    uint8_t *h = d->seg;
    const t43_pix *k = &d->pix;
    uint32_t xd = be32(h + 4), most;
    size_t at = d->coders + d->pal_octets, room, row;
    int i, r, order = h[18] & 7;
    d->yd = be32(h + 8);
    d->l0 = be32(h + 12);
    if (h[0] > h[1] || !xd || !d->yd || !d->l0 || h[16] > 127) return T43_EDATA;
    if (h[1] || h[17] || xd > T4_MAX_WIDTH) return T43_EUNSUP;
    if (h[2] != k->planes) return T43_EDATA;            /* the two headers contradict each other */
    if (h[2] > 1 && order != 2 && order != 3) return T43_EUNSUP;
    d->newlen = h[19] >> 5 & 1;
    if (!d->newlen && d->yd > d->max_rows) return T43_EDATA;
    d->info.width = (int)xd;
    d->info.stripe = d->l0 > 0x7fffffff ? 0x7fffffff : (long)d->l0;
    d->info.plane_interleave = h[2] > 1 && order == 2;
    if (!d->newlen) d->info.height = (long)d->yd;
    /* rows to hold: a stripe's, or the page's */
    most = d->yd < d->max_rows ? d->yd : d->max_rows;
    if (!d->info.plane_interleave && d->l0 < most) most = d->l0;
    row = (size_t)xd * (k->space == T43_RAW ? (size_t)k->ncomp * (k->wide ? 2 : 1) : k->type == T43_GREY ? 1 : 3);
    if (at > d->size || row > d->size - at) return T43_ENOMEM;
    d->octets = (size_t)(xd + 7) / 8;
    room = (d->size - at - row) / (d->octets * (size_t)k->planes);
    if (!room || (room < most && !d->newlen)) return T43_ENOMEM;
    d->cap = room < most ? (uint32_t)room : most;
    d->plane = (jbig_dec_t *)d->work;
    d->rowbuf = d->work + at;
    d->buf = d->rowbuf + row;
    h[2] = 1;                           /* what each plane's coder is told */
    for (i = 0; i < k->planes; i++) {
        jbig_dec_init(&d->plane[i], (long)d->max_rows, plane_row, d);
        if ((r = feed(d, i, h, 20)) != 0) return r;
    }
    d->state = ST_DATA;
    return 0;
}

static void primaries(int type, int n, uint8_t *px)     /* Tables 1 to 3 */
{
    int i;
    for (i = 0; i < 3; i++) {
        if (type == T43_CMYK1) px[i] = n & 1 || n >> (3 - i) & 1 ? 0 : 255;
        else px[i] = (n >> (2 - i) & 1) == (type == T43_RGB1) ? 255 : 0;
    }
}

static int row_out(t43_dec_t *d)
{
    const t43_pix *k = &d->pix;
    const uint8_t *line = d->buf + (size_t)(d->info.plane_interleave ? d->rows : d->rows % d->l0) * d->octets;
    const uint8_t *pal = d->work + d->coders;
    size_t next = (size_t)d->cap * d->octets;
    uint8_t *px = d->rowbuf;
    const int gray = k->type >= T43_GREY, each = k->type == T43_GREY ? 1 : 3;
    int x, i, j, b, w = d->info.width, was[3] = { -1, 0, 0 };
    for (x = 0; x < w; x += 8) {
        const uint8_t *in = line + (x >> 3);
        uint64_t hi[3] = { 0, 0, 0 }, lo[3] = { 0, 0, 0 };      /* eight pixels' values */
        for (i = 0; i < k->ncomp; i++) {
            unsigned o = 0;
            for (b = k->bits[i] - 1; b >= 0; b--, in += next) {
                o = gray ? o ^ *in : *in;       /* 7.3.1.1's code undone, eight pixels at once */
                if (b > 7) hi[i] = hi[i] << 8 | o; else lo[i] = lo[i] << 8 | o;
            }
            hi[i] = k->bits[i] > 8 ? turn(hi[i]) : 0;
            lo[i] = turn(lo[i]);
        }
        for (j = 0; j < 8 && x + j < w; j++) {
            int n[3] = { 0, 0, 0 };
            for (i = 0; i < k->ncomp; i++) n[i] = (int)((hi[i] >> 8 * (7 - j) & 0xff) << 8 | (lo[i] >> 8 * (7 - j) & 0xff));
            if (is_pal(k->type) && n[0] >= d->info.entries) return T43_EDATA;
            if (k->space == T43_RAW) {
                for (i = 0; i < k->ncomp; i++) {
                    if (k->wide) *px++ = (uint8_t)(n[i] >> 8);
                    *px++ = (uint8_t)n[i];
                }
                continue;
            }
            if (is_pal(k->type)) memcpy(px, pal + 3 * (size_t)n[0], 3);
            else if (n[0] == was[0] && n[1] == was[1] && n[2] == was[2])       /* as the pixel before it */
                for (i = 0; i < each; i++) px[i] = px[i-each];
            else if (gray) to_srgb(k, n, px);
            else primaries(k->type, n[0], px);
            for (i = 0; i < 3; i++) was[i] = n[i];
            px += each;
        }
    }
    d->rows++;
    if (d->row) d->row(d->user, d->rowbuf);
    return 0;
}

/* the rows that every plane has */
static int hand_on(t43_dec_t *d)
{
    uint32_t all = 0xffffffffu;
    int p, r;
    for (p = 0; p < d->pix.planes; p++) {
        uint32_t n = (uint32_t)jbig_dec_rows(&d->plane[p]);
        if (n < all) all = n;
    }
    while (d->rows < all) if ((r = row_out(d)) != 0) return r;
    return 0;
}

/* no NEWLEN can take back a row any more */
static int all_sure(t43_dec_t *d)
{
    int p, r;
    for (p = 0; p < d->pix.planes; p++) {
        d->into = p;
        if ((r = from_jbig(d, jbig_dec_sure(&d->plane[p]))) != 0) return r;
    }
    return hand_on(d);
}

static int whole(const t43_dec_t *d) { return d->rows == d->yd; }
static int over(const t43_dec_t *d) { return whole(d) || d->p == d->pix.planes; }

/* the first octet of a plane's stripe */
static int sde_open(t43_dec_t *d)
{
    d->open = 1;
    /* a new stripe of all planes; with plane interleave a NEWLEN may still
     * come for the planes that are over, and each coder knows its own stripes */
    return d->newlen && d->p == 0 ? all_sure(d) : 0;
}

/* its last one: whose is next (7.3.2.2) */
static int sde_close(t43_dec_t *d)
{
    d->open = 0;
    if (!d->info.plane_interleave) {
        if (++d->p == d->pix.planes) d->p = 0;
    } else if (++d->s >= d->yd / d->l0 + (d->yd % d->l0 != 0)) {
        d->s = 0;
        d->p++;
    }
    return hand_on(d);
}

static int new_length(t43_dec_t *d)
{
    uint8_t seg[6];
    uint32_t yd = be32(d->seg);
    int p, r;
    if (whole(d)) return 0;
    if (!d->newlen || !yd || yd > d->yd) return T43_EDATA;
    /* a plane that is whole would not notice that it is too long now */
    for (p = 0; p < d->pix.planes; p++) if (yd < (uint32_t)jbig_dec_rows(&d->plane[p])) return T43_EDATA;
    d->yd = yd;
    seg[0] = ESC;
    seg[1] = M_NEWLEN;
    memcpy(seg + 2, d->seg, 4);
    for (p = 0; p < d->pix.planes; p++) if ((r = feed(d, p, seg, 6)) != 0) return r;
    return hand_on(d);
}

/* the octet after an X'FF' among the planes */
static int escape(t43_dec_t *d, int m)
{
    uint8_t o[2];
    int r;
    d->state = ST_DATA;
    d->pos = 0;
    switch (m) {
    case M_STUFF: case M_SDNORM: case M_SDRST:
        if (over(d)) return m == M_STUFF ? T43_EDATA : 0;       /* an empty stripe may follow a NEWLEN */
        if (!d->open && (r = sde_open(d)) != 0) return r;
        o[0] = ESC;
        o[1] = (uint8_t)m;
        if ((r = feed(d, d->p, o, 2)) != 0) return r;
        return m == M_STUFF ? 0 : sde_close(d);
    case M_NEWLEN:
        d->state = ST_NEWLEN;
        return 0;
    case M_ATMOVE:
        d->state = ST_ATMOVE;
        return d->open ? T43_EDATA : 0;
    case M_COMMENT:
        d->state = ST_COMMENT;
        return d->open ? T43_EDATA : 0;
    case M_ABORT:
        return T43_EABORT;
    case M_END:
        if (d->open) return T43_EDATA;
        if ((r = all_sure(d)) != 0) return r;
        if (!whole(d)) return T43_EDATA;
        d->info.height = (long)d->yd;
        d->state = ST_DONE;
        return 0;
    default:
        return T43_EDATA;
    }
}

/* an octet of a segment between the planes */
static int segment(t43_dec_t *d, int v)
{
    uint8_t seg[8];
    int state = d->state;
    d->seg[d->pos++] = (uint8_t)v;
    if (d->pos < (state == ST_ATMOVE ? 6 : 4)) return 0;
    d->state = ST_DATA;
    if (state == ST_NEWLEN) return new_length(d);
    if (state == ST_COMMENT) {
        d->skip = be32(d->seg);
        if (d->skip) d->state = ST_SKIP;
        return 0;
    }
    if (over(d)) return 0;
    seg[0] = ESC;                       /* for the plane whose stripe follows (T.82 6.2.6.1) */
    seg[1] = M_ATMOVE;
    memcpy(seg + 2, d->seg, 6);
    return feed(d, d->p, seg, 8);
}

static int planes_data(t43_dec_t *d, const uint8_t *data, size_t n)
{
    int r;
    if (over(d)) return T43_EDATA;
    if (!d->open && (r = sde_open(d)) != 0) return r;
    return feed(d, d->p, data, n);
}

size_t t43_dec_work(int width, long stripe, int planes, long palette)
{
    size_t row;
    if (width < 1 || width > T4_MAX_WIDTH || stripe < 1 || stripe > 0x7fffffff || planes < 1 || planes > T43_MAX_PLANES
        || palette < 0 || palette > 6 * 65536l) return 0;
    row = (size_t)planes * (size_t)((width + 7) / 8);
    if ((size_t)stripe > (size_t)-1 / 2 / row) return 0;
    return (size_t)planes * sizeof(jbig_dec_t) + (size_t)palette + 6 * (size_t)width + (size_t)stripe * row;
}

int t43_dec_init(t43_dec_t *d, t43_space space, long max_rows, void *work, size_t size, t43_row_fn row, void *user)
{
    if (!d || !work || max_rows < 0 || max_rows > 0x7fffffff || (space != T43_SRGB && space != T43_RAW)) return T43_EARG;
    memset(d, 0, sizeof *d);
    d->pix.space = space;
    d->max_rows = max_rows ? (uint32_t)max_rows : 65535;
    d->work = (uint8_t *)work;
    d->size = size;
    d->row = row;
    d->user = user;
    d->info.type = -1;
    d->marker = -1;
    memcpy(d->info.gamut, t42_gamut, sizeof t42_gamut);
    memcpy(d->info.illum, d50, 4);
    return 0;
}

int t43_dec_data(t43_dec_t *d, const uint8_t *data, size_t octets)
{
    while (octets && d->state < ST_DONE) {
        size_t n = 1;
        int r = 0, v = *data;
        switch (d->state) {
        case ST_FF:
            if (v != 0xff) r = T43_EDATA;
            d->state = ST_CODE;
            break;
        case ST_CODE:
            d->state = ST_LEN;
            if (d->marker < 0) {        /* the first of all */
                if (v != M_START) r = T43_EDATA;
                d->state = ST_FF;
            } else if (v != M_ENTRY && v != M_LONG) {
                r = T43_EDATA;
            }
            d->marker = v;
            d->left = 0;
            d->pos = 0;
            break;
        case ST_LEN:
            d->left = d->left << 8 | (uint32_t)v;
            if (++d->pos < (d->marker == M_LONG ? 4 : 2)) break;
            if (d->left < (uint32_t)d->pos + 6) { r = T43_EDATA; break; }
            d->left -= (uint32_t)d->pos;
            d->pos = 0;
            d->id = -1;
            d->state = ST_SEG;
            break;
        case ST_SEG:
            r = entry_octet(d, v);
            break;
        case ST_BIH:
            d->seg[d->pos] = (uint8_t)v;
            if (++d->pos == 20) r = planes_open(d);
            break;
        case ST_DATA:                   /* all there is up to the next marker */
            if (v == ESC) { d->state = ST_ESC; break; }
            while (n < octets && data[n] != ESC) n++;
            r = planes_data(d, data, n);
            break;
        case ST_ESC:
            r = escape(d, v);
            break;
        case ST_SKIP:
            n = octets < d->skip ? octets : d->skip;
            d->skip -= (uint32_t)n;
            if (!d->skip) d->state = ST_DATA;
            break;
        default:
            r = segment(d, v);
        }
        if (r) return fail(d, r);
        data += n;
        octets -= n;
    }
    return d->state == ST_ERR ? d->err : d->state == ST_DONE;
}

int t43_dec_end(t43_dec_t *d)
{
    int r;
    if (d->state == ST_ERR) return d->err;
    if (d->state == ST_DONE) return 0;
    if (d->state < ST_DATA) return T43_ETRUNC;
    if ((r = all_sure(d)) != 0) return fail(d, r);
    if (!whole(d)) return T43_ETRUNC;
    d->info.height = (long)d->yd;
    d->state = ST_DONE;
    return 0;
}

const t43_info *t43_dec_info(const t43_dec_t *d) { return &d->info; }
long t43_dec_rows(const t43_dec_t *d) { return (long)d->rows; }
