/* T.4 and T.6 coding (fax/t4.h) against a second coder and decoder kept as
 * plain as can be: one octet a pixel, one character a bit, the code words as
 * the strings T.6 prints (Tables 2/T.6 and 3/T.6; fax/t4_tabs.c was made
 * from T.4's). The two share nothing. Every page is compared bit for bit
 * going out and row for row coming in, damaged ones too. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../t4.h"

/* The short set, about a tenth, is test/test.h's TEST_SHORT: 32-bit ARM, or
 * -DTEST_FORCE_SHORT anywhere, but not with -DTEST_FULL. (That header's own
 * counters are not used here, so it is not included.) Either set prints the
 * same on every target */
#if !defined(TEST_SHORT) && ((defined(__arm__) && !defined(TEST_FULL)) || defined(TEST_FORCE_SHORT))
#define TEST_SHORT 1
#endif
#ifdef TEST_SHORT
#define PART(full, few) (few)
#else
#define PART(full, few) (full)
#endif

static long checks, failures;
static int check(int ok, const char *what, long a, long b)
{
    checks++;
    if (!ok && ++failures <= 40) printf("FAIL %s (%ld, %ld)\n", what, a, b);
    return ok;
}

static uint32_t seed = 1;
static uint32_t rnd(void)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}
static int upto(int n) { return (int)(rnd() % (uint32_t)n); }

static const char *const white_term[64] = {
    "00110101", "000111", "0111", "1000",
    "1011", "1100", "1110", "1111",
    "10011", "10100", "00111", "01000",
    "001000", "000011", "110100", "110101",
    "101010", "101011", "0100111", "0001100",
    "0001000", "0010111", "0000011", "0000100",
    "0101000", "0101011", "0010011", "0100100",
    "0011000", "00000010", "00000011", "00011010",
    "00011011", "00010010", "00010011", "00010100",
    "00010101", "00010110", "00010111", "00101000",
    "00101001", "00101010", "00101011", "00101100",
    "00101101", "00000100", "00000101", "00001010",
    "00001011", "01010010", "01010011", "01010100",
    "01010101", "00100100", "00100101", "01011000",
    "01011001", "01011010", "01011011", "01001010",
    "01001011", "00110010", "00110011", "00110100",
};
static const char *const white_make[27] = {        /* 64 ... 1728 */
    "11011", "10010", "010111", "0110111",
    "00110110", "00110111", "01100100", "01100101",
    "01101000", "01100111", "011001100", "011001101",
    "011010010", "011010011", "011010100", "011010101",
    "011010110", "011010111", "011011000", "011011001",
    "011011010", "011011011", "010011000", "010011001",
    "010011010", "011000", "010011011",
};
static const char *const black_term[64] = {
    "0000110111", "010", "11", "10",
    "011", "0011", "0010", "00011",
    "000101", "000100", "0000100", "0000101",
    "0000111", "00000100", "00000111", "000011000",
    "0000010111", "0000011000", "0000001000", "00001100111",
    "00001101000", "00001101100", "00000110111", "00000101000",
    "00000010111", "00000011000", "000011001010", "000011001011",
    "000011001100", "000011001101", "000001101000", "000001101001",
    "000001101010", "000001101011", "000011010010", "000011010011",
    "000011010100", "000011010101", "000011010110", "000011010111",
    "000001101100", "000001101101", "000011011010", "000011011011",
    "000001010100", "000001010101", "000001010110", "000001010111",
    "000001100100", "000001100101", "000001010010", "000001010011",
    "000000100100", "000000110111", "000000111000", "000000100111",
    "000000101000", "000001011000", "000001011001", "000000101011",
    "000000101100", "000001011010", "000001100110", "000001100111",
};
static const char *const black_make[27] = {        /* 64 ... 1728 */
    "0000001111", "000011001000", "000011001001", "000001011011",
    "000000110011", "000000110100", "000000110101", "0000001101100",
    "0000001101101", "0000001001010", "0000001001011", "0000001001100",
    "0000001001101", "0000001110010", "0000001110011", "0000001110100",
    "0000001110101", "0000001110110", "0000001110111", "0000001010010",
    "0000001010011", "0000001010100", "0000001010101", "0000001011010",
    "0000001011011", "0000001100100", "0000001100101",
};
static const char *const both_make[13] = {         /* 1792 ... 2560 */
    "00000001000", "00000001100", "00000001101", "000000010010",
    "000000010011", "000000010100", "000000010101", "000000010110",
    "000000010111", "000000011100", "000000011101", "000000011110",
    "000000011111",
};

/* ---- the plain coder: bits as '0' and '1' ---- */

#define BITS_MAX 6000000
static char tx[BITS_MAX + 1], bad_tx[BITS_MAX + 1];
static long tx_n;

static void add(const char *s) { while (*s && tx_n < BITS_MAX) tx[tx_n++] = *s++; }

static const char *word_of(int black, int run)
{
    if (run < 64) return black ? black_term[run] : white_term[run];
    run /= 64;
    if (run <= 27) return black ? black_make[run-1] : white_make[run-1];
    return both_make[run-28];
}

static void add_run(int black, int run)
{
    while (run >= 2624) { add(word_of(black, 2560)); run -= 2560; }
    if (run >= 64) add(word_of(black, run / 64 * 64));
    add(word_of(black, run % 64));
}

