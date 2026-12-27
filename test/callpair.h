/* A call between two of this library's modems through the public API (the
 * answerer, end A, on the network side of a packet bearer; the caller, end
 * B, on an analogue line behind it: sim/impair's bearer_t), each sending
 * the O.150 sequence through its bit pump and checking the other's
 * (sim/bert). Shared by the ride-out, bearer-fault and long BER tests.
 * Test side only. */
#ifndef V90D_TEST_CALLPAIR_H
#define V90D_TEST_CALLPAIR_H
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "v90modem.h"
#include "../sim/bert.h"
#include "../sim/impair.h"
#include "../sim/resamp.h"
#include "../sim/dschan.h"
#include "../sim/g711.h"

/* the sequence in HDLC: five flags, then CP_FRAME of its bits with a zero
 * after every five ones (ISO/IEC 13239), without address and FCS */
#define CP_FRAME 1024
typedef struct {
    int on;
    int tx_n, tx_ones;      /* sent since the first flag: 40 of flags, then bits; the ones in a row */
    unsigned rx; int rx_n, rx_ones;     /* received: the last eight, how many of them wait */
} cp_hdlc_t;

typedef struct {
    v90m_t *m;
    bert_gen_t g;
    bert_chk_t k;
    cp_hdlc_t h;
    v90m_state s, s0;       /* now, the sample before */
    long stops;             /* moving 1 -> 0 after data mode */
    long still;             /* samples not moving after data mode */
    long held_max;          /* the longest such stretch */
    long cur;
} cp_end_t;

/* v90m_cfg.options for both ends of every cp_init from now on (0 unless
 * set: bearer-trial's -o) */
static uint32_t cp_options;

/* 1: the ends of every cp_init from now on send and check it in HDLC */
static int cp_hdlc;

static inline int cp_get(void *u)
{
    cp_end_t *e = u;
    cp_hdlc_t *h = &e->h;
    int b;
    if (!h->on) return bert_gen_bit(&e->g);
    if (h->tx_n < 40) { b = h->tx_n % 8 != 0 && h->tx_n % 8 != 7; h->tx_n++; h->tx_ones = 0; return b; }
    if (h->tx_ones == 5) { h->tx_ones = 0; if (h->tx_n == 40 + CP_FRAME) h->tx_n = 0; return 0; }
    b = bert_gen_bit(&e->g);
    h->tx_ones = b ? h->tx_ones + 1 : 0;
    if (++h->tx_n == 40 + CP_FRAME && h->tx_ones < 5) h->tx_n = 0;
    return b;
}
static inline void cp_put(void *u, int b)
{
    cp_end_t *e = u;
    cp_hdlc_t *h = &e->h;
    if (!h->on) { bert_chk_bit(&e->k, b); return; }
    h->rx = (h->rx << 1 | (unsigned)(b & 1)) & 255;
    if (h->rx == 0x7E) { h->rx_n = h->rx_ones = 0; return; }
    if (++h->rx_n < 8) return;
    h->rx_n = 7;
    b = (int)(h->rx >> 7);
    if (h->rx_ones == 5 && !b) { h->rx_ones = 0; return; }
    h->rx_ones = b ? h->rx_ones + 1 : 0;
    bert_chk_bit(&e->k, b);
}

typedef struct {
    cp_end_t a, b;          /* answerer (network side), caller (analogue side) */
    bearer_t line;
    int16_t a_rx, b_rx;
    long k;                 /* samples so far */
    long t_data;            /* the sample both first moved in conn; -1 before */
    v90m_conn conn;
    /* B's sample clock against the network's (cp_set_ppm): 0 the same */
    double ppm;
    sresamp_t rd, ru;
    lresamp_t lru;          /* B's upstream in place of ru, with long_up */
    int pcm_up;             /* 1: both ends offer V.92 */
    int long_up;            /* 1: a PCM upstream on offer and a clock of B's own; it reaches to
                               the band edge, where ru's 48 taps change with the clocks' phase */
    int16_t upq[16]; int uq_r, uq_n;
    /* or B behind sim/dschan (cp_set_dschan): the network's octets through
     * the far codec, the loop, B's A/D on B's clock, noise and B's hybrid;
     * B's samples resampled back on to the network clock */
    int use_ch;
    dschan_t ch;
    int16_t b_last;
    long a_steps;
} cpair_t;

