/* The answering modem behind a codec that receives in 16-bit linear and
 * still sends G.711 levels (the box's SLIC in linear mode), through
 * answer_tick_lin, against the same modem behind a G.711 codec on the same
 * line.
 *
 * The line is the one measured on the unit (HARDWARE.md): our transmitter at
 * -12 dBm0, its echo 9 dB down at the codec (about -21 dBm0), the caller
 * arriving no louder than that. A G.711 encoder quantises the sum, so the
 * steps the caller's signal is measured with are those of the echo's peaks;
 * a linear codec has a step of 1.
 *
 *   (a) V.34 from the caller: a V.34 call (sim/v34peer over test/line34.h)
 *       and the V.34 upstream of a V.90 call (sim/v92call: p34a, channel);
 *   (b) V.92 PCM upstream (sim/v92call: v92a, v92chan);
 *   (c) V.32bis, V.22bis and V.21 through the linear entry;
 *   (d) V.92 PCM upstream whose B1u comes a little late and on an offset
 *       (what a real modem and codec leave after training), and one from a
 *       caller off the clock, which must not reach data mode;
 *   and the two bench settings of answer_cfg: rx_linear reaches the V.92
 *   design, max_tx_code reaches INFO0d. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "../modem/answer.h"
#include "../modem/pcmenc.h"
#include "../modem/v14.h"
#include "../sim/v92call.h"
#include "../sim/v34peer.h"
#include "../sim/callpeer.h"
#include "../sim/channel.h"
#include "../sim/g711.h"
#include "../sim/v32call.h"
#include "../sim/v32line.h"
#include "line34.h"

/* x^7 + x^6 + 1 sent; the receiver predicts each bit from the seven before */
typedef struct { unsigned tx, rx; long n, bad; } prbs_t;
static int p_get(void *u)
{
    prbs_t *p = (prbs_t *)u;
    int b = ((p->tx >> 6) ^ (p->tx >> 5)) & 1;
    p->tx = ((p->tx << 1) | (unsigned)b) & 127;
    return b;
}
static void p_put(void *u, int bit)
{
    prbs_t *p = (prbs_t *)u;
    int want = ((p->rx >> 6) ^ (p->rx >> 5)) & 1;
    if (p->n >= 7 && want != (bit & 1)) p->bad++;
    p->rx = ((p->rx << 1) | (unsigned)(bit & 1)) & 127;
    p->n++;
}

#define TX_RMS   3961           /* -12 dBm0 */
#define ECHO_RMS 1405           /* 9 dB below it: -21 dBm0 */

static answer_t A; static v92call_t C; static v34peer_t P; static line34_t L; static prbs_t UA, UC;
static int LIN;
typedef struct { int ok, down, up, snr; long bad; } res_t;

/* one sample of the modem at whichever codec this run has; the codeword it
 * answers with goes to the line as that codeword's G.711 level */
static uint8_t a_octet(answer_t *a, int16_t rx)
{
    return LIN ? answer_tick_lin(a, rx) : answer_tick_pcm(a, pcm_encode(a->p2cfg.alaw, rx));
}
static int16_t a_tick(void *u, int16_t rx)
{
    answer_t *a = (answer_t *)u;
    return (int16_t)v90_octet_linear(a->p2cfg.alaw, a_octet(a, rx));
}
static int16_t c_tick(void *u, int16_t rx) { return v34peer_tick((v34peer_t *)u, rx); }

static void users(answer_cfg *ac, unsigned modes, int lin)
{
    memset(&UA, 0, sizeof UA); memset(&UC, 0, sizeof UC); UA.tx = 1; UC.tx = 77;
    memset(ac, 0, sizeof *ac);
    ac->level = TX_RMS; ac->modes = modes; ac->getbit = p_get; ac->putbit = p_put; ac->user = &UA;
    ac->rx_linear = lin;
    LIN = lin;
}

/* (a) a V.34 call. The hybrid of line34 has taps 0.6, 0.5, -0.3 (RMS gain
 * 0.837): 0.424 of it is 9 dB of loss; the caller (3000 RMS) arrives through
 * 0.468 at 1405 RMS. Line noise 8 RMS (-66 dBm0). */
static res_t v34_call(int lin)
{
    answer_cfg ac; v34peer_cfg pc; line34_cfg lc; long t; res_t r;
    memset(&lc, 0, sizeof lc);
    lc.law = 1; lc.rx_lin = lin; lc.d_ca = 24; lc.d_ac = 20; lc.gain = 0.468; lc.echo_a = 0.424; lc.echo_c = 0.3; lc.noise = 8;
    users(&ac, V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21, lin);
    v34peer_default(&pc, 3000);
    pc.dx.getbit = p_get; pc.dx.putbit = p_put; pc.dx.user = &UC;
    answer_init(&A, &ac);
    answer_v90_line(&A, 0, 0, 0);
    v34peer_init(&P, &pc); line34_init(&L, &lc);
    for (t = 0; t < 8000L * 30 && !(A.connected && P.state == VP_DATA) && A.phase != ANS_FAILED; t++) (void)line34_step(&L, a_tick, &A, c_tick, &P);
    UA.n = UA.bad = UC.n = UC.bad = 0;
    for (t = 0; t < 8000L * 3; t++) (void)line34_step(&L, a_tick, &A, c_tick, &P);
    r.ok = A.connected && A.modulation == ANS_MOD_V34 && !A.retraining && UA.n > 2L * A.rx_bitrate && UC.n > 2L * A.bitrate;
    r.down = A.bitrate; r.up = A.rx_bitrate; r.bad = UA.bad + UC.bad; r.snr = answer_snr_db10(&A);
    return r;
}

/* a V.90 or V.92 caller (sim/v92call). Its two line models are set for the
 * same echo: sim/channel has a one-tap hybrid, and the simulated analogue
 * modem asks for a downstream of about +0.6 dBm0 whatever INFO0d says, so
 * 0.08 gives the 1405 RMS; sim/v92chan's hybrid at 0.158 gives 1409 RMS
 * (the modem's own figure, echo_rms). The caller's signal: V.34 upstream at
 * 1405 RMS; PCM upstream with unit symbols at 1400 RMS. Line noise: -70 dBFS
 * (10 RMS) on sim/channel, 3 RMS on sim/v92chan. */