/* the next pixel right of x whose colour is not that of the one before it */
static int changing(const uint8_t *p, int w, int x)
{
    for (x++; x < w; x++)
        if (p[x] != (x ? p[x-1] : 0)) return x;
    return w;
}
/* b1: the first of those that is not of colour c */
static int find(const uint8_t *p, int w, int a0, int c)
{
    int x = changing(p, w, a0);
    while (x < w && p[x] == c) x = changing(p, w, x);
    return x;
}

static void add_1d(const uint8_t *p, int w)
{
    int x = 0, c = 0;
    do {
        int n = 0;
        while (x < w && p[x] == c) { x++; n++; }
        add_run(c, n);
        c = !c;
    } while (x < w);
}

static void add_2d(const uint8_t *p, const uint8_t *ref, int w)
{
    static const char *const v[7] = { "0000010", "000010", "010", "1", "011", "000011", "0000011" };
    int a0 = -1, c = 0;
    while (a0 < w) {
        int a1 = a0 < 0 ? 0 : a0, a2, b1 = find(ref, w, a0, c), b2 = changing(ref, w, b1);
        while (a1 < w && p[a1] == c) a1++;
        for (a2 = a1; a2 < w && p[a2] != c; ) a2++;
        if (b2 < a1) { add("0001"); a0 = b2; }
        else if (abs(a1 - b1) <= 3) { add(v[a1-b1+3]); a0 = a1; c = !c; }
        else {
            add("001");
            add_run(c, a1 - (a0 < 0 ? 0 : a0));
            add_run(!c, a2 - a1);
            a0 = a2;
        }
    }
}

/* ---- pages ---- */

#define ROWS_MAX 700
static uint8_t page[ROWS_MAX][T4_MAX_WIDTH];
static long row_at[ROWS_MAX + 1];               /* where each row's EOL begins in tx */

enum { NO_FIRST_EOL = 1, NO_RTC = 2, ALIGN = 4, FILL = 8 };

static void plain_page(t4_coding coding, int w, int rows, int k, int min_bits, int how)
{
    static const uint8_t white[T4_MAX_WIDTH];
    int i, j;
    tx_n = 0;
    for (i = 0; i < rows; i++) {
        long from;
        int one = coding == T4_MH || (coding == T4_MR && i % k == 0);
        row_at[i] = tx_n;
        if (coding != T4_MMR && !(i == 0 && how & NO_FIRST_EOL)) {
            if (how & FILL) for (j = upto(40); j > 0; j--) add("0");
            if (how & ALIGN) while ((tx_n + 12) % 8) add("0");
            add("000000000001");
            if (coding == T4_MR) add(one ? "1" : "0");
        }
        from = tx_n;
        if (one) add_1d(page[i], w); else add_2d(page[i], i ? page[i-1] : white, w);
        if (coding != T4_MMR) while (tx_n - from + (coding == T4_MR ? 13 : 12) < min_bits) add("0");
    }
    row_at[rows] = tx_n;
    if (how & NO_RTC) return;
    if (coding == T4_MMR) add("000000000001000000000001");
    else for (i = 0; i < 6; i++) add(coding == T4_MR ? "0000000000011" : "000000000001");
}

/* bits to octets, the first one lowest */
static long pack(const char *s, long n, uint8_t *out)
{
    long i;
    memset(out, 0, (size_t)(n + 7) / 8);
    for (i = 0; i < n; i++) if (s[i] == '1') out[i/8] |= (uint8_t)(1 << i % 8);
    return (n + 7) / 8;
}

/* ---- the plain decoder ---- */

typedef struct { long rows, bad; int run, bad_run, ended; uint32_t hash; } seen_t;

static void see(seen_t *s, const uint8_t *p, int w, int bad)
{
    int x;
    s->rows++;
    if (bad) { s->bad++; if (++s->run > s->bad_run) s->bad_run = s->run; } else s->run = 0;
    s->hash = (s->hash ^ (uint32_t)bad) * 16777619u;
    for (x = 0; x < w; x += 8) {
        int j, v = 0;
        for (j = 0; j < 8; j++) v = v << 1 | (x + j < w ? p[x+j] : 0);
        s->hash = (s->hash ^ (uint32_t)v) * 16777619u;
    }
}

static int starts(const char *s, long n, const char *word)
{
    long l = (long)strlen(word);
    return l <= n && memcmp(s, word, (size_t)l) == 0;
}

/* a run at s[*at]: its pixels, -1 if there is none */
static int plain_run(const char *s, long n, long *at, int black)
{
    int sum = 0;
    for (;;) {
        int r;
        for (r = 0; r <= 2560; r += r < 64 ? 1 : 64)
            if (starts(s + *at, n - *at, word_of(black, r))) break;
        if (r > 2560) return -1;
        *at += (long)strlen(word_of(black, r));
        sum += r;
        if (sum > T4_MAX_WIDTH) return -1;
        if (r < 64) return sum;
    }
}

