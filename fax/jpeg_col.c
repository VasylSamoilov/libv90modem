/* The fax JPEG coder's arithmetic: colour (T.42, T.4 E.6.4 to E.6.7) and the
 * DCT (T.81 A.3.3). Everything in 32 bits but the products noted. */
#include <string.h>
#include "jpeg_priv.h"

/* ---- colour ---- */

#define F_LINEAR 9039                   /* 16/116, Q16 */

/* Appendix II of T.42: f(t) = t^(1/3), a straight line under 0.008856. t:
 * 2^30 for 1, f: Q16. The table has the root from 1/8 to 1; below, eight
 * times t has twice the root */
static int32_t lab_f(uint32_t t)
{
    int sh = 0, i;
    int32_t f, frac;
    if (t <= 9509058) return F_LINEAR + (int32_t)(((t >> 6) * 7974 + (1u << 17)) >> 18);
    while (t < 1ul << 27) { t <<= 3; sh++; }
    t -= 1ul << 27;
    i = (int)(t >> 22);
    if (i > 223) { i = 223; t = (224ul << 22) - 1; }
    frac = (int32_t)(t >> 7 & 0x7fff);
    f = 32768 + jpeg_cbrt[i] + (((jpeg_cbrt[i+1] - jpeg_cbrt[i]) * frac + (1 << 14)) >> 15);
    return sh ? (f + (1 << (sh - 1))) >> sh : f;
}

/* the inverse, for f within 0 to 1.2: Q16 both */
static int32_t lab_t(int32_t f)
{
    uint32_t h = (uint32_t)f >> 1, h2;
    int32_t t;
    if (f <= 13559) return f <= F_LINEAR ? 0 : (int32_t)(((uint32_t)(f - F_LINEAR) * 8416u + (1u << 15)) >> 16);
    h2 = (h * h + (1u << 15)) >> 16;
    t = (int32_t)((h2 * h + (1u << 12)) >> 13);
    return t > 81920 ? 81920 : t;       /* 1.25: no colour of sRGB comes near */
}

static int clamp(int32_t v, int max) { return v < 0 ? 0 : v > max ? max : (int)v; }

/* the sRGB value nearest to v in linear light */
static uint8_t gamma8(int32_t v)
{
    int lo = 0, hi = 255;
    if (v <= 0) return 0;
    if (v >= 65535) return 255;
    while (hi - lo > 1) {               /* jpeg_linear[lo] <= v < jpeg_linear[hi] */
        int m = (lo + hi) >> 1;
        if (jpeg_linear[m] <= v) lo = m; else hi = m;
    }
    return (uint8_t)(v - jpeg_linear[lo] < jpeg_linear[hi] - v ? lo : hi);
}

/* the matrix for an illuminant; 0: not one that T.4 knows */
static int from_white(const uint8_t illum[4], int16_t m[9])
{
    int i, j, t;
    for (i = 0; i < 8; i++)
        if (!memcmp(illum, jpeg_illum[i], 4)) {
            memcpy(m, jpeg_from_illum[i], 9 * sizeof *m);
            return 1;
        }
    if (illum[0] != 'C' || illum[1] != 'T') return 0;
    t = illum[2] << 8 | illum[3];
    if (t < jpeg_temp[0]) t = jpeg_temp[0];
    if (t > jpeg_temp[JPEG_TEMPS-1]) t = jpeg_temp[JPEG_TEMPS-1];
    for (i = 0; i < JPEG_TEMPS - 2 && t > jpeg_temp[i+1]; i++) ;
    for (j = 0; j < 9; j++) {
        int32_t a = jpeg_from_temp[i][j], b = jpeg_from_temp[i+1][j];
        m[j] = (int16_t)(a + (b - a) * (t - jpeg_temp[i]) / (jpeg_temp[i+1] - jpeg_temp[i]));
    }
    return 1;
}

