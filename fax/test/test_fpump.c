/* The fax pumps (fax/fpump.h): the transmitters against the Recommendations,
 * the receivers over a simulated line.
 *
 * What a pump sends is checked without its own code: the first two cases hold the
 * printed patterns and the figures' points, code the bits a second time (the
 * scramblers on a list of bits, the encoders from the tables' text) and
 * demodulate the samples in floating point with the pulse's formula. A
 * receiver that only ever met its own transmitter would share its mistakes.
 *
 *   ./test_fpump            all cases
 *   ./test_fpump --cases    how many
 *   ./test_fpump N          one
 *
 * With TEST_SHORT (test.h) about a tenth of the work: every mode and both
 * trainings still go through each kind of trouble's first example. What is
 * printed has only counts in it, so that every target prints the same. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "fpump.h"
#include "../v32/v32_priv.h"
#include "v32line.h"
#include "noise.h"
#include "g711.h"

#define PI 3.14159265358979323846
#ifdef TEST_SHORT
enum { SHORT = 1 };
#else
enum { SHORT = 0 };
#endif
static const char *const name[FP_NMODES] = {
    "none", "V.21", "V.27 2400", "V.27 4800", "V.29 7200", "V.29 9600", "V.17 7200", "V.17 9600", "V.17 12000", "V.17 14400",
};
static int is17(int m) { return m >= FP_V17_7200; }
static int is29(int m) { return m == FP_V29_7200 || m == FP_V29_9600; }
static int is27(int m) { return m == FP_V27_2400 || m == FP_V27_4800; }
static int nbits(int m) { static const int b[FP_NMODES] = { 0, 1, 2, 3, 3, 4, 3, 4, 5, 6 }; return b[m]; }
static double baud(int m) { return m == FP_V27_2400 ? 1200 : m == FP_V27_4800 ? 1600 : 2400; }

/* V.17 Figures 5, 4, 3, 2: the point of each printed label (Q6 .. Q3, Y2,
 * Y1, Y0), taken from the PDF's own text positions */
static const signed char fig5[16][2] = {
    {6,-6}, {-2,6}, {6,2}, {-6,-6}, {-6,6}, {2,-6}, {-6,-2}, {6,6}, {-2,2}, {6,-2}, {-2,-6}, {2,2}, {2,-2}, {-6,2},
    {2,6}, {-2,-2},
};
static const signed char fig4[32][2] = {
    {-8,2}, {-6,-4}, {-4,6}, {2,8}, {8,-2}, {6,4}, {4,-6}, {-2,-8}, {0,2}, {-6,4}, {4,6}, {2,0}, {0,-2}, {6,-4},
    {-4,-6}, {-2,0}, {0,-6}, {2,-4}, {-4,-2}, {-6,0}, {0,6}, {-2,4}, {4,2}, {6,0}, {8,2}, {2,4}, {4,-2}, {2,-8},
    {-8,-2}, {-2,-4}, {-4,2}, {-2,8},
};
static const signed char fig3[64][2] = {
    {7,1}, {-5,-1}, {-1,5}, {1,-7}, {-7,-1}, {5,1}, {1,-5}, {-1,7}, {3,-3}, {-1,3}, {3,1}, {-3,-3}, {-3,3}, {1,-3},
    {-3,-1}, {3,3}, {7,-7}, {-5,7}, {7,5}, {-7,-7}, {-7,7}, {5,-7}, {-7,-5}, {7,7}, {-1,-7}, {3,7}, {7,-3}, {-7,1},
    {1,7}, {-3,-7}, {-7,3}, {7,-1}, {3,5}, {-1,-5}, {-5,1}, {5,-3}, {-3,-5}, {1,5}, {5,-1}, {-5,3}, {-1,1}, {3,-1},
    {-1,-3}, {1,1}, {1,-1}, {-3,1}, {1,3}, {-1,-1}, {-5,5}, {7,-5}, {-5,-7}, {5,5}, {5,-5}, {-7,5}, {5,7}, {-5,-5},
    {-5,-3}, {7,3}, {3,-7}, {-3,5}, {5,3}, {-7,-3}, {-3,7}, {3,-5},
};
static const signed char fig2[128][2] = {
    {-8,-3}, {9,2}, {2,-9}, {-3,8}, {8,3}, {-9,-2}, {-2,9}, {3,-8}, {-8,1}, {9,-2}, {-2,-9}, {1,8}, {8,-1}, {-9,2},
    {2,9}, {-1,-8}, {-4,-3}, {5,2}, {2,-5}, {-3,4}, {4,3}, {-5,-2}, {-2,5}, {3,-4}, {-4,1}, {5,-2}, {-2,-5}, {1,4},
    {4,-1}, {-5,2}, {2,5}, {-1,-4}, {4,-3}, {-3,2}, {2,3}, {-3,-4}, {-4,3}, {3,-2}, {-2,-3}, {3,4}, {4,1}, {-3,-2},
    {-2,3}, {1,-4}, {-4,-1}, {3,2}, {2,-3}, {-1,4}, {0,-3}, {1,2}, {2,-1}, {-3,0}, {0,3}, {-1,-2}, {-2,1}, {3,0},
    {0,1}, {1,-2}, {-2,-1}, {1,0}, {0,-1}, {-1,2}, {2,1}, {-1,0}, {8,-3}, {-7,2}, {2,7}, {-3,-8}, {-8,3}, {7,-2},
    {-2,-7}, {3,8}, {8,1}, {-7,-2}, {-2,7}, {1,-8}, {-8,-1}, {7,2}, {2,-7}, {-1,8}, {-4,-7}, {5,6}, {6,-5}, {-7,4},
    {4,7}, {-5,-6}, {-6,5}, {7,-4}, {-4,5}, {5,-6}, {-6,-5}, {5,4}, {4,-5}, {-5,6}, {6,5}, {-5,-4}, {4,-7}, {-3,6},
    {6,3}, {-7,-4}, {-4,7}, {3,-6}, {-6,-3}, {7,4}, {4,5}, {-3,-6}, {-6,3}, {5,-4}, {-4,-5}, {3,6}, {6,-3}, {-5,4},
    {0,-7}, {1,6}, {6,-1}, {-7,0}, {0,7}, {-1,-6}, {-6,1}, {7,0}, {0,5}, {1,-6}, {-6,-1}, {5,0}, {0,-5}, {-1,6},
    {6,1}, {-5,0},
};

/* ---- the reference: symbols by the Recommendations' text ---- */

typedef struct { double re, im; } cpx;
#define MAXSYM 9000
static cpx   ref[MAXSYM]; static int nref;
static int   sbits[8 * MAXSYM]; static int ns;     /* every bit scrambled so far */

static int back(int k) { return ns >= k ? sbits[ns - k] : 0; }
static int gd_on, gd_n;                            /* V.27 ter's guard: coincidence seen, clocks counted since */
static int scr(int m, int in)
{
    int out;
    if (!is27(m)) out = in ^ back(18) ^ back(23);
    else {
        /* Figure I-1: a divide by 32 held at reset until the output equals
         * one of the outputs 8, 9, 12 before; the bit after its 32nd clock
         * is turned over */
        int inv = gd_on && gd_n == 32;
        out = in ^ back(6) ^ back(7) ^ inv;
        if (inv || !(out == back(8) || out == back(9) || out == back(12))) { gd_on = 0; gd_n = 0; }
        else if (!gd_on) gd_on = 1; else gd_n++;
    }
    return sbits[ns++] = out;
}

static double deg;                                 /* V.29, V.27 ter: absolute phase */
static int y1p, y2p, ta, tb, tc;                   /* V.17: previous outputs, the encoder's three T */
static void add(double re, double im) { ref[nref].re = re; ref[nref++].im = im; }
static void polar_add(double r, double d) { add(r * cos(d * PI / 180), r * sin(d * PI / 180)); }

