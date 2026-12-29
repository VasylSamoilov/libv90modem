/* MNP (V.42 Annex A) through the public API: the library answers with a
 * v90m_ec_t on its bit pump, MNP on (cfg.mnp.enable), started the way
 * docs/error-control.md says (v90m_ec_reset at V90M_EV_CONNECTED, the line
 * rates given with v90m_ec_set_rates then and at each V90M_EV_RATES). The
 * callers are the simulator's modems with sim/mnppeer, an independent MNP
 * entity, on their bits: a V.32bis caller (sim/v32call through V.8, over
 * sim/v32line) and a V.22bis and a V.21 caller (sim/callpeer, its bit pump
 * taken over with callpeer_set_pump). Each MNP call moves a PRBS each way,
 * checked octet by octet, and is released by us with LD 255. With MNP off
 * the same callers get 0.6.0's endpoint (mnp_off below).
 * Linked with the development archive alone (the simulator's callers). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "test.h"
#include "callpeer.h"
#include "v8call.h"
#include "v32call.h"
#include "v32line.h"
#include "mnppeer.h"

#ifdef TEST_SHORT
#define DATA_FAST 4096           /* octets each way, V.32bis and V.22bis */
#define DATA_V21  256            /* octets each way at 300 bit/s */
#else
#define DATA_FAST 32768
#define DATA_V21  2048
#endif

enum { CALLER_V32 = 0, CALLER_V22, CALLER_V21 };

/* PRBS-23 (x^23 + x^18 + 1), eight bits to the octet */
typedef struct { uint32_t r; size_t n; } prbs_t;
static uint8_t prbs_next(prbs_t *p)
{
    unsigned o = 0; int b;
    for (b = 0; b < 8; b++) {
        unsigned x = ((p->r >> 22) ^ (p->r >> 17)) & 1u;
        p->r = ((p->r << 1) | x) & 0x7FFFFFu;
        o |= x << b;
    }
    p->n++;
    return (uint8_t)o;
}

/* ---- our end: the modem and the endpoint, as a host would wire them ---- */
typedef struct {
    v90m_t *m;
    v90m_ec_t *ec;
    v90m_ec_cfg cfg;
    int ec_on;                   /* the endpoint was reset at CONNECTED */
    long ec_ms;                  /* ms ticked since */
    int rates_calls, rates_ev;
    int tx_bps, rx_bps;
    int stops, restores;         /* DATA_STOPPED, DATA_MOVING passed on */
} ans_t;

static int ans_get(void *u) { ans_t *a = u; return a->ec_on ? v90m_ec_tx_bit(a->ec) : 1; }
static void ans_put(void *u, int b) { ans_t *a = u; if (a->ec_on) v90m_ec_rx_bit(a->ec, b); }

/* the host pattern: reset at CONNECTED, the rates then and at RATES; a
 * retrain's stop and restart passed on */
static void ans_event(void *u, v90m_event ev)
{
    ans_t *a = u;
    v90m_state st;
    if (ev == V90M_EV_DATA_STOPPED && a->ec_on) { v90m_ec_line_stopped(a->ec); a->stops++; }
    if (ev == V90M_EV_DATA_MOVING && a->ec_on) { v90m_ec_line_restored(a->ec); a->restores++; }
    if (ev != V90M_EV_CONNECTED && ev != V90M_EV_RATES) return;
    v90m_get_state(a->m, &st);
    if (ev == V90M_EV_CONNECTED) {
        CHECK_EQ_I(v90m_ec_reset(a->ec, &a->cfg), V90M_OK);
        a->ec_on = 1; a->ec_ms = 0;
    } else a->rates_ev++;
    CHECK_EQ_I(v90m_ec_set_rates(a->ec, st.tx_bps, st.rx_bps), V90M_OK);
    a->rates_calls++;
    a->tx_bps = st.tx_bps; a->rx_bps = st.rx_bps;
}