int jpeg_illum_known(const uint8_t illum[4])
{
    int16_t m[9];
    return from_white(illum, m);
}

/* T.42 6.2.1.3: N = L* (2^bits - 1) / range + offset, the offset given for 8
 * bits (T.4 E.6.6). To decode, mul is what one step adds to f(Y/Yn), and to
 * f(X/Xn) and f(Z/Zn) from it, in Q28: 1/116 of L*, 1/500 of a*, 1/200 of b* */
int jpeg_col_init(jpeg_col_t *c, jpeg_space space, int colour, int bits, const int16_t gamut[6],
                  const uint8_t illum[4], int decode)
{
    static const int16_t part[3] = { 116, 500, 200 };
    int i, max = (1 << bits) - 1;
    memset(c, 0, sizeof *c);
    c->space = space;
    c->colour = colour;
    c->bits = bits;
    if (space != JPEG_LAB) return 0;
    for (i = 0; i < (colour ? 3 : 1); i++) {
        int32_t range = gamut[2*i+1];
        if (range <= 0) return JPEG_EDATA;
        c->off[i] = gamut[2*i] * (1 << (bits - 8));
        c->mul[i] = decode ? (int32_t)((((int64_t)range << 28) + max * part[i] / 2) / (max * part[i]))
                           : (((int32_t)max << 16) + range / 2) / range;
    }
    return from_white(illum, c->from) ? 0 : JPEG_EUNSUP;
}

int jpeg_col_octets(const jpeg_col_t *c)
{
    return (c->colour ? 3 : 1) * (c->space == JPEG_RAW && c->bits > 8 ? 2 : 1);
}

/* v in Q16 to steps, which may lie outside the range */
static int32_t steps(const jpeg_col_t *c, int i, int32_t v)
{
    return (int32_t)(((int64_t)v * c->mul[i] + ((int64_t)1 << 31)) >> 32) + c->off[i];
}

/* a* and b*, v[1] and v[2], for a colour that the range does not hold: T.42's
 * own ends at a b* of -75, and sRGB's blue is at -112. Cut off alone, one of
 * them turns the hue (blue to violet); so both shrink by what the worse one
 * needs, and the colour is paler. L* stays: moving it measured worse */
static void paler(const jpeg_col_t *c, int32_t v[3])
{
    int i, max = (1 << c->bits) - 1;
    int64_t s = 65536;
    for (i = 1; i < 3; i++) if (c->off[i] < 0 || c->off[i] > max) return;   /* not even grey is in it */
    for (i = 1; i < 3; i++) {
        int32_t n = steps(c, i, v[i]);
        int64_t part;
        if (n >= 0 && n <= max) continue;
        /* half a step at the least is below the line, so it is not 0 */
        part = (int64_t)((n < 0 ? 0 : max) - c->off[i]) * ((int64_t)1 << 32) / ((int64_t)v[i] * c->mul[i] / 65536);
        if (part < s) s = part;
    }
    for (i = 1; i < 3; i++) v[i] = (int32_t)((v[i] * s + 32768) >> 16);
}

