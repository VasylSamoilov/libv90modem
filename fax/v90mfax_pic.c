/* The page coders of the public API (include/v90mfax.h): MH, MR and MMR
 * (t4.h), and the pictures: JBIG, JPEG, T.43 and T.44 (jbig.h, jpeg.h, t43.h,
 * t44_page.h). Nothing here knows of a call (v90mfax.c). */
#include <stdlib.h>
#include <string.h>
#pragma GCC visibility push(default)
#include "../include/v90mfax.h"
#pragma GCC visibility pop
#include "t4.h"
#include "jbig.h"
#include "jpeg.h"
#include "t43.h"
#include "t44_page.h"

/* ---- the page coder ---- */

struct v90mfax_enc { t4_enc_t e; };
struct v90mfax_dec { t4_dec_t d; };

v90mfax_enc_t *v90mfax_enc_create(int coding, int width, int yres)
{
    v90mfax_enc_t *e = malloc(sizeof *e);
    if (v90mfax_enc_init(e, coding, width, yres)) { free(e); return NULL; }
    return e;
}
size_t v90mfax_enc_size(void) { return sizeof(v90mfax_enc_t); }
int v90mfax_enc_init(v90mfax_enc_t *e, int coding, int width, int yres)
{
    if (!e || coding < V90MFAX_MH || coding > V90MFAX_MMR) return V90MFAX_EINVAL;
    /* T.4 4.2.2: K is 2 at the standard resolution, 4 at the fine one */
    return t4_enc_init(&e->e, (t4_coding)coding, width, yres > 5000 ? 4 : 2, 0) ? V90MFAX_EINVAL : V90MFAX_OK;
}
void v90mfax_enc_destroy(v90mfax_enc_t *e) { free(e); }
int v90mfax_enc_row(v90mfax_enc_t *e, const uint8_t *row, uint8_t *out, size_t room)
{
    int n;
    if (!e || !row || !out) return V90MFAX_EINVAL;
    n = t4_enc_row(&e->e, row, out, room);
    return n < 0 ? V90MFAX_ENOMEM : n;
}
int v90mfax_enc_end(v90mfax_enc_t *e, uint8_t *out, size_t room)
{
    int n;
    if (!e || !out) return V90MFAX_EINVAL;
    n = t4_enc_end(&e->e, out, room);
    return n < 0 ? V90MFAX_ENOMEM : n;
}

v90mfax_dec_t *v90mfax_dec_create(int coding, int width, v90mfax_row_fn row, void *user)
{
    v90mfax_dec_t *d = malloc(sizeof *d);
    if (v90mfax_dec_init(d, coding, width, row, user)) { free(d); return NULL; }
    return d;
}
size_t v90mfax_dec_size(void) { return sizeof(v90mfax_dec_t); }
int v90mfax_dec_init(v90mfax_dec_t *d, int coding, int width, v90mfax_row_fn row, void *user)
{
    if (!d || coding < V90MFAX_MH || coding > V90MFAX_MMR) return V90MFAX_EINVAL;
    return t4_dec_init(&d->d, (t4_coding)coding, width, row, user) ? V90MFAX_EINVAL : V90MFAX_OK;
}
void v90mfax_dec_destroy(v90mfax_dec_t *d) { free(d); }
int v90mfax_dec_write(v90mfax_dec_t *d, const uint8_t *data, size_t octets)
{
    if (!d || (octets && !data)) return V90MFAX_EINVAL;
    return t4_dec_bits(&d->d, data, octets);
}
long v90mfax_dec_end(v90mfax_dec_t *d, long *bad)
{
    long rows;
    if (!d) return V90MFAX_EINVAL;
    rows = t4_dec_end(&d->d);
    if (bad) *bad = t4_dec_bad(&d->d);
    return rows;
}

/* ---- the other pages ---- */

/* the struct, then the coder's, then its work, all aligned as malloc's is */
#define ROUND(n) (((n) + 15) / 16 * 16)

/* dots an inch of the resolutions of grey and colour; 0: none of them */
static int page_dpi(const v90mfax_page *p)
{
    const int x = p->xres, y = p->yres;
    return x == 3937 && y == 3937 ? 100 : (x == 7874 && y == 7874) || (x == 8031 && y == 7700) ? 200
         : x == 11811 && y == 11811 ? 300 : (x == 15748 && y == 15748) || (x == 16063 && y == 15400) ? 400 : 0;
}
static int pic_ok(const v90mfax_page *p)
{
    return p && p->coding >= V90MFAX_JBIG && p->coding <= V90MFAX_T44 && p->width >= 1 && p->width <= V90MFAX_MAX_WIDTH;
}
static void *pic_alloc(size_t own, size_t coder, size_t work)
{
    own = ROUND(own) + ROUND(coder);
    return work > (size_t)-1 - own ? NULL : malloc(own + work);
}