static void ans_init(ans_t *a, unsigned mods, int mnp_on)
{
    v90m_cfg c; int err;
    memset(a, 0, sizeof *a);
    v90m_ec_cfg_default(&a->cfg, 0);
    a->cfg.mnp.enable = mnp_on;
    a->ec = v90m_ec_create(&a->cfg, &err);
    CHECK(a->ec != NULL);
    v90m_cfg_default(&c);
    c.role = V90M_ROLE_ANSWER; c.modulations = mods;
    c.getbit = ans_get; c.putbit = ans_put; c.on_event = ans_event; c.user = a;
    a->m = v90m_create(&c, &err);
    CHECK(a->m != NULL);
}

/* ---- the caller: a modem with mnppeer on its bits once it is connected ---- */
typedef struct {
    int kind;
    mnppeer_t p; int p_on;
    v8call_t v8; v32call_t vc; v32line_t line;     /* CALLER_V32 */
    callpeer_t cp;                                 /* CALLER_V22, CALLER_V21 */
    int16_t x;                                     /* the sample in flight: to us (V.32bis),
                                                      to the caller (callpeer) */
} cal_t;

static int cal_get(void *u) { cal_t *c = u; return c->p_on ? mnppeer_tx_bit(&c->p) : 1; }
static void cal_put(void *u, int b) { cal_t *c = u; if (c->p_on) mnppeer_rx_bit(&c->p, b); }

/* the V.32bis caller on the line's clock: V.8, then V.32bis */
static double v32_peer(void *u, double rx)
{
    cal_t *c = u;
    if (c->v8.state != V8C_DONE) {
        int16_t tx = 0; long q = lrint(rx);
        v8call_tick(&c->v8, (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q), &tx);
        return tx;
    }
    return v32call_tick(&c->vc, rx);
}

static mnp_peer_cfg peer_cfg(int framing)
{
    mnp_peer_cfg pc;
    memset(&pc, 0, sizeof pc);
    pc.originator = 1;
    pc.framing = framing;
    pc.k = 8; pc.n401 = 64;
    if (framing == 2) { pc.send_opt = 1; pc.opt = 2; }
    pc.seed = 11u;
    return pc;
}

static void cal_init(cal_t *c, int kind)
{
    memset(c, 0, sizeof *c);
    c->kind = kind;
    if (kind == CALLER_V32) {
        vc_cfg cc; v32line_cfg lc; v8_menu_t cm;
        memset(&lc, 0, sizeof lc);
        lc.mulaw = 1; lc.loss_db = 6; lc.delay = 200; lc.near_db = 15; lc.far_db = 20;
        lc.c_near_db = 15; lc.c_far_db = 20; lc.noise_a_dbm0 = -300; lc.noise_c_dbm0 = -300; lc.seed = 1;
        v32line_init(&c->line, &lc);
        memset(&cc, 0, sizeof cc);
        cc.level = 3000; cc.rates = 0x1Fu;   /* every rate, 4800 to 14400 */ cc.trn_len = 1280;
        cc.getbit = cal_get; cc.putbit = cal_put; cc.user = c;
        v32call_init(&c->vc, &cc);
        memset(&cm, 0, sizeof cm);
        cm.call_function = V8_CALLF_DATA; cm.modes = V8_MOD_V32 | V8_MOD_V22; cm.n_mod_octets = 3;
        v8call_init(&c->v8, 8000, 4243, &cm);
    } else {
        callpeer_init(&c->cp, 1, kind == CALLER_V22 ? V8_MOD_V22 : V8_MOD_V21, 1, 3000);
        callpeer_set_pump(&c->cp, cal_get, cal_put, c);
    }
}

static int cal_connected(const cal_t *c)
{
    return c->kind == CALLER_V32 ? c->vc.connected && c->vc.state == VCS_DATA : c->cp.connected;
}

/* ---- one call ---- */
typedef struct { ans_t a; cal_t c; long ms; } call_t;
static call_t K;

