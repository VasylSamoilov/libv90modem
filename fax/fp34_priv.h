/* fp34's state and what its files share. Nothing here is for the session. */
#ifndef V90M_FAX_FP34_PRIV_H
#define V90M_FAX_FP34_PRIV_H
#include "fp34.h"
#include "../modem/v8ans.h"
#include "../modem/v8orig.h"
#include "../modem/dpsk.h"
#include "../modem/probe.h"
#include "../modem/tonedet.h"
#include "../modem/seqhunt.h"
#include "../modem/v34mp.h"
#include "../modem/v34mod.h"
#include "../modem/v34up.h"
#include "../modem/v34sr.h"
#include "../modem/fixmath.h"

#define FP34_MS(x) ((x) * 8)

/* ---- phase 2 (fp34_p2.c) ---- */
typedef struct {            /* what INFOh settles */
    uint8_t sr;             /* symbol rate index, 0 (2400) .. 5 (3429) */
    uint8_t hi;             /* the high carrier */
    uint8_t preemph, pwr_red;
    uint8_t trn_len;        /* units of 35 ms */
    uint8_t trn16;
} fp34_line;

enum { FP34_P2_START, FP34_P2_RETRAIN, FP34_P2_REDO };
typedef enum {
    P2H_INFO0,              /* INFO0, then our tone */
    P2H_WAIT_REV,           /* recipient: our reversal sent, silent; the far one awaited */
    P2H_REPLY,              /* source: our reversal 40 ms after the far one */
    P2H_L1, P2H_L2,         /* source: probing */
    P2H_WAIT_INFOH,         /* source: our tone */
    P2H_PROBE,              /* recipient: L1, L2 */
    P2H_WAIT_TONE,          /* recipient: our tone; the far one awaited */
    P2H_INFOH,              /* recipient: 25 ms more, INFOh */
    P2H_SILENCE,            /* 70 ms before the tone of a retrain (12.7) */
    P2H_DONE, P2H_FAILED
} fp34_p2state;

/* the recipient's choice of the source's symbol rate, under way */
typedef struct {
    int     snr[PROBE_NBIN + 1], lvl[PROBE_NBIN + 1], share[PROBE_NBIN + 1], sdr;   /* the probing result */
    int     on, filters, r, k, c, idx, floor;   /* the next look */
    int     none, cs[2], cp[2];                 /* this symbol rate: by carrier, its SNR and filter */
    int32_t s, best;
    int     best_r, sr, hi, pre;
} fp34_choice_t;

typedef struct {
    fp34_p2state state;
    uint8_t    calling, source, got0, resend, had_tone;
    int        level, max_rate;
    unsigned   sr_mask;
    int32_t    now, t, t_all;
    int32_t    act_at;      /* source: our reversal is due then; 0: none */
    int32_t    tone_since, own_from, probe_from;
    uint32_t   bph; int32_t bre, bim; int bn;   /* the far tone's power, 5 ms at a time, */
    int64_t    bpw[6], tone_pw;                 /* ... newest first; before its reversal */
    int        tone_blocks, probing;
    dpsktx_t   tx;
    dpskrx_t   rx;
    probetx_t  ptx;
    proberx_t  prx;
    fp34_choice_t ch;
    info0_t    far;
    fp34_line  line;
} fp34_p2_t;

/* line: REDO's recipient sends the INFOh it holds again. far: the far INFO0
 * of an earlier phase 2, or NULL */
void    fp34_p2_init(fp34_p2_t *p, const fp34_cfg *cfg, int calling, int source, int entry,
                     const info0_t *far, const fp34_line *line);
int16_t fp34_p2_tick(fp34_p2_t *p, int16_t x);