static inline int cp_end_init(cp_end_t *e, v90m_role role, unsigned mods, uint32_t seed, int alaw)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    bert_gen_init(&e->g, seed); bert_chk_init(&e->k);
    e->h.on = cp_hdlc;
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods; c.alaw = alaw; c.options = cp_options;
    c.getbit = cp_get; c.putbit = cp_put; c.user = e;
    e->m = v90m_create(&c, &err);
    return e->m ? 0 : -1;
}

/* mods_a answering, mods_b calling, conn the modulation looked for */
static inline int cp_init(cpair_t *p, unsigned mods_a, unsigned mods_b, v90m_conn conn, const bearer_cfg *line)
{
    memset(p, 0, sizeof *p);
    if (cp_end_init(&p->a, V90M_ROLE_ANSWER, mods_a, 0x1234, line->law == 1)) return -1;
    if (cp_end_init(&p->b, V90M_ROLE_ORIGINATE, mods_b, 0x4321, line->law == 1)) { v90m_destroy(p->a.m); return -1; }
    bearer_init(&p->line, line);
    p->t_data = -1; p->conn = conn;
    p->pcm_up = (mods_a & mods_b & V90M_MOD_V92) != 0;
    return 0;
}
/* B's sample clock ppm parts per million fast of the network's (before the
 * first sample) */
static inline void cp_set_ppm(cpair_t *p, double ppm)
{
    int i;
    p->long_up = p->pcm_up && ppm != 0;
    p->ppm = ppm;
    sresamp_init(&p->rd, ppm_ratio(ppm));
    sresamp_init(&p->ru, 1.0 / ppm_ratio(ppm));
    lresamp_init(&p->lru, 1.0 / ppm_ratio(ppm));
    p->uq_r = 0; p->uq_n = 4;
    for (i = 0; i < 16; i++) p->upq[i] = 0;
}
static inline int16_t cp_clip(double v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : floor(v + 0.5)); }

/* A's sample: what A hears now in, A's next sample out (the octet the
 * network carries toward B); dschan's source */
static inline uint8_t cp_src(void *ctx)
{
    cpair_t *p = (cpair_t *)ctx;
    int16_t a_tx, up = 0, d;
    v90m_process_linear(p->a.m, &p->a_rx, &a_tx, 1);
    if (p->uq_n > 0) { up = p->upq[p->uq_r]; p->uq_r = (p->uq_r + 1) & 15; p->uq_n--; }
    p->a_rx = bearer_to_a(&p->line, up);
    d = bearer_to_b(&p->line, a_tx);
    p->a_steps++;
    return p->line.c.law == 1 ? linear_to_alaw(d) : linear_to_ulaw(d);
}
/* B behind dschan (before the first sample): its configuration but for the
 * law (the bearer's, 0 or 1) */
static inline void cp_set_dschan(cpair_t *p, const dschan_cfg *dc)
{
    dschan_cfg c = *dc;
    c.alaw = p->line.c.law == 1;
    cp_set_ppm(p, c.ppm);
    p->use_ch = 1;
    dschan_init(&p->ch, &c, cp_src, p);
}

static inline void cp_free(cpair_t *p) { v90m_destroy(p->a.m); v90m_destroy(p->b.m); }

static inline void cp_watch(cp_end_t *e, int after)
{
    e->s0 = e->s;
    v90m_get_state(e->m, &e->s);
    if (!after) return;
    if (e->s0.moving && !e->s.moving) e->stops++;
    if (!e->s.moving) { e->still++; e->cur++; if (e->cur > e->held_max) e->held_max = e->cur; }
    else e->cur = 0;
}

