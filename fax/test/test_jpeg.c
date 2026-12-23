/* The fax JPEG coder (fax/jpeg.h). The arithmetic against floating point,
 * round trips over sizes and options, streams made here by a writer of the
 * test's own (any sampling, any tables), and broken ones. What is printed is
 * the same on every target; the sums are of the streams and pages themselves.
 * Outside programs were run by hand, see the commit. */
#include "test.h"
#include "jpeg.h"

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

#define MAXS 700000
static uint8_t strm[MAXS];
static size_t nstrm;
static void put(void *u, const uint8_t *p, size_t n)
{
    (void)u;
    if (nstrm + n > MAXS) { CHECK(!"stream too long"); return; }
    memcpy(strm + nstrm, p, n);
    nstrm += n;
}

#define MAXP 700000
static uint8_t page[MAXP], got[MAXP];
static size_t ngot;
static jpeg_enc_t enc;
static jpeg_dec_t dec;
static void take_row(void *u, const uint8_t *row)
{
    size_t n = (size_t)dec.info.width * (size_t)jpeg_col_octets(&dec.col);
    (void)u;
    if (ngot + n <= MAXP) memcpy(got + ngot, row, n);
    ngot += n;
}

static jpeg_cfg cfg_of(int w, int h, int colour)
{
    jpeg_cfg c;
    memset(&c, 0, sizeof c);
    c.space = JPEG_LAB; c.width = w; c.height = h; c.colour = colour; c.quality = 75;
    return c;
}
static int octets_px(const jpeg_cfg *c)
{
    return (c->colour ? 3 : 1) * (c->space == JPEG_RAW && c->bits == 12 ? 2 : 1);
}

/* a page: slopes, an edge, a little noise */
static void draw(const jpeg_cfg *c, int h, int noise)
{
    int x, y, k, n = c->colour ? 3 : 1, wide = octets_px(c) > n;
    uint8_t *p = page;
    for (y = 0; y < h; y++)
        for (x = 0; x < c->width; x++)
            for (k = 0; k < n; k++) {
                int v = 40 + (x * (3 - k) + y * (k + 1)) % 170;
                if ((x + y) / 9 % 5 == 0) v = 255 - v;
                if (noise) v += rnd(noise);
                v &= 255;
                if (wide) { *p++ = (uint8_t)(v >> 4); *p++ = (uint8_t)(v << 4 | v >> 4); }
                else *p++ = (uint8_t)v;
            }
}

/* codes the page's h rows; the work area has not an octet too many, so that
 * the sanitizers see a step outside */
static int code(const jpeg_cfg *c, int h)
{
    size_t n = jpeg_enc_work(c);
    void *w = malloc(n);
    int y, r;
    nstrm = 0;
    r = jpeg_enc_init(&enc, c, w, n - 1, put, NULL);
    CHECK_EQ_I(r, JPEG_ENOMEM);
    r = jpeg_enc_init(&enc, c, w, n, put, NULL);
    for (y = 0; y < h && !r; y++) r = jpeg_enc_row(&enc, page + (size_t)y * (size_t)(c->width * octets_px(c)));
    if (!r) r = jpeg_enc_end(&enc);
    free(w);
    return r;
}

/* decodes n octets in pieces of up to `piece`; the work as said */
static int decode(jpeg_space space, const uint8_t *s, size_t n, int piece, size_t work)
{
    void *w = malloc(work ? work : 1);
    int r = 0;
    ngot = 0;
    CHECK_EQ_I(jpeg_dec_init(&dec, space, w, work, take_row, NULL), 0);
    while (n && !r) {
        size_t k = (size_t)(piece > 1 ? 1 + rnd(piece) : 1);
        uint8_t *copy;
        if (k > n) k = n;
        copy = malloc(k);               /* reading past a piece must show */
        memcpy(copy, s, k);
        r = jpeg_dec_data(&dec, copy, k);
        free(copy);
        s += k; n -= k;
    }
    free(w);
    return r;
}

static void compare(size_t n, int wide, int *worst, long *mean100)
{
    size_t i, step = wide ? 2 : 1;
    long long all = 0;
    *worst = 0;
    for (i = 0; i < n; i += step) {
        int a = wide ? page[i] << 8 | page[i+1] : page[i], b = wide ? got[i] << 8 | got[i+1] : got[i];
        int e = a > b ? a - b : b - a;
        if (e > *worst) *worst = e;
        all += e;
    }
    *mean100 = (long)(all * 100 / (long long)(n / step));
}

/* ---- 1: colour ---- */

static const int16_t t42[6] = { 0, 100, 128, 170, 96, 200 };

/* L*, a*, b* of an sRGB colour under D50, in floating point */
static void lab_ref(const uint8_t *p, double lab[3])
{
    static const double m[9] = { 0.4360747, 0.3850649, 0.1430804, 0.2225045, 0.7168786, 0.0606169, 0.0139322, 0.0971045, 0.7141733 };
    static const double w[3] = { 0.96422, 1, 0.82521 };
    double l[3], f[3];
    int i;
    for (i = 0; i < 3; i++) l[i] = p[i] / 255.0 <= 0.04045 ? p[i] / 255.0 / 12.92 : pow((p[i] / 255.0 + 0.055) / 1.055, 2.4);
    for (i = 0; i < 3; i++) {
        double t = (m[3*i] * l[0] + m[3*i+1] * l[1] + m[3*i+2] * l[2]) / w[i];
        f[i] = t > 0.008856 ? pow(t, 1 / 3.0) : 7.787 * t + 16 / 116.0;
    }
    lab[0] = 116 * f[1] - 16; lab[1] = 500 * (f[0] - f[1]); lab[2] = 200 * (f[1] - f[2]);
}

/* from one colour to another: degrees of hue, and how far in L*a*b* */
static double turned(const double *a, const double *b)
{
    double d = fabs(atan2(b[2], b[1]) - atan2(a[2], a[1])) * 180 / 3.14159265358979323846;
    return d > 180 ? 360 - d : d;
}
static double far(const double *a, const double *b)
{
    double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrt(x * x + y * y + z * z);
}

/* All of sRGB into T.42's gamut. The offset is added after the rounding, so
 * other offsets, with which nothing is cut, give the steps as they would be:
 * inside the range the codes must be exactly these */
