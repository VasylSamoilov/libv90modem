/* V.34 Phases 3 and 4, data mode, rate renegotiation and cleardown, full
 * duplex, for either role (V.34 11.3, 11.4, 11.6, 11.7); a retrain (11.5)
 * ends this module in DX_RETRAIN and its owner runs Phase 2 again.
 *
 *   answer modem: 70 ms of silence, S, S-bar, PP, TRN (our echo canceller
 *     trains: the caller is silent), J until the caller's S / S-bar; then
 *     silent while the caller's PP, TRN (equaliser training) and J come in;
 *     then S, S-bar, TRN, MP, MP', E, B1, data, while J, J', TRN, MP, MP',
 *     E, B1, data are received.
 *   call modem: silent while S, S-bar, PP, TRN, J come in; then S, S-bar,
 *     PP, TRN, J until the answerer's S / S-bar; then J', TRN, MP, MP', E,
 *     B1, data. (This is the part a V.90 digital modem takes when the caller
 *     selects V.34 in INFO1a, V.90 9.2.1.1.8, and it is the test peer.)
 *
 * One linear sample in, one out, at 8 kHz. Fixed-point, no allocation.
 * Transmitter: v34/ (bits to points) and v34mod; receiver: ec, v34up.
 *
 * The far receiver gets what it asks for: carrier, pre-emphasis and power
 * reduction (INFO1), 4 or 16-point TRN / MP / E (its J), trellis code,
 * non-linear encoder, shaping and precoder (its MP). What our own receiver
 * asks is in the cfg.ask_* fields; all zero is the plain choice (4-point,
 * 16 states, no non-linear encoder, minimum shaping, no precoding). */
#ifndef V90D_MODEM_V34DX_H
#define V90D_MODEM_V34DX_H
#include <stdint.h>
#include "linegone.h"
#include "seqhunt.h"
#include "ec.h"
#include "ecdly.h"
#include "tonedet.h"
#include "callev.h"
#include "supnote.h"
#include "supup.h"
#include "resync.h"
#include "v34up.h"
#include "fixmath.h"
#include "v34mod.h"
#include "v34mp.h"
#include "../v34/v34.h"

struct v34srch;
typedef int  (*v34dx_getbit_fn)(void *user);
typedef void (*v34dx_putbit_fn)(void *user, int bit);

typedef struct {
    int answer;             /* 1 answer modem, 0 call modem */
    int sym_rate;           /* 2400, 2743, 2800, 3000, 3200 or 3429, both directions */
    int tx_car_num, tx_car_den;     /* our carrier (the far receiver's choice) */
    int rx_car_num, rx_car_den;     /* the far transmitter's carrier (our choice) */
    int tx_preemph;         /* pre-emphasis filter index the far receiver asked, 0..10 */
    int tx_pwr_red;         /* power reduction it asked, dB */
    int level;              /* nominal transmit power: RMS in sample units */
    int law;                /* 0: samples go to the line as they are; 1 mu-law, 2 A-law:
                               they pass a G.711 codec, so we send codec values only and
                               the echo canceller's reference is exact */
    int rtd;                /* round-trip delay from Phase 2, samples */
    int rtd_has_io;         /* ... which still contains our own path's delay (Phase 2 did
                               not know it either): taken off far_rtd once echo_delay is
                               found */
    int echo_delay;         /* our own sample path, as p34d_cfg: samples until the echo
                               starts to come back; -1 = find it during TRN */
    int md_len;             /* the far modem's MD, units of 35 ms */
    int lead;               /* answer: samples of silence before S */
    int16_t peer_1664;      /* the far modem's INFO0 bit 25 (rates above 28800) */
    int16_t far_cme;        /* its bit 24: 30 s until its E in Phase 4 and a renegotiation */
    int max_rx_rate, max_tx_rate;   /* ceilings in bit/s, 0 = what the line gives */
    int symmetric;          /* 1: MP bit 50 = 0 */
    /* asked of the far transmitter */
    int ask_16pt;           /* J: 16-point TRN / MP / E */
    int ask_trellis;        /* MP bits 29:30 */
    int ask_nonlinear;      /* MP bit 31 */
    int ask_shaping;        /* MP bit 32 */
    int16_t ask_h[3][2];    /* precoder coefficients, 2.14; non-zero = MP Type 1 */
    int16_t reneg_type0;    /* send the MP of a rate renegotiation as Type 0 (coefficients not repeated) */
    uint8_t noisy_rt;       /* (0.9.0, #30) V90M_OPT_RETRAIN_CLEAN: the training watch (sup34.c,
                               noisy_watch); 0 none, as before. (With reneg_type0 and precode,
                               the int that was reneg_type0: v34dx_t keeps its size) */
    uint8_t precode;        /* DX_PRECODE_*: what we do when the far modem asks us to precode */
    v34dx_getbit_fn getbit; /* data to send */
    v34dx_putbit_fn putbit; /* data received */
    void *user;
    const v34_groups_t *groups;     /* the same bits by groups, used in their place, with user;
                                       NULL: bit by bit */
    /* (0.9.0, #26) the echo search (unless V90M_OPT_NO_ECHO_SEARCH): its state, which the
     * owner keeps (v34srch.h); its rules are the supervisor's (sup34.c).
     * NULL: none, the rules of 0.8.0 alone */
    struct v34srch *srch;
} v34dx_cfg;

