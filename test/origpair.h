/* The library's caller (orig_t) against the library's own answerer
 * (answer_t), closed loop on a digital line, for the x2 and K56flex client
 * tests (0.8.0 calling plan): the answerer's octets reach the caller as the
 * codec's values (through the network's pad when a test puts one in, a
 * transcoder, white noise), the caller's samples reach the answerer
 * through the network codec. Data both ways is HDLC frames with their FCS
 * (a V.42 link's framing), counted good or bad at each end. Each test
 * includes it once. Test side only. */
#ifndef V90D_TEST_ORIGPAIR_H
#define V90D_TEST_ORIGPAIR_H
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "../modem/pcmenc.h"
#include "../v90/v90_pcm.h"
#include "../sim/g711.h"

#define DL 8192

static answer_t A;
static orig_t O;

/* ---- HDLC frames as data: 32 octets, a counter, the FCS ---- */
typedef struct {
    /* send */
    uint8_t fb[40 * 8 + 64]; int fn, fpos, ones, flags; uint32_t seq;
    /* receive */
    unsigned sh; int rones, rn; uint8_t rb[64]; int rbits;
    long good, bad, sent;
} hdlc_t;
static hdlc_t HA, HO;          /* the answerer's data, the caller's */

static inline uint16_t fcs16(const uint8_t *p, int n)
{
    uint16_t f = 0xffff;
    int i, k;
    for (i = 0; i < n; i++) { f ^= p[i]; for (k = 0; k < 8; k++) f = (f & 1) ? (uint16_t)((f >> 1) ^ 0x8408) : (uint16_t)(f >> 1); }
    return f;
}
static inline void h_frame(hdlc_t *h)
{
    uint8_t oc[34];
    uint16_t f;
    int i, k;
    for (i = 0; i < 32; i++) oc[i] = (uint8_t)(h->seq * 7 + (uint32_t)i * 13);
    oc[0] = (uint8_t)h->seq; oc[1] = (uint8_t)(h->seq >> 8);
    f = (uint16_t)~fcs16(oc, 32);
    oc[32] = (uint8_t)f; oc[33] = (uint8_t)(f >> 8);
    h->fn = 0; h->fpos = 0;
    for (i = 0; i < 34; i++) for (k = 0; k < 8; k++) h->fb[h->fn++] = (uint8_t)((oc[i] >> k) & 1);
    h->seq++; h->sent++;
}
static inline int h_get(void *u)
{
    hdlc_t *h = (hdlc_t *)u;
    int b;
    if (h->ones == 5) { h->ones = 0; return 0; }       /* the stuffed zero, the frame's last too */
    if (h->fpos >= h->fn) {
        /* a flag between frames, then the next frame */
        if (h->flags < 8) { b = (0x7e >> h->flags) & 1; if (++h->flags == 8) h_frame(h); h->ones = 0; return b; }
        h->flags = 0;
        return h_get(u);
    }
    b = h->fb[h->fpos++];
    h->ones = b ? h->ones + 1 : 0;
    if (h->fpos >= h->fn) h->flags = 0;
    return b;
}
static inline void h_put(void *u, int bit)
{
    hdlc_t *h = (hdlc_t *)u;
    h->sh = ((h->sh << 1) | (unsigned)(bit & 1)) & 0xff;
    if ((h->sh & 0xff) == 0x7e) {
        /* a flag ends a frame: the bits before its own seven */
        int nb = h->rbits - 7;
        if (nb >= 34 * 8 && nb % 8 == 0 && nb <= 64 * 8) {
            if (fcs16(h->rb, nb / 8) == 0xf0b8) h->good++; else h->bad++;
        } else if (nb > 16) h->bad++;
        h->rbits = 0; h->rones = 0;
        memset(h->rb, 0, sizeof h->rb);
        return;
    }
    if (bit) h->rones++;
    else { if (h->rones == 5) { h->rones = 0; return; } h->rones = 0; }    /* destuff */
    if (h->rones > 6) { h->rbits = 0; return; }                              /* abort / idle */
    if (h->rbits < 64 * 8) h->rb[h->rbits >> 3] |= (uint8_t)((bit & 1) << (h->rbits & 7));
    h->rbits++;
}

/* ---- the line ---- */
typedef struct {
    int alaw, pad, transcode;   /* the line's law; the network's pad on the downstream (mu-law,
                                   0 1 2); an A -> mu -> A transcoder on it */
    double noise;               /* white noise below each direction's level, dB; 0 none */
    int d_ac, d_ca;             /* one-way delays, samples */
    int sw45;                   /* the answerer ends its record 45 ms after its first one,
                                   E heard or not (Review Focus 3: x2tx_go) */
    int corrupt_rstart;         /* the downstream of a rate change's start segment corrupted */
    int mute_up;                /* the caller's upstream muted from data mode (ms; 0 none) */
    unsigned amodes, oopts;
    int up31, max_rx;
    int k56_shift, k56_opts;    /* the answerer's answer_cfg.k56_shift, k56_opts */
    int (*down)(uint8_t);       /* the server's octet replaced (-1: as it is) */
    int rbs;                    /* robbed bits on the downstream: the positions (bit k: symbol
                                   k of 6) whose octet's least significant bit is forced to 1 */
} lcfg_t;
static lcfg_t LC;
typedef struct {
    uint8_t down[DL];
    int16_t up[DL];
    long n;
    uint32_t rng;
    long sw_at, sw_done, rec_at;
    int sw_got_e;
    long data_at, mute_until;
    long dn_mute_from, dn_mute_to;      /* the server's octets silent from .. to (samples; 0 none) */
} link_t;
static link_t L;
/* the caller's samples as sent, for the V.8 checks */
#define TXN (8000L * 8)
static int16_t otx[TXN];

