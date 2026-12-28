/* HST started through the V.42 XID (V90M_OPT_HST_XID; the HST-XID spec),
 * end to end through the public API. Our end is the library's answering
 * modem with an MNP endpoint linked before the first sample and reset at
 * V90M_EV_CONNECTED, the rates passed on at CONNECTED and RATES, the line's
 * stops on DATA_STOPPED / DATA_MOVING, ticked every ms: test_answer_hst's
 * host (docs/error-control.md). The caller is sim/hstxid (the Courier as
 * recorded: V.8 with V.22bis only, V.22bis, the XID with the USR set, DM,
 * HST with no LR), or sim/hstcall (0.7's caller without CM), or a V.32bis
 * caller (sim/v8call, sim/v32call) carrying sim/v42xid, on test_answer_hst's
 * line (sim/v32line, mu-law). One program per part (-DHSTX_PART=k).
 *
 * Part 1:
 *   xid_rates     CONNECTED (V.22bis 2400/2400), DATA_MOVING (V.22bis),
 *                 DATA_STOPPED (the commit), RATES (HST 9600/450),
 *                 DATA_MOVING; the HST info {XID, 0x07, 0xFC,
 *                 0x06, 0x07, 0x7C, 0x06, DM}; the caller's LN 0x35, 0x36,
 *                 0x37 (N(SA) 1): RATES 12000, 14400, then none for 3 s;
 *                 data never stopped by them; 16 KiB to the caller, 512
 *                 octets from it; no retrain, no renegotiation, no end
 *   xid_reversal  the caller asks for the forward channel (backlog 64, 2 KiB
 *                 written): one reversal, the data intact
 *   xid_back300   flags 0x03: RATES rx 300, the data intact
 *   xid_level     xid_rates' call with and without V90M_OPT_HST_FULL_LEVEL:
 *                 V.22bis at the same RMS, HST at half of it without
 * Part 2:
 *   xid_sabme     the caller answers our set with SABME: V.22bis to the
 *                 end, LAPM, no compression, via none, 4 KiB each way
 *   xid_no_set    no set in its XID: our response is xid_off's; LAPM, V.42 bis
 *   xid_off       the option off: no set in our response; LAPM, V.42 bis
 *   xid_unlinked  the option on, no endpoint linked: as xid_off
 *   xid_no_rate   max_down_bps 7200: no set; LAPM
 *   xid_1200      V.22 at 1200: no set; V.22
 *   xid_no_mod_hst  the option without V90M_MOD_HST: no set; LAPM
 * Part 3:
 *   xid_no_cm     a caller without V.8: the HST wait runs out, then V.22bis
 *                 and the XID path to HST data
 *   v32bis_xid    a V.32bis caller with the set in its XID: no set back;
 *                 LAPM at V.32bis
 *   nov8_hst_same 0.7's HST caller (no CM, its LR) with the option on: our
 *                 samples, the events and the endpoint's status as with it
 *                 off, via LR both times
 *   block_size    xid_rates' call with blocks of 1, 160 and 4000 samples: the
 *                 same samples, events and endpoint status
 * Linked with the development archive alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "v90modem_priv.h"
#include "test.h"
#include "hst.h"
#include "hstxid.h"
#include "hstcall.h"
#include "v32line.h"
#include "v32call.h"
#include "v8call.h"

#ifndef HSTX_PART
#define HSTX_PART 0
#endif
#define FS 8000

static void bound(const char *what, int ok)
{
    printf("  %s: %s\n", what, ok ? "pass" : "FAIL");
    CHECK(ok);
}
static int16_t sat16(double v)
{
    v = floor(v + 0.5);
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}
static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p; size_t i;
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}
static uint8_t prbs(uint32_t seed, long i)
{
    uint32_t x = seed * 0x9E3779B9u ^ (uint32_t)i * 0x85EBCA6Bu;
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return (uint8_t)x;
}

/* ===================== our end ===================== */
#define NEV 256
typedef struct {
    v90m_t *m; v90m_ec_t *ec; v90m_ec_cfg ecfg;
    int linked;
    int nev, ev[NEV], ev_tx[NEV], ev_rx[NEV], ev_mod[NEV];
    long ev_ms[NEV];
    long conn_ms, end_ms;
    int end, conn_mod, conn_tx, conn_rx;
    long w, to_send, r, bad;
    uint32_t seed_out, seed_in;
} our_t;
static our_t O;
static long now_ms;