static void sym(int m, const int *q)               /* q[0]: Q1, the first in time */
{
    if (is17(m)) {
        /* Table 1: 00 the same, 01 Y2 over, 10 Y1 over and Y2 over if Y1
         * was 1, 11 as 10 but Y2 the other way */
        int a = y1p, b = y2p, y1, y2, na, nb, nc, l = 0, i;
        if (!q[0]) { y1 = a; y2 = b ^ q[1]; } else { y1 = !a; y2 = b ^ q[1] ^ a; }
        y1p = y1; y2p = y2;
        for (i = nbits(m) - 1; i >= 2; i--) l = l << 1 | q[i];
        l = l << 3 | y2 << 2 | y1 << 1 | tc;
        /* Figure 1, left to right */
        na = tc; nb = ta ^ (y1 ^ y2) ^ (tc & (tb ^ y2)); nc = tb ^ y2 ^ (y1 & tc);
        ta = na; tb = nb; tc = nc;
        const signed char *p = nbits(m) == 3 ? fig5[l] : nbits(m) == 4 ? fig4[l] : nbits(m) == 5 ? fig3[l] : fig2[l];
        add(p[0], p[1]);
    } else if (m == FP_V27_2400) {
        deg += q[0] ? (q[1] ? 180 : 270) : (q[1] ? 90 : 0);
        polar_add(1, deg);
    } else {
        static const double tab[8] = { 45, 0, 90, 135, 270, 315, 225, 180 };
        const int *t = m == FP_V29_9600 ? q + 1 : q;
        int big = m == FP_V29_9600 && q[0], axis;
        deg = fmod(deg + tab[t[0] * 4 + t[1] * 2 + t[2]], 360);
        axis = (int)lrint(deg / 45) % 2 == 0;
        if (m == FP_V27_4800) polar_add(1, deg);
        else polar_add(axis ? (big ? 5 : 3) : (big ? 3 : 1) * sqrt(2), deg);
    }
}

static const cpx ABCD[4] = { { -6, -2 }, { 2, -6 }, { 6, 2 }, { -2, 6 } };

/* the whole of what mode m sends for data d[n] (n a multiple of a symbol's
 * bits), from the first symbol of the alternations to the turn-off's last */
static int ref_data;                               /* the first data symbol */
static const char *ref_start;                      /* V.17: segment 2's first 23 bits where they are not Table 4's */
static void reference(int m, int brief, const int *d, int n)
{
    int i, k, q[8], nb = nbits(m);
    nref = ns = 0; gd_on = gd_n = 0; deg = 0; y1p = y2p = ta = tb = tc = 0;
    if (is17(m)) {
        int st = 0, first = 0;
        static const int y1[4] = { 0, 0, 1, 1 }, y2[4] = { 0, 1, 1, 0 };        /* A B C D: 00 01 11 10 */
        for (i = 0; i < 256; i++) add(ABCD[i & 1].re, ABCD[i & 1].im);
        /* the scrambler's past that gives Table 4's print, solved for
         * in fp_code.c; here only checked: the first bits are pushed as printed */
        {
            const char *p = ref_start ? ref_start : "00010001000100010001000110011001";
            for (i = 0; p[i]; i++) sbits[ns++] = p[i] - '0';
        }
        for (i = ns; i < (brief ? 76 : 5952); i++) scr(m, 1);
        for (i = 0; i < ns; i += 2) {
            st = sbits[i] ? (sbits[i + 1] ? 0 : 1) : (sbits[i + 1] ? 3 : 2);     /* 00 C 01 D 11 A 10 B */
            add(ABCD[st].re, ABCD[st].im);
        }
        if (!brief)
            for (i = 0; i < 64; i++) {
                int a = scr(m, "0000000100010001"[2 * i % 16] - '0'), b = scr(m, "0000000100010001"[2 * i % 16 + 1] - '0');
                st = (st + (a ? (b ? 3 : 2) : (b ? 0 : 1))) % 4;                /* 00 +90, 01 0, 10 180, 11 -90 */
                if (!i) first = st;
                add(ABCD[st].re, ABCD[st].im);
            }
        else first = st;
        y1p = y1[first]; y2p = y2[first];
        k = 48;
    } else if (is29(m)) {
        int s7[8] = { 0, 0, 1, 0, 1, 0, 1, 0 };
        for (i = 0; i < 128; i++) if (i & 1) { if (nb == 4) add(3, -3); else add(1, -1); } else add(-3, 0);
        for (i = 0; i < 384; i++) {
            int o = s7[7], f = s7[6] ^ s7[7], j;
            if (o) { if (nb == 4) add(-3, 3); else add(-1, 1); } else add(3, 0);
            deg = o ? 135 : 0;
            for (j = 7; j > 1; j--) s7[j] = s7[j - 1];
            s7[1] = f;
        }
        k = 48;
    } else {
        int alt = brief ? 14 : 50, eq = brief ? 58 : 1074;
        for (i = 0; i < alt; i++) add((alt - i) & 1 ? 1 : -1, 0);
        for (i = 6; i >= 0; i--) sbits[ns++] = "0011110"[i] - '0';               /* stage 1 the newest */
        for (i = 0; i < eq; i++) { if (scr(m, 1)) deg += 180; scr(m, 1); scr(m, 1); polar_add(1, deg); }
        k = 8;
    }
    if (is29(m)) ns = 0;
    ref_data = nref + k;
    for (i = 0; i < k; i++) { int j; for (j = 0; j < nb; j++) q[j] = scr(m, 1); sym(m, q); }
    for (i = 0; i < n; i += nb) { int j; for (j = 0; j < nb; j++) q[j] = scr(m, d[i + j]); sym(m, q); }
    for (i = 0; i < (is17(m) ? 32 : is29(m) ? 0 : m == FP_V27_4800 ? 12 : 9); i++) {
        int j; for (j = 0; j < nb; j++) q[j] = scr(m, 1); sym(m, q);
    }
}

/* ---- samples ---- */

static int bitsrc[400000], nsrc, isrc;
static int getb(void *u) { (void)u; return isrc < nsrc ? bitsrc[isrc++] : -1; }
/* x with noise of an RMS added */
static double noisy(rng_t *g, double x, double level) { return x + level * rng_gauss(g); }
static uint32_t rng_u32(rng_t *g) { return (uint32_t)(rng_uniform(g) * 4294967295.0); }
static void random_bits(int n, uint32_t seed)
{
    rng_t r; int i;
    rng_seed(&r, seed);
    for (i = 0; i < n; i++) bitsrc[i] = (int)(rng_u32(&r) >> 20 & 1);
    nsrc = n; isrc = 0;
}
#define MAXSMP 400000
static int16_t smp[MAXSMP]; static int nsmp;
static void transmit(int m, int brief, int tep, int level)
{
    static fp_tx_t t;
    fp_tx_init(&t, (fp_mode)m, brief, tep, level, getb, NULL);
    for (nsmp = 0; nsmp < MAXSMP && !fp_tx_done(&t); nsmp++) smp[nsmp] = fp_tx_tick(&t);
}

/* the root raised cosine, from its transform: flat to (1 - a) / 2T, then a
 * quarter cosine to (1 + a) / 2T, summed numerically */
static double rrc(double t, double a)              /* t in symbols */
{
    double s = 0, f, df = 1 / 256.0;
    for (f = df / 2; f < (1 + a) / 2; f += df) {
        double h = f <= (1 - a) / 2 ? 1 : cos(PI / 2 * (f - (1 - a) / 2) / a);
        s += 2 * h * cos(2 * PI * f * t) * df;
    }
    return s;
}