/* a row at s: how many bits it took, -1 if it is none */
static long plain_row(const char *s, long n, int two, const uint8_t *ref, uint8_t *p, int w)
{
    long at = 0;
    int a0 = two ? -1 : 0, c = 0, r;
    while (a0 < w) {
        if (!two) {
            if ((r = plain_run(s, n, &at, c)) < 0 || a0 + r > w) return -1;
            memset(p + a0, c, (size_t)r);
            a0 += r;
            c = !c;
        } else {
            static const struct { const char *s; int d; } v[7] = {
                {"1",0}, {"011",1}, {"010",-1}, {"000011",2}, {"000010",-2}, {"0000011",3}, {"0000010",-3} };
            int from = a0 < 0 ? 0 : a0, b1 = find(ref, w, a0, c), b2 = changing(ref, w, b1), i;
            if (starts(s + at, n - at, "0001")) {
                if (b2 >= w) return -1;
                at += 4;
                memset(p + from, c, (size_t)(b2 - from));
                a0 = b2;
            } else if (starts(s + at, n - at, "001")) {
                at += 3;
                for (i = 0; i < 2; i++) {
                    if ((r = plain_run(s, n, &at, c ^ i)) < 0 || from + r > w) return -1;
                    memset(p + from, c ^ i, (size_t)r);
                    from += r;
                }
                a0 = from;
            } else {
                for (i = 0; i < 7; i++) if (starts(s + at, n - at, v[i].s)) break;
                if (i == 7 || b1 + v[i].d <= a0 || b1 + v[i].d > w) return -1;
                at += (long)strlen(v[i].s);
                memset(p + from, c, (size_t)(b1 + v[i].d - from));
                a0 = b1 + v[i].d;
                c = !c;
            }
        }
    }
    return at;
}

static seen_t plain_decode(t4_coding coding, int w, const char *s, long n)
{
    static uint8_t good[T4_MAX_WIDTH], p[T4_MAX_WIDTH];
    seen_t o;
    long at = 0;
    int eols = 0, two = coding == T4_MMR, known = coding != T4_MR;
    memset(&o, 0, sizeof o);
    memset(good, 0, sizeof good);
    while (at < n && !o.ended) {
        long end = at, used, i;
        int z = 0, eol = 0, any = 0;
        if (coding == T4_MMR) {
            /* EOFB, fill before either half allowed; it may be cut short */
            for (i = at; i < n && s[i] == '0'; i++) z++;
            if (i == n) break;
            if (z >= 11) {
                for (z = 0, i++; i < n && s[i] == '0'; i++) z++;
                if (i == n) break;
                if (z >= 11) { o.ended = 1; break; }
                see(&o, good, w, 1);
                break;
            }
            used = plain_row(s + at, n - at, 1, good, p, w);
            if (used < 0) { see(&o, good, w, 1); break; }
            memcpy(good, p, (size_t)w);
            see(&o, good, w, 0);
            at += used;
            continue;
        }
        /* up to the next EOL, wherever the code words are */
        for (; end < n && !eol; end++) {
            if (s[end] == '0') { z++; continue; }
            if (z >= 11) eol = 1; else any = 1;
            z = 0;
        }
        if (any || !eol) {
            if (!any) break;            /* zeros to the end */
            used = two && !known ? -1 : plain_row(s + at, end - at, two, good, p, w);
            if (used >= 0) {
                for (z = 0, i = at + used; i < end && s[i] == '0'; i++) z++;
                if (eol ? z < 11 || i != end - 1 : i != end) used = -1;
            }
            if (used >= 0) memcpy(good, p, (size_t)w);
            if (used < 0 && !eol && eols > 1) break;    /* the rest of a broken RTC */
            if (used >= 0 || !eol || o.rows || eols) {  /* else not yet the page */
                see(&o, good, w, used < 0);
                known = used >= 0;
                eols = 0;
            }
        }
        at = end;
        if (!eol) break;
        if (++eols == 6) { o.ended = 1; break; }
        two = 0;
        if (coding == T4_MR) { if (at >= n) break; two = s[at++] == '0'; }
    }
    return o;
}

/* ---- ours ---- */

typedef struct { seen_t s; int w; } sink_t;
static void sink(void *user, const uint8_t *row, int bad)
{
    sink_t *k = user;
    uint8_t p[T4_MAX_WIDTH];
    int x;
    for (x = 0; x < k->w; x++) p[x] = row[x/8] >> (7 - x % 8) & 1;
    if (k->w % 8) check((row[k->w/8] & (0xff >> k->w % 8)) == 0, "pixels past the width", k->w, 0);
    see(&k->s, p, k->w, bad);
}

/* chunk: 0 all at once, else at random, that many octets at most */
static seen_t our_decode(t4_coding coding, int w, const uint8_t *data, long n, int chunk)
{
    static t4_dec_t d;
    sink_t k;
    long at = 0;
    int end = 0;
    memset(&k, 0, sizeof k);
    k.w = w;
    check(t4_dec_init(&d, coding, w, sink, &k) == 0, "decoder init", w, 0);
    do {
        long m = chunk ? 1 + upto(chunk) : n;
        uint8_t *part;
        if (m > n - at) m = n - at;
        part = malloc((size_t)m + 1);   /* so that a sanitizer sees a read too far */
        if (!part) exit(1);
        memcpy(part, data + at, (size_t)m);
        end = t4_dec_bits(&d, part, (size_t)m);
        free(part);
        at += m;
    } while (at < n);
    check(t4_dec_end(&d) == k.s.rows, "rows returned", t4_dec_rows(&d), k.s.rows);
    check(t4_dec_end(&d) == k.s.rows, "a second end", t4_dec_rows(&d), k.s.rows);
    check(t4_dec_bad(&d) == k.s.bad && t4_dec_bad_run(&d) == k.s.bad_run, "bad rows counted", t4_dec_bad(&d), k.s.bad);
    k.s.ended = end;
    return k.s;
}