/* one ms: 8 samples both ways, then the timers */
static void call_ms(call_t *k)
{
    int i;
    for (i = 0; i < 8; i++) {
        int16_t tx;
        if (k->c.kind == CALLER_V32) {
            v90m_process_linear(k->a.m, &k->c.x, &tx, 1);
            k->c.x = v32line_tick(&k->c.line, tx, v32_peer, &k->c);
        } else {
            int16_t rx = callpeer_tick(&k->c.cp, k->c.x);
            v90m_process_linear(k->a.m, &rx, &tx, 1);
            k->c.x = tx;
        }
    }
    if (!k->c.p_on && cal_connected(&k->c)) k->c.p_on = 1;
    if (k->c.p_on) mnppeer_tick(&k->c.p, 1);
    if (k->a.ec_on) { v90m_ec_tick(k->a.ec, 1); k->a.ec_ms++; }
    k->ms++;
}

static void call_start(call_t *k, int kind, int framing, int mnp_on)
{
    mnp_peer_cfg pc = peer_cfg(framing);
    unsigned mods = kind == CALLER_V32 ? V90M_MOD_V32BIS | V90M_MOD_V22 | V90M_MOD_V21
                                       : V90M_MOD_V22 | V90M_MOD_V21;
    /* sim/callpeer counts as connected in V.21 as soon as V.8 has chosen
     * it, some 100 ms before we are: its LR waits as a caller's would for
     * our carrier */
    if (kind == CALLER_V21) pc.lr_delay_ms = 500;
    ans_init(&k->a, mods, mnp_on);
    cal_init(&k->c, kind);
    mnppeer_init(&k->c.p, &pc);
    k->ms = 0;
}

static void call_done(call_t *k)
{
    v90m_destroy(k->a.m);
    v90m_ec_destroy(k->a.ec);
}

static const char *cname(int kind)
{
    return kind == CALLER_V32 ? "V.32bis" : kind == CALLER_V22 ? "V.22bis" : "V.21";
}

/* MNP on: connected in MNP with the caller's framing, total octets each
 * way intact, released by us with LD 255. retrain (V.32bis): halfway, the
 * caller retrains offering 9600 bit/s at most, a real rate change: the
 * host gives the new rates at V90M_EV_RATES */
