/* HST calling (0.9.0, #66) end to end through the public API: our calling
 * modem against our answering modem, each with an MNP endpoint linked
 * before the first sample and reset at V90M_EV_CONNECTED, the rates passed
 * on at CONNECTED and RATES, the line's stops on DATA_STOPPED /
 * DATA_MOVING, ticked every ms (docs/error-control.md's host), on a 2-wire
 * line (sim/v32line: mu-law, 6 dB, echoes 15 dB down, noise -60 dBm0).
 *
 *   xid_call      the caller offers V.22 and HST, the answerer V.22, HST and
 *                 V90M_OPT_HST_XID: V.8, V.22bis at 2400, the XID with both
 *                 sets, our DM, HST. The caller's events CONNECTED (V.22bis
 *                 2400/2400), DATA_MOVING, DATA_STOPPED (the commit), RATES
 *                 (HST 450/9600), DATA_MOVING; the answerer's RATES HST
 *                 9600/450; the caller's HST info {XID, theirs 0x07/0x7C/0x06,
 *                 ours 0x07/0x7C/0x06, DM}; 16 KiB to the caller and 2 KiB
 *                 from it, intact; v90m_get_diag's selection HST
 *   xid_reversal  4 KiB written by the caller at once: its endpoint asks for
 *                 the forward channel; a reversal on both ends, the data
 *                 intact both ways
 *   xid_clear     our cleardown from the caller (release, tx_busy 0,
 *                 v90m_cleardown): CLEARDOWN_OURS here, CLEARDOWN_FAR there
 *   no_xid        the answerer without V90M_OPT_HST_XID: no set in its
 *                 response, our SABME: LAPM at V.22bis to the end, data
 *   unlinked      the caller's endpoint not linked: no set in our XID, LAPM
 *   ask_at_rev    holding back, the pump's 0x3R asked while our endpoint's
 *                 0x14 is out (0 to 450 ms after it): never sent after the
 *                 switch its LNA brings (hstringD-D5)
 *   cfg           calling with V90M_MOD_HST and no V90M_MOD_V22: ENOTSUP;
 *                 an originator's endpoint with MNP links to a calling
 *                 modem (not to an answering one, nor without MNP); after
 *                 CONNECTED it is too late (ESTATE)
 * Linked with the development archive alone (the modem's state for the
 * reversal count and the phase). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "v90modem_priv.h"
#include "test.h"
#include "v32line.h"
#include "suphst.h"

static void bound(const char *what, int ok)
{
    printf("  %s: %s\n", what, ok ? "pass" : "FAIL");
    CHECK(ok);
}
static uint8_t prbs(uint32_t seed, long i)
{
    uint32_t x = seed * 0x9E3779B9u ^ (uint32_t)i * 0x85EBCA6Bu;
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return (uint8_t)x;
}
/* the data: prbs, or (xid_comp) text that compresses, with 0x00 and the
 * other values V.42 bis escapes in transparent mode now and then */
static int text_data;
static uint8_t dat(uint32_t seed, long i)
{
    static const char t[] = "HST over MNP with V.42 bis, the Courier's way; line ";
    long k = i + (long)(seed % 13u);
    if (!text_data) return prbs(seed, i);
    if (k % 61 == 60) return prbs(seed, i);
    return (uint8_t)t[k % (long)(sizeof t - 1)];
}

/* ===================== an end: the modem, its endpoint, its host ===================== */
#define NEV 64
typedef struct {
    v90m_t *m; v90m_ec_t *ec; v90m_ec_cfg ecfg;
    int nev, ev[NEV], ev_tx[NEV], ev_rx[NEV], ev_mod[NEV], ev_snr[NEV];   /* ev_snr: the receiver's own SNR at a DECISION */
    int end;
    long w, to_send, r, bad;
    uint32_t seed_out, seed_in;
} end_t;
static end_t C, A;                       /* the caller, the answerer */
static long now_ms;

static int end_get(void *u) { return v90m_ec_tx_bit(((end_t *)u)->ec); }
static void end_put(void *u, int b) { v90m_ec_rx_bit(((end_t *)u)->ec, b); }
static void end_event(void *u, v90m_event ev)
{
    end_t *e = u;
    v90m_state st;
    v90m_get_state(e->m, &st);
    if (ev == V90M_EV_NEGOTIATION) return;
    if (e->nev < NEV) {
        e->ev[e->nev] = ev; e->ev_tx[e->nev] = st.tx_bps; e->ev_rx[e->nev] = st.rx_bps;
        e->ev_mod[e->nev] = st.modulation; e->ev_snr[e->nev] = -2;
        if (ev == V90M_EV_DECISION) {
            /* the pump's receiver's own, as the record's (-1: none now, V90M_NA) */
            int v = e == &C ? orig_snr_db10(v90m__orig(e->m)) : answer_snr_db10(v90m__answer(e->m));
            e->ev_snr[e->nev] = v >= 0 ? v : V90M_NA;
        }
        e->nev++;
    }
    switch (ev) {
    case V90M_EV_CONNECTED:
        CHECK_EQ_I(v90m_ec_reset(e->ec, &e->ecfg), V90M_OK);
        /* fall through */
    case V90M_EV_RATES:
        CHECK_EQ_I(v90m_ec_set_rates(e->ec, st.tx_bps, st.rx_bps), V90M_OK);
        break;
    case V90M_EV_DATA_STOPPED: v90m_ec_line_stopped(e->ec); break;
    case V90M_EV_DATA_MOVING: v90m_ec_line_restored(e->ec); break;
    case V90M_EV_ENDED: e->end = st.end; break;
    default: break;
    }
}

