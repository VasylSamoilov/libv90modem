/* Mixed pages (fax/t44.h): small pages written out bit by bit from the text,
 * then round trips against a plain model of 7.4: each layer is coded and
 * decoded by itself with its own coder, laid over the others pixel by pixel
 * here, and its octets must stand in the page as they are. Then streams as
 * another writer might make them, colours, broken streams and lies. What is
 * printed is the same on every target; the sums are of the streams. */
#include "test.h"
#include "t44.h"

#ifdef TEST_SHORT
#define PART(full, few) (few)
#else
#define PART(full, few) (full)
#endif

static uint32_t seed;
static int rnd(int n)                   /* 0 to n - 1; one call a statement */
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 8 & 0x7fffff) % (uint32_t)n);
}

static uint32_t sum_of(uint32_t s, const uint8_t *p, size_t n)          /* FNV-1a */
{
    while (n--) s = (s ^ *p++) * 16777619u;
    return s;
}
#define SUM0 2166136261u

/* ---- a stream, a page ---- */

static uint8_t strm[2000000];
static size_t nstrm;
static void put(void *u, const uint8_t *p, size_t n)
{
    (void)u;
    if (nstrm + n > sizeof strm) { CHECK(!"stream too long"); return; }
    memcpy(strm + nstrm, p, n);
    nstrm += n;
}
static void w8(int v) { uint8_t o = (uint8_t)v; put(NULL, &o, 1); }
static void w16(int v) { w8(v >> 8 & 255); w8(v & 255); }
static void w32(uint32_t v) { w16((int)(v >> 16)); w16((int)(v & 0xffff)); }

#define MAXW 320
#define MAXH 400
static uint8_t page[MAXH][MAXW][3];     /* what is expected */
static int page_w;
static long bad_rows, got_rows;
static int compare;
static uint8_t last_row[3 * T4_MAX_WIDTH];
static t44_dec_t dec;
static void take_row(void *u, const uint8_t *row)
{
    long y = t44_dec_rows(&dec) - 1;
    (void)u;
    if (y != got_rows++) bad_rows++;
    if (compare && (y >= MAXH || memcmp(row, page[y], (size_t)(3 * page_w)) != 0)) bad_rows++;
    memcpy(last_row, row, 3 * (size_t)t44_dec_info(&dec)->width);
}

static uint8_t *dwork;
static int decode_in(const uint8_t *s, size_t n, int piece, long max_rows, size_t size)
{
    uint32_t was = seed;                /* how far this goes may depend on the size of a struct */
    int r = 0;
    bad_rows = got_rows = 0;
    free(dwork);
    dwork = malloc(size ? size : 1);    /* neither past the pieces nor past work */
    CHECK_EQ_I(t44_dec_init(&dec, max_rows, dwork, size, take_row, NULL), 0);
    while (n && !r) {
        size_t k = (size_t)(piece > 1 ? 1 + rnd(piece) : 1);
        uint8_t *copy;
        if (k > n) k = n;
        copy = malloc(k);
        memcpy(copy, s, k);
        r = t44_dec_data(&dec, copy, k);
        free(copy);
        s += k; n -= k;
    }
    seed = was;
    return r;
}

/* ---- 1: by hand ---- */

static int nbits, byte;
static void bits(const char *s)         /* from the top of each octet (9.1) */
{
    for (; *s; s++) {
        if (*s == ' ') continue;
        byte = byte << 1 | (*s == '1');
        if (++nbits == 8) { w8(byte); nbits = byte = 0; }
    }
}
static void fill(void) { while (nbits) bits("0"); }

static void sop(int mask, int image, int res, int width)
{
    w16(0xffd8); w16(0xffed); w16(16); w32(0x4d524300); w8(2); w8(1); w8(mask); w8(image); w16(res); w32((uint32_t)width);
    w16(0xffd9);
}
static size_t length_at;
static void sost(int type, uint32_t back, uint32_t fore, int bx, int by, int fx, int fy, uint32_t height)
{
    w16(0xffed); w16(37); w32(0x4d524301); w8(type);
    w8((int)(back >> 16)); w16((int)(back & 0xffff));
    w8((int)(fore >> 16)); w16((int)(fore & 0xffff));
    w32((uint32_t)bx); w32((uint32_t)by); w32((uint32_t)fx); w32((uint32_t)fy); w32(height);
    length_at = nstrm;
    w32(0);
}
static void mask_over(void)             /* its length into the stripe's head */
{
    size_t end = nstrm;
    nstrm = length_at;
    w32((uint32_t)(end - length_at - 4));
    nstrm = end;
}
static void eop(void) { w16(0xffd9); w16(0xffd9); }

#define LWHITE 0xff8060u                /* 9.3 */
#define LBLACK 0x008060u
#define EOL "000000000001 "

static t44_enc_t enc;
static uint8_t ework[600000];

static void page_fill(int y, int x0, int x1, int r, int g, int b)
{
    for (; x0 < x1; x0++) { page[y][x0][0] = (uint8_t)r; page[y][x0][1] = (uint8_t)g; page[y][x0][2] = (uint8_t)b; }
}