static double b1u_late, b1u_offset, b1u_settle, up_ppm;
static int up_shape;                                        /* v92chan line shape */
static double up_phase;                                     /* the caller's symbols come this part of a sample late in the whole call */
static double up_moves; static long up_moves_n;             /* the caller's timing moves so far in so many samples after the design's start */
static int cpds_lost;                                       /* the caller misses so many CPds: more time from the design to B1u */
static int up_first, up_filter;                             /* pcm_call: the first upstream rate, and whether the filter of v92_p34d.c was on */
static int up_ahead;                                        /* pcm_call: its position */
static uint32_t up_e2, up_e2_after;                         /* pcm_call: the decisions' mean squared error in the first data mode and after the renegotiation, Q4 */
static uint8_t last_tx;                                     /* pcm_call: the answerer's last octet */
static res_t pcm_call(int lin, int pcm_up, int max_tx_code)
{
    answer_cfg ac; v92call_cfg cc; long t, moved = 0; uint8_t atx = 0xFF; res_t r;
    users(&ac, ANS_MODE_V90 | ANS_MODE_V92 | V8_MOD_V22 | V8_MOD_V21, lin);
    ac.max_tx_code = max_tx_code;
    answer_init(&A, &ac);
    answer_v90_line(&A, -1, 0, 0);
    memset(&cc, 0, sizeof cc);
    cc.v92 = 1; cc.pcm_up = pcm_up; cc.lapm = 1; cc.rx_linear = lin;
    cc.echo_gain = 0.08; cc.echo_gain_pcm = 0.158; cc.echo_delay = 21; cc.level = ECHO_RMS; cc.up_level = 1400; cc.us_noise_dbfs = -70;
    cc.b1u_late = b1u_late; cc.b1u_offset = b1u_offset; cc.b1u_settle = b1u_settle; cc.up_ppm = up_ppm; cc.up_late = up_phase; cc.shape = up_shape;
    cc.getbit = p_get; cc.putbit = p_put; cc.user = &UC;
    v92call_init(&C, &cc);
    for (t = 0; t < 8000L * 60; t++) {
        if (cpds_lost && A.retrains == 0 && moved < up_moves_n && (moved || A.u.v92.dsn_state == 1)) {
            if (!moved) C.va.cfg.drop_cpd = cpds_lost;
            C.cfg.up_late = up_phase + up_moves * (double)++moved / (double)up_moves_n;
        }
        atx = a_octet(&A, lin ? v92call_tick_lin(&C, atx) : (int16_t)v90_octet_linear(0, v92call_tick(&C, atx)));
        if ((A.connected && !A.retraining && v92call_data(&C) && answer_moving(&A)) || A.phase == ANS_FAILED) break;
    }
    for (t = 0; t < 8400L * 3; t++) {
        if (t == 400) UA.n = UA.bad = UC.n = UC.bad = 0;    /* what was in the pipes when the pumps started */
        atx = a_octet(&A, lin ? v92call_tick_lin(&C, atx) : (int16_t)v90_octet_linear(0, v92call_tick(&C, atx)));
    }
    up_e2 = A.modulation == ANS_MOD_V92 ? A.u.v92.acc.dn.e2 : 0; up_e2_after = 0;
    up_first = A.rx_bitrate; up_filter = A.modulation == ANS_MOD_V92 && A.u.v92.dsn.u.refit.on;
    up_ahead = up_filter ? A.u.v92.dsn.u.refit.ahead : -1;
    if (cpds_lost && A.modulation == ANS_MOD_V92) {         /* and a rate renegotiation, begun by the caller */
        CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
        for (t = 0; t < 8000L * 10; t++) {
            if (t == 8000L * 7) UA.n = UA.bad = UC.n = UC.bad = 0;
            atx = a_octet(&A, lin ? v92call_tick_lin(&C, atx) : (int16_t)v90_octet_linear(0, v92call_tick(&C, atx)));
        }
        CHECK_EQ_I(A.u.v92.renegs, 1);
        up_e2_after = A.u.v92.acc.dn.e2;
    }
    last_tx = atx;
    r.ok = A.connected && A.modulation == (pcm_up ? ANS_MOD_V92 : ANS_MOD_V90) && A.retrains == 0 && UA.n > 2L * A.rx_bitrate && UC.n > 2L * A.bitrate;
    r.down = A.bitrate; r.up = A.rx_bitrate; r.bad = UA.bad + UC.bad; r.snr = answer_snr_db10(&A);
    if (r.bad <= 14) r.bad = 0;                             /* the two predictors take 7 bits each to lock */
    return r;
}

/* a V.92 call whose line drifts in data mode, evenly over 40 s: the echo by
 * the part echo, the caller's sampling time by late (samples) */
static res_t drift_call(double echo, double late)
{
    res_t r = pcm_call(1, 1, 0);
    double g = C.vch.cfg.echo_gain;
    uint8_t atx = last_tx;
    long t, n = 8000L * 40;
    UA.n = UA.bad = 0;
    for (t = 0; t < n; t++) {
        C.vch.cfg.echo_gain = g * (1 + echo * (double)t / (double)n);
        C.cfg.b1u_late = late * (double)t / (double)n;
        atx = a_octet(&A, v92call_tick_lin(&C, atx));
    }
    r.ok = r.ok && A.connected && A.modulation == ANS_MOD_V92 && A.retrains == 0;
    r.up = A.rx_bitrate; r.bad = UA.bad; r.snr = answer_snr_db10(&A);
    return r;
}

/* a V.92 call in data mode whose caller's sampling time moves by late
 * (samples) in s seconds (0: at once), 2 s with it standing there, and then a
 * rate renegotiation begun by the caller. *top: the largest squared error of
 * the decisions, Q4, *after: that after the renegotiation; *skew: the offset
 * the receiver followed, in samples */
static res_t moving_call(double late, double s, uint32_t *top, uint32_t *after, double *skew)
{
    res_t r = pcm_call(1, 1, 0);
    uint8_t atx = last_tx;
    long t, n = (long)(8000 * s), bad;
    int32_t from = A.u.v92.eq.up_skew;
    *top = 0;
    UA.n = UA.bad = 0;
    for (t = 0; t < n + 8000L * 2; t++) {
        C.cfg.up_late = up_phase + late * (t < n ? (double)t / (double)n : 1);
        atx = a_octet(&A, v92call_tick_lin(&C, atx));
        if (A.u.v92.acc.dn.e2 > *top) *top = A.u.v92.acc.dn.e2;
    }
    *skew = (A.u.v92.eq.up_skew - from) / 1048576.0;
    r.ok = r.ok && A.connected && A.modulation == ANS_MOD_V92 && A.u.v92.rate_drops == 0 && A.u.v92.renegs == 0;
    bad = UA.bad;
    CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
    for (t = 0; t < 8000L * 6; t++) {
        if (t == 8000L * 4) UA.n = UA.bad = 0;
        atx = a_octet(&A, v92call_tick_lin(&C, atx));
    }
    *after = A.u.v92.acc.dn.e2;
    r.ok = r.ok && A.u.v92.renegs == 1 && A.retrains == 0;
    r.up = A.rx_bitrate; r.bad = bad + (UA.bad > 7 ? UA.bad : 0);   /* (the predictor takes 7 bits to lock) */
    return r;
}