/* ---- control channel (fp34_cc.c) ---- */
typedef enum {              /* what our side sends */
    CCT_OFF, CCT_SIL, CCT_SH, CCT_SHB, CCT_PPH, CCT_ALT, CCT_MPH, CCT_E, CCT_DATA, CCT_ONES, CCT_AC
} fp34_cctsig;
typedef struct {
    int16_t  sr[6], si[6];  /* symbols, newest first */
    int      acc;           /* 40 a symbol, 3 a sample */
    uint32_t cph, dph, gph;
    int32_t  gain, gamp;
    fp34_cctsig sig;
    int32_t  n;             /* symbols of sig sent */
    v34_tmod_t mod;
    uint8_t  poly, go;      /* go: what ALT waits for has come */
    uint8_t  after;         /* what follows PPh, S-bar's ALT: CCT_MPH or CCT_E */
    uint8_t  pts;           /* 4 or 16: the data's */
    uint8_t  mphbits[V34_MP_MAX_BITS]; int mphlen;
    uint8_t  got_mph;       /* the far MPh is in: E after this one */
    int32_t  sil;           /* samples of silence left */
    fp34_cctsig then;       /* ... and what follows it */
    int      (*get)(void *user); void *user;
} fp34_cctx_t;
void    fp34_cctx_init(fp34_cctx_t *t, int calling, int level, int (*get)(void *), void *user);
/* sil samples of silence, then sig. after: what ALT turns into once `go` is set */
void    fp34_cctx_start(fp34_cctx_t *t, int sil, fp34_cctsig sig, fp34_cctsig after, int go);
int16_t fp34_cctx_tick(fp34_cctx_t *t);

#define FP34_EQN 15         /* T/2 taps */
enum { CCR_HUNT, CCR_LOCK, CCR_SEQ };       /* CCR_LOCK: Sh found, its end awaited */
#define CCRX_SH   1         /* Sh and S-bar have gone by */
#define CCRX_PPH  2
#define CCRX_AC   4         /* for 100 ms */
typedef struct {
    const int16_t (*bank)[67][2];
    int16_t  ring[256]; int rpos;
    int32_t  tnext, t_integ;            /* 1/6144 sample */
    uint32_t cph; int32_t cstep, cnom;       /* carrier; its turn in 1/6144 sample, Q8 */
    int      half;                      /* the next output lies between symbols */
    int16_t  hr[32], hi[32]; int hpos;  /* baseband at T/2 */
    int32_t  gain;                      /* Q12 */
    int16_t  xr[FP34_EQN], xi[FP34_EQN];
    int32_t  wr[FP34_EQN], wi[FP34_EQN];    /* Q24 */
    uint32_t theta; int32_t freq;
    int32_t  zr, zi, mse;
    int32_t  pw;                        /* |baseband|^2, smoothed (some 10 ms) */
    int32_t  pw_ref;                    /* ... while locked */
    int      mode, trained, pts, cnt, ac_run, pph_run;
    int32_t  nsym;
    v34_tdem_t dem;
    void     (*bits)(void *user, unsigned bits, int n); void *user;
} fp34_ccrx_t;
void    fp34_ccrx_init(fp34_ccrx_t *r, int calling, void (*bits)(void *, unsigned, int), void *user);
void    fp34_ccrx_hunt(fp34_ccrx_t *r);
void    fp34_ccrx_points(fp34_ccrx_t *r, int pts);
int     fp34_ccrx_tick(fp34_ccrx_t *r, int16_t x);      /* CCRX_* */
int     fp34_ccrx_silent(const fp34_ccrx_t *r);         /* the signal locked on has gone */

/* ---- primary channel (fp34_pc.c) ---- */
enum { PCT_SIL, PCT_S, PCT_SBAR, PCT_PP, PCT_TRN, PCT_DATA, PCT_TAIL, PCT_OFF };
typedef struct {
    v34mod_t   mod;
    int        sig; int32_t n, sil;
    int        trn_syms;                /* > 0: phase 3 */
    int32_t    ones, ones_end;          /* symbols of the turn-off so far; its length */
    int32_t    gain;
    uint8_t    poly, ending, began;
    v34_tmod_t tmod;
    v34_params_t par;
    v34_tx_t   vtx;
    int        (*get)(void *user); void *user;
} fp34_pctx_t;
/* trn_syms > 0: phase 3 (S, S-bar, PP, TRN); 0: a block, with c */
int     fp34_pctx_start(fp34_pctx_t *t, const fp34_line *l, int level, int trn_syms, const v34_cfg_t *c,
                        int (*get)(void *), void *user);
int16_t fp34_pctx_tick(fp34_pctx_t *t);
static inline int fp34_pctx_done(const fp34_pctx_t *t) { return t->sig == PCT_OFF; }