static void mnp_call(const char *name, int kind, int framing, size_t total, int retrain)
{
    call_t *k = &K;
    v90m_ec_status s;
    v90m_state st;
    prbs_t up_w = { 1u, 0 }, up_r = { 1u, 0 }, dn_w = { 0x5A5A5u, 0 }, dn_r = { 0x5A5A5u, 0 };
    size_t up_got = 0, dn_got = 0;
    long up_bad = 0, dn_bad = 0, t_mnp = -1, t_data = -1, drain_ms = 0;
    int st750 = -1, retrained = 0;
    uint8_t buf[256];

    call_start(k, kind, framing, 1);
    while (k->ms < 60000 && t_mnp < 0) {
        call_ms(k);
        if (k->a.ec_on && k->a.ec_ms == 750) st750 = v90m_ec_state(k->a.ec);
        if (k->a.ec_on && v90m_ec_state(k->a.ec) == V90M_EC_CONNECTED) t_mnp = k->ms;
        if (k->a.ec_on && v90m_ec_state(k->a.ec) == V90M_EC_ASYNC) break;
    }
    CHECK(t_mnp > 0);
    v90m_ec_get_status(k->a.ec, &s);
    v90m_get_state(k->a.m, &st);
    CHECK_EQ_I(s.protocol, V90M_EC_PROTO_MNP);
    CHECK_EQ_I(s.mnp_framing, framing);
    CHECK_EQ_I(mnppeer_state(&k->c.p), MNPP_CONNECTED);
    CHECK_EQ_I(k->a.rates_calls, 1);
    CHECK_EQ_I(k->a.tx_bps, st.tx_bps);
    CHECK_EQ_I(st.tx_bps, kind == CALLER_V32 ? 14400 : kind == CALLER_V22 ? 2400 : 300);
    /* at 300 bit/s the LR outlasts T400, which was held for it */
    if (kind == CALLER_V21) CHECK_EQ_I(st750, V90M_EC_DETECT);

    /* the PRBS both ways: written as room allows, every octet read checked */
    while (k->ms < t_mnp + 1200000 && (up_got < total || dn_got < total)) {
        size_t n, i;
        call_ms(k);
        while (up_w.n < total && v90m_ec_write_space(k->a.ec) > 0) {
            uint8_t b; prbs_t save = up_w;
            b = prbs_next(&up_w);
            if (v90m_ec_write(k->a.ec, &b, 1) != 1) { up_w = save; break; }
        }
        while (dn_w.n < total) {
            prbs_t save = dn_w;
            uint8_t b = prbs_next(&dn_w);
            if (mnppeer_write(&k->c.p, &b, 1) != 1) { dn_w = save; break; }
        }
        while ((n = mnppeer_read(&k->c.p, buf, sizeof buf)) > 0)
            for (i = 0; i < n; i++, up_got++) up_bad += buf[i] != prbs_next(&up_r);
        while ((n = v90m_ec_read(k->a.ec, buf, sizeof buf)) > 0)
            for (i = 0; i < n; i++, dn_got++) dn_bad += buf[i] != prbs_next(&dn_r);
        if (retrain && !retrained && up_got >= total / 2) {
            k->c.vc.cfg.rates = 0x07u;          /* 4800, 7200, 9600 */
            CHECK_EQ_I(v32call_retrain(&k->c.vc), 0);
            retrained = 1;
        }
        if (v90m_ec_state(k->a.ec) != V90M_EC_CONNECTED) break;
    }
    t_data = k->ms - t_mnp;
    CHECK_EQ_I((long)up_got, (long)total); CHECK_EQ_I((long)dn_got, (long)total);
    CHECK_EQ_I(up_bad, 0); CHECK_EQ_I(dn_bad, 0);
    v90m_ec_get_status(k->a.ec, &s);
    CHECK_EQ_I(s.state, V90M_EC_CONNECTED);
    if (!retrain) CHECK_EQ_I(s.rx_frames_bad, 0);    /* a retrain may cut a frame */
    CHECK_EQ_I(retrained, retrain);
    CHECK_EQ_I(s.t401_expiries, 0);

    /* our release once everything we wrote is acknowledged: LD 255, then
     * the line until it has left */
    while (v90m_ec_tx_idle(k->a.ec) != 1 && k->ms < t_mnp + 1260000) call_ms(k);
    CHECK(v90m_ec_tx_idle(k->a.ec) == 1);
    v90m_ec_release(k->a.ec);
    CHECK_EQ_I(v90m_ec_state(k->a.ec), V90M_EC_DISCONNECTED);
    while (v90m_ec_tx_busy(k->a.ec) == 1 && drain_ms++ < 100000) call_ms(k);
    {
        long i;
        for (i = 0; i < 500; i++) call_ms(k);    /* the line's delay */
    }
    v90m_ec_get_status(k->a.ec, &s);
    CHECK_EQ_I(s.reason, V90M_EC_R_LOCAL);
    CHECK_EQ_I(k->c.p.rx_ld_reason, 255);
    CHECK_EQ_I(mnppeer_state(&k->c.p), MNPP_DISCONNECTED);
    /* every RATES event gave the endpoint the modem's rates */
    CHECK_EQ_I(k->a.rates_calls, 1 + k->a.rates_ev);
    v90m_get_state(k->a.m, &st);
    CHECK_EQ_I(k->a.tx_bps, st.tx_bps); CHECK_EQ_I(k->a.rx_bps, st.rx_bps);
    if (retrain) {
        CHECK(k->a.rates_ev >= 1);
        CHECK_EQ_I(st.tx_bps, 9600); CHECK_EQ_I(st.rx_bps, 9600);
        CHECK(k->a.stops >= 1 && k->a.restores >= 1);
        printf("%s: a retrain halfway to 9600 bit/s: %d RATES event%s, the endpoint given %d/%d; "
               "data stopped and moving again %d / %d time%s\n", name, k->a.rates_ev, k->a.rates_ev == 1 ? "" : "s",
               k->a.tx_bps, k->a.rx_bps, k->a.stops, k->a.restores, k->a.restores == 1 ? "" : "s");
    }
    printf("%s: %s %d/%d bit/s, MNP framing %d after %.3f s%s; %d octets each way %s in %.1f s; "
           "T401 expiries %lu, retransmitted %lu; LD %d to the caller\n",
           name, cname(kind), st.tx_bps, st.rx_bps, s.mnp_framing, t_mnp / 1000.0,
           st750 == V90M_EC_DETECT ? " (T400 held for the LR)" : "", (int)total,
           up_bad == 0 && dn_bad == 0 && up_got == total && dn_got == total ? "intact" : "DAMAGED",
           t_data / 1000.0, s.t401_expiries, s.tx_i_retx, k->c.p.rx_ld_reason);
    call_done(k);
}