static void our_write(our_t *o)
{
    while (o->w < o->to_send && v90m_ec_state(o->ec) == V90M_EC_CONNECTED) {
        uint8_t b = prbs(o->seed_out, o->w);
        if (v90m_ec_write(o->ec, &b, 1) != 1) break;
        o->w++;
    }
}
static void our_read(our_t *o)
{
    uint8_t buf[64];
    size_t n, i;
    while ((n = v90m_ec_read(o->ec, buf, sizeof buf)) > 0)
        for (i = 0; i < n; i++, o->r++) if (buf[i] != prbs(o->seed_in, o->r)) o->bad++;
}
static int our_get(void *u) { our_t *o = u; return v90m_ec_tx_bit(o->ec); }
static void our_put(void *u, int b) { our_t *o = u; v90m_ec_rx_bit(o->ec, b); }
static void our_event(void *u, v90m_event ev)
{
    our_t *o = u;
    v90m_state st;
    v90m_get_state(o->m, &st);
    if (ev == V90M_EV_NEGOTIATION) return;
    if (o->nev < NEV) {
        o->ev[o->nev] = ev; o->ev_tx[o->nev] = st.tx_bps; o->ev_rx[o->nev] = st.rx_bps;
        o->ev_mod[o->nev] = st.modulation; o->ev_ms[o->nev] = now_ms; o->nev++;
    }
    switch (ev) {
    case V90M_EV_CONNECTED:
        o->conn_ms = now_ms; o->conn_mod = st.modulation; o->conn_tx = st.tx_bps; o->conn_rx = st.rx_bps;
        CHECK_EQ_I(v90m_ec_reset(o->ec, &o->ecfg), V90M_OK);
        /* fall through */
    case V90M_EV_RATES:
        CHECK_EQ_I(v90m_ec_set_rates(o->ec, st.tx_bps, st.rx_bps), V90M_OK);
        break;
    case V90M_EV_DATA_STOPPED: v90m_ec_line_stopped(o->ec); break;
    case V90M_EV_DATA_MOVING: v90m_ec_line_restored(o->ec); break;
    case V90M_EV_ENDED: o->end_ms = now_ms; o->end = st.end; break;
    default: break;
    }
}

typedef struct { unsigned mods; int link, max_down; unsigned opts; } our_cfg;
static void our_init(our_t *o, const our_cfg *c)
{
    v90m_cfg mc; int err;
    if (o->m) v90m_destroy(o->m);
    if (o->ec) v90m_ec_destroy(o->ec);
    memset(o, 0, sizeof *o);
    o->linked = c->link;
    o->conn_ms = o->end_ms = -1;
    v90m_ec_cfg_default(&o->ecfg, 0);
    o->ecfg.mnp.enable = 1;
    o->ec = v90m_ec_create(&o->ecfg, &err);
    CHECK(o->ec != NULL);
    v90m_cfg_default(&mc);
    mc.role = V90M_ROLE_ANSWER; mc.modulations = c->mods; mc.max_down_bps = c->max_down;
    mc.options = V90M_OPT_HST_FWD_FULL | c->opts;   /* our forward channel up to 16800 (below), as the cases were written for */
    mc.getbit = our_get; mc.putbit = our_put; mc.on_event = our_event; mc.user = o;
    o->m = v90m_create(&mc, &err);
    CHECK(o->m != NULL);
    CHECK_EQ_I(v90m_set_hst_16800(o->m, 1), c->mods & V90M_MOD_HST ? V90M_OK : V90M_EINVAL);
    if (c->link) CHECK_EQ_I(v90m_ec_link_hst(o->ec, o->m), V90M_OK);
}
static answer_t *ans(void) { return v90m__answer(O.m); }

static our_cfg xid_ours(void)
{
    our_cfg c;
    memset(&c, 0, sizeof c);
    c.mods = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V32BIS | V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_HST | V90M_OPT_HST_XID;
    c.link = 1;
    return c;
}

/* ===================== the callers ===================== */
enum { K_XID, K_HST, K_V32 };
typedef struct {
    int kind;
    long w, to_send, r, bad;
    uint32_t seed_out, seed_in;
    v8call_t v8; v32call_t vc; hx_v42_t v42;           /* K_V32 */
} cal_t;
static cal_t C;
static hstxid_t X;
static hstcall_t HC;
static v32line_t L;

static int v32_get(void *u) { return hx_v42_tx_bit(&((cal_t *)u)->v42); }
static void v32_put(void *u, int b) { hx_v42_rx_bit(&((cal_t *)u)->v42, b); }

static double peer(void *u, double rx)
{
    cal_t *c = u;
    int16_t x = sat16(rx);
    switch (c->kind) {
    case K_XID: return hstxid_tick(&X, x);
    case K_HST: return hstcall_tick(&HC, x);
    default:
        if (c->v8.state != V8C_DONE) { int16_t tx = 0; v8call_tick(&c->v8, x, &tx); return tx; }
        return v32call_tick(&c->vc, rx);
    }
}