typedef enum {
    DX_P3_SIL,      /* answer: silence before S */
    DX_P3_WAIT_S,   /* call: silent, waiting for S / S-bar */
    DX_P3_TX,       /* our S, S-bar, PP, TRN: echo canceller training */
    DX_P3_J,        /* our J, until the far S / S-bar */
    DX_P3_RX,       /* the far PP, TRN, J: equaliser training */
    DX_P4_TRN,      /* (S, S-bar or J') and TRN of Phase 4 or of a rate renegotiation */
    DX_P4_MP,       /* MP, MP' */
    DX_P4_E,        /* E, B1; waiting for both directions */
    DX_DATA,
    DX_RN_S,        /* S heard in data mode: waiting for its S-bar */
    DX_RETRAIN,     /* over: a retrain is due (the far modem's tone, or our own wish) */
    DX_FAILED
} v34dx_state;

enum {
    DX_OK = 0,
    DX_ERR_CFG,         /* symbol rate / carrier / filter that does not exist */
    DX_ERR_NO_S,        /* call: the first S never came (not since 0.9.8: a retrain) */
    DX_ERR_RATE,        /* no data signalling rate in common, or parameters we cannot do */
    DX_ERR_B1,          /* B1 wrong (never set: that is a retrain) */
    DX_ERR_CLEARDOWN,   /* the far modem cleared down (11.7) */
    DX_ERR_CARRIER,     /* signal lost in data mode */
    DX_ERR_HANGUP       /* we cleared down (v34dx_cleardown) */
};

/* v34dx_t.stop_note: the state (v34dx_state) in bits 0:7 */
#define DX_STOPPED     0x4000
#define DX_STOPPED_TX  0x0100       /* our transmitter was sending data (B1 out) */
#define DX_STOPPED_RX  0x0200       /* our receiver was delivering data (the far B1 passed) */
#define DX_NOTE_FAR    0x0400       /* the far end's S began the renegotiation under way */
/* v34dx_cfg.precode */
#define DX_PRECODE_ON       0       /* with the coefficients asked for (9.6.2), at any rate */
#define DX_PRECODE_OFF      1       /* never: the coefficients are taken as zero */
#define DX_PRECODE_28800    2       /* as asked; answering at 3429 baud we then send 28800 at most */

#define DX_NOTE_EARLY  0x0800       /* #133: a renegotiation of ours began as data mode did, before
                                       any data moved (the host saw none): set until the next
                                       renegotiation or stop, for v90m_get_restarts to count it */

