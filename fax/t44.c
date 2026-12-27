/* T.44: pages of stripes and layers, mode 1 (t44.h). The layers' coders are
 * those of the other files; here is what holds them together: the segments of
 * the page and the stripes, where a layer begins and ends, and which of them
 * shows. */
#include <string.h>
#include "t44_priv.h"

enum { M_SOI = 0xd8, M_EOI = 0xd9, M_APP13 = 0xed, M_T43 = 0xa8, M_T43_END = 0xa9 };
enum { SOP = 0, SOST = 1, OMS_YCC = 9, OMS_LAB = 10, OMS_ILLUM = 11, OMS_LAST = 254 };
#define YCC 0x38                        /* Table 2's coders with sYCC */
#define LAB 0x07
#define SOST_OCTETS 31

static const int16_t lab_gamut[6] = { 0, 100, 128, 170, 96, 200 };
static const int16_t ycc_gamut[6] = { 0, 1000, 128, 1000, 128, 1000 };
static const uint8_t d50[4] = { 0, 'D', '5', '0' };

/* a layer's errors are handed on as T.44's: the numbers have to be the same */
#define SAME(e) ((int)JPEG_##e == (int)T44_##e && (int)T43_##e == (int)T44_##e)
typedef char same_errors[SAME(EARG) && SAME(ENOMEM) && SAME(EDATA) && SAME(EUNSUP) && SAME(ETRUNC) ? 1 : -1];

