/* The JBIG coder (fax/jbig.h): T.82's own test sequences (clause 7), round
 * trips over sizes and options, streams of a writer of the test's own that
 * does what ours does not, and broken ones. What is printed is the same on
 * every target; the sums are of the streams. */
#include "test.h"
#include "jbig.h"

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

#define MAXH 2000
static uint8_t page[MAXH][T4_ROW_OCTETS];
static uint8_t strm[600000];
static size_t nstrm;
static void put(void *u, const uint8_t *p, size_t n)
{
    (void)u;
    if (nstrm + n > sizeof strm) { CHECK(!"stream too long"); return; }
    memcpy(strm + nstrm, p, n);
    nstrm += n;
}
static void w8(int v) { uint8_t o = (uint8_t)v; put(NULL, &o, 1); }
static void w32(uint32_t v) { w8((int)(v >> 24)); w8((int)(v >> 16 & 255)); w8((int)(v >> 8 & 255)); w8((int)(v & 255)); }

static int pixel(int x, int y, int w)
{
    return x < 0 || x >= w || y < 0 ? 0 : page[y][x >> 3] >> (7 - (x & 7)) & 1;
}
static void set(int x, int y, int v)
{
    page[y][x >> 3] = (uint8_t)((page[y][x >> 3] & ~(0x80 >> (x & 7))) | (v ? 0x80 >> (x & 7) : 0));
}

static jbig_enc_t enc;
static jbig_dec_t dec;
static long bad_rows;
static void take_row(void *u, const uint8_t *row)
{
    long y = jbig_dec_rows(&dec);
    int w = jbig_dec_info(&dec)->width, i, n = (w + 7) / 8;
    (void)u;
    if (y >= MAXH) { bad_rows++; return; }
    for (i = 0; i < n; i++) {
        int mask = i == n - 1 && w & 7 ? 0xff00 >> (w & 7) & 0xff : 0xff;
        if ((row[i] ^ page[y][i]) & mask || row[i] & ~mask) { bad_rows++; return; }
    }
}

static int code(const jbig_cfg *c, int h)
{
    int y, r;
    nstrm = 0;
    r = jbig_enc_init(&enc, c, put, NULL);
    for (y = 0; y < h && !r; y++) r = jbig_enc_row(&enc, page[y]);
    return r ? r : jbig_enc_end(&enc);
}

/* in pieces of up to `piece` octets; what jbig_dec_data said last */
static int decode(const uint8_t *s, size_t n, int piece, long max_rows)
{
    int r = 0;
    bad_rows = 0;
    CHECK_EQ_I(jbig_dec_init(&dec, max_rows, take_row, NULL), 0);
    while (n && !r) {
        size_t k = (size_t)(piece > 1 ? 1 + rnd(piece) : 1);
        uint8_t *copy;
        if (k > n) k = n;
        copy = malloc(k);               /* reading past a piece must show */
        memcpy(copy, s, k);
        r = jbig_dec_data(&dec, copy, k);
        free(copy);
        s += k; n -= k;
    }
    return r;
}

/* kinds of page: white, black, noise, text of a sort, a halftone */
static void draw(int kind, int w, int h, int period)
{
    int x, y, run = 0, v = 0;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            switch (kind) {
            case 0: v = 0; break;
            case 1: v = 1; break;
            case 2: v = rnd(2); break;
            case 3:
                if (y % 7 && y) { v = pixel(x, y - 1, w); break; }      /* rows the same: TP */
                if (!run--) { run = rnd(12); v = !v; }
                break;
            default: v = (x + y / 2) % period < 1 + (x / 64 + y / 16) % (period - 1);
            }
            set(x, y, v);
        }
}

/* ---- 1: the arithmetic coder, 7.1 ---- */

