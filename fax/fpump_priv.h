/* The fax pumps' state (fpump.h): for who allocates it, not for who uses it.
 * And what the pumps' sources share. */
#ifndef V90M_FAX_FPUMP_PRIV_H
#define V90M_FAX_FPUMP_PRIV_H
#include "fpump.h"
#include "../modem/v21.h"
#include "../v32/v32.h"

/* ---- the page modulations' coding and training (fp_code.c) ---- */
typedef enum { FP_FAM_V17, FP_FAM_V29, FP_FAM_V27 } fp_fam;

typedef struct {
    uint8_t  fam;               /* fp_fam */
    uint8_t  bits;              /* a symbol */
    uint8_t  shape;             /* 0: 2400 baud, 1: 1600, 2: 1200 */
    uint8_t  rate;              /* V.17: v32.h's rate index */
    int16_t  scale;             /* V32_UNIT units a unit of the figure's (V.29), or the radius (V.27 ter) */
    uint16_t pw_q12;            /* mean symbol power over 40 V32_UNIT^2, its root, Q12 */
    uint16_t alt[2], eq[2], bridge[2], ones;    /* segments, symbols: [0] long, [1] short */
    int32_t  alt_pw;            /* mean |y|^2 of the alternations at T/2, V32_UNIT^2 / 16 */
} fp_mod;

/* what a symbol rate and carrier need */
typedef struct {
    uint16_t baud;
    uint8_t  up, sym, len;      /* transmit pulse: phases a sample, a symbol; symbols */
    int32_t  half;              /* T/2 in 1 / (FP_RXQ * 256) sample */
    uint32_t turn;              /* the symbol rate, 2^32 a turn per sample */
    int32_t  fmax;              /* carrier loop's limit, 10 Hz: 2^32 a turn, per symbol */
    uint8_t  eqn;               /* equaliser taps, T/2 */
    const int16_t *tx, *rx;
} fp_shape;
extern const fp_shape fp_shapes[3];

/* NULL for FP_NONE, FP_V21 and out of range */
const fp_mod *fp_mod_of(fp_mode mode);
/* symbols of training: before the first data bit, V.29's segment 1 (silence) not counted */
int fp_train_syms(const fp_mod *m, int brief);

/* a scrambler, a differential encoder, a trellis encoder: one side's coding */
typedef struct {
    uint32_t  reg;              /* the last scrambled bits, the newest in bit 0 */
    int       run;              /* V.27 ter's guard: bits in a row that repeat */
    int       ph;               /* phase of the last symbol, eighths of a turn; V.17: state A..D */
    v32_enc_t enc;
    uint32_t  start;            /* V.17: the scrambler before segment 2; 0: Table 4's */
} fp_coder;
int  fp_scramble(const fp_mod *m, fp_coder *c, int bit);
int  fp_descramble(const fp_mod *m, fp_coder *c, int bit);
/* symbol k of the training (0: the first of the alternations; brief: the
 * short one), points in V32_UNIT units; in order from 0, or from the first
 * of segment 2 (V.29's 3, V.27 ter's 4). The bridge and the scrambled ones
 * are in it */
void fp_train_point(const fp_mod *m, fp_coder *c, int brief, int k, int *x, int *y);
/* one data symbol: its scrambled bits, the first in time on top */
void fp_encode(const fp_mod *m, fp_coder *c, int q, int *x, int *y);
/* V.29, V.27 ter: the nearest point, and its scrambled bits */
int  fp_slice(const fp_mod *m, fp_coder *c, int32_t zr, int32_t zi, int *x, int *y);
/* V.17: the nearest of A..D */
int  fp_slice4(int32_t zr, int32_t zi, int *x, int *y);
/* carrier, 2^32 a turn per sample */
uint32_t fp_carrier(const fp_mod *m);

/* ---- transmitter ---- */
#define FP_TXL 12
struct fp_tx {
    fp_mode       mode;
    fp_getbit_fn  get; void *user;
    int           done, off;            /* off: no more bits, turning off */
    /* V.21 */
    v21mod_t      fsk; int bit;
    /* the page modulations */
    const fp_mod *m;
    int           brief;
    int           tep, quiet;           /* samples of carrier, then of silence, still to come */
    int           sym;                  /* symbols sent; past the training it stays */
    int           nsym;                 /* training symbols */
    int           tail;                 /* symbols of ones, then of nothing, at the end */
    int           flush;
    int           acc;                  /* pulse phase */
    int16_t       br[FP_TXL], bi[FP_TXL];
    uint32_t      cph, dph;
    int32_t       gain, tone;
    fp_coder      c;
};