/* MNP off: the same callers get 0.6.0's endpoint. An LR in start-stop is
 * characters: start-stop at T400, 3000 ms after the reset. An LR in HDLC
 * comes with flags, which say LAPM (V.42 7.2.1.3): the protocol phase,
 * where no SABME ever comes, so NO_SABME after establish_ms (30 s) */
static void mnp_off(int kind, int framing)
{
    call_t *k = &K;
    int at_before = -1, at_t400 = -1;     /* just before and at the answering T400, 3000 ms */
    long t_end = -1;
    v90m_ec_status s;
    call_start(k, kind, framing, 0);
    while (k->ms < 60000 && (!k->a.ec_on || k->a.ec_ms < 3000)) {
        call_ms(k);
        if (k->a.ec_on && k->a.ec_ms == 2999) at_before = v90m_ec_state(k->a.ec);
    }
    at_t400 = v90m_ec_state(k->a.ec);
    v90m_ec_get_status(k->a.ec, &s);
    CHECK(k->c.p.est_tries >= 1);
    if (framing == 2) {
        CHECK_EQ_I(at_before, V90M_EC_DETECT);
        CHECK_EQ_I(at_t400, V90M_EC_ASYNC);
        CHECK_EQ_I(s.protocol, V90M_EC_PROTO_ASYNC);
    } else {
        CHECK_EQ_I(at_t400, V90M_EC_ESTABLISH);
        CHECK_EQ_I(s.protocol, V90M_EC_PROTO_LAPM);
#ifndef TEST_SHORT
        while (k->ms < 60000 && v90m_ec_state(k->a.ec) != V90M_EC_DISCONNECTED) call_ms(k);
        t_end = k->a.ec_ms;
        v90m_ec_get_status(k->a.ec, &s);
        CHECK_EQ_I(s.state, V90M_EC_DISCONNECTED);
        CHECK_EQ_I(s.reason, V90M_EC_R_NO_SABME);
        CHECK(t_end > 30000 && t_end <= 30750);
#endif
    }
    CHECK(s.protocol != V90M_EC_PROTO_MNP);
    if (framing == 2)
        printf("mnp_off: %s, the caller's LR in framing 2: state %d at 2999 ms, %d (start-stop) at 3000 ms\n",
               cname(kind), at_before, at_t400);
    else if (t_end >= 0)
        printf("mnp_off: %s, the caller's LR in framing 3: LAPM's flags, state %d at 3000 ms; NO_SABME at %.3f s\n",
               cname(kind), at_t400, t_end / 1000.0);
    else
        printf("mnp_off: %s, the caller's LR in framing 3: LAPM's flags, state %d at 3000 ms\n", cname(kind), at_t400);
    call_done(k);
}

/* Use the bit-level peer as a transparent LT transport. Neither its
 * compressed request nor its expected response was made by our coder. */
