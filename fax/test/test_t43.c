/* Colour and grey over bit planes (fax/t43.h): the headers of T.43's examples
 * and its Gray code table by hand, round trips whose planes are also taken
 * apart and decoded one by one with jbig.h, streams put together by the test
 * as another writer might, colours, and broken streams. What is printed is
 * the same on every target; the sums are of the streams. */
#include "test.h"
#include "t43.h"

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

/* ---- a page and a stream in memory ---- */

#define MAXW 700
#define MAXH 420
static int val[MAXH][MAXW][3];          /* the coded values */
static uint8_t strm[3000000];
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

static int ncomp_of(const t43_cfg *c) { return c->type == T43_LAB ? 3 : 1; }
static int bits_of(const t43_cfg *c, int i)
{
    return c->type == T43_CMYK1 ? 4 : c->type < T43_PAL8 ? 3 : c->bits[0] ? c->bits[i] : 8;
}
static int planes_of(const t43_cfg *c)
{
    int i, n = 0;
    for (i = 0; i < ncomp_of(c); i++) n += bits_of(c, i);
    return n;
}
static int wide_of(const t43_cfg *c)
{
    int i, w = 0;
    for (i = 0; i < ncomp_of(c); i++) if (bits_of(c, i) > 8) w = 1;
    return w;
}

/* row y as T43_RAW has it; octets */
static size_t raw_row(const t43_cfg *c, int y, uint8_t *o)
{
    int x, i, n = ncomp_of(c), wide = wide_of(c);
    size_t k = 0;
    for (x = 0; x < c->width; x++)
        for (i = 0; i < n; i++) {
            if (wide) o[k++] = (uint8_t)(val[y][x][i] >> 8);
            o[k++] = (uint8_t)val[y][x][i];
        }
    return k;
}

/* bit planes by hand: plane p of the pixel, in the order of 7.3.2.2 */
static int plane_bit(const t43_cfg *c, int p, int x, int y)
{
    int i = 0, b, v;
    while (p >= bits_of(c, i)) p -= bits_of(c, i++);
    b = bits_of(c, i) - 1 - p;
    v = val[y][x][i] >> b;
    return c->type < T43_GREY ? v & 1 : (v ^ v >> 1) & 1;       /* bit i with the one above it: 7.3.1.1 */
}

/* smooth with some noise, or text of a sort; within the bits and the palette */
static void draw(const t43_cfg *c, int h, int kind)
{
    int x, y, i, n = ncomp_of(c), run = 0, v = 0, lo;
    for (y = 0; y < h; y++)
        for (x = 0; x < c->width; x++)
            for (i = 0; i < n; i++) {
                long top = c->type == T43_PAL8 || c->type == T43_PAL12 ? c->entries : 1l << bits_of(c, i);
                if (kind == 0) v = 0;
                else if (kind == 1) v = (int)((x * (i + 1) + y * 2) * (long)top / 900 % top);
                else if (kind == 2) { lo = rnd(256); v = (int)(((long)rnd(256) << 8 | lo) % top); }
                else if (y % 5 && y) v = val[y-1][x][i];
                else if (!run--) { run = rnd(20); v = (int)(rnd(65536) % top); }
                val[y][x][i] = (int)(v % top);
            }
}

static t43_enc_t enc;
static int code(const t43_cfg *c, int h)
{
    static uint8_t row[6 * MAXW];
    size_t size = t43_enc_work(c);
    uint8_t *work = malloc(size ? size : 1);
    int y, r;
    nstrm = 0;
    CHECK_EQ_I(t43_enc_init(&enc, c, work, size - 1, put, NULL), size ? T43_ENOMEM : T43_EARG);
    CHECK_EQ_I(nstrm, 0);
    r = t43_enc_init(&enc, c, work, size, put, NULL);
    for (y = 0; y < h && !r; y++) {
        raw_row(c, y, row);
        r = t43_enc_row(&enc, row);
    }
    if (!r) r = t43_enc_end(&enc);
    free(work);
    return r;
}

static t43_dec_t dec;
static const t43_cfg *want;             /* what take_row compares with; NULL: nothing */
static long bad_rows, got_rows;
static uint8_t last_row[6 * T4_MAX_WIDTH];
static size_t row_size;
static void take_row(void *u, const uint8_t *row)
{
    static uint8_t o[6 * MAXW];
    long y = t43_dec_rows(&dec) - 1;
    (void)u;
    if (y != got_rows++) bad_rows++;
    if (row_size) memcpy(last_row, row, row_size);
    if (want && (y >= MAXH || memcmp(o, row, raw_row(want, (int)y, o)) != 0)) bad_rows++;
}

static uint8_t *dwork;
static int decode_in(t43_space space, const uint8_t *s, size_t n, int piece, long max_rows, size_t size)
{
    int r = 0;
    bad_rows = got_rows = 0;
    free(dwork);
    dwork = malloc(size ? size : 1);    /* neither past the pieces nor past work */
    CHECK_EQ_I(t43_dec_init(&dec, space, max_rows, dwork, size, take_row, NULL), 0);
    while (n && !r) {
        size_t k = (size_t)(piece > 1 ? 1 + rnd(piece) : 1);
        uint8_t *copy;
        if (k > n) k = n;
        copy = malloc(k);
        memcpy(copy, s, k);
        r = t43_dec_data(&dec, copy, k);
        free(copy);
        s += k; n -= k;
    }
    return r;
}
static size_t work_for(const t43_cfg *c, int h)
{
    long stripe = c->stripe ? c->stripe : 128;
    return t43_dec_work(c->width, c->plane_interleave || stripe > h ? h : stripe, planes_of(c),
                        c->entries * (c->type == T43_PAL12 ? 6 : 3));
}

/* ---- the stream taken apart ---- */

#define MAXSDE 2000
static struct { size_t at, n; } sde[MAXSDE];            /* with the ATMOVEs and the like before it */
static int nsde;
static size_t bih_at;
static void take_apart(const uint8_t *s, size_t n)
{
    size_t at = 2, from;
    nsde = 0;
    CHECK(s[0] == 0xff && s[1] == 0xa8);
    for (;;) {
        uint32_t len;
        int last;
        CHECK(s[at] == 0xff && (s[at+1] == 0xe1 || s[at+1] == 0xe3));
        if (s[at+1] == 0xe3) {
            len = (uint32_t)s[at+2] << 24 | (uint32_t)s[at+3] << 16 | (uint32_t)s[at+4] << 8 | s[at+5];
            last = 0;
        } else {
            len = (uint32_t)s[at+2] << 8 | s[at+3];
            last = s[at+9] == 255;
        }
        at += 2 + len;
        if (last || at + 10 > n) break;
    }
    bih_at = at;
    at += 20;
    for (from = at; at + 1 < n; at++) {
        if (s[at] != 0xff) continue;
        at++;
        if (s[at] == 6) at += 6;
        else if (s[at] == 5) { at += 4; from = at + 1; }        /* for all planes: not in one's part */
        else if (s[at] == 2 || s[at] == 3) {
            if (nsde == MAXSDE) { CHECK(!"too many stripes"); return; }
            sde[nsde].at = from;
            sde[nsde++].n = at + 1 - from;
            from = at + 1;
        } else if (s[at] == 0xa9) break;
    }
    CHECK_EQ_I(at + 1, n);
    CHECK_EQ_I(from + 2, n);
}

