/* Run-length colour coding (fax/t45.h): the stream of T.45's Appendix I and
 * others worked out by hand, round trips, and broken ones. What is printed is
 * the same on every target; the sums are of the streams. */
#include "test.h"
#include "t45.h"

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

static uint8_t strm[400000];
static size_t nstrm;
static void put(void *u, const uint8_t *p, size_t n)
{
    (void)u;
    if (nstrm + n > sizeof strm) { CHECK(!"stream too long"); return; }
    memcpy(strm + nstrm, p, n);
    nstrm += n;
}

/* the runs that came */
#define MAXRUN 3000
static struct { uint8_t v[T45_MAX_VALUE]; uint32_t n; } got[MAXRUN], sent[MAXRUN];
static int ngot, nsent;
static t45_enc_t enc;
static t45_dec_t dec;
static void run(void *u, const uint8_t *v, unsigned n)
{
    (void)u;
    CHECK(n >= 1 && n <= 65535);
    if (ngot == MAXRUN) { CHECK(!"too many runs"); return; }
    memcpy(got[ngot].v, v, (size_t)(t45_dec_info(&dec)->ncomp * t45_dec_info(&dec)->complen));
    got[ngot++].n = n;
}

static int decode(const uint8_t *s, size_t n, int piece, uint32_t max)
{
    int r = 0;
    ngot = 0;
    CHECK_EQ_I(t45_dec_init(&dec, max, run, NULL), 0);
    while (n && !r) {
        size_t k = (size_t)(piece > 1 ? 1 + rnd(piece) : 1);
        uint8_t *copy;
        if (k > n) k = n;
        copy = malloc(k);               /* reading past a piece must show */
        memcpy(copy, s, k);
        r = t45_dec_data(&dec, copy, k);
        free(copy);
        s += k; n -= k;
    }
    return r;
}

/* ---- 1: worked out by hand ---- */

static void hand_case(void)
{
    /* Appendix I: a run of 1 has the three-octet form there */
    static const uint8_t app[] = { 3,1,0,0,0,10, 3,255,255,255, 2,0,0,0, 0,0,1,255,255,255, 4,128,128,0 };
    static const uint8_t ours[] = { 3,1,0,0,0,10, 3,255,255,255, 2,0,0,0, 1,255,255,255, 4,128,128,0 };
    static const uint8_t col[4][3] = { {255,255,255}, {0,0,0}, {255,255,255}, {128,128,0} };
    static const uint32_t len[4] = { 3, 2, 1, 4 };
    /* 2.1.2's run of 260 in the middle; one component of two octets */
    static const uint8_t two[] = { 1,2,0,1,2,9, 255,1,2, 0,1,4,1,3, 0,255,255,0,0, 7,0,1 };
    static const uint16_t val2[4] = { 0x102, 0x103, 0, 1 };
    static const uint32_t len2[4] = { 255, 260, 65535, 7 };
    t45_cfg c = { 3, 1, 10 };
    int i, k;
    printf("by hand\n");
    for (k = 1; k < 9; k++) {
        CHECK_EQ_I(decode(app, sizeof app, k, 0), 1);
        CHECK_EQ_I(t45_dec_end(&dec), 0);
        CHECK_EQ_I(t45_dec_values(&dec), 10);
        CHECK_EQ_I(t45_dec_info(&dec)->ncomp, 3);
        CHECK_EQ_I(t45_dec_info(&dec)->complen, 1);
        CHECK_EQ_I(ngot, 4);
        for (i = 0; i < 4; i++) { CHECK_EQ_I(got[i].n, len[i]); CHECK(!memcmp(got[i].v, col[i], 3)); }
    }
    nstrm = 0;
    CHECK_EQ_I(t45_enc_init(&enc, &c, put, NULL), 0);
    for (i = 0; i < 4; i++)             /* one at a time, or all at once */
        for (k = 0; k < (i & 1 ? 1 : (int)len[i]); k++) CHECK_EQ_I(t45_enc_value(&enc, col[i], i & 1 ? len[i] : 1), 0);
    CHECK_EQ_I(t45_enc_end(&enc), 0);
    CHECK_EQ_I(nstrm, sizeof ours);
    CHECK(!memcmp(strm, ours, sizeof ours));

    c.ncomp = 1; c.complen = 2; c.nvals = 255 + 260 + 65535 + 7;       /* 66057 = 1 02 09 */
    nstrm = 0;
    CHECK_EQ_I(t45_enc_init(&enc, &c, put, NULL), 0);
    for (i = 0; i < 4; i++) {
        uint8_t v[2];
        v[0] = (uint8_t)(val2[i] >> 8); v[1] = (uint8_t)val2[i];
        CHECK_EQ_I(t45_enc_value(&enc, v, len2[i]), 0);
    }
    CHECK_EQ_I(t45_enc_end(&enc), 0);
    CHECK_EQ_I(nstrm, sizeof two);
    CHECK(!memcmp(strm, two, sizeof two));
    CHECK_EQ_I(decode(two, sizeof two, 5, 66057), 1);
    CHECK_EQ_I(ngot, 4);
    for (i = 0; i < 4; i++) CHECK_EQ_I(got[i].n, len2[i]);
    CHECK_EQ_I(decode(two, sizeof two, 5, 66056), T45_EDATA);
    CHECK_EQ_I(ngot, 0);
}

