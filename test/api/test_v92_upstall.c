/* #150: a slip on the V.92 PCM upstream must not stall the call. Our
 * caller against our answerer over sim/impair's packet bearer
 * (test/callpair.h), V.92 with PCM upstream, the caller sending what V.42's
 * LAPM sends (HDLC: frames of 64 octets with a good FCS, back to back for
 * 2 s, then flags for 2 s, in turn) and the answerer checking every frame
 * it gets (FCS-16). 20 s into data mode the upstream alone loses samples
 * at once (impair_cfg's jerk, the buffer deep enough to take it): one, 80
 * (a lost packet of 10 ms, no fill: 8 modulo 12) or 160 (20 ms: 4), or
 * nothing. Each at the answerer's PCM upstream ceiling of 48000 (what the
 * line gives) and 28000 bit/s, with the slip watch
 * (V90M_OPT_UP_SLIP_REPAIR) off and on:
 *   - nothing: no decision of the bits watch (v92_garbled) or of the slip
 *     watch (v92d_slip), no retrain or renegotiation, no frame damaged;
 *   - a slip, the watch off: good frames again within 20 s of it (a
 *     retrain, v92_garbled, or a drop of the rate by the frame watch);
 *   - a slip, the watch on: good frames again within 4 s, no retrain, no
 *     v92_garbled (the slip watch's repair, its fit's or a move of 4
 *     symbols the bits watch asked for).
 * And calls whose caller sends no HDLC, the watch off: the O.150 sequence
 * with the 160 hole, and start-stop characters (no V.42; at full load
 * they bring runs of 7 to 9 ones as often as garble, and between loads a
 * marking idle and runs of 6 that are no fill) without and with it. The
 * bits watch never arms on them: no v92_garbled, and without the hole no
 * decision, retrain or renegotiation.
 * Printed per case: the upstream rate in data mode, the decisions, frames
 * good and damaged, and how long after the slip the first good frame came
 * (with UPSTALL_V set in the environment, each decision too).
 * Linked with the development archive alone (sim/impair, sim/bert). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

#define FRAME_OCTETS 64

/* ---- the caller's HDLC ---- */
typedef struct {
    const long *k;          /* the call's clock (cpair_t.k) */
    uint8_t  q[2 * (FRAME_OCTETS + 4) * 8 + 16];    /* bits to send */
    int      n, r;
    uint32_t lcg;
    int      ones;          /* for the bit stuffing */
} hgen_t;

static uint16_t fcs16(uint16_t c, uint8_t o)
{
    int i;
    c ^= o;
    for (i = 0; i < 8; i++) c = (uint16_t)(c & 1 ? (c >> 1) ^ 0x8408 : c >> 1);
    return c;
}

static void q_raw(hgen_t *g, int b) { g->q[g->n++] = (uint8_t)b; }
static void q_flag(hgen_t *g) { int i; for (i = 0; i < 8; i++) q_raw(g, (0x7E >> i) & 1); g->ones = 0; }
static void q_octet(hgen_t *g, uint8_t o)
{
    int i;
    for (i = 0; i < 8; i++) {
        int b = (o >> i) & 1;
        q_raw(g, b);
        g->ones = b ? g->ones + 1 : 0;
        if (g->ones == 5) { q_raw(g, 0); g->ones = 0; }
    }
}
static void q_frame(hgen_t *g)
{
    uint8_t f[FRAME_OCTETS + 2];
    uint16_t c = 0xFFFF;
    int i;
    f[0] = 0x03; f[1] = 0x00;
    for (i = 2; i < FRAME_OCTETS + 2; i++) { g->lcg = g->lcg * 1103515245u + 12345u; f[i] = (uint8_t)(g->lcg >> 16); }
    for (i = 0; i < FRAME_OCTETS + 2; i++) { c = fcs16(c, f[i]); q_octet(g, f[i]); }
    c ^= 0xFFFF;
    q_octet(g, (uint8_t)(c & 0xFF)); q_octet(g, (uint8_t)(c >> 8));
}

static int hgen_bit(void *u)
{
    hgen_t *g = (hgen_t *)u;
    if (g->r == g->n) {
        g->n = g->r = 0;
        q_flag(g);
        /* 2 s of frames back to back, then 2 s of flags */
        if ((*g->k / 16000) % 2 == 0) q_frame(g);
    }
    return g->q[g->r++];
}

/* ---- a caller sending start-stop characters (no V.42) ---- */
static void q_char(hgen_t *g, uint8_t o)
{
    int i;
    q_raw(g, 0);
    for (i = 0; i < 8; i++) q_raw(g, (o >> i) & 1);
    q_raw(g, 1);
}

/* 6 s of characters back to back (random, every 8th one of 0x7E, 0x3F,
 * 0xF8 and 0xFF: runs of 6 and of 7 to 9 ones), then 2 s of a marking idle
 * with 0x7E 0x3F 0x7E every 430 bits (runs of 6, never contiguous) */
