/* Tests for the echo canceller. */
#include <string.h>
#include "test.h"
#include "../modem/ec.h"
#include "../sim/noise.h"

#define NH 40
static double hpath[NH];
static double hist[NH];

static double echo(double tx)
{
    double y = 0; int k;
    memmove(hist + 1, hist, sizeof(double) * (NH - 1));
    hist[0] = tx;
    for (k = 0; k < NH; k++) y += hpath[k] * hist[k];
    return y;
}

int main(void)
{
    static ec_t ec; rng_t rng;
    double pe = 0, pr = 0, erle;
    int i, k;

    /* an echo path: 5 samples of delay, then a decaying oscillation; about -12 dB */
    for (k = 0; k < NH; k++) hpath[k] = k < 5 ? 0 : 0.2 * cos(0.9 * (k - 5)) * exp(-(k - 5) / 6.0);
    memset(hist, 0, sizeof hist);
    rng_seed(&rng, 11);

    /* before training nothing is removed */
    ec_init(&ec);
    CHECK_EQ_I(ec_tick(&ec, 1000, 321, -1), 321);

    /* training on a two-level signal (like TRN1d), far end silent */
    ec_init(&ec);
    for (i = 0; i < 2040; i++) {
        int16_t tx = rng_uniform(&rng) < 0.5 ? -3000 : 3000;
        double e = echo(tx);
        int16_t out = ec_tick(&ec, tx, (int16_t)floor(e + 0.5), 0);
        if (i >= 1500) { pe += e * e; pr += (double)out * out; }
    }
    erle = 10 * log10(pe / (pr + 1e-9));
    printf("  ec: ERLE after 2040 samples of two-level training %.1f dB\n", erle);
    CHECK(erle > 40.0);

    /* frozen, multi-level transmit signal, far-end signal present: the far
     * signal comes through and the echo stays down */
    {
        double pfar = 0, perr = 0;
        for (i = 0; i < 8000; i++) {
            int16_t tx = (int16_t)(8000 * (rng_uniform(&rng) * 2 - 1));
            double e = echo(tx), far = 500 * rng_gauss(&rng);
            int16_t out = ec_tick(&ec, tx, (int16_t)floor(e + far + 0.5), -1);
            pfar += far * far; perr += (out - far) * (out - far);
        }
        printf("  ec: frozen, residual echo %.1f dB below the far signal\n", 10 * log10(pfar / perr));
        CHECK(10 * log10(pfar / perr) > 25.0);      /* echo was 13 dB ABOVE the far signal */
    }

    /* crawling adaptation under double talk follows a changed echo path
     * without being thrown by the far signal */
    {
        double pfar = 0, perr = 0;
        for (k = 5; k < NH; k++) hpath[k] *= 1.15;
        for (i = 0; i < 80000; i++) {
            int16_t tx = (int16_t)(8000 * (rng_uniform(&rng) * 2 - 1));
            double e = echo(tx), far = 500 * rng_gauss(&rng);
            int16_t out = ec_tick(&ec, tx, (int16_t)floor(e + far + 0.5), 7);
            if (i >= 60000) { pfar += far * far; perr += (out - far) * (out - far); }
        }
        printf("  ec: after a 15 %% path change, slow adaptation: residual %.1f dB below the far signal\n",
               10 * log10(pfar / perr));
        CHECK(10 * log10(pfar / perr) > 22.0);
    }

    /* a hostile caller (security pass, I1): it picks a small UINFO, so our
     * TRN1d is +-64, and sends a full-scale copy of it while it should be
     * silent. NLMS drives the canceller toward an echo gain of 512, which
     * Q24 taps cannot hold: they saturate at the largest gain (128), and
     * never wrap (signed overflow before the fix). Both the update in
     * ec_tick and ec_adapt (two cancellers in a row). */
    {
        uint32_t r = 1;
        int wrapped = 0, pass;
        for (pass = 0; pass < 2; pass++) {
            ec_init(&ec);
            for (i = 0; i < 4800; i++) {
                int16_t sg;
                r = r * 1664525u + 1013904223u;
                sg = (int16_t)((r >> 31) ? -1 : 1);
                if (pass == 0) (void)ec_tick(&ec, (int16_t)(64 * sg), (int16_t)(32767 * sg), i < 3000 ? 0 : 3);
                else ec_adapt(&ec, ec_tick(&ec, (int16_t)(64 * sg), (int16_t)(32767 * sg), -1), i < 3000 ? 0 : 3);
                if (i >= 200 && ec.h[0] <= 0) wrapped++;
            }
            CHECK_EQ_I(ec.h[0], INT32_MAX);
        }
        CHECK_EQ_I(wrapped, 0);
    }

    /* such taps, then a loud transmit: trained on a quiet DC (+27, energy
     * just over 2^16) against a full-scale one, the taps sum to a gain of
     * about 1200; frozen while our transmit goes to full scale, the
     * estimate reaches about 2^25, and the error at the next adaptation
     * is past 2^23, where err * 2^40 would leave int64 (signed overflow
     * before; UBSan). Then it adapts on, both ways in: the taps stay in
     * range and fall back toward the silent line. */
    {
        int64_t hsum = 0;
        int16_t out;
        int pass;
        for (pass = 0; pass < 2; pass++) {
            ec_init(&ec);
            for (i = 0; i < 3000; i++) (void)ec_tick(&ec, 27, 32767, 0);
            for (i = 0, hsum = 0; i < EC_NTAP; i++) hsum += ec.h[i];
            CHECK(hsum > (int64_t)1000 << 24);      /* a gain over 1000 */
            for (i = 0; i < EC_NTAP; i++) (void)ec_tick(&ec, 32767, 0, -1);
            if (pass == 0) out = ec_tick(&ec, 32767, 0, 0);
            else { out = ec_tick(&ec, 32767, 0, -1); ec_adapt(&ec, -33554432, 0); }
            CHECK_EQ_I(out, -32768);
            for (i = 0; i < 2000; i++) (void)ec_tick(&ec, 32767, 0, 0);
            for (i = 0, hsum = 0; i < EC_NTAP; i++) hsum += ec.h[i];
            CHECK(hsum < (int64_t)1 << 24 && hsum > -((int64_t)1 << 24));  /* |gain| under 1 */
        }
    }

    /* a constant offset of the codec, and an echo that dies out over 32 ms,
     * past what the taps span: ec_tail_tick leaves neither, and the taps
     * alone leave most of both */
    {
        static ec_tail_t et;
        static int16_t txs[24000];
        double slow, left[2];
        int pass;
        for (i = 0; i < 24000; i++) txs[i] = rng_uniform(&rng) < 0.5 ? -4000 : 4000;
        for (pass = 0; pass < 2; pass++) {
            slow = 0; left[pass] = 0;
            memset(hist, 0, sizeof hist); memset(&et, 0, sizeof et);
            ec_tail_init(&ec, &et);
            for (i = 0; i < 24000; i++) {
                int mu = i < 1600 ? 0 : i < 2400 ? 3 : -1;
                int16_t far = i < EC_NTAP ? 0 : txs[i - EC_NTAP], rx, out;
                slow += (far - slow) / 256;
                rx = (int16_t)floor(echo(txs[i]) + 0.08 * slow + 150 + 0.5);
                out = pass ? ec_tail_tick(&ec, &et, txs[i], far, rx, mu, 1) : ec_tick(&ec, txs[i], rx, mu);
                if (i >= 2400) left[pass] += (double)out * out / (24000 - 2400);
            }
            left[pass] = sqrt(left[pass]);
        }
        printf("  ec: offset 150 and a 32 ms tail: %.1f left with the taps alone, %.1f with the tail\n", left[0], left[1]);
        CHECK(left[0] > 50);
        CHECK(left[1] < 12);
    }

    /* a tail of four parts, 8 to 64 ms: the two low-passes of ec_tail_tick leave
     * some of it, the four of ec_tail2_tick next to nothing, also once frozen */
    {
        static ec_tail_t et;
        static ec_tail2_t e2;
        static ec_keep_t keep;
        static int16_t txs[48000];
        double slow[4], left[2];
        int pass, j;
        for (i = 0; i < 48000; i++) txs[i] = rng_uniform(&rng) < 0.5 ? -8000 : 8000;
        for (pass = 0; pass < 2; pass++) {
            left[pass] = 0;
            memset(slow, 0, sizeof slow); memset(hist, 0, sizeof hist);
            memset(&et, 0, sizeof et); memset(&e2, 0, sizeof e2);
            ec_tail_init(&ec, &et);
            for (i = 0; i < 48000; i++) {
                static const double part[4] = { 0.05, -0.03, 0.08, 0.06 };
                int mu = i < 3000 ? 0 : i < 30000 ? 3 : -1;
                int16_t far = i < EC_NTAP ? 0 : txs[i - EC_NTAP], rx, out;
                double y = echo(txs[i]);
                for (j = 0; j < 4; j++) { slow[j] += (far - slow[j]) / (64 << j); y += part[j] * slow[j]; }
                rx = (int16_t)floor(y + 0.5);
                if (i == 4800) e2.on = 1;
                out = pass ? ec_tail2_tick(&ec, &et, &e2, txs[i], far, rx, mu, 1)
                           : ec_tail_tick(&ec, &et, txs[i], far, rx, mu, 1);
                if (i >= 30000) left[pass] += (double)out * out / (48000 - 30000);
            }
            left[pass] = sqrt(left[pass]);
        }
        printf("  ec: a tail of 8 to 64 ms: %.1f left with two low-passes, %.1f with four\n", left[0], left[1]);
        CHECK(left[1] < 2.5); CHECK(left[1] * 2 < left[0]);

        /* what was learnt can be put back */
        ec_keep(&keep, &ec, &et, &e2);
        j = e2.w[1];
        for (i = 0; i < 400; i++) (void)ec_tail2_tick(&ec, &et, &e2, txs[i], txs[i + 1], (int16_t)(i & 6 ? 9000 : -9000), 0, 1);
        CHECK(e2.w[1] != j);
        ec_back(&keep, &ec, &et, &e2);
        CHECK_EQ_I(e2.w[1], j); CHECK_EQ_I(memcmp(ec.h, keep.h, sizeof keep.h), 0);
        CHECK_EQ_I(et.dc, keep.dc); CHECK_EQ_I(et.g[0], keep.g[0]);
    }

    /* the states hold the loudest signal of the worst signs: those of the
     * response of each state, turned round in time */
    {
        static ec_tail_t et;
        static ec_tail2_t e2;
        static int8_t sg[4][20000];
        double st[4] = { 0, 0, 0, 0 };
        static const int sh[4] = { 7, 8, 6, 9 };
        int j, k;
        for (i = 0; i < 20000; i++) {
            double v = i == 0;
            for (j = 0; j < 4; j++) {
                double al = 1 - ldexp(1, -sh[j]), s1 = al * st[j] + v;
                v = st[j] - al * s1; st[j] = s1;
                sg[j][i] = s1 < 0 ? -1 : 1;
            }
        }
        for (k = 0; k < 4; k++) {
            double want = 0, v;
            memset(st, 0, sizeof st); memset(&et, 0, sizeof et); memset(&e2, 0, sizeof e2);
            ec_tail_init(&ec, &et);
            for (i = 0; i < 20000; i++) {
                int16_t far = (int16_t)(32124 * sg[k][19999 - i]);
                (void)ec_tail2_tick(&ec, &et, &e2, 0, far, 0, -1, 0);
                v = far;
                for (j = 0; j < 4; j++) {
                    double al = 1 - ldexp(1, -sh[j]), s1 = al * st[j] + v;
                    v = st[j] - al * s1; st[j] = s1;
                }
            }
            want = st[k] * 4;
            printf("  ec: state %d at its largest: %.3f of 2^31\n", k, want / 2147483648.0);
            CHECK(want < 2147483648.0); CHECK(fabs(e2.s[k] - want) < 4096);
        }
    }

    /* ec_track, in 32 bits and without a division a step: what the plain sum
     * in 64 bits gives, to a unit in 2^24, for any error and level a call can
     * have; and with the least energy, the largest error and taps at the end
     * of their range nothing overflows */
    {
        static const int16_t lv[3] = { 40, 1400, 32767 };
        int16_t x[EC_TRACK]; int32_t was[EC_NTAP];
        int a, j, n, worst = 0;
        for (n = 0; n < 6000; n++) {
            int32_t e = (int32_t)(rand() % 65535) - 32767, inv;
            int at = n % (EC_NTAP / EC_TRACK) * EC_TRACK;
            int32_t top = lv[n % 3];
            ec_init(&ec);
            ec.energy = (int64_t)top * top * EC_NTAP / 3;
            if (n % 3 == 0) e /= 256;
            for (j = 0; j < EC_NTAP; j++) was[j] = ec.h[j] = (int32_t)(rand() % 20000001) - 10000000;
            for (j = 0; j < EC_TRACK; j++) x[j] = (int16_t)(rand() % (2 * top + 1) - top);
            inv = ec_track_inv(&ec);
            ec_track(&ec, at, x, e, inv, 3);
            for (j = 0; j < EC_NTAP; j++) {
                double w = j >= at && j < at + EC_TRACK ? (double)e * inv * x[j - at] / 524288 : 0;
                a = (int)ceil(fabs(ec.h[j] - was[j] - w));
                if (a > worst) worst = a;
            }
        }
        CHECK(worst <= 2);
        ec_init(&ec); ec.energy = 65536;
        CHECK_EQ_I(ec_track_inv(&ec), 0);
        ec.energy = 65537;
        for (j = 0; j < EC_TRACK; j++) x[j] = -32768;
        for (n = 0; n < 4; n++) {
            for (j = 0; j < EC_NTAP; j++) ec.h[j] = n & 1 ? INT32_MAX : (1 << 30) - 1;
            ec_track(&ec, 0, x, n & 2 ? 32767 : -32767, ec_track_inv(&ec), 3);
            for (j = 0; j < EC_TRACK; j++) CHECK(n & 1 ? ec.h[j] == INT32_MAX : n & 2 ? ec.h[j] < 0 + (1 << 30) : ec.h[j] > (1 << 30));
        }
    }

    /* silence in, silence out, no blow-up when the transmit history is empty */
    ec_init(&ec);
    for (i = 0; i < 500; i++) CHECK_EQ_I(ec_tick(&ec, 0, 0, 2) == 0, 1);

    T_REPORT("ec");
}