struct v90mfax_pic_enc {
    int  coding;
    long rows, y;
    int  onebit, width;
    union { void *any; jbig_enc_t *jbig; jpeg_enc_t *jpeg; t43_enc_t *t43; t44p_t *t44; } u;
    uint8_t *line;                      /* onebit: a row for the coder */
};

v90mfax_pic_enc_t *v90mfax_pic_enc_create(const v90mfax_page *p, long rows, int quality, v90mfax_put_fn put, void *user)
{
    v90mfax_pic_enc_t *e;
    jbig_cfg b;
    jpeg_cfg j;
    t43_cfg t;
    t44p_cfg m;
    size_t coder, work = 0;
    uint8_t *w;
    int kind, bits, dpi, onebit = 0, r;
    if (!pic_ok(p) || !put || rows < 0 || rows > 0x7fffffff) return NULL;
    kind = p->reserved[V90MFAX_PAGE_KIND];
    bits = kind & V90MFAX_K_12BIT ? 12 : 8;
    dpi = page_dpi(p);
    if (kind & (p->coding == V90MFAX_JBIG ? V90MFAX_K_L0 : V90MFAX_K_ILLUM | V90MFAX_K_GAMUT)) return NULL;
    if (p->coding != V90MFAX_JBIG && !dpi) return NULL;
    switch (p->coding) {
    case V90MFAX_JBIG:
        memset(&b, 0, sizeof b);
        b.width = p->width; b.height = rows;
        b.tp = 1;
        b.mx = 32;                      /* dithered pictures repeat within that */
        coder = sizeof(jbig_enc_t);
        break;
    case V90MFAX_JPEG:
        memset(&j, 0, sizeof j);
        if (rows > 65535) return NULL;
        j.space = JPEG_LAB;
        j.width = p->width; j.height = (int)rows;
        j.res = dpi;
        j.colour = (kind & V90MFAX_K_COLOUR) != 0;
        j.bits = bits;
        j.subsample = j.colour && !(kind & V90MFAX_K_FULL);
        j.quality = quality;
        coder = sizeof(jpeg_enc_t);
        if (!(work = jpeg_enc_work(&j))) return NULL;
        break;
    case V90MFAX_T43:
        memset(&t, 0, sizeof t);
        onebit = (kind & V90MFAX_K_COLOUR) && (kind & V90MFAX_K_ONEBIT);
        t.space = onebit ? T43_RAW : T43_SRGB;
        t.type = onebit ? T43_RGB1 : kind & V90MFAX_K_COLOUR ? T43_LAB : T43_GREY;
        t.width = p->width; t.height = rows;
        t.res = dpi;
        t.bits[0] = t.bits[1] = t.bits[2] = onebit ? 0 : bits;
        t.tp = 1;
        t.plane_interleave = (kind & V90MFAX_K_PLANES) != 0;
        coder = sizeof(t43_enc_t);
        if (!(work = t43_enc_work(&t))) return NULL;
        break;
    default:
        memset(&m, 0, sizeof m);
        m.width = p->width; m.res = dpi;
        m.factor = (kind & V90MFAX_K_LOW200) && dpi == 400 ? 2 : (kind & V90MFAX_K_LOW100) ? dpi / 100 : 1;
        m.mask = kind & V90MFAX_K_JBIG ? T44_JBIG : kind & V90MFAX_K_MMR ? T44_MMR : kind & V90MFAX_K_MR ? T44_MR : T44_MH;
        m.t43 = (kind & V90MFAX_K_T43) != 0;
        m.bits = bits;
        m.subsample = !(kind & V90MFAX_K_FULL);
        m.quality = quality;
        coder = sizeof(t44p_t);
        if (!(work = t44p_work(&m))) return NULL;
    }
    if (!(e = pic_alloc(sizeof *e, coder, ROUND(work) + (onebit ? (size_t)p->width : 0)))) return NULL;
    e->coding = p->coding;
    e->rows = rows;
    e->y = 0;
    e->onebit = onebit; e->width = p->width;
    e->u.any = (uint8_t *)e + ROUND(sizeof *e);
    w = (uint8_t *)e->u.any + ROUND(coder);
    e->line = w + ROUND(work);
    switch (p->coding) {
    case V90MFAX_JBIG: r = jbig_enc_init(e->u.jbig, &b, put, user); break;
    case V90MFAX_JPEG: r = jpeg_enc_init(e->u.jpeg, &j, w, work, put, user); break;
    case V90MFAX_T43:  r = t43_enc_init(e->u.t43, &t, w, work, put, user); break;
    default:           r = t44p_init(e->u.t44, &m, w, work, put, user);
    }
    if (r) { free(e); return NULL; }
    return e;
}
void v90mfax_pic_enc_destroy(v90mfax_pic_enc_t *e) { free(e); }
int v90mfax_pic_enc_row(v90mfax_pic_enc_t *e, const uint8_t *row)
{
    int r, x;
    if (!e || !row || (e->rows && e->y >= e->rows)) return V90MFAX_EINVAL;
    if (e->onebit) {
        for (x = 0; x < e->width; x++) e->line[x] = (uint8_t)((row[3*x] >> 7) << 2 | (row[3*x+1] >> 7) << 1 | row[3*x+2] >> 7);
        row = e->line;
    }
    switch (e->coding) {
    case V90MFAX_JBIG: r = jbig_enc_row(e->u.jbig, row); break;
    case V90MFAX_JPEG: r = jpeg_enc_row(e->u.jpeg, row); break;
    case V90MFAX_T43:  r = t43_enc_row(e->u.t43, row); break;
    default:           r = t44p_row(e->u.t44, row);
    }
    if (r) return V90MFAX_EINVAL;
    e->y++;
    return V90MFAX_OK;
}
int v90mfax_pic_enc_end(v90mfax_pic_enc_t *e)
{
    int r;
    if (!e || (e->rows && e->y != e->rows)) return V90MFAX_EINVAL;
    switch (e->coding) {
    case V90MFAX_JBIG: r = jbig_enc_end(e->u.jbig); break;
    case V90MFAX_JPEG: r = jpeg_enc_end(e->u.jpeg); break;
    case V90MFAX_T43:  r = t43_enc_end(e->u.t43); break;
    default:           r = t44p_end(e->u.t44);
    }
    return r ? V90MFAX_EINVAL : V90MFAX_OK;
}