/* B's sample x onto the network clock: the samples out */
static inline int cp_up(cpair_t *p, double x, double *u, int max)
{
    return p->long_up ? lresamp_push(&p->lru, x, u, max) : sresamp_push(&p->ru, x, u, max);
}

/* one sample; 1 while both ends go on */
static inline int cp_step(cpair_t *p)
{
    int16_t a_tx, b_tx;
    long steps = 1;
    if (p->use_ch) {
        /* B's samples until A has made one (dschan takes 0, 1 or 2 a tick) */
        long a0 = p->a_steps;
        while (p->a_steps == a0) {
            double u[4];
            int j, m;
            p->b_rx = dschan_tick(&p->ch, p->b_last);
            v90m_process_linear(p->b.m, &p->b_rx, &b_tx, 1);
            m = cp_up(p, b_tx, u, 4);
            for (j = 0; j < m && p->uq_n < 16; j++) p->upq[(p->uq_r + p->uq_n++) & 15] = cp_clip(u[j]);
            p->b_last = b_tx;
        }
        steps = p->a_steps - a0;
    } else if (p->ppm == 0) {
        v90m_process_linear(p->a.m, &p->a_rx, &a_tx, 1);
        v90m_process_linear(p->b.m, &p->b_rx, &b_tx, 1);
        bearer_step(&p->line, a_tx, b_tx, &p->a_rx, &p->b_rx);
    } else {
        /* B runs on its own clock: as many of its samples as the
         * resampler gives for this one of the network's */
        double o[4], u[4];
        int n, i, j, m;
        v90m_process_linear(p->a.m, &p->a_rx, &a_tx, 1);
        n = sresamp_push(&p->rd, bearer_to_b(&p->line, a_tx), o, 4);
        for (i = 0; i < n; i++) {
            p->b_rx = bearer_b_hear(&p->line, cp_clip(o[i]));
            v90m_process_linear(p->b.m, &p->b_rx, &b_tx, 1);
            m = cp_up(p, bearer_b_send(&p->line, b_tx), u, 4);
            for (j = 0; j < m && p->uq_n < 16; j++) p->upq[(p->uq_r + p->uq_n++) & 15] = cp_clip(u[j]);
        }
        if (p->uq_n > 0) { p->a_rx = p->upq[p->uq_r]; p->uq_r = (p->uq_r + 1) & 15; p->uq_n--; }
        p->a_rx = bearer_to_a(&p->line, p->a_rx);
    }
    cp_watch(&p->a, p->t_data >= 0); cp_watch(&p->b, p->t_data >= 0);
    if (p->t_data < 0 && p->a.s.moving && p->b.s.moving && p->a.s.modulation == p->conn && p->b.s.modulation == p->conn)
        p->t_data = p->k;
    p->k += steps;
    return p->a.s.end == V90M_END_NONE && p->b.s.end == V90M_END_NONE;
}

/* to data mode in conn, within `limit` samples: 0, or -1 */
static inline int cp_to_data(cpair_t *p, long limit)
{
    while (p->t_data < 0 && p->k < limit) if (!cp_step(p)) return -1;
    return p->t_data >= 0 ? 0 : -1;
}

/* BER counters at a moment, and the difference since */
typedef struct { long bits, errs, unlocked, losses, burst; } cp_ber_t;
static inline cp_ber_t cp_ber(const cp_end_t *e)
{
    cp_ber_t r;
    r.bits = e->k.bits; r.errs = e->k.errs; r.unlocked = e->k.unlocked; r.losses = e->k.losses; r.burst = e->k.burst_errs;
    return r;
}
static inline cp_ber_t cp_ber_since(const cp_end_t *e, cp_ber_t t0)
{
    cp_ber_t r = cp_ber(e);
    r.bits -= t0.bits; r.errs -= t0.errs; r.unlocked -= t0.unlocked; r.losses -= t0.losses; r.burst -= t0.burst;
    return r;
}

#endif