static void gamut_case(void)
{
    jpeg_col_t in, out, all[4];
    int bits, i, r, g, b, step = PART(5, 15);
    for (bits = 8; bits <= 12; bits += 4) {
        int top = (1 << bits) - 1, sh = bits - 8;
        long cut = 0;
        double hue = 0, dist = 0, alone = 0, hue_alone = 0;
        for (i = 0; i < 4; i++) {
            int16_t gam[6];
            memcpy(gam, t42, sizeof gam);
            gam[2] = i & 1 ? 230 : 20;
            gam[4] = i & 2 ? 230 : 20;
            jpeg_col_init(&all[i], JPEG_LAB, 1, bits, gam, jpeg_illum[0], 0);
        }
        jpeg_col_init(&in, JPEG_LAB, 1, bits, t42, jpeg_illum[0], 0);
        jpeg_col_init(&out, JPEG_LAB, 1, bits, t42, jpeg_illum[0], 1);
        for (r = 0; r < 256; r += step) for (g = 0; g < 256; g += step) for (b = 0; b < 256; b += step) {
            uint8_t p[3], q[3];
            double lab[3], got_lab[3];
            int n[3], u[3], k;
            p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
            lab_ref(p, lab);
            k = (lab[1] < 0) | (lab[2] < 0) << 1;
            jpeg_col_in(&all[k], p, u);
            CHECK(u[1] > 0 && u[1] < top && u[2] > 0 && u[2] < top);
            u[1] += (128 - (k & 1 ? 230 : 20)) * (1 << sh);
            u[2] += (96 - (k & 2 ? 230 : 20)) * (1 << sh);
            jpeg_col_in(&in, p, n);
            CHECK_EQ_I(n[0], u[0]);
            if (u[1] >= 0 && u[1] <= top && u[2] >= 0 && u[2] <= top) {
                CHECK(n[1] == u[1] && n[2] == u[2]);
                continue;
            }
            cut++;
            CHECK(n[1] == 0 || n[1] == top || n[2] == 0 || n[2] == top);        /* no paler than it must be */
            jpeg_col_out(&out, n, q);
            lab_ref(q, got_lab);
            hue += turned(lab, got_lab);
            CHECK(turned(lab, got_lab) < 1);
            dist += far(lab, got_lab);
            for (i = 1; i < 3; i++) n[i] = u[i] < 0 ? 0 : u[i] > top ? top : u[i];
            jpeg_col_out(&out, n, q);
            lab_ref(q, got_lab);
            hue_alone += turned(lab, got_lab);
            alone += far(lab, got_lab);
        }
        CHECK(cut > 0);
        CHECK(hue < hue_alone / 10);
        CHECK(dist < alone * 4 / 3);
        printf("  %d bits: %ld colours cut\n", bits, cut);
    }
    /* a narrow one that cuts both at once: the hue holds there too */
    for (r = 0; r < 256; r += 51) for (g = 0; g < 256; g += 51) for (b = 0; b < 256; b += 51) {
        static const int16_t narrow[6] = { 0, 100, 128, 60, 128, 40 };
        uint8_t p[3];
        double lab[3], coded[3];
        int n[3];
        p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
        lab_ref(p, lab);
        if (fabs(lab[1]) < 31 || fabs(lab[2]) < 21) continue;
        jpeg_col_init(&in, JPEG_LAB, 1, 12, narrow, jpeg_illum[0], 0);
        jpeg_col_in(&in, p, n);
        coded[0] = 0; coded[1] = (n[1] - 2048) * 60 / 4095.0; coded[2] = (n[2] - 2048) * 40 / 4095.0;
        CHECK(turned(lab, coded) < 0.3);
    }
    /* any gamut a page may be given, white or not in it */
    for (i = 0; i < PART(20000, 2000); i++) {
        int16_t gam[6];
        uint8_t p[3];
        int k, n[3];
        bits = i & 1 ? 12 : 8;
        for (k = 0; k < 6; k++) { int v = rnd(65536); gam[k] = (int16_t)(k & 1 ? 1 + v / 2 % (i % 3 ? 300 : 32767) : i % 3 ? v % 300 - 20 : v - 32768); }
        for (k = 0; k < 3; k++) p[k] = (uint8_t)rnd(256);
        jpeg_col_init(&in, JPEG_LAB, 1, bits, gam, jpeg_illum[0], 0);
        jpeg_col_in(&in, p, n);
        for (k = 0; k < 3; k++) CHECK(n[k] >= 0 && n[k] < 1 << bits);
    }
}