/* a V.92 call that the caller retrains; the caller's timing moves by late
 * (samples) in the 1 s after the start of the retrain's design. *e2: the
 * decisions' squared error after it, Q4 */
static res_t retrained_call(double late, uint32_t *e2)
{
    res_t r;
    uint8_t atx;
    long t, moved = 0, data = 0;
    up_moves = 0; cpds_lost = 0;
    r = pcm_call(1, 1, 0);
    atx = last_tx;
    v92call_retrain(&C);
    for (t = 0; t < 8000L * 40 && data < 8000L * 4; t++) {
        if (A.retraining && moved < 8000 && (moved || (A.phase == ANS_P3X && A.u.v92.dsn_state == 1))) {
            if (!moved) C.va.cfg.drop_cpd = 6;
            C.cfg.up_late = up_phase + late * (double)++moved / 8000;
        }
        atx = a_octet(&A, v92call_tick_lin(&C, atx));
        if (moved && A.connected && !A.retraining && v92call_data(&C)) { if (data++ == 8000L * 2) UA.n = UA.bad = 0; }
    }
    *e2 = A.modulation == ANS_MOD_V92 ? A.u.v92.acc.dn.e2 : 0;
    r.ok = r.ok && data > 0 && A.connected && A.modulation == ANS_MOD_V92 && A.retrains == 1 && UA.n > A.rx_bitrate;
    r.up = A.rx_bitrate; r.bad = UA.bad > 7 ? UA.bad : 0;       /* (the predictor takes 7 bits to lock) */
    return r;
}

/* a V.92 call whose data comes 0.004 of a sample late, 1 s in: ms long noise of
 * RMS rms in place of the line (0: silence), or added to it (add). Returns how
 * far the followed offset went from where it was, at most, in samples; *left:
 * the same after the noise */
static double skew_pulled(int ms, int rms, int add, res_t *r, double *left)
{
    uint8_t atx;
    int32_t from;
    uint32_t seed = 1;
    double most = 0;
    long t, n = 8L * ms;
    b1u_late = 0.004;
    *r = pcm_call(1, 1, 0);
    b1u_late = 0;
    atx = last_tx;
    from = A.u.v92.eq.up_skew;
    for (t = 0; t < n + 8000L * 4; t++) {
        int32_t x = v92call_tick_lin(&C, atx);
        double d;
        if (t < n) {
            seed = seed * 1103515245u + 12345u;
            x = x * add + (int32_t)((seed >> 16) & 0x7FFF) * (2 * rms) / 18918 - rms * 32767 / 18918;    /* uniform */
        }
        atx = a_octet(&A, (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x));
        d = fabs((A.u.v92.eq.up_skew - from) / 1048576.0);
        if (t == n) *left = 0;
        if (d > *left) *left = d;
        if (d > most) most = d;
    }
    r->ok = r->ok && A.connected && A.modulation == ANS_MOD_V92 && A.retrains == 0;
    return most;
}

/* a V.92 call in data mode, 1 s in: a burst of noise (ms long, RMS rms) at the
 * codec, or the baseline put `off` spacings beside the right one; 10 s more.
 * bad: the wrong bits from `from` ms after the burst's start on */
static res_t upset_call(int ms, int rms, int off, int from)
{
    res_t r = pcm_call(1, 1, 0);
    uint32_t seed = 1;
    uint8_t atx = last_tx;
    long t;
    for (t = 0; t < 8000L * 11; t++) {
        int32_t in = v92call_tick_lin(&C, atx);
        if (t == 8000 && off) A.u.v92.base_q4 += off * 16 * (A.u.v92.cpd.map.pt[0][1] - A.u.v92.cpd.map.pt[0][0]);
        if (t >= 8000 && t < 8000 + 8L * ms) {
            seed = seed * 1103515245u + 12345u;
            in += (int32_t)((seed >> 16) & 0x7FFF) * (2 * rms) / 18918 - rms * 32767 / 18918;    /* uniform */
        }
        if (t == 8000 + 8L * from) UA.n = UA.bad = 0;
        atx = a_octet(&A, (int16_t)(in > 32767 ? 32767 : in < -32768 ? -32768 : in));
    }
    r.ok = r.ok && A.connected && A.modulation == ANS_MOD_V92 && A.retrains == 0 && UA.n > 7L * A.rx_bitrate;
    r.up = A.rx_bitrate; r.bad = UA.bad; r.snr = answer_snr_db10(&A);
    return r;
}

/* a V.92 call in data mode with a component at 4000 Hz on the line, alt
 * spacings of the points large, which grows from nothing in the first second.
 * 2 s in, with side 1 or -1, the receiver is put where it reads every other
 * symbol one point off: the baseline moved by half a spacing, the followed
 * component by as much as its limit lets it. The call then goes on for 10 s.
 * bad: the wrong bits from 0.1 s after that on, or without a side after 1 s.
 * Where the limit leaves less than 3/8 of half a spacing of the component's
 * move, every symbol can end one point off, which level_check takes up to
 * 0.8 s to put right: from 1 s after it on */
static res_t every_other_call(double alt, int base_side, int alt_side)
{
    res_t r = pcm_call(1, 1, 0);
    v92d_t *p = &A.u.v92;
    int32_t gap = p->cpd.map.pt[0][1] - p->cpd.map.pt[0][0], most = gap / 2 * 12;
    uint8_t atx = last_tx;
    long t, from = 8000;
    for (t = 0; t < 8000L * 12; t++) {
        double a = alt * gap * (t < 8000 ? (double)t / 8000 : 1);
        int32_t in = v92call_tick_lin(&C, atx) + (int32_t)lround(t & 1 ? -a : a);
        if (t == 16000 && base_side) {
            int32_t was = p->fo.alt_q4;
            p->base_q4 += base_side * gap * 8;
            p->fo.alt_q4 += alt_side * gap * 8;
            if (p->fo.alt_q4 > most) p->fo.alt_q4 = most;
            if (p->fo.alt_q4 < -most) p->fo.alt_q4 = -most;
            from = t + (labs((long)(p->fo.alt_q4 - was)) > gap * 3 ? 800 : 8000);
        }
        if (t == from) UA.n = UA.bad = 0;
        atx = a_octet(&A, (int16_t)(in > 32767 ? 32767 : in < -32768 ? -32768 : in));
    }
    r.ok = r.ok && A.connected && A.modulation == ANS_MOD_V92 && A.retrains == 0 && UA.n > 9L * A.rx_bitrate;
    r.up = A.rx_bitrate; r.bad = UA.bad; r.snr = answer_snr_db10(&A);
    return r;
}