static int agen_bit(void *u)
{
    static const uint8_t odd[4] = { 0x7E, 0x3F, 0xF8, 0xFF };
    hgen_t *g = (hgen_t *)u;
    int i;
    if (g->r == g->n) {
        g->n = g->r = 0;
        if ((*g->k / 8000) % 8 < 6) {
            for (i = 0; i < 16; i++) {
                g->lcg = g->lcg * 1103515245u + 12345u;
                q_char(g, i % 8 == 7 ? odd[(g->lcg >> 20) & 3] : (uint8_t)(g->lcg >> 16));
            }
        } else {
            for (i = 0; i < 400; i++) q_raw(g, 1);
            q_char(g, 0x7E); q_char(g, 0x3F); q_char(g, 0x7E);
        }
    }
    return g->q[g->r++];
}

/* ---- the answerer's check ---- */
#define HCHK_BITS 1024
typedef struct {
    const long *k;
    uint8_t  bits[HCHK_BITS];   /* the frame's bits, unstuffed, as they came */
    int      nb, ones, in;
    long     good, bad;
    long     first_after;   /* the clock of the first good frame from `after` on, -1 none */
    long     after;
} hchk_t;

/* a flag closed a frame of n bits */
static void hchk_end(hchk_t *h, int n)
{
    uint16_t c = 0xFFFF;
    int i, j;
    if (n <= 0) return;
    if (n % 8 || n < 32 || n > HCHK_BITS) { h->bad++; return; }
    for (i = 0; i < n; i += 8) {
        uint8_t o = 0;
        for (j = 0; j < 8; j++) o = (uint8_t)(o | h->bits[i + j] << j);
        c = fcs16(c, o);
    }
    if (c != 0xF0B8) { h->bad++; return; }
    h->good++;
    if (h->after >= 0 && *h->k >= h->after && h->first_after < 0) h->first_after = *h->k;
}

static void hchk_push(hchk_t *h, int b)
{
    if (h->nb < HCHK_BITS) h->bits[h->nb] = (uint8_t)b;
    if (h->nb <= HCHK_BITS) h->nb++;
}

/* Bit stuffing leaves no six ones in a frame: the sixth is a flag's (a
 * zero closes it) or an abort's (a seventh). A flag's opening zero and
 * five ones went in as data: they come off the frame */
static void hchk_bit(void *u, int b)
{
    hchk_t *h = (hchk_t *)u;
    if (b) {
        if (++h->ones == 7) h->in = 0;
        if (h->ones < 6) hchk_push(h, 1);
        return;
    }
    if (h->ones == 6) {
        if (h->in) hchk_end(h, h->nb - 6);
        h->in = 1; h->nb = 0;
    } else if (h->ones == 5) {
        /* a stuffed zero */
    } else hchk_push(h, 0);
    h->ones = 0;
}

static int ones_bit(void *u) { (void)u; return 1; }
static void drop_bit(void *u, int b) { (void)u; (void)b; }

/* ---- one call ---- */
typedef struct {
    int    data, up_bps;
    int    garbled, slips, frames_rule, others;
    long   good, bad, good_before;
    double resume_s;        /* the first good frame after the slip, s after it (-1 none) */
    unsigned retrains, renegs;
} run_t;

static void drain(v90m_t *m, run_t *x)
{
    v90m_decision d;
    while (v90m_get_decision(m, &d, sizeof d) > 0) {
        if (d.shadow) continue;
        if (d.rule == V90M_RULE_V92_GARBLED) {
            x->garbled++;
            CHECK_EQ_I(d.action, V90M_ACT_RETRAIN); CHECK_EQ_I(d.cause, V90M_CAUSE_RX_FRAMES);
        } else if (d.rule == V90M_RULE_V92D_SLIP) x->slips++;
        else if (d.rule == V90M_RULE_V92_FRAMES || d.rule == V90M_RULE_V92_OFF || d.rule == V90M_RULE_V92_MILD
                 || d.rule == V90M_RULE_V92_NO_RATE) x->frames_rule++;
        else x->others++;
        if (getenv("UPSTALL_V")) printf("    %u ms: %s, %s (%s) rx %d -> %d\n", (unsigned)d.ms, v90m_rule_name(d.rule),
                                        v90m_action_name(d.action), v90m_cause_name(d.cause), d.rx_bps, d.rx_bps_to);
    }
}

enum { SEND_O150, SEND_HDLC, SEND_ASYNC };