static void line_init(uint32_t seed)
{
    static const double loop4[] = { 0.3, 1.0, -0.5, 0.3 };
    v32line_cfg c;
    memset(&c, 0, sizeof c);
    c.mulaw = 1; c.loss_db = 6; c.delay = 200; c.taps = loop4; c.ntaps = 4;
    c.near_db = 15; c.c_near_db = 15; c.far_db = c.c_far_db = 300;
    c.noise_a_dbm0 = -60; c.noise_c_dbm0 = -60; c.seed = seed;
    v32line_init(&L, &c);
}

static void cal_data(long to_us, long to_cal, uint32_t seed)
{
    C.to_send = to_us; C.seed_out = seed * 2u + 1u; C.seed_in = seed * 2u;
    O.to_send = to_cal; O.seed_out = C.seed_in; O.seed_in = C.seed_out;
}

/* the caller's side of a ms: its clock (v32call's V.42 stage), the data */
static void cal_ms(cal_t *c)
{
    uint8_t buf[64];
    size_t n, i;
    if (c->kind == K_V32) {
        if (c->vc.connected) hx_v42_tick(&c->v42, 1);
        return;
    }
    if (c->kind == K_XID) {
        int ph = hstxid_phase(&X);
        if ((ph == HXP_HST && hstxid_hst(&X)->linked) || ph == HXP_LAPM) {
            while (c->w < c->to_send) {
                uint8_t b = prbs(c->seed_out, c->w);
                if (hstxid_write(&X, &b, 1) != 1) break;
                c->w++;
            }
        }
        while ((n = hstxid_read(&X, buf, sizeof buf)) > 0)
            for (i = 0; i < n; i++, c->r++) if (buf[i] != prbs(c->seed_in, c->r)) c->bad++;
        return;
    }
    if (HC.linked) {
        while (c->w < c->to_send) {
            uint8_t b = prbs(c->seed_out, c->w);
            if (hstcall_write(&HC, &b, 1) != 1) break;
            c->w++;
        }
    }
    while ((n = hstcall_read(&HC, buf, sizeof buf)) > 0)
        for (i = 0; i < n; i++, c->r++) if (buf[i] != prbs(c->seed_in, c->r)) c->bad++;
}

/* ===================== the line, in blocks ===================== */
#define TXQ 8192
static int16_t txq[TXQ];
static long nsamp, proc_err;
static uint32_t txhash;
/* our output's power by what we send: V.22bis, HST (xid_level) */
static double pw_v22, pw_hst; static long n_v22, n_hst;
static void block(int b, int d)
{
    static int16_t rx[4000], tx[4000];
    int i;
    for (i = 0; i < b; i++) {
        long s = nsamp + i;
        int16_t atx = s >= d ? txq[(s - d) & (TXQ - 1)] : 0;
        rx[i] = v32line_tick(&L, atx, peer, &C);
        if ((s + 1) % 8 == 0) { now_ms = (s + 1) / 8; cal_ms(&C); }
    }
    if (v90m_process_linear(O.m, rx, tx, (size_t)b) != V90M_OK) proc_err++;
    for (i = 0; i < b; i++) { txq[(nsamp + i) & (TXQ - 1)] = tx[i]; txhash = fnv(txhash, &tx[i], sizeof tx[i]); }
    {   /* V.22bis in data: its DATA_MOVING come, no DATA_STOPPED yet (the switch's) */
        int k, mv = 0, st = 0;
        for (k = 0; k < O.nev; k++) { mv |= O.ev[k] == V90M_EV_DATA_MOVING; st |= O.ev[k] == V90M_EV_DATA_STOPPED; }
        if (ans() && ans()->modulation == ANS_MOD_V22BIS && mv && !st) { for (i = 0; i < b; i++) pw_v22 += (double)tx[i] * tx[i]; n_v22 += b; }
    }
    if (ans() && ans()->modulation == ANS_MOD_HST && ans()->connected) { for (i = 0; i < b; i++) pw_hst += (double)tx[i] * tx[i]; n_hst += b; }
    nsamp += b;
    now_ms = nsamp / 8;
}
static void run_start(void)
{
    memset(txq, 0, sizeof txq);
    nsamp = 0; now_ms = 0; txhash = 2166136261u;
}
/* our host's ms: the endpoint's clock and the data */
static void our_ms(our_t *o)
{
    v90m_ec_tick(o->ec, 1);
    our_write(o);
    our_read(o);
}
static int data_done(void) { return (C.r >= O.to_send && O.r >= C.to_send) || O.end_ms >= 0; }
static void run_ms(long ms_max, int (*done)(void))
{
    while (now_ms < ms_max) {
        block(8, 8);
        our_ms(&O);
        if (done && done()) break;
    }
}

static void xid_call(const hstxid_cfg *xc, const our_cfg *oc, long to_us, long to_cal, uint32_t seed, long ms_max)
{
    our_init(&O, oc);
    line_init(seed);
    memset(&C, 0, sizeof C);
    C.kind = K_XID;
    hstxid_init(&X, xc);
    cal_data(to_us, to_cal, seed);
    run_start();
    run_ms(ms_max, data_done);
}