static int same(seen_t a, seen_t b)
{
    return a.rows == b.rows && a.bad == b.bad && a.bad_run == b.bad_run && a.ended == b.ended && a.hash == b.hash;
}

static uint8_t octets[BITS_MAX / 8 + 1], ours[BITS_MAX / 8 + 1];

/* what is in s, by both decoders, whole and in parts */
static seen_t both(t4_coding coding, int w, const char *s, long bits, const char *what)
{
    static char padded[BITS_MAX + 9];
    long n = pack(s, bits, octets);
    seen_t a, b, c;
    memcpy(padded, s, (size_t)bits);
    memset(padded + bits, '0', (size_t)(n * 8 - bits));
    a = plain_decode(coding, w, padded, n * 8);
    b = our_decode(coding, w, octets, n, 0);
    c = our_decode(coding, w, octets, n, 1 + upto(9));
    check(same(a, b), what, a.rows * 1000 + a.bad, b.rows * 1000 + b.bad);
    check(same(b, c), "in parts", b.rows, c.rows);
    return b;
}

static void to_row(const uint8_t *p, int w, uint8_t *row)
{
    int x;
    memset(row, 0, (size_t)(w + 7) / 8);
    for (x = 0; x < w; x++) row[x/8] |= (uint8_t)(p[x] << (7 - x % 8));
    /* what is past the width is nobody's business */
    if (w % 8) row[w/8] |= (uint8_t)(rnd() & (0xffu >> w % 8));
}

/* the page through our coder, bit for bit the plain one's, then back */
static void round_trip(t4_coding coding, int w, int rows, int k, int min_bits, const char *what)
{
    static t4_enc_t e;
    static uint8_t out[T4_ENC_MAX];
    uint8_t row[T4_ROW_OCTETS];
    long n = 0, m;
    int i, r;
    seen_t s;
    sink_t want;
    check(t4_enc_init(&e, coding, w, k, min_bits) == 0, "coder init", w, k);
    for (i = 0; i < rows; i++) {
        to_row(page[i], w, row);
        /* without room: refused, and can come again; or no octet was due */
        r = upto(8) ? -1 : t4_enc_row(&e, row, out, (size_t)upto(3));
        if (r < 0) r = t4_enc_row(&e, row, out, sizeof out);
        if (!check(r >= 0 && r <= T4_ENC_MAX, "a row's octets", w, r)) return;
        memcpy(ours + n, out, (size_t)r);
        n += r;
    }
    r = t4_enc_end(&e, out, sizeof out);
    if (!check(r > 0, "the end's octets", w, r)) return;
    memcpy(ours + n, out, (size_t)r);
    n += r;
    plain_page(coding, w, rows, k, min_bits, 0);
    m = pack(tx, tx_n, octets);
    check(m == n && !memcmp(ours, octets, (size_t)n), what, m, n);
    memset(&want, 0, sizeof want);
    for (i = 0; i < rows; i++) see(&want.s, page[i], w, 0);
    want.s.ended = 1;
    s = our_decode(coding, w, ours, n, 0);
    check(same(s, want.s), what, s.rows, s.bad);
    s = our_decode(coding, w, ours, n, 1 + upto(5));
    check(same(s, want.s), "in parts", s.rows, s.bad);
}

/* ---- the pages ---- */

static void make_row(uint8_t *p, const uint8_t *above, int w, int kind)
{
    int x, c, n;
    switch (kind) {
    case 0: memset(p, 0, (size_t)w); break;
    case 1: memset(p, 1, (size_t)w); break;
    case 2: for (x = 0; x < w; x++) p[x] = x & 1; break;
    case 3: for (x = 0; x < w; x++) p[x] = !(x & 1); break;
    case 4: for (x = 0; x < w; x++) p[x] = rnd() & 1; break;
    case 5: case 6:                     /* runs, short and long */
        for (x = 0, c = upto(2); x < w; c = !c)
            for (n = 1 + upto(kind == 5 ? 12 : 1 + upto(w)); n > 0 && x < w; n--) p[x++] = (uint8_t)c;
        break;
    case 7: case 8:                     /* the row above, a pixel to the side */
        for (x = 0; x < w; x++) {
            int y = kind == 7 ? x - 1 : x + 1;
            p[x] = above && y >= 0 && y < w ? above[y] : 0;
        }
        break;
    default:                            /* the row above with its edges moved */
        for (x = 0; x < w; x++) p[x] = above ? above[x] : 0;
        for (n = 1 + upto(1 + w / 40); n > 0; n--) {
            int at = upto(w), len = 1 + upto(6);
            c = upto(2);
            while (len-- && at < w) p[at++] = (uint8_t)c;
        }
    }
}
static void make_page(int w, int rows, int kind)        /* -1: all kinds, 20: like print */
{
    int i;
    for (i = 0; i < rows; i++) {
        int k = kind;
        if (kind == -1) k = upto(12);
        if (kind == 20) k = i == 0 ? 6 : upto(10) == 0 ? (upto(2) ? 0 : 6) : 9;
        make_row(page[i], i ? page[i-1] : NULL, w, k);
    }
}