static void arithmetic_case(void)
{
    static const uint8_t pix[32] = { 0x05,0xe0,0x00,0x00,0x8b,0x00,0x01,0xc4,0x17,0x00,0x00,0x34,0x7f,0xff,0x1a,0x3f,
                                     0x95,0x1b,0x05,0xd8,0x1d,0x17,0xe7,0x70,0x00,0x00,0x00,0x00,0x06,0x56,0x0e,0x6a };
    static const uint8_t ctx[32] = { 0x0f,0xe0,0x00,0x00,0x0f,0x00,0x00,0xf0,0xff };
    static const uint8_t pscd[30] = { 0x69,0x89,0x99,0x5c,0x32,0xea,0xfa,0xa0,0xd5,0xff,0x00,0x52,0x7f,0xff,0x00,0xff,
                                      0x00,0xff,0x00,0xc0,0x00,0x00,0x00,0x3f,0xff,0x00,0x2d,0x20,0x82,0x91 };
    static const uint8_t scd[25] = { 0x69,0x89,0x99,0x5c,0x32,0xea,0xfa,0xa0,0xd5,0xff,0x52,0x7f,0xff,0xff,0xff,0xc0,
                                     0x00,0x00,0x00,0x3f,0xff,0x2d,0x20,0x82,0x91 };
    jbig_ac_enc e;
    jbig_ac_dec d;
    uint8_t cx[2] = { 0, 0 };
    int i, at = 0, bad = 0;
    printf("the arithmetic coder\n");
    nstrm = 0;
    memset(&e, 0, sizeof e);
    e.put = put;
    jbig_ac_start(&e);
    for (i = 0; i < 256; i++) jbig_ac_bit(&e, &cx[ctx[i >> 3] >> (7 - (i & 7)) & 1], pix[i >> 3] >> (7 - (i & 7)) & 1);
    jbig_ac_flush(&e);
    CHECK_EQ_I(e.nout, 30);
    CHECK(!memcmp(e.out, pscd, sizeof pscd));
    CHECK_EQ_I(e.zeros, 4);             /* two of the counter SC, two by Figure 30 (7.1 speaks of three) */
    memset(&d, 0, sizeof d);
    cx[0] = cx[1] = 0;
    for (i = -1; i < 256; i++) {
        while (d.n < 3 && at < 25) { d.in[(d.at + d.n++) & 7] = scd[at++]; }
        if (i < 0) { jbig_ac_open(&d); continue; }
        bad += jbig_ac_read(&d, &cx[ctx[i >> 3] >> (7 - (i & 7)) & 1]) != (pix[i >> 3] >> (7 - (i & 7)) & 1);
    }
    CHECK_EQ_I(bad, 0);
}

/* ---- 2: the artificial image, 7.2 ---- */

static void artificial_case(void)
{
    static const jbig_cfg test[3] = { { 1960, 1951, 0, 1951, 0, 0, 0, 0 }, { 1960, 1951, 0, 1951, 1, 0, 0, 0 },
                                      { 1960, 1951, 0, 128, 0, 1, 8, 0 } };
    static const long octets[3] = { 317384, 317132, 253653 };           /* Table 29's BIE */
    uint32_t prsg = 1;
    int x, y, t, repeat[8] = { 0 };
    long black = 0;
    for (y = 0; y < 1951; y++)          /* Figure 38 */
        for (x = 0; x < 1960; x++) {
            int v = repeat[x & 7];
            if (y < 192) v = 0;
            else if (y < 1023 || (x >> 3 & 3) == 0) {
                uint32_t s = ((prsg & 1) + (prsg >> 2 & 1) + (prsg >> 11 & 1) + (prsg >> 15 & 1)) & 1;
                prsg = (prsg << 1) + s;
                repeat[x & 7] = v = (prsg & 3) == 0;
            }
            set(x, y, v);
            black += v;
        }
    CHECK_EQ_I(black, 861965);
    for (t = 0; t < 3; t++) {
        int moves = 0;
        nstrm = 0;
        CHECK_EQ_I(jbig_enc_init(&enc, &test[t], put, NULL), 0);
        for (y = 0; y < 1951; y++) {
            int want = enc.want;
            jbig_enc_row(&enc, page[y]);
            if (enc.want != want) {     /* Table 28 */
                int n, i, j, same[9] = { 0 };
                moves++;
                CHECK_EQ_I(enc.want, 8);
                CHECK_EQ_I(y / 128, 8); /* in use from stripe 9 */
                CHECK_EQ_I(enc.all, 3900);
                CHECK_EQ_I(enc.same[0], 2336);
                CHECK_EQ_I(enc.same[3], 2456);
                CHECK_EQ_I(enc.same[4], 2472);
                CHECK_EQ_I(enc.same[5], 2446);
                CHECK_EQ_I(enc.same[7], 2730);
                CHECK_EQ_I(enc.same[8], 3534);
                /* C6 is printed as 2442; counted pixel by pixel it is 2422 */
                for (j = y - 1; j <= y; j++)
                    for (i = 8; i < 1958; i++)
                        for (n = 3; n < 9; n++) same[n] += pixel(i, j, 1960) == pixel(i - n, j, 1960);
                for (n = 3; n < 9; n++) CHECK_EQ_I(enc.same[n], same[n]);
                CHECK_EQ_I(same[6], 2422);
            }
        }
        CHECK_EQ_I(moves, t == 2);
        CHECK_EQ_I(jbig_enc_end(&enc), 0);
        CHECK_EQ_I(nstrm, octets[t]);
        CHECK_EQ_I(decode(strm, nstrm, 3000, 0), 1);
        CHECK_EQ_I(jbig_dec_rows(&dec), 1951);
        CHECK_EQ_I(bad_rows, 0);
        printf("T.82 7.2.2, %d: %ld octets, %08lx\n", t + 1, (long)nstrm, (unsigned long)sum_of(SUM0, strm, nstrm));
    }
}