/* the reference as samples of an RMS; V.17's 2400 symbols a second are three
 * phases of the pulse */
static void modulate17(double level)
{
    static double h[3][121];
    double pw = 0;
    int i, k;
    for (i = 0; i < 363; i++) h[i % 3][i / 3] = rrc((i - 180) / 10.0, 0.25);
    nsmp = nref * 10 / 3 + 40;
    for (i = 0; i < nsmp; i++) {
        double re = 0, im = 0, w = 2 * PI * 1800 * i / 8000;
        for (k = (3 * i - 180 + 9) / 10; k <= (3 * i + 180) / 10; k++) {
            int d = 3 * i - 10 * k + 180;
            if (k < 0 || k >= nref || d < 0 || d >= 363) continue;
            re += ref[k].re * h[d % 3][d / 3]; im += ref[k].im * h[d % 3][d / 3];
        }
        re = re * cos(w) - im * sin(w);
        smp[i] = (int16_t)lrint(re * 500); pw += re * re * 250000;
    }
    level /= sqrt(pw / nsmp);
    for (i = 0; i < nsmp; i++) smp[i] = (int16_t)lrint(smp[i] * level);
}

/* symbols `from` .. `to` out of the samples, `at` the first one's middle
 * (samples), against the reference: the worst and the RMS error, relative to
 * the constellation's RMS, after one complex gain taken from all of them */
static double emax, erms;
static void demodulate(int m, double at)
{
    static cpx y[MAXSYM];
    static double h[64][200];
    double cw[80], sw[80];                          /* 1700 and 1800 Hz come round in 80 samples */
    double fc = is29(m) ? 1700 : 1800, sps = 8000 / baud(m), a = is27(m) ? 0.5 : 0.25, gr = 0, gi = 0, p = 0, pd = 0;
    int k, i, span = (int)(10 * sps), ph;
    for (ph = 0; ph < 3; ph++) for (i = 0; i <= 2 * span; i++) h[ph][i] = rrc((i - span - ph / 3.0) / sps, a);
    for (i = 0; i < 80; i++) { cw[i] = cos(2 * PI * fc * i / 8000); sw[i] = sin(2 * PI * fc * i / 8000); }
    for (k = 0; k < nref; k++) {
        double t = at + k * sps, ip = floor(t + 1e-6);
        y[k].re = y[k].im = 0;
        ph = (int)lrint((t - ip) * 3);
        for (i = 0; i <= 2 * span; i++) {
            int n = (int)ip - span + i;
            if (n < 0 || n >= nsmp) continue;
            y[k].re += smp[n] * h[ph][i] * cw[n % 80];
            y[k].im -= smp[n] * h[ph][i] * sw[n % 80];
        }
        gr += y[k].re * ref[k].re + y[k].im * ref[k].im;
        gi += y[k].im * ref[k].re - y[k].re * ref[k].im;
        p += ref[k].re * ref[k].re + ref[k].im * ref[k].im;
    }
    gr /= p; gi /= p;
    for (k = ref_data, i = 0; k < nref; k++, i++) pd += ref[k].re * ref[k].re + ref[k].im * ref[k].im;
    pd = sqrt(pd / i);
    emax = erms = 0;
    for (k = 0; k < nref; k++) {
        double g2 = gr * gr + gi * gi;
        double re = (y[k].re * gr + y[k].im * gi) / g2 - ref[k].re, im = (y[k].im * gr - y[k].re * gi) / g2 - ref[k].im;
        double e = sqrt(re * re + im * im) / pd;
        if (e > emax) emax = e;
        erms += e * e;
    }
    erms = sqrt(erms / nref);
}

/* ---- the printed patterns, the figures, the modes' numbers ---- */

static void t_print(int part)
{
    static const int brs[FP_NMODES] = { 0, 300, 2400, 4800, 7200, 9600, 7200, 9600, 12000, 14400 };
    int m, i, l, x, y;
    (void)part;
    CHECK_EQ_I(fp_bitrate((fp_mode)-1), 0); CHECK_EQ_I(fp_bitrate(FP_NMODES), 0);
    for (m = 0; m < FP_NMODES; m++) CHECK_EQ_I(fp_bitrate((fp_mode)m), brs[m]);
    /* V.17 Table 3 (1393, 142 ms), V.29 Table 4 (253), V.27 ter Table 3
     * (708 and 943 long, 50 and 67 short) */
    for (m = FP_V17_7200; m <= FP_V17_14400; m++) { CHECK_EQ_I(fp_train_ms((fp_mode)m, 0), 1393); CHECK_EQ_I(fp_train_ms((fp_mode)m, 1), 143); }
    CHECK_EQ_I(fp_train_ms(FP_V29_7200, 0), 253); CHECK_EQ_I(fp_train_ms(FP_V29_9600, 1), 253);
    CHECK_EQ_I(fp_train_ms(FP_V27_4800, 0), 708); CHECK_EQ_I(fp_train_ms(FP_V27_2400, 0), 943);
    CHECK_EQ_I(fp_train_ms(FP_V27_4800, 1), 50); CHECK_EQ_I(fp_train_ms(FP_V27_2400, 1), 67);
    CHECK_EQ_I(fp_train_ms(FP_V21, 0), 0);

    /* V.17's figures are the table the pump takes from v32/ */
    for (m = 1; m <= 4; m++) {
        const signed char (*f)[2] = m == 1 ? fig5 : m == 2 ? fig4 : m == 3 ? fig3 : fig2;
        int bad = 0, n = 8 << m;
        for (i = 0; i < n; i++) {
            /* printed Q.. Q3 Y2 Y1 Y0; v32's Y0 Y1 Y2 Q3 .. */
            int q;
            l = (i & 1) << (m + 2) | (i >> 1 & 1) << (m + 1) | (i >> 2 & 1) << m;
            for (q = 0; q < m; q++) l |= (i >> (3 + q) & 1) << (m - 1 - q);
            v32_point(m, l, &x, &y);
            bad += x != f[i][0] || y != f[i][1];
        }
        CHECK_EQ_I(bad, 0);
    }
    /* V.17 Table 4: C D C D .. B D B D; V.27 ter Table 4: the first and last
     * of segment 4, and segment 5's eight phases; V.29 Appendix I */
    {
        fp_coder c; char s[64]; const fp_mod *mo;
        memset(&c, 0, sizeof c); mo = fp_mod_of(FP_V17_14400);
        for (i = 0; i < 256 + 16; i++) {
            fp_train_point(mo, &c, 0, i, &x, &y);
            if (i >= 256) s[i - 256] = x < 0 ? (y < 0 ? 'A' : 'D') : (y < 0 ? 'B' : 'C');
        }
        s[16] = 0; CHECK(!strcmp(s, "CDCDCDCDCDCDBDBD"));
        memset(&c, 0, sizeof c); mo = fp_mod_of(FP_V29_9600);
        for (i = 0; i < 128 + 10; i++) { fp_train_point(mo, &c, 0, i, &x, &y); if (i >= 128) s[i - 128] = y ? 'D' : 'C'; }
        s[10] = 0; CHECK(!strcmp(s, "CDCDCDCDDD"));             /* the register by hand from 0101010 */
    }
    for (l = 0; l < 4; l++) {
        /* segment 4's first phase changes, printed 0 180 180 180 180 180 0 */
        static const int start[7] = { 0, 1, 1, 1, 1, 1, 0 };
        static const int p48[8] = { 270, 225, 315, 90, 45, 45, 180, 180 }, p24[8] = { 270, 90, 270, 270, 270, 270, 0, 0 };
        int brief = l & 1, four = l < 2, bad = 0, alt = brief ? 14 : 50, eq = brief ? 58 : 1074, was = 0;
        const fp_mod *mo = fp_mod_of(four ? FP_V27_4800 : FP_V27_2400);
        fp_coder c;
        memset(&c, 0, sizeof c);
        for (i = 0; i < alt + eq + 8; i++) {
            int ph;
            fp_train_point(mo, &c, brief, i, &x, &y);
            ph = (int)lrint(atan2(y, x) * 4 / PI) & 7;
            if (i < alt) bad += ph != ((alt - i) & 1 ? 0 : 4);
            else if (i < alt + 7) bad += ((ph - was) & 7) != 4 * start[i - alt];
            else if (i >= alt + eq) bad += ((ph - was) & 7) * 45 != (four ? p48 : p24)[i - alt - eq];
            was = ph;
        }
        CHECK_EQ_I(bad, 0);
    }
}