static void m5_ms(v90m_ec_t *e, mnppeer_t *p, int lose)
{
    int i;
    for (i = 0; i < 12; i++) {
        int bit = v90m_ec_tx_bit(e);
        mnppeer_rx_bit(p, lose ? 1 : bit);
        v90m_ec_rx_bit(e, mnppeer_tx_bit(p));
    }
    v90m_ec_tick(e, 1);
    mnppeer_tick(p, 1);
}

static void m5_call(int fr, int offer, int enable, int malformed)
{
    /* 64 runs of 253 bytes from the peer. The application stalls
     * until more than a receive ring can be waiting. */
    static const uint8_t runs[] = {
        0xc0,0x80,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,
        0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,
        0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,
        0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,
        0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,
        0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,
        0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,
        0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,
        0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,
        0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,
        0x00,0x07,0xf4,0x00,0x1f,0xd0,0x00,0x7f,0x40,0x01,0xfd,0x00,0x07,0xf4,0x00,0x1f,
        0xd7,0xff,
    };
    static const uint8_t invalid[] = { 0, 0x0f, 0xec };
    static const uint8_t text[] = "abracadabra!";
    static const uint8_t packed[] = { 0xd0,0xe8,0xb6,0x41,0xa4,0x0d,0x28,0x09,0x05,0x37,0xff };
    static mnppeer_t p;
    mnp_peer_cfg pc = peer_cfg(fr);
    v90m_ec_cfg c;
    v90m_ec_status st;
    v90m_ec_t *e;
    int err, t, bad = 0, active = enable && (offer & 1);
    size_t n, got = 0, nr = 0;
    uint8_t buf[127], resp[64] = { 0 };
    pc.param9 = offer; pc.n401 = 8;
    mnppeer_init(&p, &pc);
    v90m_ec_cfg_default(&c, 0);
    c.mnp.enable = 1;
    e = v90m_ec_create(&c, &err);
    CHECK(e != NULL);
    CHECK_EQ_I(v90m_ec_set_mnp5(e, 2), V90M_EINVAL);
    if (enable) CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_OK);
    for (t = 0; t < 6000 && v90m_ec_state(e) != V90M_EC_CONNECTED; t++) m5_ms(e, &p, 0);
    CHECK_EQ_I(v90m_ec_set_mnp5(e, 0), V90M_ESTATE);
    v90m_ec_get_status(e, &st);
    CHECK_EQ_I(st.state, V90M_EC_CONNECTED); CHECK_EQ_I(st.protocol, V90M_EC_PROTO_MNP);
    CHECK_EQ_I(p.reply9, active); CHECK_EQ_I(st.comp_alg, active ? V90M_EC_COMP_MNP5 : V90M_EC_COMP_NONE);
    CHECK_EQ_I(st.comp_tx, active); CHECK_EQ_I(st.comp_rx, active);
    CHECK_EQ_I(st.alg_on, st.comp_alg); CHECK_EQ_I(st.enc_on, active); CHECK_EQ_I(st.dec_on, active);
    CHECK_EQ_I(st.comp_n2, 0); CHECK_EQ_I(st.comp_n7, 0);
    if (malformed) {
        CHECK_EQ_I(mnppeer_write(&p, invalid, sizeof invalid), sizeof invalid);
        for (t = 0; t < 3000 && v90m_ec_state(e) != V90M_EC_DISCONNECTED; t++) m5_ms(e, &p, 0);
        v90m_ec_get_status(e, &st);
        CHECK_EQ_I(st.reason, V90M_EC_R_COMPRESSION);
    } else {
        CHECK_EQ_I(v90m_ec_write(e, text, sizeof text-1), sizeof text-1);
        /* Drop the first LT. Re-send the stored wire octets once. */
        for (t = 0; t < 100; t++) m5_ms(e, &p, active);
        if (active) CHECK_EQ_I(mnppeer_write(&p, runs, sizeof runs), sizeof runs);
        else CHECK_EQ_I(mnppeer_write(&p, text, sizeof text-1), sizeof text-1);
        for (t = 0; t < 30000; t++) {
            m5_ms(e, &p, 0);
            if (t == 1000 && active) {
                v90m_ec_get_status(e, &st);
                CHECK(st.rx_avail >= 4000);
            }
            if (t < 1000) continue;
            n = v90m_ec_read(e, buf, sizeof buf);
            if (active) { size_t i; for (i = 0; i < n; i++) bad += buf[i] != 'A'; }
            else if (got + n > sizeof text-1 || memcmp(buf, text + got, n)) bad++;
            got += n;
            nr += mnppeer_read(&p, resp + nr, sizeof resp - nr);
            if (got >= (active ? 64*253 : sizeof text-1) && v90m_ec_tx_idle(e) && nr) break;
        }
        CHECK_EQ_I(got, active ? 64*253 : sizeof text-1); CHECK_EQ_I(bad, 0);
        CHECK_EQ_I(nr, active ? sizeof packed : sizeof text-1);
        CHECK(!memcmp(resp, active ? packed : text, active ? sizeof packed : sizeof text-1));
        v90m_ec_get_status(e, &st);
        CHECK_EQ_I(st.comp_in, active ? sizeof text-1 : 0); CHECK_EQ_I(st.comp_out, active ? sizeof packed : 0);
        CHECK_EQ_I(st.decomp_in, active ? sizeof runs : 0); CHECK_EQ_I(st.decomp_out, active ? 64*253 : 0);
        if (active) {
            CHECK(st.tx_i_retx > 0);
            /* A destructive break resets both dictionaries, preserving
             * the counters. Repeat the known vector in both directions. */
            CHECK_EQ_I(v90m_ec_send_break(e, V90M_BRK_DESTRUCTIVE_EXPEDITED, 0), V90M_OK);
            for (t = 0; t < 500; t++) m5_ms(e, &p, 0);
            CHECK_EQ_I(mnppeer_get_ln(&p), 1);
            CHECK_EQ_I(mnppeer_write(&p, packed, sizeof packed), sizeof packed);
            CHECK_EQ_I(v90m_ec_write(e, text, sizeof text-1), sizeof text-1);
            for (t = 0; t < 1000; t++) m5_ms(e, &p, 0);
            CHECK_EQ_I(v90m_ec_read(e, buf, sizeof buf), sizeof text-1);
            CHECK(!memcmp(buf, text, sizeof text-1));
            CHECK_EQ_I(mnppeer_read(&p, resp, sizeof resp), sizeof packed);
            CHECK(!memcmp(resp, packed, sizeof packed));
            v90m_ec_get_status(e, &st);
            CHECK_EQ_I(st.comp_out, 2 * sizeof packed);
            CHECK_EQ_I(st.decomp_out, 64*253 + sizeof text-1);
        }
    }
    CHECK_EQ_I(v90m_ec_reset(e, &c), V90M_OK);
    v90m_ec_get_status(e, &st);
    CHECK_EQ_I(st.alg_on, V90M_EC_COMP_NONE); CHECK_EQ_I(st.comp_in, 0); CHECK_EQ_I(st.decomp_out, 0);
    v90m_ec_destroy(e);
}