void jpeg_col_in(const jpeg_col_t *c, const uint8_t *px, int n[3])
{
    int i, k = c->colour ? 3 : 1;
    if (c->space == JPEG_RAW) {
        for (i = 0; i < k; i++) n[i] = c->bits > 8 ? (px[2*i] << 8 | px[2*i+1]) & 0xfff : px[i];
    } else if (c->space == JPEG_YCC) {
        int32_t r = px[0], g, b;
        n[0] = px[0];
        if (!c->colour) return;
        g = px[1]; b = px[2];
        n[0] = (int)((19595 * r + 38470 * g + 7471 * b + 32768) >> 16);
        n[1] = clamp((-11056 * r - 21712 * g + 32768 * b + (128l << 16) + 32768) >> 16, 255);
        n[2] = clamp((32768 * r - 27440 * g - 5328 * b + (128l << 16) + 32768) >> 16, 255);
    } else if (!c->colour) {
        n[0] = clamp(steps(c, 0, 116 * lab_f((uint32_t)jpeg_linear[px[0]] << 14) - (16l << 16)), (1 << c->bits) - 1);
    } else {
        uint32_t r = jpeg_linear[px[0]], g = jpeg_linear[px[1]], b = jpeg_linear[px[2]];
        const int16_t *m = jpeg_to_d50;
        int32_t f[3], v[3];
        int max = (1 << c->bits) - 1;
        for (i = 0; i < 3; i++, m += 3)
            f[i] = lab_f(r * (uint32_t)m[0] + g * (uint32_t)m[1] + b * (uint32_t)m[2]);
        v[0] = 116 * f[1] - (16l << 16);
        v[1] = 500 * (f[0] - f[1]);
        v[2] = 200 * (f[1] - f[2]);
        for (i = 0; i < 3; i++) n[i] = steps(c, i, v[i]);
        if (n[1] < 0 || n[1] > max || n[2] < 0 || n[2] > max) {
            paler(c, v);
            for (i = 1; i < 3; i++) n[i] = steps(c, i, v[i]);
        }
        for (i = 0; i < 3; i++) n[i] = clamp(n[i], max);
    }
}

/* steps to f, Q16; within +-2^30 whatever the page says */
static int32_t part_of(const jpeg_col_t *c, int i, int n)
{
    int64_t v = ((int64_t)(n - c->off[i]) * c->mul[i] + (1 << 11)) >> 12;
    return v > 1 << 20 ? 1 << 20 : v < -(1 << 20) ? -(1 << 20) : (int32_t)v;
}

void jpeg_col_out(const jpeg_col_t *c, const int n[3], uint8_t *px)
{
    int i, k = c->colour ? 3 : 1;
    if (c->space == JPEG_RAW) {
        for (i = 0; i < k; i++) {
            if (c->bits > 8) *px++ = (uint8_t)(n[i] >> 8);
            *px++ = (uint8_t)n[i];
        }
    } else if (c->space == JPEG_YCC) {
        int32_t y = ((int32_t)n[0] << 16) + 32768, u, v;
        px[0] = (uint8_t)n[0];
        if (!c->colour) return;
        u = n[1] - 128; v = n[2] - 128;
        px[0] = (uint8_t)clamp((y + 91881 * v) >> 16, 255);
        px[1] = (uint8_t)clamp((y - 22554 * u - 46802 * v) >> 16, 255);
        px[2] = (uint8_t)clamp((y + 116130 * u) >> 16, 255);
    } else {
        int32_t f[3], t[3];
        const int16_t *m = c->from;
        f[1] = F_LINEAR + part_of(c, 0, n[0]);
        if (!c->colour) { px[0] = gamma8(lab_t(clamp(f[1], 78643))); return; }
        f[0] = f[1] + part_of(c, 1, n[1]);
        f[2] = f[1] - part_of(c, 2, n[2]);
        for (i = 0; i < 3; i++) t[i] = lab_t(clamp(f[i], 78643));
        for (i = 0; i < 3; i++, m += 3)
            px[i] = gamma8((m[0] * t[0] + m[1] * t[1] + m[2] * t[2] + 2048) >> 12);
    }
}

/* ---- the DCT ----
 * Rows, then columns, each by the 8 x 8 matrix C(k)/2 cos((2x + 1) k pi/16)
 * with its even and odd halves taken apart. In Q14 the matrix' elements are
 * 8192 cos(k pi/16); such a transform makes nothing more than 2.83 times
 * larger. Between the two passes `extra` more bits are kept. */
enum { C1 = 8035, C2 = 7568, C3 = 6811, C4 = 5793, C5 = 4551, C6 = 3135, C7 = 1598 };

static int32_t down(int32_t v, int n) { return (v + ((int32_t)1 << (n - 1))) >> n; }