/* ---- the samples, demodulated ---- */

static double band(double f, int from, int to)     /* power near f, Hz: the mean of short transforms */
{
    double p = 0; int n, i, L = 200, c = 0;
    for (n = from; n + L <= to; n += L / 2, c++) {
        double re = 0, im = 0;
        for (i = 0; i < L; i++) {
            double w = 0.5 - 0.5 * cos(2 * PI * (i + 0.5) / L), v = smp[n + i] * w;
            re += v * cos(2 * PI * f * i / 8000); im += v * sin(2 * PI * f * i / 8000);
        }
        p += re * re + im * im;
    }
    return p / c;
}
static double rms(int from, int to)
{
    double p = 0; int i;
    for (i = from; i < to; i++) p += (double)smp[i] * smp[i];
    return sqrt(p / (to - from));
}

static void t_samples(int part)
{
    int m, brief, i;
    (void)part;
    for (m = FP_V27_2400; m < FP_NMODES; m++) for (brief = 0; brief < 2; brief++) {
        int n = 3000 * nbits(m), first, off;
        double sps = 8000 / baud(m), at, lev = 3000, fc = is29(m) ? 1700 : 1800, e = baud(m) / 2, c, lo, hi, want, tol;
        if (is29(m) && brief) continue;
        random_bits(n, 77u + (uint32_t)m);
        reference(m, brief, bitsrc, n);
        transmit(m, brief, 0, (int)lev);
        off = is29(m) ? 160 : 0;                    /* segment 1: 20 ms of nothing */
        for (first = 0; first < off; first++) if (smp[first]) break;
        CHECK_EQ_I(first, off);
        at = off + (is27(m) ? 4 : 6) * sps;         /* half the pulse */
        demodulate(m, at);
        printf("  %-10s %-5s: %4d symbols demodulated%s\n", name[m], brief ? "short" : "long", nref, emax < 0.03 && erms < 0.01 ? "" : ", BADLY");
        CHECK(emax < 0.03); CHECK(erms < 0.01);
        /* as long as it says, and nothing after */
        CHECK_NEAR(nsmp - off, (nref + (is27(m) ? 8 : 12)) * sps, sps + 1);
        CHECK_NEAR((off + ref_data * sps) / 8, fp_train_ms((fp_mode)m, brief), 0.6);
        /* the level, over the data */
        i = off + (int)((ref_data + 10) * sps);
        CHECK_NEAR(20 * log10(rms(i, nsmp - 400) / lev), 0, 0.15);
        /* the spectrum: V.17 2.4 and V.29 11 at -+1200 Hz 4.5 +- 2.5 dB
         * down, V.27 ter 2.1 at -+ half the rate 3 +- 2; well out of band
         * nothing to speak of */
        c = band(fc, i, nsmp - 400); lo = 10 * log10(c / band(fc - e, i, nsmp - 400)); hi = 10 * log10(c / band(fc + e, i, nsmp - 400));
        want = is27(m) ? 3 : 4.5; tol = is27(m) ? 2 : 2.5;
        CHECK_NEAR(lo, want, tol); CHECK_NEAR(hi, want, tol);
        CHECK(10 * log10(c / band(fc + e * 1.75, i, nsmp - 400)) > 30);
    }
    /* V.29's points at 7200 are 9600's inner ones, the talker echo tone:
     * 190 ms of carrier at the level, 21 ms (V.29: 20) of nothing */
    for (m = FP_V27_2400; m < FP_NMODES; m++) {
        double fc = is29(m) ? 1700 : 1800, re = 0, im = 0;
        random_bits(600, 5); transmit(m, 0, 1, 3000);
        for (i = 0; i < 1520; i++) { re += smp[i] * cos(2 * PI * fc * i / 8000); im += smp[i] * sin(2 * PI * fc * i / 8000); }
        CHECK_NEAR(sqrt(2 * (re * re + im * im)) / 1520 / 3000, 1, 0.01);
        CHECK_NEAR(rms(0, 1520) / 3000, 1, 0.01);
        for (i = 1520; !smp[i]; i++) ;
        CHECK_NEAR((i - 1520) / 8.0, is29(m) ? 20.0 : 21.0, 0.6);
    }
    /* V.21: 1650 Hz for a 1, 1850 for a 0, 300 bit/s, the level */
    {
        double p[2][2]; int b;
        for (b = 0; b < 2; b++) {
            for (i = 0; i < 300; i++) bitsrc[i] = b;
            nsrc = 300; isrc = 0; transmit(FP_V21, 0, 0, 3000);
            CHECK_NEAR(nsmp, 8000, 30);
            p[b][0] = band(1650, 0, 7900); p[b][1] = band(1850, 0, 7900);
            CHECK_NEAR(rms(0, 7900) / 3000, 1, 0.01);
        }
        CHECK(p[1][0] > 1000 * p[1][1] && p[0][1] > 1000 * p[0][0]);
    }
    CHECK_EQ_I(fp_bitrate(FP_NONE), 0);
    { static fp_tx_t t; fp_tx_init(&t, FP_NONE, 0, 0, 1000, getb, NULL); CHECK(fp_tx_done(&t) && fp_tx_tick(&t) == 0); }
}

/* ---- the line ---- */

typedef struct {
    int    tx, rx;              /* fp_mode at each end */
    int    brief, keep, tep;
    double lev, snr;            /* dBm0; signal over the noise in 0 .. 4000 Hz (>= 90: none) */
    double df, ppm;
    int    law;                 /* 0 linear, 1 mu, 2 A */
    int    bad;                 /* the line's edges: 1 ordinary, 2 poor */
    int    n;                   /* bits */
    uint32_t seed;
    int    gap_at, gap_n;       /* samples after the first data bit's, zeros */
    int    chop;                /* stop dead at this sample of the transmitter's (0: no) */
    const char *start;          /* V.17: segment 2 begins with these bits */
    int    v21_like;            /* HDLC's shape: flags, then bits with no more than five ones */
} run_t;
static run_t base(int m) { run_t r; memset(&r, 0, sizeof r); r.tx = r.rx = m; r.lev = -13; r.snr = 100; r.seed = 1; r.n = fp_bitrate((fp_mode)m) / 2 / nbits(m) * nbits(m); return r; }