static void colour_case(void)
{
    static const int16_t own[6] = { 10, 110, 120, 240, 115, 260 };      /* wider than T.42's */
    static const uint8_t ct[4] = { 'C', 'T', 0x13, 0x88 }, bad[4] = { 'C', 'X', 0, 0 };
    static const int16_t none[6] = { 0, 100, 128, 0, 96, 200 };
    jpeg_col_t in, out;
    int bits, g, i, n[3], step = PART(3, 15);
    uint8_t p[3], q[3];
    printf("colour\n");
    CHECK_EQ_I(jpeg_col_init(&in, JPEG_LAB, 1, 8, t42, bad, 1), JPEG_EUNSUP);
    CHECK_EQ_I(jpeg_col_init(&in, JPEG_LAB, 1, 8, none, jpeg_illum[0], 1), JPEG_EDATA);
    CHECK(jpeg_illum_known(ct) && !jpeg_illum_known(bad));
    for (bits = 8; bits <= 12; bits += 4) {
        int top = (1 << bits) - 1, a0 = 128 << (bits - 8), b0 = 96 << (bits - 8), white[3];
        /* the greys: neutral, and back to what they were */
        jpeg_col_init(&in, JPEG_LAB, 1, bits, t42, jpeg_illum[0], 0);
        jpeg_col_init(&out, JPEG_LAB, 1, bits, t42, jpeg_illum[0], 1);
        for (g = 0; g < 256; g++) {
            jpeg_col_t gin, gout;
            int m[3];
            double v = g / 255.0, l = v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
            l = l > 0.008856 ? 116 * pow(l, 1 / 3.0) - 16 : 903.3 * l;
            p[0] = p[1] = p[2] = (uint8_t)g;
            jpeg_col_in(&in, p, n);
            CHECK(n[1] == a0 && n[2] == b0);
            CHECK_NEAR(n[0], l * top / 100, bits == 8 ? 0.6 : 2.0);
            jpeg_col_out(&out, n, q);
            for (i = 0; i < 3; i++) CHECK_NEAR(q[i], g, bits == 8 ? 2 : 1);
            jpeg_col_init(&gin, JPEG_LAB, 0, bits, t42, jpeg_illum[0], 0);
            jpeg_col_init(&gout, JPEG_LAB, 0, bits, t42, jpeg_illum[0], 1);
            jpeg_col_in(&gin, p, m);
            CHECK_NEAR(m[0], n[0], 1);
            jpeg_col_out(&gout, m, q);
            CHECK_NEAR(q[0], g, bits == 8 ? 2 : 1);
        }
        /* white and black under every illuminant */
        p[0] = p[1] = p[2] = 255;
        jpeg_col_in(&in, p, white);
        CHECK_EQ_I(white[0], top);
        for (i = 0; i < 9; i++) {
            CHECK_EQ_I(jpeg_col_init(&out, JPEG_LAB, 1, bits, t42, i < 8 ? jpeg_illum[i] : ct, 1), 0);
            jpeg_col_out(&out, white, q);
            CHECK(q[0] == 255 && q[1] == 255 && q[2] == 255);
            n[0] = 0; n[1] = a0; n[2] = b0;
            jpeg_col_out(&out, n, q);
            CHECK(q[0] == 0 && q[1] == 0 && q[2] == 0);
        }
        /* all of sRGB fits the wider gamut: there and back. 8 bits of Lab are
         * coarse for a dark component next to a bright one: a decoder in
         * floating point is out by 16 too with T.42's gamut */
        {
            int r, s, t, worst = 0;
            jpeg_col_init(&in, JPEG_LAB, 1, bits, own, jpeg_illum[0], 0);
            jpeg_col_init(&out, JPEG_LAB, 1, bits, own, jpeg_illum[0], 1);
            for (r = 0; r < 256; r += step)
                for (s = 0; s < 256; s += step)
                    for (t = 0; t < 256; t += step) {
                        p[0] = (uint8_t)r; p[1] = (uint8_t)s; p[2] = (uint8_t)t;
                        jpeg_col_in(&in, p, n);
                        jpeg_col_out(&out, n, q);
                        for (i = 0; i < 3; i++) if (abs(q[i] - p[i]) > worst) worst = abs(q[i] - p[i]);
                    }
            CHECK(worst <= (bits == 8 ? 30 : 3));
        }
        /* every code gives something, whatever gamut a page claims */
        for (g = 0; g < PART(20000, 2000); g++) {
            int16_t gam[6];
            for (i = 0; i < 6; i++) { int v = rnd(65536); gam[i] = (int16_t)(i & 1 ? 1 + v / 2 % 32767 : v - 32768); }
            jpeg_col_init(&out, JPEG_LAB, 1, bits, gam, jpeg_illum[g % 8], 1);
            for (i = 0; i < 3; i++) n[i] = rnd(1 << bits);
            jpeg_col_out(&out, n, q);
        }
    }
    /* sYCC: grey is neutral, all colours come back within the rounding */
    jpeg_col_init(&in, JPEG_YCC, 1, 8, t42, jpeg_illum[0], 0);
    for (g = 0; g < PART(60000, 6000); g++) {
        for (i = 0; i < 3; i++) p[i] = (uint8_t)rnd(256);
        if (g < 256) p[0] = p[1] = p[2] = (uint8_t)g;
        jpeg_col_in(&in, p, n);
        if (g < 256) CHECK(n[0] == g && n[1] == 128 && n[2] == 128);
        jpeg_col_out(&in, n, q);
        for (i = 0; i < 3; i++) CHECK(abs(p[i] - q[i]) <= 2);
    }
}

/* ---- 2: the DCT ---- */

static double cosine(int x, int u)
{
    return cos((2 * x + 1) * u * 3.14159265358979323846 / 16) * (u ? 0.5 : 0.35355339059327376);
}

static void ref_idct(const double f[64], double s[64])
{
    int x, y, u, v;
    double t[64];
    for (v = 0; v < 8; v++)
        for (x = 0; x < 8; x++) {
            t[8*v+x] = 0;
            for (u = 0; u < 8; u++) t[8*v+x] += f[8*v+u] * cosine(x, u);
        }
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            s[8*y+x] = 0;
            for (v = 0; v < 8; v++) s[8*y+x] += t[8*v+x] * cosine(y, v);
        }
}

static void dct_case(void)
{
    int bits, k, i, runs = PART(4000, 400);
    printf("the DCT\n");
    for (bits = 8; bits <= 12; bits += 4) {
        int half = 1 << (bits - 1);
        double worst_f = 0, worst_i = 0;
        for (k = 0; k < runs; k++) {
            int16_t s[64], keep[64], f16[64], o[64];
            int32_t f[64];
            double fd[64], sd[64];
            for (i = 0; i < 64; i++) {
                int v = rnd(2 * half);
                if (k % 4 == 1) v = v & 1 ? 2 * half - 1 : 0;           /* the extremes */
                if (k % 4 == 2) v = half + (v - half) / 16;
                if (k % 4 == 3) v = cosine(i % 8, k / 4 % 8) * cosine(i / 8, k / 32 % 8) > 0 ? 2 * half - 1 : 0;
                keep[i] = s[i] = (int16_t)(v - half);
            }
            jpeg_fdct(s, f, bits);
            for (i = 0; i < 64; i++) fd[i] = f[i] / 8.0;
            ref_idct(fd, sd);
            for (i = 0; i < 64; i++) if (fabs(sd[i] - keep[i]) > worst_f) worst_f = fabs(sd[i] - keep[i]);
            for (i = 0; i < 64; i++) { f16[i] = (int16_t)floor(fd[i] + 0.5); fd[i] = f16[i]; }
            ref_idct(fd, sd);
            jpeg_idct(f16, o, bits, 0);
            for (i = 0; i < 64; i++) if (fabs(sd[i] - o[i]) > worst_i) worst_i = fabs(sd[i] - o[i]);
            /* coefficients no picture has */
            for (i = 0; i < 64; i++) { int v = rnd(65535); f16[i] = (int16_t)(v - 32767); }
            if (k % 3 == 0) for (i = 0; i < 64; i++) f16[i] = f16[i] < 0 ? -32767 : 32767;
            jpeg_idct(f16, o, bits, 0);
            for (i = 1; i < 64; i++) f16[i] = 0;
            jpeg_idct(f16, o, bits, 1);
            jpeg_idct(f16, s, bits, 0);
            if (abs(f16[0]) < 8 * half) CHECK(abs(o[0] - s[0]) <= 1 && abs(o[63] - s[63]) <= 1);
        }
        {                               /* too much stays at its end, dark or light */
            int16_t f16[64], o[64];
            for (i = 0; i < 64; i++) f16[i] = 32767;
            jpeg_idct(f16, o, bits, 0);
            CHECK(o[0] >= half);
            for (i = 0; i < 64; i++) f16[i] = -32767;
            jpeg_idct(f16, o, bits, 0);
            CHECK(o[0] < -half);
        }
        CHECK(worst_f < (bits == 8 ? 0.3 : 0.9));
        CHECK(worst_i < (bits == 8 ? 0.6 : 1.0));
    }
}