/* (h) faults of the line inside B1u, at a linear or a G.711 codec (lin). The
 * call is run once to shortly before the first start-up's B1u, or that of a
 * rate renegotiation after it, and kept there; b1u_faulty goes on from that point
 * with a fault, and with 1 s of data where the start-up is not given up */
static struct { answer_t a; v92call_t c; prbs_t ua, uc; uint8_t atx; } K[2], B;
static long b1u_in;                     /* samples from B to the first symbol of B1u */
static uint32_t b1u_seed = 5;
static int b1u_passed;                  /* b1u_faulty: B1u ended and had wrong bits after its first frames */
static uint8_t b1u_tick(uint8_t atx, int32_t add, int silent)
{
    int32_t in = LIN ? v92call_tick_lin(&C, atx) : v90_octet_linear(0, v92call_tick(&C, atx));
    in = silent ? 0 : in + add;
    return a_octet(&A, (int16_t)(in > 32767 ? 32767 : in < -32768 ? -32768 : in));
}
static void b1u_reach(int lin, int reneg)
{
    answer_cfg ac; v92call_cfg cc; long t, at[2] = { 0, 0 }; int k = 0; uint8_t atx = 0xFF;
    const v92d_t *p = &A.u.v92;
    users(&ac, ANS_MODE_V90 | ANS_MODE_V92 | V8_MOD_V22 | V8_MOD_V21, lin);
    answer_init(&A, &ac);
    answer_v90_line(&A, -1, 0, 0);
    memset(&cc, 0, sizeof cc);
    cc.v92 = 1; cc.pcm_up = 1; cc.lapm = 1; cc.rx_linear = lin;
    cc.echo_gain = 0.08; cc.echo_gain_pcm = 0.158; cc.echo_delay = 21; cc.level = ECHO_RMS; cc.up_level = 1400; cc.us_noise_dbfs = -70;
    cc.getbit = p_get; cc.putbit = p_put; cc.user = &UC;
    v92call_init(&C, &cc);
    if (reneg) {
        for (t = 0; t < 8000L * 60 && !(A.connected && A.phase == ANS_V92 && v92call_data(&C)); t++) atx = b1u_tick(atx, 0, 0);
        for (t = 0; t < 8000; t++) atx = b1u_tick(atx, 0, 0);
        CHECK_EQ_I(v92call_renegotiate(&C, 0), 0);
    }
    for (t = 0; t < 8000L * 60 && !((A.phase == ANS_P3X || A.phase == ANS_V92) && p->b1_left > 0); t++) {
        if (t % 800 == 0) {
            k ^= 1; at[k] = t;
            K[k].a = A; K[k].c = C; K[k].ua = UA; K[k].uc = UC; K[k].atx = atx;
        }
        atx = b1u_tick(atx, 0, 0);
    }
    CHECK(p->b1_left > 0);
    k ^= 1;                             /* the older one: 100 ms before this at least */
    B = K[k];
    b1u_in = t - at[k] - (p->trn.k - (p->m_b1u + p->dsn.dly));
}

enum { F_BURST, F_SILENCE, F_NOISE };
/* a fault of n samples from B1u's sample k on, its size in half spacings of
 * the points; again `every` samples later, 0: once. 1: B1u was accepted. *bad:
 * the wrong bits of 1 s of data from 0.1 s after B1u's end on */
static int b1u_faulty(int kind, long k, long n, double size, long every, long *bad)
{
    /* what a radio pulse leaves on a line, three times 5 samples apart */
    static const double pulse[13] = { -.8, -1, -.65, 0, .45, -.6, -.85, -.5, .1, .7, -.05, -.45, -.25 };
    const v92d_t *p = &A.u.v92;
    uint32_t seed = b1u_seed;
    uint8_t atx;
    long t;
    int32_t left = 0;
    b1u_passed = 0;
    A = B.a; C = B.c; UA = B.ua; UC = B.uc; atx = B.atx;
    for (t = -b1u_in; t < V92_B1U_FRAMES * V92_DFRAME + 8800; t++) {
        int32_t add = 0;
        long at = t - k;
        int silent = 0;
        if (at >= 0 && every) at %= every;
        if (at >= 0 && at < n) {
            double h = size * (p->cpd.map.pt[0][1] - p->cpd.map.pt[0][0]) / 2;
            seed = seed * 1103515245u + 12345u;
            if (kind == F_SILENCE) silent = 1;
            else if (kind == F_BURST) add = (int32_t)lround(h * pulse[at % 13]);
            else add = (int32_t)lround(h * (((seed >> 16) & 0x7FFF) / 16383.5 - 1));
        }
        if (t == V92_B1U_FRAMES * V92_DFRAME + 800) UA.n = UA.bad = 0;
        atx = b1u_tick(atx, add, silent);
        if (A.retrains) return 0;
        if (left > 0 && p->b1_left == 0) b1u_passed = p->b1_bad > 8 && p->b1_bad_tail;
        left = p->b1_left;
    }
    *bad = UA.bad <= 7 ? 0 : UA.bad;
    if (kind != F_NOISE || n < 1000) { CHECK_EQ_I(A.modulation, ANS_MOD_V92); CHECK(UA.n > A.rx_bitrate * 9L / 10); }
    return 1;
}

/* (c) V.22bis and V.21 callers (sim/callpeer over sim/channel): the
 * channel's sample before its mu-law encoder is what a linear codec hands us */