static fp_rx_t R;                                  /* kept between runs, for `keep` */
static v32line_t L;
static uint8_t got[400000]; static int ngot;
static int st_last, t_now, t_train, t_data, t_end, t_txend, trained;
static int gap_from, gap_to;
static void putb(void *u, int b) { (void)u; if (ngot < 400000) got[ngot++] = (uint8_t)b; }
static double at_rx(void *u, double v)
{
    long q = lrint(v); int s;
    (void)u;
    q = q > 32767 ? 32767 : q < -32768 ? -32768 : q;
    if (t_now >= gap_from && t_now < gap_to) q = 0;
    s = fp_rx_tick(&R, (int16_t)q);
    t_now++;
    if (s != st_last) {
        if (s == FP_RX_TRAIN) { t_train = t_now; trained = 1; }
        if (s == FP_RX_DATA) t_data = t_now;
        if (s >= FP_RX_LOST) t_end = t_now;
        st_last = s;
    }
    return 0;
}
static void line_init(const run_t *r)
{
    /* 17 taps, windowed: 6 dB down at 3200 (3000 Hz) */
    static double taps[17];
    v32line_cfg c;
    memset(&c, 0, sizeof c);
    c.near_db = c.far_db = c.c_near_db = c.c_far_db = 200;
    c.noise_a_dbm0 = -300; c.noise_c_dbm0 = r->snr >= 90 ? -300 : r->lev - r->snr;
    c.freq_offset = r->df; c.ppm = r->ppm; c.mulaw = r->law == 1; c.alaw = r->law == 2; c.seed = r->seed;
    if (r->bad) {
        double cut = r->bad == 1 ? 3200 : 3000, s = 0; int i;
        c.edge_hp_hz = r->bad == 1 ? 250 : 300; c.edge_hp_order = 4; c.edge_gd_ms = r->bad; c.edge_both = 1;
        for (i = 0; i < 17; i++) {
            double x = PI * (i - 8);
            taps[i] = (0.54 + 0.46 * cos(x / 8.5)) * (i == 8 ? cut / 4000 : sin(x * cut / 4000) / x); s += taps[i];
        }
        for (i = 0; i < 17; i++) taps[i] /= s;
        c.taps = taps; c.ntaps = 17;
    }
    v32line_init(&L, &c);
}

static int errs, short_by, extra, off21;            /* bit errors; sent bits missing; more than sent */
static void run(const run_t *r)
{
    static fp_tx_t t;
    int i, k, lev = (int)lrint(v32line_rms(r->lev)), n = 0;
    line_init(r);
    random_bits(r->n, r->seed + 1000);
    if (r->v21_like) {
        int ones = 0;
        for (i = 0; i < nsrc; i++) {
            if (i < 40 * 8) bitsrc[i] = "01111110"[i & 7] - '0';
            else { if (ones == 5) bitsrc[i] = 0; ones = bitsrc[i] ? ones + 1 : 0; }
        }
    }
    st_last = -1; t_now = 0; t_train = t_data = t_end = -1; trained = 0; ngot = 0; gap_from = gap_to = -1;
    fp_rx_init(&R, (fp_mode)r->rx, r->brief, r->keep, putb, NULL);
    fp_tx_init(&t, (fp_mode)r->tx, r->brief, r->tep, lev, getb, NULL);
    for (i = 0; i < 600; i++) v32line_tick(&L, 0, at_rx, NULL);
    if (r->start) {
        static int d[400000];
        for (i = 0; i < nsrc; i++) d[i] = bitsrc[i];
        ref_start = r->start; reference(r->tx, r->brief, d, nsrc); ref_start = NULL;
        modulate17(lev);
        for (i = 0; i < nsmp; i++) v32line_tick(&L, smp[i], at_rx, NULL);
    } else while (!fp_tx_done(&t) && !(r->chop && n >= r->chop)) {
        v32line_tick(&L, fp_tx_tick(&t), at_rx, NULL); n++;
        if (r->gap_n && t_data >= 0 && gap_from < 0) { gap_from = t_data + r->gap_at; gap_to = gap_from + r->gap_n; }
    }
    t_txend = t_now;
    for (i = 0; i < 1600; i++) v32line_tick(&L, 0, at_rx, NULL);
    /* V.21 begins somewhere in the flags: where it fits best */
    off21 = 0;
    if (r->rx == FP_V21) {
        int best = 1 << 30, d;
        for (d = 0; d < 80; d++) { int e = 0; for (i = 0; i < ngot && i + d < nsrc; i++) e += got[i] != bitsrc[i + d]; if (e < best) { best = e; off21 = d; } }
    }
    errs = 0;
    for (k = 0; k < ngot && k + off21 < nsrc; k++) errs += got[k] != bitsrc[k + off21];
    short_by = nsrc - off21 - ngot; if (short_by < 0) short_by = 0;
    extra = ngot + off21 - nsrc; if (extra < 0) extra = 0;
}
/* a page that came whole: every bit, no error, the end seen in time */
static int whole(const char *what, const run_t *r, int maxerr)
{
    double ms = (t_end - t_txend) / 8.0;
    int ok = st_last == FP_RX_LOST && errs <= maxerr && !short_by && extra <= fp_bitrate((fp_mode)r->rx) * 25 / 1000 + 8 && ms < 50;
    if (r->chop) ok = st_last == FP_RX_LOST && ms < 50;
    if (!ok) printf("  %s, %s to %s: state %d, %d errors of %d, %d missing, %d extra, end %.1f ms\n",
                    what, name[r->tx], name[r->rx], st_last, errs, nsrc, short_by, extra, ms);
    return ok;
}

/* ---- levels, offsets, lines, codecs ---- */

static void t_lines(int part)
{
    static const struct { const char *what; double lev, snr, df, ppm; int law, bad, tep; double sec; int maxerr; } c[] = {
        { "clean",                   -13, 100,  0,    0, 0, 0, 0, 0.5, 0 },
        { "-43 dBm0",                -43, 100,  0,    0, 0, 0, 0, 0.5, 0 },
        /* 0 dBm0 is 6.3 dB under a sample's largest: V.17's peaks are cut */
        { "0 dBm0",                    0, 100,  0,    0, 0, 0, 0, 0.5, 12 },
        { "+7 Hz +100 ppm",          -13,  35,  7,  100, 0, 0, 0, 2.0, 0 },
        { "-7 Hz -100 ppm -43 dBm0", -43,  35, -7, -100, 0, 0, 1, 2.0, 0 },
        { "mu-law -43 dBm0",         -43, 100,  0,    0, 1, 0, 0, 0.5, 0 },
        { "A-law -43 dBm0",          -43, 100,  0,    0, 2, 0, 0, 0.5, 0 },
        { "ordinary line, mu-law",   -20,  38,  2,   30, 1, 1, 0, 1.0, 0 },
        { "ordinary line, A-law",    -20,  38, -7,  -50, 2, 1, 1, 1.0, 0 },
        { "poor line, mu-law",       -20,  38,  7,  100, 1, 2, 0, 1.0, 0 },
        { "poor line, A-law",        -30,  38, -7, -100, 2, 2, 0, 1.0, 0 },
    };
    /* the longer pages apart from the rest */
    static const uint8_t group[sizeof c / sizeof *c] = { 0, 0, 0, 1, 1, 0, 0, 2, 2, 3, 3 };
    unsigned i; int m, s;
    for (i = 0; i < sizeof c / sizeof *c; i++) for (m = FP_V21; m < FP_NMODES; m++) for (s = 0; s < 3; s++) {
        run_t r = base(m);
        if (group[i] != part || (SHORT && (s || (int)i % 9 != m - 1))) continue;
        r.lev = c[i].lev; r.snr = c[i].snr; r.df = c[i].df; r.ppm = c[i].ppm; r.law = c[i].law; r.bad = c[i].bad; r.tep = c[i].tep;
        r.n = (int)(c[i].sec * fp_bitrate((fp_mode)m)) / nbits(m) * nbits(m) + s * nbits(m); r.seed = 10u * i + 100u * (unsigned)s + 1;
        if (m == FP_V21) { r.v21_like = 1; r.n += 600; }
        run(&r);
        CHECK(whole(c[i].what, &r, c[i].maxerr));
        CHECK_NEAR(20 * log10(fp_rx_level(&R) / v32line_rms(c[i].lev)), 0, c[i].bad ? 3 : 1);
        if (m != FP_V21 && c[i].snr >= 90 && !c[i].law) CHECK(fp_rx_snr_db10(&R) > 280 || c[i].lev == 0);
    }
}