static int index_of(int ev, int from) { int i; for (i = from; i < O.nev; i++) if (O.ev[i] == ev) return i; return -1; }
static int count_of(int ev, int from) { int i, n = 0; for (i = from; i < O.nev; i++) n += O.ev[i] == ev; return n; }

static int info_is(int via, int tf, int tr, int t1, int of, int or_, int o1, int by)
{
    v90m_hst_info i;
    if (v90m_ec_get_hst_info(O.ec, &i) != V90M_OK) return 0;
    return i.via == via && i.their_flags == tf && i.their_rates == tr && i.their_f1 == t1
        && i.our_flags == of && i.our_rates == or_ && i.our_f1 == o1 && i.trigger == by;
}

/* ===================== part 1 ===================== */
typedef struct { uint32_t txh; int nev, ev[NEV], tx[NEV], rx[NEV]; v90m_ec_status es; v90m_hst_info hi; long got_us, got_cal, bad; } run_t;
static int status_same(const v90m_ec_status *a, const v90m_ec_status *b)
{
    return a->state == b->state && a->reason == b->reason && a->protocol == b->protocol && a->hst == b->hst
        && a->hst_rates == b->hst_rates && a->hst_back300 == b->hst_back300 && a->tx_queued == b->tx_queued
        && a->rx_avail == b->rx_avail && a->unacked == b->unacked && a->rx_frames == b->rx_frames
        && a->rx_frames_bad == b->rx_frames_bad && a->tx_i == b->tx_i && a->tx_i_retx == b->tx_i_retx
        && a->rx_i == b->rx_i && a->rx_i_dropped == b->rx_i_dropped && a->t401_expiries == b->t401_expiries
        && a->violations == b->violations && a->attn_tx == b->attn_tx && a->attn_rx == b->attn_rx;
}
static void keep(run_t *r)
{
    memset(r, 0, sizeof *r);
    r->txh = txhash; r->nev = O.nev;
    memcpy(r->ev, O.ev, sizeof r->ev); memcpy(r->tx, O.ev_tx, sizeof r->tx); memcpy(r->rx, O.ev_rx, sizeof r->rx);
    v90m_ec_get_status(O.ec, &r->es);
    v90m_ec_get_hst_info(O.ec, &r->hi);
    r->got_us = O.r; r->got_cal = C.r; r->bad = O.bad + C.bad;
}
static int same_run(const run_t *a, const run_t *b)
{
    return a->txh == b->txh && a->nev == b->nev && !memcmp(a->ev, b->ev, sizeof a->ev) && !memcmp(a->tx, b->tx, sizeof a->tx)
        && !memcmp(a->rx, b->rx, sizeof a->rx) && status_same(&a->es, &b->es) && a->got_us == b->got_us && a->got_cal == b->got_cal;
}