static uint8_t flip(int v)              /* the octet with its bits the other way round */
{
    v = (v & 0x55) << 1 | (v >> 1 & 0x55);
    v = (v & 0x33) << 2 | (v >> 2 & 0x33);
    return (uint8_t)(v << 4 | v >> 4);
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static uint8_t *w16(uint8_t *p, uint32_t v) { *p++ = (uint8_t)(v >> 8); *p++ = (uint8_t)v; return p; }
static uint8_t *w32(uint8_t *p, uint32_t v) { return w16(w16(p, v >> 16), v); }

static int from_jbig(int r)
{
    return r >= 0 ? 0 : r == JBIG_EUNSUP ? T44_EUNSUP : r == JBIG_EABORT ? T44_EABORT : T44_EDATA;
}

/* ---- to send ---- */

static int one_bit(int v) { return v && !(v & (v - 1)); }

static int cfg_ok(const t44_cfg *c)
{
    if (c->mask && (!one_bit(c->mask) || c->mask > T44_JBIG || c->mask < 0)) return 0;
    if (c->image != T44_JPEG_YCC && (c->image & ~(T44_JPEG_LAB | T44_T43_LAB))) return 0;
    return c->res >= 0 && c->res <= 65535 && c->width >= 1 && c->width <= T4_MAX_WIDTH;
}

/* an image layer and its place in the stripe; its height, or 0 */
static long layer_ok(const t44_cfg *c, const t44_stripe *s, const t44_layer *l)
{
    int res, page = c->res ? c->res : 200, f;
    long w, h;
    if (!l->jpeg == !l->t43) return 0;
    if (l->jpeg) {
        int ycc = l->jpeg->space == JPEG_YCC;
        if (!(c->image & (ycc ? T44_JPEG_YCC : T44_JPEG_LAB)) || !jpeg_enc_work(l->jpeg)) return 0;
        w = l->jpeg->width; h = l->jpeg->height; res = l->jpeg->res;
        if (ycc) res = page;            /* it cannot say another */
    } else {
        if (!(c->image & T44_T43_LAB) || !t43_enc_work(l->t43)) return 0;
        w = l->t43->width; h = l->t43->height; res = l->t43->res;
    }
    if (!res) res = 200;
    if (h < 1 || res > page || page % res) return 0;
    f = page / res;
    if (l->x < 0 || l->y < 0 || l->x >= c->width || l->y >= s->height) return 0;
    return (w - 1) <= (c->width - 1 - l->x) / f && (h - 1) <= (s->height - 1 - l->y) / f ? h : 0;
}

static int stripe_ok(const t44_cfg *c, const t44_stripe *s)
{
    int images = s->layers & (T44_BACK | T44_FORE);
    if (s->layers & ~(T44_BACK | T44_MASK | T44_FORE) || s->height < 1 || s->height > 0x7fffffff) return 0;
    if (s->layers & T44_MASK ? !c->mask : images == (T44_BACK | T44_FORE)) return 0;
    if (s->layers & T44_BACK && !layer_ok(c, s, &s->image[0])) return 0;
    return !(s->layers & T44_FORE) || layer_ok(c, s, &s->image[1]);
}

static size_t layer_work(const t44_layer *l) { return l->jpeg ? jpeg_enc_work(l->jpeg) : t43_enc_work(l->t43); }

size_t t44_enc_work(const t44_cfg *c, const t44_stripe *s)
{
    size_t most = 1, n;
    int i;
    if (!c || !s || !cfg_ok(c) || !stripe_ok(c, s)) return 0;
    if (s->layers & T44_MASK) {         /* at the worst T.6 has 12 bits for 2 pixels */
        n = (size_t)c->width * 6 / 8 + 16;
        if ((size_t)s->height > (size_t)-1 / 2 / n) return 0;
        most = n * (size_t)s->height + 64;
    }
    for (i = 0; i < 2; i++)
        if (s->layers & (i ? T44_FORE : T44_BACK) && (n = layer_work(&s->image[i])) > most) most = n;
    return most;
}

/* a segment's marker, length and name */
static uint8_t *segment_head(uint8_t *p, int octets, int id)
{
    p = w16(p, 0xff00 | M_APP13);
    p = w16(p, (uint32_t)octets + 6);
    memcpy(p, "MRC", 3);
    p[3] = (uint8_t)id;
    return p + 4;
}

int t44_enc_init(t44_enc_t *e, const t44_cfg *c, void *work, size_t size, t44_put_fn put, void *user)
{
    uint8_t o[32], *p = o;
    if (!e || !c || !work || !put || !cfg_ok(c)) return T44_EARG;
    memset(e, 0, sizeof *e);
    e->cfg = *c;
    if (!c->res) e->cfg.res = 200;
    e->work = (uint8_t *)work;
    e->size = size;
    e->put = put;
    e->user = user;
    p = w16(p, 0xff00 | M_SOI);         /* 9.2.1 */
    p = segment_head(p, 10, SOP);
    *p++ = 2;                           /* the version */
    *p++ = 1;                           /* the mode */
    *p++ = (uint8_t)c->mask;
    *p++ = (uint8_t)c->image;
    p = w16(p, (uint32_t)e->cfg.res);
    p = w32(p, (uint32_t)c->width);
    p = w16(p, 0xff00 | M_EOI);
    put(user, o, (size_t)(p - o));
    return 0;
}

static void mask_put(void *user, const uint8_t *data, size_t octets)
{
    t44_enc_t *e = (t44_enc_t *)user;
    if (octets > e->size - e->coded) { e->err = T44_ENOMEM; return; }
    memcpy(e->work + e->coded, data, octets);
    e->coded += octets;
}

/* n octets of t4.h's are in work, or did not go in */
static void mask_coded(t44_enc_t *e, int n)
{
    if (n < 0) { e->err = T44_ENOMEM; return; }
    for (; n; n--, e->coded++) e->work[e->coded] = flip(e->work[e->coded]);
}

static void head_out(t44_enc_t *e)
{
    uint8_t o[8];
    w32(e->head + 27, (uint32_t)e->coded);
    segment_head(o, SOST_OCTETS, SOST);
    e->put(e->user, o, 8);
    e->put(e->user, e->head, SOST_OCTETS);
}

/* the next layer that this stripe has, 9.3's order; now is 0 after the last */
static int layer_begin(t44_enc_t *e)
{
    int i, r;
    e->now = e->layers & T44_BACK ? T44_BACK : e->layers & T44_FORE;
    e->layers &= ~e->now;
    if (!e->now) return 0;
    i = e->now == T44_FORE;
    if (e->image[i].jpeg) {
        e->left = e->jpeg[i].height;
        r = jpeg_enc_init(&e->u.jpeg, &e->jpeg[i], e->work, e->size, e->put, e->user);
    } else {
        e->left = e->t43[i].height;
        r = t43_enc_init(&e->u.t43, &e->t43[i], e->work, e->size, e->put, e->user);
    }
    return r;                           /* (same_errors) */
}

int t44_enc_stripe(t44_enc_t *e, const t44_stripe *s)
{
    uint8_t *p = e->head;
    jpeg_col_t col;
    int i, k, r;
    if (e->err) return e->err;
    if (!s || e->now || e->stripes < 0 || !stripe_ok(&e->cfg, s)) return T44_EARG;
    for (i = 0; i < 2; i++) {
        if (!(s->layers & (i ? T44_FORE : T44_BACK))) continue;
        if (layer_work(&s->image[i]) > e->size) return T44_ENOMEM;
        e->image[i] = s->image[i];
        if (s->image[i].jpeg) e->jpeg[i] = *s->image[i].jpeg; else e->t43[i] = *s->image[i].t43;
    }
    r = jpeg_col_init(&col, e->cfg.image & YCC ? JPEG_YCC : JPEG_LAB, 1, 8, lab_gamut, d50, 0);
    if (r) return r;
    *p++ = (uint8_t)s->layers;          /* 9.3 */
    for (i = 0; i < 2; i++) {
        int n[3];
        jpeg_col_in(&col, i ? s->fore : s->back, n);
        for (k = 0; k < 3; k++) *p++ = (uint8_t)n[k];
    }
    for (i = 0; i < 2; i++) {
        int there = s->layers & (i ? T44_FORE : T44_BACK);
        p = w32(p, there ? (uint32_t)s->image[i].x : 0);
        p = w32(p, there ? (uint32_t)s->image[i].y : 0);
    }
    w32(p, (uint32_t)s->height);
    e->stripes = 1;
    e->coded = 0;
    e->layers = s->layers & ~T44_MASK;
    if (!(s->layers & T44_MASK)) {
        head_out(e);
        return e->err = layer_begin(e);
    }
    e->now = T44_MASK;
    e->left = s->height;
    if (e->cfg.mask == T44_JBIG) {
        jbig_cfg j;
        memset(&j, 0, sizeof j);
        j.width = e->cfg.width;
        j.height = s->height;
        j.tp = 1;
        r = jbig_enc_init(&e->u.jbig, &j, mask_put, e);
        if (r) e->err = T44_EARG;
    } else {
        t4_coding t = e->cfg.mask == T44_MH ? T4_MH : e->cfg.mask == T44_MR ? T4_MR : T4_MMR;
        if (t4_enc_init(&e->u.t4, t, e->cfg.width, 4, 0)) e->err = T44_EARG;
    }
    return e->err;
}

static int mask_row(t44_enc_t *e, const uint8_t *row)
{
    if (e->cfg.mask == T44_JBIG) jbig_enc_row(&e->u.jbig, row);
    else mask_coded(e, t4_enc_row(&e->u.t4, row, e->work + e->coded, e->size - e->coded));
    if (e->err || --e->left) return e->err;
    if (e->cfg.mask == T44_JBIG) jbig_enc_end(&e->u.jbig);
    else mask_coded(e, t4_enc_end(&e->u.t4, e->work + e->coded, e->size - e->coded));
    if (e->err) return e->err;
    head_out(e);
    e->put(e->user, e->work, e->coded);
    return e->err = layer_begin(e);
}

int t44_enc_row(t44_enc_t *e, const uint8_t *row)
{
    int r, jpeg;
    if (e->err) return e->err;
    if (!row || !e->now) return T44_EARG;
    if (e->now == T44_MASK) return mask_row(e, row);
    jpeg = e->image[e->now == T44_FORE].jpeg != NULL;
    r = jpeg ? jpeg_enc_row(&e->u.jpeg, row) : t43_enc_row(&e->u.t43, row);
    if (r) return r;                    /* an index past the palette: the row may come again */
    if (--e->left) return 0;
    r = jpeg ? jpeg_enc_end(&e->u.jpeg) : t43_enc_end(&e->u.t43);
    return e->err = r ? r : layer_begin(e);
}

int t44_enc_end(t44_enc_t *e)
{
    static const uint8_t eop[4] = { 0xff, M_EOI, 0xff, M_EOI };
    if (e->err) return e->err;
    if (e->now || e->stripes != 1) return T44_EARG;
    e->stripes = -1;                    /* no more of them */
    e->put(e->user, eop, 4);
    return 0;
}

/* ---- to receive ---- */

enum {
    ST_FF, ST_CODE,                     /* a marker is due: its X'FF', its second octet */
    ST_LEN, ST_ID, ST_LARGE, ST_SEG,    /* a segment's length, name, Optional length, parameters */
    ST_MASK,
    ST_LAYER_FF, ST_LAYER_CODE, ST_LAYER,               /* an image layer's first marker; the layer */
    ST_DONE, ST_ERR
};
/* how far the page's header is */
enum { HEAD_SOI, HEAD_SOP, HEAD_TN, HEAD_OVER, HEAD_EOP };

static int fail(t44_dec_t *d, int err)
{
    d->state = ST_ERR;
    d->err = err;
    return err;
}

/* the start of the next coder's work */
static size_t aligned(size_t n) { return (n + 15) & ~(size_t)15; }

/* One layer over what is in the row already, where the mask has a 1, or
 * everywhere. src: its row here, NULL if it has none */
static void paint(const t44_dec_t *d, const t44_part *l, const uint8_t *src, const uint8_t *base, const uint8_t *mask)
{
    uint8_t *out = d->work;
    uint32_t x, k = 0, left = src ? l->w : 0, w = (uint32_t)d->info.width;
    for (x = 0; x < w; x++, out += 3) {
        const uint8_t *c = base;
        int grey = 0;
        if (left && x >= l->x) {
            c = src;
            grey = l->octets == 1;
            if (++k == l->f) { k = 0; left--; src += l->octets; }
        }
        if (mask && !(mask[x >> 3] >> (7 - (x & 7)) & 1)) continue;
        out[0] = c[0];
        out[1] = c[grey ? 0 : 1];
        out[2] = c[grey ? 0 : 2];
    }
}

/* the stripe's next row. live: the row there of the layer that comes last */
static void line_out(t44_dec_t *d, const uint8_t *live)
{
    const t44_part *b = &d->part[0], *f = &d->part[1];
    const uint8_t *mask = NULL, *src = d->now == T44_BACK ? live : NULL;
    if (d->layers & T44_MASK) mask = d->mask + (d->mask_rows ? (size_t)d->y : 0) * (size_t)((d->info.width + 7) / 8);
    if (d->back && d->y >= b->y && (d->y - b->y) / b->f < b->rows)
        src = d->back + (size_t)((d->y - b->y) / b->f) * b->w * (size_t)b->octets;
    if (mask || !(d->layers & T44_FORE)) paint(d, b, src, d->base[0], NULL);
    if (mask || d->layers & T44_FORE) paint(d, f, d->now == T44_FORE ? live : NULL, d->base[1], mask);
    d->y++;
    d->rows++;
    if (d->row) d->row(d->user, d->work);
}

static void lines_to(t44_dec_t *d, uint32_t y) { while (d->y < y) line_out(d, NULL); }

/* a row of an image layer */
static void layer_row(void *user, const uint8_t *row)
{
    t44_dec_t *d = (t44_dec_t *)user;
    t44_part *l = &d->part[d->now == T44_FORE];
    size_t n;
    uint32_t k;
    if (d->fault) return;
    if (!l->rows) {                     /* the first one: how does it lie in the stripe? */
        const t43_info *i43 = &d->u.t43.info;
        const jpeg_info *ij = &d->u.jpeg.info;
        int res = d->t43 ? i43->res : ij->res;
        l->w = (uint32_t)(d->t43 ? i43->width : ij->width);
        l->octets = (d->t43 ? i43->type != T43_GREY : ij->colour) ? 3 : 1;
        if (res && d->info.res % res) { d->fault = T44_EDATA; return; }
        l->f = res ? (uint32_t)(d->info.res / res) : 1;
        if (l->w - 1 > ((uint32_t)d->info.width - 1 - l->x) / l->f) { d->fault = T44_EDATA; return; }
        if (d->now == T44_BACK && d->layers & T44_FORE) {
            /* it has to wait for the foreground, behind what its coder uses */
            n = d->t43 ? (size_t)(d->u.t43.buf - d->work) + d->u.t43.octets * d->u.t43.cap * (size_t)i43->planes
                       : (size_t)(d->u.jpeg.rowbuf - d->work) + (size_t)l->w * (size_t)l->octets;
            d->back = d->work + n;
        }
    }
    if (l->rows > (d->height - 1 - l->y) / l->f) { d->fault = T44_EDATA; return; }
    if (d->back && d->now == T44_BACK) {
        size_t at = (size_t)(d->back - d->work);
        n = (size_t)l->w * (size_t)l->octets;
        if (n * l->rows > d->size - at || n > d->size - at - n * l->rows) { d->fault = T44_ENOMEM; return; }
        memcpy(d->back + n * l->rows, row, n);
        l->rows++;
        return;
    }
    lines_to(d, l->y + l->rows * l->f);
    l->rows++;
    for (k = 0; k < l->f && d->y < d->height; k++) line_out(d, row);
}

/* a row of the mask */
static void mask_in(t44_dec_t *d, const uint8_t *row)
{
    size_t n = (size_t)(d->info.width + 7) / 8;
    if (d->fault) return;
    if (d->y >= d->height || d->mask_rows >= d->height) { d->fault = T44_EDATA; return; }
    if (d->layers == T44_MASK) {        /* nothing else comes */
        memcpy(d->mask, row, n);
        line_out(d, NULL);
        return;
    }
    memcpy(d->mask + n * d->mask_rows, row, n);
    d->mask_rows++;
}
static void mask_t4(void *user, const uint8_t *row, int bad)
{
    t44_dec_t *d = (t44_dec_t *)user;
    if (bad && !d->fault) d->fault = T44_EDATA;
    mask_in(d, row);
}
static void mask_jbig(void *user, const uint8_t *row)
{
    t44_dec_t *d = (t44_dec_t *)user;
    if (jbig_dec_info(&d->u.jbig)->width != d->info.width && !d->fault) d->fault = T44_EDATA;
    mask_in(d, row);
}

static int mask_begin(t44_dec_t *d)
{
    int c = d->info.mask;
    d->now = T44_MASK;
    d->state = ST_MASK;
    if (c == T44_JBIG) return jbig_dec_init(&d->u.jbig, (long)d->height, mask_jbig, d) ? T44_EDATA : 0;
    return t4_dec_init(&d->u.t4, c == T44_MH ? T4_MH : c == T44_MR ? T4_MR : T4_MMR, d->info.width, mask_t4, d) ? T44_EDATA : 0;
}

/* the next image layer, or the stripe is over */
static int layer_next(t44_dec_t *d)
{
    int image = d->now == T44_BACK || d->now == T44_FORE;
    if (!image && d->layers & T44_BACK) {
        d->now = T44_BACK;
    } else if (d->now != T44_FORE && d->layers & T44_FORE) {
        d->now = T44_FORE;
    } else {
        lines_to(d, d->height);
        d->state = ST_FF;
        return 0;
    }
    d->state = ST_LAYER_FF;
    return 0;
}

static int mask_end(t44_dec_t *d)
{
    int r = 0;
    if (d->info.mask == T44_JBIG) r = from_jbig(jbig_dec_end(&d->u.jbig));
    else {
        const t4_dec_t *t = &d->u.t4;
        /* what follows a broken RTC is damage here, though it is no row */
        if (d->info.mask != T44_MMR && !t->ended && t->eols > 1 && (t->have || t->acc) && !d->fault) d->fault = T44_EDATA;
        t4_dec_end(&d->u.t4);
    }
    if (d->fault) return d->fault;
    if (r) return r;
    if ((d->layers == T44_MASK ? d->y : d->mask_rows) != d->height) return T44_EDATA;
    return layer_next(d);
}

static int mask_data(t44_dec_t *d, const uint8_t *data, size_t n)
{
    int r = 0;
    d->left -= (uint32_t)n;
    if (d->info.mask == T44_JBIG) {
        /* one by one up to the width: two octets more can be all the rows */
        for (; n && !jbig_dec_info(&d->u.jbig)->width && !r; n--) r = from_jbig(jbig_dec_data(&d->u.jbig, data++, 1));
        if (!r && n && jbig_dec_info(&d->u.jbig)->width != d->info.width) return T44_EDATA;
        if (!r) r = from_jbig(jbig_dec_data(&d->u.jbig, data, n));
    } else {
        while (n && !d->fault) {
            uint8_t o[64];
            size_t i, k = n < sizeof o ? n : sizeof o;
            for (i = 0; i < k; i++) o[i] = flip(data[i]);
            t4_dec_bits(&d->u.t4, o, k);
            data += k;
            n -= k;
        }
    }
    if (d->fault) return d->fault;
    return r ? r : d->left ? 0 : mask_end(d);
}

static int layer_data(t44_dec_t *d, const uint8_t *data, size_t n)
{
    int r = d->t43 ? t43_dec_data(&d->u.t43, data, n) : jpeg_dec_data(&d->u.jpeg, data, n);
    if (d->fault) return d->fault;
    if (r <= 0) return r;               /* (same_errors) */
    if (d->back && d->now == T44_BACK) {                /* its coder's work is free again */
        size_t all = (size_t)d->part[0].w * (size_t)d->part[0].octets * d->part[0].rows;
        memmove(d->work + d->used, d->back, all);
        d->back = d->work + d->used;
        d->used = aligned(d->used + all);
        if (d->used > d->size) return T44_ENOMEM;
    }
    return layer_next(d);
}

/* an image layer's second octet: whose is it? */
static int layer_begin_in(t44_dec_t *d, int v)
{
    static const uint8_t ff = 0xff;
    uint8_t o = (uint8_t)v;
    int ycc = d->info.image & YCC, r;
    size_t room = d->size - d->used;
    void *work = d->work + d->used;
    if (v != M_SOI && v != M_T43) return T44_EDATA;
    d->t43 = v == M_T43;
    /* only what the page's header has */
    if (!(d->info.image & (d->t43 ? ycc ? 0x10 : 0x02 : ycc ? 0x08 : 0x01))) return T44_EDATA;
    if (d->t43 && ycc) return T44_EUNSUP;
    d->state = ST_LAYER;
    if (d->t43) r = t43_dec_init(&d->u.t43, T43_SRGB, (long)(d->height - d->part[d->now == T44_FORE].y), work, room, layer_row, d);
    else r = jpeg_dec_init(&d->u.jpeg, ycc ? JPEG_YCC : JPEG_LAB, work, room, layer_row, d);
    if (r) return T44_EDATA;
    r = layer_data(d, &ff, 1);
    return r ? r : layer_data(d, &o, 1);
}

/* ---- the segments ---- */

/* 9.2.1 */
static int page_segment(t44_dec_t *d)
{
    const uint8_t *s = d->seg;
    int i = 2, k, n = d->pos, coder[2];
    uint32_t w;
    if (n < 2) return T44_EDATA;
    d->info.version = s[0];
    if (s[1] != 1) return s[1] ? T44_EUNSUP : T44_EDATA;
    for (k = 0; k < 2; k++) {           /* one octet or more; none of the later ones is known */
        if (i >= n) return T44_EDATA;
        coder[k] = s[i] & 0x7f;
        while (s[i++] & 0x80) {
            if (i >= n) return T44_EDATA;
            if (s[i] & 0x7f) return T44_EUNSUP;
        }
    }
    if (i + 6 > n) return T44_EDATA;
    if (coder[0] && !one_bit(coder[0])) return T44_EDATA;
    if (coder[0] > T44_JBIG) return T44_EUNSUP;
    if (coder[1] & 0x64) return T44_EUNSUP;             /* T.45, or not known */
    if (coder[1] & LAB && coder[1] & YCC) return T44_EDATA;
    d->info.mask = coder[0];
    d->info.image = coder[1];
    d->info.res = s[i] << 8 | s[i+1];
    w = be32(s + i + 2);
    if (!w || !d->info.res) return T44_EDATA;
    if (w > T4_MAX_WIDTH) return T44_EUNSUP;
    if (d->size < 3 * (size_t)w) return T44_ENOMEM;
    d->info.width = (int)w;
    d->info.mode = s[1];
    d->head = HEAD_TN;
    return 0;
}

/* a base colour, for which there is a gamut of its own */
static void base_colour(const t44_dec_t *d, const uint8_t *s, uint8_t *rgb)
{
    int i, n[3];
    for (i = 0; i < 3; i++) {
        n[i] = s[i];
        if (d->info.image & YCC) {      /* 9.2.2.3's, to sYCC's own */
            int32_t v = ((int32_t)s[i] - d->gamut_ycc[2*i]) * d->gamut_ycc[2*i+1];
            v = ycc_gamut[2*i] + (v + (v < 0 ? -500 : 500)) / 1000;
            n[i] = v < 0 ? 0 : v > 255 ? 255 : (int)v;
        }
    }
    jpeg_col_out(&d->col, n, rgb);
}

/* 9.3 */
static int stripe_segment(t44_dec_t *d)
{
    const uint8_t *s = d->seg;
    size_t need = 0, line = (size_t)(d->info.width + 7) / 8;
    int i, r, images = s[0] & (T44_BACK | T44_FORE);
    if (d->pos < 1) return T44_EDATA;
    if (s[0] & ~(T44_BACK | T44_MASK | T44_FORE)) return T44_EUNSUP;
    if (d->pos < SOST_OCTETS) return T44_EDATA;
    if (!d->col_ok) {
        r = jpeg_col_init(&d->col, d->info.image & YCC ? JPEG_YCC : JPEG_LAB, 1, 8, d->gamut_lab, d->illum, 1);
        if (r) return r;
        d->col_ok = 1;
    }
    d->layers = s[0];
    base_colour(d, s + 1, d->base[0]);
    base_colour(d, s + 4, d->base[1]);
    d->height = be32(s + 23);
    d->left = be32(s + 27);
    d->y = d->mask_rows = 0;
    d->back = NULL;
    d->now = 0;
    if (!d->height || d->height > (uint32_t)(d->max_rows - d->rows)) return T44_EDATA;
    if (images == (T44_BACK | T44_FORE) && !(d->layers & T44_MASK)) return T44_EDATA;
    if (!(d->layers & T44_MASK) != !d->left || (d->left && !d->info.mask)) return T44_EDATA;
    memset(d->part, 0, sizeof d->part);
    for (i = 0; i < 2; i++) {
        t44_part *l = &d->part[i];
        if (!(d->layers & (i ? T44_FORE : T44_BACK))) continue;
        l->x = be32(s + 7 + 8 * i);
        l->y = be32(s + 11 + 8 * i);
        if (l->x >= (uint32_t)d->info.width || l->y >= d->height) return T44_EDATA;
    }
    d->used = 3 * (size_t)d->info.width;
    if (d->layers & T44_MASK) need = images ? d->height : 1;
    if (need > (d->size - d->used) / line) return T44_ENOMEM;
    d->mask = d->work + d->used;
    d->used = aligned(d->used + need * line);
    if (d->used > d->size) return T44_ENOMEM;
    d->info.stripes++;
    return d->left ? mask_begin(d) : layer_next(d);
}

static int segment_end(t44_dec_t *d)
{
    int i;
    d->state = ST_FF;
    if (d->id == SOP) return page_segment(d);
    if (d->id == SOST) return stripe_segment(d);
    if (d->info.stripes) return 0;      /* 9.2.2: the others stand before the stripes */
    if (d->id == OMS_LAB || d->id == OMS_YCC) {
        int16_t *g = d->id == OMS_LAB ? d->gamut_lab : d->gamut_ycc;
        if (d->pos < 12) return T44_EDATA;
        for (i = 0; i < 6; i++) {
            int v = d->seg[2*i] << 8 | d->seg[2*i+1];
            g[i] = (int16_t)(v > 32767 ? v - 65536 : v);
        }
    } else if (d->id == OMS_ILLUM) {
        if (d->pos < 4) return T44_EDATA;
        memcpy(d->illum, d->seg, 4);
    }
    return 0;
}

/* length, name and Optional length are here */
static int segment_begin(t44_dec_t *d)
{
    uint32_t own = d->large ? 10 : 6;
    if (d->left < own) return T44_EDATA;
    d->left -= own;
    d->pos = 0;
    memset(d->seg, 0, sizeof d->seg);
    d->state = ST_SEG;
    return d->left ? 0 : segment_end(d);
}

static int name_ok(const t44_dec_t *d)
{
    if (memcmp(d->seg, "MRC", 3)) return T44_EDATA;
    if (d->head == HEAD_SOP) return d->id == SOP ? 0 : T44_EDATA;
    if (d->id == SOP) return T44_EDATA;
    /* 2 to 8 and 255 would change what follows: other modes */
    return d->id == SOST || (d->id >= OMS_YCC && d->id <= OMS_LAST) ? 0 : T44_EUNSUP;
}

static int marker(t44_dec_t *d, int m)
{
    d->state = ST_FF;
    switch (d->head) {
    case HEAD_SOI:
        d->head = HEAD_SOP;
        return m == M_SOI ? 0 : T44_EDATA;
    case HEAD_TN:
        d->head = HEAD_OVER;
        return m == M_EOI ? 0 : T44_EDATA;
    case HEAD_EOP:
        d->state = ST_DONE;
        return m == M_EOI ? 0 : T44_EDATA;
    default:
        if (m == M_EOI && d->info.stripes) { d->head = HEAD_EOP; return 0; }
        if (m != M_APP13) return T44_EDATA;
        d->state = ST_LEN;
        d->left = 0;
        d->pos = 0;
        return 0;
    }
}

size_t t44_dec_work(int width, long stripe, size_t coder)
{
    size_t row, most = (size_t)-1 / 4;
    if (width < 1 || width > T4_MAX_WIDTH || stripe < 1 || stripe > 0x7fffffff || coder > most) return 0;
    row = (size_t)(width + 7) / 8 + 3 * (size_t)width;
    if ((size_t)stripe > most / row) return 0;
    return 3 * (size_t)width + row * (size_t)stripe + 32 + coder;
}

int t44_dec_init(t44_dec_t *d, long max_rows, void *work, size_t size, t44_row_fn row, void *user)
{
    if (!d || !work || max_rows < 0 || max_rows > 0x7fffffff) return T44_EARG;
    memset(d, 0, sizeof *d);
    d->max_rows = max_rows ? max_rows : 65535;
    d->work = (uint8_t *)work;
    d->size = size;
    d->row = row;
    d->user = user;
    memcpy(d->gamut_lab, lab_gamut, sizeof lab_gamut);
    memcpy(d->gamut_ycc, ycc_gamut, sizeof ycc_gamut);
    memcpy(d->illum, d50, 4);
    return 0;
}

int t44_dec_data(t44_dec_t *d, const uint8_t *data, size_t octets)
{
    while (octets && d->state < ST_DONE) {
        size_t n = 1;
        int r = 0, v = *data, last;
        switch (d->state) {
        case ST_FF:
            if (v != 0xff) r = T44_EDATA;
            d->state = ST_CODE;
            break;
        case ST_CODE:
            if (v != 0xff) r = marker(d, v);            /* X'FF's may stand before it (9.1) */
            break;
        case ST_LEN:
            d->left = d->left << 8 | (uint32_t)v;
            if (++d->pos < 2) break;
            d->large = !d->left;
            if (d->left && d->left < 6) r = T44_EDATA;  /* reserved */
            d->pos = 0;
            d->state = ST_ID;
            break;
        case ST_ID:
            d->seg[d->pos] = (uint8_t)v;
            if (++d->pos < 4) break;
            d->id = v;
            r = name_ok(d);
            d->pos = 0;
            if (d->large) d->state = ST_LARGE; else if (!r) r = segment_begin(d);
            break;
        case ST_LARGE:
            d->left = d->left << 8 | (uint32_t)v;
            if (++d->pos == 4) r = segment_begin(d);
            break;
        case ST_SEG:
            if (d->pos < (int)sizeof d->seg) d->seg[d->pos++] = (uint8_t)v;
            if (!--d->left) r = segment_end(d);
            break;
        case ST_MASK:
            n = octets < d->left ? octets : d->left;
            r = mask_data(d, data, n);
            break;
        case ST_LAYER_FF:
            if (v != 0xff) r = T44_EDATA;
            d->state = ST_LAYER_CODE;
            break;
        case ST_LAYER_CODE:
            r = layer_begin_in(d, v);
            break;
        default:
            /* The layer's coder knows where it ends, but does not say how
             * much it took: no more than up to the next octet that could
             * be the last */
            last = d->t43 ? M_T43_END : M_EOI;
            n = 0;
            while (n < octets && data[n] != last) n++;
            if (n < octets) n++;
            r = layer_data(d, data, n);
        }
        if (r) return fail(d, r);
        data += n;
        octets -= n;
    }
    return d->state == ST_ERR ? d->err : d->state == ST_DONE;
}

int t44_dec_end(const t44_dec_t *d)
{
    return d->state == ST_DONE ? 0 : d->state == ST_ERR ? d->err : T44_ETRUNC;
}

const t44_info *t44_dec_info(const t44_dec_t *d) { return &d->info; }
long t44_dec_rows(const t44_dec_t *d) { return d->rows; }