struct v90mfax_pic_dec {
    int  coding, width, colour;
    int  err;                           /* it is not the page it was said to be, or too long */
    long max_rows, rows;
    v90mfax_row_fn row;
    void *user;
    union { void *any; jbig_dec_t *jbig; jpeg_dec_t *jpeg; t43_dec_t *t43; t44_dec_t *t44; } u;
};

/* The program has room for the page it was told of: another is stopped here,
 * before its first row */
static int pic_same(const v90mfax_pic_dec_t *d)
{
    switch (d->coding) {
    case V90MFAX_JBIG: return jbig_dec_info(d->u.jbig)->width == d->width;
    case V90MFAX_JPEG: return jpeg_dec_info(d->u.jpeg)->width == d->width && !jpeg_dec_info(d->u.jpeg)->colour == !d->colour;
    case V90MFAX_T43:  return t43_dec_info(d->u.t43)->width == d->width && (t43_dec_info(d->u.t43)->type == T43_GREY) == !d->colour;
    default:           return t44_dec_info(d->u.t44)->width == d->width;
    }
}
/* its header was read as far as the width and, but for T.44's, the colour */
static int pic_known(const v90mfax_pic_dec_t *d)
{
    switch (d->coding) {
    case V90MFAX_JBIG: return jbig_dec_info(d->u.jbig)->width > 0;
    case V90MFAX_JPEG: return jpeg_dec_info(d->u.jpeg)->width > 0;
    case V90MFAX_T43:  return t43_dec_info(d->u.t43)->width > 0;
    default:           return t44_dec_info(d->u.t44)->width > 0;
    }
}
static void pic_row(void *user, const uint8_t *row)
{
    v90mfax_pic_dec_t *d = user;
    if (d->rows >= d->max_rows || !pic_same(d)) d->err = 1;
    if (d->err) return;
    d->rows++;
    if (d->row) d->row(d->user, row, 0);
}

/* What T.43 may need by the kind: 12 bits are also palettes of 2^16 colours,
 * 8 bits those of 2^12 (T.4 G.1, G.2). stripe: the most rows if it is not
 * made of T.4's stripes of 128 */
static size_t t43_work(int width, int kind, long stripe)
{
    const int colour = kind & V90MFAX_K_COLOUR, deep = kind & V90MFAX_K_12BIT;
    return t43_dec_work(width, kind & V90MFAX_K_PLANES ? stripe : 128, (colour ? 3 : 1) * (deep ? 12 : 8),
                        !colour ? 0 : deep ? 65536L * 6 : 4096L * 3);
}
static size_t t44_work(int width, int kind, long max_rows)
{
    const long stripe = kind & V90MFAX_K_LONG ? max_rows : 256;
    size_t coder = jpeg_dec_work(width, kind & V90MFAX_K_12BIT ? 12 : 8), n;
    if (kind & V90MFAX_K_T43) {
        if (!(n = t43_work(width, kind | V90MFAX_K_COLOUR, stripe))) return 0;
        if (n > coder) coder = n;
    }
    return t44_dec_work(width, stripe, coder);
}