static void run(int send, int hole, int cap, uint32_t opts, run_t *x)
{
    static cpair_t p;
    static hgen_t gb;
    static hchk_t ca;
    bearer_cfg bc;
    v90m_cfg c;
    v90m_stats s;
    long t_slip, k_end;
    unsigned mods = V90M_MOD_V90 | V90M_MOD_V92 | V90M_MOD_V34;
    memset(x, 0, sizeof *x);
    x->resume_s = -1;
    bearer_cfg_clear(&bc);
    impair_cfg_clear(&bc.ba);
    bc.ba.frame = 80; bc.ba.depth = 480;        /* deep enough that a hole of 160 stays one */
    bc.ab.seed = 12; bc.ba.seed = 24; bc.seed = 4322;
    CHECK(cp_init(&p, mods, mods, V90M_CONN_V92, &bc) == 0);
    memset(&gb, 0, sizeof gb); memset(&ca, 0, sizeof ca);
    gb.k = ca.k = &p.k; gb.lcg = 1;
    ca.after = -1; ca.first_after = -1;
    /* the answerer: our ceiling, the options, the check (sending marks);
     * the caller: HDLC or characters. For O.150 both as cp_init made them */
    v90m_cfg_default(&c);
    c.role = V90M_ROLE_ANSWER; c.modulations = mods; c.options = opts; c.max_up_bps = cap;
    if (send != SEND_O150) { c.getbit = ones_bit; c.putbit = hchk_bit; c.user = &ca; }
    else { c.getbit = cp_get; c.putbit = cp_put; c.user = &p.a; }
    CHECK(v90m_reset(p.a.m, &c) == V90M_OK);
    v90m_cfg_default(&c);
    c.role = V90M_ROLE_ORIGINATE; c.modulations = mods; c.options = opts;
    c.getbit = send == SEND_HDLC ? hgen_bit : send == SEND_ASYNC ? agen_bit : cp_get;
    c.putbit = drop_bit; c.user = send == SEND_O150 ? (void *)&p.b : (void *)&gb;
    CHECK(v90m_reset(p.b.m, &c) == V90M_OK);
    while (p.t_data < 0 && p.k < 8000L * 60) {
        if (!cp_step(&p)) break;
        drain(p.a.m, x);
    }
    if (p.t_data < 0) { cp_free(&p); return; }
    x->data = 1;
    x->up_bps = p.a.s.rx_bps;
    t_slip = p.k + 8000L * 20;
    if (hole) { p.line.ba.c.jerk_at = p.line.ba.n + 8000L * 20; p.line.ba.c.jerk_period = 0; p.line.ba.c.jerk_len = hole; }
    k_end = p.k + 8000L * 45;
    while (p.k < k_end) {
        int on = cp_step(&p);
        drain(p.a.m, x);
        if (p.k == t_slip) { x->good_before = ca.good; ca.after = t_slip; }
        if (!on) break;
    }
    x->good = ca.good; x->bad = ca.bad;
    if (ca.first_after >= 0) x->resume_s = (ca.first_after - t_slip) / 8000.0;
    v90m_get_stats(p.a.m, &s);
    x->retrains = s.retrains; x->renegs = s.renegotiations;
    cp_free(&p);
}

static void show(const char *what, int hole, int cap, const char *arm, const run_t *x)
{
    printf("  %-5s hole %3d, ceiling %5d, watch %-3s: up %5d; garbled %d, slip repairs %d, rate rules %d, other %d;"
           " retrains %u, renegotiations %u; frames good %ld (%ld before), damaged %ld; good again %.1f s after\n",
           what, hole, cap, arm, x->up_bps, x->garbled, x->slips, x->frames_rule, x->others, x->retrains, x->renegs,
           x->good, x->good_before, x->bad, x->resume_s);
}

int main(void)
{
    static const int holes[] = { 0, 1, 80, 160 };
    static const int caps[] = { 48000, 28000 };
    run_t x;
    int h, c, w;
    printf("v92_upstall: a slip on the V.92 PCM upstream, the caller sending HDLC (#150)\n");
    for (c = 0; c < 2; c++)
        for (h = 0; h < 4; h++)
            for (w = 0; w < 2; w++) {
                run(SEND_HDLC, holes[h], caps[c], w ? V90M_OPT_UP_SLIP_REPAIR : 0, &x);
                show("hdlc", holes[h], caps[c], w ? "on" : "off", &x);
                CHECK(x.data);
                CHECK(x.good_before > 0);
                CHECK_EQ_I(x.others, 0);
                if (!holes[h]) {
                    CHECK_EQ_I(x.garbled + x.slips + x.frames_rule, 0);
                    CHECK_EQ_I(x.retrains, 0); CHECK_EQ_I(x.renegs, 0);
                    CHECK_EQ_I(x.bad, 0);
                    continue;
                }
                CHECK(x.resume_s >= 0);
                if (!w) { CHECK(x.resume_s < 20); continue; }
                CHECK(x.resume_s < 4);
                CHECK_EQ_I(x.garbled, 0);
                CHECK_EQ_I(x.retrains, 0);
                CHECK(x.slips > 0);
            }
    /* no HDLC: the bits watch never arms. O.150 with the hole; characters
     * (no V.42) without and with it, at full load 6 s of every 8 */
    run(SEND_O150, 160, 48000, 0, &x);
    show("o150", 160, 48000, "off", &x);
    CHECK(x.data);
    CHECK_EQ_I(x.garbled, 0);
    for (h = 0; h < 4; h += 3) {
        run(SEND_ASYNC, holes[h], 48000, 0, &x);
        show("async", holes[h], 48000, "off", &x);
        CHECK(x.data);
        CHECK_EQ_I(x.garbled, 0);
        if (!holes[h]) { CHECK_EQ_I(x.retrains, 0); CHECK_EQ_I(x.renegs, 0); CHECK_EQ_I(x.others, 0); }
    }
    T_REPORT("v92_upstall");
}