enum { PCR_OFF, PCR_WAIT_S, PCR_TRAIN, PCR_TRAINED, PCR_SRES, PCR_PP, PCR_DATA };
typedef struct {
    int      mode, trn_syms;
    int      sr, car_num, car_den;
    uint8_t  poly, armed, fell;         /* fell: the block was entered by the clock */
    uint8_t  slow, b1_bad, got_data;    /* the block's error over the rate's limit; B1 not
                                           passed; PP and B1 have gone by */
    int32_t  quiet;                     /* PCR_DATA: symbols of silence so far */
    int32_t  fast, loud;                /* PCR_WAIT_S: power, and the tone's */
    int64_t  ur, ui, vr, vi;            /* PP against its upper and its lower half */
    int32_t  n, late;                   /* symbols of PP; samples since S's end was seen */
    int32_t  kcr[QRX_NTAP], kci[QRX_NTAP], kfreq, kt, kmse, dmse, smse, nmse;     /* what each block starts from */
    int64_t  kpw;
    sdet_t   sdet;
    sres_t   sres;
    v34up_t  up;
    v34_cfg_t c;
    void     (*put)(void *user, int bit); void *user;
} fp34_pcrx_t;
void    fp34_pcrx_init(fp34_pcrx_t *r, const fp34_line *l, int src_calling, void (*put)(void *, int), void *user);
void    fp34_pcrx_wait(fp34_pcrx_t *r, int level);         /* S of phase 3 */
void    fp34_pcrx_block(fp34_pcrx_t *r, const v34_cfg_t *c);    /* S of a block */
void    fp34_pcrx_tick(fp34_pcrx_t *r, int16_t x);
int     fp34_pcrx_snr_db10(const fp34_pcrx_t *r);

/* rates of symbol rate index sr up to max bit/s, MPh's mask (bit 0: 2400) */
unsigned fp34_ratemask(int sr, int max, int c1664);

/* ---- all of it (fp34.c) ---- */
/* The library's duplex modems ask for 9 dB and 3 dB a bit per symbol, which
 * leaves some 3 dB in hand. A block sent half duplex has no echo to spoil it,
 * and a frame that fails is sent again: this much nearer the limit */
#define FP34_NEARER_DB10 30

struct fp34_ci {
    v21demod_t dem; arx_t u;
    int32_t since;              /* samples since the last CI */
    uint8_t sync, n;            /* its zero octet was the last character; a CI came before */
    uint8_t last;               /* that one's call function */
};

struct fp34 {
    fp34_cfg cfg;
    fp34_cb  cb;
    void    *user;
    uint8_t  calling, source, state, req;
    uint8_t  cc_up, pc_up;              /* what the session has been told */
    uint8_t  tx_up, rx_up;              /* our E is out, the far one in */
    uint8_t  hear, sent_pph, ac;        /* the start: what is awaited; our PPh went out; our AC does */
    uint8_t  first;                     /* the start right after phase 3, no PPh heard yet */
    uint8_t  want_mph, new_max;         /* our parameters have changed: MPh at the next start */
    uint8_t  tries, redo, full;         /* the recoveries used up */
    uint8_t  v8;                        /* a CM or JM came */
    uint8_t  bad, done;                 /* no rate in common; recipient: the block is over */
    int32_t  t, ac_wait, quiet, listen;
    int32_t  pw, ref_pw;                /* received power, some ms; the primary channel's */
    int64_t  level2;
    int      ref_level;
    int      ones;                      /* received in a row */
    int      max, rate, cc_rate;
    info0_t  far; fp34_line line;
    v34_mp_t mine, theirs;
    uint8_t  fbuf[V34_MP_MAX_BITS + 4]; int fn; seqhunt_t sh;
    tonedet_t tone;
    union {
        struct {
            union { v8ans_t a; v8orig_t o; } v;
            uint32_t cng_ph; int32_t cng_t;
            v21demod_t dem; uint32_t bits; int bt, last, flags;
        } v8;
        fp34_p2_t p2;
        struct {
            fp34_cctx_t cctx;
            fp34_ccrx_t ccrx;
            union { fp34_pctx_t tx; fp34_pcrx_t rx; } pc;
        } run;
    } u;
};
#endif