static inline double gauss(void)
{
    double u1, u2;
    L.rng = L.rng * 1664525u + 1013904223u; u1 = ((L.rng >> 8) + 1.0) / 16777217.0;
    L.rng = L.rng * 1664525u + 1013904223u; u2 = ((L.rng >> 8) + 1.0) / 16777217.0;
    return sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2);
}

static inline uint8_t pad_of(uint8_t o, int m)
{
    static const int32_t gain[3] = { 32768, 23198, 16423 };
    int32_t v, a;
    if (m <= 0 || m > 2) return o;
    v = ulaw_to_linear(o);
    a = v < 0 ? -v : v;
    a = (int32_t)(((int64_t)a * gain[m] + 16384) >> 15);
    return linear_to_ulaw(v < 0 ? -a : a);
}

static inline void start(unsigned amodes, unsigned omodes, unsigned oopts, int alaw)
{
    answer_cfg ac;
    orig_cfg oc;
    memset(&L, 0, sizeof L);
    L.rng = 12345u; L.sw_at = L.rec_at = L.data_at = -1;
    LC.alaw = alaw;
    if (!LC.d_ac) LC.d_ac = 40;
    if (!LC.d_ca) LC.d_ca = 44;
    memset(L.down, alaw ? 0xd5 : 0xff, sizeof L.down);
    memset(&HA, 0, sizeof HA); memset(&HO, 0, sizeof HO);
    memset(&A, 0, sizeof A);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = amodes | LC.amodes; ac.getbit = h_get; ac.putbit = h_put; ac.user = &HA;
    ac.k56_shift = (uint8_t)LC.k56_shift; ac.k56_opts = (uint8_t)LC.k56_opts;
    answer_init(&A, &ac);
    if (alaw) { p2d_cfg p = A.p2cfg; p.alaw = 1; answer_v90_cfg(&A, &p); }
    answer_v90_line(&A, 0, 0, 0);
    if (LC.up31) answer_x2_up31200(&A, 1);
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = omodes; oc.opts = oopts | LC.oopts; oc.echo_delay = 0;
    oc.law = alaw ? 2 : 1; oc.max_rx_bps = LC.max_rx;
    oc.getbit = h_get; oc.putbit = h_put; oc.user = &HO;
    orig_init(&O, &oc);
}

static inline void step(void)
{
    long n = L.n;
    int16_t up = L.up[(n - LC.d_ca) & (DL - 1)], otx_s;
    double v;
    uint8_t arx, atx, d;
    if (LC.noise > 0) up = (int16_t)lround(up + 3000.0 * pow(10.0, -LC.noise / 20) * gauss());
    arx = pcm_encode(LC.alaw, up);
    atx = answer_tick_pcm(&A, arx);
    /* Review Focus 3: the server's switch 45 ms after its first record */
    if (LC.sw45 && A.phase == ANS_X2) {
        if (L.rec_at < 0 && A.u.x2.state == X2D_REC) L.rec_at = n;
        if (L.rec_at >= 0 && !L.sw_done && n >= L.rec_at + 360 && A.u.x2.state == X2D_REC) {
            L.sw_got_e = A.u.x2.got_e;
            x2tx_go(&A.u.x2.tx); A.u.x2.e_sent = 1; L.sw_done = 1; L.sw_at = n;
        }
    }
    d = atx;
    if (LC.down) { int r = LC.down(d); if (r >= 0) d = (uint8_t)r; }
    if (LC.pad) d = pad_of(d, LC.pad);
    if (LC.transcode) d = linear_to_alaw(ulaw_to_linear(linear_to_ulaw(alaw_to_linear(d))));
    if (LC.rbs && ((LC.rbs >> (n % 6)) & 1)) d |= 1;
    if (LC.corrupt_rstart && A.phase == ANS_X2 && A.u.x2.tx.seg == X2TX_START && A.u.x2.tx.again && (n & 1))
        d ^= 0x80;
    if (L.dn_mute_to && n >= L.dn_mute_from && n < L.dn_mute_to) d = LC.alaw ? 0xd5 : 0xff;
    L.down[n & (DL - 1)] = d;
    v = (double)v90_octet_linear(LC.alaw, L.down[(n - LC.d_ac) & (DL - 1)]);
    if (LC.noise > 0) v += 3772.0 * pow(10.0, -LC.noise / 20) * gauss();
    otx_s = orig_tick(&O, (int16_t)lround(v < -32768 ? -32768 : v > 32767 ? 32767 : v));
    if (O.connected && L.data_at < 0) L.data_at = n;
    if (LC.mute_up && L.data_at >= 0 && L.mute_until == 0) L.mute_until = n + 8L * LC.mute_up;
    /* (until the server begins its retrain: our Tone A must reach it) */
    if (L.mute_until > 0 && n < L.mute_until && !(A.phase == ANS_X2 && A.u.x2.in_rt)) otx_s = 0;
    else if (L.mute_until > 0) L.mute_until = -1;
    L.up[n & (DL - 1)] = otx_s;
    if (n < TXN) otx[n] = otx_s;
    L.n++;
}

static inline void run(long ms) { long lim = L.n + 8L * ms; while (L.n < lim && O.phase != ORIG_FAILED) step(); }
/* run until both ends move data (or ms), then ms_more of data */
static inline int to_data(long ms)
{
    long lim = L.n + 8L * ms;
    while (L.n < lim && O.phase != ORIG_FAILED && A.phase != ANS_FAILED && !(orig_moving(&O) && answer_moving(&A))) step();
    return orig_moving(&O) && answer_moving(&A);
}
static inline void lc_reset(void) { memset(&LC, 0, sizeof LC); }

#endif