static const t4_coding all[3] = { T4_MH, T4_MR, T4_MMR };

/* every run in both colours, so every word: at the start, the middle and
 * the end of a row, 2560 and 1728 make-ups before it too */
static void words(void)
{
    static const int len[] = { 0, 1, 2, 3, 13, 62, 63, 64, 65, 127, 128, 1727, 1728, 1791, 1792, 1855,
                               2559, 2560, 2561, 2623, 2624, 2625, 2687, 2688, 4287, 4288, 4352, 4799, 4800 };
    int c, r, i, w = T4_MAX_WIDTH;
    for (c = 0; c < 2; c++) {
        int rows = 0;
        for (r = 0; r < 64 + 41 + (int)(sizeof len / sizeof *len); r++) {
            int run = r < 64 ? r : r < 105 ? (r - 64) * 64 : len[r - 105];
            for (i = 0; i < 3; i++) {   /* short: every run still, at one of the three */
                uint8_t *p = page[rows];
                if (PART(0, i != r % 3)) continue;
                memset(p, !c, (size_t)w);
                memset(p + (i == 0 ? 7 : i == 1 ? 0 : w - run), c, (size_t)run);
                rows++;
            }
        }
        for (i = 0; i < 3; i++) round_trip(all[i], w, rows, 2, 0, "every word");
    }
    /* and each by itself against its string: a row of that run, then the
     * rest. Every 13 bits there are as a row's start: the plain decoder
     * says which are words and which are not */
    for (r = 0; r < 8192; r += PART(1, 7)) {
        int j;
        tx_n = 0;
        add("000000000001");
        if (r & 1) add("00110101");             /* so that black comes next */
        for (j = 12; j >= 0; j--) add(r >> j & 1 ? "1" : "0");
        add("0011010100110101");
        add("000000000001");
        both(T4_MH, 1 + upto(64), tx, tx_n, "every 13 bits");
        tx_n = 0;
        for (j = 12; j >= 0; j--) add(r >> j & 1 ? "1" : "0");
        add("1111");
        both(T4_MMR, 1 + upto(20), tx, tx_n, "every 13 bits, 2-D");
    }
}

/* octets worked out by hand from the tables, so that the plain coder and
 * ours cannot be wrong in the same way */
static void by_hand(void)
{
    static t4_enc_t e;
    uint8_t row[T4_ROW_OCTETS], out[T4_ENC_MAX];
    char s[200];
    int i, n;
    memset(row, 0, sizeof row);
    /* EOL, 1728 white, 0 white: 00000000 00010100 11011001 10101 */
    t4_enc_init(&e, T4_MH, 1728, 0, 0);
    n = t4_enc_row(&e, row, out, sizeof out);
    n += t4_enc_end(&e, out + n, sizeof out - (size_t)n);
    for (i = 0; i < n * 8 && i < 199; i++) s[i] = out[i/8] >> i % 8 & 1 ? '1' : '0';
    s[i] = 0;
    check(!strcmp(s, "00000000000101001101100110101"
        "000000000001000000000001000000000001000000000001000000000001000000000001" "000"), "a white row, MH", n, 0);
    /* 16 wide: 3 black, 5 white, 8 black. Then the first edge gone to 5 */
    row[0] = 0xe0; row[1] = 0xff;
    t4_enc_init(&e, T4_MR, 16, 2, 0);
    n = t4_enc_row(&e, row, out, sizeof out);
    row[0] = 0xf8;
    n += t4_enc_row(&e, row, out + n, sizeof out - (size_t)n);
    n += t4_enc_end(&e, out + n, sizeof out - (size_t)n);
    for (i = 0; i < n * 8 && i < 199; i++) s[i] = out[i/8] >> i % 8 & 1 ? '1' : '0';
    s[i] = 0;
    check(!strcmp(s, "0000000000011" "00110101" "10" "1100" "000101"
        "0000000000010" "1" "000011" "1" "1"
        "000000000001100000000000110000000000011000000000001100000000000110000000000011" "000"), "two rows, MR", n, 0);
    /* a white row, then T.6's two EOLs */
    t4_enc_init(&e, T4_MMR, 1728, 0, 0);
    memset(row, 0, sizeof row);
    n = t4_enc_row(&e, row, out, sizeof out);
    n += t4_enc_end(&e, out + n, sizeof out - (size_t)n);
    check(n == 4 && out[0] == 0x01 && out[1] == 0x10 && out[2] == 0x00 && out[3] == 0x01, "a white row, MMR", n, out[1]);
}

static const int widths[] = { 1, 2, 7, 8, 9, 31, 64, 65, 864, 1216, 1728, 2048, 2432, 2592, 3456, 4096, 4863, 4864 };
#define WIDTHS (int)(sizeof widths / sizeof *widths)