/* ---- 3: round trips ---- */

static void trip(const jpeg_cfg *c, int h, int noise, int most, long most_mean, uint32_t *sum)
{
    int worst, wide = octets_px(c) > (c->colour ? 3 : 1);
    long mean;
    size_t n = (size_t)c->width * (size_t)h * (size_t)octets_px(c);
    draw(c, h, noise);
    CHECK_EQ_I(code(c, h), 0);
    CHECK_EQ_I(decode(c->space, strm, nstrm, 1 + (c->width * 37 + h) % 300, jpeg_dec_work(c->width, c->bits ? c->bits : 8)), 1);
    CHECK_EQ_I(jpeg_dec_end(&dec), 0);
    CHECK_EQ_I(jpeg_dec_rows(&dec), h);
    CHECK_EQ_I(jpeg_dec_info(&dec)->height, h);
    CHECK_EQ_I(jpeg_dec_info(&dec)->width, c->width);
    CHECK_EQ_I(jpeg_dec_info(&dec)->subsample, c->colour && c->subsample);
    CHECK_EQ_I(jpeg_dec_info(&dec)->restart, c->restart);
    CHECK_EQ_I(jpeg_dec_info(&dec)->g3fax, c->space != JPEG_YCC);
    CHECK_EQ_I(ngot, n);
    compare(n, wide, &worst, &mean);
    CHECK(worst <= most);
    CHECK(mean <= most_mean);
    if (worst > most || mean > most_mean)
        printf("    %d x %d colour %d bits %d sub %d q %d space %d: %d %ld\n", c->width, h, c->colour, c->bits,
               c->subsample, c->quality, (int)c->space, worst, mean);
    *sum = sum_of(sum_of(*sum, strm, nstrm), got, n);
}

/* every size around the blocks' and MCUs' edges, components as they are */
static void sizes_case(int colour)
{
    int w, h, k = 0;
    uint32_t sum = SUM0;
    for (w = 1; w <= 35; w += PART(1, 7))
        for (h = 1; h <= 35; h += PART(1, 5), k++) {
            jpeg_cfg c = cfg_of(w, k % 3 ? h : 0, colour);
            c.space = JPEG_RAW; c.quality = 100;
            c.bits = k & 1 ? 12 : 8;
            c.restart = k % 5;
            trip(&c, h, 0, c.bits == 12 ? 6 : 2, 100, &sum);
            if (colour) {
                c.subsample = 1;        /* a* and b* lose what is finer: only the counts are checked */
                trip(&c, h, 0, 4095, 409500, &sum);
            }
        }
    printf("sizes, %s: %08lx\n", colour ? "colour" : "grey", (unsigned long)sum);
}

/* qualities, spaces and bits; the streams' lengths fall with the quality */
static void quality_case(void)
{
    static const int q[] = { 100, 95, 90, 75, 50, 25, 10, 1 };
    /* the worst mean error allowed, in hundredths: grey, colour 1:1:1 */
    static const int mean[2][8] = { { 80, 200, 350, 650, 900, 1300, 2000, 3500 },
                                    { 300, 450, 650, 1050, 1400, 1900, 2800, 4500 } };
    int colour, bits, i;
    for (colour = 0; colour < 2; colour++)
        for (bits = 8; bits <= 12; bits += 4) {
            uint32_t sum = SUM0;
            size_t before = MAXS;
            for (i = 0; i < 8; i++) {
                jpeg_cfg c = cfg_of(PART(150, 60), 0, colour);
                c.bits = bits; c.quality = q[i];
                seed = 77;
                trip(&c, PART(90, 40), 12, 255, mean[colour][i], &sum);
                CHECK(nstrm < before);
                before = nstrm;
                c.space = JPEG_YCC;
                if (bits == 8) trip(&c, PART(90, 40), 12, 255, mean[colour][i], &sum);
                if (colour) {
                    c.subsample = 1;
                    c.space = i & 1 && bits == 8 ? JPEG_YCC : JPEG_LAB;
                    trip(&c, PART(90, 40), 0, 255, 6000, &sum);
                }
            }
            printf("qualities, %s, %d bits: %08lx\n", colour ? "colour" : "grey", bits, (unsigned long)sum);
        }
}

/* smooth pages come back well with 4:1:1 too; and one as wide as a fax gets */
static void smooth_case(void)
{
    int x, y, worst;
    long mean;
    jpeg_cfg c = cfg_of(160, 128, 1);
    uint8_t *p = page;
    c.quality = 95; c.subsample = 1;
    for (y = 0; y < 128; y++)
        for (x = 0; x < 160; x++) {
            *p++ = (uint8_t)(60 + x);
            *p++ = (uint8_t)(80 + y);
            *p++ = (uint8_t)(200 - (x + y) / 2);
        }
    CHECK_EQ_I(code(&c, 128), 0);
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 500, jpeg_dec_work(160, 8)), 1);
    compare(160 * 128 * 3, 0, &worst, &mean);
    CHECK(worst <= 16);
    CHECK(mean <= 250);
    c = cfg_of(4864, 0, 1);
    c.subsample = 1;
    draw(&c, 17, 0);
    CHECK_EQ_I(code(&c, 17), 0);
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 5000, jpeg_dec_work(4864, 8)), 1);
    CHECK_EQ_I(jpeg_dec_rows(&dec), 17);
    CHECK(sizeof enc < 7000 && sizeof dec < 14000);             /* jpeg.h says how much */
    printf("smooth and wide: %lu octets, work %lu and %lu\n", (unsigned long)nstrm, (unsigned long)jpeg_enc_work(&c),
           (unsigned long)jpeg_dec_work(4864, 8));
}

/* ---- 4: headers, and calls that are wrong ---- */