v90mfax_pic_dec_t *v90mfax_pic_dec_create(const v90mfax_page *p, long max_rows, v90mfax_row_fn row, void *user)
{
    v90mfax_pic_dec_t *d;
    size_t coder, work;
    uint8_t *w;
    int kind, r;
    if (!pic_ok(p) || max_rows < 1 || max_rows > 0x7fffffff) return NULL;
    kind = p->reserved[V90MFAX_PAGE_KIND];
    switch (p->coding) {
    case V90MFAX_JBIG: coder = sizeof(jbig_dec_t); work = 0; break;
    case V90MFAX_JPEG: coder = sizeof(jpeg_dec_t); work = jpeg_dec_work(p->width, kind & V90MFAX_K_12BIT ? 12 : 8); break;
    case V90MFAX_T43:  coder = sizeof(t43_dec_t); work = t43_work(p->width, kind, max_rows); break;
    default:           coder = sizeof(t44_dec_t); work = t44_work(p->width, kind, max_rows);
    }
    if ((!work && p->coding != V90MFAX_JBIG) || !(d = pic_alloc(sizeof *d, coder, work))) return NULL;
    d->coding = p->coding;
    d->width = p->width;
    d->colour = (kind & V90MFAX_K_COLOUR) != 0;
    d->err = 0;
    d->max_rows = max_rows;
    d->rows = 0;
    d->row = row; d->user = user;
    d->u.any = (uint8_t *)d + ROUND(sizeof *d);
    w = (uint8_t *)d->u.any + ROUND(coder);
    switch (p->coding) {
    case V90MFAX_JBIG: r = jbig_dec_init(d->u.jbig, max_rows, pic_row, d); break;
    case V90MFAX_JPEG: r = jpeg_dec_init(d->u.jpeg, JPEG_LAB, w, work, pic_row, d); break;
    case V90MFAX_T43:  r = t43_dec_init(d->u.t43, T43_SRGB, max_rows, w, work, pic_row, d); break;
    default:           r = t44_dec_init(d->u.t44, max_rows, w, work, pic_row, d);
    }
    if (r) { free(d); return NULL; }
    return d;
}
void v90mfax_pic_dec_destroy(v90mfax_pic_dec_t *d) { free(d); }
int v90mfax_pic_dec_write(v90mfax_pic_dec_t *d, const uint8_t *data, size_t octets)
{
    int r = 0;
    if (!d || (octets && !data)) return V90MFAX_EINVAL;
    /* In small pieces, so that a page already refused costs no more time, and
     * one by one up to its width: in JBIG two octets more can be all its rows */
    do {
        size_t n = !octets ? 0 : !pic_known(d) ? 1 : octets > 256 ? 256 : octets;
        if (d->err) return V90MFAX_EDATA;
        switch (d->coding) {
        case V90MFAX_JBIG: r = jbig_dec_data(d->u.jbig, data, n); break;
        case V90MFAX_JPEG:
            r = jpeg_dec_data(d->u.jpeg, data, n);
            if (jpeg_dec_info(d->u.jpeg)->height > d->max_rows) d->err = 1;
            break;
        case V90MFAX_T43:  r = t43_dec_data(d->u.t43, data, n); break;
        default:           r = t44_dec_data(d->u.t44, data, n);
        }
        if (r < 0 || (pic_known(d) && !pic_same(d))) d->err = 1;
        if (n) data += n;
        octets -= n;
    } while (octets && !r);
    return d->err ? V90MFAX_EDATA : r;
}
int v90mfax_pic_dec_end(v90mfax_pic_dec_t *d, long *rows)
{
    int r = 1;
    if (!d) return V90MFAX_EINVAL;
    if (!d->err) switch (d->coding) {
    case V90MFAX_JBIG: r = jbig_dec_end(d->u.jbig); break;
    case V90MFAX_JPEG: r = jpeg_dec_end(d->u.jpeg); break;
    case V90MFAX_T43:  r = t43_dec_end(d->u.t43); break;
    default:           r = t44_dec_end(d->u.t44);
    }
    if (r) d->err = 1;                  /* and pic_row() may have set it */
    if (rows) *rows = d->rows;
    return d->err ? V90MFAX_EDATA : V90MFAX_OK;
}