static void hand_case(void)
{
    /* two stripes of masks, 16 pixels: a white row; 8 white and 8 black, and
     * the same again */
    static const uint8_t rows[3][2] = { { 0, 0 }, { 0, 0xff }, { 0, 0xff } };
    static const uint8_t white[4] = { 0x80, 0x08, 0x00, 0x80 };
    static const int coder[4] = { T44_MMR, T44_MH, T44_MR, T44_JBIG };
    static uint8_t want[3000];
    size_t n;
    int k, i;
    printf("by hand\n");
    page_w = 16;
    page_fill(0, 0, 16, 255, 255, 255);
    for (i = 1; i < 3; i++) { page_fill(i, 0, 8, 255, 255, 255); page_fill(i, 8, 16, 0, 0, 0); }
    for (k = 0; k < 4; k++) {
        t44_cfg c;
        t44_stripe s;
        nstrm = 0;
        sop(coder[k], 0, 200, 16);
        sost(T44_MASK, LWHITE, LBLACK, 0, 0, 0, 0, 1);
        if (k == 0) bits("1 " EOL EOL);                                 /* V0; EOFB */
        if (k == 1) bits(EOL "101010 " EOL EOL EOL EOL EOL EOL);        /* 16 white; RTC */
        if (k == 2) bits(EOL "1 101010 " EOL "1 " EOL "1 " EOL "1 " EOL "1 " EOL "1 " EOL "1");
        fill();
        if (k == 0) CHECK(!memcmp(strm + nstrm - 4, white, 4));
        mask_over();
        sost(T44_MASK, LWHITE, LBLACK, 0, 0, 0, 0, 2);
        if (k == 0) bits("001 10011 000101  1 1 " EOL EOL);             /* H, 8 white, 8 black; V0 V0 */
        if (k == 1) bits(EOL "10011 000101 " EOL "10011 000101 " EOL EOL EOL EOL EOL EOL);
        if (k == 2) bits(EOL "1 10011 000101 " EOL "0 1 1 " EOL "1 " EOL "1 " EOL "1 " EOL "1 " EOL "1 " EOL "1");
        fill();
        mask_over();
        eop();
        n = nstrm;
        memcpy(want, strm, n);

        memset(&c, 0, sizeof c);
        memset(&s, 0, sizeof s);
        c.mask = coder[k]; c.width = 16;
        s.layers = T44_MASK;
        memset(s.back, 255, 3);
        nstrm = 0;
        CHECK_EQ_I(t44_enc_init(&enc, &c, ework, sizeof ework, put, NULL), 0);
        for (i = 0; i < 3; i++) {
            s.height = i ? 2 : 1;
            if (i < 2) CHECK_EQ_I(t44_enc_stripe(&enc, &s), 0);
            CHECK_EQ_I(t44_enc_row(&enc, rows[i]), 0);
        }
        CHECK_EQ_I(t44_enc_end(&enc), 0);
        if (k < 3) {
            CHECK_EQ_I(nstrm, n);
            CHECK(!memcmp(strm, want, n));
        } else {                        /* T.85's header where the mask begins: 16 x 1 */
            CHECK(!memcmp(strm + 22 + 39, "\0\0\1\0\0\0\0\20\0\0\0\1", 12));
        }
        compare = 1;
        CHECK_EQ_I(decode_in(strm, nstrm, 9, 0, t44_dec_work(16, 1, 0)), 1);
        CHECK_EQ_I(got_rows, 3);
        CHECK_EQ_I(bad_rows, 0);
        CHECK_EQ_I(t44_dec_info(&dec)->stripes, 2);
        CHECK_EQ_I(t44_dec_info(&dec)->mask, coder[k]);
        CHECK_EQ_I(t44_dec_info(&dec)->version, 2);
    }
    /* no EOFB: the rows are there; and padding after the page */
    nstrm = 0;
    sop(T44_MMR, 0, 200, 16);
    sost(T44_MASK, LWHITE, LBLACK, 0, 0, 0, 0, 3);
    bits("1  001 10011 000101  1 1"); fill();
    mask_over();
    eop();
    w32(0);
    CHECK_EQ_I(decode_in(strm, nstrm, 9, 0, t44_dec_work(16, 1, 0)), 1);
    CHECK_EQ_I(got_rows, 3);
    CHECK_EQ_I(bad_rows, 0);
    for (i = 0; i < 2; i++) {           /* a row less than its stripe, or one more */
        strm[56] = i ? 4 : 2;
        CHECK_EQ_I(decode_in(strm, nstrm, 9, 0, t44_dec_work(16, 1, 0)), T44_EDATA);
        CHECK_EQ_I(got_rows, i ? 3 : 2);
        CHECK_EQ_I(bad_rows, 0);
    }
    compare = 0;
}

/* ---- the model ---- */

typedef struct {
    int     there, jpeg, w, h, f, x, y;
    jpeg_cfg jc;
    t43_cfg tc;
    uint8_t row[MAXH][3 * MAXW];        /* as its coder takes them */
    uint8_t px[MAXH][MAXW][3];          /* decoded alone, R G B */
    uint8_t s[400000];                  /* coded alone */
    size_t  n;
} layer_t;
static layer_t lay[2];
static layer_t *lp;
static uint8_t mask[MAXH][MAXW / 8];
static uint8_t cwork[900000];
static uint8_t pal[256 * 3];

static void lay_put(void *u, const uint8_t *p, size_t n)
{
    (void)u;
    if (lp->n + n > sizeof lp->s) { CHECK(!"layer too long"); return; }
    memcpy(lp->s + lp->n, p, n);
    lp->n += n;
}
static int lay_y, lay_grey;
static void lay_row(void *u, const uint8_t *row)
{
    int x, i;
    (void)u;
    if (lay_y >= lp->h) { lay_y++; return; }
    for (x = 0; x < lp->w; x++) for (i = 0; i < 3; i++) lp->px[lay_y][x][i] = lay_grey ? row[x] : row[3 * x + i];
    lay_y++;
}

/* a layer of w x h pixels, coded and decoded by itself */
static void layer_make(layer_t *l, int jpeg, int ycc, int kind, int w, int h, int res)
{
    static jpeg_enc_t je;
    static jpeg_dec_t jd;
    static t43_enc_t te;
    static t43_dec_t td;
    int x, y, i, n, a = rnd(200), b = 1 + rnd(5);
    lp = l;
    l->there = 1; l->jpeg = jpeg; l->w = w; l->h = h; l->n = 0;
    lay_y = 0;
    memset(&l->jc, 0, sizeof l->jc);
    memset(&l->tc, 0, sizeof l->tc);
    if (jpeg) {
        l->jc.space = ycc ? JPEG_YCC : JPEG_LAB;
        l->jc.width = w; l->jc.height = h; l->jc.res = res;
        l->jc.colour = kind != 0; l->jc.subsample = kind == 2; l->jc.quality = 75;
        lay_grey = !kind;
    } else {
        static const t43_type t[4] = { T43_GREY, T43_RGB1, T43_PAL8, T43_LAB };
        l->tc.space = T43_SRGB; l->tc.type = t[kind];
        l->tc.width = w; l->tc.height = h; l->tc.res = res;
        l->tc.stripe = rnd(3) ? 0 : 7;
        if (kind == 2) { l->tc.bits[0] = 8; l->tc.entries = 256; l->tc.palette = pal; }
        lay_grey = !kind;
    }
    n = kind == 0 || (!jpeg && kind < 3) ? 1 : 3;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            for (i = 0; i < n; i++) l->row[y][x * n + i] = (uint8_t)(!jpeg && kind == 1 ? (x / b + y / 3) & 7 : a + b * x + (i + 1) * y);
    if (jpeg) {
        CHECK_EQ_I(jpeg_enc_init(&je, &l->jc, cwork, sizeof cwork, lay_put, NULL), 0);
        for (y = 0; y < h; y++) jpeg_enc_row(&je, l->row[y]);
        CHECK_EQ_I(jpeg_enc_end(&je), 0);
        jpeg_dec_init(&jd, l->jc.space, cwork, sizeof cwork, lay_row, NULL);
        CHECK_EQ_I(jpeg_dec_data(&jd, l->s, l->n), 1);
    } else {
        CHECK_EQ_I(t43_enc_init(&te, &l->tc, cwork, sizeof cwork, lay_put, NULL), 0);
        for (y = 0; y < h; y++) t43_enc_row(&te, l->row[y]);
        CHECK_EQ_I(t43_enc_end(&te), 0);
        t43_dec_init(&td, T43_SRGB, 0, cwork, sizeof cwork, lay_row, NULL);
        CHECK_EQ_I(t43_dec_data(&td, l->s, l->n), 1);
    }
    CHECK_EQ_I(lay_y, h);
}

