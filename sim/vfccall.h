/* sim/vfccall: a V.FC caller for the tests (issue #43; its rates, #72),
 * built from vfc/'s blocks and the spec's caller side (vfc_impl_spec.md 10):
 *
 *   its 800 Hz for 302 ms at the answer tone's onset + 1.4425 s (spec 10
 *   row 2); 575 ms after it, its 1025 Hz channel (the answerer's
 *   modulator with the caller's pulse, vfc_c8_g; GPC): 85 symbols of
 *   alternation, 203 ones (where a real caller sends a message), then
 *   frames: C0 until our A0 is heard and 65 ms more, C1, C2, C3 x 4 (then
 *   a frame of its own, cx, when set: vfccall_webtv), C4
 *   until two copies of our echo of it are heard, then silence (spec 10
 *   rows 4-5; no marker, no probe: our answerer does not listen for them);
 *   its training 1 (GPC) 25 ms after our ones -> zeros switch reaches it
 *   (as its receiver hears it in its bits: vfccall_t.ours_sw),
 *   its zeros cut when our sequence 2 arrives, its sequence 2 (as in
 *   vfc-p7: 34 ones, the message, 404 ones, 01010101, R x 8, E x 4) and its
 *   data. Its R offers its rate and those under it, its E names its rate
 *   (vfccall_rate; 14400 unless set), whatever ours: a Courier set to one
 *   rate (&N) does the same. It decodes our A frames on 2400 Hz (vfc_f8rx)
 *   and keeps them.
 *
 * Its receiver trains on our training 1 (known: ones to ours_sw_at, then
 * zeros) and again on our sequence 2, known
 * through its absolute segment, then 4-point decisions through its
 * differential segment to our E (4 copies alike), our data at its rate
 * from the symbol after it. Not a model of a real modem's timing beyond
 * what the spec gives. */
#ifndef V90D_SIM_VFCCALL_H
#define V90D_SIM_VFCCALL_H
#include <stdint.h>
#include "../vfc/vfc.h"
#include "../vfc/vfc_s800.h"

#define VFCCALL_HEARD 32

typedef struct {
    int32_t    n;
    int32_t    tone;            /* samples of answer tone heard (-1: our 800 Hz due, at n0) */
    int32_t    n0;              /* our 800 Hz's first sample */
    int64_t    t_acc; int t_n;
    uint32_t   ph;
    /* its 1025 Hz channel */
    uint32_t   c_cf[5];         /* C0-C4, bits 15-39 (set after vfccall_init to change them) */
    uint32_t   ch_ph;
    int32_t    ch_n;            /* the channel's samples, from symbol 0's centre */
    int32_t    ch_k;            /* symbols pushed */
    uint8_t    ch_q[8], ch_qq;
    v34_scr_t  ch_scr;
    uint32_t   ch_bit;          /* data bits after the alternation */
    int        ch_frame;        /* the frame being sent (0-4), the copy, its bit */
    int        ch_copy, ch_fbit;
    int        ch_end;          /* 1: no more symbols */
    int32_t    a0_heard;        /* our A0 heard (its first copy's end), -1 not yet */
    int        a6_heard;        /* copies of its C4 heard back */
    vfc_f8rx_t f8;              /* our frames */
    uint32_t   heard[VFCCALL_HEARD];    /* ... as decoded, in order */
    int        n_heard;
    int        stage;           /* 0 tones, 1 training 1, 2 zeros, 3 sequence 2, 4 data */
    v34_params_t sh;
    vfc_mod_t  mod;
    vfc_trn_t  trn;
    vfc_seq2_t s2;
    /* Test a caller waiting on ones for a fresh rate delimiter and two
     * matching R words. Zero keeps the normal fixed schedule. */
    unsigned wait_sync, syncs, messages;
    vfc_msgrx_t msg;
    const vfc_rate_t *rate;     /* its R's fastest and its E's (vfccall_rate) */
    vfc_tdem_t tdem;            /* our sequence 2's differential segment */
    uint64_t   win;             /* ... its bits, the newest in bit 63 */
    uint32_t   nbits;
    uint16_t   e_heard;         /* our E (0: not yet) */
    vfc_enc_t  enc;
    uint32_t   sym;
    vfc_rx_t   rx;
    vfc_trn_t  known;
    int        rx_stage;        /* 0 wait our training 1, 1 train on it, 2 wait our seq 2, 3 train on it, 4 data */
    int64_t    e_acc; int e_n;
    v34_getbit_fn get;
    void      *user;
    /* its training's layout (vfccall_webtv; a Courier's at init): training
     * 1's S, its ones -> zeros switch (its symbol, from S's first), its
     * zeros at least this many, and both trainings' absolute segments one
     * symbol longer (abs_done: the extra one sent in this training) */
    uint16_t   t1_s;
    int32_t    t1_sw;
    int32_t    zeros_min;
    uint8_t    abs_extra;
    int32_t    abs_n, abs_done;     /* this training's absolute symbols more: due, sent */
    uint8_t    s2_heard;        /* our sequence 2's S heard (its zeros then cut) */
    /* a frame sent after C3 (bits 15-39) and its copies (0: none, a
     * Courier's), then C4; ch_x the copies sent so far */
    uint32_t   cx;
    int        cx_reps, ch_x;
    /* our training 1 as its receiver trains on it: the switch it assumes
     * (our symbol from S's first: 8628 a Courier's, vfccall_webtv 8373),
     * and the switch its bits show (16 zeros after 1000 ones, on 4-point
     * decisions from our differential segment on): ours_sw, its
     * receiver's symbol (0 our first 2-point symbol), -1 not heard. Its
     * training 1 goes out 74 symbols after ours_sw */
    int32_t    ours_sw_at;
    int32_t    ours_sw;
    uint16_t   sw_ones;
    uint8_t    sw_zeros;
    /* (0.8.12) a caller that trains after us (vfccall_late): its training
     * 1 from the first 5 ms block under -43 dBm0 after our switch is heard
     * (q_acc, q_n: that block's sum so far); s2_abs_more symbols more in
     * its sequence 2's absolute segment (its E that much later). tx_gain:
     * its training 1, sequence 2 and data, Q12 (4096 at init: the
     * answerer's level; set after vfccall_init for a quieter caller) */
    uint8_t    t1_late;
    int32_t    s2_abs_more;
    /* (0.8.13) a late caller's training 1 this many samples (a multiple of
     * 40) after our carrier has gone (0 at init: at once): a WebTV field
     * call of 2026-12-10 began its own 2.6 s after ours had ended */
    int32_t    t1_wait;
    int        tx_gain;
    int64_t    q_acc; int q_n;
    /* (0.8.13) its 800 Hz's phase reversed 180 degrees this many samples
     * before the tone ends, as a Courier's and a WebTV's are (170: 21.3
     * ms, bench captures 2026-12-09); 0 at init: none, a plain tone */
    int32_t    rev800;
    /* (0.9.0) its retrain request in data mode, as a Courier's after ATO1
     * (vfccall_retrain; vfc/README.md, "A retrain of the Courier's"): rt 0
     * none, 1 its carrier alone (its last training symbol's point) held
     * until it has heard our pattern and read our R, 2 its answer going
     * out (rt_sym its symbols from its reversal: 8 reversed, its R
     * RT_R_REPS times, its E 4 times), 3 its data again, 4 silent (its E
     * with no rate sent: its cleardown, as a Courier went quiet). Its receiver
     * (rx_stage 6): our alternation's symbols in a row (rt_alt; the last
     * point rt_px, rt_py), then our R and E on 4-point decisions through
     * our start-up descrambler (rt_tdem, rt_win, rt_bits); rt_r, rt_e as
     * read (0 none); its data receiver again from the symbol after our E.
     * rt_e_none: its E names no rate (a Courier's answer to our R with
     * none), whatever our R offers; rt_bps its rate for the retrain (0 its
     * own; under it, a drop); rt_e_sent its E as sent */
    uint8_t    rt, rt_e_none;
    uint16_t   rt_bps;
    const vfc_rate_t *tx_units; /* optional data amplitude override at this rate */
    uint16_t   rt_early_r;    /* nonzero: send this R after the short preamble without waiting for the answer */
    uint16_t   rt_min_alt;    /* require this many alternating symbols to hear the answer (0: default) */
    uint32_t   rt_sym;
    uint16_t   rt_alt, rt_r, rt_e, rt_e_sent;
    int32_t    rt_px, rt_py;
    vfc_tdem_t rt_tdem;
    uint64_t   rt_win;
    uint32_t   rt_bits;
} vfccall_t;