#if HSTX_PART == 0 || HSTX_PART == 1
static void xid_rates(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    v90m_stats sx;
    v90m_state st;
    int c, m0, s, r, mv, r1, r2, r3, k;
    long last37;
    hstxid_defaults(&xc);
    xid_call(&xc, &oc, 512, 16384, 31u, 60000);
    /* run on 3 s past the caller's 0x37 (8150 ms after its carrier off) */
    last37 = X.off_at / 8 + 8150 + 3000;
    run_ms(last37 > now_ms ? last37 : now_ms, NULL);
    c = index_of(V90M_EV_CONNECTED, 0);
    m0 = index_of(V90M_EV_DATA_MOVING, c + 1);
    s = index_of(V90M_EV_DATA_STOPPED, c + 1);
    r = index_of(V90M_EV_RATES, c + 1);
    mv = r >= 0 ? index_of(V90M_EV_DATA_MOVING, r + 1) : -1;
    printf("xid_rates: CONNECTED %d at %d/%d, DATA_MOVING, DATA_STOPPED, RATES %d at %d/%d, DATA_MOVING (indexes %d %d %d %d %d)\n",
           c >= 0 ? O.ev_mod[c] : -1, c >= 0 ? O.ev_tx[c] : -1, c >= 0 ? O.ev_rx[c] : -1,
           r >= 0 ? O.ev_mod[r] : -1, r >= 0 ? O.ev_tx[r] : -1, r >= 0 ? O.ev_rx[r] : -1, c, m0, s, r, mv);
    bound("events: CONNECTED V.22bis 2400/2400, DATA_MOVING, DATA_STOPPED, RATES HST 9600/450, DATA_MOVING",
          c == 0 && m0 == 1 && s == 2 && r == 3 && mv == 4 && O.ev_mod[0] == (int)V90M_CONN_V22BIS && O.ev_tx[0] == 2400
          && O.ev_rx[0] == 2400 && O.ev_mod[3] == (int)V90M_CONN_HST && O.ev_tx[3] == 9600 && O.ev_rx[3] == 450);
    bound("HST info: via XID, theirs 0x07/0xFC/0x06, ours 0x07/0xFC/0x06, by DM",
          info_is(V90M_HST_VIA_XID, 0x07, 0xFC, 0x06, 0x07, 0xFC, 0x06, V90M_HST_BY_DM));
    r1 = index_of(V90M_EV_RATES, mv + 1);
    r2 = r1 >= 0 ? index_of(V90M_EV_RATES, r1 + 1) : -1;
    r3 = r2 >= 0 ? index_of(V90M_EV_RATES, r2 + 1) : -1;
    k = r3 >= 0 ? count_of(V90M_EV_RATES, r3 + 1) : -1;
    printf("xid_rates: after it RATES tx %d, %d, then %d; %d more; DATA_STOPPED after %d; %ld octets to the caller, %ld from it, %ld wrong\n",
           r1 >= 0 ? O.ev_tx[r1] : -1, r2 >= 0 ? O.ev_tx[r2] : -1, r3 >= 0 ? O.ev_tx[r3] : -1, k, count_of(V90M_EV_DATA_STOPPED, mv + 1), C.r, O.r, C.bad + O.bad);
    bound("the caller's 0x35, 0x36 and 0x37: RATES 12000, 14400, then 16800",
          r1 >= 0 && r2 >= 0 && r3 >= 0 && O.ev_tx[r1] == 12000 && O.ev_tx[r2] == 14400 && O.ev_tx[r3] == 16800 && k == 0);
    bound("data never stopped by them", count_of(V90M_EV_DATA_STOPPED, mv + 1) == 0);
    bound("16 KiB to the caller, 512 octets from it, intact", C.r >= 16384 && O.r >= 512 && C.bad == 0 && O.bad == 0);
    v90m_get_stats(O.m, &sx);
    v90m_get_state(O.m, &st);
    bound("no retrain, no renegotiation, no end", sx.retrains == 0 && sx.renegotiations == 0 && st.end == V90M_END_NONE);
}

/* xid_level (the bench, 685bd63 at -6, -12, -18, -24 dBm0, [REC]
 * 2026-12-08): the same call with and without V90M_OPT_HST_FULL_LEVEL.
 * V.22bis, before the switch, at the configured level both times; every
 * HST sample of ours (both channels) at half its RMS without the option */
static double xid_level_run(unsigned opts, double *v22)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    oc.opts = opts;
    hstxid_defaults(&xc);
    pw_v22 = pw_hst = 0; n_v22 = n_hst = 0;
    xid_call(&xc, &oc, 512, 16384, 31u, 60000);
    *v22 = n_v22 ? sqrt(pw_v22 / n_v22) : 0;
    return n_hst ? sqrt(pw_hst / n_hst) : 0;
}
static void xid_level(void)
{
    double v22_full, v22_def, hst_full, hst_def;
    hst_full = xid_level_run(V90M_OPT_HST_FULL_LEVEL, &v22_full);
    hst_def = xid_level_run(0, &v22_def);
    printf("xid_level: our RMS, V.22bis %.0f and %.0f, HST %.0f and %.0f (option on, off): HST ratio %.3f; %ld octets to the caller, %ld wrong\n",
           v22_full, v22_def, hst_full, hst_def, hst_full > 0 ? hst_def / hst_full : 0, C.r, C.bad + O.bad);
    bound("V.22bis at the same RMS either way", v22_full > 0 && fabs(v22_def / v22_full - 1) < 0.01);
    bound("HST at half the RMS without the option (6 dB under), within 3 %", hst_full > 0 && fabs(hst_def / hst_full - 0.5) < 0.015);
    bound("16 KiB to the caller at the lower level, intact", C.r >= 16384 && C.bad == 0 && O.bad == 0);
}

static void xid_reversal(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    v90m_stats sx;
    hstxid_defaults(&xc);
    xc.hc.force_kind = 0; xc.hc.force_more[0].kind = xc.hc.force_more[1].kind = 0;
    xc.hc.rev_backlog = 64;
    xid_call(&xc, &oc, 2048, 1024, 32u, 90000);
    v90m_get_stats(O.m, &sx);
    printf("xid_reversal: reversals %u; %ld octets to the caller, %ld from it, %ld wrong\n", sx.reversals, C.r, O.r, C.bad + O.bad);
    bound("one reversal, the data intact", sx.reversals == 1 && C.r >= 1024 && O.r >= 2048 && C.bad == 0 && O.bad == 0);
}