static jbig_dec_t one;
static int one_p, one_bad;
static const t43_cfg *one_c;
static void one_row(void *u, const uint8_t *row)
{
    int x, y = (int)jbig_dec_rows(&one);
    (void)u;
    for (x = 0; x < one_c->width; x++) if ((row[x >> 3] >> (7 - (x & 7)) & 1) != plane_bit(one_c, one_p, x, y)) { one_bad++; return; }
}

/* each plane by itself through jbig.h: its stripes in 7.3.2.2's order */
static void planes_check(const t43_cfg *c, int h)
{
    int planes = planes_of(c), s, stripes, i, k;
    uint8_t head[20];
    long l0 = c->stripe ? c->stripe : 128;
    if (l0 > h) l0 = h;
    stripes = (int)((h + l0 - 1) / l0);
    take_apart(strm, nstrm);
    CHECK_EQ_I(nsde, planes * stripes);
    CHECK_EQ_I(strm[bih_at + 2], planes);
    CHECK_EQ_I(strm[bih_at + 18], c->plane_interleave ? 2 : 3);
    if (nsde != planes * stripes) return;
    memcpy(head, strm + bih_at, 20);
    head[2] = 1; head[19] &= 0xdf;     /* the height is known here */
    head[8] = 0; head[9] = 0; head[10] = (uint8_t)(h >> 8); head[11] = (uint8_t)h;
    one_c = c;
    one_bad = 0;
    for (one_p = 0; one_p < planes; one_p++) {
        jbig_dec_init(&one, 0, one_row, NULL);
        CHECK_EQ_I(jbig_dec_data(&one, head, 20), 0);
        for (s = i = 0; s < stripes; s++) {
            k = c->plane_interleave ? one_p * stripes + s : s * planes + one_p;
            i = jbig_dec_data(&one, strm + sde[k].at, sde[k].n);
        }
        CHECK_EQ_I(i, 1);
    }
    CHECK_EQ_I(one_bad, 0);
}

/* ---- 1: by hand ---- */

static void hand_case(void)
{
    /* the example of 7.2.2.2: G4FAX0, 200 pels, JBIG, grey, 12 planes */
    static const uint8_t grey12[] = { 0xff,0xa8, 0xff,0xe1, 0,0x12, 0x47,0x34,0x46,0x41,0x58,0, 0x07,0xcd, 0,0xc8, 0, 0x20, 12,0,0,0 };
    static const uint8_t ecih[] = { 0xff,0xe1, 0,8, 0x47,0x33,0x46,0x41,0x58,0xff };
    /* and those of 7.2.2.4.1, Tables 4 and 5 */
    static const uint8_t pal4[] = { 0xff,0xe3, 0,0,2,0xd4, 0x47,0x33,0x46,0x41,0x58,3, 0,0, 0,0,0,0xec, 0xff,0x80,0x60, 0,0x80,0x60, 0x80,0x80,0x60 };
    static const uint8_t pal5[] = { 0xff,0xe3, 0,0,3,0x10, 0x47,0x33,0x46,0x41,0x58,3, 0,4, 0,0,0,0x80, 15,255,8,0,6,0, 0,0,8,0,6,0, 8,0,8,0,6,0 };
    /* Table 7 with 8 planes, 16 x 1, and what follows it */
    static const uint8_t bih[] = { 0,0,8,0, 0,0,0,16, 0,0,0,1, 0,0,0,1, 0,0, 3, 0 };
    static const uint8_t bih7[] = { 0,0,7,0, 0,0,0,16, 0,0,0,1, 0,0,0,1, 0,0, 3, 0 };
    /* Table 6: the four planes of 0 to 15, first bit the leftmost pixel */
    static const uint8_t gray[4][2] = { {0x00,0xff}, {0x0f,0xf0}, {0x3c,0x3c}, {0x66,0x66} };
    static uint8_t pal[128 * 6];
    t43_cfg c;
    int i, p;
    printf("by hand\n");
    CHECK_EQ_I(decode_in(T43_RAW, grey12, sizeof grey12, 7, 0, 1), 0);
    CHECK_EQ_I(t43_dec_info(&dec)->type, T43_GREY);
    CHECK_EQ_I(t43_dec_info(&dec)->bits[0], 12);
    CHECK_EQ_I(t43_dec_info(&dec)->planes, 12);
    CHECK_EQ_I(t43_dec_info(&dec)->res, 200);
    CHECK_EQ_I(t43_dec_end(&dec), T43_ETRUNC);

    memset(&c, 0, sizeof c);
    c.space = T43_RAW; c.type = T43_GREY; c.width = 16; c.height = 1;
    c.bits[0] = 12;
    draw(&c, 1, 0);
    CHECK_EQ_I(code(&c, 1), 0);
    for (i = 0; i < (int)sizeof grey12; i++) CHECK_EQ_I(strm[i], i == 7 ? '3' : grey12[i]);
    CHECK(!memcmp(strm + sizeof grey12, ecih, sizeof ecih));

    c.type = T43_PAL8; c.bits[0] = 8; c.entries = 236; c.palette = pal;
    memcpy(pal, pal4 + 18, 9);
    pal[705] = 220; pal[706] = 128; pal[707] = 220;
    CHECK_EQ_I(code(&c, 1), 0);
    CHECK_EQ_I(strm[17], 16);
    CHECK_EQ_I(strm[18], 8);
    CHECK(!memcmp(strm + 22, pal4, sizeof pal4));
    CHECK(!memcmp(strm + 22 + 18 + 705, "\334\200\334", 3));
    CHECK(!memcmp(strm + 22 + 18 + 708, ecih, sizeof ecih));
    CHECK(!memcmp(strm + 22 + 18 + 718, bih, sizeof bih));
    want = &c;
    CHECK_EQ_I(decode_in(T43_RAW, strm, nstrm, 50, 0, work_for(&c, 1)), 1);
    CHECK_EQ_I(t43_dec_info(&dec)->entries, 236);
    CHECK(!memcmp(t43_dec_info(&dec)->palette, pal, 708));

    c.type = T43_PAL12; c.bits[0] = 7; c.entries = 128;
    memcpy(pal, pal5 + 18, 18);
    CHECK_EQ_I(code(&c, 1), 0);
    CHECK_EQ_I(strm[17], 17);
    CHECK(!memcmp(strm + 22, pal5, sizeof pal5));
    CHECK(!memcmp(strm + 22 + 18 + 768 + 10, bih7, sizeof bih7));

    c.type = T43_GREY; c.bits[0] = 4; c.entries = 0; c.palette = NULL;
    for (i = 0; i < 16; i++) val[0][i][0] = i;
    CHECK_EQ_I(code(&c, 1), 0);
    for (p = 0; p < 4; p++) for (i = 0; i < 16; i++) CHECK_EQ_I(plane_bit(&c, p, i, 0), gray[p][i >> 3] >> (7 - (i & 7)) & 1);
    planes_check(&c, 1);
    CHECK_EQ_I(decode_in(T43_RAW, strm, nstrm, 50, 0, work_for(&c, 1)), 1);
    CHECK_EQ_I(bad_rows, 0);

    /* CIELAB's three numbers, as 7.2.2.2 has them for 7, 4 and 4 bits */
    c.type = T43_LAB; c.bits[0] = 7; c.bits[1] = c.bits[2] = 4;
    c.gamut[0] = 0; c.gamut[1] = 100; c.gamut[2] = 128; c.gamut[3] = 255; c.gamut[4] = -3; c.gamut[5] = 256;
    CHECK_EQ_I(t43_enc_init(&enc, &c, pal, 1, put, NULL), T43_ENOMEM);
    draw(&c, 1, 0);
    CHECK_EQ_I(code(&c, 1), 0);
    CHECK(!memcmp(strm + 17, "\60\7\4\4\0", 5));
    CHECK(!memcmp(strm + 22, "\377\341\0\24G3FAX\1\0\0\0\144\0\200\0\377\377\375\1\0\377\341\0\10", 26));
    CHECK_EQ_I(decode_in(T43_RAW, strm, nstrm, 50, 0, work_for(&c, 1)), 1);
    CHECK_EQ_I(t43_dec_info(&dec)->gamut[4], -3);
    CHECK_EQ_I(t43_dec_info(&dec)->gamut[5], 256);
    want = NULL;
}