static unsigned a_opts;                  /* the answerer's .options (0 but in adapt_lift) */
/* xid_comp: our answerer as the Courier answered on the bench ([REC]
 * 2026-12-09): no V.44, V.42 bis at 2048 / 32, its response keeping that
 * set beside the HST set (v42lapm_t.hst_comp, kept on every ms: LAPM's
 * starts clear it) */
static int a_courier_comp;
static void end_open(end_t *e, v90m_role role, unsigned mods, unsigned opts, int link)
{
    v90m_cfg mc; int err;
    if (e->m) v90m_destroy(e->m);
    if (e->ec) v90m_ec_destroy(e->ec);
    memset(e, 0, sizeof *e);
    v90m_ec_cfg_default(&e->ecfg, role == V90M_ROLE_ORIGINATE);
    e->ecfg.mnp.enable = 1;
    if (role == V90M_ROLE_ANSWER && a_courier_comp) {
        e->ecfg.lapm.v44_tx = e->ecfg.lapm.v44_rx = 0;
        e->ecfg.lapm.v42bis_p1 = 2048; e->ecfg.lapm.v42bis_p2 = 32;
    }
    e->ec = v90m_ec_create(&e->ecfg, &err);
    CHECK(e->ec != NULL);
    v90m_cfg_default(&mc);
    mc.role = role; mc.modulations = mods; mc.options = opts;
    mc.getbit = end_get; mc.putbit = end_put; mc.on_event = end_event; mc.user = e;
    e->m = v90m_create(&mc, &err);
    CHECK(e->m != NULL);
    if (link) CHECK_EQ_I(v90m_ec_link_hst(e->ec, e->m), V90M_OK);
}

static void end_ms(end_t *e)
{
    uint8_t buf[64];
    size_t n, i;
    if (e == &A && a_courier_comp) v90m__ec(e->ec)->l.lapm.hst_comp = 1;
    v90m_ec_tick(e->ec, 1);
    while (e->w < e->to_send && v90m_ec_state(e->ec) == V90M_EC_CONNECTED) {
        uint8_t b = dat(e->seed_out, e->w);
        if (v90m_ec_write(e->ec, &b, 1) != 1) break;
        e->w++;
    }
    while ((n = v90m_ec_read(e->ec, buf, sizeof buf)) > 0)
        for (i = 0; i < n; i++, e->r++) if (buf[i] != dat(e->seed_in, e->r)) e->bad++;
}

/* ===================== the line ===================== */
static v32line_t L;
static long proc_err;