/* Renegotiating back up (0.8.0, audit §6): after a rate drop of ours
 * (rate_down), once our receiver's error has been good for a higher rate
 * (V34DX_RAISE_DB10) for SUP_UP_WINS (5 s), and our last
 * renegotiation is at least the grace old (V34DX_UP_GRACE_MS), we
 * renegotiate with the higher ceiling: no higher than the rate the drop came
 * from, nor the configured cap. Only ever lowered inside a renegotiation the
 * far end began (reneg_limits): the raise is ours alone.
 * After an up-step that did not hold: supup.h */
#define V34DX_UP_GRACE_MS 10000
/* The receive rate of a V.34 call: SNR = V34DX_SNR0 + 3 dB per bit per symbol
 * on TRN at the start; V34DX_RAISE less for a higher rate in data mode;
 * V34DX_STAY less is where a rate is given up (33600: 33.2 dB). These figures
 * are chosen, not measured, for every rate but 33600.
 * 33600 is taken at V34DX_33600, at the start and in data mode. The decoder
 * alone, given the errors of four calls through G.711 scaled up on their own
 * points, loses 1 in 5000 blocks of 1000 bits at 35.05 dB in A-law (34.9 in
 * mu-law), 1 in 500 at 34.3 and 1 in 30 at 33.2. To the 35.05 come 0.10 dB
 * for the difference between TRN's error and data mode's in one call, and
 * 0.42 dB, three standard deviations of v34up_trn_mean_db10.
 * V.90's upstream at 3429 takes 33600 at the same limit (p34d.c), its other
 * rates and x2's and K56flex's upstream, received under the echo of our PCM
 * downstream, keep v34up.h's rule */
#define V34DX_SNR0_DB10  67
#define V34DX_RAISE_DB10 14
#define V34DX_STAY_DB10  29
#define V34DX_33600_DB10 356
/* In a renegotiation, the mean over the n symbols of its TRN (0.1 dB; n a
 * multiple of 64, not 0). 1 in 5000 blocks is lost at 35.05 dB, TRN reads
 * 0.10 dB from data mode, and three standard deviations of the mean are
 * 3 x 4.34 / sqrt(n) dB. From v34dx_33600_proof_db10 on 33600 holds; under
 * v34dx_33600_lost_db10 it does not; between them the mean shows neither */
static inline int32_t v34dx_33600_proof_db10(int n) { return 352 + (int32_t)isqrt_u32((uint32_t)(130 * 130 / n)); }
static inline int32_t v34dx_33600_lost_db10(int n)  { return 349 - (int32_t)isqrt_u32((uint32_t)(130 * 130 / n)); }
/* Does a renegotiation leave 33600 at 3429, by the mean over the TRN heard so
 * far? holds: 33600 is in force, or data mode's mean carries it; then it is
 * given up only when TRN shows that it does not hold. Otherwise TRN has to show
 * that it does. No whole block of TRN yet: no change */
static inline int v34dx_33600_stays(const v34up_t *u, int in_force)
{
    int n = v34up_trn_count(u), holds = in_force || v34up_data_mean_db10(u) >= V34DX_33600_DB10;
    return !n || v34up_trn_mean_db10(u) >= (holds ? v34dx_33600_lost_db10(n) : v34dx_33600_proof_db10(n));
}
/* What an SNR allows at a symbol rate, in 16ths of 2400 bit/s: 3 dB per bit
 * per symbol from zero_db10, and for 33600 its own limit */
static inline int v34dx_rate16(int32_t snr_db10, int sym_rate, int32_t zero_db10)
{
    int f = (int)((int64_t)(snr_db10 - zero_db10) * sym_rate * 16 / (30 * 2400));
    if (sym_rate != 3429) return f;
    if (snr_db10 >= V34DX_33600_DB10) return f < 14 * 16 ? 14 * 16 : f;
    return f >= 14 * 16 ? 14 * 16 - 1 : f;
}
/* The same in whole steps of 2400 bit/s, the bits per symbol in tenths */
static inline int v34dx_rate(int32_t snr_db10, int sym_rate, int32_t zero_db10)
{
    int n = v34up_rate_from(snr_db10, sym_rate, zero_db10);
    if (sym_rate != 3429) return n;
    return snr_db10 >= V34DX_33600_DB10 ? (n < 14 ? 14 : n) : (n > 13 ? 13 : n);
}
/* Up-steps without a drop of ours to come back from, or past it: the line
 * is better than the measure our rate comes from, as after a start-up in
 * noise that has gone. The mean SNR in data mode this far over that measure,
 * for SUP_UP_WINS windows of 1024 samples (5 s) in a row. The mean of
 * then is the measure for the next. From 31200 to 33600 at 3429, whose limit
 * is measured, V34DX_33600_DB10 is enough, as often in a row */