/* ---- 3: round trips ---- */

static void trip(const jbig_cfg *c, int h, uint32_t *sum)
{
    int late = !c->height || c->newlen, r;
    CHECK_EQ_I(code(c, h), 0);
    r = decode(strm, nstrm, 1 + (c->width * 7 + h) % 90, 0);
    CHECK_EQ_I(r, late && h == c->height ? 0 : 1);
    CHECK_EQ_I(jbig_dec_end(&dec), 0);
    CHECK_EQ_I(jbig_dec_rows(&dec), h);
    CHECK_EQ_I(jbig_dec_info(&dec)->height, h);
    CHECK_EQ_I(jbig_dec_info(&dec)->width, c->width);
    CHECK_EQ_I(jbig_dec_info(&dec)->tp, c->tp);
    CHECK_EQ_I(jbig_dec_info(&dec)->two_line, c->two_line);
    CHECK_EQ_I(jbig_dec_info(&dec)->mx, c->mx);
    CHECK_EQ_I(bad_rows, 0);
    if (bad_rows || jbig_dec_rows(&dec) != h)
        printf("    %d x %d stripe %ld two %d tp %d mx %d reset %d late %d\n", c->width, h, c->stripe, c->two_line, c->tp, c->mx, c->reset, late);
    *sum = sum_of(*sum, strm, nstrm);
}

static void trips_case(int kind)
{
    static const int stripe[] = { 1, 2, 7, 16, 128, 5000 };
    static const char *const name[] = { "white", "black", "noise", "text", "halftone" };
    uint32_t sum = SUM0;
    int k, runs = PART(1200, 120);
    for (k = 0; k < runs; k++) {
        jbig_cfg c;
        int h, period;
        memset(&c, 0, sizeof c);
        c.width = 1 + (k < 300 ? k % 70 : rnd(300));
        h = 1 + rnd(k % 10 ? 40 : 300);
        c.stripe = stripe[rnd(6)];
        c.two_line = k & 1; c.tp = k >> 1 & 1; c.reset = k % 5 == 0;
        c.mx = k >> 2 & 1 ? 1 + rnd(127) : 0;
        c.height = k % 3 ? h : 0;
        c.newlen = k % 7 == 0;
        if (c.newlen && c.height) c.height += rnd(3);
        period = 5 + rnd(20);
        draw(kind, c.width, h, period);
        trip(&c, h, &sum);
    }
    printf("round trips, %s: %08lx\n", name[kind], (unsigned long)sum);
}