/* ---- 2: round trips ---- */

static void trips_case(void)
{
    static const int comps[6] = { 1, 3, 4, 7, 100, 255 }, lens[3] = { 1, 2, 4 };
    int n, times = PART(300, 40);
    uint32_t sum = SUM0;
    printf("round trips\n");
    for (n = 0; n < times; n++) {
        t45_cfg c;
        int i, j, size, runs = rnd(n % 5 ? 30 : 300);
        uint32_t at = 0;
        c.ncomp = comps[rnd(6)];
        c.complen = lens[rnd(3)];
        c.nvals = 0;
        size = c.ncomp * c.complen;
        nsent = 0;
        for (i = 0; i < runs; i++) {
            int kind = rnd(8), len = kind == 0 ? 1 + rnd(70000) : kind < 3 ? 250 + rnd(12) : 1 + rnd(9);
            for (j = 0; j < size; j++) sent[nsent].v[j] = 0;
            sent[nsent].v[size - 1] = (uint8_t)rnd(3);  /* often the last one again */
            sent[nsent].v[0] ^= (uint8_t)rnd(2);
            sent[nsent].n = (uint32_t)len;
            c.nvals += (uint32_t)len;
            nsent++;
        }
        nstrm = 0;
        CHECK_EQ_I(t45_enc_init(&enc, &c, put, NULL), 0);
        for (i = 0; i < nsent; i++) CHECK_EQ_I(t45_enc_value(&enc, sent[i].v, sent[i].n), 0);
        CHECK_EQ_I(t45_enc_end(&enc), 0);
        sum = sum_of(sum, strm, nstrm);
        CHECK_EQ_I(decode(strm, nstrm, 1 + rnd(400), 0), 1);
        CHECK_EQ_I(t45_dec_end(&dec), 0);
        CHECK_EQ_I(t45_dec_values(&dec), c.nvals);
        for (i = j = 0; i < ngot; i++) {                /* the same values, run for run */
            uint32_t left = got[i].n;
            if (i && got[i-1].n < 65535) CHECK(memcmp(got[i].v, got[i-1].v, (size_t)size) != 0);
            while (left && j < nsent) {
                uint32_t k = sent[j].n - at < left ? sent[j].n - at : left;
                CHECK(!memcmp(got[i].v, sent[j].v, (size_t)size));
                left -= k;
                at += k;
                if (at == sent[j].n) { j++; at = 0; }
            }
            CHECK_EQ_I(left, 0);
        }
        CHECK_EQ_I(j, nsent);
        if (nstrm > 6 && c.nvals) {                     /* cut short */
            size_t cut = (size_t)rnd((int)nstrm);
            CHECK_EQ_I(decode(strm, cut, 100, 0), 0);
            CHECK_EQ_I(t45_dec_end(&dec), T45_ETRUNC);
        }
    }
    printf("  the streams: %08lx\n", (unsigned long)sum);
}

/* ---- 3: broken, and calls that are wrong ---- */