static void pages(void)
{
    static const int ks[] = { 1, 2, 4, 8, 24 }, mins[] = { 0, 1, 48, 96, 576, 5000 };
    int i, j, c, k, m, rows;            /* one rnd() a statement: the order of arguments is the compiler's */
    for (i = 0; i < WIDTHS; i++)
        for (c = 0; c < 3; c++) {
            for (j = PART(0, (i + c) % 5); j <= 9; j += PART(1, 5)) {
                make_page(widths[i], 12, j);
                round_trip(all[c], widths[i], 12, 4, 0, "one kind of row");
            }
            for (j = PART(0, (i + c) % 2); j < PART(8, 2); j += PART(1, 2)) {
                make_page(widths[i], PART(40, 20), j & 1 ? 20 : -1);
                k = ks[upto(5)];
                m = mins[upto(6)];
                round_trip(all[c], widths[i], PART(40, 20), k, m, "mixed rows");
            }
        }
    for (j = 0; j < PART(1500, 150); j++) {
        int w = 1 + upto(upto(4) ? 200 : T4_MAX_WIDTH);
        rows = 1 + upto(10);
        k = 1 + upto(6);
        m = mins[upto(6)];
        make_page(w, rows, -1);
        round_trip(all[j % 3], w, rows, k, m, "any width");
    }
    round_trip(T4_MH, 1728, 0, 0, 0, "no rows, MH");
    round_trip(T4_MR, 1728, 0, 2, 0, "no rows, MR");
    round_trip(T4_MMR, 1728, 0, 0, 0, "no rows, MMR");
}

/* what other terminals may send */
static void variants(void)
{
    int c, how, i, cut;
    seen_t s;
    for (i = 0; i < PART(40, 4); i++)
        for (c = 0; c < 2; c++)
            for (how = 0; how < 16; how++) {
                int w = widths[2 + upto(WIDTHS - 2)];
                make_page(w, 20, 20);
                plain_page(all[c], w, 20, 4, upto(300), how);
                s = both(all[c], w, tx, tx_n, "variants");
                check(s.rows == 20 && s.bad == 0, "variants: all rows good", s.rows, s.bad);
                check(s.ended == !(how & NO_RTC), "variants: the end", s.ended, how);
            }
    /* what the line carried ahead of the first EOL (idle ones: a USR 56K hands
     * them over) is no row. One gone wrong after that EOL is, and in MR it
     * takes the row coded against it along */
    for (c = 0; c < 2; c++)
        for (cut = 1; cut <= 200; cut++) {
            make_page(1728, 5, 20);
            plain_page(all[c], 1728, 5, 2, 0, 0);
            memmove(tx + cut, tx, (size_t)tx_n);
            memset(tx, '1', (size_t)cut);
            tx_n += cut;
            s = both(all[c], 1728, tx, tx_n, "ones first");
            check(s.rows == 5 && s.bad == 0 && s.ended, "ones first: rows", s.rows, s.bad);
        }
    for (c = 0; c < 2; c++) {
        make_page(1728, 5, 0);
        plain_page(all[c], 1728, 5, 2, 0, 0);
        memset(tx + (c ? 13 : 12), '1', 9);
        s = both(all[c], 1728, tx, tx_n, "a bad first row");
        check(s.rows == 5 && s.bad == 1 + c && s.ended, "a bad first row: rows", s.rows, s.bad);
    }
    /* the end cut short anywhere: no row more or less, and no bad one */
    for (c = 0; c < 3; c++) {
        make_page(1728, 10, 20);
        plain_page(all[c], 1728, 10, 2, 0, 0);
        for (cut = 0; row_at[10] + cut <= tx_n; cut++) {
            s = both(all[c], 1728, tx, row_at[10] + cut, "a short end");
            check(s.rows == 10 && s.bad == 0, "a short end: rows", s.rows, s.bad);
            check(s.ended == (row_at[10] + cut >= tx_n - (c == 1)), "a short end: ended", cut, s.ended);
        }
    }
    /* after the end nothing counts */
    for (c = 0; c < 3; c++) {
        make_page(1728, 10, 20);
        plain_page(all[c], 1728, 10, 2, 0, 0);
        for (i = 0; i < 5000; i++) add(rnd() & 1 ? "1" : "0");
        s = both(all[c], 1728, tx, tx_n, "after the end");
        check(s.rows == 10 && s.bad == 0 && s.ended, "after the end: rows", s.rows, s.bad);
    }
    /* uncompressed mode: a bad row, and MH and MR go on */
    for (c = 0; c < 3; c++) {
        static const char *const ext[3] = { "00110101000000001111", "0000001111", "0000001111" };
        make_page(64, 1, 0);
        plain_page(all[c], 64, 1, 2, 0, NO_RTC);
        if (c == 0) add("000000000001");
        if (c == 1) add("0000000000010");
        add(ext[c]); add("0101011011");
        if (c == 0) add("0000000000011101100110101000000000001");
        if (c == 1) add("00000000000111101100110101000000000001");
        s = both(all[c], 64, tx, tx_n, "uncompressed");
        check(s.bad == 1 && s.rows == (c == 2 ? 2 : 3), "uncompressed: rows", s.rows, s.bad);
    }
    /* a long run in more words than it needs, with empty ones between, and
     * a row above made of them: it has no edge there */
    tx_n = 0;
    add("0000000000011"); add(white_make[0]); add(white_term[0]); add(black_term[0]); add(white_make[0]);
    add(white_make[0]); add(white_term[8]);                     /* 200 white */
    add("0000000000010"); add("1");
    add("0000000000011");
    s = both(T4_MR, 200, tx, tx_n, "empty runs");
    check(s.rows == 2 && s.bad == 0, "empty runs: rows", s.rows, s.bad);
}

/* ---- errors ---- */

