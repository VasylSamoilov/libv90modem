/* Echo canceller for the V.90 digital modem: our transmit signal (the linear
 * value of each PCM codeword sent) leaks back through the hybrid into the
 * upstream receive path. An FIR model of that path, adapted by NLMS while the
 * far end is silent (TRN1d) and frozen or crawling afterwards.
 * Fixed-point, no allocation. */
#ifndef V90D_MODEM_EC_H
#define V90D_MODEM_EC_H
#include <stdint.h>

#define EC_NTAP 96              /* 12 ms; a multiple of 16 (ec_tick) */

typedef struct {
    int16_t x[2 * EC_NTAP]; int pos;    /* transmit history, newest first, doubled */
    int32_t h[EC_NTAP];                 /* echo path estimate, Q24 */
    int64_t energy;                     /* sum of x^2 over the history */
} ec_t;

void ec_init(ec_t *e);
/* tx: the sample we are sending now; rx: the sample received now.
 * mu_shift: adaptation step 2^-mu_shift (0 = fastest, right while the far end
 * is silent; 7 or more under double talk), or negative to freeze.
 * Returns rx with the echo estimate removed. */
int16_t ec_tick(ec_t *e, int16_t tx, int16_t rx, int mu_shift);
/* The NLMS step alone, on the history as the last ec_tick() left it and an
 * error computed elsewhere: for two cancellers in a row (near and far echo),
 * which must both learn from what is left after both. */
void    ec_adapt(ec_t *e, int32_t err, int mu_shift);
/* A slow step in data mode, on EC_TRACK taps from tap `first` (a multiple of
 * EC_TRACK): err is what a decision left of a received sample, x[0..EC_TRACK-1]
 * the reference those taps had for that sample, inv ec_track_inv(), which may
 * be some symbols old. |err| <= 32767. */
#define EC_TRACK 8
void    ec_track(ec_t *e, int first, const int16_t *x, int32_t err, int32_t inv, int mu_shift);
int32_t ec_track_inv(const ec_t *e);    /* 2^40 / energy; 0 = too little to learn from */
/* The strongest tap, 0..EC_NTAP-1: where in the window the echo sits; -1 while
 * the model is empty. */
int     ec_peak(const ec_t *e);
/* Sum of the squared taps, Q42: the echo path's gain squared, as modelled (the
 * squares of EC_NTAP saturated taps would not fit in Q48). */
int64_t ec_norm(const ec_t *e);
/* The echo path's loss as modelled (ec_norm), 0.1 dB; -1 while the model is
 * empty */
int     ec_loss_db10(const ec_t *e);
/* The transmit history as it is now, x[0] the newest: what the reference
 * was, moved (a host's slip moved the echo; v90arx_slip). The taps stay */
void    ec_reline(ec_t *e, const int16_t *x);

/* What the EC_NTAP taps cannot hold, taken off behind them: a slow tail of the
 * echo, which is the transmitted signal EC_NTAP samples on through two first
 * order low-passes (16 and 32 ms) with a coefficient each, and the constant
 * offset of a linear codec, which would keep the taps from settling and count
 * as noise. All of it learns with the taps, from what is left after both. */
typedef struct {
    int32_t s[2], g[2];     /* the low-passes' states; coefficients, Q16 */
    int32_t dc;             /* the offset, Q12 */
    int64_t pw;             /* the smoothed power of the two low-passes' outputs */
} ec_tail_t;

/* ec_init and all of the tail forgotten but the low-passes' states */
void    ec_tail_init(ec_t *e, ec_tail_t *t);
/* ec_tick with the tail; far: what was sent EC_NTAP samples before tx; offset:
 * 1 to learn the codec's offset as well */
int16_t ec_tail_tick(ec_t *e, ec_tail_t *t, int16_t tx, int16_t far, int16_t rx, int mu_shift, int offset);

/* Two more low-passes of the tail, of 8 and 64 ms. The transmitted signal
 * reaches them through all-passes made of the first two low-passes, which
 * makes all four uncorrelated for a white signal: each coefficient learns on
 * its own, and the first two need not move when these are added. */
typedef struct {
    int32_t s[4];           /* the states: 16, 32, 8 and 64 ms, Q2 */
    int32_t w[2];           /* coefficients of the 8 and 64 ms low-passes, Q24 */
    int     on;             /* 0: they are 0 and do not learn; the states run all the same */
} ec_tail2_t;

/* ec_tail_tick with these as well; once on, they learn with a step of 1/256 */
int16_t ec_tail2_tick(ec_t *e, ec_tail_t *t, ec_tail2_t *m, int16_t tx, int16_t far, int16_t rx, int mu_shift, int offset);

/* What of a canceller is learnt, to go back to */
typedef struct { int32_t h[EC_NTAP], g[2], dc, w[2]; } ec_keep_t;
void    ec_keep(ec_keep_t *k, const ec_t *e, const ec_tail_t *t, const ec_tail2_t *m);
void    ec_back(const ec_keep_t *k, ec_t *e, ec_tail_t *t, ec_tail2_t *m);

#endif
