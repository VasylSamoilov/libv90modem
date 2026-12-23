/* See t44_page.h. */
#include <string.h>
#include "t44_page.h"

#define ROUND(n) (((n) + 15) / 16 * 16)

/* what a stripe of n rows is made of; jpeg, t43: the background's place */
static void parts(const t44p_cfg *c, int n, int back, t44_stripe *s, jpeg_cfg *jpeg, t43_cfg *t43)
{
    const int w = (c->width + c->factor - 1) / c->factor, h = (n + c->factor - 1) / c->factor;
    memset(s, 0, sizeof *s);
    s->layers = T44_MASK | (back ? T44_BACK : 0);
    s->height = n;
    if (!back) return;
    if (c->t43) {
        memset(t43, 0, sizeof *t43);
        t43->space = T43_SRGB; t43->type = T43_LAB;
        t43->width = w; t43->height = h; t43->res = c->res / c->factor;
        t43->bits[0] = t43->bits[1] = t43->bits[2] = c->bits;
        t43->tp = 1;
        s->image[0].t43 = t43;
    } else {
        memset(jpeg, 0, sizeof *jpeg);
        jpeg->space = JPEG_LAB; jpeg->colour = 1;
        jpeg->width = w; jpeg->height = h; jpeg->res = c->res / c->factor;
        jpeg->bits = c->bits; jpeg->subsample = c->subsample; jpeg->quality = c->quality;
        s->image[0].jpeg = jpeg;
    }
}

static void page_cfg(const t44p_cfg *c, t44_cfg *t)
{
    memset(t, 0, sizeof *t);
    t->mask = c->mask;
    t->image = c->t43 ? T44_T43_LAB : T44_JPEG_LAB;
    t->res = c->res;
    t->width = c->width;
}

static size_t coder_work(const t44p_cfg *c)
{
    t44_cfg t;
    t44_stripe s;
    jpeg_cfg jpeg;
    t43_cfg t43;
    if (!c || c->width < 1 || c->width > T4_MAX_WIDTH || c->factor < 1 || c->res < 1 || c->res % c->factor) return 0;
    page_cfg(c, &t);
    parts(c, T44P_ROWS, 1, &s, &jpeg, &t43);
    return ROUND(t44_enc_work(&t, &s));
}

size_t t44p_work(const t44p_cfg *c)
{
    size_t n = coder_work(c);
    return n ? n + (T44P_ROWS + 1) * 3 * (size_t)c->width : 0;
}

int t44p_init(t44p_t *e, const t44p_cfg *c, void *work, size_t size, t44_put_fn put, void *user)
{
    t44_cfg t;
    size_t n = coder_work(c);
    if (!e || !n || !work || !put) return T44_EARG;
    if (size < t44p_work(c)) return T44_ENOMEM;
    e->cfg = *c;
    e->rows = (uint8_t *)work + n;
    e->line = e->rows + T44P_ROWS * 3 * (size_t)c->width;
    e->n = e->any = 0;
    page_cfg(c, &t);
    return e->err = t44_enc_init(&e->t44, &t, work, n, put, user);
}

static int is_dark(const uint8_t *p) { return p[0] < T44P_DARK && p[1] < T44P_DARK && p[2] < T44P_DARK; }

/* row y of the background: the mean of each square's pixels that are not the
 * mask's; where there is none, the colour to the left of it */
static void back_row(t44p_t *e, int y, const uint8_t base[3])
{
    const int w = e->cfg.width, f = e->cfg.factor;
    int x, i, j, k, first = -1;
    uint8_t *o = e->line;
    if (f == 1) {                       /* each square is a pixel */
        const uint8_t *p = e->rows + 3 * (size_t)y * (size_t)w;
        for (x = 0; x < w && is_dark(p + 3 * x); x++) ;
        if (x < w) base = p + 3 * x;    /* the first ones take the colour to their right */
        for (x = 0; x < w; x++, p += 3, o += 3) {
            if (!is_dark(p)) base = p;
            o[0] = base[0]; o[1] = base[1]; o[2] = base[2];
        }
        return;
    }
    for (x = 0; x < w; x += f, o += 3) {
        long sum[3] = { 0, 0, 0 }, n = 0;
        for (j = y * f; j < (y + 1) * f && j < e->n; j++) for (i = x; i < x + f && i < w; i++) {
            const uint8_t *p = e->rows + 3 * ((size_t)j * (size_t)w + (size_t)i);
            if (is_dark(p)) continue;
            for (k = 0; k < 3; k++) sum[k] += p[k];
            n++;
        }
        if (n) for (k = 0; k < 3; k++) o[k] = (uint8_t)((sum[k] + n / 2) / n);
        else if (first >= 0) memcpy(o, o - 3, 3);
        else continue;
        if (first < 0) for (first = x / f, i = 0; i < first; i++) memcpy(e->line + 3 * i, o, 3);
    }
    if (first < 0) for (i = 0; i < (w + f - 1) / f; i++) memcpy(e->line + 3 * i, base, 3);
}

static int stripe_out(t44p_t *e)
{
    const int w = e->cfg.width, f = e->cfg.factor;
    const size_t all = (size_t)e->n * (size_t)w;
    const uint8_t *p = e->rows, *light = NULL;
    uint64_t sum[3] = { 0, 0, 0 };
    uint32_t dark = 0;
    int back = 0, x, y, k, r;
    size_t i;
    t44_stripe s;
    jpeg_cfg jpeg;
    t43_cfg t43;
    for (i = 0; i < all; i++, p += 3) {
        if (is_dark(p)) { for (k = 0; k < 3; k++) sum[k] += p[k]; dark++; }
        else if (!light) light = p;
        else if (!back) back = p[0] != light[0] || p[1] != light[1] || p[2] != light[2];
    }
    parts(&e->cfg, e->n, back, &s, &jpeg, &t43);
    for (k = 0; k < 3; k++) {
        s.back[k] = light ? light[k] : 255;
        s.fore[k] = dark ? (uint8_t)((sum[k] + dark / 2) / dark) : 0;
    }
    r = t44_enc_stripe(&e->t44, &s);
    for (y = 0; !r && y < e->n; y++) {
        p = e->rows + 3 * (size_t)y * (size_t)w;
        memset(e->line, 0, (size_t)(w + 7) / 8);
        for (x = 0; x < w; x++, p += 3) if (is_dark(p)) e->line[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        r = t44_enc_row(&e->t44, e->line);
    }
    for (y = 0; !r && back && y * f < e->n; y++) {
        back_row(e, y, s.back);
        r = t44_enc_row(&e->t44, e->line);
    }
    e->n = 0;
    e->any = 1;
    return e->err = r;
}

int t44p_row(t44p_t *e, const uint8_t *rgb)
{
    if (e->err) return e->err;
    memcpy(e->rows + 3 * (size_t)e->n * (size_t)e->cfg.width, rgb, 3 * (size_t)e->cfg.width);
    return ++e->n == T44P_ROWS ? stripe_out(e) : 0;
}

int t44p_end(t44p_t *e)
{
    if (e->err) return e->err;
    if (e->n && stripe_out(e)) return e->err;
    return e->any ? t44_enc_end(&e->t44) : T44_EARG;
}