typedef struct { int n, bad[ROWS_MAX + 8]; uint8_t px[ROWS_MAX + 8][T4_ROW_OCTETS]; } kept_t;
static kept_t kept;
static void keep(void *user, const uint8_t *row, int bad)
{
    kept_t *k = user;
    if (k->n >= ROWS_MAX + 8) return;
    k->bad[k->n] = bad;
    memcpy(k->px[k->n++], row, T4_ROW_OCTETS);
}

/* A page of 60 rows with bits first to last of row r's (EOL and all) hit:
 * ahead of the hit all is as sent; from the row that MR's K allows for, it
 * is again. *wrong: rows given as good that are not */
static void hit(t4_coding coding, int w, int k, int burst, long *bad, long *wrong, long *missed)
{
    static t4_dec_t d;
    int rows = 60, r = 5 + upto(40), i, j, off, next;
    long at, n;
    uint8_t want[T4_ROW_OCTETS];
    make_page(w, rows, 20);
    plain_page(coding, w, rows, k, 0, 0);
    memcpy(bad_tx, tx, (size_t)tx_n);
    at = row_at[r] + upto((int)(row_at[r+1] - row_at[r]));
    bad_tx[at] ^= 1;
    for (i = 1; i < burst; i++) if (rnd() & 1) bad_tx[at+i] ^= 1;
    n = pack(bad_tx, tx_n, octets);
    memset(&kept, 0, sizeof kept);
    t4_dec_init(&d, coding, w, keep, &kept);
    check(t4_dec_bits(&d, octets, (size_t)n) == 1, "hit: the end is found", r, at);
    t4_dec_end(&d);
    *bad += t4_dec_bad(&d);
    if (!t4_dec_bad(&d)) (*missed)++;
    /* the hit may take in the row after it, whose EOL is hit, then the
     * two-dimensional ones after that */
    for (i = r; row_at[i+1] <= at + burst - 1; ) i++;
    next = i + 1;
    if (coding == T4_MR) next = (i / k + 1) * k;
    if (next + k >= rows) return;
    off = kept.n - rows;
    check(off >= -(next - r) - 1 && off <= 1 + burst / 12, "hit: rows lost or made up", off, r);
    for (i = 0; i < kept.n; i++) {
        int sent = i < r ? i : i - off;
        if (sent < 0 || sent >= rows) { check(0, "hit: out of place", i, off); return; }
        memset(want, 0, sizeof want);
        for (j = 0; j < w; j++) want[j/8] |= (uint8_t)(page[sent][j] << (7 - j % 8));
        /* a lost EOL, or tag, costs the group after it as well */
        if (i < r - 1 || sent > next + (coding == T4_MR ? k : 1))
            check(!kept.bad[i] && !memcmp(kept.px[i], want, sizeof want), "hit: a row far from it", sent, r);
        else if (!kept.bad[i]) {
            int found = 0;
            for (j = 0; j < rows && !found; j++) {
                int x, eq = 1;
                for (x = 0; x < w && eq; x++) eq = (kept.px[i][x/8] >> (7 - x % 8) & 1) == page[j][x];
                found = eq;
            }
            *wrong += !found;
        }
    }
    both(coding, w, bad_tx, tx_n, "hit: both decoders");
}

static void errors(void)
{
    static const int bursts[] = { 1, 1, 8, 60, 400 };
    int c, b, i, tries = PART(400, 40);
    for (c = 0; c < 2; c++)
        for (b = 0; b < 5; b++) {
            long bad = 0, wrong = 0, missed = 0;
            for (i = 0; i < tries; i++) hit(all[c], b == 1 ? 2432 : 1728, c ? 4 : 1, bursts[b], &bad, &wrong, &missed);
            printf("  %s, %3d bit%s hit, %d times: %ld bad rows, %ld wrong rows given as good, %ld hits not seen\n",
                c ? "MR K 4" : "MH    ", bursts[b], bursts[b] > 1 ? "s" : " ", tries, bad, wrong, missed);
            check(bad >= tries * 9 / 10, "hits are seen", bad, tries);
            check(bad <= (long)tries * (c ? 6 : 3) + (long)tries * bursts[b] / 20, "hits stay small", bad, tries);
        }
    /* MMR: up to the hit, then nothing more than the one bad row */
    for (i = 0; i < PART(300, 30); i++) {
        seen_t s;
        make_page(1728, 30, 20);
        plain_page(T4_MMR, 1728, 30, 0, 0, 0);
        tx[upto((int)tx_n)] ^= 1;
        s = both(T4_MMR, 1728, tx, tx_n, "MMR hit");
        check(s.bad <= 1 && !(s.bad && s.ended), "MMR stops", s.bad, s.ended);
    }
}