static void xid_back300(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    int r;
    hstxid_defaults(&xc);
    xc.v42.flags = 0x03; xc.hc.flags = 0x03;
    xc.hc.force_kind = 0; xc.hc.force_more[0].kind = xc.hc.force_more[1].kind = 0;
    xid_call(&xc, &oc, 256, 4096, 33u, 60000);
    r = index_of(V90M_EV_RATES, 0);
    printf("xid_back300: RATES %d/%d; %ld octets to the caller, %ld from it, %ld wrong\n",
           r >= 0 ? O.ev_tx[r] : -1, r >= 0 ? O.ev_rx[r] : -1, C.r, O.r, C.bad + O.bad);
    bound("RATES rx 300, the data intact", r >= 0 && O.ev_rx[r] == 300 && C.r >= 4096 && O.r >= 256 && C.bad == 0 && O.bad == 0);
}
#endif

/* ===================== part 2 ===================== */
#if HSTX_PART == 0 || HSTX_PART == 2
static uint8_t resp_off[64]; static int resp_off_len;

/* a LAPM call: the caller's response read, our status */
static void lapm_call(const hstxid_cfg *xc, const our_cfg *oc, long data, uint32_t seed)
{
    xid_call(xc, oc, data, data, seed, data ? 40000 : 12000);
    if (!data) run_ms(12000, NULL);
}
static int lapm_ok(int comp, v90m_conn mod)
{
    v90m_ec_status s;
    v90m_state st;
    v90m_ec_get_status(O.ec, &s);
    v90m_get_state(O.m, &st);
    return s.state == V90M_EC_CONNECTED && s.protocol == V90M_EC_PROTO_LAPM && s.comp_alg == comp && st.modulation == mod
        && X.v42.got_set == 0 && hstxid_phase(&X) == HXP_LAPM;
}
static int resp_same(void) { return X.v42.resp_len == resp_off_len && memcmp(X.v42.resp, resp_off, (size_t)resp_off_len) == 0; }

static void xid_off(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    hstxid_defaults(&xc);
    oc.mods &= ~V90M_OPT_HST_XID;
    lapm_call(&xc, &oc, 0, 41u);
    resp_off_len = X.v42.resp_len;
    memcpy(resp_off, X.v42.resp, sizeof resp_off);
    printf("xid_off: our response %d octets, a set %d; LAPM %d, compression %d\n", resp_off_len, X.v42.got_set,
           lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS), V90M_EC_COMP_V42BIS);
    bound("no set in our response; LAPM with V.42 bis", resp_off_len == 43 && lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
}

static void xid_sabme(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    v90m_hst_info i;
    v90m_state st;
    int k, n_rates;
    hstxid_defaults(&xc);
    xc.v42.sabme = 1;
    lapm_call(&xc, &oc, 4096, 42u);
    v90m_get_state(O.m, &st);
    v90m_ec_get_hst_info(O.ec, &i);
    for (k = 0, n_rates = 0; k < O.nev; k++) n_rates += O.ev[k] == V90M_EV_RATES;
    printf("xid_sabme: modulation %d, RATES %d; a set read %d; via %d; %ld octets each way read, %ld wrong\n",
           st.modulation, n_rates, X.v42.got_set, i.via, C.r < O.r ? C.r : O.r, C.bad + O.bad);
    bound("V.22bis to the end, LAPM, no compression, via none",
          st.modulation == V90M_CONN_V22BIS && n_rates == 0 && i.via == V90M_HST_VIA_NONE && X.v42.got_set == 1
          && hstxid_phase(&X) == HXP_LAPM);
    {
        v90m_ec_status s;
        v90m_ec_get_status(O.ec, &s);
        bound("LAPM, compression none", s.protocol == V90M_EC_PROTO_LAPM && s.comp_alg == V90M_EC_COMP_NONE);
    }
    bound("4 KiB each way intact", C.r >= 4096 && O.r >= 4096 && C.bad == 0 && O.bad == 0);
}

static void xid_no_set(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    hstxid_defaults(&xc);
    xc.v42.no_set = 1;
    static run_t r[2];
    int k, lapm;
    lapm_call(&xc, &oc, 0, 43u);
    lapm = lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS);
    printf("xid_no_set: our response %s xid_off's; LAPM %d\n", resp_same() ? "is" : "is NOT", lapm);
    bound("our response is xid_off's; LAPM with V.42 bis", resp_same() && lapm);
    /* the spec's anti-goal: with the option on, a call whose XID has no set
     * is the call with it off, sample for sample (nov8_hst_same's test) */
    for (k = 0; k < 2; k++) {
        our_cfg o = xid_ours();
        if (!k) o.mods &= ~V90M_OPT_HST_XID;
        lapm_call(&xc, &o, 0, 43u);
        keep(&r[k]);
    }
    printf("xid_no_set: off: %d events, on: %d events; our samples, the events and the endpoint's status %s\n",
           r[0].nev, r[1].nev, same_run(&r[0], &r[1]) ? "the same" : "DIFFERENT");
    bound("with the option on and off: the same samples, events and endpoint status, via none",
          same_run(&r[0], &r[1]) && r[1].hi.via == V90M_HST_VIA_NONE && r[0].nev > 0);
}