/* 7.4, for a stripe of h rows from page row y0 */
static void lay_over(int layers, int y0, int h, const uint8_t *back, const uint8_t *fore)
{
    int x, y, i;
    for (y = 0; y < h; y++)
        for (x = 0; x < page_w; x++) {
            int m = layers & T44_MASK ? mask[y][x >> 3] >> (7 - (x & 7)) & 1 : layers == T44_FORE;
            const layer_t *l = &lay[m];
            const uint8_t *c = m ? fore : back;
            if (layers & (m ? T44_FORE : T44_BACK) && x >= l->x && y >= l->y) {
                int u = (x - l->x) / l->f, v = (y - l->y) / l->f;
                if (u < l->w && v < l->h) c = l->px[v][u];
            }
            for (i = 0; i < 3; i++) page[y0 + y][x][i] = c[i];
        }
}

static void mask_draw(int h, int kind)
{
    int x, y, run = 0, v = 0;
    memset(mask, 0, sizeof mask);
    for (y = 0; y < h; y++)
        for (x = 0; x < page_w; x++) {
            if (kind == 0) v = 0;
            else if (kind == 1) v = 1;
            else if (kind == 2) v = rnd(2);
            else if (y % 4) v = mask[y-1][x >> 3] >> (7 - (x & 7)) & 1;
            else if (!run--) { run = rnd(30); v = !v; }
            if (v) mask[y][x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        }
}

/* somewhere in the stripe; part: may stand out by less than a pixel */
static void layer_place(layer_t *l, int jpeg, int ycc, int h, int res)
{
    int f = ycc ? 1 : 1 << rnd(3), w, k, kind;
    l->x = rnd(3) ? 0 : rnd(page_w);
    l->y = rnd(3) ? 0 : rnd(h);
    l->f = f;
    w = (page_w - l->x + f - 1) / f;
    k = (h - l->y + f - 1) / f;
    if (rnd(2)) w = 1 + rnd(w);
    if (rnd(2)) k = 1 + rnd(k);
    kind = rnd(jpeg ? 3 : 4);
    layer_make(l, jpeg, ycc, kind, w, k, res / f);
}

static size_t coder_work(const layer_t *l, int layers)
{
    size_t most = 0, n;
    int i;
    for (i = 0; i < 2; i++, l++) {
        if (!(layers & (i ? T44_FORE : T44_BACK))) continue;
        n = l->jpeg ? jpeg_dec_work(l->w, 8) : t43_dec_work(l->w, l->tc.stripe ? l->tc.stripe : l->h < 128 ? l->h : 128,
              l->tc.type == T43_RGB1 ? 3 : l->tc.type == T43_LAB ? 24 : 8, l->tc.entries * 3);
        if (n > most) most = n;
    }
    return most;
}

/* ---- 2 to 5: round trips ---- */

static void trips_case(int which)
{
    static const char *const name[4] = { "masks alone", "one image", "a mask and an image", "three layers" };
    int n, i, times = which ? PART(60, 5) : PART(40, 6);
    uint32_t sum = SUM0;
    printf("round trips: %s\n", name[which]);
    for (n = 0; n < times; n++) {
        t44_cfg c;
        int stripes = 1 + rnd(3), k, y0 = 0, ycc = n % 4 == 3, i2;
        size_t need = 1, w;
        memset(&c, 0, sizeof c);
        page_w = c.width = 1 + rnd(MAXW);
        c.res = 400;
        c.mask = which == 1 ? 0 : 1 << n % 4;
        c.image = !which ? 0 : ycc ? T44_JPEG_YCC : T44_JPEG_LAB | T44_T43_LAB;
        nstrm = 0;
        CHECK_EQ_I(t44_enc_init(&enc, &c, ework, sizeof ework, put, NULL), 0);
        CHECK_EQ_I(nstrm, 22);
        for (k = 0; k < stripes; k++) {
            t44_stripe s;
            size_t from = nstrm, at;
            int h = 1 + rnd(which == 1 ? 130 : 60), y, kind;
            memset(&s, 0, sizeof s);
            kind = rnd(2);
            s.layers = which == 0 ? T44_MASK : which == 1 ? (kind ? T44_FORE : T44_BACK)
                     : which == 2 ? T44_MASK | (kind ? T44_FORE : T44_BACK) : 7;
            if (which && !rnd(12)) s.layers = c.mask ? T44_MASK : 0;    /* others may stand between them */
            s.height = h;
            if (k % 2) { memset(s.back, 0, 3); memset(s.fore, 255, 3); } else memset(s.back, 255, 3);
            kind = rnd(4);
            mask_draw(h, kind);
            for (i = 0; i < 2; i++) {
                int jpeg = ycc || rnd(2);
                s.image[i].x = s.image[i].y = 77;       /* of one that is not there: 0 is sent */
                lay[i].x = lay[i].y = 0;
                if (!(s.layers & (i ? T44_FORE : T44_BACK))) continue;
                layer_place(&lay[i], jpeg, ycc, h, 400);
                if (jpeg) s.image[i].jpeg = &lay[i].jc; else s.image[i].t43 = &lay[i].tc;
                s.image[i].x = lay[i].x; s.image[i].y = lay[i].y;
            }
            lay_over(s.layers, y0, h, s.back, s.fore);
            w = t44_enc_work(&c, &s);
            CHECK(w > 0 && w <= sizeof ework);
            enc.size = w;               /* no more than it says */
            CHECK_EQ_I(t44_enc_stripe(&enc, &s), 0);
            CHECK_EQ_I(t44_enc_end(&enc), s.layers ? T44_EARG : 0);
            if (!s.layers) { nstrm -= 4; enc.stripes = 1; }             /* that was allowed: take it back */
            for (y = 0; s.layers & T44_MASK && y < h; y++) CHECK_EQ_I(t44_enc_row(&enc, mask[y]), 0);
            for (i = 0; i < 2; i++) {
                if (!(s.layers & (i ? T44_FORE : T44_BACK))) continue;
                CHECK_EQ_I(t44_enc_stripe(&enc, &s), T44_EARG);
                for (y = 0; y < lay[i].h; y++) CHECK_EQ_I(t44_enc_row(&enc, lay[i].row[y]), 0);
            }
            CHECK_EQ_I(t44_enc_row(&enc, mask[0]), T44_EARG);
            /* the stripe: its head, a mask of the length there, the layers' own streams */
            CHECK(!memcmp(strm + from, "\xff\xed\0\45MRC\1", 8));
            CHECK_EQ_I(strm[from + 8], s.layers);
            at = from + 39;
            CHECK_EQ_I(strm[from + 34], h);
            i2 = strm[at - 3] << 16 | strm[at - 2] << 8 | strm[at - 1];
            CHECK_EQ_I(i2 != 0, (s.layers & T44_MASK) != 0);
            at += (size_t)i2;
            for (i = 0; i < 2; i++) {
                CHECK_EQ_I(strm[from + 18 + 8 * (size_t)i], lay[i].x & 255);
                CHECK_EQ_I(strm[from + 22 + 8 * (size_t)i], lay[i].y & 255);
                if (!(s.layers & (i ? T44_FORE : T44_BACK))) continue;
                CHECK(at + lay[i].n <= nstrm && !memcmp(strm + at, lay[i].s, lay[i].n));
                at += lay[i].n;
            }
            CHECK_EQ_I(at, nstrm);
            y0 += h;
            w = coder_work(lay, s.layers);
            w = t44_dec_work(page_w, s.layers == 7 || s.layers == (s.layers | T44_MASK) ? h : 1, w);
            if (w > need) need = w;
        }
        CHECK_EQ_I(t44_enc_end(&enc), 0);
        CHECK_EQ_I(t44_enc_end(&enc), T44_EARG);
        sum = sum_of(sum, strm, nstrm);
        compare = 1;
        CHECK_EQ_I(decode_in(strm, nstrm, n % 5 ? 1 + rnd(3000) : 1, y0, need), 1);
        CHECK_EQ_I(t44_dec_end(&dec), 0);
        CHECK_EQ_I(bad_rows, 0);
        CHECK_EQ_I(got_rows, y0);
        CHECK_EQ_I(t44_dec_info(&dec)->stripes, stripes);
        CHECK_EQ_I(decode_in(strm, nstrm, 1000, y0 - 1 ? y0 - 1 : 1, need), y0 > 1 ? T44_EDATA : 1);
        CHECK_EQ_I(bad_rows, 0);
        /* ever less memory: the page, or the error for it */
        for (k = 0; k < 30; k++) {
            int r = decode_in(strm, nstrm, 5000, 0, need * (size_t)k / 30);
            CHECK(r == 1 || r == T44_ENOMEM);
            CHECK_EQ_I(bad_rows, 0);
        }
        CHECK_EQ_I(decode_in(strm, nstrm, 5000, 0, 3 * (size_t)page_w - 1), T44_ENOMEM);
        compare = 0;
    }
    printf("  the streams: %08lx\n", (unsigned long)sum);
}

/* ---- 6: another writer, colours ---- */

static int white_page(int image, const char *oms, int noms, uint32_t back)     /* a stripe with no layer: its colour */
{
    nstrm = 0;
    sop(0, image, 200, 1);
    put(NULL, (const uint8_t *)oms, (size_t)noms);
    sost(0, back, back, 0, 0, 0, 0, 1);
    eop();
    return decode_in(strm, nstrm, 100, 0, 3 + 32);
}
#define COLOUR(r, g, b, tol) do { CHECK_NEAR(last_row[0], r, tol); CHECK_NEAR(last_row[1], g, tol); CHECK_NEAR(last_row[2], b, tol); } while (0)

static void writer_case(void)
{
    int i, y, k;
    size_t work;
    printf("another writer, colours\n");
    /* 9.3's colours, and Annex A's black for sYCC */
    CHECK_EQ_I(white_page(0, "", 0, LWHITE), 1); COLOUR(255, 255, 255, 0);
    CHECK_EQ_I(white_page(1, "", 0, LBLACK), 1); COLOUR(0, 0, 0, 0);
    CHECK_EQ_I(white_page(8, "", 0, 0xff8080), 1); COLOUR(255, 255, 255, 0);
    CHECK_EQ_I(white_page(8, "", 0, 0x008080), 1); COLOUR(0, 0, 0, 0);
    /* L* 60, a* 40, b* -30 with T.42's gamut, and with one of its own
     * (100/160, 140/180): test_t43's colour */
    CHECK_EQ_I(white_page(1, "", 0, 0x99bc3a), 1); COLOUR(193, 117, 199, 2);
    CHECK_EQ_I(white_page(1, "\xff\xed\0\22MRC\12\0\0\0\144\0\144\0\240\0\214\0\264", 20, 0x99a462), 1); COLOUR(193, 117, 199, 2);
    /* sYCC's red, 76 85 255; and with half the range for Cb and Cr */
    CHECK_EQ_I(white_page(8, "", 0, 0x4c55ff), 1); COLOUR(254, 0, 0, 1);
    CHECK_EQ_I(white_page(8, "\xff\xed\0\22MRC\11\0\0\3\350\0\200\7\320\0\200\7\320", 20, 0x4c6ac0), 1); COLOUR(255, 0, 0, 2);
    /* the other space's gamut does not matter */
    CHECK_EQ_I(white_page(8, "\xff\xed\0\22MRC\12\0\0\0\0\0\144\0\240\0\214\0\264", 20, 0x4c55ff), 1); COLOUR(254, 0, 0, 1);
    CHECK_EQ_I(white_page(1, "\xff\xed\0\22MRC\12\0\0\0\0\0\144\0\240\0\214\0\264", 20, LWHITE), T44_EDATA);
    /* white is white under any illuminant that is known */
    CHECK_EQ_I(white_page(1, "\xff\xed\0\12MRC\13\0D65", 12, LWHITE), 1); COLOUR(255, 255, 255, 1);
    CHECK_EQ_I(white_page(1, "\xff\xed\0\12MRC\13\0D99", 12, LWHITE), T44_EUNSUP);
    CHECK_EQ_I(white_page(1, "\xff\xed\0\10MRC\13\0D", 10, LWHITE), T44_EDATA);
    CHECK_EQ_I(white_page(1, "\xff\xed\0\20MRC\12\0\0\0\0\0\144\0\240\0\214", 18, LWHITE), T44_EDATA);
    /* a gamut that rounds: 128 - 27 * 1.5 is 87; too short a one; one that
     * comes when the stripes have begun */
#define GAMUT15 "\xff\xed\0\22MRC\11\0\0\3\350\0\200\5\334\0\200\3\350"
    {
        uint8_t px[3];
        CHECK_EQ_I(white_page(8, "", 0, 0x805780), 1);
        memcpy(px, last_row, 3);
        CHECK_EQ_I(white_page(8, GAMUT15, 20, 0x806580), 1);
        CHECK(!memcmp(px, last_row, 3));
        CHECK_EQ_I(white_page(8, "\xff\xed\0\21MRC\11\0\0\3\350\0\200\5\334\0\200\3", 19, 0x806580), T44_EDATA);
        nstrm = 0;
        sop(0, 8, 200, 1);
        sost(0, 0x805780, 0, 0, 0, 0, 0, 1);
        put(NULL, (const uint8_t *)GAMUT15, 20);
        sost(0, 0x805780, 0, 0, 0, 0, 0, 1);
        eop();
        CHECK_EQ_I(decode_in(strm, nstrm, 100, 0, 3 + 32), 1);
        CHECK(!memcmp(px, last_row, 3));
    }
    /* a stripe's head without its last octet; a long length that is too short */
    nstrm = 0;
    sop(0, 0, 200, 1);
    sost(0, LWHITE, LBLACK, 0, 0, 0, 0, 1);
    nstrm--;
    strm[25] = 36;
    eop();
    CHECK_EQ_I(decode_in(strm, nstrm, 100, 0, 3 + 32), T44_EDATA);
    nstrm = 0;
    sop(0, 0, 200, 1);
    w16(0xffed); w16(0); w32(0x4d52430c); w32(9);
    sost(0, LWHITE, LBLACK, 0, 0, 0, 0, 1);
    eop();
    CHECK_EQ_I(decode_in(strm, nstrm, 100, 0, 3 + 32), T44_EDATA);

    /* 1000 white rows of a mask, 2 octets each: alone they need room for one;
     * under an image they are its stripe's, or too many, and then nothing is
     * written past the room for one */
    for (i = 0; i < 3; i++) {
        nstrm = 0;
        sop(T44_MMR, 1, 200, 16);
        sost(i ? T44_MASK | T44_BACK : T44_MASK, LWHITE, LBLACK, 0, 0, 0, 0, i == 2 ? 1 : 1000);
        for (y = 0; y < 125; y++) w8(255);
        mask_over();
        eop();
        k = decode_in(strm, nstrm, 100, 0, t44_dec_work(16, 1, 0));
        CHECK_EQ_I(k, i == 0 ? 1 : i == 1 ? T44_ENOMEM : T44_EDATA);
        CHECK_EQ_I(got_rows, i ? 0 : 1000);
    }
    /* two images and no mask */
    nstrm = 0;
    sop(0, 1, 200, 16);
    sost(T44_BACK | T44_FORE, LWHITE, LBLACK, 0, 0, 0, 0, 1);
    CHECK_EQ_I(decode_in(strm, nstrm, 100, 0, 1000), T44_EDATA);

    /* unknown segments with both kinds of length, X'FF's before markers,
     * longer segments than ours, coder lists of several octets */
    page_w = 9;
    lay[0].x = lay[0].y = 1; lay[0].f = 1;
    layer_make(&lay[0], 1, 0, 2, 8, 8, 0);
    lay[1].x = 0; lay[1].y = 1; lay[1].f = 2;
    layer_make(&lay[1], 0, 0, 3, 5, 4, 100);
    mask_draw(9, 3);
    memset(mask[4], 0x5a, 2);
    for (y = 0; y < 9; y++) { mask[y][1] &= 0x80; }
    {
        static const uint8_t red[3] = { 255, 255, 255 }, black[3] = { 0, 0, 0 };
        lay_over(7, 0, 9, red, black);
        lay_over(T44_BACK, 9, 9, red, black);
        lay_over(T44_FORE, 18, 9, red, black);
        lay_over(0, 27, 9, red, black);
    }
    nstrm = 0;
    w16(0xffd8); w8(255); w8(255); w16(0xffed); w16(23); w32(0x4d524300); w8(9); w8(1); w8(0x88); w8(0x80); w8(0); w8(0x83); w8(0);
    w16(200); w32(9); w32(0x01020304);
    w8(255); w16(0xffd9);
    w16(0xffed); w16(6); w32(0x4d52430c);
    w16(0xffed); w16(0); w32(0x4d5243fe); w32(10 + 300); for (i = 0; i < 300; i++) w8(255);
    w16(0xffed); w16(8 + 255); w32(0x4d524377); for (i = 0; i < 257; i++) w8(0xd9);
    for (k = 0; k < 4; k++) {
        static const int type[4] = { 7, T44_BACK, T44_FORE, 0 };
        static jbig_enc_t j;
        jbig_cfg jc;
        w8(255);
        sost(type[k], LWHITE, LBLACK, 1, 1, k == 1 ? -1 : 0, k == 1 ? -1 : 1, 9);       /* offsets of none do not matter */
        if (k == 1) {                   /* the long length */
            memmove(strm + nstrm - 31 + 4, strm + nstrm - 31, 31);
            nstrm -= 37;
            w16(0); w32(0x4d524301); w32(41);
            nstrm += 31;
            length_at += 4;
        }
        if (k == 0) {
            memset(&jc, 0, sizeof jc);
            jc.width = 9; jc.height = 12; jc.newlen = 1; jc.stripe = 4;
            jbig_enc_init(&j, &jc, put, NULL);
            for (y = 0; y < 9; y++) jbig_enc_row(&j, mask[y]);
            CHECK_EQ_I(jbig_enc_end(&j), 0);
            w32(0x01020304);            /* what is behind its end does not matter */
            mask_over();
        }
        if (type[k] & T44_BACK) put(NULL, lay[0].s, lay[0].n);
        if (type[k] & T44_FORE) put(NULL, lay[1].s, lay[1].n);
        w16(0xffed); w16(9); w32(0x4d52430d); w8(1); w8(2); w8(3);      /* one between stripes */
    }
    eop();
    work = t44_dec_work(9, 9, coder_work(lay, 5));
    compare = 1;
    for (i = 1; i < 50; i += 7) {
        CHECK_EQ_I(decode_in(strm, nstrm, i, 36, work), 1);
        CHECK_EQ_I(got_rows, 36);
        CHECK_EQ_I(bad_rows, 0);
        CHECK_EQ_I(t44_dec_info(&dec)->version, 9);
    }
    compare = 0;
}

/* ---- 7 and 8: broken streams ---- */

static uint8_t good[70000], copy[70000];
static size_t ngood;
static size_t small_page(int n)         /* all kinds in turn; the work it needs */
{
    t44_cfg c;
    int k, i, y;
    size_t need = 0, w;
    memset(&c, 0, sizeof c);
    page_w = c.width = 1 + rnd(40);
    c.mask = 1 << n % 4;
    c.image = T44_JPEG_LAB | T44_T43_LAB;
    nstrm = 0;
    CHECK_EQ_I(t44_enc_init(&enc, &c, ework, sizeof ework, put, NULL), 0);
    for (k = 0; k < 2; k++) {
        static const int type[6] = { 7, 2, 3, 6, 1, 4 };
        t44_stripe s;
        memset(&s, 0, sizeof s);
        s.layers = type[(n + k) % 6];
        s.height = 1 + rnd(20);
        memset(s.back, 255, 3);
        y = rnd(4);
        mask_draw((int)s.height, y);
        for (i = 0; i < 2; i++) {
            int jpeg = !rnd(3);
            if (!(s.layers & (i ? T44_FORE : T44_BACK))) continue;
            layer_place(&lay[i], jpeg, 0, (int)s.height, 200);
            if (jpeg) s.image[i].jpeg = &lay[i].jc; else s.image[i].t43 = &lay[i].tc;
            s.image[i].x = lay[i].x; s.image[i].y = lay[i].y;
        }
        CHECK_EQ_I(t44_enc_stripe(&enc, &s), 0);
        for (y = 0; s.layers & T44_MASK && y < s.height; y++) t44_enc_row(&enc, mask[y]);
        for (i = 0; i < 2; i++)
            for (y = 0; s.layers & (i ? T44_FORE : T44_BACK) && y < lay[i].h; y++) CHECK_EQ_I(t44_enc_row(&enc, lay[i].row[y]), 0);
        w = t44_dec_work(page_w, s.height, coder_work(lay, s.layers));
        if (w > need) need = w;
    }
    CHECK_EQ_I(t44_enc_end(&enc), 0);
    if (nstrm > sizeof good) { CHECK(!"too long"); nstrm = 0; }
    ngood = nstrm;
    memcpy(good, strm, nstrm);
    return need;
}

static void hostile_case(int noise)
{
    int n, i, r, counts[7], times = noise ? PART(400, 20) : PART(30, 3);
    printf("broken streams: %s\n", noise ? "octets changed" : "cut short");
    memset(counts, 0, sizeof counts);
    for (n = 0; n < times; n++) {
        size_t work = small_page(n), cut;
        if (!noise) {
            for (cut = 0; cut < ngood; cut += (size_t)(1 + rnd(ngood > 1500 ? 60 : 5))) {
                r = decode_in(good, cut, 1 + rnd(200), 0, work);
                CHECK_EQ_I(r, 0);
                CHECK_EQ_I(t44_dec_end(&dec), T44_ETRUNC);
            }
            continue;
        }
        for (i = 0; i < 20; i++) {
            int k, at;
            memcpy(copy, good, ngood);
            for (k = 1 + rnd(3); k; k--) {
                int v = rnd(256);
                at = rnd(i % 2 ? (int)ngood : 90);
                copy[at] = (uint8_t)(rnd(3) ? copy[at] ^ 1 << (v & 7) : v);
            }
            r = decode_in(copy, ngood, 1 + rnd(500), 200, work);
            if (!r) r = t44_dec_end(&dec);
            CHECK(r <= 1 && r >= T44_EABORT && r != T44_EARG);
            CHECK(t44_dec_rows(&dec) <= 200);
            counts[r > 0 ? 0 : -r]++;
            if (r != T44_ETRUNC) CHECK_EQ_I(t44_dec_data(&dec, copy, 1), r);            /* it stays */
        }
    }
    if (noise) printf("  whole %d, no memory %d, broken %d, not taken %d, cut short %d, given up %d\n",
                      counts[0], counts[2], counts[3], counts[4], counts[5], counts[6]);
}

/* ---- 9: lies, one at a time, and calls that are wrong ---- */

static void lies_case(void)
{
    static const uint8_t white[3] = { 255, 255, 255 }, black[3] = { 0, 0, 0 };
    static uint8_t wide[MAXW];
    size_t n, work, m;
    t44_cfg c, d;
    t44_stripe s, u;
    t44_layer l;
    int y, i;
    printf("lies\n");
    /* 16 x 12: mask MMR at 200, a grey JPEG background of 8 x 6 at 100, a
     * T.43 foreground of 16 x 8 at 200, 4 rows down */
    memset(&c, 0, sizeof c);
    memset(&s, 0, sizeof s);
    page_w = c.width = 16; c.res = 200; c.mask = T44_MMR; c.image = T44_JPEG_LAB | T44_T43_LAB;
    lay[0].x = lay[0].y = 0; lay[0].f = 2;
    layer_make(&lay[0], 1, 0, 0, 8, 6, 100);
    lay[1].x = 0; lay[1].y = 4; lay[1].f = 1;
    layer_make(&lay[1], 0, 0, 1, 16, 8, 200);
    lay[1].tc.stripe = 0;
    mask_draw(12, 3);
    s.layers = 7; s.height = 12;
    memset(s.back, 255, 3);
    s.image[0].jpeg = &lay[0].jc;
    s.image[1].t43 = &lay[1].tc; s.image[1].y = 4;
    lay_over(7, 0, 12, white, black);
    nstrm = 0;
    CHECK_EQ_I(t44_enc_init(&enc, &c, ework, sizeof ework, put, NULL), 0);
    CHECK_EQ_I(t44_enc_stripe(&enc, &s), 0);
    for (y = 0; y < 12; y++) CHECK_EQ_I(t44_enc_row(&enc, mask[y]), 0);
    for (y = 0; y < 6; y++) CHECK_EQ_I(t44_enc_row(&enc, lay[0].row[y]), 0);
    for (y = 0; y < 8; y++) CHECK_EQ_I(t44_enc_row(&enc, lay[1].row[y]), 0);
    CHECK_EQ_I(t44_enc_end(&enc), 0);
    CHECK_EQ_I(t44_enc_stripe(&enc, &s), T44_EARG);
    n = ngood = nstrm;
    memcpy(good, strm, n);
    work = 200000;
    compare = 1;
    CHECK_EQ_I(decode_in(good, n, 30, 12, work), 1);
    CHECK_EQ_I(bad_rows, 0);
    for (i = 0; i < 1500; i++) {        /* every size up to where the foreground's coder begins */
        CHECK_EQ_I(decode_in(good, n, 200, 12, (size_t)i), T44_ENOMEM);
        CHECK_EQ_I(bad_rows, 0);
    }
    compare = 0;
    m = 22 + 39 + good[60];             /* the background's first octet */
    CHECK_EQ_I(good[m], 255); CHECK_EQ_I(good[m + 1], 0xd8);
#define LIE(at, v, err) do { memcpy(copy, good, n); copy[at] = (uint8_t)(v); CHECK_EQ_I(decode_in(copy, n, 30, 1000, work), err); } while (0)
    /* the page: magic 0, marker 2, length 4, name 6, version 10, mode 11,
     * coders 12 and 13, resolution 14, width 16, TN 20 */
    LIE(0, 0, T44_EDATA); LIE(1, 0xd9, T44_EDATA); LIE(3, 0xe1, T44_EDATA);
    LIE(5, 0, 0);                       /* an Optional length, and a long one */
    LIE(5, 5, T44_EDATA); LIE(5, 6, T44_EDATA); LIE(5, 15, T44_EDATA); LIE(5, 17, T44_EDATA);
    LIE(4, 1, T44_EDATA);               /* the first stripes go with the header */
    LIE(6, 'm', T44_EDATA); LIE(9, 1, T44_EDATA); LIE(9, 10, T44_EDATA);
    LIE(10, 77, 1);
    LIE(11, 0, T44_EDATA); LIE(11, 2, T44_EUNSUP); LIE(11, 4, T44_EUNSUP);
    LIE(12, 0, T44_EDATA);              /* a mask with no coder */
    LIE(12, 3, T44_EDATA); LIE(12, 16, T44_EUNSUP); LIE(12, 17, T44_EDATA); LIE(12, 1, T44_EDATA);
    LIE(12, 8, T44_EDATA);
    LIE(12, 0x84, T44_EUNSUP);          /* then 3 is the next octet */
    LIE(13, 0, T44_EDATA); LIE(13, 1, T44_EDATA); LIE(13, 2, T44_EDATA);        /* a layer of another coder */
    LIE(13, 7, T44_EUNSUP); LIE(13, 0x20, T44_EUNSUP); LIE(13, 0x40, T44_EUNSUP);
    LIE(13, 0x0b, T44_EDATA);           /* both spaces */
    LIE(13, 0x18, T44_EUNSUP);          /* sYCC, with T.43 */
    LIE(15, 100, T44_EDATA);            /* the foreground is finer than the mask */
    LIE(15, 250, T44_EDATA); LIE(15, 0, T44_EDATA);
    LIE(19, 0, T44_EDATA); LIE(19, 15, T44_EDATA); LIE(17, 1, T44_EUNSUP); LIE(18, 20, T44_EUNSUP);
    LIE(18, 1, T44_EDATA);              /* wider: another mask */
    LIE(21, 0xd8, T44_EDATA);
    /* the stripe at 22: name 26, type 30, colours 31 and 34, offsets 37, 41,
     * 45, 49, height 53, the mask's length 57 */
    LIE(23, 0xe0, T44_EDATA); LIE(25, 36, T44_EDATA); LIE(25, 38, T44_EDATA);
    LIE(29, 0, T44_EDATA); LIE(29, 2, T44_EUNSUP); LIE(29, 8, T44_EUNSUP); LIE(29, 255, T44_EUNSUP);
    LIE(30, 15, T44_EUNSUP); LIE(30, 0x87, T44_EUNSUP); LIE(30, 5, T44_EDATA);
    LIE(30, 1, T44_EDATA);              /* no mask, but its length */
    LIE(30, 2, T44_EDATA);              /* layers that no one announced */
    LIE(30, 3, T44_EDATA);
    LIE(30, 6, T44_EDATA);              /* the JPEG is the foreground now, 4 rows too low */
    LIE(31, 0, 1);
    LIE(40, 2, T44_EDATA); LIE(40, 1, 1);                               /* to the right: 1 is cut */
    LIE(40, 16, T44_EDATA); LIE(37, 128, T44_EDATA);
    LIE(44, 1, 1); LIE(44, 2, T44_EDATA); LIE(44, 12, T44_EDATA); LIE(41, 255, T44_EDATA);
    LIE(48, 1, T44_EDATA); LIE(52, 5, T44_EDATA); LIE(52, 3, 1); LIE(49, 255, T44_EDATA);
    LIE(56, 0, T44_EDATA); LIE(56, 11, T44_EDATA); LIE(56, 13, T44_EDATA);
    LIE(53, 127, T44_EDATA); LIE(53, 255, T44_EDATA);
    LIE(55, 4, T44_EDATA);              /* 1036 rows, more than allowed */
    LIE(60, 0, T44_EDATA); LIE(60, good[60] - 5, T44_EDATA); LIE(60, good[60] + 1, T44_EDATA);
    LIE(57, 255, 0);                    /* the rest is the mask's: more is wanted, no more rows come */
    LIE(m, 0, T44_EDATA); LIE(m + 1, 0xd9, T44_EDATA); LIE(m + 1, 0xa8, T44_EDATA);
    LIE(n - 4, 0, T44_EDATA); LIE(n - 3, 0xda, T44_EDATA); LIE(n - 1, 0xd8, T44_EDATA); LIE(n - 2, 0, T44_EDATA);
    /* 100000 rows, and a stripe of them, with room for few */
    memcpy(copy, good, n);
    copy[54] = 1;
    CHECK_EQ_I(decode_in(copy, n, 30, 100000, work), T44_EDATA);
    copy[53] = 1;
    CHECK_EQ_I(decode_in(copy, n, 30, 0x7fffffff, work), T44_ENOMEM);
    CHECK_EQ_I(got_rows, 0);
    /* a page without a stripe, and one with none of its rows allowed */
    nstrm = 0;
    sop(0, 0, 200, 16);
    eop();
    CHECK_EQ_I(decode_in(strm, nstrm, 30, 0, work), T44_EDATA);
    CHECK_EQ_I(decode_in(strm, 22, 30, 0, work), 0);
    CHECK_EQ_I(t44_dec_end(&dec), T44_ETRUNC);
    /* four octets of colour cannot stand for four thousand million rows */
    nstrm = 0;
    sop(0, 0, 200, 16);
    for (i = 0; i < 3; i++) sost(0, LWHITE, LBLACK, 0, 0, 0, 0, i < 2 ? 500 : 0xffffffffu);
    CHECK_EQ_I(decode_in(strm, nstrm, 30, 1000, work), T44_EDATA);
    CHECK_EQ_I(got_rows, 1000);

#define BAD(what) do { d = c; u = s; l = s.image[1]; what; u.image[1] = l; CHECK_EQ_I(t44_enc_work(&d, &u), 0); } while (0)
    BAD(d.mask = 0); BAD(d.mask = 3); BAD(d.mask = 16); BAD(d.mask = -8); BAD(d.image = 1); BAD(d.image = 2); BAD(d.image = 9); BAD(d.image = 4);
    BAD(d.image = 8); BAD(d.res = 100); BAD(d.res = 300); BAD(d.res = 70000); BAD(d.res = -1);
    BAD(d.width = 0); BAD(d.width = 15); BAD(d.width = T4_MAX_WIDTH + 1);
    BAD(u.layers = 5); BAD(u.layers = 15); BAD(u.height = 0); BAD(u.height = 11); BAD(u.height = -1);
    BAD(l.x = 1); BAD(l.x = -1); BAD(l.y = 5); BAD(l.y = -1); BAD(l.x = 16); BAD(l.y = 12);
    BAD(l.t43 = NULL); BAD(l.jpeg = &lay[0].jc);
    BAD(u.image[0].t43 = &lay[1].tc);
    lay[0].jc.width = lay[0].jc.height = 1;             /* one that has room everywhere */
    lay[0].jc.res = 150;
    BAD((void)0);
    lay[0].jc.res = 50;
    CHECK(t44_enc_work(&c, &s) > 0);
    lay[0].jc.space = JPEG_YCC; lay[0].jc.res = 150;    /* sYCC cannot say it */
    d = c; d.image = T44_JPEG_YCC; u = s; u.layers = T44_BACK;
    CHECK(t44_enc_work(&d, &u) > 0);
    lay[0].jc.space = JPEG_LAB; lay[0].jc.res = 100; lay[0].jc.width = 8; lay[0].jc.height = 6;
    CHECK_EQ_I(t44_enc_work(NULL, &s), 0);
    CHECK_EQ_I(t44_enc_work(&c, NULL), 0);
    work = t44_enc_work(&c, &s);
    CHECK(work > 0);
    lay[1].tc.height = 0;
    CHECK_EQ_I(t44_enc_work(&c, &s), 0);
    lay[1].tc.height = 8;
    nstrm = 0;
    d = c; d.mask = 5;
    CHECK_EQ_I(t44_enc_init(&enc, &d, ework, sizeof ework, put, NULL), T44_EARG);
    CHECK_EQ_I(t44_enc_init(&enc, &c, NULL, 9, put, NULL), T44_EARG);
    CHECK_EQ_I(t44_enc_init(&enc, &c, ework, 9, NULL, NULL), T44_EARG);
    CHECK_EQ_I(nstrm, 0);
    CHECK_EQ_I(t44_enc_init(&enc, &c, ework, 9, put, NULL), 0);
    CHECK_EQ_I(t44_enc_end(&enc), T44_EARG);
    CHECK_EQ_I(t44_enc_row(&enc, wide), T44_EARG);
    CHECK_EQ_I(t44_enc_stripe(&enc, NULL), T44_EARG);
    CHECK_EQ_I(t44_enc_stripe(&enc, &s), T44_ENOMEM);   /* the layers' coders */
    u = s; u.layers = T44_MASK; u.height = 100;         /* the mask itself, with all four */
    for (i = 1; i < 16; i *= 2) {
        int r = 0;
        d = c; d.mask = i;
        CHECK_EQ_I(t44_enc_init(&enc, &d, ework, 40, put, NULL), 0);
        CHECK_EQ_I(t44_enc_stripe(&enc, &u), 0);
        memset(ework + 40, 0x77, 100);
        for (y = 0; y < 100 && !r; y++) { wide[0] = (uint8_t)rnd(256); wide[1] = (uint8_t)rnd(256); r = t44_enc_row(&enc, wide); }
        CHECK_EQ_I(r, T44_ENOMEM);
        CHECK_EQ_I(t44_enc_row(&enc, wide), T44_ENOMEM);
        CHECK_EQ_I(t44_enc_end(&enc), T44_ENOMEM);
        for (y = 40; y < 140; y++) CHECK_EQ_I(ework[y], 0x77);
    }
    CHECK_EQ_I(t44_dec_work(0, 1, 0), 0);
    CHECK_EQ_I(t44_dec_work(T4_MAX_WIDTH + 1, 1, 0), 0);
    CHECK_EQ_I(t44_dec_work(16, 0, 0), 0);
    CHECK_EQ_I(t44_dec_work(16, 1, (size_t)-1), 0);
    CHECK_EQ_I(t44_dec_init(&dec, 0, NULL, 10, NULL, NULL), T44_EARG);
    CHECK_EQ_I(t44_dec_init(&dec, -1, ework, 10, NULL, NULL), T44_EARG);
}

int main(int argc, char **argv)
{
    int i, only = t_case_arg(argc, argv, 9);
    for (i = 0; i < 768; i++) pal[i] = (uint8_t)(i * 31);              /* here, for a case run alone too */
    if (T_CASE(only, 1)) { seed = 1; hand_case(); }
    if (T_CASE(only, 2)) { seed = 2; trips_case(0); }
    if (T_CASE(only, 3)) { seed = 3; trips_case(1); }
    if (T_CASE(only, 4)) { seed = 4; trips_case(2); }
    if (T_CASE(only, 5)) { seed = 5; trips_case(3); }
    if (T_CASE(only, 6)) { seed = 6; writer_case(); }
    if (T_CASE(only, 7)) { seed = 7; hostile_case(0); }
    if (T_CASE(only, 8)) { seed = 8; hostile_case(1); }
    if (T_CASE(only, 9)) { seed = 9; lies_case(); }
    free(dwork);
    T_REPORT("test_t44");
}