/* 6 for samples to +-128, 2 for +-2048: 16 bits hold what is between */
static int extra_of(int bits) { return bits > 8 ? 2 : 6; }

static int16_t sat(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }

static void fwd8(const int16_t *x, int d, int32_t X[8])
{
    int32_t s0 = x[0] + x[7*d], s1 = x[d] + x[6*d], s2 = x[2*d] + x[5*d], s3 = x[3*d] + x[4*d];
    int32_t d0 = x[0] - x[7*d], d1 = x[d] - x[6*d], d2 = x[2*d] - x[5*d], d3 = x[3*d] - x[4*d];
    int32_t e0 = s0 + s3, e1 = s1 + s2, e2 = s1 - s2, e3 = s0 - s3;
    X[0] = C4 * (e0 + e1);
    X[4] = C4 * (e0 - e1);
    X[2] = C2 * e3 + C6 * e2;
    X[6] = C6 * e3 - C2 * e2;
    X[1] = C1 * d0 + C3 * d1 + C5 * d2 + C7 * d3;
    X[3] = C3 * d0 - C7 * d1 - C1 * d2 - C5 * d3;
    X[5] = C5 * d0 - C1 * d1 + C7 * d2 + C3 * d3;
    X[7] = C7 * d0 - C5 * d1 + C3 * d2 - C1 * d3;
}

static void back8(const int16_t *X, int d, int32_t x[8])
{
    int32_t a = C4 * (X[0] + X[4*d]), b = C4 * (X[0] - X[4*d]);
    int32_t c = C2 * X[2*d] + C6 * X[6*d], e = C6 * X[2*d] - C2 * X[6*d];
    int32_t e0 = a + c, e3 = a - c, e1 = b + e, e2 = b - e;
    int32_t o0 = C1 * X[d] + C3 * X[3*d] + C5 * X[5*d] + C7 * X[7*d];
    int32_t o1 = C3 * X[d] - C7 * X[3*d] - C1 * X[5*d] - C5 * X[7*d];
    int32_t o2 = C5 * X[d] - C1 * X[3*d] + C7 * X[5*d] + C3 * X[7*d];
    int32_t o3 = C7 * X[d] - C5 * X[3*d] + C3 * X[5*d] - C1 * X[7*d];
    x[0] = e0 + o0; x[7] = e0 - o0;
    x[1] = e1 + o1; x[6] = e1 - o1;
    x[2] = e2 + o2; x[5] = e2 - o2;
    x[3] = e3 + o3; x[4] = e3 - o3;
}

void jpeg_fdct(int16_t s[64], int32_t f[64], int bits)
{
    int32_t t[8];
    int i, j, x = extra_of(bits);
    for (i = 0; i < 64; i += 8) {
        fwd8(s + i, 1, t);
        for (j = 0; j < 8; j++) s[i+j] = sat(down(t[j], 14 - x));
    }
    for (i = 0; i < 8; i++) {
        fwd8(s + i, 8, t);
        for (j = 0; j < 8; j++) f[8*j+i] = down(t[j], 14 + x - 3);
    }
}

void jpeg_idct(const int16_t f[64], int16_t s[64], int bits, int only_dc)
{
    int32_t t[8];
    int16_t m[64];
    int i, j, x = extra_of(bits);
    if (only_dc) {
        int16_t v = (int16_t)down(C4 * sat(down(C4 * f[0], 14 - x)), 14 + x);
        for (i = 0; i < 64; i++) s[i] = v;
        return;
    }
    for (i = 0; i < 8; i++) {
        back8(f + i, 8, t);
        for (j = 0; j < 8; j++) m[8*j+i] = sat(down(t[j], 14 - x));
    }
    for (i = 0; i < 64; i += 8) {
        back8(m + i, 1, t);
        for (j = 0; j < 8; j++) s[i+j] = (int16_t)down(t[j], 14 + x);
    }
}