/* long ones: 60 s at the worst offsets */
static void t_long(int part)
{
    int m, s;
    for (m = FP_V27_2400; m < FP_NMODES; m++) {
        run_t r = base(m);
        if (m != (part == 0 ? FP_V27_4800 : part == 1 ? FP_V29_9600 : FP_V17_14400) || (SHORT && part != 2)) continue;
        r.df = 7; r.ppm = m == FP_V29_9600 ? -100 : 100; r.snr = 35; r.n = 400000 / 12 * 12 > 60 * fp_bitrate((fp_mode)m) ? 60 * fp_bitrate((fp_mode)m) : 399996;
        if (SHORT) r.n = 8 * fp_bitrate((fp_mode)m);
        run(&r);
        CHECK(whole("60 s", &r, 0));
        /* the clock's error, learnt: the timing loop's integrator, in 2^-14
         * of a 40960th (2400 baud), 61440th of a symbol; the equaliser would
         * hide it for a while if it were not */
        CHECK_NEAR(-R.u.q.t_integ / 16384.0 / (2 * R.u.q.s->half) * 1e6, r.ppm, 60);
    }
    if (part) return;
    /* V.21 for 30 s: 100 ppm are a bit's length by then */
    for (s = SHORT ? 1 : -1; s <= 1; s += 2) {
        run_t r = base(FP_V21);
        r.v21_like = 1; r.n = SHORT ? 1500 : 9000; r.ppm = 100 * s; r.df = 7 * s; r.snr = 20;
        run(&r); CHECK(whole("V.21, 30 s", &r, 0));
    }
}

/* ---- errors against noise ---- */

/* Es / N0 = SNR 4000 / baud (the noise is white to 4000 Hz). A decision
 * between points d apart errs with Q(d / sqrt(2 N0)), Es = 1. Uncoded: d the
 * least distance, times the mean number of neighbours there, times the bits
 * an error makes: 3 from the descrambler's taps, and 2 decisions a symbol
 * error spoils in the differential decoder, over the bits a symbol. V.17:
 * the code's free distance is sqrt 5 times the least distance of all the
 * points (Ungerboeck's 8-state code), 16 such paths, each some 4 symbols
 * long with, after the descrambler, about all of their bits' number wrong.
 * That is where a perfect receiver would be; ours has 1.2 dB, for its
 * equaliser's and loops' own noise and the few errors counted here. */
static double Q(double x) { return 0.5 * erfc(x / sqrt(2)); }
static double theory(int m, double snr)
{
    double esn0 = pow(10, snr / 10) * 4000 / baud(m), d2, k;
    switch (m) {
    case FP_V27_2400: d2 = 2; k = 2 * 2 * 1.2 * 3 / 2; break;
    case FP_V27_4800: d2 = 4 * pow(sin(PI / 8), 2); k = 2 * 2 * 1.3 * 3 / 3; break;
    case FP_V29_7200: d2 = 4 / 5.5; k = 1.5 * 2 * 1.3 * 3 / 3; break;
    case FP_V29_9600: d2 = 4 / 13.5; k = 1.0 * 2 * 1.3 * 3 / 4; break;
    case FP_V17_7200: d2 = 5 * 16 / 40.0; k = 64; break;
    case FP_V17_9600: d2 = 5 * 8 / 40.0; k = 64; break;
    case FP_V17_12000: d2 = 5 * 4 / 42.0; k = 64; break;
    default: d2 = 5 * 2 / 41.0; k = 64; break;
    }
    return k * Q(sqrt(d2 * esn0 / 2));
}
static void t_noise(int part)
{
    /* where to begin, tenths of a dB: about the SNR where theory gives 1e-3,
     * for V.17 1e-4: a union bound says nothing where many paths are likely */
    static const int from[FP_NMODES] = { 0, 0, 55, 120, 125, 160, 110, 140, 170, 200 };
    int m, i;
    for (m = FP_V27_2400; m < FP_NMODES; m++) {
        if (is17(m) != part) continue;
        printf("  %-10s", name[m]);
        for (i = SHORT ? 2 : 0; i < (SHORT ? 3 : 4); i++) {
            run_t r = base(m);
            int db = from[m] + 10 * i;
            r.snr = db / 10.0; r.n = SHORT ? 12000 : i < 2 ? 60000 : 120000; r.seed = 300u + (unsigned)i;
            run(&r);
            printf(" %d.%d dB: %d of %d", db / 10, db % 10, errs, nsrc);
            CHECK(st_last == FP_RX_LOST && !short_by);
            /* and two unlucky symbols: 24 bits */
            CHECK(errs <= theory(m, r.snr - 1.2) * nsrc + 24);
        }
        printf("\n");
    }
    if (!part) return;
    /* V.21: orthogonal tones at 200 Hz for 300 bit/s: noncoherent, with
     * loss from the short window: good at 12 dB in 4 kHz */
    {
        static const int sn[4] = { 4, 6, 8, 12 };
        printf("  V.21      ");
        for (i = SHORT ? 3 : 0; i < 4; i++) {
            run_t r = base(FP_V21); r.v21_like = 1; r.n = SHORT ? 1500 : 9000; r.snr = sn[i]; r.seed = 9;
            run(&r);
            printf(" %d dB: %d of %d (state %d)", sn[i], errs, ngot, st_last);
        }
        printf("\n");
        CHECK(errs == 0 && !short_by);
    }
}

/* ---- short trains, pages one after another ---- */

static void t_short(int part)
{
    static const struct { double lev, snr, df, ppm; int law, bad; } c[] = {
        { -13, 100, 0, 0, 0, 0 }, { -43, 33, 7, 100, 0, 0 }, { -20, 36, -7, -100, 1, 1 }, { -20, 36, 3, 40, 2, 1 }, { -25, 38, 7, 100, 1, 2 },
    };
    unsigned i; int m, pg;
    for (i = 0; i < sizeof c / sizeof *c && !part; i++) for (m = FP_V27_2400; m < FP_NMODES; m++) {
        if (SHORT && (int)i != m % 5) continue;
        for (pg = 0; pg < (SHORT ? 2 : 5); pg++) {
            run_t r = base(m);
            r.lev = c[i].lev; r.snr = c[i].snr; r.df = c[i].df; r.ppm = c[i].ppm; r.law = c[i].law; r.bad = c[i].bad;
            r.brief = r.keep = pg > 0; r.seed = 50 * i + (unsigned)pg + 1;
            /* the level may move a little from page to page */
            if (pg == 3) r.lev += 1.5;
            run(&r);
            CHECK(whole(pg ? "short" : "long before it", &r, 0));
        }
        /* and another rate of the same modulation from the same training */
        if (m == FP_V17_14400) {
            run_t r = base(FP_V17_9600);
            r.lev = c[i].lev; r.snr = c[i].snr; r.df = c[i].df; r.ppm = c[i].ppm; r.law = c[i].law; r.bad = c[i].bad; r.brief = r.keep = 1;
            run(&r); CHECK(whole("short at 9600 after 14400", &r, 0));
        }
    }
    if (!part) return;
    /* 14400 on an ordinary line, where a short train that starts with the
     * clock or the phase a little off costs a burst in one page of ten */
    for (i = 0; i < 12; i++) for (pg = 0; pg < 6; pg++) {
        if (SHORT) break;
        run_t r = base(FP_V17_14400);
        r.lev = -20; r.snr = 36; r.df = i & 1 ? 7 : -7; r.ppm = i & 1 ? 100 : -100; r.law = 1; r.bad = 1; r.brief = r.keep = pg > 0; r.seed = 400 + 10 * i + (unsigned)pg;
        run(&r); CHECK(whole("short, seeds", &r, 0));
    }
    /* V.29 and V.27 ter's long training with `keep`, as T.30's pages have it */
    for (m = FP_V27_2400; m <= FP_V29_9600; m++) for (pg = 0; pg < (SHORT ? 2 : 3); pg++) {
        run_t r = base(m); if (SHORT && m != FP_V29_9600) continue;
        r.keep = pg > 0; r.df = 5; r.ppm = 50; r.snr = 35;
        run(&r); CHECK(whole("long with keep", &r, 0));
    }
}