/* MNP5 permitted and the endpoint linked to a modem (v90m_ec_link_hst,
 * which starts the call afresh), in either order: the ordinary MNP link
 * has class 5. After a reset, which keeps the link, it has not. */
static void m5_linked(int permit_first)
{
    static mnppeer_t p;
    mnp_peer_cfg pc = peer_cfg(3);
    v90m_cfg mc;
    v90m_ec_cfg c;
    v90m_ec_status st;
    v90m_t *m;
    v90m_ec_t *e;
    int err, t, call;
    pc.param9 = 1; pc.n401 = 8;
    v90m_cfg_default(&mc);
    m = v90m_create(&mc, &err);
    v90m_ec_cfg_default(&c, 0);
    c.mnp.enable = 1;
    e = v90m_ec_create(&c, &err);
    CHECK(m != NULL && e != NULL);
    if (permit_first) CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_OK);
    CHECK_EQ_I(v90m_ec_link_hst(e, m), V90M_OK);
    if (!permit_first) CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_OK);
    for (call = 0; call < 2; call++) {
        mnppeer_init(&p, &pc);
        for (t = 0; t < 6000 && v90m_ec_state(e) != V90M_EC_CONNECTED; t++) m5_ms(e, &p, 0);
        v90m_ec_get_status(e, &st);
        CHECK_EQ_I(st.state, V90M_EC_CONNECTED); CHECK_EQ_I(st.protocol, V90M_EC_PROTO_MNP);
        CHECK_EQ_I(st.comp_alg, call ? V90M_EC_COMP_NONE : V90M_EC_COMP_MNP5);
        CHECK_EQ_I(v90m_ec_reset(e, &c), V90M_OK);
    }
    v90m_ec_destroy(e);
    v90m_destroy(m);
}