static void slow_call(int use_v8, unsigned caller_modes, int want_mod, int want_rate)
{
    static const double one[1] = { 1.0 };
    static const char *msg_c = "caller says hello, 0123456789", *msg_a = "answerer replies: ~{}[] OK";
    channel_cfg cfg; channel_t ch; static callpeer_t c; static v14_t dte; answer_cfg ac;
    char got_a[64], got_c[64]; int na = 0, nc = 0, n, up = -1, sent = 0; int16_t ctx = 0; uint8_t atx = 0xFF;
    memset(&cfg, 0, sizeof cfg); memset(got_a, 0, sizeof got_a); memset(got_c, 0, sizeof got_c);
    cfg.ds_noise_dbfs = -55.0; cfg.us_noise_dbfs = -55.0;
    cfg.ds_taps = one; cfg.ds_ntaps = 1; cfg.us_taps = one; cfg.us_ntaps = 1;
    cfg.echo_gain = 0.2; cfg.echo_delay = 21; cfg.full_scale = 32124.0; cfg.seed = 17;
    channel_init(&ch, &cfg);
    v14_init(&dte);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = V8_MOD_V22 | V8_MOD_V21; ac.getbit = v14_getbit; ac.putbit = v14_putbit; ac.user = &dte;
    ac.rx_linear = 1;
    answer_init(&A, &ac);
    callpeer_init(&c, use_v8, caller_modes, 1, 3000);
    for (n = 0; n < 26 * 8000; n++) {
        double client_rx;
        channel_tick(&ch, atx, (double)ctx, &client_rx, NULL);
        atx = answer_tick_lin(&A, ch.us_lin);
        ctx = callpeer_tick(&c, (int16_t)lround(client_rx));
        if (up < 0 && A.connected && c.connected) up = n;
        if (up >= 0 && !sent && n > up + 2000) {
            v14_write(&c.dte, (const uint8_t *)msg_c, (int)strlen(msg_c));
            v14_write(&dte, (const uint8_t *)msg_a, (int)strlen(msg_a));
            sent = 1;
        }
        if (sent) {
            na += v14_read(&dte, (uint8_t *)got_a + na, 63 - na);
            nc += v14_read(&c.dte, (uint8_t *)got_c + nc, 63 - nc);
        }
    }
    CHECK(up > 0); CHECK_EQ_I(A.modulation, want_mod); CHECK_EQ_I(A.bitrate, want_rate);
    CHECK(!strcmp(got_a, msg_c)); CHECK(!strcmp(got_c, msg_a));
    printf("  linear entry, %s: connected after %.1f s at %d bit/s, text both ways %s\n", want_mod == ANS_MOD_V21 ? "V.21" : "V.22bis",
           up / 8000.0, A.bitrate, !strcmp(got_a, msg_c) && !strcmp(got_c, msg_a) ? "intact" : "DAMAGED");
}

/* (c) V.32bis (sim/v32call over sim/v32line without a codec of its own: our
 * codewords go to the line as their G.711 levels, what comes back is linear) */
static v32call_t VC; static long vc_wait;
static struct { uint32_t l; int n; } s_a, s_c;
static struct { uint32_t l; int zeros, synced; long bits, errs; } k_a, k_c;
static int v32_src(void *u)
{
    (void)u;
    if (s_a.n < 65) return s_a.n++ == 64;
    s_a.l = s_a.l * 1103515245u + 12345u;
    return (s_a.l >> 16) & 1;
}
static int v32_csrc(void *u)
{
    (void)u;
    if (s_c.n < 65) return s_c.n++ == 64;
    s_c.l = s_c.l * 1103515245u + 12345u;
    return (s_c.l >> 16) & 1;
}
static void v32_chk(void *u, int b)
{
    (void)u;
    if (!k_a.synced) { if (!b) k_a.zeros++; else { if (k_a.zeros >= 48) k_a.synced = 1; k_a.zeros = 0; } return; }
    k_a.l = k_a.l * 1103515245u + 12345u; k_a.bits++; k_a.errs += b != (int)((k_a.l >> 16) & 1);
}
static void v32_cchk(void *u, int b)
{
    (void)u;
    if (!k_c.synced) { if (!b) k_c.zeros++; else { if (k_c.zeros >= 48) k_c.synced = 1; k_c.zeros = 0; } return; }
    k_c.l = k_c.l * 1103515245u + 12345u; k_c.bits++; k_c.errs += b != (int)((k_c.l >> 16) & 1);
}
static double v32_peer(void *u, double rx)
{
    (void)u;
    if (vc_wait > 0) { vc_wait--; return 0; }
    return v32call_tick(&VC, rx);
}
static void v32_call(void)
{
    static v32line_t VL;
    answer_cfg ac; vc_cfg cc; v32line_cfg lc; long t; int16_t rx = 0;
    memset(&s_a, 0, sizeof s_a); memset(&s_c, 0, sizeof s_c); memset(&k_a, 0, sizeof k_a); memset(&k_c, 0, sizeof k_c);
    s_a.l = k_c.l = 1; s_c.l = k_a.l = 7;
    memset(&lc, 0, sizeof lc);
    lc.mulaw = 0; lc.loss_db = 6; lc.delay = 200; lc.near_db = 15; lc.far_db = 20; lc.c_near_db = 15; lc.c_far_db = 20;
    lc.noise_a_dbm0 = -300; lc.noise_c_dbm0 = -300; lc.seed = 1;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21; ac.getbit = v32_src; ac.putbit = v32_chk; ac.rx_linear = 1;
    answer_init(&A, &ac);
    answer_v90_line(&A, 0, 0, 0);
    memset(&cc, 0, sizeof cc);
    cc.level = 3000; cc.rates = V32_RALL; cc.trn_len = 1280; cc.getbit = v32_csrc; cc.putbit = v32_cchk; cc.user = NULL;
    v32call_init(&VC, &cc);
    v32line_init(&VL, &lc);
    vc_wait = 8000;                     /* a caller without V.8: AA after a second of answer tone */
    for (t = 0; t < 8000L * 40; t++) {
        rx = v32line_tick(&VL, (int16_t)v90_octet_linear(0, answer_tick_lin(&A, rx)), v32_peer, NULL);
        if (A.connected && !A.retraining && VC.connected && VC.state == VCS_DATA) break;
    }
    for (t = 0; t < 8000L * 3; t++) rx = v32line_tick(&VL, (int16_t)v90_octet_linear(0, answer_tick_lin(&A, rx)), v32_peer, NULL);
    CHECK_EQ_I(A.modulation, ANS_MOD_V32BIS); CHECK_EQ_I(A.bitrate, 14400);
    CHECK(k_a.bits > 14400L * 2); CHECK(k_c.bits > 14400L * 2);
    CHECK_EQ_I(k_a.errs, 0); CHECK_EQ_I(k_c.errs, 0);
    printf("  linear entry, V.32bis: %d bit/s; %ld / %ld bits, %ld / %ld bad\n", A.bitrate, k_c.bits, k_a.bits, k_c.errs, k_a.errs);
}

static void show(const char *what, res_t c, res_t l)
{
    printf("  %-28s companded receive: %d bit/s up (%d down), SNR %d.%d dB; linear receive: %d bit/s up (%d down), SNR %d.%d dB\n",
           what, c.up, c.down, c.snr / 10, c.snr % 10, l.up, l.down, l.snr / 10, l.snr % 10);
}

