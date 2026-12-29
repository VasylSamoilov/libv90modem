/* V.90's upstream rate behind an ATA (0.8.0 F20; v90d's WebTV on an
 * HT802: 26400 up, 1.6 to 3.8 % of the V.42 frames lost, no retrain). The
 * library's caller against the library's answerer over test/v90link.h's
 * line, with the ATA's hybrid echo of our downstream (ata_erl_db) added
 * to the caller's signal before the network codec: the codec quantises
 * the two together, and its noise follows their sum. The caller sends
 * TRN2d's constellation (CPt) lower than its data mode's (CP), as real
 * analogue modems do, so the echo, and the codec's noise with it, is
 * louder in data mode than when TRN2d measured the line. Per echo loss:
 * the upstream rate, TRN2d's SNR, what the start-up expected of data mode
 * (p34d.c, data_snr), data mode's own (its mean over 5 s), and 5 s of data
 * both ways. The rate taken must be one TRN2d's own rule
 * (v34up_rate_n) grants data mode's SNR, within half a dB, and the data
 * must be clean. Those calls run at 3200 (V90M_OPT_V34_NO_3429 both ends,
 * as F20 tuned them); then the same lines with the upstream at 3429 (0.9.0),
 * where the rate is no lower than 3200's on the same line, none above what
 * data mode's SNR grants and at most a step under it (at ERL 10 the start-up
 * expects data mode 0.6 dB under what it has, a step at 3429), and the data
 * clean. */
#include <stdio.h>
#include <inttypes.h>
#include "test.h"
#include "v90link.h"

#define MS(x) ((int64_t)(x) * 8)

static vl_t L;

int main(void)
{
    static const double erl[] = { 6, 10, 15 };
    enum { NE = sizeof erl / sizeof erl[0] };
    int i, up3200[NE];
    printf("the caller behind an ATA (its echo of our downstream through the network codec), 18 dB upstream loss\n");
    printf("  %-8s %6s %6s %8s %8s %8s %9s %5s %9s %5s\n", "echo", "down", "up", "TRN2d", "expected", "data", "bits up", "fail", "bits down", "fail");
    for (i = 0; i < 2 * NE; i++) {
        const int at3429 = i >= NE, j = i % NE;
        vl_cfg c;
        vl_t *l = &L;
        int64_t u0, uf0, d0, df0, e, nsnr = 0;
        double sum = 0;
        int ok, snr, up, sr, granted;
        memset(&c, 0, sizeof c);
        c.loop_km = 2; c.noise_dbm0 = -75; c.ppm = 20; c.phase = 0.4; c.echo_db = -16;
        c.up_loss_db = 18; c.up_noise_dbm0 = -70; c.full = 1; c.caller_orig = 1; c.seed = 7;
        c.ata_erl_db = erl[j]; c.ata_ms = 40;
        c.no3429 = at3429 ? 0 : 3;
        vl_init(l, &c);
        while (l->k < MS(40000) && !(orig_moving(&l->org) && answer_moving(&l->ans))
               && l->org.phase != ORIG_FAILED && l->ans.phase != ANS_FAILED) vl_tick(l);
        ok = orig_moving(&l->org) && answer_moving(&l->ans);
        CHECK(ok);
        if (!ok) { up3200[j] = 0; continue; }
        e = l->k + MS(300); while (l->k < e) vl_tick(l);
        u0 = l->up.got; uf0 = l->up.fails; d0 = l->down.got; df0 = l->down.fails;
        e = l->k + MS(5000);
        while (l->k < e && l->ans.phase != ANS_FAILED && l->org.phase != ORIG_FAILED) {
            vl_tick(l);
            if ((l->k & 63) == 0 && answer_moving(&l->ans)) {
                int s = answer_snr_db10(&l->ans);
                if (s >= 0) { sum += pow(10, -s / 100.0); nsnr++; }
            }
        }
        snr = nsnr ? (int)floor(-100 * log10(sum / (double)nsnr) + 0.5) : 0;
        up = l->ans.rx_bitrate; sr = l->ans.p34.cfg.sym_rate;
        granted = v34up_rate_n(snr + 5, sr) * 2400;
        if (i == NE) printf("  the same at 3429 (0.9.0)\n");
        printf("  %4.0f dB %6d %6d %5d.%d %5d.%d %5d.%d %9" PRId64 " %5" PRId64 " %9" PRId64 " %5" PRId64 "   (data mode's SNR grants %d)\n",
               erl[j], l->ans.bitrate, up, l->ans.p34.snr_db10 / 10, l->ans.p34.snr_db10 % 10,
               l->ans.p34.snr_data_db10 / 10, l->ans.p34.snr_data_db10 % 10, snr / 10, snr % 10,
               l->up.got - u0, l->up.fails - uf0, l->down.got - d0, l->down.fails - df0, granted);
        CHECK(orig_moving(&l->org) && answer_moving(&l->ans));
        CHECK(up >= 9600);
        CHECK(up <= granted);
        CHECK_EQ_I(sr, at3429 ? 3429 : 3200);
        if (!at3429) {
            up3200[j] = up;
            /* at ERL 10 and 15 one step under it at the most: TRN's measure and data mode's differ by
             * the draw of the noise, and at 10 dB the measure lies at a rate's limit */
            if (erl[j] >= 10) CHECK(up >= granted - 2400);
        } else {
            CHECK(up >= up3200[j]);
            CHECK(up >= granted - 2400);
        }
        CHECK(l->up.got - u0 > (int64_t)up * 4);
        CHECK_EQ_I(l->up.fails - uf0, 0);
        CHECK_EQ_I(l->down.fails - df0, 0);
    }
    T_REPORT("v90_ata");
}