int main(void)
{
    {
        v90m_ec_cfg c;
        v90m_ec_t *e;
        int err;
        v90m_ec_cfg_default(&c, 0);
        e = v90m_ec_create(&c, &err);
        CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_EINVAL);
        c.mnp.enable = 1; c.comp_policy = V90M_COMP_NEVER;
        CHECK_EQ_I(v90m_ec_reset(e, &c), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_EINVAL);
        c.comp_policy = V90M_COMP_AUTO; c.originator = 1;
        CHECK_EQ_I(v90m_ec_reset(e, &c), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_EINVAL);
        CHECK_EQ_I(v90m_ec_set_mnp_call(NULL, 1), V90M_EINVAL);
        CHECK_EQ_I(v90m_ec_set_mnp_call(e, 3), V90M_EINVAL);
        CHECK_EQ_I(v90m_ec_set_mnp_call(e, V90M_MNP_CALL_AFTER), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp_call(e, V90M_MNP_CALL_OFF), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp5(e, 1), V90M_EINVAL);
        (void)v90m_ec_tx_bit(e);
        CHECK_EQ_I(v90m_ec_set_mnp_call(e, V90M_MNP_CALL_AFTER), V90M_ESTATE);
        c.detect = 0;
        CHECK_EQ_I(v90m_ec_reset(e, &c), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp_call(e, V90M_MNP_CALL_DIRECT), V90M_ESTATE);
        c.detect = 1; c.originator = 0;
        CHECK_EQ_I(v90m_ec_reset(e, &c), V90M_OK);
        CHECK_EQ_I(v90m_ec_set_mnp_call(e, V90M_MNP_CALL_DIRECT), V90M_EINVAL);
        v90m_ec_destroy(e);
    }
    m5_call(2, 1, 1, 0);
    m5_call(3, 0x1d, 1, 0);
    m5_call(3, 1, 0, 0);
    m5_call(3, 0, 1, 0);
    m5_call(3, 0x1c, 1, 0);
    m5_call(3, 1, 1, 1);
    m5_linked(0);
    m5_linked(1);
    mnp_call("v32bis_mode3", CALLER_V32, 3, DATA_FAST, 0);
    mnp_call("v32bis_mode2", CALLER_V32, 2, DATA_FAST, 0);
    mnp_call("v22bis_mode3", CALLER_V22, 3, DATA_FAST, 0);
    mnp_call("v22bis_mode2", CALLER_V22, 2, DATA_FAST, 0);
    mnp_call("v21_mode2", CALLER_V21, 2, DATA_V21, 0);
    mnp_call("v32bis_rates", CALLER_V32, 3, DATA_FAST, 1);
    mnp_off(CALLER_V32, 3);
    mnp_off(CALLER_V32, 2);
    mnp_off(CALLER_V22, 3);
    mnp_off(CALLER_V22, 2);
    T_REPORT("test_mnp_call");
}