int main(void)
{
    res_t c, l;
    uint32_t q_comp, q_lin;
    int n;

    /* (a) V.34 */
    c = v34_call(0); l = v34_call(1);
    show("V.34 call:", c, l);
    CHECK(c.ok); CHECK(l.ok); CHECK_EQ_I(c.bad, 0); CHECK_EQ_I(l.bad, 0);
    CHECK(c.up >= 21600 && c.up <= 28800);          /* what the unit gets today */
    CHECK(l.up >= c.up + 2400);
    CHECK(l.down >= c.down);

    /* (a) the V.34 upstream of a V.90 call */
    c = pcm_call(0, 0, 0); l = pcm_call(1, 0, 0);
    show("V.90, V.34 upstream:", c, l);
    CHECK(c.ok); CHECK(l.ok); CHECK_EQ_I(c.bad, 0); CHECK_EQ_I(l.bad, 0);
    CHECK(l.up >= c.up + 2400);
    CHECK(l.snr >= c.snr + 60);
    CHECK_EQ_I(l.down, c.down);
    CHECK_EQ_I(A.p2cfg.max_tx_code, ANS_MAX_TX_CODE);
    CHECK_EQ_I(C.p2.info0d.max_tx_power, ANS_MAX_TX_CODE);

    /* (b) V.92 PCM upstream. The companded design keeps the points apart by
     * the quantiser's steps at 1.5 times the echo RMS; the linear one does
     * not, and allows 40 dB below the echo for what the canceller leaves
     * (34 dB with a quantiser in the path): v92/v92_design.c */
    c = pcm_call(0, 1, 0);
    q_comp = A.u.v92.q_quiet;
    CHECK_EQ_I(A.u.v92.cfg.rx_linear, 0); CHECK_EQ_I(A.u.v92.dsn.cfg.rx_linear, 0);
    l = pcm_call(1, 1, 0);
    q_lin = A.u.v92.q_quiet;
    show("V.92, PCM upstream:", c, l);
    CHECK(c.ok); CHECK(l.ok); CHECK_EQ_I(c.bad, 0); CHECK_EQ_I(l.bad, 0);
    CHECK(c.up >= 24000 && c.up <= 29333);
    CHECK(l.up >= c.up + 8000);
    CHECK_EQ_I(l.down, c.down);
    CHECK_EQ_I(A.u.v92.cfg.rx_linear, 1); CHECK_EQ_I(A.u.v92.dsn.cfg.rx_linear, 1);
    CHECK(q_comp > 100); CHECK_EQ_I(q_lin, 0); CHECK_EQ_I(A.u.v92.q_trn, 0);
    /* the canceller learnt on in Jd, and the design still has TRN1d's noise */
    CHECK(A.u.v92.jd_ref > 0); CHECK_EQ_I(A.u.v92.dsn.cfg.noise, A.u.v92.jd_ref);
    printf("    echo at the codec %lu RMS; quantiser variance while the caller is silent: companded %lu, linear %lu\n",
           (unsigned long)A.u.v92.echo_rms, (unsigned long)q_comp, (unsigned long)q_lin);

    /* the announced maximum power is a run-time setting: INFO0d carries it,
     * and the V.92 design predicts the data mode echo from it */
    {
        int rms23 = A.u.v92.cfg.down_rms;
        l = pcm_call(1, 1, 11);
        CHECK(l.ok); CHECK_EQ_I(l.bad, 0);
        CHECK_EQ_I(A.p2cfg.max_tx_code, 11);
        CHECK_EQ_I(C.p2.info0d.max_tx_power, 11);
        CHECK(A.u.v92.cfg.down_rms > rms23 * 19 / 10 && A.u.v92.cfg.down_rms < rms23 * 21 / 10);   /* 6 dB */
        printf("    maximum power code 11 (-6 dBm0) announced: V.92 %d bit/s up, %d down\n", l.up, l.down);
    }

    /* (d) the points of a linear design are close together, so B1u a few
     * thousandths of a sample off, or on an offset of a few units, is
     * decided wrong unless both are measured */
    {
        static const struct { double late, offset; } d[] = {
            { 0.005, 0 }, { -0.005, 0 }, { 0, 15 }, { 0, -15 }, { 0.005, 15 }, { -0.005, -15 }, { 0.01, 10 }, { 0, 30 } };
        static const double ppm[] = { 1, -1, 1.5, -1.5, 2 };
        unsigned i;
        c = pcm_call(1, 1, 0);
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            b1u_late = d[i].late; b1u_offset = d[i].offset;
            l = pcm_call(1, 1, 0);
            printf("  B1u %6.3f of a sample late, offset %3.0f: fit %d of %d, retrains %ld, %d bit/s up, %ld bad bits, SNR %d.%d dB\n",
                   b1u_late, b1u_offset, A.u.v92.b1u_fit, V92D_UP_EST, (long)A.retrains, l.up, l.bad, l.snr / 10, l.snr % 10);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK_EQ_I(l.up, c.up);
            CHECK(l.snr >= c.snr - 20);                 /* (24 noise seeds: 1.5 dB less at worst) */
        }
        b1u_late = b1u_offset = 0;
        /* a codec's high-pass filter still settling from what came before
         * B1u: a level over half the spacing of the points at its start */
        {
            static const double at[] = { 100, 200, 400, 700, 1000, -200, -400, -700, -1000 };
            for (i = 0; i < sizeof at / sizeof at[0]; i++) {
                b1u_settle = at[i];
                l = pcm_call(1, 1, 0);
                printf("  the line settling from %5.0f before B1u: fit %d of %d, modulation %d, retrains %ld, %d bit/s up, %ld bad bits, SNR %d.%d dB\n",
                       b1u_settle, A.u.v92.b1u_fit, V92D_UP_EST, A.modulation, (long)A.retrains, l.up, l.bad, l.snr / 10, l.snr % 10);
                CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK_EQ_I(l.up, c.up);
            }
            b1u_settle = 0;
        }
        /* a caller whose timing still settles between the design and B1u, by
         * little (B1u fits without the filter too) and by much, and
         * one off the clock with as much time between them */
        {
            static const struct { double by, s, ppm; } mv[] = {
                { 0.02, 1.0, 0 }, { -0.02, 1.0, 0 }, { 0.05, 1.5, 0 }, { -0.05, 1.5, 0 },
                { 0.003, 1.0, 0 }, { -0.003, 1.0, 0 }, { 0.0075, 1.0, 0 }, { -0.0075, 1.0, 0 }, { 0.0095, 1.0, 0 }, { -0.0095, 1.0, 0 }, { 0, 1, 1 }, { 0, 1, -1 }, { 0, 1, 5 } };
            uint32_t e2;
            cpds_lost = 6;
            up_moves = up_ppm = 0; up_moves_n = 0;
            l = pcm_call(1, 1, 0); e2 = up_e2;
            CHECK(l.ok); CHECK_EQ_I(up_filter, 0); CHECK(e2 > 0);
            for (i = 0; i < sizeof mv / sizeof mv[0]; i++) {
                up_moves = mv[i].by; up_moves_n = (long)(8000 * mv[i].s); up_ppm = mv[i].ppm;
                l = pcm_call(1, 1, 0);
                printf("  the caller's timing moves by %7.4f of a sample in %.1f s after the design, clock %2.0f ppm off: fit %d of %d, modulation %d, retrains %ld, %d bit/s up, %d after a renegotiation, %ld bad bits, SNR %d.%d dB, error squared %.1f, %.1f after\n",
                       up_moves, mv[i].s, up_ppm, A.u.v92.b1u_fit, V92D_UP_EST, A.modulation, (long)A.retrains, up_first, l.up, l.bad, l.snr / 10, l.snr % 10, up_e2 / 16.0, up_e2_after / 16.0);
                CHECK_EQ_I(l.bad, 0);
                if (up_ppm != 0) { CHECK_EQ_I(A.modulation, ANS_MOD_V90); CHECK_EQ_I(A.retrains, 1); continue; }
                CHECK(l.ok); CHECK_EQ_I(up_first, c.up); CHECK(l.up >= c.up - 1334); CHECK(l.snr >= c.snr - 20);
                /* the error of a caller whose timing did not move: 15; at 0.0095 of a sample
                 * the slope alone leaves 53 */
                CHECK_EQ_I(up_filter, 1); CHECK(up_e2 <= e2 + e2 / 8); CHECK(up_e2_after <= e2 + e2 / 8);
            }
            /* the same behind a codec with a steep edge: the error near 4 kHz has a
             * tail before or after the symbol, by the phase of the caller's symbols,
             * and the filter has to reach to that side */
            {
                static const struct { double phase, by; int ahead, most; } st[] = {
                    { 0.55, 0.02, 4, 100 }, { 0.55, -0.02, 4, 45 }, { 0.75, 0.02, 28, 80 }, { 0.8, -0.02, 28, 90 } };
                up_ppm = 0; up_shape = 3; up_moves_n = 8000;
                for (i = 0; i < sizeof st / sizeof st[0]; i++) {
                    up_phase = st[i].phase; up_moves = st[i].by;
                    l = pcm_call(1, 1, 0);
                    printf("  steep codec edge, symbols %.2f of a sample late, the timing moves by %5.2f after the design: filter %2d samples ahead, retrains %ld, %d bit/s up, %ld bad bits, error squared %.1f, %.1f after a renegotiation\n",
                           up_phase, up_moves, up_ahead, (long)A.retrains, up_first, l.bad, up_e2 / 16.0, up_e2_after / 16.0);
                    CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK_EQ_I(up_ahead, st[i].ahead);
                    CHECK(up_e2 <= (uint32_t)st[i].most * 16); CHECK(up_e2_after <= 16 * 16);
                }
                up_shape = 0; up_phase = 0;
            }
            up_moves = up_ppm = 0; cpds_lost = 0;
        }
        /* a slow clock error looks like a small constant one over the few
         * symbols measured, and data mode then drifts away: V.90 instead */
        for (i = 0; i < sizeof ppm / sizeof ppm[0]; i++) {
            up_ppm = ppm[i];
            l = pcm_call(1, 1, 0);
            printf("  the caller's clock %4.1f ppm off: modulation %d, retrains %ld, %d bit/s up, %ld bad bits\n",
                   up_ppm, A.modulation, (long)A.retrains, l.up, l.bad);
            CHECK(A.connected); CHECK_EQ_I(A.modulation, ANS_MOD_V90); CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(l.bad, 0);
        }
        up_ppm = 0;
    }

    /* (e) the echo path and the caller's timing drift slowly in data mode,
     * and the receiver follows both */
    {
        static const struct { double echo, late; } d[] = {
            { 0.06, 0 }, { -0.06, 0 }, { 0, 0.008 }, { 0, -0.008 }, { 0.06, 0.008 } };
        unsigned i;
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            l = drift_call(d[i].echo, d[i].late);
            printf("  drift over 40 s: echo %+.0f %%, timing %+.3f of a sample: retrains %ld, %d bit/s up, %ld bad bits, SNR %d.%d dB\n",
                   100 * d[i].echo, d[i].late, (long)A.retrains, l.up, l.bad, l.snr / 10, l.snr % 10);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK_EQ_I(l.up, c.up); CHECK(l.snr >= 550);
        }
    }

    /* a caller whose clock settles in data mode: its sampling time moves by some
     * thousandths of a sample within seconds, which the slow follower alone
     * (time constant 8 s) corrects too late; the renegotiation after it designs
     * on an estimate that still has the old time */
    {
        static const struct { double late, s; } d[] = { { 0, 0 }, { 0, 4 },
            { 0.004, 4 }, { -0.004, 4 }, { 0.004, 1 }, { -0.004, 1 }, { 0.004, 16 }, { -0.004, 16 }, { 0.004, 0 }, { -0.004, 0 }, { 0.008, 4 }, { -0.008, 4 } };
        uint32_t top, after, still = 0;
        double skew;
        unsigned i;
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            l = moving_call(d[i].late, d[i].s, &top, &after, &skew);
            if (i == 0) still = top;
            printf("  the caller's timing moves by %6.3f of a sample in %2.0f s of data mode: followed %7.4f, error squared up to %.1f, %.1f after a renegotiation, %d bit/s up, %ld bad bits\n",
                   d[i].late, d[i].s, skew, top / 16.0, after / 16.0, l.up, l.bad);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK_EQ_I(l.up, c.up);
            CHECK(d[i].late == 0 ? fabs(skew) < 0.0002 : skew * d[i].late < 0 && fabs(skew) > 0.6 * fabs(d[i].late));
            CHECK(top <= still + still * fabs(d[i].late) / 0.004); CHECK(after <= still + still / 2);
        }
    }

    /* the same behind a codec with a steep edge: the renegotiation's filter has
     * to reach to the side of the error's tail too */
    {
        static const struct { double phase, late; int ahead, most; } d[] = {
            { 0.6, 0.006, 4, 20 }, { 0.6, -0.006, 4, 20 }, { 0.75, 0.006, 28, 22 }, { 0.75, -0.006, 28, 22 } };
        uint32_t top, after;
        double skew;
        unsigned i;
        up_shape = 3;
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            const v92_refit_t *f = &A.u.v92.dsn.u.refit;
            up_phase = d[i].phase;
            l = moving_call(d[i].late, 4, &top, &after, &skew);
            printf("  steep codec edge, symbols %.2f of a sample late, the timing moves by %6.3f in 4 s of data mode: error squared %.1f after a renegotiation, filter %2d samples ahead, %ld bad bits\n",
                   up_phase, d[i].late, after / 16.0, f->on ? f->ahead : -1, l.bad);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK(f->on); CHECK_EQ_I(f->ahead, d[i].ahead); CHECK(after <= (uint32_t)d[i].most * 16);
        }
        for (i = 0; i < 2; i++) {
            const v92_refit_t *f = &A.u.v92.dsn.u.refit;
            up_phase = i ? 0.75 : 0.55;
            l = retrained_call(0.02, &after);
            printf("  steep codec edge, symbols %.2f of a sample late, a retrain, the timing moves by 0.02 after its design: modulation %d, retrains %ld, %d bit/s up, error squared %.1f, filter %2d samples ahead, %ld bad bits\n",
                   up_phase, A.modulation, (long)A.retrains, l.up, after / 16.0, l.ok && f->on ? f->ahead : -1, l.bad);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0); CHECK(f->on); CHECK_EQ_I(f->ahead, i ? 28 : 4); CHECK(after <= 100 * 16);
        }
        up_shape = 0; up_phase = 0;
    }

    /* what is no movement of the caller's timing does not move the follower */
    {
        static const struct { int ms, rms, add; } d[] = { { 5, 12000, 1 }, { 50, 6000, 1 }, { 200, 5000, 1 },
            { 30, 0, 0 }, { 100, 0, 0 }, { 400, 0, 0 }, { 5000, 15, 1 } };
        unsigned i;
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            double left = 0, m = skew_pulled(d[i].ms, d[i].rms, d[i].add, &l, &left);
            printf("  data 0.004 of a sample late, %4d ms of %s, RMS %d: the offset followed moves by %.4f at most, %.4f after it\n",
                   d[i].ms, d[i].add ? "noise" : "silence", d[i].rms, m, left);
            CHECK(l.ok); CHECK_EQ_I(A.u.v92.rate_drops, 0); CHECK(m < 0.0005);
        }
    }

    /* (f) what a burst or a run of wrong decisions leaves behind */
    {
        static const struct { int ms, rms, off, from; } d[] = {
            { 1, 18000, 0, 2000 }, { 10, 12000, 0, 2000 }, { 100, 6000, 0, 250 }, { 200, 5000, 0, 350 },
            { 0, 0, 1, 2000 }, { 0, 0, 3, 2000 }, { 0, 0, -3, 2000 } };
        unsigned i;
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            l = upset_call(d[i].ms, d[i].rms, d[i].off, d[i].from);
            printf("  %d ms of noise of RMS %d, baseline %+d spacings: modulation %d, retrains %ld, %d bit/s up, %ld bad bits after %d ms\n",
                   d[i].ms, d[i].rms, d[i].off, A.modulation, (long)A.retrains, l.up, l.bad, d[i].from);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0);
        }
    }

    /* (g) a component at 4000 Hz is followed up to the limit of 3/8 of the
     * spacing, and the receiver leaves the state in which it reads every
     * other symbol one point off */
    {
        static const double alt[] = { 0, 0.125, -0.125, 0.25, -0.25, 0.375, -0.375, 0.42, -0.42 };
        unsigned i;
        int k;
        for (i = 0; i < sizeof alt / sizeof alt[0]; i++) for (k = 0; k < 5; k++) {
            int b = k == 0 ? 0 : k <= 2 ? 1 : -1, a = k == 0 ? 0 : k & 1 ? 1 : -1;
            l = every_other_call(alt[i], b, a);
            printf("  4000 Hz of %+.3f spacings, baseline %+d half, followed part %+d half: retrains %ld, %d bit/s up, %ld bad bits, SNR %d.%d dB\n",
                   alt[i], b, a, (long)A.retrains, l.up, l.bad, l.snr / 10, l.snr % 10);
            CHECK(l.ok); CHECK_EQ_I(l.bad, 0);
        }
    }

    /* (h) one short fault anywhere in B1u is passed over where enough right
     * frames follow it, and the data after it is right. Faults that come again
     * within B1u, or that last, are a line too poor for the rate */
    for (n = 0; n < 4; n++) {
        static const struct { const char *name; int kind, n; double size; } d[] = {
            { "a burst of 13 samples", F_BURST, 13, 1.6 }, { "8 samples of silence", F_SILENCE, 8, 0 },
            { "13 samples of noise", F_NOISE, 13, 6 }, { "40 samples of noise", F_NOISE, 40, 3 } };
        unsigned i;
        long bad;
        int f;
        b1u_reach(!(n & 1), n >> 1);
        printf("  B1u of a %s, %s codec, %d bit/s\n", n >> 1 ? "rate renegotiation" : "start-up", n & 1 ? "G.711" : "linear", A.u.v92.up_rate);
        CHECK_EQ_I(b1u_faulty(F_NOISE, 0, 0, 0, 0, &bad), 1); CHECK_EQ_I(bad, 0);
        for (i = 0; i < sizeof d / sizeof d[0]; i++) {
            char got[V92_B1U_FRAMES + 1] = { 0 };
            int stuck = 0;
            for (f = 0; f < V92_B1U_FRAMES; f++) {
                int ok = b1u_faulty(d[i].kind, f * V92_DFRAME + f % V92_DFRAME, d[i].n, d[i].size, 0, &bad);
                got[f] = !ok ? '-' : bad ? 'x' : '+';
                if (ok) CHECK_EQ_I(bad, 0);
                /* up to 13 samples: wrong bits in three frames at most, then the
                 * right ones it takes. Rarely the fault leaves the receiver with
                 * every other symbol read one point off, wrong to B1u's end */
                if (d[i].n <= 13 && f + 3 < V92_B1U_FRAMES - V92D_B1U_MEMORY && !ok) {
                    CHECK_EQ_I(A.u.v92.b1_last, V92_B1U_FRAMES - 1);
                    stuck++;
                }
            }
            CHECK(stuck <= 1);
            printf("  B1u with %s in frame 0 to 47 (+ accepted, - not): %s\n", d[i].name, got);
            CHECK_EQ_I(b1u_faulty(d[i].kind, 5 * V92_DFRAME, d[i].n, d[i].size, 15 * V92_DFRAME, &bad), 0);
        }
        /* from frame 14 on, where the fit of B1u (V92D_B1U_MIN) has been judged */
        for (f = 10; f <= 30; f++) CHECK_EQ_I(b1u_faulty(F_NOISE, 14 * V92_DFRAME, 100000, f / 10.0, 0, &bad), 0);
        /* near the limit some B1u have few wrong bits, in frames that lie together
         * and with right ones after them. The data is wrong all the same */
        for (f = 0; f < 120; f++) {
            b1u_seed = (uint32_t)f * 7919 + 3;
            (void)b1u_faulty(F_NOISE, 14 * V92_DFRAME, 100000, 0.76 + f % 3 * 0.04, 0, &bad);
            CHECK_EQ_I(b1u_passed, 0);
        }
        b1u_seed = 5;
        printf("  noise from frame 14 on, too much for the rate: refused\n");
    }

    /* (c) the slow modulations through the linear entry */
    v32_call();
    slow_call(1, V8_MOD_V22 | V8_MOD_V21, ANS_MOD_V22BIS, 2400);
    slow_call(1, V8_MOD_V21, ANS_MOD_V21, 300);
    T_REPORT("answer_lin");
}
