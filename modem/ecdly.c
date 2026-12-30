/* Transmit history and echo delay measurement. See ecdly.h. */
#include <string.h>
#include "compiler.h"
#include "ecdly.h"

void ecdly_init(ecdly_t *d, int delay)
{
    memset(d, 0, sizeof *d);
    d->delay = delay > 0 ? delay : 0;
}

int ecdly_near_base(int rtd)
{
    int b = rtd + ECDLY_MAXLAG / 5 - ECDLY_MAXLAG;
    return b < 0 ? 0 : b > ECDLY_MAXBASE ? ECDLY_MAXBASE : b;
}

void ecdly_near(ecdly_t *d, int rtd) { d->base = ecdly_near_base(rtd); }

void ecdly_restart(ecdly_t *d)
{
    memset(d->win, 0, sizeof d->win);
    d->last = 0; d->n = 0; d->s_pos = 0; d->s_lag = 0; d->best = 0; d->best_lag = 0;
}

/* acc[0] += sum w[i] h[i + 1], acc[1] += sum w[i] h[i], i < n */
static V90M_INLINE_ALWAYS void corr2(const int16_t *w, const int16_t *h, int n, int64_t *acc)
{
    int64_t a = acc[0], b = acc[1];
    int32_t h0, h1;
    if (n <= 0) return;
    h0 = *h++;
    for (; n >= 4; n -= 4) {
        int32_t v = *w++;
        h1 = *h++; b += (int64_t)v * h0; a += (int64_t)v * h1; v = *w++;
        h0 = *h++; b += (int64_t)v * h1; a += (int64_t)v * h0; v = *w++;
        h1 = *h++; b += (int64_t)v * h0; a += (int64_t)v * h1; v = *w++;
        h0 = *h++; b += (int64_t)v * h1; a += (int64_t)v * h0;
    }
    for (; n > 0; n--) {
        int32_t v = *w++;
        h1 = *h++; b += (int64_t)v * h0; a += (int64_t)v * h1; h0 = h1;
    }
    acc[0] = a; acc[1] = b;
}

static void take(ecdly_t *d, int64_t acc)
{
    if (acc < 0) acc = -acc;
    if (acc > d->best && d->base + d->s_lag >= d->floor) { d->best = acc; d->best_lag = d->base + d->s_lag; }
    d->s_lag++;
}

static int search(ecdly_t *d)
{
    int k;
    /* two lags a pass, which share their loads: the older of the two reads
     * the history one sample further back */
    for (k = 0; k < ECDLY_STEP && d->s_lag <= ECDLY_MAXLAG; k += 2) {
        int64_t acc[2] = { 0, 0 };
        /* window sample i was received when pos was s_pos - ECDLY_WIN + 1 + i;
         * what we sent `lag` samples before it sits lag + 1 behind that write
         * position (the sample of the same tick is stored before the canceller runs) */
        int at = (d->s_pos - ECDLY_WIN - d->base - d->s_lag - 1) & (ECDLY_HIST - 1);
        int n = ECDLY_HIST - 1 - at;            /* pairs before the history's end */
        if (n >= ECDLY_WIN) corr2(d->win, d->hist + at, ECDLY_WIN, acc);
        else {
            corr2(d->win, d->hist + at, n, acc);
            acc[1] += (int32_t)d->win[n] * d->hist[ECDLY_HIST - 1];
            acc[0] += (int32_t)d->win[n] * d->hist[0];
            corr2(d->win + n + 1, d->hist, ECDLY_WIN - n - 1, acc);
        }
        take(d, acc[0]);
        if (d->s_lag <= ECDLY_MAXLAG) take(d, acc[1]);
    }
    if (d->s_lag <= ECDLY_MAXLAG) return 0;
    d->delay = d->best_lag > 8 ? d->best_lag - 8 : 0;
    return 1;
}

V90M_HOT int ecdly_measure(ecdly_t *d, int32_t k, int16_t rxs, int diff)
{
    const int32_t snap = ECDLY_MAXLAG + ECDLY_WIN;
    if (k == snap - ECDLY_WIN) {
        d->last = rxs;
    } else if (k > snap - ECDLY_WIN && k <= snap) {
        int32_t v = diff ? (int32_t)rxs - d->last : rxs;
        d->last = rxs;
        if (d->n < ECDLY_WIN) d->win[d->n++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        if (k == snap) { d->s_pos = d->pos; d->s_lag = 0; d->best = -1; }
    } else if (k > snap && d->s_lag <= ECDLY_MAXLAG) {
        return search(d);
    }
    return 0;
}
