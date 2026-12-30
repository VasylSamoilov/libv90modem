/* Echo canceller. See ec.h. */
#include <string.h>
#include "compiler.h"
#include "ec.h"
#include "probe.h"

typedef char ec_ntap_by_8[EC_NTAP % 8 == 0 ? 1 : -1];

void ec_init(ec_t *e)
{
    int i;
    for (i = 0; i < 2 * EC_NTAP; i++) e->x[i] = 0;
    for (i = 0; i < EC_NTAP; i++) e->h[i] = 0;
    e->pos = 0; e->energy = 0;
}

/* NLMS: h += mu * err * x / energy. err/energy is tiny, so carry it with 40
 * fractional bits and drop 16 after the product (h is Q24).
 *
 * err * 2^40 fits int64 only for |err| < 2^23. A real echo leaves an error
 * of at most a few times 2^15; taps that a hostile caller drove to a large
 * gain, then a loud transmit, give one up to about 2^29 (96 taps of
 * 2^31 against 2^15, >> 24). So err is held to +-(2^23 - 1) here (the
 * returned error is held to 16 bits anyway): no change below that, and a
 * full-size step in the right direction above it. With energy > 65536 =
 * 2^16, |x[i]| / energy < 2^-8 (x[i]^2 <= energy), so |g * x[i]| <
 * |err| * 2^32 < 2^55.
 *
 * Each tap saturates at the int32 range (a gain of 128): a caller can make
 * the echo look louder than that (security pass, I1: a small UINFO, then a
 * loud TRN1d of its own), and the sum would overflow. The sum is in int64;
 * it is only clamped when it leaves int32, so every update that fitted
 * before gives the same tap. */
#define EC_ERR_MAX (((int32_t)1 << 23) - 1)
static void step(int32_t *taps, const int16_t *x, int ntap, int64_t energy, int32_t err, int mu_shift)
{
    int64_t g, half;
    int i;
    if (err > EC_ERR_MAX) err = EC_ERR_MAX;
    if (err < -EC_ERR_MAX) err = -EC_ERR_MAX;
    g = (int64_t)err * ((int64_t)1 << 40) / energy;
    half = (int64_t)1 << (15 + mu_shift);
    for (i = 0; i < ntap; i++) {
        int64_t h = taps[i] + ((g * x[i] + half) >> (16 + mu_shift));
        if (h > INT32_MAX) h = INT32_MAX;
        if (h < INT32_MIN) h = INT32_MIN;
        taps[i] = (int32_t)h;
    }
}

V90M_HOT static void update(ec_t *e, const int16_t *x, int32_t err, int mu_shift)
{
    step(e->h, x, EC_NTAP, e->energy, err, mu_shift);
}

V90M_HOT int16_t ec_tick(ec_t *e, int16_t tx, int16_t rx, int mu_shift)
{
    const int16_t *x;
    int64_t acc = 0;
    int32_t err;
    int i, old;

    /* slide the history: the oldest sample leaves the energy sum */
    if (--e->pos < 0) e->pos = EC_NTAP - 1;
    old = e->x[e->pos];
    e->energy += (int64_t)tx * tx - (int64_t)old * old;
    e->x[e->pos] = e->x[e->pos + EC_NTAP] = tx;
    x = &e->x[e->pos];

    /* sixteen taps a pass (EC_NTAP is a multiple of 16): the same sum. On
     * ARMv5 a tap is a load of each and a multiply-accumulate; the more a
     * pass, the thinner the loop's own instructions are spread */
    for (i = 0; i < EC_NTAP; i += 16)
    {
        acc += (int64_t)e->h[i] * x[i]; acc += (int64_t)e->h[i + 1] * x[i + 1];
        acc += (int64_t)e->h[i + 2] * x[i + 2]; acc += (int64_t)e->h[i + 3] * x[i + 3];
        acc += (int64_t)e->h[i + 4] * x[i + 4]; acc += (int64_t)e->h[i + 5] * x[i + 5];
        acc += (int64_t)e->h[i + 6] * x[i + 6]; acc += (int64_t)e->h[i + 7] * x[i + 7];
        acc += (int64_t)e->h[i + 8] * x[i + 8]; acc += (int64_t)e->h[i + 9] * x[i + 9];
        acc += (int64_t)e->h[i + 10] * x[i + 10]; acc += (int64_t)e->h[i + 11] * x[i + 11];
        acc += (int64_t)e->h[i + 12] * x[i + 12]; acc += (int64_t)e->h[i + 13] * x[i + 13];
        acc += (int64_t)e->h[i + 14] * x[i + 14]; acc += (int64_t)e->h[i + 15] * x[i + 15];
    }
    err = rx - (int32_t)((acc + (1 << 23)) >> 24);

    if (mu_shift >= 0 && e->energy > 65536) update(e, x, err, mu_shift);
    if (err > 32767) err = 32767;
    if (err < -32768) err = -32768;
    return (int16_t)err;
}