static void headers_case(void)
{
    static const uint8_t start[] = { 0xff,0xd8, 0xff,0xe1,0,12,'G','3','F','A','X',0,7,0xca,1,0x90, 0xff,0xc4,1,0xa2,0 };
    static const uint8_t frame[] = { 0xff,0xdd,0,4,0,9, 0xff,0xc0,0,17,8,0,0,0,20,3,0,0x22,0,1,0x11,1,2,0x11,1,
                                     0xff,0xda,0,12,3,0,0,1,0x11,2,0x11,0,63,0 };
    static const uint8_t gam[] = { 0xff,0xe1,0,20,'G','3','F','A','X',1,0,0,0,100,0xff,0xf6,0,200,0,96,0,220 };
    static const uint8_t dnl[] = { 0xff,0xdc,0,4,0,5,0xff,0xd9 };
    static uint32_t work[2000];
    void *w = work;
    jpeg_cfg c = cfg_of(20, 0, 1), d;
    size_t i;
    printf("headers\n");
    c.subsample = 1; c.res = 400; c.restart = 9;
    draw(&c, 5, 0);
    CHECK_EQ_I(code(&c, 5), 0);
    CHECK(!memcmp(strm, start, sizeof start));
    i = 16 + 2 + 0x1a2 + 2 + 132;       /* DHT, DQT */
    CHECK(!memcmp(strm + i, frame, sizeof frame));
    CHECK(!memcmp(strm + nstrm - 8, dnl, sizeof dnl));
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 9, jpeg_dec_work(20, 8)), 1);
    CHECK_EQ_I(jpeg_dec_info(&dec)->res, 400);
    CHECK(!memcmp(jpeg_dec_info(&dec)->gamut, t42, sizeof t42));
    d = c;                              /* a page's own gamut */
    d.gamut[1] = 100; d.gamut[2] = -10; d.gamut[3] = 200; d.gamut[4] = 96; d.gamut[5] = 220;
    d.height = 5;
    CHECK_EQ_I(code(&d, 5), 0);
    CHECK(!memcmp(strm + 16, gam, sizeof gam));
    CHECK(strm[nstrm-2] == 0xff && strm[nstrm-1] == 0xd9);
    CHECK(strm[nstrm-8] != 0xff || strm[nstrm-7] != 0xdc);
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 9, jpeg_dec_work(20, 8)), 1);
    CHECK(!memcmp(jpeg_dec_info(&dec)->gamut, d.gamut, sizeof d.gamut));
    c.space = JPEG_YCC;
    CHECK_EQ_I(code(&c, 5), 0);
    CHECK_EQ_I(strm[3], 0xc4);
    c.space = JPEG_LAB; c.bits = 12;
    CHECK_EQ_I(code(&c, 5), 0);
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 9, jpeg_dec_work(20, 12)), 1);
    CHECK_EQ_I(jpeg_dec_info(&dec)->bits, 12);

    c = cfg_of(20, 4, 0);
#define BAD(field, v) do { d = c; d.field = (v); CHECK_EQ_I(jpeg_enc_work(&d), 0); \
    CHECK_EQ_I(jpeg_enc_init(&enc, &d, w, sizeof work, put, NULL), JPEG_EARG); } while (0)
    BAD(width, 0); BAD(width, 65536); BAD(height, -1); BAD(height, 65536); BAD(bits, 10); BAD(quality, 0);
    BAD(quality, 101); BAD(restart, 65536); BAD(res, -1); BAD(gamut[0], 5); BAD(space, (jpeg_space)3);
    d = c; d.space = JPEG_YCC; d.bits = 12;
    CHECK_EQ_I(jpeg_enc_work(&d), 0);
    CHECK_EQ_I(jpeg_enc_init(&enc, &c, w, sizeof work, NULL, NULL), JPEG_EARG);
    nstrm = 0;
    CHECK_EQ_I(jpeg_enc_init(&enc, &c, w, sizeof work, put, NULL), 0);
    CHECK_EQ_I(jpeg_enc_end(&enc), JPEG_EARG);          /* no rows */
    for (i = 0; i < 4; i++) CHECK_EQ_I(jpeg_enc_row(&enc, page), 0);
    CHECK_EQ_I(jpeg_enc_row(&enc, page), JPEG_EARG);
    CHECK_EQ_I(jpeg_enc_end(&enc), 0);
    CHECK_EQ_I(jpeg_enc_end(&enc), JPEG_EARG);
    CHECK_EQ_I(jpeg_enc_row(&enc, page), JPEG_EARG);
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 9, jpeg_dec_work(20, 8)), 1);
    /* fewer rows than were announced: DNL corrects the header */
    CHECK_EQ_I(code(&c, 2), 0);
    CHECK_EQ_I(decode(JPEG_LAB, strm, nstrm, 9, jpeg_dec_work(20, 8)), 1);
    CHECK_EQ_I(jpeg_dec_rows(&dec), 2);
    CHECK_EQ_I(jpeg_dec_info(&dec)->height, 2);
    CHECK_EQ_I(jpeg_dec_init(&dec, JPEG_LAB, NULL, 10, take_row, NULL), JPEG_EARG);
    CHECK_EQ_I(jpeg_dec_work(0, 8) + jpeg_dec_work(20, 9) + jpeg_dec_work(65536, 8), 0);
}

/* ---- 5: streams of another writer ----
 * This one shares nothing with jpeg_enc.c: coefficients at random, tables at
 * random, any sampling; the page they make is worked out in floating point */

static uint32_t wacc;
static int wn;
static void w8(int v) { uint8_t o = (uint8_t)v; put(NULL, &o, 1); }
static void w16(int v) { w8(v >> 8 & 255); w8(v & 255); }
static void wbits(uint32_t v, int n)
{
    while (n--) {
        wacc = wacc << 1 | (v >> n & 1);
        if (++wn == 8) { w8((int)(wacc & 255)); if ((wacc & 255) == 255) w8(0); wn = 0; }
    }
}
static void wpad(void) { while (wn) wbits(1, 1); }

typedef struct { uint8_t bits[16], val[256]; int n; } whuff;
/* all of vals, in a random order, with lengths drawn at random */
static void whuff_make(whuff *h, const int *vals, int n)
{
    int left = n, len, i;
    long room = 1;                      /* words free at this length */
    memset(h, 0, sizeof *h);
    h->n = n;
    for (i = 0; i < n; i++) h->val[i] = (uint8_t)vals[i];
    for (i = n - 1; i > 0; i--) { int j = rnd(i + 1); uint8_t t = h->val[i]; h->val[i] = h->val[j]; h->val[j] = t; }
    for (len = 1; len <= 16; len++) {
        long most, k;
        room *= 2;
        /* the rest must fit below, the word of all ones left over */
        most = room - 1 - (left >> (16 - len));
        k = most <= 0 ? 0 : rnd((int)(most > left ? left : most) + 1);
        if (len == 16) k = left;
        h->bits[len-1] = (uint8_t)k;
        left -= (int)k;
        room -= k;
    }
    CHECK_EQ_I(left, 0);
}
static void wsym(const whuff *h, int v)
{
    uint32_t word = 0;
    int len, i, p = 0;
    for (len = 1; len <= 16; len++, word <<= 1)
        for (i = 0; i < h->bits[len-1]; i++, p++, word++)
            if (h->val[p] == v) { wbits(word, len); return; }
    CHECK(!"no such word");
}
static int magnitude(int v) { int n = 0; for (v = abs(v); v; v >>= 1) n++; return n; }
static void wval(int v, int n) { if (n) wbits((uint32_t)(v < 0 ? v + (1 << n) - 1 : v), n); }