/* ---- 2 to 5: round trips ---- */

static void trip(t43_cfg *c, int h, int kind, uint32_t *sum)
{
    draw(c, h, kind);
    CHECK_EQ_I(code(c, h), 0);
    *sum = sum_of(*sum, strm, nstrm);
    planes_check(c, h);
    want = c;
    CHECK_EQ_I(decode_in(T43_RAW, strm, nstrm, rnd(3) ? 1 + rnd(3000) : 1, 0, work_for(c, h)), 1);
    CHECK_EQ_I(t43_dec_end(&dec), 0);
    CHECK_EQ_I(bad_rows, 0);
    CHECK_EQ_I(got_rows, h);
    CHECK_EQ_I(t43_dec_info(&dec)->height, h);
    CHECK_EQ_I(t43_dec_info(&dec)->width, c->width);
    CHECK_EQ_I(t43_dec_info(&dec)->plane_interleave, c->plane_interleave && planes_of(c) > 1);
    want = NULL;
}

static uint8_t palette[65536 * 6];
static void trips_case(int which)
{
    static const char *const name[4] = { "one bit a colour, palettes", "grey", "CIELAB", "large palettes, wide rows" };
    int n, i, times = which == 3 ? PART(4, 1) : PART(40, 6);
    uint32_t sum = SUM0;
    printf("round trips: %s\n", name[which]);
    for (i = 0; i < (int)sizeof palette; i++) palette[i] = (uint8_t)(i % 2 ? i * 7 : i % 16);
    for (n = 0; n < times; n++) {
        t43_cfg c;
        int h = 1 + rnd(which == 2 ? 60 : 150), kind;
        memset(&c, 0, sizeof c);
        c.space = T43_RAW;
        c.width = 1 + rnd(n % 4 ? 90 : 300);
        c.height = n % 3 ? h : 0;
        c.stripe = n % 5 == 0 ? 0 : 1 + rnd(40);
        c.plane_interleave = c.height && rnd(2);
        c.two_line = rnd(2);
        c.tp = rnd(2);
        c.mx = n % 4 == 1 ? 1 + rnd(20) : 0;
        c.res = n % 2 ? 400 : 0;
        if (which == 0) {
            static const t43_type t[5] = { T43_RGB1, T43_CMY1, T43_CMYK1, T43_PAL8, T43_PAL12 };
            c.type = t[n % 5];
            if (c.type >= T43_PAL8) {
                c.bits[0] = 1 + rnd(10);
                c.entries = 1 + rnd(1 << c.bits[0]);
                c.palette = palette;
            }
        } else if (which == 1) {
            c.type = T43_GREY;
            c.bits[0] = 1 + n % 12;
        } else if (which == 2) {
            c.type = T43_LAB;
            if (n % 4) for (i = 0; i < 3; i++) c.bits[i] = 1 + rnd(12);
            if (n % 4 == 3) c.bits[0] = c.bits[1] = c.bits[2] = 12;             /* all 36 planes */
        } else {
            c.type = n % 2 ? T43_PAL8 : T43_PAL12;
            c.bits[0] = 13 + n;
            c.entries = n ? 1l << c.bits[0] : 5000;
            c.palette = palette;
            c.width = MAXW;
            h = 30;
            c.height = h;
        }
        kind = rnd(4);
        if (h > MAXH) h = MAXH;
        trip(&c, h, kind, &sum);
        if (which == 3) CHECK(!memcmp(t43_dec_info(&dec)->palette, palette, (size_t)c.entries * (n % 2 ? 3 : 6)));
    }
    /* stripes that end with the page, height not known */
    if (which == 1) for (n = 1; n < 5; n++) {
        t43_cfg c;
        memset(&c, 0, sizeof c);
        c.space = T43_RAW; c.type = T43_GREY; c.bits[0] = 3; c.width = 33; c.stripe = 8;
        trip(&c, 8 * n, 2, &sum);
        trip(&c, 8 * n + 1, 0, &sum);
        c.stripe = 0;
        trip(&c, 128 * (n % 3 + 1), 3, &sum);
    }
    printf("  the streams: %08lx\n", (unsigned long)sum);
}

/* ---- 6: another writer ---- */