V90M_HOT void ec_adapt(ec_t *e, int32_t err, int mu_shift)
{
    const int16_t *x = &e->x[e->pos];
    if (mu_shift >= 0 && e->energy > 65536) update(e, x, err, mu_shift);
}

int32_t ec_track_inv(const ec_t *e)
{
    return e->energy > 65536 ? (int32_t)(((int64_t)1 << 40) / e->energy) : 0;
}

/* step() without its division and its 64-bit clamp, which on an ARMv5 were
 * most of it. inv < 2^24, so |g| < 2^39; held to 2^33 (a residual of 512 at
 * the least energy, far more at any real one) a tap moves by less than 2^30.
 * A tap beyond 2^30, a gain of 64, stays as it is: no line has one. */
void ec_track(ec_t *e, int first, const int16_t *x, int32_t err, int32_t inv, int mu_shift)
{
    const int64_t most = ((int64_t)1 << 33) - 4;
    int32_t *h = e->h + first;
    int64_t g = (int64_t)err * inv;
    int32_t g32, half;
    int i, sh = 16 + mu_shift - 2;
    if (g > most) g = most;
    if (g < -most) g = -most;
    g32 = (int32_t)(g >> 2);
    half = (int32_t)1 << (sh - 1);
    for (i = 0; i < EC_TRACK; i++)
        if (h[i] < (1 << 30) && h[i] > -(1 << 30)) h[i] += (int32_t)(((int64_t)g32 * x[i] + half) >> sh);
}

int ec_peak(const ec_t *e)
{
    int64_t best = 0;
    int i, at = -1;
    for (i = 0; i < EC_NTAP; i++) {
        int64_t v = e->h[i] < 0 ? -(int64_t)e->h[i] : e->h[i];
        if (v > best) { best = v; at = i; }
    }
    return at;
}

V90M_HOT int64_t ec_norm(const ec_t *e)
{
    int64_t n = 0;
    int i;
    for (i = 0; i < EC_NTAP; i++) n += (int64_t)e->h[i] * e->h[i] >> 6;
    return n;
}

void ec_reline(ec_t *e, const int16_t *x)
{
    int k;
    e->energy = 0;
    for (k = 0; k < EC_NTAP; k++) {
        int i = (e->pos + k) % EC_NTAP;
        e->x[i] = e->x[i + EC_NTAP] = x[k];
        e->energy += (int64_t)x[k] * x[k];
    }
}

int ec_loss_db10(const ec_t *e)
{
    int64_t n = ec_norm(e);
    return n > 0 ? probe_db10((int64_t)1 << 42, n) : -1;
}

void ec_tail_init(ec_t *e, ec_tail_t *t)
{
    ec_init(e);
    t->g[0] = t->g[1] = t->dc = 0;
}

#ifdef P34D_TRACE
extern int trace_no_offset;      /* tools/trace.c: v90m-replay -O */
#endif

/* One low-pass with its pole at 1 - 2^-sh; returns the input through the
 * all-pass of the same pole. |state| < 3^3 * 32124 * 2^9 * 4 < 2^31 at the
 * end of three all-passes */