static double peer(void *u, double rx)
{
    int16_t x, y = 0;
    double v = rx < -32768 ? -32768 : rx > 32767 ? 32767 : rx;
    (void)u;
    x = (int16_t)(v < 0 ? v - 0.5 : v + 0.5);
    if (v90m_process_linear(A.m, &x, &y, 1) != V90M_OK) proc_err++;
    return y;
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

static int16_t c_rx;
/* our caller's power in HST data (opts_wiring) */
static double pw_c; static long n_c;
static int c_hst_data(void)
{
    const orig_t *o = v90m__orig(C.m);
    return o->phase == ORIG_HST && o->connected && o->e.hst.h.xs == HST_XS_NONE && !o->e.hst.retraining;
}
/* our caller on HST's slow channel: the longest it owes an LA for an LT
 * it has taken (ms), and the most information in one of its LTs
 * (MNP_HST_BACK_N401; hstcall2-we-call-*, #66) */
static long owe_ms, owe_max; static int slow_lt_max; static uint8_t slow_vs; static int slow_seen;
static void slow_watch(void)
{
    const v42ec_t *ce = v90m__ec(C.ec);
    const mnp_t *mm = &ce->l.mnp;
    if (ce->protocol != V42EC_PROTO_MNP || mm->state != MNP_S_CONNECTED || !mm->hst || mm->tx_bps <= 0
        || mm->tx_bps >= mm->rx_bps) { owe_ms = 0; slow_seen = 0; return; }
    owe_ms = mm->rx_unacked > 0 ? owe_ms + 1 : 0;
    if (owe_ms > owe_max) owe_max = owe_ms;
    if (slow_seen && mm->vs != slow_vs) {
        int n = mm->slot_len[(uint8_t)(mm->vs - 1) % MNP_MAX_K];
        if (n > slow_lt_max) slow_lt_max = n;
    }
    slow_vs = mm->vs; slow_seen = 1;
}

static void run_ms(long ms_max, int (*done)(void))
{
    while (now_ms < ms_max) {
        int k;
        for (k = 0; k < 8; k++) {
            int16_t tx = 0;
            if (v90m_process_linear(C.m, &c_rx, &tx, 1) != V90M_OK) proc_err++;
            c_rx = (int16_t)v32line_tick(&L, tx, peer, NULL);
            if (C.m && c_hst_data()) { pw_c += (double)tx * tx; n_c++; }
        }
        now_ms++;
        end_ms(&C);
        end_ms(&A);
        if (C.ec) slow_watch();
        if (done && done()) break;
    }
}

static unsigned C_MODS = V90M_MOD_V22 | V90M_MOD_HST;
static unsigned c_opts;                  /* the caller's .options (0 but in opts_wiring, adapt_lift) */
static unsigned A_MODS = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V32BIS | V90M_MOD_V34 | V90M_MOD_HST | V90M_OPT_HST_XID;

static void call(unsigned a_mods, int c_link, long to_cal, long from_cal, uint32_t seed)
{
    end_open(&C, V90M_ROLE_ORIGINATE, C_MODS, c_opts, c_link);
    end_open(&A, V90M_ROLE_ANSWER, a_mods, a_opts, 1);
    C.to_send = from_cal; C.seed_out = seed * 2u + 1u; C.seed_in = seed * 2u;
    A.to_send = to_cal; A.seed_out = C.seed_in; A.seed_in = C.seed_out;
    line_init(seed);
    now_ms = 0; c_rx = 0; proc_err = 0;
    owe_ms = owe_max = 0; slow_lt_max = 0; slow_seen = 0;
}
static int data_done(void) { return (C.r >= A.to_send && A.r >= C.to_send) || C.end || A.end; }

static int index_of(const end_t *e, int ev, int from) { int i; for (i = from; i < e->nev; i++) if (e->ev[i] == ev) return i; return -1; }
static int count_of(const end_t *e, int ev) { int i, n = 0; for (i = 0; i < e->nev; i++) n += e->ev[i] == ev; return n; }

/* ===================== the cases ===================== */
static void xid_call(void)
{
    v90m_hst_info hi;
    v90m_diag d;
    v90m_stats sc, sa;
    int c, m0, s, r, mv, ar;
    call(A_MODS, 1, 16384, 2048, 7u);
    run_ms(60000, data_done);
    c = index_of(&C, V90M_EV_CONNECTED, 0);
    m0 = index_of(&C, V90M_EV_DATA_MOVING, c + 1);
    s = index_of(&C, V90M_EV_DATA_STOPPED, c + 1);
    r = index_of(&C, V90M_EV_RATES, c + 1);
    mv = r >= 0 ? index_of(&C, V90M_EV_DATA_MOVING, r + 1) : -1;
    ar = index_of(&A, V90M_EV_RATES, 0);
    printf("xid_call at %ld ms: caller CONNECTED %d at %d/%d, RATES %d at %d/%d (indexes %d %d %d %d %d); answerer RATES %d at %d/%d\n",
           now_ms, c >= 0 ? C.ev_mod[c] : -1, c >= 0 ? C.ev_tx[c] : -1, c >= 0 ? C.ev_rx[c] : -1,
           r >= 0 ? C.ev_mod[r] : -1, r >= 0 ? C.ev_tx[r] : -1, r >= 0 ? C.ev_rx[r] : -1, c, m0, s, r, mv,
           ar >= 0 ? A.ev_mod[ar] : -1, ar >= 0 ? A.ev_tx[ar] : -1, ar >= 0 ? A.ev_rx[ar] : -1);
    bound("caller: CONNECTED V.22bis 2400/2400, DATA_MOVING, DATA_STOPPED, RATES HST 450/9600, DATA_MOVING",
          c == 0 && m0 == 1 && s == 2 && r == 3 && mv == 4 && C.ev_mod[0] == (int)V90M_CONN_V22BIS
          && C.ev_tx[0] == 2400 && C.ev_rx[0] == 2400 && C.ev_mod[3] == (int)V90M_CONN_HST
          && C.ev_tx[3] == 450 && C.ev_rx[3] == 9600);
    bound("answerer: RATES HST 9600/450", ar >= 0 && A.ev_mod[ar] == (int)V90M_CONN_HST && A.ev_tx[ar] == 9600 && A.ev_rx[ar] == 450);
    CHECK_EQ_I(v90m_ec_get_hst_info(C.ec, &hi), V90M_OK);
    printf("xid_call: caller's HST info via %d, theirs %#x/%#x/%#x, ours %#x/%#x/%#x, by %d\n",
           hi.via, hi.their_flags, hi.their_rates, hi.their_f1, hi.our_flags, hi.our_rates, hi.our_f1, hi.trigger);
    bound("caller's HST info: via XID, theirs 0x07/0x7C/0x06, ours 0x07/0x7C/0x06, by DM",
          hi.via == V90M_HST_VIA_XID && hi.their_flags == 0x07 && hi.their_rates == 0x7C && hi.their_f1 == 0x06
          && hi.our_flags == 0x07 && hi.our_rates == 0x7C && hi.our_f1 == 0x06 && hi.trigger == V90M_HST_BY_DM);
    printf("xid_call: %ld octets to the caller, %ld from it, %ld wrong; ends %d %d; process errors %ld\n",
           C.r, A.r, C.bad + A.bad, C.end, A.end, proc_err);
    bound("16 KiB to the caller, 2 KiB from it, intact, no end", C.r >= 16384 && A.r >= 2048 && C.bad == 0 && A.bad == 0
          && C.end == V90M_END_NONE && A.end == V90M_END_NONE && proc_err == 0);
    v90m_get_stats(C.m, &sc); v90m_get_stats(A.m, &sa);
    v90m_get_diag(C.m, &d);
    printf("xid_call: caller stats %d %d/%d, retrains %d; answerer %d %d/%d; caller's diag phase %d, selection %d\n",
           sc.modulation, sc.tx_bps, sc.rx_bps, sc.retrains, sa.modulation, sa.tx_bps, sa.rx_bps, d.phase, d.selected);
    {
        v90m_ec_status ec, ea;
        v90m_ec_get_status(C.ec, &ec); v90m_ec_get_status(A.ec, &ea);
        printf("xid_call: frames bad, the caller's %lu, the answerer's %lu\n", ec.rx_frames_bad, ea.rx_frames_bad);
        bound("the switch counts no bad frame at either end", ec.rx_frames_bad == 0 && ea.rx_frames_bad == 0);
    }
    printf("xid_call: holding back, an LA owed %ld ms at most; our longest LT %d octets of information\n", owe_max, slow_lt_max);
    bound("holding back: every LT taken acknowledged before our next LT (owed under 1.2 s), ours 57 octets at most",
          owe_max > 0 && owe_max < 1200 && slow_lt_max > 0 && slow_lt_max <= 57);
    bound("stats: HST both ends; the caller's diag selects HST in data",
          sc.modulation == V90M_CONN_HST && sa.modulation == V90M_CONN_HST && d.selected == V90M_CONN_HST && d.phase == V90M_PHASE_DATA);
}

static int rev_done(void) { return (C.r >= A.to_send && A.r >= C.to_send && v90m__orig(C.m)->e.hst.h.reversals > 0) || C.end || A.end; }
static void xid_reversal(void)
{
    v90m_stats sc, sa;
    call(A_MODS, 1, 2048, 4096, 9u);
    run_ms(60000, rev_done);
    v90m_get_stats(C.m, &sc); v90m_get_stats(A.m, &sa);
    printf("xid_reversal at %ld ms: reversals %u (caller), %u (answerer); %ld octets to the caller, %ld from it, %ld wrong; ends %d %d\n",
           now_ms, sc.reversals, sa.reversals, C.r, A.r, C.bad + A.bad, C.end, A.end);
    bound("a reversal on both ends; 4 KiB from the caller, 2 KiB to it, intact",
          sc.reversals >= 1 && sa.reversals >= 1 && A.r >= 4096 && C.r >= 2048 && C.bad == 0 && A.bad == 0
          && C.end == V90M_END_NONE && A.end == V90M_END_NONE);
}

static int ended(void) { return C.end && A.end; }
static void xid_clear(void)
{
    long t;
    call(A_MODS, 1, 1024, 1024, 11u);
    run_ms(60000, data_done);
    run_ms(now_ms + 2000, NULL);
    v90m_ec_release(C.ec);
    for (t = now_ms + 2000; now_ms < t && v90m_ec_tx_busy(C.ec); ) run_ms(now_ms + 1, NULL);
    CHECK_EQ_I(v90m_cleardown(C.m), V90M_OK);
    run_ms(now_ms + 5000, ended);
    printf("xid_clear: ends caller %d, answerer %d at %ld ms\n", C.end, A.end, now_ms);
    bound("CLEARDOWN_OURS here, CLEARDOWN_FAR there", C.end == V90M_END_CLEARDOWN_OURS && A.end == V90M_END_CLEARDOWN_FAR);
}

static void lapm_only(const char *what, unsigned a_mods, int c_link)
{
    v90m_ec_status es;
    v90m_stats sc;
    call(a_mods, c_link, 4096, 4096, 13u);
    run_ms(40000, data_done);
    v90m_ec_get_status(C.ec, &es);
    v90m_get_stats(C.m, &sc);
    printf("%s: modulation %d, %d/%d; protocol %d, hst %d; DATA_STOPPED %d; octets each way %ld, %ld; %ld wrong\n",
           what, sc.modulation, sc.tx_bps, sc.rx_bps, es.protocol, es.hst, count_of(&C, V90M_EV_DATA_STOPPED),
           C.r, A.r, C.bad + A.bad);
    bound("V.22bis at 2400 to the end, LAPM, no HST, data intact",
          sc.modulation == V90M_CONN_V22BIS && sc.tx_bps == 2400 && es.protocol == V90M_EC_PROTO_LAPM && !es.hst
          && count_of(&C, V90M_EV_DATA_STOPPED) == 0 && C.r >= 4096 && A.r >= 4096 && C.bad == 0 && A.bad == 0);
}

static void cfg_checks(void)
{
    v90m_cfg c;
    v90m_t *m, *a;
    v90m_ec_cfg ec;
    v90m_ec_t *eo, *en, *ea;
    int err;
    v90m_cfg_default(&c); c.role = V90M_ROLE_ORIGINATE; c.modulations = V90M_MOD_V34 | V90M_MOD_HST;
    CHECK(v90m_create(&c, &err) == NULL); CHECK_EQ_I(err, V90M_ENOTSUP);
    c.modulations = V90M_MOD_V22 | V90M_MOD_HST;
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    v90m_cfg_default(&c); c.modulations |= V90M_MOD_HST;
    a = v90m_create(&c, &err);
    CHECK(a != NULL);
    v90m_ec_cfg_default(&ec, 1);
    en = v90m_ec_create(&ec, &err);                     /* MNP off */
    ec.mnp.enable = 1;
    eo = v90m_ec_create(&ec, &err);
    v90m_ec_cfg_default(&ec, 0); ec.mnp.enable = 1;
    ea = v90m_ec_create(&ec, &err);
    CHECK(m && a && en && eo && ea);
    if (!m || !a || !en || !eo || !ea) return;
    CHECK_EQ_I(v90m_ec_link_hst(en, m), V90M_EINVAL);   /* an originator without MNP */
    CHECK_EQ_I(v90m_ec_link_hst(eo, a), V90M_EINVAL);   /* an answering modem */
    CHECK_EQ_I(v90m_ec_link_hst(ea, m), V90M_EINVAL);   /* an answerer's endpoint */
    CHECK_EQ_I(v90m_ec_link_hst(eo, m), V90M_OK);
    CHECK_EQ_I(v90m_ec_link_hst(eo, m), V90M_OK);       /* again: nothing decided */
    v90m_ec_destroy(en); v90m_ec_destroy(eo); v90m_ec_destroy(ea);
    v90m_destroy(m); v90m_destroy(a);
    /* after the caller's CONNECTED: too late */
    call(A_MODS, 0, 0, 0, 5u);
    run_ms(30000, NULL);
    {
        v90m_state st;
        v90m_get_state(C.m, &st);
        CHECK(st.connected);
        CHECK_EQ_I(v90m_ec_link_hst(C.ec, C.m), V90M_ESTATE);
    }
    printf("cfg: ENOTSUP without V.22, the links by role and MNP, ESTATE once connected\n");
}

/* opts_wiring: the answerer's HST options on our caller (orig_cfg.hst_opts):
 * the ADAPT rules' set (hst_t.ad) as the answerer's ad_rules gives it, the
 * forward ceiling's code (16800 with FWD_FULL, else HST_FWD_MAX_CODE), and
 * our HST at the configured level with FULL_LEVEL, half its RMS without */
static double wiring_run(unsigned opts, int *ad, int *cap)
{
    const orig_t *o;
    c_opts = opts;
    call(A_MODS, 1, 1024, 512, 17u);
    pw_c = 0; n_c = 0;
    run_ms(60000, data_done);
    o = v90m__orig(C.m);
    *ad = o->e.hst.h.ad; *cap = o->e.hst.h.link.cap_fwd_code;
    c_opts = 0;
    return n_c ? sqrt(pw_c / n_c) : 0;
}
static void opts_wiring(void)
{
    int ad0, cap0, adf, capf, ada, capa, adaf, capaf, adal, capal, adl, capl, ok;
    double r0 = wiring_run(0, &ad0, &cap0);
    double rl = wiring_run(V90M_OPT_HST_FULL_LEVEL, &adl, &capl);
    (void)wiring_run(V90M_OPT_HST_FWD_FULL, &adf, &capf);
    (void)wiring_run(V90M_OPT_HST_ADAPT, &ada, &capa);
    (void)wiring_run(V90M_OPT_HST_ADAPT | V90M_OPT_HST_FWD_FULL, &adaf, &capaf);
    (void)wiring_run(V90M_OPT_HST_ADAPT | V90M_OPT_HST_FULL_LEVEL, &adal, &capal);
    printf("opts_wiring: ad (none, FULL_LEVEL, FWD_FULL, ADAPT, +FWD_FULL, +FULL_LEVEL) %d %d %d %d %d %d; forward ceiling"
           " codes %d %d %d %d %d %d; our HST RMS %.0f, with FULL_LEVEL %.0f (ratio %.3f); %ld octets wrong\n",
           ad0, adl, adf, ada, adaf, adal, cap0, capl, capf, capa, capaf, capal, r0, rl, rl > 0 ? r0 / rl : 0, C.bad + A.bad);
    ok = ad0 == 0 && adl == 0 && adf == 0 && ada == (HST_AD_CAP | HST_AD_LVL) && adaf == HST_AD_LVL && adal == HST_AD_CAP;
    bound("ADAPT's rules: both; the ceiling's not with FWD_FULL, the level's not with FULL_LEVEL; none without ADAPT", ok);
    bound("the forward ceiling: 16800 with FWD_FULL, else HST_FWD_MAX_CODE", capf == 7 && capaf == 7 && cap0 == HST_FWD_MAX_CODE
          && capa == HST_FWD_MAX_CODE && capl == HST_FWD_MAX_CODE && capal == HST_FWD_MAX_CODE);
    bound("our HST at half its RMS without FULL_LEVEL (6 dB under), within 3 %", rl > 0 && fabs(r0 / rl - 0.5) < 0.015);
}

/* adapt_lift: V90M_OPT_HST_ADAPT and V90M_OPT_DECISION_EVENTS on our caller,
 * which writes 64 KiB: it asks for the forward channel and holds it at
 * 9600; 30 s of its LTs with none sent again lift its ceiling to 14400 (a
 * decision of ours: hst_cap, rate_up, cause rate_up, 14400, with a
 * V90M_EV_DECISION), as the answerer's courier_lift. Our answerer, holding
 * back, asks for more each HST_UP_MS (15 s): each ask is held at our
 * ceiling, no change, and the window goes on through it (#66: before, each
 * began it afresh and the ceiling never lifted). HST is not measured
 * (sup_measured): no shadow decision; every record, either end, carries
 * the HST receiver's own SNR at its event, V90M_NA when it has none (#66:
 * before, the V.22bis one from before the switch), the time in data mode
 * (the lift's past 30 s), the means, margin, fit, best and level V90M_NA.
 * The data both ways intact */
static int rec_check(end_t *e, v90m_t *m, int *k, int *nrec, int *nshadow, int *na, int *snr_ok, v90m_decision *d)
{
    if (v90m_get_decision(m, d, sizeof *d) <= 0) return 0;
    (*nrec)++;
    if (d->shadow) { (*nshadow)++; return 1; }
    if (d->avg_db10 != V90M_NA || d->margin_db10 != V90M_NA || d->fit_bps != V90M_NA || d->best_db10 != V90M_NA
        || d->level_db10 != V90M_NA) *na = 0;
    while (*k < e->nev && e->ev[*k] != V90M_EV_DECISION) (*k)++;
    if (*k >= e->nev || d->snr_db10 != e->ev_snr[*k]) *snr_ok = 0;
    (*k)++;
    return 1;
}
static void adapt_lift(void)
{
    v90m_decision d;
    long fwd_ms = -1, lift_ms = -1, lift_rec_ms = -1;
    int nrec = 0, nshadow = 0, na = 1, snr_ok = 1, to = -1, nev = 0, i, kc = 0;
    int arec = 0, ashadow = 0, ana = 1, asnr_ok = 1, ka = 0, lift_snr = -1;
    c_opts = V90M_OPT_HST_ADAPT | V90M_OPT_DECISION_EVENTS;
    a_opts = V90M_OPT_DECISION_EVENTS;
    call(A_MODS, 1, 1024, 65536, 19u);
    c_opts = 0; a_opts = 0;
    while (now_ms < 120000 && !(C.end || A.end) && (lift_ms < 0 || !data_done())) {
        const orig_t *o;
        run_ms(now_ms + 1, NULL);
        o = v90m__orig(C.m);
        if (fwd_ms < 0 && o->phase == ORIG_HST && o->e.hst.h.link.role == HST_ROLE_FWD) fwd_ms = now_ms;
        while (rec_check(&C, C.m, &kc, &nrec, &nshadow, &na, &snr_ok, &d))
            if (!d.shadow && d.rule == V90M_RULE_HST_CAP && d.action == V90M_ACT_RATE_UP
                && d.cause == V90M_CAUSE_RATE_UP && lift_ms < 0) {
                lift_ms = now_ms; to = d.rx_bps_to; lift_rec_ms = (long)d.ms; lift_snr = d.snr_db10;
            }
        while (rec_check(&A, A.m, &ka, &arec, &ashadow, &ana, &asnr_ok, &d)) ;
    }
    for (i = 0; i < C.nev; i++) nev += C.ev[i] == V90M_EV_DECISION;
    printf("adapt_lift: our caller holding forward from %ld ms; the lift at %ld ms (%ld ms on), to %d, its record at %ld ms"
           " of data, snr %d; %d records, %d shadow, %d DECISION events; the answerer's %d records, %d shadow;"
           " %ld octets to the caller, %ld from it, %ld wrong; ends %d %d\n",
           fwd_ms, lift_ms, lift_ms - fwd_ms, to, lift_rec_ms, lift_snr, nrec, nshadow, nev, arec, ashadow,
           C.r, A.r, C.bad + A.bad, C.end, A.end);
    bound("holding forward, asked for more each 15 s, 30 s of LTs none sent again: the ceiling lifted (hst_cap, rate_up, 14400)",
          fwd_ms >= 0 && lift_ms - fwd_ms >= 30000 && lift_ms - fwd_ms < 40000 && to == 14400);
    bound("each record a V90M_EV_DECISION; HST not measured: no shadow decision, the means V90M_NA",
          nrec >= 1 && nev == nrec && nshadow == 0 && na && arec >= 1 && ashadow == 0 && ana);
    bound("each record's snr the HST receiver's at its event, either end; the lift's time in data past 30 s",
          snr_ok && asnr_ok && lift_snr >= 0 && lift_rec_ms >= 30000 && lift_rec_ms <= lift_ms);
    bound("the data both ways intact, no end", C.r >= 1024 && A.r >= 65536 && C.bad == 0 && A.bad == 0
          && C.end == V90M_END_NONE && A.end == V90M_END_NONE);
}

/* xid_comp (the bench's we-call-1, [REC] 2026-12-09): an answerer whose
 * response takes HST and agrees V.42 bis both ways at 2048 / 32, as the
 * Courier's did. Our caller takes the agreement and runs V.42 bis over
 * MNP-HST, as that answerer does: 16 KiB of text each way (reversals
 * among it) arrive intact, each end's encoder and decoder on at 2048 / 32
 * and each side's text compressed (fewer octets out than characters in).
 * Before #66's fix the caller ran none: what came compressed reached its
 * host as codewords */
static void xid_comp(void)
{
    v90m_ec_status cs, as;
    int ok_c, ok_a;
    a_courier_comp = 1; text_data = 1;
    call(A_MODS, 1, 16384, 16384, 29u);
    run_ms(120000, data_done);
    run_ms(now_ms + 500, NULL);
    v90m_ec_get_status(C.ec, &cs); v90m_ec_get_status(A.ec, &as);
    a_courier_comp = 0; text_data = 0;
    printf("xid_comp: caller protocol %d hst %d, V.42 bis %d (tx %d rx %d, %d/%d, on %d/%d), %lu chars -> %lu octets,"
           " %lu octets -> %lu chars; answerer V.42 bis %d (%d/%d), %lu -> %lu, %lu -> %lu; %ld octets to the caller,"
           " %ld from it, %ld wrong; reversals %d; ends %d %d\n",
           cs.protocol, cs.hst, cs.comp_alg == V90M_EC_COMP_V42BIS, cs.comp_tx, cs.comp_rx, cs.comp_n2, cs.comp_n7,
           cs.enc_on, cs.dec_on, cs.comp_in, cs.comp_out, cs.decomp_in, cs.decomp_out,
           as.comp_alg == V90M_EC_COMP_V42BIS, as.comp_n2, as.comp_n7, as.comp_in, as.comp_out, as.decomp_in, as.decomp_out,
           C.r, A.r, C.bad + A.bad, (int)v90m__orig(C.m)->e.hst.h.reversals, C.end, A.end);
    ok_c = cs.protocol == V90M_EC_PROTO_MNP && cs.hst && cs.comp_alg == V90M_EC_COMP_V42BIS && cs.comp_tx && cs.comp_rx
           && cs.comp_n2 == 2048 && cs.comp_n7 == 32 && cs.enc_on && cs.dec_on;
    ok_a = as.comp_alg == V90M_EC_COMP_V42BIS && as.comp_tx && as.comp_rx && as.enc_on && as.dec_on;
    bound("V.42 bis agreed beside HST: on both ends over MNP, 2048 / 32 both ways", ok_c && ok_a);
    bound("each way compressed: fewer octets than characters", cs.comp_in == 16384 && cs.comp_out < cs.comp_in
          && cs.decomp_out == 16384 && cs.decomp_in < cs.decomp_out && as.comp_in == 16384 && as.decomp_out == 16384);
    bound("16 KiB each way intact, no end", C.r == 16384 && A.r == 16384 && C.bad == 0 && A.bad == 0
          && C.end == V90M_END_NONE && A.end == V90M_END_NONE);
}

/* far_clear: the answerer clears down (release, tx_busy 0, v90m_cleardown):
 * CLEARDOWN_OURS there, CLEARDOWN_FAR on our caller */
static void far_clear(void)
{
    long t;
    call(A_MODS, 1, 1024, 1024, 23u);
    run_ms(60000, data_done);
    run_ms(now_ms + 2000, NULL);
    v90m_ec_release(A.ec);
    for (t = now_ms + 2000; now_ms < t && v90m_ec_tx_busy(A.ec); ) run_ms(now_ms + 1, NULL);
    CHECK_EQ_I(v90m_cleardown(A.m), V90M_OK);
    run_ms(now_ms + 5000, ended);
    printf("far_clear: ends caller %d, answerer %d at %ld ms\n", C.end, A.end, now_ms);
    bound("CLEARDOWN_FAR on our caller, CLEARDOWN_OURS there", C.end == V90M_END_CLEARDOWN_FAR && A.end == V90M_END_CLEARDOWN_OURS);
}

/* ask_at_rev (#66, hstringD-D5): holding back, our endpoint's 0x14 (its
 * reversal policy: 60 KiB written by the caller) and the pump's 0x3R asked
 * while that 0x14 is out, at D ms after the endpoint takes it. The roles
 * change at its LNA and the pump drops the ask (to_fwd's rc_clear): the
 * endpoint must not take it on the way. On the bench it did, in the 8 bits
 * of the switch's rx_abort (every received bit polls the link), and sent
 * it holding forward and again once back at 9600: the Courier switched to
 * 14400 by marks with our receiver not armed, lost until our 0x24. The
 * pump's upshift window is made to end at D (up_t at its length, every ms
 * of it good): its own ask, rate_back's, at a time the test chooses */
static void ask_at_rev(void)
{
    static const int D[] = { 0, 50, 150, 300, 450 };
    int k, stale = 0, asked = 0, switched = 0;
    for (k = 0; k < (int)(sizeof D / sizeof D[0]); k++) {
        long t14 = -1, t3 = -1, tfwd = -1;
        int fired = 0, ask = 0, last = -1;
        call(A_MODS, 1, 2048, 60000, 9u);
        while (now_ms < 40000 && !C.end && !A.end) {
            const mnp_t *mm;
            hst_t *h;
            run_ms(now_ms + 1, NULL);
            if (v90m__orig(C.m)->phase != ORIG_HST) continue;
            mm = &v90m__ec(C.ec)->l.mnp;
            h = &v90m__orig(C.m)->e.hst.h;
            if (mm->ln_code != last) {
                if (mm->ln_code == 0x14 && t14 < 0) t14 = now_ms;
                if (t14 >= 0 && (mm->ln_code >> 4) == 3 && t3 < 0) t3 = now_ms;
                last = mm->ln_code;
            }
            if (t14 >= 0 && tfwd < 0 && h->link.role == HST_ROLE_FWD) tfwd = now_ms;
            if (fired == 1 && tfwd < 0 && h->rc == HST_RC_ASK && (h->rc_order >> 4) == 3) { ask = 1; fired = 2; }
            if (t14 >= 0 && !fired && tfwd < 0 && now_ms >= t14 + D[k]) {
                fired = 1;
                h->since_down = SUPHST_MS(HST_UP_MS);
                h->up_t = SUPHST_MS(HST_UP_MS) - 1;
                h->up_all = h->up_good = 1000;
            }
            if (tfwd >= 0 && now_ms > tfwd + 6000) break;
        }
        printf("ask_at_rev %3d ms: our 0x14 at %ld ms, the pump's 0x3R asked %s, holding forward at %ld ms; "
               "an 0x3R of ours %s\n", D[k], t14, ask ? "before the switch" : "not", tfwd,
               t3 < 0 ? "never" : t3 >= tfwd ? "taken after the switch (stale)" : "taken before it");
        asked += ask;
        switched += t14 >= 0 && tfwd >= 0;
        stale += t3 >= 0;
    }
    bound("our 0x14 granted and the pump's 0x3R asked while it was out, at each time",
          asked == (int)(sizeof D / sizeof D[0]) && switched == asked);
    bound("no 0x3R of ours after it, at each time (the switch drops it)", stale == 0);
}

int main(void)
{
    printf("HST calling through the V.42 XID, our caller against our answerer\n");
    xid_call();
    xid_reversal();
    xid_clear();
    xid_comp();
    far_clear();
    opts_wiring();
    adapt_lift();
    ask_at_rev();
    lapm_only("no_xid", A_MODS & ~V90M_OPT_HST_XID, 1);
    lapm_only("unlinked", A_MODS, 0);
    cfg_checks();
    v90m_destroy(C.m); v90m_ec_destroy(C.ec);
    v90m_destroy(A.m); v90m_ec_destroy(A.ec);
    T_REPORT("orig_hst");
}