static void wrong_case(void)
{
#define SAY(want, runs, ...) do { static const uint8_t s_[] = { __VA_ARGS__ }; \
        CHECK_EQ_I(decode(s_, sizeof s_, 3, 1000), want); CHECK_EQ_I(ngot, runs); \
        CHECK_EQ_I(t45_dec_end(&dec), (want) == 1 ? 0 : (want) ? (want) : T45_ETRUNC); } while (0)
    static const uint8_t v[4] = { 1, 2, 3, 4 };
    static const uint8_t more[2] = { 1, 9 };
    t45_cfg c = { 1, 1, 5 };
    int n, r, counts[3] = { 0, 0, 0 };
    printf("broken streams\n");
    SAY(T45_EDATA, 0, 0,1,0,0,0,1, 1,7);
    SAY(T45_EDATA, 0, 1,0,0,0,0,1, 1,7);
    SAY(T45_EDATA, 0, 1,3,0,0,0,1, 1,7,7,7);
    SAY(T45_EDATA, 0, 1,1,0,0,3,233, 1,7);              /* 1001 values */
    SAY(T45_EDATA, 0, 1,1,255,255,255,255, 1,7);
    SAY(1, 0, 1,1,0,0,0,0);                             /* none at all */
    SAY(1, 1, 1,1,0,0,0,2, 0,0,0,9, 2,7);               /* a run of 0 first */
    SAY(1, 1, 1,1,0,0,0,2, 2,7, 1,8);                   /* what follows does not count */
    SAY(T45_EDATA, 1, 1,1,0,0,0,2, 1,7, 2,8);           /* one too many */
    SAY(T45_EDATA, 0, 1,1,0,0,0,2, 0,255,255,8);
    SAY(0, 0, 1,1,0,0,0);
    SAY(0, 0, 1,1,0,0,0,2, 0);
    SAY(0, 0, 1,1,0,0,0,2, 0,0);
    SAY(0, 0, 1,1,0,0,0,2, 2);
    SAY(0, 0, 1,4,0,0,0,2, 2,1,2,3);
    CHECK_EQ_I(decode((const uint8_t *)"\0\1\0\0\0\1", 6, 6, 0), T45_EDATA);
    CHECK_EQ_I(t45_dec_data(&dec, more, 2), T45_EDATA); /* it stays */

    for (n = PART(20000, 2000); n; n--) {               /* noise after a header that is right */
        uint8_t s[60];
        int i;
        for (i = 0; i < 60; i++) s[i] = (uint8_t)rnd(rnd(2) ? 256 : 4);
        s[0] = (uint8_t)(1 + rnd(3)); s[1] = (uint8_t)(1 + rnd(2)); s[2] = s[3] = 0; s[4] = (uint8_t)rnd(4);
        r = decode(s, 60, 20, 1000);
        CHECK(r == 0 || r == 1 || r == T45_EDATA);
        CHECK(t45_dec_values(&dec) <= 1000 && t45_dec_values(&dec) <= t45_dec_info(&dec)->nvals);
        CHECK((r == 1) == (t45_dec_end(&dec) == 0));
        counts[r < 0 ? 0 : 1 + r]++;
    }
    printf("  noise: %d errors, %d unfinished, %d whole\n", counts[0], counts[1], counts[2]);

    CHECK_EQ_I(t45_dec_init(NULL, 0, run, NULL), T45_EARG);
    CHECK_EQ_I(t45_dec_init(&dec, 0, NULL, NULL), 0);   /* only counted */
    CHECK_EQ_I(t45_dec_data(&dec, (const uint8_t *)"\1\1\0\0\0\3\3\7", 8), 1);
    CHECK_EQ_I(t45_dec_values(&dec), 3);
    nstrm = 0;
#define BAD(field, x) do { t45_cfg b = c; b.field = (x); CHECK_EQ_I(t45_enc_init(&enc, &b, put, NULL), T45_EARG); } while (0)
    BAD(ncomp, 0); BAD(ncomp, 256); BAD(complen, 0); BAD(complen, 3); BAD(complen, 5);
    CHECK_EQ_I(t45_enc_init(&enc, &c, NULL, NULL), T45_EARG);
    CHECK_EQ_I(nstrm, 0);
    CHECK_EQ_I(t45_enc_init(&enc, &c, put, NULL), 0);
    CHECK_EQ_I(t45_enc_value(&enc, v, 0), 0);
    CHECK_EQ_I(t45_enc_value(&enc, NULL, 1), T45_EARG);
    CHECK_EQ_I(t45_enc_value(&enc, v, 6), T45_EARG);
    CHECK_EQ_I(t45_enc_value(&enc, v, 4), 0);
    CHECK_EQ_I(t45_enc_end(&enc), T45_EARG);            /* one is missing */
    CHECK_EQ_I(t45_enc_value(&enc, v, 1), 0);
    CHECK_EQ_I(t45_enc_end(&enc), 0);
    CHECK_EQ_I(t45_enc_end(&enc), T45_EARG);
    CHECK_EQ_I(t45_enc_value(&enc, v, 0), T45_EARG);
    CHECK_EQ_I(nstrm, 8);
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, 3);
    if (T_CASE(only, 1)) { seed = 1; hand_case(); }
    if (T_CASE(only, 2)) { seed = 2; trips_case(); }
    if (T_CASE(only, 3)) { seed = 3; wrong_case(); }
    T_REPORT("test_t45");
}