static double plane[3][200 * 200];

/* a block's coefficients at random, into the stream and, as samples, to s */
static void wblock(const whuff *dc, const whuff *ac, const int q[64], int bits, int *pred, double s[64])
{
    double f[64];
    int k, v, n, run = 0, few = rnd(4), half = 1 << (bits - 1);
    for (k = 0; k < 64; k++) f[k] = 0;
    v = rnd(12 * half);
    v = (v - 6 * half) / q[0];
    n = magnitude(v - *pred);
    wsym(dc, n);
    wval(v - *pred, n);
    *pred = v;
    f[0] = v * q[0];
    for (k = 1; k < 64; k++) {
        v = rnd(few == 3 ? 2 : 30);
        if (few == 0 || v) { run++; continue; }
        v = rnd(half);
        v = (v - half / 2) / q[k];
        if (!v) { run++; continue; }
        for (; run > 15; run -= 16) wsym(ac, 0xf0);
        n = magnitude(v);
        wsym(ac, run << 4 | n);
        wval(v, n);
        run = 0;
        f[jpeg_zigzag[k]] = v * q[k];
    }
    if (run) wsym(ac, 0);
    ref_idct(f, s);
    for (k = 0; k < 64; k++) s[k] += half;
}

typedef struct { int ncomp, h[3], v[3], bits, width, height, restart, dnl, fill; } wpage;

static void wheaders(const wpage *g, whuff dc[2], whuff ac[2], int q[2][64])
{
    static const int ids[3] = { 200, 7, 41 };
    static const uint8_t exif[7] = { 'E', 'x', 'i', 'f', 0, 0, 'x' };
    int vals[256], n, i, j, k, wide = g->bits == 12, wideq = rnd(2);
    if (wide) wideq = 1;
    w16(0xffd8);
    w16(0xffe1); w16(9);                /* somebody else's APP1 */
    for (i = 0; i < 7; i++) w8(exif[i]);
    w16(0xfffe); w16(2);                /* an empty comment */
    for (i = 0; i < 16; i++) vals[i] = i;
    for (i = 0; i < 2; i++) whuff_make(&dc[i], vals, wide ? 16 : 12);
    for (n = i = 0; i < 16; i++) for (j = 1; j <= (wide ? 14 : 10); j++) vals[n++] = i << 4 | j;
    vals[n++] = 0; vals[n++] = 0xf0;
    for (i = 0; i < 2; i++) whuff_make(&ac[i], vals, n);
    for (i = 0; i < 4; i++) {           /* a segment each, the high table numbers */
        const whuff *h = i & 1 ? &ac[i >> 1] : &dc[i >> 1];
        if (g->fill) w8(0xff);
        w16(0xffc4); w16(19 + h->n); w8((i & 1) << 4 | (3 - (i >> 1)));
        for (j = 0; j < 16; j++) w8(h->bits[j]);
        for (j = 0; j < h->n; j++) w8(h->val[j]);
    }
    w16(0xffdb); w16(2 + 2 * (65 + 64 * wideq));
    for (i = 0; i < 2; i++) {
        w8(wideq << 4 | (i ? 0 : 3));
        for (k = 0; k < 64; k++) { q[i][k] = 1 + rnd(wide ? 90 : 20); if (wideq) w16(q[i][k]); else w8(q[i][k]); }
    }
    w16(0xffef); w16(4); w16(0xffd9);   /* APP15 with an EOI in it */
    if (g->restart) { w16(0xffdd); w16(4); w16(g->restart); }
    w16(wide ? 0xffc1 : 0xffc0); w16(8 + 3 * g->ncomp);
    w8(g->bits); w16(g->dnl ? 0 : g->height); w16(g->width); w8(g->ncomp);
    for (i = 0; i < g->ncomp; i++) { w8(ids[i]); w8(g->h[i] << 4 | g->v[i]); w8(i ? 0 : 3); }
    w16(0xffda); w16(6 + 2 * g->ncomp); w8(g->ncomp);
    for (i = 0; i < g->ncomp; i++) { w8(ids[i]); w8(i ? 0x22 : 0x33); }
    w8(0); w8(63); w8(0);
}

static void foreign(const wpage *g)
{
    whuff dc[2], ac[2];
    int q[2][64], hs[3], vs[3], hmax = 1, vmax = 1, mcux, mcuy, stride[3], pred[3] = { 0, 0, 0 };
    int i, j, x, y, c, mx, my, left = g->restart, rst = 0, bad = 0, top = (1 << g->bits) - 1, step = g->bits == 12 ? 2 : 1;
    const uint8_t *p = got;
    for (i = 0; i < 3; i++) {           /* one component: its factors mean nothing (T.81 A.2.2) */
        hs[i] = g->ncomp == 1 ? 1 : g->h[i];
        vs[i] = g->ncomp == 1 ? 1 : g->v[i];
        if (hs[i] > hmax) hmax = hs[i];
        if (vs[i] > vmax) vmax = vs[i];
    }
    mcux = (g->width + 8 * hmax - 1) / (8 * hmax);
    mcuy = (g->height + 8 * vmax - 1) / (8 * vmax);
    for (i = 0; i < 3; i++) stride[i] = mcux * 8 * hs[i];
    nstrm = 0; wn = 0;
    wheaders(g, dc, ac, q);
    for (my = 0; my < mcuy; my++)
        for (mx = 0; mx < mcux; mx++) {
            if (g->restart && left == 0) {
                wpad();
                if (g->fill) w8(0xff);
                w16(0xffd0 + rst);
                rst = (rst + 1) & 7;
                left = g->restart;
                pred[0] = pred[1] = pred[2] = 0;
            }
            left--;
            for (c = 0; c < g->ncomp; c++)
                for (j = 0; j < vs[c]; j++)
                    for (i = 0; i < hs[c]; i++) {
                        double s[64];
                        wblock(&dc[c > 0], &ac[c > 0], q[c > 0], g->bits, &pred[c], s);
                        for (y = 0; y < 8; y++)
                            for (x = 0; x < 8; x++)
                                plane[c][((my * vs[c] + j) * 8 + y) * stride[c] + (mx * hs[c] + i) * 8 + x] = s[8*y+x];
                    }
        }
    wpad();
    if (g->dnl) { w16(0xffdc); w16(4); w16(g->height); }
    w16(0xffd9);
    w16(0); w16(0x1234);                /* after the page: no matter */

    CHECK_EQ_I(decode(JPEG_RAW, strm, nstrm, 40, (size_t)200 * 200 * 3 * 2), 1);
    CHECK_EQ_I(jpeg_dec_rows(&dec), g->height);
    CHECK_EQ_I(jpeg_dec_info(&dec)->g3fax, 0);
    for (y = 0; y < g->height; y++)
        for (x = 0; x < g->width; x++)
            for (c = 0; c < g->ncomp; c++, p += step) {
                double want = plane[c][y * vs[c] / vmax * stride[c] + x * hs[c] / hmax];
                want = want < 0 ? 0 : want > top ? top : want;
                bad += fabs(want - (step == 2 ? p[0] << 8 | p[1] : p[0])) > 1.01;
            }
    CHECK_EQ_I(bad, 0);
}