/* ---- gaps, an end without warning, any page length ---- */

static void t_gaps(int part)
{
    static const int len[4] = { 1, 40, 80, 160 };
    int m, i, s, k;
    for (m = FP_V27_2400; m < FP_NMODES; m++) for (i = 0; i < 4; i++) for (s = 0; s < 3; s++) {
        run_t r = base(m); int first = -1, last = -1, d;
        if (part || (SHORT && (i < 3 || s))) continue;
        r.n = (SHORT ? 1 : 2) * fp_bitrate((fp_mode)m) / 12 * 12; r.gap_at = 3000 + 777 * s; r.gap_n = len[i]; r.seed = 7u + (unsigned)s;
        r.df = 4; r.ppm = 60; r.snr = 38;
        run(&r);
        for (d = 0; d < ngot && d < nsrc; d++) if (got[d] != bitsrc[d]) { if (first < 0) first = d; last = d; }
        /* still in step: the bits after it are right and at their place; the
         * wrong ones span the gap, the filters' memory and a little more */
        CHECK(st_last == FP_RX_LOST && !short_by);
        k = first < 0 ? 0 : last - first;
        if (k > fp_bitrate((fp_mode)m) * (len[i] / 8.0 + 45) / 1000) {
            CHECK(0); printf("  %s, gap of %.1f ms: wrong over %.1f ms (%d bits)\n", name[m], len[i] / 8.0, 1000.0 * k / fp_bitrate((fp_mode)m), errs);
        } else CHECK(1);
    }
    for (m = FP_V21; m < FP_NMODES; m++) for (s = 0; s < (SHORT ? 1 : 6); s++) {
        run_t r = base(m);
        if (part != 1) continue;
        r.chop = (m == FP_V21 ? 4000 : fp_train_ms((fp_mode)m, 0) * 8 + 1000) + 317 * s; r.n = fp_bitrate((fp_mode)m) * 3 / 12 * 12; r.snr = 35; r.v21_like = m == FP_V21;
        run(&r);
        CHECK(whole("cut dead", &r, 0));
        /* what had been sent whole by then: chop, less training and the pulse */
        if (m != FP_V21) {
            double sent = (r.chop - (is29(m) ? 160 : 0)) / 8000.0 * baud(m) - (is17(m) ? 3344 : is29(m) ? 560 : 1132) - (is27(m) ? 6 : 9);
            CHECK(ngot >= (int)sent * nbits(m)); errs = 0;
            for (i = 0; i < (int)sent * nbits(m) && i < ngot; i++) errs += got[i] != bitsrc[i];
            CHECK(errs <= 0);
        }
    }
    /* the last bit is never lost, whatever the end looks like */
    for (m = FP_V27_2400; m < FP_NMODES; m++) for (s = 0; s < 25; s++) {
        run_t r = base(m);
        if (part != 1 || (SHORT && s != m)) continue;
        r.n = 600 + s * nbits(m); r.n -= r.n % nbits(m); r.seed = 900u + (unsigned)s; r.snr = 32; r.bad = s % 3; r.law = s % 3; r.df = 7 - s % 15;
        if (m == FP_V17_14400) r.snr = 36;
        run(&r); CHECK(whole("short page", &r, r.bad == 2 ? 8 : 0));
    }
}

/* ---- what is not ours ---- */

static double voice(int n, rng_t *g)
{
    /* pulses at 90 to 200 Hz through three wandering resonances, with pauses
     * and hiss: speech's shape, no word of it */
    static double y[3][2]; static double ph;
    double t = n / 8000.0, f0 = 140 + 40 * sin(2 * PI * 0.7 * t) + 15 * sin(2 * PI * 3.1 * t), x = 0, o = 0;
    double on = sin(2 * PI * 1.3 * t) + 0.5 * sin(2 * PI * 0.37 * t) > -0.3 ? 1 : 0.02;
    int hiss = sin(2 * PI * 2.2 * t + 1) > 0.8, i;
    static const double f[3] = { 500, 1500, 2500 }, w[3] = { 200, 500, 400 }, bw[3] = { 80, 120, 160 };
    if (!n) { memset(y, 0, sizeof y); ph = 0; }
    ph += f0 / 8000; if (ph >= 1) { ph -= 1; x = 1; }
    if (hiss) x = (rng_u32(g) % 2001 / 1000.0 - 1) * 0.3;
    for (i = 0; i < 3; i++) {
        double r = exp(-PI * bw[i] / 8000), fr = f[i] + w[i] * sin(2 * PI * (0.9 + 0.5 * i) * t + i), v;
        v = x + 2 * r * cos(2 * PI * fr / 8000) * y[i][0] - r * r * y[i][1];
        y[i][1] = y[i][0]; y[i][0] = v; o += v / (1 + i);
    }
    return o * on * 1500;
}
enum { W_NOISE, W_TONE, W_SPEECH, W_SILENCE, W_TWO };
static int alien(int m, int brief, int kind, double a, double secs, int *fails)
{
    rng_t g; int n, s = 0; double level = v32line_rms(-15);
    rng_seed(&g, (uint32_t)(m * 100 + kind)); ngot = 0; *fails = 0;
    fp_rx_init(&R, (fp_mode)m, brief, 0, putb, NULL);
    for (n = 0; n < secs * 8000; n++) {
        double x = 0;
        switch (kind) {
        case W_NOISE: x = noisy(&g, 0, level); break;
        case W_TONE: x = level * sqrt(2) * sin(2 * PI * a * n / 8000); break;
        case W_SPEECH: x = voice(n, &g); break;
        case W_TWO: x = level * (sin(2 * PI * a * n / 8000) + sin(2 * PI * (a + baud(m) / 2) * n / 8000)); break;
        default: x = (double)(rng_u32(&g) % 9) - 4;
        }
        x = x > 32767 ? 32767 : x < -32768 ? -32768 : x;
        s = fp_rx_tick(&R, (int16_t)lrint(x));
        if (s == FP_RX_FAILED) { ++*fails; fp_rx_init(&R, (fp_mode)m, brief, 0, putb, NULL); s = 0; }
        if (s >= FP_RX_DATA) return s;
    }
    return s;
}
static void t_alien(int part)
{
    int m, x, brief, i, f;
    for (m = FP_V21; m < FP_NMODES && !part; m++) for (brief = 0; brief < 2; brief++) {
        double secs = SHORT ? 2 : 20;
        static const double tone[] = { 1100, 2100, 1650, 1700, 1800, 1850, 600, 440, 3000 };
        if (SHORT && brief != (m & 1)) continue;
        CHECK(alien(m, brief, W_NOISE, 0, secs, &f) < FP_RX_DATA);
        CHECK(alien(m, brief, W_SPEECH, 0, secs, &f) < FP_RX_DATA);
        CHECK_EQ_I(alien(m, brief, W_SILENCE, 0, 2, &f), FP_RX_WAIT);
        for (i = 0; i < 9; i++) if (!SHORT || i == m - 1) CHECK(alien(m, brief, W_TONE, tone[i], 2, &f) < FP_RX_DATA);
        for (i = 0; i < 3; i++) if (!SHORT || i == m % 3) CHECK(alien(m, brief, W_TWO, i ? 600 * i : 1000, 2, &f) < FP_RX_DATA);
    }
    if (!part) return;
    /* every mode's signal into every other's receiver: never data, and a
     * training taken for ours given up within what ours would take. (Short: the next mode's, V.21 and V.21's) */
    for (x = FP_V21; x < FP_NMODES; x++) {
        if ((x <= FP_V29_9600 ? 1 : x <= FP_V17_9600 ? 2 : 3) != part) continue;
        printf("  %-10s received as V.21 .. V.17 14400 (. waits, F failed): ", name[x]);
        for (m = FP_V21; m < FP_NMODES; m++) {
            run_t r = base(x); int seen;
            if (m == x) { printf("="); continue; }
            if (SHORT && m != x % 9 + 1 && m != FP_V21 && x != FP_V21) { printf("-"); continue; }
            r.rx = m; r.v21_like = x == FP_V21; r.n = fp_bitrate((fp_mode)x) * (SHORT ? 1 : 3) / 12 * 12; r.snr = 35; r.tep = x & 1;
            run(&r); seen = st_last;
            printf("%c", seen == FP_RX_FAILED ? 'F' : seen == FP_RX_WAIT ? '.' : seen == FP_RX_TRAIN ? 'T' : 'D');
            CHECK(t_data < 0); CHECK_EQ_I(ngot, 0);
            CHECK(seen == FP_RX_WAIT || seen == FP_RX_FAILED);
            if (trained) CHECK(t_end - t_train <= fp_train_ms((fp_mode)m, 0) * 8 + 400);
            if (SHORT && m != x % 9 + 1) continue;
            r.brief = 1; r.tep = 0; r.lev = -40;
            run(&r); CHECK(t_data < 0); CHECK_EQ_I(ngot, 0);
        }
        printf("\n");
    }
    if (part != 3) return;
    /* our training, cut in its middle: given up */
    for (m = FP_V27_2400; m < FP_NMODES; m++) {
        run_t r = base(m); if (SHORT && m != FP_V27_4800 && m != FP_V29_9600 && m != FP_V17_14400) continue;
        r.chop = fp_train_ms((fp_mode)m, 0) * 4 + (is29(m) ? 160 : 0);
        run(&r); CHECK_EQ_I(st_last, FP_RX_FAILED); CHECK((t_end - t_txend) < 400);
    }
}