/* the widest rows; what the options are worth */
static void options_case(void)
{
    jbig_cfg c;
    size_t plain, two;
    uint32_t sum = SUM0;
    int h = PART(300, 40);
    memset(&c, 0, sizeof c);
    c.width = T4_MAX_WIDTH;
    draw(3, c.width, h, 0);
    trip(&c, h, &sum);
    plain = nstrm;
    c.two_line = 1;
    trip(&c, h, &sum);
    two = nstrm;
    c.tp = 1;
    trip(&c, h, &sum);
    CHECK(nstrm < two);
    CHECK(sizeof enc < 4096 && sizeof dec < 4096);      /* jbig.h says how much */
    printf("text, %d rows of %d: %lu octets, two lines %lu, with TP %lu\n", h, c.width, (unsigned long)plain, (unsigned long)two, (unsigned long)nstrm);
    memset(&c, 0, sizeof c);
    c.width = 1728; c.stripe = 16;
    h = PART(600, 200);
    draw(4, c.width, h, 21);
    trip(&c, h, &sum);
    plain = nstrm;
    c.mx = 32;
    trip(&c, h, &sum);
    CHECK_EQ_I(enc.at, 21);
    CHECK(nstrm < plain);
    printf("halftone: %lu octets, with the adaptive pixel %lu: %08lx\n", (unsigned long)plain, (unsigned long)nstrm, (unsigned long)sum);
}

/* ---- 4: another writer ----
 * Only the arithmetic coder is ours. It looks the template's pixels up one
 * by one, moves the adaptive pixel in the middle of a stripe, puts comments
 * in, leaves the zeros at a stripe's end, and has NEWLEN in all its places */

static jbig_ac_enc wac;
static void wflush(void)
{
    if (wac.nout) put(NULL, wac.out, (size_t)wac.nout);
    wac.nout = 0;
}
static int wcontext(int x, int y, int top, int w, int two, int at)
{
    static const int three_x[10] = { -1, 0, 1, -2, -1, 0, 1, 2, -2, -1 }, three_y[10] = { -2, -2, -2, -1, -1, -1, -1, -1, 0, 0 };
    static const int two_x[10] = { -3, -2, -1, 0, 1, 2, -4, -3, -2, -1 }, two_y[10] = { -1, -1, -1, -1, -1, -1, 0, 0, 0, 0 };
    int i, cx = 0;
    for (i = 0; i < 10; i++) {
        int px = x + (two ? two_x[i] : three_x[i]), py = y + (two ? two_y[i] : three_y[i]);
        if (at && i == (two ? 5 : 7)) { px = x - at; py = y; }
        cx = cx << 1 | (py < top ? 0 : pixel(px, py, w));
    }
    return cx;
}