static void foreign_case(void)
{
    int k, runs = PART(600, 60), done[3] = { 0, 0, 0 };
    for (k = 0; k < runs; k++) {
        wpage g;
        int i, sum;
        g.ncomp = rnd(4) ? 3 : 1;
        do
            for (sum = 0, i = 0; i < 3; i++) {
                g.h[i] = 1 + rnd(4);
                g.v[i] = 1 + rnd(4);
                sum += g.h[i] * g.v[i];
            }
        while (g.ncomp == 3 && sum > 10);
        g.width = 1 + rnd(70);
        g.height = 1 + rnd(70);
        g.restart = rnd(27);
        if (g.restart > 9) g.restart = 0;
        g.bits = rnd(3) ? 8 : 12;
        g.dnl = k % 5 == 0;
        g.fill = k % 7 == 0;
        foreign(&g);
        done[g.ncomp == 1 ? 0 : 1 + (g.bits == 12)]++;
    }
    printf("another writer's: %d grey, %d colour, %d with 12 bits\n", done[0], done[1], done[2]);
}

/* ---- 6: broken streams ---- */

static uint8_t whole[60000], hurt[60000];

static int tally[7];
static void try_hurt(size_t n, jpeg_space space)
{
    int r = decode(space, hurt, n, 400, 30000), e = jpeg_dec_end(&dec);
    CHECK(r == 1 ? e == 0 : r == 0 ? e == JPEG_ETRUNC : e == r && r >= JPEG_ETRUNC);
    CHECK(jpeg_dec_rows(&dec) <= 65535);
    if (r < 0) CHECK_EQ_I(jpeg_dec_data(&dec, hurt, n), r);     /* an error stays */
    if (r == 1) CHECK_EQ_I(jpeg_dec_rows(&dec), jpeg_dec_info(&dec)->height);
    tally[r == 1 ? 6 : -e]++;
}

static void hostile_case(int which)
{
    static const uint8_t flip[] = { 0x01, 0x80, 0xff, 0x10, 0x04 };
    jpeg_cfg c = cfg_of(41, which & 1 ? 0 : 35, which != 0);
    size_t n, i;
    int k;
    memset(tally, 0, sizeof tally);
    c.subsample = which == 1; c.restart = which == 1 ? 2 : 0; c.bits = which == 2 ? 12 : 8;
    draw(&c, 35, 0);
    CHECK_EQ_I(code(&c, 35), 0);
    n = nstrm;
    CHECK(2 * n < sizeof whole);
    if (2 * n >= sizeof whole) return;
    memcpy(whole, strm, n);
    for (i = 0; i < n; i += PART(1, 7)) {                       /* cut anywhere */
        memcpy(hurt, whole, i);
        try_hurt(i, JPEG_LAB);
        CHECK_EQ_I(jpeg_dec_end(&dec), JPEG_ETRUNC);
    }
    for (i = 0; i < n; i += PART(1, 9))                         /* any octet another */
        for (k = 0; k < 5; k++) {
            memcpy(hurt, whole, n);
            hurt[i] ^= flip[k];
            try_hurt(n, k & 1 ? JPEG_RAW : JPEG_LAB);
        }
    for (k = 0; k < PART(6000, 400); k++) {                     /* several, a piece out, a piece twice */
        size_t a = (size_t)rnd((int)n), b, m = n;
        b = (size_t)rnd((int)n);
        memcpy(hurt, whole, n);
        if (k % 3 == 0) for (i = 0; i < 6; i++) { a = (size_t)rnd((int)n); hurt[a] = (uint8_t)rnd(256); }
        else if (k % 3 == 1 && a < b) { memmove(hurt + a, hurt + b, n - b); m = n - (b - a); }
        else if (a < b) { memcpy(hurt + b, whole + a, n - a); m = b + n - a; }
        try_hurt(m, JPEG_LAB);
    }
    printf("broken %d: %d whole, %d no memory, %d bad data, %d unsupported, %d short\n", which, tally[6],
           tally[-JPEG_ENOMEM], tally[-JPEG_EDATA], tally[-JPEG_EUNSUP], tally[-JPEG_ETRUNC]);
}