/* ---- V.21 beside a page, the T.30 way ---- */

/* V.21 frame, 75 ms, page, 75 ms, V.21 frame: both receivers listen all the
 * time, the V.21 one started over at its LOST, as fax/t30.c has them */
static fp_rx_t R21; static int n21, on21, frames21, page_on21;
static void putb21(void *u, int b) { (void)u; (void)b; n21++; }
static int both(int16_t x)
{
    int s = fp_rx_tick(&R21, x);
    if (s == FP_RX_DATA) on21 = 1;
    if (s == FP_RX_LOST) { if (on21) frames21++; on21 = 0; fp_rx_init(&R21, FP_V21, 0, 0, putb21, NULL); }
    return fp_rx_tick(&R, x);
}
static void t_both(int none)
{
    int m, pg, i, part;
    (void)none;
    for (m = FP_V27_2400; m < FP_NMODES; m++) {
        rng_t g;
        rng_seed(&g, (uint32_t)m);
        fp_rx_init(&R21, FP_V21, 0, 0, putb21, NULL); on21 = frames21 = 0;
        for (pg = 0; pg < (SHORT ? 2 : 3); pg++) {
            int brief = pg && is17(m), seen = -1;
            fp_rx_init(&R, (fp_mode)m, brief, brief, putb, NULL); ngot = 0;
            for (part = 0; part < 2; part++) {
                random_bits(part ? fp_bitrate((fp_mode)m) / 12 * 12 : 400, (uint32_t)(m * 10 + pg));
                if (!part) for (i = 0; i < 400; i++) bitsrc[i] = i < 300 ? "01111110"[i & 7] - '0' : bitsrc[i] & (i % 5 != 0);
                transmit(part ? m : FP_V21, brief, pg == 1 && !is29(m), 2500);
                page_on21 = 0;
                for (i = 0; i < nsmp + 600; i++) {
                    double x = noisy(&g, i < nsmp ? smp[i] : 0, 40);
                    int16_t y = ulaw_to_linear(linear_to_ulaw((int16_t)lrint(x > 32767 ? 32767 : x < -32768 ? -32768 : x)));
                    int s = both(y);
                    if (!part) CHECK_EQ_I(s == FP_RX_WAIT, 1);
                    else { page_on21 += on21; if (s >= FP_RX_LOST && seen < 0) { seen = s; } }
                    if (!part && s != FP_RX_WAIT) return;
                }
                if (part) {
                    CHECK_EQ_I(seen, FP_RX_LOST); CHECK_EQ_I(page_on21, 0);
                    for (errs = i = 0; i < nsrc && i < ngot; i++) errs += got[i] != bitsrc[i];
                    CHECK(ngot >= nsrc); CHECK_EQ_I(errs, 0);
                }
            }
            CHECK_EQ_I(frames21, pg + 1);
        }
    }
    CHECK(sizeof(fp_rx_t) < 4096); CHECK(sizeof(fp_tx_t) < 512);
}

/* ---- segment 2 of V.17 from other scrambler starts than Table 4's ---- */

static void t_starts(int part)
{
    /* the first is like the alternations for three symbols more. A start that
     * is so for over FP_EARLY symbols is not found, one in twenty of any */
    static const char *const start[] = {
        "10111101000100010011101", "00010001000100010001000", "01100001010110100100111", "11000101101000111010010",
    };
    static const struct { double lev, snr, df, ppm; int law, bad; } c[] = {
        { -13, 100, 0, 0, 0, 0 }, { -43, 35, 7, 100, 0, 0 }, { -20, 38, 2, 30, 1, 1 }, { -20, 38, -7, -50, 2, 1 }, { -20, 38, 7, 100, 1, 2 },
    };
    unsigned i, k; int m;
    (void)part;
    for (i = 0; i < sizeof start / sizeof *start; i++) for (k = 0; k < sizeof c / sizeof *c; k++) for (m = FP_V17_7200; m <= FP_V17_14400; m++) {
        run_t r = base(m);
        if (SHORT && (i || (int)k % 4 != m - FP_V17_7200)) continue;
        r.start = start[i]; r.lev = c[k].lev; r.snr = c[k].snr; r.df = c[k].df; r.ppm = c[k].ppm; r.law = c[k].law; r.bad = c[k].bad;
        r.seed = 900 + 10 * i + k;
        run(&r); CHECK(whole(start[i], &r, 0));
        /* a page's short training begins from the same start */
        r.brief = r.keep = 1;
        run(&r); CHECK(whole("short from the same start", &r, 0));
    }
}

int main(int argc, char **argv)
{
    static const struct { void (*f)(int part); int part; } c[] = {
        { t_print, 0 }, { t_samples, 0 }, { t_lines, 0 }, { t_lines, 1 }, { t_lines, 2 }, { t_lines, 3 },
        { t_long, 0 }, { t_long, 1 }, { t_long, 2 }, { t_noise, 0 }, { t_noise, 1 }, { t_short, 0 }, { t_short, 1 },
        { t_gaps, 0 }, { t_gaps, 1 }, { t_alien, 0 }, { t_alien, 1 }, { t_alien, 2 }, { t_alien, 3 }, { t_both, 0 },
        { t_starts, 0 },
    };
    int n = (int)(sizeof c / sizeof *c), only = t_case_arg(argc, argv, n), k;
    for (k = 1; k <= n; k++) if (T_CASE(only, k)) c[k - 1].f(c[k - 1].part);
    T_REPORT("test_fpump");
}