enum { NONE, FIRST, BEFORE_LAST, INSIDE, AFTER, EMPTY_AFTER, STYLES };
static void foreign(int w, int h, int l0, int two, int tp, int style, int keep_zeros)
{
    static uint8_t cx[JBIG_CONTEXTS];
    int y, x, at = 0, lntp = 1, top = 0, s, stripes = (h + l0 - 1) / l0, mx = 40, from = two ? 5 : 3;
    nstrm = 0;
    memset(&wac, 0, sizeof wac);
    wac.put = put;
    memset(cx, 0, sizeof cx);
    w8(0); w8(0); w8(1); w8(0xa5);      /* the fill octet is not looked at */
    w32((uint32_t)w); w32(style ? (uint32_t)(h + rnd(3)) : (uint32_t)h); w32((uint32_t)l0);
    if (style > FIRST && rnd(2)) { nstrm -= 8; w32(0xffffffffu); w32((uint32_t)l0); }
    w8(mx); w8(0); w8(0x0f); w8((two ? 0x40 : 0) | (style ? 0x20 : 0) | (tp ? 8 : 0) | 0x10);
    if (style == FIRST) { w8(255); w8(5); w32((uint32_t)h); }
    for (s = 0; s < stripes; s++) {
        int end = (s + 1) * l0 < h ? (s + 1) * l0 : h, n = rnd(5), i, my[4], mt[4], reset = rnd(3) == 0;
        if (rnd(3) == 0) {              /* with markers in it that are none */
            w8(255); w8(7); w32(6);
            w8(255); w8(3); w8(255); w8(4); w8(255); w8(5);
        }
        if (rnd(4) == 0) { w8(255); w8(7); w32(0); }
        for (i = 0; i < n; i++) {
            my[i] = (i ? my[i-1] + 1 : 0) + rnd(4);
            if (my[i] >= l0) { n = i; break; }
            mt[i] = rnd(4) ? from + rnd(mx - from + 1) : 0;
            w8(255); w8(6); w32((uint32_t)my[i]); w8(mt[i]); w8(0);
            if (style == BEFORE_LAST && s == stripes - 1 && i == 0) { w8(255); w8(5); w32((uint32_t)h); }
        }
        if (style == BEFORE_LAST && s == stripes - 1 && !n) { w8(255); w8(5); w32((uint32_t)h); }
        jbig_ac_start(&wac);
        for (y = s * l0; y < end; y++) {
            int typical = 1;
            for (i = 0; i < n; i++) if (my[i] == y - s * l0) at = mt[i];
            for (x = 0; x < w; x++) typical &= pixel(x, y, w) == (y - 1 < top ? 0 : pixel(x, y - 1, w));
            if (tp) {
                jbig_ac_bit(&wac, &cx[two ? 0x195 : 0x0e5], (!typical) == lntp);
                lntp = !typical;
                if (typical) continue;
            }
            for (x = 0; x < w; x++) jbig_ac_bit(&wac, &cx[wcontext(x, y, top, w, two, at)], pixel(x, y, w));
        }
        jbig_ac_flush(&wac);
        wflush();
        if (keep_zeros) for (; wac.zeros; wac.zeros--) w8(0);
        if (style == INSIDE && s == stripes - 1) { w8(255); w8(5); w32((uint32_t)h); }
        w8(255); w8(reset ? 3 : 2);
        if (reset) { memset(cx, 0, sizeof cx); at = 0; lntp = 1; top = end; }
    }
    if (style == AFTER || style == EMPTY_AFTER) { w8(255); w8(5); w32((uint32_t)h); }
    if (style == EMPTY_AFTER) { w8(255); w8(2); }
}

static void foreign_case(void)
{
    int k, runs = PART(1500, 150), of[STYLES] = { 0 };
    for (k = 0; k < runs; k++) {
        int w = 1 + rnd(120), h, l0, kind = rnd(5), period, style = k % STYLES, r;
        h = 1 + rnd(60);
        l0 = 1 + rnd(k % 4 ? 25 : 90);
        period = 5 + rnd(20);
        draw(kind, w, h, period);
        foreign(w, h, l0, k >> 1 & 1, k >> 2 & 1, style, k >> 3 & 1);
        r = decode(strm, nstrm, 30, 0);
        CHECK(r == 1 || r == 0);
        CHECK_EQ_I(jbig_dec_end(&dec), 0);
        CHECK_EQ_I(jbig_dec_rows(&dec), h);
        CHECK_EQ_I(bad_rows, 0);
        if (bad_rows || jbig_dec_rows(&dec) != h) printf("    run %d: %d x %d stripe %d kind %d style %d\n", k, w, h, l0, kind, style);
        of[style]++;
    }
    printf("another writer's: %d %d %d %d %d %d\n", of[0], of[1], of[2], of[3], of[4], of[5]);
}

/* ---- 5: broken streams, and calls that are wrong ---- */

static uint8_t whole[60000], hurt[120000];
static int tally[7];
static void try_hurt(size_t n)
{
    int r = decode(hurt, n, 300, 3000), e = jbig_dec_end(&dec);
    CHECK(r < 0 ? e == r && r >= JBIG_EABORT : r == 1 ? e == 0 : e <= 0);
    CHECK(jbig_dec_rows(&dec) <= 3000);
    if (e == 0) CHECK_EQ_I(jbig_dec_rows(&dec), jbig_dec_info(&dec)->height);
    if (e != JBIG_ETRUNC && e < 0) CHECK_EQ_I(jbig_dec_data(&dec, hurt, n), e);        /* an error stays */
    tally[-e]++;
}