static void xid_unlinked(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    hstxid_defaults(&xc);
    oc.link = 0;
    lapm_call(&xc, &oc, 0, 41u);
    printf("xid_unlinked: our response %s xid_off's; LAPM %d\n", resp_same() ? "is" : "is NOT", lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
    bound("as xid_off", resp_same() && lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
}

static void xid_no_rate(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    hstxid_defaults(&xc);
    oc.max_down = 7200;
    lapm_call(&xc, &oc, 0, 44u);
    printf("xid_no_rate: max_down_bps 7200: a set %d; LAPM %d\n", X.v42.got_set, lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
    bound("no set; LAPM", lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
}

static void xid_1200(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    hstxid_defaults(&xc);
    xc.v22_1200 = 1;
    lapm_call(&xc, &oc, 0, 45u);
    printf("xid_1200: CONNECTED %d at %d; a set %d; LAPM %d\n", O.conn_mod, O.conn_tx, X.v42.got_set, lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22));
    bound("V.22, no set, LAPM", O.conn_mod == (int)V90M_CONN_V22 && lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22));
}

static void xid_no_mod_hst(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    hstxid_defaults(&xc);
    oc.mods &= ~V90M_MOD_HST;
    lapm_call(&xc, &oc, 0, 46u);
    printf("xid_no_mod_hst: a set %d; LAPM %d\n", X.v42.got_set, lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
    bound("no set; LAPM", lapm_ok(V90M_EC_COMP_V42BIS, V90M_CONN_V22BIS));
}
#endif

/* ===================== part 3 ===================== */
#if HSTX_PART == 0 || HSTX_PART == 3
static void xid_no_cm(void)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    answer_t *a;
    long wait = -1, wait_end = -1, v22 = -1;
    int mv;
    hstxid_defaults(&xc);
    xc.no_v8 = 1;
    xc.hc.force_kind = 0; xc.hc.force_more[0].kind = xc.hc.force_more[1].kind = 0;
    our_init(&O, &oc);
    line_init(51u);
    memset(&C, 0, sizeof C);
    C.kind = K_XID;
    hstxid_init(&X, &xc);
    cal_data(256, 2048, 51u);
    run_start();
    a = ans();
    while (now_ms < 60000 && !data_done()) {
        block(8, 8);
        our_ms(&O);
        if (wait < 0 && a->phase == ANS_HST_WAIT) wait = now_ms;
        if (wait >= 0 && wait_end < 0 && a->phase != ANS_HST_WAIT) wait_end = now_ms;
        if (v22 < 0 && a->phase == ANS_V22) v22 = now_ms;
    }
    /* after the V.22bis call's own DATA_MOVING: HST's RATES, then data */
    mv = index_of(V90M_EV_RATES, 0);
    mv = mv >= 0 ? index_of(V90M_EV_DATA_MOVING, mv + 1) : -1;
    printf("xid_no_cm: the HST wait %ld ms, then V.22bis; RATES and DATA_MOVING at %ld ms: HST %d at %d/%d; %ld octets to the caller, %ld from it, %ld wrong\n",
           wait_end - wait, mv >= 0 ? O.ev_ms[mv] : -1, mv >= 0 ? O.ev_mod[mv] : -1, mv >= 0 ? O.ev_tx[mv] : -1,
           mv >= 0 ? O.ev_rx[mv] : -1, C.r, O.r, C.bad + O.bad);
    bound("the HST wait ran out (at least HST_W_MS), then V.22bis", wait >= 0 && wait_end - wait >= HST_W_MS && v22 >= wait_end);
    bound("then the XID path to HST data, intact", mv >= 0 && O.ev_mod[mv] == (int)V90M_CONN_HST && C.r >= 2048 && O.r >= 256 && C.bad == 0 && O.bad == 0);
}

static void v32bis_xid(void)
{
    our_cfg oc = xid_ours();
    hx_v42_cfg hc;
    vc_cfg cc;
    v8_menu_t cm;
    v90m_ec_status s;
    v90m_state st;
    our_init(&O, &oc);
    line_init(52u);
    memset(&C, 0, sizeof C);
    C.kind = K_V32;
    hx_v42_defaults(&hc);
    hc.bps = 14400;
    hx_v42_init(&C.v42, &hc);
    memset(&cc, 0, sizeof cc);
    cc.level = 3000; cc.rates = 0x1Fu; cc.trn_len = 1280;
    cc.getbit = v32_get; cc.putbit = v32_put; cc.user = &C;
    v32call_init(&C.vc, &cc);
    memset(&cm, 0, sizeof cm);
    cm.call_function = V8_CALLF_DATA; cm.modes = V8_MOD_V32 | V8_MOD_V22; cm.n_mod_octets = 3;
    v8call_init(&C.v8, 8000, 4243, &cm);
    run_start();
    run_ms(15000, NULL);
    v90m_ec_get_status(O.ec, &s);
    v90m_get_state(O.m, &st);
    printf("v32bis_xid: modulation %d at %d; the caller read a set %d, its V.42 state %d; LAPM %d\n",
           st.modulation, st.tx_bps, C.v42.got_set, hx_v42_state(&C.v42), s.protocol);
    bound("no set back; LAPM at V.32bis", st.modulation == V90M_CONN_V32BIS && C.v42.got_set == 0 && C.v42.resp_len > 0
          && hx_v42_state(&C.v42) == HX_LAPM_UP && s.state == V90M_EC_CONNECTED && s.protocol == V90M_EC_PROTO_LAPM);
}

static void nov8_hst_same(void)
{
    static run_t r[2];
    int k;
    for (k = 0; k < 2; k++) {
        hstcall_cfg hc;
        our_cfg oc = xid_ours();
        if (!k) oc.mods &= ~V90M_OPT_HST_XID;
        hstcall_defaults(&hc); hc.short_ab = 1;
        our_init(&O, &oc);
        line_init(53u);
        memset(&C, 0, sizeof C);
        C.kind = K_HST;
        hstcall_init(&HC, &hc);
        cal_data(1024, 4096, 53u);
        run_start();
        run_ms(30000, NULL);
        keep(&r[k]);
    }
    printf("nov8_hst_same: off: %d events, via %d, %ld / %ld octets; on: %d events, via %d, %ld / %ld octets; %s\n",
           r[0].nev, r[0].hi.via, r[0].got_cal, r[0].got_us, r[1].nev, r[1].hi.via, r[1].got_cal, r[1].got_us,
           same_run(&r[0], &r[1]) ? "the same" : "DIFFERENT");
    bound("0.7's caller: the same samples, events and endpoint status, via LR both times",
          same_run(&r[0], &r[1]) && r[0].hi.via == V90M_HST_VIA_LR && r[1].hi.via == V90M_HST_VIA_LR && r[0].bad == 0);
}

static void bs_run(int b, run_t *r)
{
    hstxid_cfg xc;
    our_cfg oc = xid_ours();
    long total = 20L * FS;
    hstxid_defaults(&xc);
    our_init(&O, &oc);
    line_init(54u);
    memset(&C, 0, sizeof C);
    C.kind = K_XID;
    hstxid_init(&X, &xc);
    cal_data(256, 4096, 54u);
    run_start();
    while (nsamp < total) {
        int n = total - nsamp < b ? (int)(total - nsamp) : b;
        long ms0 = now_ms;
        block(n, 4000);
        while (ms0 < now_ms) { our_ms(&O); ms0++; }
    }
    keep(r);
}
static void block_size(void)
{
    static run_t r[3];
    static const int bs[3] = { 1, 160, 4000 };
    int k, same = 1;
    for (k = 0; k < 3; k++) {
        bs_run(bs[k], &r[k]);
        printf("block_size %d: %d events; %ld octets to the caller, %ld to us, %ld wrong\n", bs[k], r[k].nev, r[k].got_cal, r[k].got_us, r[k].bad);
        if (k > 0) same &= same_run(&r[k], &r[0]);
    }
    bound("HST data, intact", r[0].got_cal > 0 && r[0].got_us > 0 && r[0].bad == 0 && r[0].hi.via == V90M_HST_VIA_XID);
    bound("blocks of 1, 160 and 4000: the same samples, events and endpoint status", same);
}
#endif

int main(void)
{
    /* the helpers each part may not use */
    (void)v32_get; (void)v32_put; (void)ans; (void)info_is; (void)count_of; (void)index_of; (void)xid_call; (void)keep; (void)same_run;
#if HSTX_PART == 0 || HSTX_PART == 1
    xid_rates();
    xid_level();
    xid_reversal();
    xid_back300();
#endif
#if HSTX_PART == 0 || HSTX_PART == 2
    xid_off();
    xid_sabme();
    xid_no_set();
    xid_unlinked();
    xid_no_rate();
    xid_1200();
    xid_no_mod_hst();
#endif
#if HSTX_PART == 0 || HSTX_PART == 3
    xid_no_cm();
    v32bis_xid();
    nov8_hst_same();
    block_size();
#endif
    CHECK_EQ_I(proc_err, 0);
    if (O.m) v90m_destroy(O.m);
    if (O.ec) v90m_ec_destroy(O.ec);
    T_REPORT("test_answer_hst_xid");
}