/* the stripes of each plane, coded by jbig.h with things t43.c does not do */
static uint8_t part[8][30000];
static size_t npart[8];
static int part_p;
static void part_put(void *u, const uint8_t *p, size_t n)
{
    (void)u;
    if (npart[part_p] + n > sizeof part[0]) { CHECK(!"part too long"); return; }
    memcpy(part[part_p] + npart[part_p], p, n);
    npart[part_p] += n;
}

static void entry0(int m, int type, int bits) { w16(0xffe1); w16(18); put(NULL, (const uint8_t *)"G", 1); w8(m); put(NULL, (const uint8_t *)"FAX\0", 4); w16(1997); w16(300); w8(0); w8(type); w8(bits); w8(0); w16(0); }
static void entry_end(void) { w16(0xffe1); w16(8); put(NULL, (const uint8_t *)"G3FAX\377", 6); }

/* the next stripe of a plane, without its end if cut */
static size_t stripe_at[8];
static void stripe_put(int p, int cut)
{
    size_t from = stripe_at[p], at = from;
    while (at + 1 < npart[p]) {
        if (part[p][at] == 0xff) {
            int m = part[p][at+1];
            at += m == 6 ? 8 : 2;
            if (m == 2 || m == 3) break;
        } else at++;
    }
    put(NULL, part[p] + from, at - from - (cut ? 2 : 0));
    stripe_at[p] = at;
}

/* how: 0 height known, 1 NEWLEN and one empty stripe at the end, 2 an empty
 * one for each plane, 3 NEWLEN before the last stripe's first plane, 4 before
 * its third, 5 inside its second, before SDNORM */