#define V34DX_BETTER_DB10 30
/* Drops from a rate reached so: the grace is a minute after the first, two
 * and four after the next, and after V34DX_BETTER_TRIES of them the rate of
 * the start-up is the highest. One after SUP_UP_HELD units of 1.024 s
 * at the raised rate does not count */
#define V34DX_BETTER_TRIES 3
#define DX_UP_DROPPED  0x01         /* up_flags: a drop of ours this call: up-steps may follow */
#define DX_UP_LAST     0x02         /* ... the last renegotiation of ours was an up-step */
#define DX_RN_FRAMES   0x04         /* the renegotiation of ours under way is for the frames: our
                                       receiver out of step with them (0.7.7's watch, V34UP_FRAMES;
                                       0.8.0: a renegotiation at the same ceilings, whose B1 brings
                                       the decoder back in step, where 0.7.7 retrained) */
/* up_fail: an up-step of ours ended in a retrain; the start-up at the rate it
 * then measures failed at B1 too */
enum { DX_UPF_NONE = 0, DX_UPF_ONCE, DX_UPF_TWICE };
#define DX_B1_RETRY    0x40         /* up_flags2: one repeat after a peer's failed B1, cleared at data */
#define DX_HOLD        0x08         /* nothing decoded goes to putbit (v34up_hold): from a renegotiation for the
                                       frames to its B1 (rx_begin_data clears it; up.rx_ready alone,
                                       without clearing B1's count, came back at once: 0.8.0 review I1) */

/* transmit signals, for tx_count[] / tx_first[] */
enum { DXS_SIL, DXS_S, DXS_SBAR, DXS_PP, DXS_TRN, DXS_J, DXS_JP, DXS_TRN4, DXS_MP, DXS_E, DXS_DATA, DXS_N };

#define DX_MAX_ECHO_DELAY 3839  /* the longest own-path delay that can be given */
#define DX_FBUF 256

typedef struct {
    v34dx_cfg   cfg;
    v34dx_state state;
    int         error;
    uint32_t    now, t;             /* sample clock; samples in this state (modem/clock.h) */
    int16_t     retrain_ours;       /* DX_RETRAIN: we asked for it, why (WHY_* of callev.h; 0 the far end's) */
    int16_t     stop_note;          /* for v90m_get_data_end: DX_NOTE_FAR while the renegotiation under
                                       way is the far end's; once the engine stops (DX_FAILED,
                                       DX_RETRAIN) also DX_STOPPED, the state it was in, and
                                       DX_STOPPED_TX / _RX if data moved again by then in that
                                       direction. (With retrain_ours, the int that was retrain_ours
                                       in 0.7.4: the size is 0.7's) */
    uint32_t    t_neg;              /* when Phase 4 or the rate renegotiation began */
    /* ---- transmit ---- */
    v34mod_t    mod;
    int         txsig; int32_t txn; /* signal and symbol index in it */
    int         tx_next;            /* leave J / TRN at the next chance; data at the end of its
                                       mapping frame (a renegotiation's or cleardown's S) */
    int         phase4;             /* S-bar is followed by TRN, not PP */
    int         tx_pts; int32_t tx_g;   /* TRN / MP / E: 4 or 16 points, and their gain */
    int32_t     trn_syms, trn4_syms;
    v34_tmod_t  tmod;
    v34_mp_t    mp;                 /* ours */
    int16_t     far_h[3][2];        /* precoding coefficients of the last Type 1 MP heard: zero until
                                       then, and a Type 0 MP leaves them alone (10.1.3.9) */
    uint8_t     mpbits[V34_MP_MAX_BITS]; int mplen;
    int         mp_sent, mpa_sent;
    v34_params_t tpar; v34_tx_t vtx; int32_t tx_dg;
    uint32_t    tx_count[DXS_N];    /* symbols sent of each signal so far */
    uint32_t    tx_first[DXS_N];    /* sample clock at the first / at the latest start */
    /* ---- echo ---- */
    ec_t        ec, fec;            /* near; far (round trip later), when far_on */
    int         ec_mu, far_on;
    ecdly_t     ecd;                /* what we sent; ecd.delay is our own path's delay in use */
    linegone_t gone;                    /* data mode: the line silent, whatever the canceller leaves */
    int32_t     trn_t;              /* samples of Phase 3 TRN sent */
    int32_t     pw_in, pw_res;      /* smoothed power into and out of the cancellers */
    int32_t     far_rtd;            /* the far echo's lag past the near one, samples: cfg.rtd,
                                       less our own path's delay when cfg.rtd_has_io (from
                                       Phase 3's TRN on). cfg.rtd stays whole: the time limits */
    int         far_back;           /* the far canceller's window starts this many samples
                                       before the near one's (during the far search: the near
                                       delay, kept while the search uses ecd.delay) */
    uint8_t     far_search;         /* Phase 2's round trip is past the near search's reach:
                                       Phase 3 also searches for the far echo near it */
    /* (0.9.0, #30) the training watch (cfg.noisy_rt; sup34.c noisy_watch), kept
     * through retrains with best_db10 below: the call's best receive rate
     * reached (DX_NOISY_RN), the retrains the watch took (DX_NOISY_RTS_*),
     * and whether this data mode's start-up trained in noise
     * (DX_NOISY_ON). noisy_at: when the line was last not clean (units of
     * 8192 samples, as t_rate). (With far_search, the int that was
     * far_search: v34dx_t keeps its size) */
    uint8_t     noisy_fl;
    uint16_t    noisy_at;
    /* ---- receive ---- */
    sdet_t      sdet;
    v34up_t     up;                 /* the receiver; up.rx_ready: data */
    sres_t      sres;
    int         rxmode;
    int16_t     md_done;
    int16_t     best_db10;          /* (0.9.0, #30) the call's best start-up measure (snr_db10 of
                                       each Phase 4 not a renegotiation's), kept through
                                       retrains; 0 none yet (with md_done, the int that was
                                       md_done) */
    int32_t     md_wait;
    int16_t     rx16;               /* 16-point decisions */
    int16_t     clean_db10;         /* (0.9.0, #30) this start-up's measure and DX_CLEAN_DB10: the
                                       data's mean over it, the noise it trained in is gone
                                       (with rx16, the int that was rx16) */
    /* sequences */
    uint8_t     tx_oct;             /* with cfg.law, the codeword of the sample last sent (here for
                                       v34dx_t to keep its size) */
    uint16_t    jsr; int32_t jbits, j_at; int j_type;
    int         seq_j, seq_mp;
    int         got_j, got_jp, far_16pt; uint32_t t_jp;
    uint8_t     fbuf[DX_FBUF]; int fn; seqhunt_t sh;
    v34_mp_t    far_mp, cand; int cand_ok;
    int         got_far_mp, got_far_mpa, got_e, far_clear;
    int32_t     snr_db10;           /* receiver SNR when our MP was made, 0.1 dB */
    int         line_n;             /* what that allows, units of 2400 bit/s */
    /* data mode */
    uint8_t     rates_done;
    /* What data mode has shown the line to carry (units of 2400 bit/s, 0
     * not known), kept through retrains: the highest rate whose limit the
     * error's mean was within, noted each 1.024 s (data_seen), the last
     * (data_n) and the one before it (data_n1, below). The next start-up's
     * receive ceiling is the one before: the last may hold what came with
     * the far end's retrain */
    uint8_t     data_n;
    uint8_t     up_grace;           /* renegotiating back up (0.8.0): s since our last renegotiation
                                       before an up-step, V34DX_UP_GRACE_MS, longer after an up-step that
                                       did not hold (SUP_NEXT_GRACE) */
    uint8_t     up_flags;           /* DX_UP_*, and in bits 4:7 the receive rate a drop of ours came
                                       from (units of 2400 bit/s): up-steps go no higher. (rates_done,
                                       data_n, up_grace and up_flags: the int that was rates_done) */
    int         tx_rate, rx_rate;   /* bit/s */
    uint8_t     tx_ready;
    uint8_t     data_n1;            /* (data_n, above) */
    uint16_t    t_rate;             /* when our receive ceiling last moved by our own hand (a drop,
                                       an up-step, a restore), in units of 8192 samples (1.024 s;
                                       wraps after 18.6 h): the grace runs from it, not from a
                                       renegotiation for the frames (0.8.0 review C1; with
                                       tx_ready and data_n1: the int that was tx_ready) */
    int16_t     in_reneg;
    uint8_t     up_flags2;          /* RESYNC_*, resync.h (0.8.0 review C1; with in_reneg and slip_on, the int that
                                       was in_reneg) */
    uint8_t     slip_on;            /* the host's slip report waits for its confirmation (v34dx_slip, 0.8.0 follow-up) */
    int16_t     clearing;
    int16_t     up_good;            /* the window (1024 samples) since when there is room for a higher
                                       rate, 0 there is none (and clearing: the int that was clearing) */
    int         n_reneg;            /* rate renegotiations completed */
    int         tx_starts, rx_starts;   /* times data mode began in each direction: the first
                                       bit asked of getbit / given to putbit after each is
                                       the first bit of that stretch of data */
    /* the far modem's retrain tone, 10 ms blocks */
    tonedet_t   tone;               /* the far modem's retrain tone */
    int         rate_drops;
    uint32_t    slip_at;            /* the host's slip report (slip_on): from this sample of our clock */
    uint32_t    byp_at, host_at;    /* v34up_budget's clocks: RESYNC_BYP_*, RESYNC_HOST_* (0.8.0 follow-up) */
    uint8_t     byp_used, host_used;
    supnote_t   note;               /* the decision taken last (the supervisor's records) */
    /* A higher rate that failed, kept through its retrains; both 0 again in
     * data mode. rx_cap (units of 2400 bit/s, 0 none): from an up-step or
     * restore of ours, the rate before it; after another retrain's B1
     * failed, a step under that one's rate: the receive ceiling of the next
     * start-up. up_fail (DX_UPF_*): at ONCE that ceiling waits, since a
     * slip in the up-step's B1 fails it on a good line too, and the measure
     * then has the rate back at once (test_slips); at TWICE it holds, and
     * no up-step goes above it again */
    uint8_t     rx_cap, up_fail;
    uint8_t     capped;             /* (#133) our MP's transmit ceiling lowered for a caller that has us
                                       precode: 1, 2 once the API has recorded it */
    uint8_t     slip_ok;            /* (0.9.0, #68) the mode the slip watch's storage (v34dx_tick_slip's
                                       sl) was last begun for, V34UP_SL_DATA or _SEQ; 0 none (in the
                                       tail's padding: v34dx_t keeps its size) */
    uint8_t     far_precoded;       /* (#133) a far MP of this call asked us to precode (answering at
                                       3429): with DX_PRECODE_28800 our MP offers at most 28800
                                       from then on (also in the tail's padding) */
    uint8_t     better;             /* bits 0:1 the drops counted (V34DX_BETTER_TRIES), bits 4:7 the
                                       rate before the first raise, units of 2400 bit/s, 0 none yet
                                       (also in the tail's padding) */
} v34dx_t;

/* Returns 0, or -1 (state DX_FAILED, DX_ERR_CFG). */
int     v34dx_init(v34dx_t *p, const v34dx_cfg *cfg);
int16_t v34dx_tick(v34dx_t *p, int16_t rx);
/* (0.9.0, #68) v34dx_tick with our receiver's slip watch (v34up.h, v34slip_*)
 * in sl, the owner's storage, or NULL (v34dx_tick: none). It watches in data
 * mode (B1 passed, no renegotiation) and in the 4-point sequences of Phases
 * 3 and 4 (TRN, J, J', MP and E when 4-point), begun again at each change
 * between them (slip_ok); with the echo search (cfg.srch), not while the
 * search has the receiver (put back, or coasting to find its phase). Each
 * repair is a note (rule SUPR_V34_SLIP, action repair, cause frames). The
 * owner keeps sl where nothing else is in use from Phase 3 on and passes the
 * same storage, or NULL, on every sample of a start-up */
int16_t v34dx_tick_slip(v34dx_t *p, int16_t rx, v34slip_t *sl);
/* From data mode: rate renegotiation (11.6); max_rx_rate > 0 sets a new
 * ceiling for our receive direction first. Returns 0, or -1 when not in
 * data mode. */
int     v34dx_renegotiate(v34dx_t *p, int max_rx_rate);
/* new ceilings in bit/s (0 none), for the next renegotiation's MP and the up-steps */
void    v34dx_set_ceilings(v34dx_t *p, int max_rx_rate, int max_tx_rate);
/* From data mode: cleardown (11.7); ends in DX_FAILED / DX_ERR_HANGUP. */
int     v34dx_cleardown(v34dx_t *p);
/* From Phase 4 on: give up and ask for a retrain; the state goes to DX_RETRAIN. */
int     v34dx_retrain(v34dx_t *p);
/* The host says the stream slipped rel samples from now (rel < 0: before it;
 * v90m_line_slip): from data mode, the error watch's resync (the alarm's same-
 * rate renegotiation, under its rules) as soon as a run of bad symbols that
 * begins within RESYNC_SLIP_WAIT_MS of it has lasted RESYNC_SLIP_HOST_MS, where the
 * watch takes about a second (resync_host; RESYNC_HOST_* bound how many);
 * if no such run comes, nothing. Returns 0, or -1 when not in data mode. */
int     v34dx_slip(v34dx_t *p, int32_t rel);
/* who began the renegotiation now under way (CEV_* of callev.h): the far
 * end when its S was heard in data mode (DX_RN_S), else ours, rate_down's */
static inline int v34dx_reneg_cev(const v34dx_t *p)
{
    return p->state == DX_RN_S ? CEV_FAR : (p->up_flags & DX_RN_FRAMES) ? CEV_FRAMES
         : (p->up_flags2 & RESYNC_ON) ? CEV_OF(WHY_RX_ERRORS)
         : (p->up_flags & DX_UP_LAST) ? CEV_OF(WHY_OURS) : CEV_OF(WHY_RX_ERRORS);
}

/* Our transmit ceiling (bit/s, 0 = none) given the far receiver's own
 * projection for it at the symbol rate in use (INFO1 bits 30:33, x 2400
 * bit/s; 0 = none given): the lower of the two. V.34 11.4.1.1.3 takes the
 * lower of the two MPs; a caller whose MP asks for more than its own probe
 * projected (seen: INFO1c 28800, MP 31200) then gets the projection. */
static inline int v34_tx_ceiling(int max_tx_rate, int projected)
{
    int p = projected > 0 ? 2400 * projected : 0;
    if (p == 0 || (max_tx_rate > 0 && max_tx_rate < p)) return max_tx_rate;
    return p;
}

/* The echo cancellers now (internal: the library's own tests; not in the
 * public API). Delays are where a canceller's EC_NTAP window starts, samples
 * after we sent; a peak is ec_peak() within it. */
typedef struct {
    int in_db10, res_db10;      /* received power into them, and left after them:
                                   0.1 dB below 32767 squared */
    int near_delay, near_peak, near_loss_db10;  /* loss: of the echo path as modelled,
                                                   0.1 dB; -1 while the model is empty */
    int far_delay, far_peak, far_loss_db10;     /* all -1 when there is no far canceller */
} v34dx_echo_t;
void    v34dx_echo(const v34dx_t *p, v34dx_echo_t *e);

#endif
