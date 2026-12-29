/* modem/v34up (audit Task 24): p34d's data path was its own, without the
 * non-linear decoder and encoder that v34dx's had; both now run v34up_data,
 * which has them. With cfg.nonlinear == 0 (all p34d asks for) they must
 * return their input for every point, and the shared scaling must be p34d's
 * old one (kept here verbatim) for every gain p34d's rates give. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/v34up.h"
#include "../modem/v34dx.h"
#include "../modem/v34mod.h"
#include "../modem/v34sr.h"
#include "../modem/pcmenc.h"
#include "../v90/v90_pcm.h"

static uint64_t rs = 0x9e3779b97f4a7c15u;
static uint64_t rnd64(void)
{
    rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17;
    return rs;
}

/* p34d.c's RX_DATA scaling before v34up, verbatim */
static v34_pt_t old_in(int32_t zr, int32_t zi, int64_t g)
{
    v34_pt_t in;
    int32_t vr = (int32_t)(((int64_t)zr * 512) / g), vi = (int32_t)(((int64_t)zi * 512) / g);
    if (vr > 32767) vr = 32767;
    if (vr < -32768) vr = -32768;
    if (vi > 32767) vi = 32767;
    if (vi < -32768) vi = -32768;
    in.re = (int16_t)vr; in.im = (int16_t)vi;
    return in;
}

static v34up_t up;

/* one received point through both: 1 if they differ */
static int scale_differs(int32_t zr, int32_t zi, const v34_pt_t *tent)
{
    v34_pt_t a = old_in(zr, zi, up.gain), b;
    int32_t dr0, di0, dr1, di1;
    up.rx.zr = zr; up.rx.zi = zi;
    b = v34up_scale_in(&up);
    if (a.re != b.re || a.im != b.im) return 1;
    /* back: p34d took the decision as it was; v34up_data encodes it first */
    dr0 = (int32_t)(((int64_t)tent->re * up.gain) / 512); di0 = (int32_t)(((int64_t)tent->im * up.gain) / 512);
    v34up_scale_out(&up, v34_nl_encode(&up.par, *tent), &dr1, &di1);
    return dr0 != dr1 || di0 != di1;
}

/* PP and TRN of our transmitter, through G.711 alone: the receiver's error
 * over 1024 symbols from the first block of 64 at 2800 or later, dB, with these flags of v34up_known; *mean:
 * v34up_trn_mean_db10 then */
static double start_db(int rate, int num, int den, int pre, int alaw, unsigned flags, double *mean)
{
    static v34up_t u;
    v34mod_t m; v34trn_t tt;
    double e = 0;
    int n = 0, first = -1, started = 0, known = 1, from = 2800;
    memset(&u, 0, sizeof u);
    (void)v34mod_init(&m, rate, num, den, pre, 3961, 0);
    qamrx_init(&u.rx, rate, num, den);
    v34trn_init(&tt, V34T_GPC); v34trn_init(&u.ref, V34T_GPC); v34_tdem_init(&u.tdem, V34_GPC, 4);
    for (;; n++) {
        int16_t y;
        if (v34mod_due(&m)) {
            int32_t re, im; int i = m.nsym - 256;
            if (i < 0) v34_s(m.nsym, 256, &re, &im);
            else if (i < V34_PP_LEN) v34_pp(i, &re, &im);
            else v34trn_next(&tt, &re, &im);
            if (i == 0) first = n;
            v34mod_put(&m, re, im);
        }
        y = (int16_t)v90_octet_linear(alaw, pcm_encode(alaw, v34mod_tick(&m)));
        if (!qamrx_tick(&u.rx, y)) {
            if (first < 0 || started || n != first) continue;
        } else if (started) {
            int i = u.rx.nsym - 1;
            if (known) { known = !v34up_known(&u, 512, flags); if (!known) from = i + 1 + (2800 - i - 1 + 63) / 64 * 64; }
            else (void)v34up_dec4(&u, QRX_EQ | QRX_CARRIER | QRX_TIMING | flags);
            if (i >= from) e += ((double)u.rx.er * u.rx.er + (double)u.rx.ei * u.rx.ei) / (2.0 * QRX_REF * QRX_REF);
            if (i == from + 1023) { *mean = v34up_trn_mean_db10(&u) / 10.0; return -10 * log10(e / 1024); }
            continue;
        } else qamrx_update(&u.rx, u.rx.zr, u.rx.zi, 0, 12);
        if (n == first) { qamrx_sync(&u.rx, v34mod_delay_q8(&m) - 256); started = 1; }
    }
}