static void hostile_case(int which)
{
    static const uint8_t flip[] = { 0x01, 0x80, 0xff, 0x10, 0x04, 0x20 };
    jbig_cfg c;
    size_t n, i;
    int k, r;
    memset(tally, 0, sizeof tally);
    memset(&c, 0, sizeof c);
    c.width = 203; c.height = which ? 0 : 150; c.stripe = 32; c.tp = which; c.two_line = which; c.mx = 30;
    draw(which ? 3 : 4, 203, 150, 13);
    CHECK_EQ_I(code(&c, 150), 0);
    n = nstrm;
    CHECK(n < sizeof whole);
    if (n >= sizeof whole) return;
    memcpy(whole, strm, n);
    for (i = 0; i < n; i++) {                                   /* cut anywhere: the rows there are, are right */
        memcpy(hurt, whole, i);
        try_hurt(i);
        /* NEWLEN and an empty stripe are the last 8 octets of the second: without
         * NEWLEN the last stripe has 10 rows too many, and nothing tells */
        CHECK_EQ_I(jbig_dec_end(&dec), which && i >= n - 2 ? 0 : JBIG_ETRUNC);
        CHECK_EQ_I(bad_rows, which && i >= n - 8 && i < n - 2 ? 10 : 0);
    }
    for (i = 0; i < n; i++)                                     /* any octet another */
        for (k = 0; k < PART(6, 3); k++) {
            memcpy(hurt, whole, n);
            hurt[i] ^= flip[k];
            try_hurt(n);
        }
    for (k = 0; k < PART(8000, 500); k++) {                     /* several, a piece out, a piece twice, ESCs */
        size_t a = (size_t)rnd((int)n), b, m = n;
        b = (size_t)rnd((int)n);
        memcpy(hurt, whole, n);
        r = k % 4;
        if (r == 0) for (i = 0; i < 5; i++) { a = (size_t)rnd((int)n); hurt[a] = (uint8_t)rnd(256); }
        else if (r == 1 && a < b) { memmove(hurt + a, hurt + b, n - b); m = n - (b - a); }
        else if (r == 2 && a < b) { memcpy(hurt + b, whole + a, n - a); m = b + n - a; }
        else if (r == 3) for (i = 0; i < 3; i++) { a = (size_t)rnd((int)n - 1); hurt[a] = 0xff; hurt[a+1] = (uint8_t)rnd(8); }
        try_hurt(m);
    }
    printf("broken %d: %d whole, %d bad data, %d unsupported, %d short, %d given up\n", which, tally[0], tally[-JBIG_EDATA],
           tally[-JBIG_EUNSUP], tally[-JBIG_ETRUNC], tally[-JBIG_EABORT]);
}

/* a header, and what follows it */
static int say(uint32_t xd, uint32_t yd, uint32_t l0, int mx, int options, const uint8_t *more, size_t n, long max_rows)
{
    int r;
    nstrm = 0;
    w8(0); w8(0); w8(1); w8(0);
    w32(xd); w32(yd); w32(l0);
    w8(mx); w8(0); w8(0); w8(options);
    put(NULL, more, n);
    r = decode(strm, nstrm, 1, max_rows);
    return r ? r : jbig_dec_end(&dec);
}
#define SAY(xd, yd, l0, mx, opt, max, want, ...) do { static const uint8_t m[] = { __VA_ARGS__ }; \
    CHECK_EQ_I(say(xd, yd, l0, mx, opt, m, sizeof m, max), want); } while (0)