static void fuzz(void)
{
    int i, j;
    for (i = 0; i < PART(12000, 1200); i++) {
        t4_coding c = all[i % 3];
        int w = upto(3) ? 1 + upto(100) : widths[upto(WIDTHS)], kind = upto(4);
        long n;
        if (kind == 0) {                /* noise, more zeros or more ones */
            int p = 1 + upto(15);
            for (n = 1 + upto(6000), j = 0; j < n; j++) bad_tx[j] = upto(16) < p ? '1' : '0';
        } else {
            int k = 1 + upto(4), least = upto(2) ? 0 : upto(200);
            make_page(w, 8, upto(3) ? 20 : -1);
            plain_page(c, w, 8, k, least, upto(16));
            n = tx_n;
            memcpy(bad_tx, tx, (size_t)n);
            for (j = 1 + upto(kind == 1 ? 3 : 30); j > 0 && n > 40; j--) {
                long a = upto((int)n - 32), b = upto((int)n - 32), l = upto(32);
                if (kind == 3 && upto(2)) memmove(bad_tx + a, bad_tx + b, (size_t)l);
                else if (kind == 3) { memmove(bad_tx + a, bad_tx + a + l, (size_t)(n - a - l)); n -= l; }
                else bad_tx[a] ^= 1;
            }
        }
        both(c, w, bad_tx, n, "fuzz");
    }
    /* zeros, ones and words of no pixels without end */
    for (i = 0; i < 3; i++) {
        static uint8_t data[PART(200000, 4000)];     /* ones are a row a bit in MMR */
        memset(data, 0, sizeof data);
        our_decode(all[i], 1728, data, sizeof data, 0);
        memset(data, 0xff, sizeof data);
        our_decode(all[i], T4_MAX_WIDTH, data, sizeof data, 0);
        tx_n = 0;
        if (i == 2) add("001");
        while (tx_n < PART(1000000, 100000)) add(i == 2 && upto(2) ? "001" "001101010000110111" : "001101010000110111");
        both(all[i], 1728, tx, tx_n, "empty words");
    }
}

static void limits(void)
{
    static t4_enc_t e;
    static t4_dec_t d;
    static uint8_t out[T4_ENC_MAX];
    uint8_t row[T4_ROW_OCTETS];
    int c, i, j, most = 0;
    check(t4_enc_init(&e, T4_MH, 0, 0, 0) < 0 && t4_enc_init(&e, T4_MH, T4_MAX_WIDTH + 1, 0, 0) < 0, "coder widths", 0, 0);
    check(t4_enc_init(&e, T4_MR, 1728, 0, 0) < 0, "K of 0", 0, 0);
    check(t4_enc_init(&e, T4_MH, 1728, 0, -1) < 0 && t4_enc_init(&e, T4_MH, 1728, 0, T4_ENC_MAX * 8) < 0, "least bits", 0, 0);
    check(t4_dec_init(&d, T4_MH, 0, NULL, NULL) < 0 && t4_dec_init(&d, T4_MH, T4_MAX_WIDTH + 1, NULL, NULL) < 0, "decoder widths", 0, 0);
    /* the longest rows: many short runs, the row above of no help */
    for (c = 0; c < 3; c++)
        for (i = 0; i < PART(400, 40); i++) {
            int x = 0, k = 0, a = 1 + upto(3), b = 1 + upto(5), r;
            t4_enc_init(&e, all[c], T4_MAX_WIDTH, 2, 0);
            for (j = 0; j < 2; j++) {
                for (x = 0; x < T4_MAX_WIDTH; k = !k)
                    for (r = upto(20) ? (k ? a : b) : 1 + upto(6); r > 0 && x < T4_MAX_WIDTH; r--) page[j][x++] = (uint8_t)k;
                if (j == 0 && upto(2)) memset(page[0], 0, T4_MAX_WIDTH);
                to_row(page[j], T4_MAX_WIDTH, row);
                r = t4_enc_row(&e, row, out, sizeof out);
                check(r >= 0, "a long row fits", r, c);
                if (r > most) most = r;
            }
        }
    printf("  the longest row met: %d octets of T4_ENC_MAX's %d\n", most, T4_ENC_MAX);
    /* two at a time do not meet, and a copy goes on by itself */
    {
        static t4_dec_t a, b;
        make_page(1728, 30, 20);
        plain_page(T4_MR, 1728, 30, 4, 0, 0);
        j = (int)pack(tx, tx_n, octets);
        t4_dec_init(&a, T4_MR, 1728, NULL, NULL);
        t4_dec_bits(&a, octets, (size_t)j / 2);
        b = a;
        t4_dec_bits(&a, octets + j / 2, (size_t)(j - j / 2));
        t4_dec_bits(&b, octets + j / 2, (size_t)(j - j / 2));
        check(t4_dec_end(&a) == 30 && t4_dec_end(&b) == 30 && !t4_dec_bad(&a) && !t4_dec_bad(&b), "a copy", t4_dec_rows(&a), t4_dec_rows(&b));
    }
}

/* the end cut short, and what a modem makes of the carrier going off behind it */
static void test_broken_end(void)
{
    static const t4_coding all[2] = { T4_MH, T4_MR };
    int c;
    seen_t s;
    for (c = 0; c < 2; c++) {
        int eol = 12 + c, k;
        for (k = 1; k < 6; k++) {
            make_page(1728, 10, 20);
            plain_page(all[c], 1728, 10, 2, 0, 0);
            tx_n = row_at[10] + k * eol;
            add("0011011101000010101100");
            s = both(all[c], 1728, tx, tx_n, "a broken end");
            check(s.rows == 10 + (k == 1) && s.bad == (k == 1) && !s.ended, "a broken end: rows", s.rows, s.bad);
        }
    }
}

int main(void)
{
    by_hand();
    words();
    pages();
    variants();
    errors();
    fuzz();
    limits();
    test_broken_end();
    printf("test_t4: %ld checks, %ld failures\n", checks, failures);
    return failures != 0;
}