/* ---- receiver ---- */
#define FP_RING   36                    /* samples kept for the filter: its taps, one more, spare */
#define FP_EQN    32
#define FP_HELD   80                    /* octets of bits held back: 44 ms at 14400 */
/* T/2 samples low before bits are held: those before are still on their way,
 * through the equaliser and V.17's Viterbi decoder */
#define FP_LOW_HOLD   22
#define FP_LOW_HOLD17 50
typedef struct {
    v21demod_t dem;
    int16_t    x[V21_MAXWIN];           /* the demodulator's window, for its whole power */
    int64_t    pw;                      /* sum of x^2 over it */
    int64_t    in, all;                 /* smoothed: power on the two tones, 13 times, and the whole */
    int64_t    ref;                     /* the whole when data began, tracked */
    uint32_t   clk; int lvl;
    int        flips, since, good, bad, lost;
} fp_rx21;

/* symbols decided about the end of V.17's segment 2: FP_EARLY before the
 * bridge should begin, and FP_AFTER from there */
#define FP_EARLY 40
#define FP_AFTER 24
#define FP_TAIL  (FP_EARLY + FP_AFTER)

/* symbols kept to find where a known start of the scrambler sets in */
#define FP_SEEN 64

typedef struct {
    const fp_mod   *m;
    const fp_shape *s;
    int        step, brief, kept;
    /* front end: baseband, twice over so that a window is contiguous, newest first */
    int16_t    bi[2 * FP_RING], bq[2 * FP_RING]; int pos;
    uint32_t   cph, dph;
    int32_t    tnext, t_integ;
    int        half;
    int32_t    lr, li, ur, ui;          /* resonators on the band's edges */
    int32_t    lc, ls, uc, us;          /* ... their turn a sample */
    /* alternations */
    int32_t    yr[4], yi[4]; int yp;    /* the last T/2 samples */
    int64_t    pw, ap, am, ax;          /* smoothed power; its alternating part's, and that with itself a symbol back */
    int        run;
    int64_t    agc; int agc_n;
    int32_t    gain;                    /* Q16 */
    int32_t    ar[2], ai[2];            /* the two points, as they arrive */
    int32_t    e_alt;                   /* their mean power */
    int64_t    cum, top, fr, fi;
    int        since, nalt;
    /* equaliser, carrier */
    int16_t    xr[2 * FP_EQN], xi[2 * FP_EQN]; int xp;
    int32_t    wr[FP_EQN], wi[FP_EQN];  /* Q24 */
    uint32_t   theta; int32_t freq;
    int32_t    mse;                     /* 4096 = V32_UNIT^2 */
    int        k;                       /* training symbol at the equaliser's output, then data's */
    int        k0, kend;                /* ... it began with, and the first of data */
    int        ones, nones;
    int        blind;                   /* V.17's segment 2 without its reference: a FIND_ stage */
    int32_t    w0, f0;                  /* the centre tap and the carrier the training began with */
    uint32_t   found[4]; int nfound[4]; /* the descrambler for each quarter turn, and the ones in a row out of it */
    uint8_t    tail[FP_TAIL];           /* the points decided about segment 2's end, */
    uint32_t   tail_reg;                /* and the scrambler before them */
    fp_coder   ref, c;
    int        yprev;
    v32_vit_t  vit;
    /* the signal gone, or a gap */
    int64_t    level;                   /* |y|^2 of the signal, slow */
    int        low, freeze;             /* T/2 samples it has been low; symbols still not to learn from */
    /* the last good training's result, for a short one */
    int        good; fp_fam gfam; uint8_t gshape;
    int16_t    gwr[FP_EQN], gwi[FP_EQN];        /* Q13 */
    int32_t    gfreq, gclock;
    uint32_t   gstart;                  /* V.17: its scrambler's start if not Table 4's, or 0 */
    int16_t    sr[FP_SEEN], si[FP_SEEN];        /* the last symbols of the alternations, by their number */
} fp_rxq;

struct fp_rx {
    fp_mode      mode;
    fp_rxstate   state;
    fp_putbit_fn put; void *user;
    /* bits decided while the signal is away: handed on if it comes back */
    uint8_t      held[FP_HELD]; int nheld;
    union { fp_rx21 f; fp_rxq q; } u;
};
/* one decided bit: on, or held back */
void fp_bit(fp_rx_t *r, int hold, int bit);
void fp_release(fp_rx_t *r);            /* the held ones handed on */
void fp_rx21_init(fp_rx_t *r);
void fp_rx21_tick(fp_rx_t *r, int16_t x);
void fp_rxq_init(fp_rx_t *r, const fp_mod *m, int brief, int keep);
void fp_rxq_tick(fp_rx_t *r, int16_t x);
#endif