static void foreign(t43_cfg *c, int h, int how, int plane_order, int reset)
{
    int p, s, planes = planes_of(c), stripes = (int)((h + c->stripe - 1) / c->stripe), y, x;
    static jbig_enc_t e;
    for (p = 0; p < planes; p++) {
        jbig_cfg j;
        memset(&j, 0, sizeof j);
        j.width = c->width; j.height = h; j.stripe = c->stripe; j.mx = c->mx; j.tp = c->tp; j.reset = reset;
        part_p = p;
        npart[p] = 0;
        CHECK_EQ_I(jbig_enc_init(&e, &j, part_put, NULL), 0);
        for (y = 0; y < h; y++) {
            uint8_t row[MAXW / 8 + 1];
            memset(row, 0, sizeof row);
            for (x = 0; x < c->width; x++) if (plane_bit(c, p, x, y)) row[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
            CHECK_EQ_I(jbig_enc_row(&e, row), 0);
        }
        CHECK_EQ_I(jbig_enc_end(&e), 0);
        stripe_at[p] = 20;
    }
    nstrm = 0;
    w16(0xffa8);
    entry0('4', T43_GREY, planes);
    w16(0xffe1); w16(9); put(NULL, (const uint8_t *)"G3FAX\7x", 7);             /* unknown ones */
    w16(0xffe3); w32(1010); put(NULL, (const uint8_t *)"Other!", 6); for (x = 0; x < 1000; x++) w8(255);
    w16(0xffe1); w16(12); put(NULL, (const uint8_t *)"G4FAX\2\0D65", 10);
    entry_end();
    w16(0); w8(planes); w8(0);
    w32((uint32_t)c->width);
    /* the planes' ends must be known if plane 0 has no NEWLEN */
    w32(how == 4 && plane_order ? (uint32_t)(stripes * c->stripe) : how ? 0xffffffffu : (uint32_t)h);
    w32((uint32_t)c->stripe);
    w8(c->mx); w8(0); w8(plane_order ? 2 : 3); w8((how ? 0x20 : 0) | (c->tp ? 8 : 0));
#define LEN(n) do { w16(0xff05); w32((uint32_t)(n)); } while (0)
    for (y = 0; y < planes * stripes; y++) {
        s = plane_order ? y % stripes : y / planes;
        p = plane_order ? y / stripes : y % planes;
        if (s == stripes - 1 && ((how == 3 && p == 0) || (how == 4 && p == 2))) LEN(h);
        if (y % 3 == 1) { w16(0xff07); w32(3); w8(255); w8(2); w8(255); }       /* a comment */
        stripe_put(p, how == 5 && s == stripes - 1 && p == 1);
        if (how == 5 && s == stripes - 1 && p == 1) { LEN(h); w16(0xff02); }
        if (plane_order && (how == 1 || how == 2) && s == stripes - 1 && p == 0) { LEN(h); w16(0xff02); }
    }
    if (!plane_order && (how == 1 || how == 2)) {
        LEN(h);
        for (p = 0; p < (how == 1 ? 1 : planes); p++) w16(0xff02);
    }
    w16(0xffa9);
}

static void foreign_case(void)
{
    int n, how, times = PART(20, 3);
    uint32_t sum = SUM0;
    printf("another writer\n");
    for (n = 0; n < times; n++)
        for (how = 0; how < 6; how++) {
            t43_cfg c;
            int h = 1 + rnd(60), order = how < 5 && rnd(2), reset = rnd(2), stripe = 1 + rnd(20), size;
            memset(&c, 0, sizeof c);
            c.space = T43_RAW; c.type = T43_GREY;
            c.bits[0] = 3 + rnd(6);
            c.width = 1 + rnd(200);
            c.stripe = stripe;
            c.mx = rnd(2) ? 16 : 0;
            c.tp = rnd(2);
            draw(&c, h, n % 5 ? 1 + rnd(3) : 0);
            foreign(&c, h, how, order, reset);
            sum = sum_of(sum, strm, nstrm);
            c.plane_interleave = order;
            want = &c;
            CHECK_EQ_I(decode_in(T43_RAW, strm, nstrm, 1 + rnd(500), 0, work_for(&c, h)), 1);
            CHECK_EQ_I(bad_rows, 0);
            CHECK_EQ_I(got_rows, h);
            CHECK_EQ_I(t43_dec_info(&dec)->height, h);
            CHECK_EQ_I(t43_dec_info(&dec)->res, 300);
            CHECK(!memcmp(t43_dec_info(&dec)->illum, "\0D65", 4));
            /* without the end marker: whole, if all is there */
            CHECK_EQ_I(decode_in(T43_RAW, strm, nstrm - 2, 1 + rnd(500), 0, work_for(&c, h)), 0);
            CHECK_EQ_I(t43_dec_end(&dec), 0);
            CHECK_EQ_I(got_rows, h);
            CHECK_EQ_I(bad_rows, 0);
            /* one row of memory too few */
            size = (int)work_for(&c, h) - (int)(5 * c.width + 1);
            if ((order ? h : h < stripe ? h : stripe) > 1) {
                int r = decode_in(T43_RAW, strm, nstrm, 1 + rnd(500), 0, (size_t)size);
                CHECK_EQ_I(r, T43_ENOMEM);
                CHECK_EQ_I(bad_rows, 0);
            }
            want = NULL;
        }
    printf("  the streams: %08lx\n", (unsigned long)sum);
}

/* ---- 7: colours ---- */

static int one_pixel(t43_cfg *c, int a, int b, int d, uint8_t *px)       /* its coded values to sRGB */
{
    c->space = T43_RAW;
    c->width = c->height = 1;
    val[0][0][0] = a; val[0][0][1] = b; val[0][0][2] = d;
    CHECK_EQ_I(code(c, 1), 0);
    row_size = c->type == T43_GREY ? 1 : 3;
    CHECK_EQ_I(decode_in(T43_SRGB, strm, nstrm, 100, 0, work_for(c, 1)), 1);
    memcpy(px, last_row, row_size);
    row_size = 0;
    return px[0];
}

static void colour_case(void)
{
    static const int16_t all[6] = { 0, 100, 128, 255, 128, 255 };
    t43_cfg c;
    uint8_t px[3];
    int n, i, k;
    printf("colours\n");
    memset(&c, 0, sizeof c);
    /* Tables 1 to 3: C or R is the top bit */
    for (n = 0; n < 16; n++) {
        if (n < 8) {
            c.type = T43_RGB1;
            one_pixel(&c, n, 0, 0, px);
            for (i = 0; i < 3; i++) CHECK_EQ_I(px[i], n & 4 >> i ? 255 : 0);
            c.type = T43_CMY1;
            one_pixel(&c, n, 0, 0, px);
            for (i = 0; i < 3; i++) CHECK_EQ_I(px[i], n & 4 >> i ? 0 : 255);
        }
        c.type = T43_CMYK1;
        one_pixel(&c, n, 0, 0, px);
        for (i = 0; i < 3; i++) CHECK_EQ_I(px[i], n & 1 || n & 8 >> i ? 0 : 255);
    }
    /* grey of any depth: its ends, and a half in the middle of L*: 119 (L* 50) */
    c.type = T43_GREY;
    for (n = 1; n <= 12; n++) {
        c.bits[0] = n;
        CHECK_EQ_I(one_pixel(&c, 0, 0, 0, px), 0);
        CHECK_EQ_I(one_pixel(&c, (1 << n) - 1, 0, 0, px), 255);
        if (n > 5) CHECK_NEAR(one_pixel(&c, 1 << (n - 1), 0, 0, px), 119, n == 6 ? 3 : n < 9 ? 2 : 1);
    }
    /* CIELAB: a* = b* = 0 is grey, by T.42's offsets, from 3 bits on (2^(n-3)) */
    c.type = T43_LAB;
    for (n = 3; n <= 12; n++) {
        int white = (1 << n) - 1, a0 = 1 << (n - 1), b0 = (1 << (n - 2)) + (1 << (n - 3));
        c.bits[0] = c.bits[1] = c.bits[2] = n;
        one_pixel(&c, white, a0, b0, px);
        for (i = 0; i < 3; i++) CHECK_EQ_I(px[i], 255);
        one_pixel(&c, white / 2, a0, b0, px);
        CHECK(abs(px[0] - px[1]) <= 1 && abs(px[1] - px[2]) <= 1);
    }
    /* and with unlike depths, and a gamut of its own: L* 60, a* 40, b* -30 all three ways */
    for (n = 0; n < 3; n++) {
        static const int depth[3][3] = { { 8, 8, 8 }, { 12, 11, 10 }, { 9, 12, 12 } };
        static const int16_t own[6] = { 0, 100, 100, 160, 140, 180 };
        int v[3], q;
        for (k = 0; k < 2; k++) {
            memcpy(c.bits, depth[n], sizeof c.bits);
            memset(c.gamut, 0, sizeof c.gamut);
            if (k) memcpy(c.gamut, own, sizeof own);
            for (i = 0; i < 3; i++) {
                static const int lab[3] = { 60, 40, -30 }, off[3] = { 0, 128, 96 }, range[3] = { 100, 170, 200 };
                int o = k ? own[2*i] : off[i], r = k ? own[2*i+1] : range[i], max = (1 << depth[n][i]) - 1;
                q = lab[i] * max * 2 + (lab[i] < 0 ? -r : r);
                v[i] = q / (2 * r) + o * (1 << depth[n][i]) / 256;
            }
            one_pixel(&c, v[0], v[1], v[2], px);
            CHECK_NEAR(px[0], 193, 2);  /* worked out with floating point from T.42 and Bradford's matrix */
            CHECK_NEAR(px[1], 117, 2);
            CHECK_NEAR(px[2], 199, 2);
        }
    }
    memset(c.gamut, 0, sizeof c.gamut);
    /* sRGB in, sRGB out: how far off at the worst. With a gamut that all of
     * sRGB is in: T.42's own ends at a b* of -75, blue is at -112 */
    memcpy(c.gamut, all, sizeof all);
    for (n = 0; n < 5; n++) {
        static const int depth[5][3] = { { 5, 5, 5 }, { 7, 6, 6 }, { 8, 8, 8 }, { 10, 10, 10 }, { 12, 12, 12 } };
        static const int most[5] = { 62, 41, 11, 3, 1 };
        static uint8_t in[3 * 216];
        int worst = 0, w2 = 0;
        size_t size;
        uint8_t *w;
        for (i = 0; i < 648; i++) in[i] = (uint8_t)(51 * (i % 3 == 0 ? i / 3 / 36 : i % 3 == 1 ? i / 18 % 6 : i / 3 % 6));
        c.space = T43_SRGB;
        c.width = 216; c.height = 1;
        memcpy(c.bits, depth[n], sizeof c.bits);
        for (k = 0; k < 2; k++) {
            c.type = k ? T43_GREY : T43_LAB;
            nstrm = 0;
            size = t43_enc_work(&c);
            w = malloc(size);
            CHECK_EQ_I(t43_enc_init(&enc, &c, w, size, put, NULL), 0);
            CHECK_EQ_I(t43_enc_row(&enc, in), 0);
            CHECK_EQ_I(t43_enc_end(&enc), 0);
            free(w);
            row_size = k ? 216 : 648;
            CHECK_EQ_I(decode_in(T43_SRGB, strm, nstrm, 1000, 0, work_for(&c, 1)), 1);
            for (i = 0; i < (int)row_size; i++) {
                int e = abs(in[i] - last_row[i]);
                if (k) { if (e > w2) w2 = e; } else if (e > worst) worst = e;
            }
            row_size = 0;
        }
        printf("  %d %d %d bits: off by %d at the most, grey by %d\n", depth[n][0], depth[n][1], depth[n][2], worst, w2);
        CHECK(worst <= most[n]);
        CHECK(w2 <= most[n]);
    }
    /* a palette of sRGB */
    for (k = 0; k < 2; k++) {
        static uint8_t pal[8 * 3], idx[8];
        size_t size;
        uint8_t *w;
        for (i = 0; i < 8; i++) for (n = 0; n < 3; n++) pal[3*i+n] = i >> n & 1 ? 230 : 40;
        for (i = 0; i < 8; i++) idx[i] = (uint8_t)(7 - i);
        memset(&c, 0, sizeof c);
        c.space = T43_SRGB; c.type = k ? T43_PAL12 : T43_PAL8; c.bits[0] = 3; c.width = 8; c.height = 1; c.entries = 8; c.palette = pal;
        memcpy(c.gamut, all, sizeof all);
        nstrm = 0;
        size = t43_enc_work(&c);
        w = malloc(size);
        CHECK_EQ_I(t43_enc_init(&enc, &c, w, size, put, NULL), 0);
        CHECK_EQ_I(t43_enc_row(&enc, idx), 0);
        CHECK_EQ_I(t43_enc_end(&enc), 0);
        free(w);
        row_size = 24;
        CHECK_EQ_I(decode_in(T43_SRGB, strm, nstrm, 1000, 0, work_for(&c, 1)), 1);
        row_size = 0;
        for (i = 0; i < 24; i++) CHECK_NEAR(last_row[i], pal[3 * (7 - i / 3) + i % 3], k ? 2 : 5);
        for (i = 0; i < 24; i++) CHECK_NEAR(t43_dec_info(&dec)->palette[i], pal[i], k ? 2 : 5);
        if (k) {                        /* what is above the 12 bits does not count */
            uint8_t was[24];
            memcpy(was, t43_dec_info(&dec)->palette, 24);
            for (i = 0; i < 48; i += 2) strm[62 + i] |= 0xf0;           /* after G3FAX0, G3FAX1 and 18 octets */
            CHECK_EQ_I(decode_in(T43_SRGB, strm, nstrm, 1000, 0, work_for(&c, 1)), 1);
            CHECK(!memcmp(was, t43_dec_info(&dec)->palette, 24));
        }
    }
}

/* ---- 8 and 9: broken streams ---- */

static void hostile_case(int noise)
{
    int n, i, counts[7], times = noise ? PART(6000, 300) : PART(60, 6);
    static uint8_t copy[60000];
    size_t size;
    printf("broken streams: %s\n", noise ? "octets changed" : "cut short");
    memset(counts, 0, sizeof counts);
    for (n = 0; n < times; n++) {
        t43_cfg c;
        int h = 1 + rnd(20), r;
        size_t work;
        memset(&c, 0, sizeof c);
        c.space = T43_RAW;
        c.type = n % 3 == 0 ? T43_LAB : n % 3 == 1 ? T43_PAL8 : T43_GREY;
        c.bits[0] = 1 + rnd(5); c.bits[1] = 1 + rnd(5); c.bits[2] = 1 + rnd(5);
        c.width = 1 + rnd(40);
        c.height = rnd(2) ? h : 0;
        c.stripe = 1 + rnd(9);
        c.plane_interleave = c.height && rnd(2);
        c.tp = rnd(2);
        c.mx = rnd(2) ? 8 : 0;
        if (c.type == T43_PAL8) { c.entries = 1 + rnd(1 << c.bits[0]); c.palette = palette; }
        draw(&c, h, rnd(4));
        CHECK_EQ_I(code(&c, h), 0);
        if (nstrm > sizeof copy) { CHECK(!"too long"); return; }
        size = nstrm;
        memcpy(copy, strm, size);
        work = work_for(&c, h);
        if (!noise) {                   /* whole rows, and never more than the page has */
            size_t cut;
            want = &c;
            for (cut = 0; cut < size - 2; cut += (size_t)(1 + rnd(3))) {
                r = decode_in(T43_RAW, copy, cut, 1 + rnd(200), 0, work);
                CHECK_EQ_I(r, 0);
                CHECK_EQ_I(bad_rows, 0);
                want = NULL;            /* the last stripe's rows may be anyone's now */
                r = t43_dec_end(&dec);
                CHECK(r == T43_ETRUNC || (r == T43_EDATA && c.type == T43_PAL8) || (r == T43_ENOMEM && !c.height) || (r == 0 && cut >= size - 8));
                want = &c;
            }
            want = NULL;
            continue;
        }
        for (i = 1 + rnd(3); i; i--) {
            int at = rnd(n % 2 ? (int)size : size < 90 ? (int)size : 90), v = rnd(256);
            copy[at] = (uint8_t)(rnd(3) ? copy[at] ^ 1 << (v & 7) : v);
        }
        i = rnd(2);
        r = decode_in(i ? T43_RAW : T43_SRGB, copy, size, 1 + rnd(200), 300, work);
        if (!r) r = t43_dec_end(&dec);
        CHECK(r <= 1 && r >= T43_EABORT && r != T43_EARG);
        CHECK(t43_dec_rows(&dec) <= 300);
        counts[r > 0 ? 0 : -r]++;
        if (r != T43_ETRUNC) CHECK_EQ_I(t43_dec_data(&dec, copy, 1), r < 0 ? r : 1);        /* it stays */
    }
    if (noise) printf("  whole %d, no memory %d, broken %d, not taken %d, cut short %d, given up %d\n",
                      counts[0], counts[2], counts[3], counts[4], counts[5], counts[6]);
}

/* ---- 10: lies, one at a time, and calls that are wrong ---- */

static void lies_case(void)
{
    static uint8_t good[4000], s[4000], pal[12], w[60000];
    static const uint8_t row[20];       /* index 0 */
    t43_cfg c, d;
    size_t n, work;
    int i;
    printf("lies\n");
    memset(&c, 0, sizeof c);
    c.space = T43_RAW; c.type = T43_PAL8; c.bits[0] = 2; c.entries = 4; c.palette = pal;
    c.width = 20; c.height = 10; c.stripe = 5;
    draw(&c, 10, 2);
    CHECK_EQ_I(code(&c, 10), 0);
    n = nstrm;
    memcpy(good, strm, n);
    work = work_for(&c, 10);
    CHECK_EQ_I(decode_in(T43_RAW, good, n, 30, 10, work), 1);
    CHECK_EQ_I(t43_dec_data(&dec, good, 5), 1);
    CHECK_EQ_I(decode_in(T43_RAW, good, n, 30, 9, work), T43_EDATA);            /* more rows than allowed */
    for (i = 0; i < 100; i++) CHECK_EQ_I(decode_in(T43_RAW, good, n, 300, 0, (work - 101) * (size_t)i / 99), T43_ENOMEM);
    for (i = 0; i < 100; i++) CHECK_EQ_I(decode_in(T43_RAW, good, n, 300, 0, 2 * sizeof(jbig_dec_t) + (size_t)i / 4), T43_ENOMEM);
    /* G3FAX0 is at 2, the palette at 22, ECIH at 52, JBIG's header at 62 */
#define LIE(at, v, err) do { memcpy(s, good, n); s[at] = (uint8_t)(v); CHECK_EQ_I(decode_in(T43_RAW, s, n, 30, 1000, work), err); } while (0)
    LIE(0, 0, T43_EDATA); LIE(1, 0xd8, T43_EDATA); LIE(2, 0, T43_EDATA); LIE(3, 0xe2, T43_EDATA);
    LIE(5, 7, T43_EDATA); LIE(5, 17, T43_EDATA); LIE(6, 'g', T43_EDATA); LIE(7, '5', T43_EDATA); LIE(7, '4', 1);
    LIE(11, 1, T43_EDATA);              /* G3FAX1 first */
    LIE(12, 8, 1);                      /* another year */
    LIE(16, 1, T43_EUNSUP);             /* a coding method that is "for further study" */
    LIE(17, 3, T43_EUNSUP); LIE(17, 49, T43_EUNSUP);
    LIE(17, 0, T43_EDATA);              /* RGB has 3 planes */
    LIE(17, 17, T43_EDATA);             /* the palette has 8 bits */
    LIE(17, 48, T43_EDATA);             /* a* of no bits */
    LIE(17, 32, 1);                     /* grey: a palette is of no use, but does no harm */
    LIE(18, 0, T43_EDATA); LIE(18, 17, T43_EDATA); LIE(18, 1, T43_EDATA);       /* 4 colours in 1 bit */
    LIE(18, 3, T43_ENOMEM);             /* no room for a third plane's coder */
    CHECK_EQ_I(decode_in(T43_RAW, s, n, 30, 1000, 2 * work), T43_EDATA);        /* and JBIG's header has two */
    LIE(19, 1, T43_EDATA); LIE(21, 1, T43_EDATA);
    LIE(24, 255, T43_EDATA); LIE(27, 27, T43_EDATA); LIE(27, 29, T43_EDATA); LIE(27, 15, T43_EDATA); LIE(27, 9, T43_EDATA);
    LIE(33, 4, T43_EDATA);              /* no palette, then */
    LIE(35, 4, T43_EDATA);              /* 12 bits a component */
    LIE(39, 5, T43_EDATA); LIE(39, 0, T43_EDATA); LIE(36, 1, T43_EDATA);
    LIE(55, 9, T43_EUNSUP); LIE(61, 1, T43_EDATA);
    LIE(62, 1, T43_EDATA); LIE(63, 1, T43_EUNSUP); LIE(64, 3, T43_EDATA); LIE(64, 0, T43_EDATA); LIE(64, 255, T43_EDATA);
    LIE(66, 1, T43_EUNSUP); LIE(69, 0, T43_EDATA); LIE(73, 0, T43_EDATA); LIE(77, 0, T43_EDATA);
    LIE(68, 1, T43_ENOMEM);             /* wider */
    LIE(72, 4, T43_EDATA);              /* more rows than allowed */
    LIE(73, 11, T43_EDATA);             /* one that never comes */
    LIE(77, 10, T43_EDATA);             /* a stripe that is higher; row and slack have room for it */
    CHECK_EQ_I(decode_in(T43_RAW, s, n, 30, 1000, work - 100), T43_ENOMEM);
    LIE(78, 128, T43_EDATA); LIE(79, 1, T43_EUNSUP);
    LIE(80, 0, T43_EUNSUP); LIE(80, 4, T43_EUNSUP); LIE(80, 7, T43_EUNSUP); LIE(80, 11, 1);
    LIE(80, 2, 1);                      /* plane interleave: the page must fit */
    CHECK_EQ_I(decode_in(T43_RAW, s, n, 30, 1000, work - 100), T43_ENOMEM);
    LIE(81, 6, T43_EUNSUP);
    LIE(n - 1, 0xaa, T43_EDATA); LIE(n - 1, 4, T43_EABORT);
    LIE(39, 3, T43_EDATA);
    memcpy(s, good, n);                 /* an index past the end: the third colour is the last */
    s[27] = 25; s[39] = 3;
    memmove(s + 49, s + 52, n - 52);
    CHECK_EQ_I(decode_in(T43_RAW, s, n - 3, 30, 0, work), T43_EDATA);
    memcpy(s, good, 22);                /* G3FAX0 twice; none; no planes */
    memcpy(s + 22, good + 2, 20);
    CHECK_EQ_I(decode_in(T43_RAW, s, 42, 30, 0, work), T43_EDATA);
    memcpy(s + 2, good + 52, 10);
    CHECK_EQ_I(decode_in(T43_RAW, s, 12, 30, 0, work), T43_EDATA);
    memcpy(s, good, 82);
    s[82] = 0xff; s[83] = 0xa9;
    CHECK_EQ_I(decode_in(T43_RAW, s, 84, 30, 0, work), T43_EDATA);
    CHECK_EQ_I(decode_in(T43_RAW, good, 0, 30, 0, work), 0);
    CHECK_EQ_I(t43_dec_end(&dec), T43_ETRUNC);
    memcpy(s, good, 52);                /* two palettes */
    memcpy(s + 52, good + 22, n - 22);
    CHECK_EQ_I(decode_in(T43_RAW, s, n + 30, 30, 0, 2 * work), T43_EDATA);
    memcpy(s, good, 22);                /* one with the short length: not known, so there is none */
    s[22] = 0xff; s[23] = 0xe1; s[24] = 0; s[25] = 26;
    memcpy(s + 26, good + 28, n - 28);
    CHECK_EQ_I(decode_in(T43_RAW, s, n - 2, 30, 0, work), T43_EDATA);
    for (i = 0; i < 2; i++) {           /* after the last stripe: an ATMOVE and a NEWLEN have nothing to change */
        c.plane_interleave = i;
        CHECK_EQ_I(code(&c, 10), 0);
        memcpy(s, strm, nstrm - 2);
        memcpy(s + nstrm - 2, "\377\6\0\0\0\0\5\0\377\5\0\0\0\7\377\251", 16);
        want = &c;
        CHECK_EQ_I(decode_in(T43_RAW, s, nstrm + 14, 30, 0, work_for(&c, 10)), 1);
        CHECK_EQ_I(bad_rows, 0);
        want = NULL;
    }
    c.plane_interleave = 0;
    memcpy(s, good, 82);
    s[82] = 0xff; s[83] = 0xa9;
    /* NEWLEN: only if the header allows it, and never longer */
    s[82] = 0xff; s[83] = 5; s[84] = s[85] = s[86] = 0; s[87] = 5;
    CHECK_EQ_I(decode_in(T43_RAW, s, 88, 30, 0, work), T43_EDATA);
    s[81] |= 0x20;
    CHECK_EQ_I(decode_in(T43_RAW, s, 88, 30, 0, work), 0);
    s[87] = 11;
    CHECK_EQ_I(decode_in(T43_RAW, s, 88, 30, 0, work), T43_EDATA);
    s[87] = 0;
    CHECK_EQ_I(decode_in(T43_RAW, s, 88, 30, 0, work), T43_EDATA);
    /* 65535 rows announced, in one stripe: as many as there is room for */
    c.height = 0; c.stripe = 65535;
    CHECK_EQ_I(t43_enc_work(&c) > 65535u * 6, 1);
    c.height = 10;
    c.stripe = 65535;
    CHECK_EQ_I(code(&c, 10), 0);
    memcpy(s, strm, nstrm);
    s[62 + 8] = s[62 + 9] = s[62 + 10] = s[62 + 11] = 255;
    s[62 + 14] = s[62 + 15] = 255;
    s[62 + 19] |= 0x20;
    memmove(s + 88, s + 82, nstrm - 82);
    s[82] = 0xff; s[83] = 5; s[84] = s[85] = s[86] = 0; s[87] = 10;
    want = &c;
    CHECK_EQ_I(decode_in(T43_RAW, s, nstrm + 6, 30, 0, t43_dec_work(20, 10, 2, 12)), 1);
    CHECK_EQ_I(bad_rows, 0);
    CHECK_EQ_I(decode_in(T43_RAW, s, nstrm + 6, 30, 0, t43_dec_work(20, 9, 2, 12) - 100), T43_ENOMEM);
    want = NULL;

    c.stripe = 5;
    work = t43_enc_work(&c);
    CHECK(work && work <= sizeof w);
#define BAD(field, v) do { d = c; d.field = (v); CHECK_EQ_I(t43_enc_work(&d), 0); \
        CHECK_EQ_I(t43_enc_init(&enc, &d, w, sizeof w, put, NULL), T43_EARG); } while (0)
    nstrm = 0;
    BAD(space, (t43_space)2); BAD(type, (t43_type)3); BAD(type, (t43_type)31); BAD(type, T43_LAB);
    BAD(width, 0); BAD(width, T4_MAX_WIDTH + 1); BAD(height, -1); BAD(stripe, -1);
    BAD(bits[0], 17); BAD(bits[0], -1); BAD(bits[0], 1); BAD(entries, 0); BAD(entries, 5); BAD(palette, NULL); BAD(res, 65536);
    d = c; d.mx = 128;
    CHECK_EQ_I(t43_enc_init(&enc, &d, w, sizeof w, put, NULL), T43_EARG);
    d = c; d.gamut[1] = -1;
    CHECK_EQ_I(t43_enc_init(&enc, &d, w, sizeof w, put, NULL), T43_EARG);
    d = c; d.height = 0; d.plane_interleave = 1;
    CHECK_EQ_I(t43_enc_work(&d), 0);
    CHECK_EQ_I(t43_enc_work(NULL), 0);
    CHECK_EQ_I(t43_enc_init(&enc, &c, w, work - 1, put, NULL), T43_ENOMEM);
    CHECK_EQ_I(t43_enc_init(&enc, &c, NULL, work, put, NULL), T43_EARG);
    CHECK_EQ_I(t43_enc_init(&enc, &c, w, work, NULL, NULL), T43_EARG);
    CHECK_EQ_I(nstrm, 0);
    d = c; d.height = 2; d.entries = 3;
    CHECK_EQ_I(t43_enc_init(&enc, &d, w, work, put, NULL), 0);
    CHECK_EQ_I(t43_enc_end(&enc), T43_EARG);
    memcpy(s, row, 20);
    s[19] = 3;
    CHECK_EQ_I(t43_enc_row(&enc, s), T43_EARG);
    s[19] = 2;
    CHECK_EQ_I(t43_enc_row(&enc, s), 0);
    CHECK_EQ_I(t43_enc_row(&enc, NULL), T43_EARG);
    CHECK_EQ_I(t43_enc_end(&enc), T43_EARG);
    CHECK_EQ_I(t43_enc_row(&enc, row), 0);
    CHECK_EQ_I(t43_enc_row(&enc, row), T43_EARG);
    CHECK_EQ_I(t43_enc_end(&enc), 0);
    CHECK_EQ_I(t43_enc_end(&enc), T43_EARG);
    CHECK_EQ_I(t43_dec_work(0, 1, 1, 0), 0);
    CHECK_EQ_I(t43_dec_work(20, 1, 37, 0), 0);
    CHECK_EQ_I(t43_dec_work(20, 0, 1, 0), 0);
    CHECK_EQ_I(t43_dec_init(&dec, T43_RAW, 0, NULL, 10, NULL, NULL), T43_EARG);
    CHECK_EQ_I(t43_dec_init(&dec, T43_RAW, -1, w, 10, NULL, NULL), T43_EARG);
    CHECK_EQ_I(t43_dec_init(&dec, (t43_space)5, 0, w, 10, NULL, NULL), T43_EARG);
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, 10);
    if (T_CASE(only, 1)) { seed = 1; hand_case(); }
    if (T_CASE(only, 2)) { seed = 2; trips_case(0); }
    if (T_CASE(only, 3)) { seed = 3; trips_case(1); }
    if (T_CASE(only, 4)) { seed = 4; trips_case(2); }
    if (T_CASE(only, 5)) { seed = 5; trips_case(3); }
    if (T_CASE(only, 6)) { seed = 6; foreign_case(); }
    if (T_CASE(only, 7)) { seed = 7; colour_case(); }
    if (T_CASE(only, 8)) { seed = 8; hostile_case(0); }
    if (T_CASE(only, 9)) { seed = 9; hostile_case(1); }
    if (T_CASE(only, 10)) { seed = 10; lies_case(); }
    free(dwork);
    T_REPORT("test_t43");
}
