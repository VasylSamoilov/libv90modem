/* V.21 channel 2, received: the modem's tone correlators (modem/v21.c), a
 * clock from their crossings, and the question whether it is V.21 at all. A
 * page's receiver listens to the same line at the same time, so a page must
 * not look like V.21: nearly all the power has to be on the two tones, which
 * a page's never is, and both tones have to come, which a carrier (V.17's
 * talker echo protection, 1700 or 1800 Hz) never does. */
#include "fpump.h"

#define BIT_INC   161061274u            /* 300 / 8000 of 2^32 */
#define WIN       26                    /* 8000 / 300, the correlators' window */
/* the correlators' power for a tone of peak A is (26 A 32767 / 128)^2; the
 * window's own, 26 samples of x^2, is 13 A^2: 13 times 2^18 less */
#define ON_TONES(e) ((e) >> 18)
#define TONE_K    13
#define ON        480                   /* samples of V.21 before bits are handed on: 60 ms */
#define LOST_N    (30 * 8)
/* -46 dBm0: RMS 79, over the window */
#define PW_MIN    ((int64_t)79 * 79 * WIN)

void fp_rx21_init(fp_rx_t *r)
{
    fp_rx21 *f = &r->u.f;
    int i;
    v21demod_init(&f->dem, V21H_MARK, V21H_SPACE, 8000, 300);
    for (i = 0; i < V21_MAXWIN; i++) f->x[i] = 0;
    f->pw = f->in = f->all = f->ref = 0;
    f->clk = 0; f->lvl = 1;
    f->flips = f->since = f->good = f->bad = f->lost = 0;
}

void fp_rx21_tick(fp_rx_t *r, int16_t x)
{
    fp_rx21 *f = &r->u.f;
    int w = f->dem.wpos, lvl, away, ok;
    uint32_t was = f->clk;
    f->pw += (int32_t)x * x - (int32_t)f->x[w] * f->x[w]; f->x[w] = x;
    lvl = v21demod_tick(&f->dem, x);
    /* over 8 ms: a crossing from tone to tone takes the correlators' sum
     * down for a bit's length */
    f->in += (ON_TONES(f->dem.energy) - f->in) >> 6;
    f->all += (f->pw - f->all) >> 6;
    ok = f->all > PW_MIN && f->in * 2 > f->all * TONE_K;
    f->clk += BIT_INC;
    if (f->since < 100000) f->since++;

    if (r->state == FP_RX_WAIT) {
        if (!ok) { f->good = 0; f->flips = 0; f->lvl = lvl; f->since = 0; return; }
        if (lvl != f->lvl) {
            /* crossings nearer than most of a bit are not V.21's */
            if (f->flips && f->since < WIN * 5 / 8) { f->good = 0; f->flips = 0; }
            else { f->flips++; f->clk = 0; }
            f->lvl = lvl; f->since = 0;
        }
        /* HDLC never has more than six ones in a row in its frames and
         * flags; a tone alone is no signal */
        if (f->since > 12 * WIN) { f->good = 0; f->flips = 0; }
        if (++f->good < ON || f->flips < 4) return;
        r->state = FP_RX_DATA;
        f->ref = f->all; f->bad = 0; f->lost = 0;
        return;
    }
    if (r->state != FP_RX_DATA) return;

    /* a quarter of the signal's power left, or not on the tones: away */
    away = f->pw * 4 < f->ref;
    if (away) {
        if (++f->lost >= LOST_N) { r->state = FP_RX_LOST; return; }
    } else {
        if (f->lost) { f->lost = 0; fp_release(r); }
        f->ref += (f->all - f->ref) >> 10;
        if (ok) f->bad = 0; else if (++f->bad > 2 * LOST_N) { r->state = FP_RX_LOST; return; }
    }
    if (lvl != f->lvl) {
        /* the correlators cross half a bit after the line does: the bit's
         * window is full half a bit after that, where the clock says 1/2 */
        if (!away) f->clk -= (uint32_t)((int32_t)f->clk >> 2);
        f->lvl = lvl; f->since = 0;
    }
    if (was < 0x80000000u && f->clk >= 0x80000000u) fp_bit(r, away, lvl);
}