static void lies_case(void)
{
    static uint8_t w[T4_ROW_OCTETS];
    jbig_cfg c, d;
    int i;
    printf("lies\n");
    /* a stripe without an octet is a legal one, of rows that do not matter here */
    SAY(8, 9, 9, 0, 0, 0, 1, 255,2);
    CHECK_EQ_I(jbig_dec_rows(&dec), 9);
    SAY(8, 9, 9, 0, 0, 0, 1, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,255,3,1,2,3);         /* spare zeros; data after the page */
    SAY(8, 9, 4, 0, 0, 0, 1, 255,2,255,2,255,2);
    SAY(8, 9, 4, 0, 0, 0, JBIG_ETRUNC, 255,2,255,2);
    CHECK_EQ_I(jbig_dec_rows(&dec), 8);
    SAY(0, 9, 4, 0, 0, 0, JBIG_EDATA, 255,2);
    SAY(8, 0, 4, 0, 0, 0, JBIG_EDATA, 255,2);
    SAY(8, 9, 0, 0, 0, 0, JBIG_EDATA, 255,2);
    SAY(8, 9, 9, 128, 0, 0, JBIG_EDATA, 255,2);
    SAY(4865, 9, 9, 0, 0, 0, JBIG_EUNSUP, 255,2);
    SAY(0xffffffffu, 9, 9, 0, 0, 0, JBIG_EUNSUP, 255,2);
    SAY(8, 9, 9, 0, 6, 0, JBIG_EUNSUP, 255,2);                  /* a private DP table */
    SAY(8, 9, 9, 0, 7, 0, 1, 255,2);
    /* heights beyond what the caller takes */
    SAY(8, 65535, 65535, 0, 0, 0, 1, 255,2);
    SAY(8, 65536, 65536, 0, 0, 0, JBIG_EDATA, 255,2);
    SAY(8, 11, 11, 0, 0, 10, JBIG_EDATA, 255,2);
    SAY(8, 10, 10, 0, 0, 10, 1, 255,2);
    SAY(8, 0xffffffffu, 0xffffffffu, 0, 0x20, 10, JBIG_EDATA, 255,2);           /* no NEWLEN ever came */
    CHECK_EQ_I(jbig_dec_rows(&dec), 10);
    SAY(8, 0xffffffffu, 0xffffffffu, 0, 0x20, 10, 1, 255,2,255,5,0,0,0,10,255,2);
    CHECK_EQ_I(jbig_dec_rows(&dec), 10);
    SAY(8, 0xffffffffu, 4, 0, 0x20, 0, JBIG_ETRUNC, 255,2,255,2);
    CHECK_EQ_I(jbig_dec_rows(&dec), 8);                         /* they come all the same */
    /* NEWLEN */
    SAY(8, 9, 4, 0, 0, 0, JBIG_EDATA, 255,2,255,5,0,0,0,3,255,2);               /* not announced */
    SAY(8, 9, 4, 0, 0x20, 0, 1, 255,2,255,5,0,0,0,3,255,2);
    CHECK_EQ_I(jbig_dec_rows(&dec), 3);
    SAY(8, 9, 4, 0, 0x20, 0, 1, 255,2,255,2,255,5,0,0,0,5);
    CHECK_EQ_I(jbig_dec_rows(&dec), 5);
    SAY(8, 9, 4, 0, 0x20, 0, 1, 255,2,255,2,255,5,0,0,0,4);
    CHECK_EQ_I(jbig_dec_rows(&dec), 4);
    SAY(8, 9, 4, 0, 0x20, 0, JBIG_EDATA, 255,2,255,2,255,5,0,0,0,3);            /* a row that is gone already */
    SAY(8, 9, 4, 0, 0x20, 0, JBIG_EDATA, 255,2,255,5,0,0,0,10);
    SAY(8, 9, 4, 0, 0x20, 0, JBIG_EDATA, 255,2,255,5,0,0,0,0);
    SAY(8, 9, 9, 0, 0x20, 0, 0, 255,2);                         /* whole when the data end */
    CHECK_EQ_I(jbig_dec_rows(&dec), 9);
    SAY(8, 9, 9, 0, 0x20, 0, JBIG_EDATA, 1,255,5,0,0,0,9,7);    /* data after a NEWLEN inside */
    /* ATMOVE */
    SAY(8, 9, 9, 8, 0, 0, 1, 255,6,0,0,0,0,8,0,255,6,0,0,0,8,0,0,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EDATA, 255,6,0,0,0,0,9,0,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EDATA, 255,6,0,0,0,0,2,0,255,2);
    SAY(8, 9, 9, 8, 0x40, 0, JBIG_EDATA, 255,6,0,0,0,0,4,0,255,2);
    SAY(8, 9, 9, 8, 0x40, 0, 1, 255,6,0,0,0,0,5,0,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EUNSUP, 255,6,0,0,0,0,3,1,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EDATA, 255,6,0,0,0,9,3,0,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EDATA, 255,6,0,0,0,1,3,0,255,6,0,0,0,1,4,0,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EDATA, 255,6,0,0,0,0,3,0,255,6,0,0,0,1,4,0,255,6,0,0,0,2,3,0,255,6,0,0,0,3,4,0,
        255,6,0,0,0,4,3,0,255,2);
    SAY(8, 9, 9, 8, 0, 0, JBIG_EDATA, 1,255,6,0,0,0,0,8,0);     /* inside a stripe */
    /* the others */
    SAY(8, 9, 9, 0, 0, 0, JBIG_EABORT, 1,2,3,255,4);
    SAY(8, 9, 9, 0, 0, 0, JBIG_EDATA, 1,2,3,255,1);
    SAY(8, 9, 9, 0, 0, 0, JBIG_EDATA, 255,255);
    SAY(8, 9, 9, 0, 0, 0, JBIG_ETRUNC, 255,7,255,255,255,255,255,2);
    strm[0] = 0; strm[1] = 1;           /* D: a resolution layer more */
    CHECK_EQ_I(decode(strm, 20, 1, 0), JBIG_EUNSUP);
    strm[1] = 0; strm[2] = 2;           /* two planes */
    CHECK_EQ_I(decode(strm, 20, 1, 0), JBIG_EUNSUP);
    strm[0] = 1; strm[2] = 1;
    CHECK_EQ_I(decode(strm, 20, 1, 0), JBIG_EDATA);

    memset(&c, 0, sizeof c);
    c.width = 20; c.height = 4;
#define BAD(field, v) do { d = c; d.field = (v); CHECK_EQ_I(jbig_enc_init(&enc, &d, put, NULL), JBIG_EARG); } while (0)
    BAD(width, 0); BAD(width, T4_MAX_WIDTH + 1); BAD(height, -1); BAD(stripe, -1); BAD(mx, 128); BAD(mx, -1);
    CHECK_EQ_I(jbig_enc_init(&enc, &c, NULL, NULL), JBIG_EARG);
    CHECK_EQ_I(jbig_dec_init(&dec, -1, NULL, NULL), JBIG_EARG);
    CHECK_EQ_I(jbig_enc_init(&enc, &c, put, NULL), 0);
    CHECK_EQ_I(jbig_enc_end(&enc), JBIG_EARG);
    for (i = 0; i < 3; i++) CHECK_EQ_I(jbig_enc_row(&enc, w), 0);
    CHECK_EQ_I(jbig_enc_end(&enc), JBIG_EARG);                  /* too few, and nothing can say so */
    CHECK_EQ_I(jbig_enc_row(&enc, w), 0);
    CHECK_EQ_I(jbig_enc_row(&enc, w), JBIG_EARG);
    CHECK_EQ_I(jbig_enc_end(&enc), 0);
    CHECK_EQ_I(jbig_enc_end(&enc), JBIG_EARG);
    CHECK_EQ_I(jbig_enc_row(&enc, w), JBIG_EARG);
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, 12);
    if (T_CASE(only, 1)) { seed = 1; arithmetic_case(); }
    if (T_CASE(only, 2)) { seed = 2; artificial_case(); }
    if (T_CASE(only, 3)) { seed = 3; trips_case(0); }
    if (T_CASE(only, 4)) { seed = 4; trips_case(1); }
    if (T_CASE(only, 5)) { seed = 5; trips_case(2); }
    if (T_CASE(only, 6)) { seed = 6; trips_case(3); }
    if (T_CASE(only, 7)) { seed = 7; trips_case(4); }
    if (T_CASE(only, 8)) { seed = 8; options_case(); }
    if (T_CASE(only, 9)) { seed = 9; foreign_case(); }
    if (T_CASE(only, 10)) { seed = 10; hostile_case(0); }
    if (T_CASE(only, 11)) { seed = 11; hostile_case(1); }
    if (T_CASE(only, 12)) { seed = 12; lies_case(); }
    T_REPORT("test_jbig");
}