static int32_t allpass(int32_t *s, int32_t in, int sh)
{
    int32_t s0 = *s, s1 = s0 - (s0 >> sh) + in;
    *s = s1;
    return s0 - s1 + (s1 >> sh);
}

/* (inline: ec_tail_tick, m NULL, then costs what it did without the second pair) */
V90M_HOT static inline int16_t tail_tick(ec_t *e, ec_tail_t *t, ec_tail2_t *m, int16_t tx, int16_t far, int16_t rx, int mu_shift, int offset)
{
    int32_t u1, u2, u3 = 0, u4 = 0, err = ec_tick(e, tx, rx, -1);
#ifdef P34D_TRACE
    if (trace_no_offset) offset = 0;
#endif
    t->s[0] += far - (t->s[0] >> 7);
    t->s[1] += far - (t->s[1] >> 8);
    u1 = t->s[0] >> 5; u2 = t->s[1] >> 6;
    err -= (int32_t)(((int64_t)t->g[0] * u1 + (int64_t)t->g[1] * u2 + 32768) >> 16);
    err -= (t->dc + 2048) >> 12;
    if (m) {
        int32_t v = allpass(&m->s[1], allpass(&m->s[0], (int32_t)far * 4, 7), 8);
        (void)allpass(&m->s[3], allpass(&m->s[2], v, 6), 9);
        /* sqrt(1 - a^2) of each pole a, Q16: the outputs have the input's power */
        u3 = (int32_t)(((int64_t)m->s[2] * 11540) >> 18);
        u4 = (int32_t)(((int64_t)m->s[3] * 4094) >> 18);
        err -= (int32_t)(((int64_t)m->w[0] * u3 + (int64_t)m->w[1] * u4 + (1 << 23)) >> 24);
    }
    t->pw += ((int64_t)u1 * u1 + (int64_t)u2 * u2 - t->pw) >> 10;
    if (mu_shift >= 0) {
        if (offset) t->dc += err * (mu_shift ? 4 : 32);     /* steps of 1/1024 and 1/128 */
        ec_adapt(e, err, mu_shift);
        if (t->pw > 4096) {
            t->g[0] += (int32_t)((int64_t)err * u1 * 1024 / t->pw);
            t->g[1] += (int32_t)((int64_t)err * u2 * 1024 / t->pw);
        }
        if (m && m->on && e->energy > 65536) {
            int64_t g = (int64_t)err * (1 << 24) / (e->energy / EC_NTAP);
            m->w[0] += (int32_t)((g * u3) >> 8);
            m->w[1] += (int32_t)((g * u4) >> 8);
        }
    }
    return (int16_t)(err > 32767 ? 32767 : err < -32767 ? -32767 : err);
}

V90M_HOT int16_t ec_tail_tick(ec_t *e, ec_tail_t *t, int16_t tx, int16_t far, int16_t rx, int mu_shift, int offset)
{
    return tail_tick(e, t, NULL, tx, far, rx, mu_shift, offset);
}

int16_t ec_tail2_tick(ec_t *e, ec_tail_t *t, ec_tail2_t *m, int16_t tx, int16_t far, int16_t rx, int mu_shift, int offset)
{
    return tail_tick(e, t, m, tx, far, rx, mu_shift, offset);
}

void ec_keep(ec_keep_t *k, const ec_t *e, const ec_tail_t *t, const ec_tail2_t *m)
{
    memcpy(k->h, e->h, sizeof k->h);
    k->g[0] = t->g[0]; k->g[1] = t->g[1]; k->dc = t->dc;
    k->w[0] = m->w[0]; k->w[1] = m->w[1];
}

void ec_back(const ec_keep_t *k, ec_t *e, ec_tail_t *t, ec_tail2_t *m)
{
    memcpy(e->h, k->h, sizeof k->h);
    t->g[0] = k->g[0]; t->g[1] = k->g[1]; t->dc = k->dc;
    m->w[0] = k->w[0]; m->w[1] = k->w[1];
}
