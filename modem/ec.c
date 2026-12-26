/* Echo canceller. See ec.h. */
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
 * |err| * 2^32 < 2^55. ec_track's reference is a few samples older than the
 * energy: then |g| < 2^47 and |x[i]| <= 2^15 give 2^62.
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

static void update(ec_t *e, const int16_t *x, int32_t err, int mu_shift)
{
    step(e->h, x, EC_NTAP, e->energy, err, mu_shift);
}

int16_t ec_tick(ec_t *e, int16_t tx, int16_t rx, int mu_shift)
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

    /* eight taps a pass (EC_NTAP is a multiple of 8): the same sum. On
     * ARMv5 a tap is a load of each and a multiply-accumulate; eight a pass
     * spread the loop's three instructions thinner than four (3.5 per tap,
     * not 4) */
    for (i = 0; i < EC_NTAP; i += 8)
    {
        acc += (int64_t)e->h[i] * x[i]; acc += (int64_t)e->h[i + 1] * x[i + 1];
        acc += (int64_t)e->h[i + 2] * x[i + 2]; acc += (int64_t)e->h[i + 3] * x[i + 3];
        acc += (int64_t)e->h[i + 4] * x[i + 4]; acc += (int64_t)e->h[i + 5] * x[i + 5];
        acc += (int64_t)e->h[i + 6] * x[i + 6]; acc += (int64_t)e->h[i + 7] * x[i + 7];
    }
    err = rx - (int32_t)((acc + (1 << 23)) >> 24);

    if (mu_shift >= 0 && e->energy > 65536) update(e, x, err, mu_shift);
    if (err > 32767) err = 32767;
    if (err < -32768) err = -32768;
    return (int16_t)err;
}

void ec_adapt(ec_t *e, int32_t err, int mu_shift)
{
    const int16_t *x = &e->x[e->pos];
    if (mu_shift >= 0 && e->energy > 65536) update(e, x, err, mu_shift);
}

void ec_track(ec_t *e, int first, const int16_t *x, int32_t err, int mu_shift)
{
    if (e->energy > 65536) step(e->h + first, x, EC_TRACK, e->energy, err, mu_shift);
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

int64_t ec_norm(const ec_t *e)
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

int16_t ec_tail_tick(ec_t *e, ec_tail_t *t, int16_t tx, int16_t far, int16_t rx, int mu_shift, int offset)
{
    int32_t u1, u2, err = ec_tick(e, tx, rx, -1);
#ifdef P34D_TRACE
    if (trace_no_offset) offset = 0;
#endif
    t->s[0] += far - (t->s[0] >> 7);
    t->s[1] += far - (t->s[1] >> 8);
    u1 = t->s[0] >> 5; u2 = t->s[1] >> 6;
    err -= (int32_t)(((int64_t)t->g[0] * u1 + (int64_t)t->g[1] * u2 + 32768) >> 16);
    err -= (t->dc + 2048) >> 12;
    t->pw += ((int64_t)u1 * u1 + (int64_t)u2 * u2 - t->pw) >> 10;
    if (mu_shift >= 0) {
        if (offset) t->dc += err * (mu_shift ? 4 : 32);     /* steps of 1/1024 and 1/128 */
        ec_adapt(e, err, mu_shift);
        if (t->pw > 4096) {
            t->g[0] += (int32_t)((int64_t)err * u1 * 1024 / t->pw);
            t->g[1] += (int32_t)((int64_t)err * u2 * 1024 / t->pw);
        }
    }
    return (int16_t)(err > 32767 ? 32767 : err < -32767 ? -32767 : err);
}