int main(void)
{
    static const int syms[2] = { 3000, 3200 };
    long bad = 0, cfgs = 0;
    int s, k;
    int32_t a, b;
    printf("test_v34up: the shared V.34 upstream receiver\n");

    /* the non-linear decoder and encoder off: every point of the int16 grid
     * at step 16 comes back as it went in */
    {
        v34_cfg_t c;
        memset(&c, 0, sizeof c);
        c.symbol_rate = 3200; c.data_rate = 28800; c.trellis = V34_TRELLIS_16; c.scrambler = V34_GPA;
        CHECK_EQ_I(v34_params_init(&up.par, &c), 0);
        CHECK_EQ_I(up.par.cfg.nonlinear, 0);
        for (a = -32768; a <= 32767; a += 16)
            for (b = -32768; b <= 32767; b += 16) {
                v34_pt_t x, y, z;
                x.re = (int16_t)a; x.im = (int16_t)b;
                y = v34_nl_decode(&up.par, x); z = v34_nl_encode(&up.par, x);
                bad += y.re != x.re || y.im != x.im || z.re != x.re || z.im != x.im;
            }
        printf("  v34_nl_decode / v34_nl_encode, nonlinear 0, 4096 x 4096 points: %ld differ\n", bad);
        CHECK_EQ_I(bad, 0);
    }

    /* p34d's every rate (as upstream_start: 16 states, linear): the scaling
     * in and back out against p34d's old code */
    bad = 0;
    for (s = 0; s < 2; s++)
        for (k = 0; k < 13; k++) {
            v34_cfg_t c;
            int i;
            memset(&c, 0, sizeof c);
            c.symbol_rate = (uint16_t)syms[s]; c.data_rate = (uint16_t)(4800 + 2400 * k);
            c.trellis = V34_TRELLIS_16; c.expanded = 0; c.nonlinear = 0; c.scrambler = V34_GPA;
            if (v34up_data_begin(&up, &c, NULL, NULL) != 0) continue;
            cfgs++;
            for (i = 0; i < 200000; i++) {
                v34_pt_t t;
                int64_t vr = (int64_t)(rnd64() >> 32) - 2147483648, vi = (int64_t)(rnd64() >> 32) - 2147483648;
                int sh = (int)(rnd64() & 31);
                /* every magnitude */
                int32_t zr = (int32_t)(vr / ((int64_t)1 << sh)), zi = (int32_t)(vi / ((int64_t)1 << ((sh + (int)(rnd64() & 7)) & 31)));
                t.re = (int16_t)((int32_t)(rnd64() >> 48) - 32768); t.im = (int16_t)((int32_t)(rnd64() >> 48) - 32768);
                bad += scale_differs(zr, zi, &t);
            }
            {
                v34_pt_t t;
                t.re = 32767; t.im = -32768;
                bad += scale_differs(INT32_MAX, INT32_MIN, &t) + scale_differs(0, -1, &t);
            }
        }
    printf("  scaling in and out, %ld rate configurations x 200000 points: %ld differ\n", cfgs, bad);
    CHECK(cfgs >= 20);
    CHECK_EQ_I(bad, 0);

    /* B1's verdict (v34up_b1_ok, 0.8.16): the whole frame passing passes
     * whatever the error; a prefix of half the frame or more passing passes
     * only with the error within the rate's limit (a short B1 on a clean
     * line: dmrt-11's error 11, limit 46); none fails */
    {
        static const struct { uint8_t ok; int32_t mse, lim; int want; } V[] = {
            { 15, 5000, 46, 1 },    /* the whole frame: as up to 0.8.15 */
            { 14,   11, 46, 1 },    /* D-Modem of 2026-11, dmrt-11 */
            { 14,   46, 46, 1 },    /* at the limit */
            { 14,   47, 46, 0 },    /* over it: a B1 garbled late by the line */
            { 14,   92, 48, 0 },    /* test_echo_search, noise (simulation) */
            {  8,    0, 29, 1 },    /* half the frame, a clean line */
            {  0,    0, 29, 0 },    /* no prefix passed */
        };
        unsigned i;
        memset(&up, 0, sizeof up);
        up.par.map.P = 15;
        for (i = 0; i < sizeof V / sizeof V[0]; i++) {
            up.vrx.b1_ok = V[i].ok; up.rx.mse = V[i].mse; up.mse_limit = V[i].lim;
            CHECK_EQ_I(v34up_b1_ok(&up), V[i].want);
        }
        printf("  B1 verdicts: %u cases\n", i);
    }
    /* a start-up with the step by the symbols seen (V34UP_START) leaves less
     * error than the fixed changes, at every symbol rate, filter and law */
    {
        static const int R[4][3] = { { 2400, 3, 4 }, { 3000, 3, 5 }, { 3200, 4, 7 }, { 3429, 4, 7 } };
        int r, pre, al;
        for (r = 0; r < 4; r++) for (al = 0; al < 2; al++) for (pre = 0; pre <= 10; pre += 5) {
            double mean, was = start_db(R[r][0], R[r][1], R[r][2], pre, al, 0, &mean), db = start_db(R[r][0], R[r][1], R[r][2], pre, al, V34UP_START, &mean);
            printf("  start-up, %d symbols/s, %s, filter %2d: %.2f dB, with fixed changes %.2f\n", R[r][0], al ? "A-law" : "mu-law", pre, db, was);
            CHECK(db > was);
            CHECK(fabs(mean - db) < 0.11);      /* the same symbols, in steps of 0.1 dB */
        }
    }
    /* the rate rule: 33600 from its own limit on, at the start and in data mode; every other rate by
     * 3 dB per bit per symbol; never less for more SNR; Phase 2's projection says the same of 33600 */
    {
        static const int R[4] = { 2400, 3000, 3200, 3429 };
        int r, z, snr;
        for (r = 0; r < 4; r++) for (z = 0; z < 2; z++) {
            int zero = z ? V34DX_SNR0_DB10 - V34DX_RAISE_DB10 : V34DX_SNR0_DB10, last = -1000, wrong = 0;
            for (snr = 0; snr <= 600; snr++) {
                int n = v34dx_rate(snr, R[r], zero), o = v34up_rate_from(snr, R[r], zero);
                if (R[r] == 3429) {
                    wrong += (n >= 14) != (snr >= V34DX_33600_DB10) || (n < 13 && n != o);
                    wrong += (v34dx_rate16(snr, R[r], zero) >> 4 >= 14) != (n >= 14);
                } else wrong += n != o;
                wrong += n < last;
                last = n;
            }
            CHECK_EQ_I(wrong, 0);
        }
    }
    T_REPORT("test_v34up");
}