/* particular lies, each with the answer it must get */
static size_t find(int marker)
{
    size_t i;
    for (i = 0; i + 1 < nstrm; i++) if (strm[i] == 0xff && strm[i+1] == marker) return i;
    CHECK(!"marker not there");
    return 0;
}
static int lie(size_t at, int v0, int v1, size_t work)
{
    memcpy(hurt, strm, nstrm);
    if (v0 >= 0) hurt[at] = (uint8_t)v0;
    if (v1 >= 0) hurt[at+1] = (uint8_t)v1;
    return decode(JPEG_LAB, hurt, nstrm, 100, work);
}
static void lies_case(void)
{
    jpeg_cfg c = cfg_of(40, 24, 1);
    size_t sof, sos, dqt, dht, need = jpeg_dec_work(40, 8), dnl;
    int i;
    printf("lies\n");
    draw(&c, 24, 0);
    CHECK_EQ_I(code(&c, 24), 0);
    sof = find(0xc0); sos = find(0xda); dqt = find(0xdb); dht = find(0xc4);
    CHECK_EQ_I(lie(0, -1, -1, 40 * 24 + 120), 1);               /* 1:1:1 needs no more */
    CHECK_EQ_I(lie(0, -1, -1, 40 * 24 + 119), JPEG_ENOMEM);
    CHECK_EQ_I(lie(0, -1, -1, 0), JPEG_ENOMEM);
    CHECK_EQ_I(lie(sof + 7, 0xff, 0xff, need), JPEG_ENOMEM);    /* width */
    CHECK_EQ_I(lie(sof + 7, 0, 0, need), JPEG_EDATA);
    CHECK_EQ_I(lie(sof + 5, 0xff, 0xff, need), JPEG_EDATA);     /* height: EOI comes too soon */
    CHECK_EQ_I(lie(sof + 5, 0, 16, need), JPEG_EDATA);          /* and too late */
    CHECK_EQ_I(lie(sof + 5, 0, 0, need), JPEG_EDATA);           /* no DNL */
    CHECK_EQ_I(lie(sof + 5, 0, 23, need), 1);
    CHECK_EQ_I(jpeg_dec_rows(&dec), 23);
    CHECK_EQ_I(lie(sof + 4, 12, -1, need), JPEG_EDATA);         /* 12 bits in SOF0 */
    CHECK_EQ_I(lie(sof + 9, 4, -1, need), JPEG_EDATA);          /* components */
    CHECK_EQ_I(lie(sof + 11, 0x50, -1, need), JPEG_EDATA);
    CHECK_EQ_I(lie(sof + 11, 0x44, -1, need * 9), JPEG_EDATA);  /* 18 blocks an MCU */
    CHECK_EQ_I(lie(sof + 12, 2, -1, need), JPEG_EDATA);         /* a table that is not there */
    CHECK_EQ_I(lie(sof + 13, 0, -1, need), JPEG_EDATA);         /* one id twice */
    for (i = 2; i < 16; i++)
        if (i != 4 && i != 8) CHECK_EQ_I(lie(sof + 1, 0xc0 + i, -1, need), JPEG_EUNSUP);
    CHECK_EQ_I(lie(sos + 4, 1, -1, need), JPEG_EUNSUP);
    CHECK_EQ_I(lie(sos + 6, 0x20, -1, need), JPEG_EDATA);
    CHECK_EQ_I(lie(sos + 12, 5, -1, need), JPEG_EDATA);         /* part of the spectrum */
    CHECK_EQ_I(lie(dqt + 5, 0, -1, need), JPEG_EDATA);          /* a step of nothing */
    CHECK_EQ_I(lie(dqt + 4, 4, -1, need), JPEG_EDATA);
    CHECK_EQ_I(lie(dht + 5, 3, -1, need), JPEG_EDATA);          /* three words of one bit */
    CHECK_EQ_I(lie(dht + 2, 0, 1, need), JPEG_EDATA);           /* no room for the length itself */
    CHECK_EQ_I(lie(0, 0, -1, need), JPEG_EDATA);
    memcpy(hurt, strm, nstrm);          /* the last DC word of L* one bit shorter: 11111111 */
    hurt[dht+12] = 2; hurt[dht+13] = 0;
    CHECK_EQ_I(decode(JPEG_LAB, hurt, nstrm, 100, need), JPEG_EDATA);
    {                                   /* a gamut after the frame header is none */
        static const uint8_t late[] = { 0xff,0xe1,0,20,'G','3','F','A','X',1,0,0,0,50,0,0,0,50,0,0,0,50 };
        memcpy(hurt, strm, sos);
        memcpy(hurt + sos, late, sizeof late);
        memcpy(hurt + sos + sizeof late, strm + sos, nstrm - sos);
        CHECK_EQ_I(decode(JPEG_LAB, hurt, nstrm + sizeof late, 100, need), 1);
        CHECK(!memcmp(jpeg_dec_info(&dec)->gamut, t42, sizeof t42));
    }
    {                                   /* DC that only grows */
        wpage g;
        whuff dc[2], ac[2];
        int q[2][64], blocks;
        memset(&g, 0, sizeof g);
        g.ncomp = g.h[0] = g.v[0] = 1; g.bits = 12; g.width = 80; g.height = 8;
        for (blocks = 2; blocks <= 3; blocks++) {
            nstrm = 0; wn = 0;
            wheaders(&g, dc, ac, q);
            for (i = 0; i < blocks; i++) { wsym(&dc[0], 15); wbits(0x7fff, 15); wsym(&ac[0], 0); }
            wpad();
            CHECK_EQ_I(decode(JPEG_RAW, strm, nstrm, 100, jpeg_dec_work(80, 12)), blocks == 2 ? 0 : JPEG_EDATA);
        }
    }
    c.height = 0;                       /* DNL */
    CHECK_EQ_I(code(&c, 24), 0);
    dnl = nstrm - 8;
    CHECK_EQ_I(lie(dnl + 4, 0, 24, need), 1);
    CHECK_EQ_I(lie(dnl + 4, 0, 17, need), 1);
    CHECK_EQ_I(jpeg_dec_rows(&dec), 17);
    CHECK_EQ_I(lie(dnl + 4, 0, 16, need), JPEG_EDATA);
    CHECK_EQ_I(lie(dnl + 4, 0, 25, need), JPEG_EDATA);
    CHECK_EQ_I(lie(dnl + 4, 0, 0, need), JPEG_EDATA);
    CHECK_EQ_I(lie(dnl + 1, 0xd0, -1, need), JPEG_EDATA);       /* RST0, and no interval */
    c.restart = 1; c.width = 80;
    draw(&c, 24, 0);
    CHECK_EQ_I(code(&c, 24), 0);
    need = jpeg_dec_work(80, 8);
    CHECK_EQ_I(lie(find(0xd3) + 1, 0xd4, -1, need), JPEG_EDATA);        /* out of order */
    CHECK_EQ_I(lie(find(0xdd) + 4, 0, 2, need), JPEG_EDATA);
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, 12);
    if (T_CASE(only, 1)) { seed = 1; colour_case(); gamut_case(); }
    if (T_CASE(only, 2)) { seed = 2; dct_case(); }
    if (T_CASE(only, 3)) { seed = 3; sizes_case(0); }
    if (T_CASE(only, 4)) { seed = 4; sizes_case(1); }
    if (T_CASE(only, 5)) { seed = 5; quality_case(); }
    if (T_CASE(only, 6)) { seed = 6; smooth_case(); }
    if (T_CASE(only, 7)) { seed = 7; headers_case(); }
    if (T_CASE(only, 8)) { seed = 8; foreign_case(); }
    if (T_CASE(only, 9)) { seed = 9; hostile_case(0); }
    if (T_CASE(only, 10)) { seed = 10; hostile_case(1); }
    if (T_CASE(only, 11)) { seed = 11; hostile_case(2); }
    if (T_CASE(only, 12)) { seed = 12; lies_case(); }
    T_REPORT("test_jpeg");
}
