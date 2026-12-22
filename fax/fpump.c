/* The fax pumps' entry points (fpump.h): the numbers of each mode, and the
 * receiver's way to V.21's or the pages' (fp_rx21.c, fp_rx.c). */
#include <stddef.h>
#include "fpump.h"

int fp_bitrate(fp_mode mode)
{
    static const uint16_t rate[FP_NMODES] = { 0, 300, 2400, 4800, 7200, 9600, 7200, 9600, 12000, 14400 };
    return mode > FP_NONE && mode < FP_NMODES ? rate[mode] : 0;
}

int fp_train_ms(fp_mode mode, int short_train)
{
    const fp_mod *m = fp_mod_of(mode);
    int n, baud;
    if (!m) return 0;
    baud = fp_shapes[m->shape].baud;
    n = fp_train_syms(m, short_train);
    if (m->fam == FP_FAM_V29) n += 48;          /* segment 1, the silence before it */
    return (n * 1000 + baud / 2) / baud;
}

void fp_bit(fp_rx_t *r, int hold, int bit)
{
    if (!hold) { if (r->put) r->put(r->user, bit & 1); return; }
    if (r->nheld >= 8 * FP_HELD) return;
    if (!(r->nheld & 7)) r->held[r->nheld >> 3] = 0;
    r->held[r->nheld >> 3] |= (uint8_t)((bit & 1) << (r->nheld & 7));
    r->nheld++;
}

void fp_release(fp_rx_t *r)
{
    int i, n = r->nheld;
    r->nheld = 0;
    for (i = 0; i < n; i++) fp_bit(r, 0, r->held[i >> 3] >> (i & 7));
}

void fp_rx_init(fp_rx_t *r, fp_mode mode, int short_train, int keep, fp_putbit_fn put, void *user)
{
    const fp_mod *m = fp_mod_of(mode), *was = keep ? fp_mod_of(r->mode) : NULL;
    r->mode = mode; r->state = FP_RX_WAIT;
    r->put = put; r->user = user;
    r->nheld = 0;
    if (m) fp_rxq_init(r, m, short_train != 0, was != NULL);
    else if (mode == FP_V21) fp_rx21_init(r);
}

fp_rxstate fp_rx_tick(fp_rx_t *r, int16_t x)
{
    if (r->state == FP_RX_LOST || r->state == FP_RX_FAILED) return r->state;
    if (r->mode == FP_V21) fp_rx21_tick(r, x);
    else if (fp_mod_of(r->mode)) fp_rxq_tick(r, x);
    return r->state;
}

/* 10 log10(a / b) in tenths of a dB, a and b > 0: the logarithm to base 2
 * in Q8 by repeated squaring, then times 100 log10(2) */
static int32_t log2_q8(uint64_t v)
{
    int32_t n = 0;
    uint32_t m;
    int i;
    while (v >= (uint64_t)1 << 32) { v >>= 1; n++; }
    m = (uint32_t)v;
    n += 31;
    while (!(m & 0x80000000u)) { m <<= 1; n--; }
    for (i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)m * m;
        n = n * 2;
        if (s >> 63) { n++; m = (uint32_t)(s >> 32); } else m = (uint32_t)(s >> 31);
    }
    return n;
}

int fp_rx_snr_db10(const fp_rx_t *r)
{
    int32_t e;
    if (!fp_mod_of(r->mode) || (r->state != FP_RX_DATA && r->state != FP_RX_LOST)) return -1;
    e = r->u.q.mse > 1 ? r->u.q.mse : 1;
    e = ((log2_q8(40 * 4096) - log2_q8((uint64_t)e)) * 1204) / 10240;     /* 30.103 / 256 */
    return e < 0 ? 0 : (int)e;
}

int fp_rx_level(const fp_rx_t *r)
{
    int64_t v;
    uint64_t root = 0, bit = (uint64_t)1 << 30, w;
    if (r->state == FP_RX_WAIT) return 0;
    if (r->mode == FP_V21) v = r->u.f.ref / 26;
    /* |y|^2 is twice the line's power, 256 times larger, less what the
     * receive filter takes: 1 - roll-off / 4, 15 / 16 and 7 / 8 */
    else if (fp_mod_of(r->mode)) v = r->u.q.level / (r->u.q.s->baud == 2400 ? 480 : 448);
    else return 0;
    for (w = v > 0 ? (uint64_t)v : 0; bit; bit >>= 1)
        if ((root + bit) * (root + bit) <= w) root += bit;
    return (int)root;
}