/* get: its data to send; put: ours as decoded (user for both) */
void    vfccall_init(vfccall_t *c, v34_getbit_fn get, v34_putbit_fn put, void *user);
/* after vfccall_init: its rate (vfc_rates; 14400 at init) */
void    vfccall_rate(vfccall_t *c, const vfc_rate_t *rate);
/* after vfccall_init: the training layout of a Rockwell-chipset caller (a
 * WebTV box, heard in a field call, 2026-12-09) in place of a Courier's:
 * training 1's S 256 symbols, its absolute segment 1024 symbols (the
 * Courier's 1023) and the same in sequence 2, its ones -> zeros switch at
 * the answerer's receiver's symbol 7936 (0: its first 2-point symbol; the
 * Courier's 8191), and at least 506 zeros before its sequence 2 even when
 * ours arrives sooner. Its sequence 2's content stays the Courier's.
 * Its frames as that box's: its own C0 and, after C3, five copies of a
 * frame with C0's step code (vfccall_t.cx) before C4. And its receiver
 * assumes OUR training 1 in its own layout (ones until our symbol 7936,
 * vfccall_t.ours_sw_at; the H3 hypothesis of the field calls, not
 * confirmed): an answerer whose switch is a Courier's leaves it training
 * on the wrong symbols over 7936-8190 */
void    vfccall_webtv(vfccall_t *c);
/* after vfccall_init (and vfccall_webtv): the WebTV of two field calls
 * (2026-12-10, from status data and spectrograms): its training 1 not 25
 * ms after our switch reaches it, over our zeros, but once our training 1
 * has ended (our carrier gone: a 5 ms block under -43 dBm0), and its E
 * late: s2_abs_more symbols more in its sequence 2's absolute segment (a
 * field call's ran 2950 symbols or more, 0.8.10's call 2) */
void    vfccall_late(vfccall_t *c, int32_t s2_abs_more);
/* (0.9.0) in data mode (vfccall_data): its retrain request from its next
 * symbol (vfccall_t.rt): its carrier alone until our answer's pattern and
 * R, then its reversal, its R (its rate and those under it), its E (its
 * rate if our R has it, else the fastest of ours under it; none with
 * rt_e_none), and data at that rate from the symbol after its E; its
 * receiver's data from the symbol after our E. Returns 0, or -1 (not in
 * data mode, or one under way) */
int     vfccall_retrain(vfccall_t *c);
/* A WebTV abandoning its short retrain for another 1025 Hz startup. */
void    vfccall_restart_webtv(vfccall_t *c, v34_getbit_fn get, v34_putbit_fn put, void *user);
int16_t vfccall_tick(vfccall_t *c, int16_t rx);
/* 1 once it decodes our data (its sequence 2 sent, ours received) */
static inline int vfccall_data(const vfccall_t *c) { return c->stage == 4 && c->rx_stage == 4 && (c->rt == 0 || c->rt == 3); }

#endif
