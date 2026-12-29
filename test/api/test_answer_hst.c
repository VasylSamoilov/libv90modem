/* The HST answering branch through the public API (spec "The answering
 * sequence"; modem/ans_hst.c): ANS_HST_WAIT after ANSam, ANS_HST to data,
 * the post-agreement retrain, the start-up end codes. Our end is the
 * library's answering modem with an MNP endpoint linked before the first
 * sample and reset at V90M_EV_CONNECTED, as docs/error-control.md tells a
 * host to (decision 18); it ticks the endpoint every ms from the first
 * sample on. The caller is sim/hstcall (written from the facts, not from
 * the pump) on sim/v32line (G.711 mu-law at our side, 6 dB loss, a mild
 * loop, 25 ms, our hybrid's echo 15 dB down, -60 dBm0 of noise).
 *
 *   rates       codes 2..6 offered by the caller (its mask up to the code)
 *               x back 450 and 300 (the LR at 450): CONNECTED as HST with
 *               tx_bps 9600 (the opening rate) and rx_bps 450; the
 *               post-agreement retrain stops data (DATA_STOPPED, then
 *               DATA_MOVING) and ends at the best agreed rate (RATES when
 *               it differs from 9600); rx_bps 300 once the caller's back
 *               channel moved (back 300); then 16 KiB each way through MNP
 *               (TEST_SHORT: 4 KiB forward, 1 KiB back), every octet
 *               checked; retrains 1, reversals 0. And a caller that starts
 *               its back channel at 300 (preflight F11): rx_bps 300 at
 *               CONNECTED
 *   hst96       the 1986 HST (rates 0x10, back 300): 9600 / 300; then
 *               v90m_retrain (holding forward: the short training at 9600,
 *               DATA_STOPPED and DATA_MOVING, retrains 2), and more data
 *   plain_mnp   the caller's LR without 0xC0: plain MNP over HST, data at
 *               the opening rate, no retrain
 *   unlinked    HST offered but no endpoint linked: no ANS_HST_WAIT; the
 *               caller hears exactly what it hears with HST not offered
 *               (our transmit hash over 8 s)
 *   max_down    max_down_bps 12000: our 0xC0 rates 0x3C, data at 12000
 *   max_down_low  max_down_bps 4000 and 4799, under HST's lowest rate: HST
 *               not offered although linked; the caller hears exactly what
 *               it hears with HST off (our transmit hash over 8 s; the
 *               final review's I3)
 *   max_down_4800  max_down_bps exactly 4800, HST's lowest rate: HST still
 *               offered (our 0xC0 rates 0x04), the call opens at 9600 and
 *               the retrain after the LRs takes it to 4800 (the final
 *               re-review)
 *   lr_in_training  the caller's LR (lr_delay_ms 430 and 1000) begins while
 *               our opening training goes out and after it (asserted from
 *               the timestamps of its first bit): sent once (no resend), MNP up
 *   no_lr       the caller never sends an LR: the endpoint ends NO_EC at
 *               our training's end + 5 s (+-10 ms); a host that clears
 *               down then gets V90M_END_CLEARDOWN_OURS; one that does not,
 *               V90M_END_HST_FAILED 15 s after ANS_HST began
 *   lost_fwd    the caller's carriers stop in data: V90M_END_LOST 5 s on
 *               (plus our carrier detect's release)
 *   legacy_unchanged  HST offered and linked against V.8 callers (V.90,
 *               V.34: the library's calling modem), a V.32bis caller that
 *               answers ANSam with AA (sim/v32call) and callers without
 *               V.8 (V.22bis: sim/callpeer; V.21 and Bell 103: plain FSK
 *               callers built here): the same modulation, rates and data as
 *               with HST not offered; the V.8 and AA callers sample for
 *               sample the same, the last three connected at most HST_W_MS
 *               later
 *   alaw        an A-law line (sim/v32line alaw), codes 6 / 450: data
 *   block_size  one 14400 / 450 call with v90m_process_* blocks of 1, 160
 *               and 4000 samples: the same transmitted samples (FNV-1a),
 *               the same events, the same endpoint status at the end. The
 *               line takes our samples 4000 samples late in all three, and
 *               the host here ticks the endpoint by bit time from its
 *               putbit (a fractional-ms accumulator), writes in its getbit
 *               and reads in its putbit (preflight F5: the claim is
 *               "identical for a host that ticks by bit time")
 *   rev_caller  (Task 21) the caller's backlog once our data is in: its
 *               0x1R, our LNA; HST_REV_HOLD_MS (100 ms) after it drained, and 20 symbols of
 *               ones from the frame's end (Task 23), our forward carrier
 *               stops; our back transmitter, at the agreed speed, starts
 *               once the caller's training is heard;
 *               the caller trains forward at the rate in force, the long
 *               training; RATES with tx and rx exchanged, data never
 *               stopped, reversals 1, retrains and renegotiations as
 *               before; the data both ways intact
 *   rev_ours    then our backlog, holding the back channel 2 s: our 0x16;
 *               at the caller's LNA our back transmitter stops, 200 ms, our
 *               short training, which the caller's receiver starts from its
 *               kept equaliser; reversals 2
 *   rev_back300 the same with the back channel at 300
 *   rev_many    both ends always behind: 20 reversals within 120 s (TEST_SHORT
 *               6), both ends counting the same; the caller's trainings
 *               long the first time, short after; then no more data, all
 *               delivered intact
 *   rev_lost    the caller takes no notice of our LNA: within 3 s of the
 *               switch we hold the forward channel again, a retrain and not
 *               a reversal (reversals 2: that switch and the caller's
 *               later one; the caller's 1; retrains 2); the call goes on
 *   rev_ours_la rev_ours against a caller that sends an LA first after each
 *               switch, as our endpoint does: the same 2 reversals (the
 *               other cases' caller does not: nothing says a Courier does)
 *   rc_late_switch  (white box, the final review's m1) rc_late planted
 *               while we hold the back channel: 0 after our reversal to
 *               the forward channel
 *   rev_stale_3r  (the BinModem profile only) the caller's 0x1R, then
 *               its 0x35 once it holds forward, never carried out, and
 *               no 0x2R honoured (BinModem's turnaround): no LN of ours,
 *               the call on at 14400, one retrain more, the data intact
 *   snr         holding the back channel, v90m_stats.snr_db10 is the
 *               forward receiver's, within 1 dB of the line's SNR
 * Rate changes (Task 22b; spec "Rate changes"):
 *   up          holding forward, the caller's 0x34: our switch by marks
 *               14400 -> 9600, no retrain; then its reversal: holding back
 *               at 9600 on a good line, our 0x35 10 s after the receiver
 *               came into data, then 0x36 10 s after that switch was in,
 *               each carried out by the caller's marks and followed by our
 *               receiver without a retrain (RATES rx 12000, 14400)
 *   down        holding back at 14400, frame errors (a received bit turned
 *               over every 1999): 10, then 11 s of none, no LN (the window
 *               opened by the first closed); then 15 within 10 s: our 0x25,
 *               the caller's short training, a retrain (DATA_STOPPED,
 *               DATA_MOVING, retrains 2); our next LN 0x36 no sooner than
 *               10 s after the downshift
 *   retrain_by_2R  holding forward, the caller's 0x25: our short training
 *               at 12000 once our LNA has gone, a retrain, RATES tx 12000;
 *               MNP's T401 held through it (the endpoint stopped, T401 where
 *               it stood or stopped by an LA, no expiry)
 *   max_up      max_up_bps 9600: the caller's 0x16 granted, then our 0x24
 *               once its training is in, its training at 9600; its 0x36: an
 *               LNA, a count (violations), our 0x24 again; never above 9600
 *   recovery    the caller carries 0x3R out by a training and listens for
 *               one (hstcall retrain_3r, BinModem's way) where we switch by
 *               marks: nothing acknowledged, its back channel alive; 2 x
 *               T401 on (within 1 s more) our short training at 12000, a
 *               retrain, the data moving again
 *   fallback    (Task 16's) holding back at 12000, white noise at our input
 *               to 15 dB SNR, where trainings at 12000 and 9600 fail: in
 *               data at 7200 within 30 s, holding back, at most 8 retrains,
 *               none and no LN in the last 15 s; the data intact
 * Retrain, watchdogs, cleardown and end codes (Task 23; spec "Retrain,
 * watchdogs, cleardown and end codes"):
 *   retrain_back  holding the back channel at 14400, v90m_retrain: our 0x26
 *               at once, the caller's short training at 14400, a retrain
 *               (DATA_STOPPED, DATA_MOVING, retrains 2); V90M_ESTATE while
 *               it is pending (holding forward: hst96)
 *   back_silent holding the back channel, the caller gone: our 0x26 1 s on,
 *               the forward channel taken back 5 s on, V90M_END_LOST 5 s
 *               later (ANS_ERR_HST_CARRIER); the caller gone at our switch to
 *               the back channel: taken back 3 s on, LOST 5 s later; the
 *               first with a reorder tone or -40 dBm0 of noise on the line
 *               after the caller went (audit 2 HST-B1): the same; never
 *               more than 12 s connected without a far signal (holding
 *               forward: lost_fwd, 5 s)
 *   retrain_failed  holding back at 9600, the one rate agreed, the line at
 *               3 dB SNR: the caller's training 3 times for our 0x24, then
 *               V90M_END_RETRAIN_FAILED (ANS_ERR_RETRAINS) within 15 s
 *   far_ld      the caller's LD 255: V90M_END_CLEARDOWN_FAR when its
 *               carrier goes (holding forward, 300 ms; holding back, 100 ms)
 *               or 2 s after our endpoint had the LD (its carrier held 5 s);
 *               no error
 *   ours        v90m_ec_release, v90m_ec_tx_busy 0 within 1 s, then
 *               v90m_cleardown: V90M_END_CLEARDOWN_OURS within 200 ms (the
 *               LD's tail), our transmit silent after, the caller has LD
 *               255; holding forward and holding back
 *   unlock_loop the Task 22b review's M2: holding back at 12000, the lock
 *               lost every 4 s (10 dB SNR for 0.8 s), each retrain holding
 *               data over 2 s: 3 retrains, then one rate lower (0x24); at
 *               9600, the lowest agreed, 3 more and V90M_END_RETRAIN_FAILED
 *   retrain_untaken  (the final review's m2) holding back, our 0x1R never
 *               acknowledged (hstcall drop_ln), then v90m_retrain: the
 *               0x26 the endpoint cannot take counts as a failed retrain
 *               HST_RC_UNTAKEN_MS on; V90M_END_RETRAIN_FAILED within 50 s,
 *               no 0x2R sent
 *   rev_ours_pending  (audit 2 HST-B2) our 0x1R out, then v90m_retrain
 *               before its LNA: the LNA wins, the switch at once (not the
 *               5 s watchdog's take-back), reversals 2 at both ends
 *   retrain_ignored  retrain_back against a caller that acknowledges our
 *               0x2R and never trains: 3 failed retrains at each agreed
 *               rate, 14400 down to 4800, then V90M_END_RETRAIN_FAILED
 *   levels      -9 to -33 dBm0 in 6 dB steps (both ways, the line without
 *               loss), +-100 ppm, 25 dB SNR, 60 s each (TEST_SHORT 10 s)
 *               with reversals (both ends behind) and the caller's 0x3R and
 *               0x2R every 8 s while it holds back: every octet delivered,
 *               intact; at least 2 reversals and 2 rate changes
 * V.8 off and V.8 with nothing in common (0.9.0):
 *   no_v8       V90M_OPT_NO_V8: our tone is plain ANS (sim/anstone reads ANS,
 *               ANSam without the option); V.32bis (AA), V.22bis and HST callers
 *               connect as with V.8 (same modulation, rates, data); a V.8
 *               caller's CM gets no JM and we listen for its back channel
 *   v8_nocommon a V.8 caller whose CM (V.34) shares nothing with an HST-only
 *               answerer: V.8 completes, then it connects as HST (HST's back
 *               channel listened for); no back channel, a CM of another call
 *               function, V.22 / V.21 offered without HST, HST not linked,
 *               V.34 / V.90 offered and a CM of V.22 only: V90M_END_NO_COMMON
 *   courier_take  (43) the Courier's 0x35 an upshift by marks, no switch; the
 *               LNA to its 0x36 taken for a reversal, its training at 9600
 *               with no 0x1R: we follow it to the back channel (HST_TAKE_MS)
 *   courier_take_ln  (44) as 43, its LN 0x14 after our LNA to its 0x36 and
 *               its training inside the hold of the reversal we grant: we
 *               switch on its training, no retrain
 *   rev_quiet   (46) the caller misses our LNA and takes the forward channel
 *               on a quiet line: our back channel waits for its training
 *   rev_splice  (47) the caller's LNA run on after the LT it cuts: taken
 *   rc_lna_hold (48) the caller's 0x24 with a 40 ms decoder: our LNA has
 *               HST_REV_DRAIN_MS of ones before our training
 *   retrain_no_lna (49) our 0x26 carried out with no LNA: its training
 *               acknowledges it, our LN not sent again
 *   retrain_no_lna_rev (56) then our 0x1R, at the caller's V(RA) (kept on
 *               a 0x2R/0x3R): granted
 *   courier_cap (57) courier without V90M_OPT_HST_FWD_FULL: our forward
 *               channel at 9600 throughout, its at 14400
 *   rev_ping    (58) a ping every 2.5 s from the caller, our reply when it
 *               is in: round trips under 3 s, few reversals
 *   far_above_told (63) our ceiling 9600, the caller's 0x25: our own 0x24,
 *               then our training at 9600, its receiver with us
 *   far_above_insists (64) the same, the caller blind to a 0x2R: its second
 *               0x25 carried out at 12000
 *   far_above_turn (66) far_above_told, then the caller's turn and our 0x1R:
 *               taken, at the next N(SA)
 *   turn_from_data (65) our 0x1R 2 s after the caller's data began, not
 *               after the switch
 *   flag_after_ones  (45) our switch to the forward channel, 12 times at as
 *               many points of the back channel's frames: every LA we build
 *               from there on reaches the caller (a flag of its own after
 *               the training's ones)
 * The no_lr and lost_fwd cases also check v90m_get_diag's error
 * (ANS_ERR_HST_LINK, ANS_ERR_HST_CARRIER).
 *
 * Built with -DHST_PROFILE_BM (make check-hst-bm) the caller trains as
 * BinModem (V.17's long train) and, with no case named, only `rates`,
 * `rev_caller`, `rev_stale_3r` (33), `retrain_ignored`, `up` and `recovery` run: the switch then HST_REV_HOLD_MS plus V.17's
 * turn-off after the LNA drained; a 0x3R carried out by a training both
 * ways (HST_3R_TRAINS: data stops for each); recovery from the caller's
 * receiver dropping out of data.
 *
 * V90M_END_HST_FAILED and v90m_stats.reversals are pinned. The output (the golden file) holds exact integers
 * and pass / fail lines; times only with HST_VERBOSE. Each case seeds its
 * own data. Linked with the development archive alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "v90modem_priv.h"
#include "test.h"
#include "hst.h"
#include "suphst.h"
#include "pcmenc.h"
#include "statuscheck.h"
#include "v90_pcm.h"
#include "v21.h"
#include "v14.h"
#include "async.h"
#include "tonedet.h"
#include "hstcall.h"
#include "v32line.h"
#include "v32call.h"
#include "callpeer.h"
#include "v8call.h"
#include "anstone.h"

#define FS 8000
#define PI 3.14159265358979323846

static int verbose;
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
/* the data: octet i of a stream seeded by seed (a hash, so any octet can be checked alone) */
static uint8_t prbs(uint32_t seed, long i)
{
    uint32_t x = seed * 0x9E3779B9u ^ (uint32_t)i * 0x85EBCA6Bu;
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return (uint8_t)x;
}

#ifdef TEST_SHORT
#define DATA_FWD 4096L
#define DATA_BACK 1024L
#else
#define DATA_FWD 16384L
#define DATA_BACK 16384L
#endif

/* ===================== our end ===================== */
#define NEV 256
typedef struct {
    v90m_t *m; v90m_ec_t *ec; v90m_ec_cfg ecfg;
    int linked;
    int raw;                     /* 1: no endpoint on the bits (legacy callers): PRBS out, a hash in */
    int bittime;                 /* the endpoint ticked by bit time from putbit, data in the callbacks */
    int clear_on_noec;           /* clear down when the endpoint ends with NO_EC */
    int alaw;
    int rx_bps;
    uint32_t bacc;               /* bit time not yet ticked, 1/900 ms */
    int nev, ev[NEV], ev_tx[NEV], ev_rx[NEV];
    long ev_ms[NEV];
    long get_ms;                 /* the last ms getbit was called in */
    long conn_ms, end_ms, wait_ms, hst_ms, v22_ms, trained_ms, noec_ms;
    int end, conn_tx, conn_rx, conn_mod;
    /* data, through the endpoint */
    long w, to_send, r, bad;
    uint32_t seed_out, seed_in;
    /* raw bits */
    uint32_t rawtx, rawh; long rawn;
    /* a bit of what we receive turned over every flip_every bits (0: none) */
    long flip_every, flip_n;
} our_t;
static our_t O;
static long now_ms;
static hstcall_t HC;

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
static int our_get(void *u)
{
    our_t *o = u;
    o->get_ms = now_ms;
    if (o->raw) { o->rawtx = o->rawtx * 1103515245u + 12345u; return (int)(o->rawtx >> 30) & 1; }
    if (o->bittime) our_write(o);
    return v90m_ec_tx_bit(o->ec);
}
static void our_put(void *u, int b)
{
    our_t *o = u;
    if (o->raw) { o->rawh = (o->rawh ^ (uint32_t)(b & 1)) * 16777619u; o->rawn++; return; }
    if (o->flip_every > 0 && ++o->flip_n >= o->flip_every) { o->flip_n = 0; b ^= 1; }
    v90m_ec_rx_bit(o->ec, b);
    if (o->bittime) {
        unsigned ms;
        our_read(o);
        o->bacc += o->rx_bps == 300 ? 3000u : 2000u;      /* 1000/300 and 1000/450 ms, in 1/900 */
        ms = o->bacc / 900u; o->bacc %= 900u;
        if (ms) v90m_ec_tick(o->ec, ms);
    }
}
static void our_event(void *u, v90m_event ev)
{
    our_t *o = u;
    v90m_state st;
    v90m_get_state(o->m, &st);
    if (o->nev < NEV) { o->ev[o->nev] = ev; o->ev_tx[o->nev] = st.tx_bps; o->ev_rx[o->nev] = st.rx_bps; o->ev_ms[o->nev] = now_ms; o->nev++; }
    switch (ev) {
    case V90M_EV_CONNECTED:
        o->conn_ms = now_ms; o->conn_tx = st.tx_bps; o->conn_rx = st.rx_bps; o->conn_mod = st.modulation;
        if (!o->raw) CHECK_EQ_I(v90m_ec_reset(o->ec, &o->ecfg), V90M_OK);
        /* fall through */
    case V90M_EV_RATES:
        o->rx_bps = st.rx_bps;
        if (!o->raw) CHECK_EQ_I(v90m_ec_set_rates(o->ec, st.tx_bps, st.rx_bps), V90M_OK);
        break;
    case V90M_EV_DATA_STOPPED: if (!o->raw) v90m_ec_line_stopped(o->ec); break;
    case V90M_EV_DATA_MOVING: if (!o->raw) v90m_ec_line_restored(o->ec); break;
    case V90M_EV_ENDED: o->end_ms = now_ms; o->end = st.end; break;
    case V90M_EV_NEGOTIATION: break;                    /* not asked for here */
    case V90M_EV_DECISION: break;                       /* (0.9.0) read by no one here */
    }
}

typedef struct { unsigned mods; int link, raw, bittime, alaw, max_down, max_up, level, r16800; unsigned opts; } our_cfg;
static void our_init(our_t *o, const our_cfg *c)
{
    v90m_cfg mc; int err;
    if (o->m) v90m_destroy(o->m);
    if (o->ec) v90m_ec_destroy(o->ec);
    memset(o, 0, sizeof *o);
    o->linked = c->link; o->raw = c->raw; o->bittime = c->bittime; o->alaw = c->alaw;
    o->conn_ms = o->end_ms = o->wait_ms = o->hst_ms = o->v22_ms = o->trained_ms = o->noec_ms = -1;
    o->rx_bps = 450;
    v90m_ec_cfg_default(&o->ecfg, 0);
    o->ecfg.mnp.enable = 1;
    o->ec = v90m_ec_create(&o->ecfg, &err);
    CHECK(o->ec != NULL);
    v90m_cfg_default(&mc);
    mc.role = V90M_ROLE_ANSWER; mc.modulations = c->mods; mc.options = c->opts; mc.alaw = c->alaw; mc.max_down_bps = c->max_down; mc.max_up_bps = c->max_up;
    if (c->level) mc.tx_level = c->level;
    mc.getbit = our_get; mc.putbit = our_put; mc.on_event = our_event; mc.user = o;
    o->m = v90m_create(&mc, &err);
    CHECK(o->m != NULL);
    if (c->r16800 && (c->mods & V90M_MOD_HST)) CHECK_EQ_I(v90m_set_hst_16800(o->m, 1), V90M_OK);
    if (c->link) CHECK_EQ_I(v90m_ec_link_hst(o->ec, o->m), V90M_OK);
}

static answer_t *ans(void) { return v90m__answer(O.m); }
/* v90m_get_diag's error: why the call ended (v90m_err_name) */
static int diag_err(void) { v90m_diag d; v90m_get_diag(O.m, &d); return d.error; }

/* the reversals as the test sees them, a ms at a time (Task 21): ours, each
 * switch of the role, with what went before it (the holder's HST_REV_HOLD_MS after
 * its LNA drained, the requester's LNA) and what our transmitters do at it;
 * the caller's forward trainings; whether its receiver started our
 * training from its kept equaliser */
#define NREV 64
typedef struct {
    int n;                       /* our role switches */
    long pre[NREV], sw[NREV];    /* ms: HST_REV_GRANT or HST_REV_GAP entered; the role switched */
    int to[NREV];                /* HST_ROLE_* switched to */
    int ftx_off[NREV], btx_on[NREV], btx_bps[NREV];   /* at the switch */
    long btx_at[NREV]; int btx_hc[NREV];              /* to back: our back transmitter's start, and
                                                         whether the caller was training forward then */
    long ones_ms[NREV];          /* to back: ms from the host's last forward bit to the switch (ones) */
    long tr[NREV]; int tr_len[NREV];   /* to forward: our training's start (ms), its S3 */
    int took_back[NREV];         /* to forward without a request: the 3 s bound */
    int last_rev, last_role; long pre_cur;
    int nhc; int hc_len[NREV], hc_code[NREV], hc_last;   /* the caller's forward trainings */
    int warm_n, warm_ok, hc_frx_last;                    /* its receiver on our later trainings */
} rv_t;
static rv_t RV;
static void rc_init(void);
static void rv_init(void) { memset(&RV, 0, sizeof RV); RV.last_role = HST_ROLE_FWD; rc_init(); }
static void rv_watch(void)
{
    answer_t *a = ans();
    hst_t *h;
    if (a->phase != ANS_HST) return;
    h = &a->u.hst;
    if (h->rev != RV.last_rev) {
        if (h->rev == HST_REV_GRANT || h->rev == HST_REV_GAP) RV.pre_cur = now_ms;
        if (h->rev == HST_REV_TRAIN && RV.n > 0) { RV.tr[RV.n - 1] = now_ms; RV.tr_len[RV.n - 1] = h->ftx.len[2]; }
        RV.last_rev = h->rev;
    }
    if (RV.n > 0 && h->link.role == HST_ROLE_BACK && RV.btx_at[RV.n - 1] < 0 && h->btx.mode != HST_BTX_SILENT) {
        RV.btx_at[RV.n - 1] = now_ms; RV.btx_hc[RV.n - 1] = HC.role == HC_ROLE_FWD;
    }
    if (h->link.role != RV.last_role && RV.n < NREV) {
        int k = RV.n++;
        RV.sw[k] = now_ms; RV.pre[k] = RV.pre_cur; RV.to[k] = h->link.role;
        RV.ftx_off[k] = hst_ftx_seg(&h->ftx) == HST_SEG_OFF;
        RV.btx_on[k] = h->btx.mode != HST_BTX_SILENT; RV.btx_bps[k] = h->btx.bps;
        RV.btx_at[k] = RV.btx_on[k] ? now_ms : -1; RV.btx_hc[k] = HC.role == HC_ROLE_FWD;
        RV.took_back[k] = h->link.role == HST_ROLE_FWD && h->rev != HST_REV_GAP;
        RV.tr[k] = -1;
        RV.ones_ms[k] = now_ms - O.get_ms;
        RV.pre_cur = -1;
        RV.last_role = h->link.role;
        if (verbose) printf("  (%ld ms: to %s, after %ld; the caller's backlog %ld, we wrote %ld)\n", now_ms,
                            h->link.role == HST_ROLE_FWD ? "forward" : "back", RV.pre[k], hstcall_backlog(&HC), O.w);
    }
    /* the caller */
    if (HC.reversals != RV.hc_last) {
        if (HC.role == HC_ROLE_FWD && RV.nhc < NREV) { RV.hc_len[RV.nhc] = HC.ftx.lens[2]; RV.hc_code[RV.nhc] = HC.ftx.code; RV.nhc++; }
        RV.hc_last = HC.reversals;
    }
    if (HC.frx.state == HC_FRX_TRAIN && RV.hc_frx_last != HC_FRX_TRAIN && h->rev == HST_REV_TRAIN) {
        RV.warm_n++;
        RV.warm_ok += HC.frx.warm;
    }
    RV.hc_frx_last = HC.frx.state;
}

/* the host, once a ms (not with bittime): the endpoint's clock, the data,
 * and the cleardown after NO_EC; and what the test watches */
static void our_ms(our_t *o)
{
    answer_t *a = ans();
    if (o->wait_ms < 0 && a->phase == ANS_HST_WAIT) o->wait_ms = now_ms;
    if (o->hst_ms < 0 && a->phase == ANS_HST) o->hst_ms = now_ms;
    if (o->v22_ms < 0 && a->phase == ANS_V22) o->v22_ms = now_ms;
    if (o->trained_ms < 0 && a->phase == ANS_HST && a->u.hst.link.trained) o->trained_ms = now_ms;
    if (now_ms % 1000 == 0) getters_same(O.m, "HST, once a second");       /* API-I1 (plan F14) */
    if (o->raw) return;
    if (!o->bittime) {
        v90m_ec_tick(o->ec, 1);
        our_write(o);
        our_read(o);
    }
    if (o->noec_ms < 0 && v90m_ec_state(o->ec) == V90M_EC_DISCONNECTED) {
        v90m_ec_status st;
        v90m_ec_get_status(o->ec, &st);
        if (st.reason == V90M_EC_R_NO_EC) {
            o->noec_ms = now_ms;
            if (o->clear_on_noec) CHECK_EQ_I(v90m_cleardown(o->m), V90M_OK);
        }
    }
}

/* ===================== the callers ===================== */
/* The profile this program is built for (-DHST_PROFILE_BM: make
 * check-hst-bm runs `rates` and `rev_caller`): the caller trains as
 * BinModem does, V.17's long train, when we do; the S3 the trainings show
 * (hstcall's lens[2], our len[2]: V.17's 64-symbol bridge then); and the
 * switch after our granting LNA: HST_REV_HOLD_MS, then from the cut 20 symbols of
 * ones (8.3 ms; Task 23, the Task 21 review's M3: the far decoder gives
 * the last frame's end), or under the profile V.17's 32 (13.3 ms) */
#if HST_LONG_V17
#define EXP_S3_LONG  HST_BM_BRIDGE
#define EXP_S3_SHORT HST_BM_BRIDGE
#define EXP_OURS(code) HST_BM_BRIDGE /* our own trainings' */
#define EXP_SW_LO    (HST_REV_HOLD_MS + 13)
#define EXP_SW_HI    (HST_REV_HOLD_MS + 16)
#define EXP_ONES_LO  13              /* ms of ones (no host bit) before the switch */
#define EXP_ONES_HI  15
#else
#define EXP_S3_LONG  HST_S3_LONG
#define EXP_S3_SHORT HST_S3_SHORT
#define EXP_OURS(code) HST_CR_TRN(code)
#define EXP_SW_LO    (HST_REV_HOLD_MS + 8)
#define EXP_SW_HI    (HST_REV_HOLD_MS + 11)
#define EXP_ONES_LO  7               /* 8.3 ms on a grid of 1 ms at both ends */
#define EXP_ONES_HI  10
#endif
/* how a 0x3R is carried out: by marks, or (HST_3R_TRAINS, the BinModem
 * profile) by a training */
#define R3_HOW (HST_3R_TRAINS ? "by training" : "by marks")
static void hc_defaults(hstcall_cfg *c)
{
    hstcall_defaults(c);
    c->bm_training = HST_LONG_V17; c->short_ab = !HST_LONG_V17;
}

enum { K_HST, K_ORIG, K_AA, K_V22, K_V21, K_B103 };

/* A V.21 caller without V.8 (V.25 5, V.21 7 a)): its mark, 980 Hz, once the
 * answer tone has been gone 100 ms, then ours (1650 Hz) before data; and a
 * Bell 103 caller: its mark, 1270 Hz, once something has been in its
 * receive band for 150 ms. Start-stop through a V.14 terminal each. */
typedef struct {
    int bell;
    tonedet_t ans; v21mod_t mod; v21demod_t dem; arx_t uart; v14_t dte;
    long n, tone_last; int fbit, cd, on, carrier; int64_t thr;
} fsk_t;
#define ANS_2100 ((uint32_t)(((uint64_t)2100 << 32) / 8000))
static void fsk_init(fsk_t *v, int bell)
{
    memset(v, 0, sizeof *v);
    v->bell = bell;
    tonedet_init(&v->ans, ANS_2100);
    if (bell) {
        v21mod_init(&v->mod, BELL103_O_MARK, BELL103_O_SPACE, 8000, 300, 4243);
        v21demod_init(&v->dem, BELL103_A_MARK, BELL103_A_SPACE, 8000, 300);
    } else {
        v21mod_init(&v->mod, V21L_MARK, V21L_SPACE, 8000, 300, 4243);
        v21demod_init(&v->dem, V21H_MARK, V21H_SPACE, 8000, 300);
    }
    arx_init(&v->uart, 8000, 300);
    v14_init(&v->dte);
    v->thr = v21demod_energy_of(&v->dem, 1200); v->fbit = 1; v->tone_last = -1;
}
static int16_t fsk_tick(fsk_t *v, int16_t rx)
{
    int level, heard, c, i, done;
    int16_t out;
    v->n++;
    level = v21demod_tick(&v->dem, rx);
    heard = v->dem.energy >= v->thr;
    if (!v->on) {
        if (v->bell) { v->cd = heard ? v->cd + 1 : 0; if (v->cd > 150 * 8) v->on = 1; }
        else {
            if (tonedet_tick(&v->ans, rx)) v->tone_last = v->n;
            if (v->tone_last >= 0 && v->n - v->tone_last >= 100 * 8) v->on = 1;
        }
        if (!v->on) return 0;
        v->cd = 0;
    }
    v->cd = heard ? v->cd + 1 : 0;
    if (v->cd > 150 * 8) v->carrier = 1;
    if (v->carrier) {
        c = arx_tick(&v->uart, heard ? level : 1);
        if (c >= 0) {
            v14_putbit(&v->dte, 0);
            for (i = 0; i < 8; i++) v14_putbit(&v->dte, (c >> i) & 1);
            v14_putbit(&v->dte, 1);
        }
    }
    out = v21mod_tick(&v->mod, v->fbit, &done);
    if (done) v->fbit = v->carrier ? (v14_getbit(&v->dte) & 1) : 1;
    return out;
}

typedef struct {
    int kind;
    /* K_HST */
    long w, to_send, r, bad; uint32_t seed_out, seed_in;
    int after_fwd;               /* writes only once it has read all we send (a reversal's trigger) */
    long back_at, lr_start, lr_end, drop_at;
    /* K_ORIG */
    v90m_t *o; int16_t ox;
    /* K_AA */
    v32call_t vc;
    /* K_V22 */
    callpeer_t cp;
    /* K_V21, K_B103 */
    fsk_t f; int sent;
    /* K_HST after V.8 (v8_hst): the V.8 caller first, the HST caller from the end of V.8 */
    int v8_on, v8_done, v8_only; v8call_t v8; long tone_n;
    /* raw bits, every kind but K_HST and the FSK callers */
    uint32_t rawtx, rawh; long rawn;
    int up;                      /* connected, by its own account */
} cal_t;
static cal_t C;
static v32line_t L;

/* the HST caller that speaks V.8 first, as a USR Courier does (it sends CM in
 * HST mode too, ATB1): a V.8 calling modem with the CM of C.v8 until V.8 is
 * over (CJ, 75 ms), then the HST caller at once: its tone detector has been
 * given a 2100 Hz tone all along, in place of the line, and the line (quiet:
 * the answerer is in ANS_HST_WAIT) ends it. Nothing is known of a Courier
 * past its CJ: this is the caller as the issue describes it */
static int16_t v8hst_tick(cal_t *c, int16_t x)
{
    int16_t y = 0;
    if (!c->v8_done) {
        (void)hstcall_tick(&HC, sat16(4000.0 * sin(2 * PI * 2100.0 * (double)c->tone_n++ / FS)));
        if (v8call_tick(&c->v8, x, &y) == V8C_DONE) c->v8_done = 1;
        return y;
    }
    return c->v8_only ? 0 : hstcall_tick(&HC, x);
}

static int cal_get(void *u) { cal_t *c = u; c->rawtx = c->rawtx * 22695477u + 1u; return (int)(c->rawtx >> 30) & 1; }
static void cal_put(void *u, int b) { cal_t *c = u; c->rawh = (c->rawh ^ (uint32_t)(b & 1)) * 16777619u; c->rawn++; }

static double peer(void *u, double rx)
{
    cal_t *c = u;
    int16_t x = sat16(rx), y = 0;
    switch (c->kind) {
    case K_HST: y = c->v8_on ? v8hst_tick(c, x) : hstcall_tick(&HC, x); break;
    case K_ORIG: (void)v90m_process_linear(c->o, &x, &y, 1); break;
    case K_AA: return v32call_tick(&c->vc, rx);
    case K_V22: y = callpeer_tick(&c->cp, x); break;
    default: y = fsk_tick(&c->f, x); break;
    }
    return y;
}

static void line_init(int alaw, uint32_t seed)
{
    static const double loop4[] = { 0.3, 1.0, -0.5, 0.3 };
    v32line_cfg c;
    memset(&c, 0, sizeof c);
    c.mulaw = !alaw; c.alaw = alaw; c.loss_db = 6; c.delay = 200; c.taps = loop4; c.ntaps = 4;
    c.near_db = 15; c.c_near_db = 15; c.far_db = c.c_far_db = 300;
    c.noise_a_dbm0 = -60; c.noise_c_dbm0 = -60; c.seed = seed;
    v32line_init(&L, &c);
}

static void cal_init_hst(const hstcall_cfg *hc, long to_us, long to_hc, uint32_t seed)
{
    memset(&C, 0, sizeof C);
    C.kind = K_HST;
    C.to_send = to_us; C.seed_out = seed * 2u + 1u; C.seed_in = seed * 2u;
    O.to_send = to_hc; O.seed_out = C.seed_in; O.seed_in = C.seed_out;
    C.back_at = C.lr_start = C.lr_end = C.drop_at = -1;
    hstcall_init(&HC, hc);
}

/* the caller's side of a ms: the data, and when its LR left */
static void cal_ms(cal_t *c)
{
    if (c->kind == K_HST) {
        uint8_t buf[64];
        size_t n, i;
        if (c->back_at < 0 && HC.phase == HC_BACK) c->back_at = now_ms;
        if (HC.linked && (!c->after_fwd || c->r >= O.to_send)) {
            while (c->w < c->to_send) {
                uint8_t b = prbs(c->seed_out, c->w);
                if (hstcall_write(&HC, &b, 1) != 1) break;
                c->w++;
            }
        }
        while ((n = hstcall_read(&HC, buf, sizeof buf)) > 0)
            for (i = 0; i < n; i++, c->r++) if (buf[i] != prbs(c->seed_in, c->r)) c->bad++;
        if (c->drop_at < 0 && HC.phase == HC_DROPPED) c->drop_at = now_ms;
    }
}

/* ===================== the line, in blocks ===================== */
#define TXQ 8192
static int16_t txq[TXQ];
static long nsamp;               /* samples so far */
static long proc_err;            /* v90m_process_* calls that did not return V90M_OK */
static uint32_t txhash;
static void (*rx_tap)(int16_t x);      /* sees each sample we receive (the snr case) */
static void (*tx_tap)(int16_t x);      /* sees each sample we send */
/* white noise added at our input (the fallback case): RMS xn_rms, 0 none;
 * and our input's power, summed while xn_meas */
static double xn_rms, xn_pw; static long xn_n; static int xn_meas;
static uint32_t xn_r = 1;
static double xn_uniform(void) { xn_r = xn_r * 1664525u + 1013904223u; return ((xn_r >> 8) + 0.5) / 16777216.0; }
static double xn_gauss(void) { return sqrt(-2 * log(xn_uniform())) * cos(2 * PI * xn_uniform()); }
/* a reorder tone added at our input (back_silent): 480 + 620 Hz, each of
 * peak tone_amp, 0 none */
static double tone_amp;

/* one block of b samples, the line taking our samples d late (d >= b) */
static void block(int b, int d)
{
    static int16_t rx[4000], tx[4000];
    static uint8_t rx8[4000], tx8[4000];
    int i;
    for (i = 0; i < b; i++) {
        long s = nsamp + i;
        int16_t atx = s >= d ? txq[(s - d) & (TXQ - 1)] : 0;
        rx[i] = v32line_tick(&L, atx, peer, &C);
        if (xn_meas) { xn_pw += (double)rx[i] * rx[i]; xn_n++; }
        if (xn_rms > 0) rx[i] = sat16(rx[i] + xn_rms * xn_gauss());
        if (tone_amp > 0) rx[i] = sat16(rx[i] + tone_amp * (sin(2 * PI * 480 * s / 8000.0) + sin(2 * PI * 620 * s / 8000.0)));
        if (rx_tap) rx_tap(rx[i]);
        if (C.kind == K_HST && C.lr_start < 0 && HC.mnp.est_tries > 0) C.lr_start = s;
        if (C.kind == K_HST && C.lr_start >= 0 && C.lr_end < 0 && HC.mnp.line_framing == 0) C.lr_end = s;
        if ((s + 1) % 8 == 0) { now_ms = (s + 1) / 8; cal_ms(&C); }
    }
    if (O.alaw) {
        for (i = 0; i < b; i++) rx8[i] = pcm_encode(1, rx[i]);
        if (v90m_process_g711(O.m, rx8, tx8, (size_t)b) != V90M_OK) proc_err++;
        for (i = 0; i < b; i++) tx[i] = (int16_t)v90_octet_linear(1, tx8[i]);
    } else {
        if (v90m_process_linear(O.m, rx, tx, (size_t)b) != V90M_OK) proc_err++;
    }
    for (i = 0; i < b; i++) { txq[(nsamp + i) & (TXQ - 1)] = tx[i]; txhash = fnv(txhash, &tx[i], sizeof tx[i]); if (tx_tap) tx_tap(tx[i]); }
    nsamp += b;
    now_ms = nsamp / 8;
}

static void rc_watch(void);
static void run_start(void)
{
    xn_rms = 0; xn_meas = 0; xn_pw = 0; xn_n = 0; xn_r = 1; tone_amp = 0;
    memset(txq, 0, sizeof txq);
    nsamp = 0; now_ms = 0; txhash = 2166136261u;
}

/* 1 ms blocks, until done() or ms_max */
static void run_ms(long ms_max, int (*done)(void))
{
    while (now_ms < ms_max) {
        block(8, 8);
        our_ms(&O);
        if (C.kind == K_HST) { rv_watch(); rc_watch(); }
        if (done && done()) break;
    }
}

static int data_done(void)
{
    /* each end has read all the other sends */
    return (C.r >= O.to_send && O.r >= C.to_send) || O.end_ms >= 0;
}
static int ended(void) { return O.end_ms >= 0; }

static int index_of(int ev, int from) { int i; for (i = from; i < O.nev; i++) if (O.ev[i] == ev) return i; return -1; }

/* ===================== rates ===================== */
static void hst_call(const hstcall_cfg *hc, const our_cfg *oc, long to_us, long to_hc, uint32_t seed, long ms_max)
{
    our_init(&O, oc);
    line_init(oc->alaw, seed);
    cal_init_hst(hc, to_us, to_hc, seed);
    rv_init();
    run_start();
    run_ms(ms_max, data_done);
}

static our_cfg hst_ours(void)
{
    our_cfg c;
    memset(&c, 0, sizeof c);
    c.mods = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V32BIS | V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_HST;
    c.link = 1;
    c.opts = V90M_OPT_HST_FWD_FULL;      /* our forward channel at every agreed rate */
    c.r16800 = 1;
    return c;
}

static int rates_mask(int code) { return ((1 << (code + 1)) - 1) & 0xFC; }

/* the checks of a call that reached data at code, back speed back */
static void data_checks(int code, int back, int retrains)
{
    v90m_state st; v90m_stats ss; v90m_ec_status es;
    int i0, i1, i2;
    v90m_get_state(O.m, &st);
    v90m_get_stats(O.m, &ss);
    v90m_ec_get_status(O.ec, &es);
    printf("  connected: HST %d, tx %d rx %d; now tx %d rx %d; retrains %u, reversals %u; MNP hst %d rates 0x%02X back300 %d\n",
           O.conn_mod == V90M_CONN_HST, O.conn_tx, O.conn_rx, st.tx_bps, st.rx_bps, ss.retrains, ss.reversals,
           es.hst, es.hst_rates, es.hst_back300);
    printf("  data: %ld of %ld octets to the caller, %ld of %ld to us, %ld wrong\n", C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
    if (verbose) printf("  (at %ld ms)\n", now_ms);
    if (verbose) {
        int i;
        printf("  (connected at %ld ms, ANS_HST at %ld, trained at %ld; ended %ld; events:", O.conn_ms, O.hst_ms, O.trained_ms, O.end_ms);
        for (i = 0; i < O.nev; i++) printf(" %d@%ld %d/%d", O.ev[i], O.ev_ms[i], O.ev_tx[i], O.ev_rx[i]);
        printf(")\n");
    }
    bound("CONNECTED as HST at the opening rate", O.conn_mod == V90M_CONN_HST && O.conn_tx == 2400 * HST_OPEN_CODE);
    bound("in data at the best agreed rate and the back speed", st.connected && st.moving && st.tx_bps == 2400 * code && st.rx_bps == back);
    i0 = index_of(V90M_EV_CONNECTED, 0);
    i1 = index_of(V90M_EV_DATA_STOPPED, i0 < 0 ? 0 : i0);
    i2 = index_of(V90M_EV_DATA_MOVING, i1 < 0 ? 0 : i1);
    if (retrains) {
        bound("the post-agreement retrain: DATA_STOPPED, then DATA_MOVING", i0 >= 0 && i1 > i0 && i2 > i1);
        if (code != HST_OPEN_CODE) {
            int i, ok = 0;
            for (i = i1; i >= 0 && i < O.nev; i++) if (O.ev[i] == V90M_EV_RATES && O.ev_tx[i] == 2400 * code) ok = 1;
            bound("RATES with the best agreed rate", ok);
        }
    } else {
        bound("no retrain: data never stopped", i0 >= 0 && i1 < 0);
    }
    CHECK_EQ_I(ss.retrains, retrains);
    CHECK_EQ_I(ss.reversals, 0);
    CHECK_EQ_I(st.end, V90M_END_NONE);
    bound("the data both ways, intact", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0);
}

static void rates_one(int code, int back, int start, uint32_t seed)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    hc_defaults(&hc);
    hc.rates = (uint8_t)rates_mask(code); hc.back_bps = back; hc.start_bps = start;
    printf("rates: code %d, back %d, start %d\n", code, back, start ? start : 450);
    hst_call(&hc, &oc, DATA_BACK, DATA_FWD, seed, 1200000L);
    CHECK_EQ_I(O.conn_rx, start ? start : 450);
    data_checks(code, back, 1);
}

/* codes lo..hi, each with the back channel at 450 and at 300; and with
 * start300 the caller that starts its back channel at 300 */
static void rates_part(int lo, int hi, int start300)
{
    int code;
    for (code = lo; code <= hi; code++) {
        rates_one(code, 450, 0, 100u + (uint32_t)code);
        rates_one(code, 300, 0, 200u + (uint32_t)code);
    }
    if (start300) rates_one(6, 300, 300, 300u);
}
/* a caller that offers 16800, our forward ceiling the default 9600: 16800 is
 * not agreed, and the retrain after the LRs is at 14400 */
static void rates_ceiling(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    oc.r16800 = 0;
    hc_defaults(&hc);
    hc.rates = 0xFC;
    printf("rates: 16800 offered, without v90m_set_hst_16800\n");
    hst_call(&hc, &oc, DATA_BACK, DATA_FWD, 107u, 1200000L);
    CHECK_EQ_I(ans()->u.hst.link.agreed_rates, 0x7C); CHECK_EQ_I(ans()->u.hst.link.cap_fwd_code, 6);
    data_checks(6, 450, 1);
}
static void rates(void) { rates_part(2, 7, 1); rates_ceiling(); }

/* ===================== hst96, plain_mnp, max_down, alaw ===================== */
static void hst96(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    hc_defaults(&hc);
    hc.hst96 = 1; hc.back_bps = 300;
    printf("hst96: the 1986 HST, back 300\n");
    hst_call(&hc, &oc, DATA_BACK, DATA_FWD, 401u, 1200000L);
    data_checks(4, 300, 1);
    {
        /* v90m_retrain, holding the forward channel: the short training at
         * the rate in force, data stopped through it; then more data */
        v90m_stats ss;
        int n0 = O.nev, i1, i2;
        CHECK_EQ_I(v90m_retrain(O.m), V90M_OK);
        CHECK_EQ_I(v90m_retrain(O.m), V90M_ESTATE);         /* one at a time */
        O.to_send += 1024; C.to_send += 256;
        run_ms(now_ms + 600000L, data_done);
        v90m_get_stats(O.m, &ss);
        i1 = index_of(V90M_EV_DATA_STOPPED, n0);
        i2 = index_of(V90M_EV_DATA_MOVING, i1 < 0 ? n0 : i1);
        printf("  v90m_retrain: retrains %u; data %ld of %ld to the caller, %ld of %ld to us, %ld wrong\n",
               ss.retrains, C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
        bound("v90m_retrain: DATA_STOPPED, DATA_MOVING, still 9600 / 300", i1 >= n0 && i2 > i1 && O.ev_tx[i2] == 9600 && O.ev_rx[i2] == 300);
        CHECK_EQ_I(ss.retrains, 2);
        bound("then the data both ways, intact", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0);
    }
}

static void plain_mnp(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    hc_defaults(&hc);
    hc.rates = 0; hc.flags = 0;
    printf("plain_mnp: the caller's LR without 0xC0\n");
    hst_call(&hc, &oc, DATA_BACK, DATA_FWD, 402u, 1200000L);
    v90m_ec_get_status(O.ec, &es);
    CHECK_EQ_I(es.protocol, V90M_EC_PROTO_MNP);
    CHECK_EQ_I(es.hst, 0);
    data_checks(HST_OPEN_CODE, 450, 0);
}

static void max_down(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    hc_defaults(&hc);
    oc.max_down = 12000;
    printf("max_down: max_down_bps 12000\n");
    hst_call(&hc, &oc, DATA_BACK, DATA_FWD, 403u, 1200000L);
    v90m_ec_get_status(O.ec, &es);
    CHECK_EQ_I(ans()->u.hst.link.offer_rates, 0x3C);
    CHECK_EQ_I(es.hst_rates, 0x3C);
    CHECK_EQ_I(HC.mnp.hst_rates, 0x3C);
    data_checks(5, 450, 1);
}

static void alaw(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    hc_defaults(&hc);
    oc.alaw = 1;
    printf("alaw: an A-law line, codes 6 / 450\n");
    hst_call(&hc, &oc, DATA_BACK / 4, DATA_FWD, 404u, 1200000L);
    data_checks(6, 450, 1);
}

/* ===================== unlinked ===================== */
static void unlinked(void)
{
    our_cfg oc = hst_ours();
    hstcall_cfg hc;
    uint32_t h[2];
    long v22[2];
    int k, waited = 0;
    printf("unlinked: HST offered, no endpoint linked\n");
    hc_defaults(&hc);
    for (k = 0; k < 2; k++) {
        oc.link = 0;
        if (k == 1) oc.mods &= ~V90M_MOD_HST;
        our_init(&O, &oc);
        line_init(0, 405u);
        cal_init_hst(&hc, 0, 0, 405u);
        run_start();
        while (now_ms < 8000) {
            block(8, 8);
            our_ms(&O);
            if (ans()->phase == ANS_HST_WAIT || ans()->phase == ANS_HST) waited = 1;
        }
        h[k] = txhash; v22[k] = O.v22_ms;
    }
    printf("  our transmit over 8 s: %s; ANS_V22 entered %s\n", h[0] == h[1] ? "the same" : "different",
           v22[0] == v22[1] && v22[0] >= 0 ? "at the same sample" : "differently");
    bound("no ANS_HST_WAIT without the link", !waited);
    bound("the caller hears exactly what it hears with HST not offered", h[0] == h[1] && v22[0] == v22[1] && v22[0] >= 0);
}

/* ===================== max_down_low ===================== */
/* max_down_bps under HST's lowest rate (4800): HST is not offered, linked
 * or not; the caller hears what it hears from a modem without HST (the
 * final review's I3) */
static void max_down_low(void)
{
    static const int ceil[2] = { 4000, 4799 };
    int c;
    for (c = 0; c < 2; c++) {
        our_cfg oc = hst_ours();
        hstcall_cfg hc;
        uint32_t h[2];
        long v22[2];
        int k, waited = 0;
        printf("max_down_low: max_down_bps %d, an HST caller, the endpoint linked\n", ceil[c]);
        hc_defaults(&hc);
        for (k = 0; k < 2; k++) {
            oc.max_down = ceil[c];
            if (k == 1) oc.mods &= ~V90M_MOD_HST;
            our_init(&O, &oc);
            line_init(0, 406u);
            cal_init_hst(&hc, 0, 0, 406u);
            run_start();
            while (now_ms < 8000) {
                block(8, 8);
                our_ms(&O);
                if (ans()->phase == ANS_HST_WAIT || ans()->phase == ANS_HST) waited = 1;
            }
            h[k] = txhash; v22[k] = O.v22_ms;
        }
        printf("  our transmit over 8 s: %s as with HST off; ANS_V22 entered %s\n", h[0] == h[1] ? "the same" : "not the same",
               v22[0] == v22[1] && v22[0] >= 0 ? "at the same sample" : "differently");
        bound("no ANS_HST_WAIT under a ceiling below 4800", !waited);
        bound("the caller hears exactly what it hears with HST off", h[0] == h[1] && v22[0] == v22[1] && v22[0] >= 0);
    }
}

/* ===================== max_down_4800 ===================== */
/* max_down_bps exactly at HST's lowest rate: HST is offered, at 4800 only */
static void max_down_4800(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    hc_defaults(&hc);
    oc.max_down = 4800;
    printf("max_down_4800: max_down_bps 4800, an HST caller, the endpoint linked\n");
    hst_call(&hc, &oc, DATA_BACK, DATA_FWD, 407u, 1200000L);
    v90m_ec_get_status(O.ec, &es);
    CHECK_EQ_I(ans()->u.hst.link.offer_rates, 0x04);
    CHECK_EQ_I(es.hst_rates, 0x04);
    CHECK_EQ_I(HC.mnp.hst_rates, 0x04);
    data_checks(2, 450, 1);
}

/* ===================== lr_in_training ===================== */
static void lr_in_training(void)
{
    static const int delay[2] = { 430, 1000 };   /* begun in our opening training, and after it */
    int k;
    for (k = 0; k < 2; k++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        long lr0, lr1, hst0, tr1;
        hc_defaults(&hc);
        hc.lr_delay_ms = delay[k];
        printf("lr_in_training: lr_delay_ms %d\n", delay[k]);
        hst_call(&hc, &oc, DATA_BACK / 4, DATA_FWD / 4, 410u + (uint32_t)k, 600000L);
        lr0 = C.lr_start / 8; lr1 = C.lr_end / 8; hst0 = O.hst_ms; tr1 = O.trained_ms;
        if (verbose) printf("  (back channel at %ld ms, ANS_HST %ld, the LR %ld..%ld, our training out %ld)\n", C.back_at, hst0, lr0, lr1, tr1);
        bound(k == 0 ? "the LR began while our opening training went out" : "the LR began after our opening training",
              hst0 >= 0 && tr1 >= 0 && lr0 >= hst0 && lr1 >= 0 && (k == 0 ? lr0 <= tr1 : lr0 > tr1));
        printf("  the LR sent %d time(s)\n", HC.mnp.est_tries);
        bound("no LR lost: sent once, MNP up", HC.mnp.est_tries == 1 && HC.linked);
        data_checks(6, 450, 1);
    }
}

/* ===================== no_lr ===================== */
static void no_lr(void)
{
    int k;
    for (k = 0; k < 2; k++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        v90m_stats ss;
        hc_defaults(&hc);
        hc.no_lr = 1;
        our_init(&O, &oc);
        O.clear_on_noec = k == 0;
        line_init(0, 420u);
        cal_init_hst(&hc, 0, 0, 420u);
        run_start();
        run_ms(60000L, ended);
        v90m_get_stats(O.m, &ss);
        printf("no_lr: %s; the endpoint NO_EC %s; end %d\n", k == 0 ? "the host clears down" : "the host does not",
               O.noec_ms >= 0 ? "yes" : "no", O.end);
        if (verbose) printf("  (ANS_HST %ld ms, trained %ld, NO_EC %ld, ended %ld)\n", O.hst_ms, O.trained_ms, O.noec_ms, O.end_ms);
        bound("NO_EC at our training's end + 5 s (+-10 ms)", O.trained_ms >= 0 && O.noec_ms >= 0 && labs(O.noec_ms - O.trained_ms - 5000) <= 10);
        CHECK_EQ_I(ss.reversals, 0);
        if (k == 0) {
            CHECK_EQ_I(O.end, V90M_END_CLEARDOWN_OURS);
            bound("the host's cleardown ends the call at once", O.end_ms >= O.noec_ms && O.end_ms - O.noec_ms <= 1);
        } else {
            CHECK_EQ_I(O.end, V90M_END_HST_FAILED);
            bound("V90M_END_HST_FAILED 15 s after ANS_HST", O.hst_ms >= 0 && labs(O.end_ms - O.hst_ms - 15000) <= 1);
            printf("  error %s\n", v90m_err_name(diag_err()));
            CHECK(strcmp(v90m_err_name(diag_err()), "ANS_ERR_HST_LINK") == 0);
        }
    }
}

/* ===================== lost_fwd ===================== */
static void lost_fwd(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long d;
    hc_defaults(&hc);
    hc.drop_at_ms = 12000;
    printf("lost_fwd: the caller's carriers stop at 12 s\n");
    hst_call(&hc, &oc, DATA_BACK / 16, DATA_FWD / 16, 430u, 600000L);
    run_ms(60000L, ended);
    d = O.end_ms - C.drop_at;
    if (verbose) printf("  (connected %ld ms, dropped %ld, ended %ld)\n", O.conn_ms, C.drop_at, O.end_ms);
    CHECK_EQ_I(O.end, V90M_END_LOST);
    bound("V90M_END_LOST 5 s after the back carrier went (+ its release, < 300 ms)", O.conn_ms >= 0 && C.drop_at > O.conn_ms && d >= 5000 && d < 5300);
    printf("  error %s\n", v90m_err_name(diag_err()));
    CHECK(strcmp(v90m_err_name(diag_err()), "ANS_ERR_HST_CARRIER") == 0);
}

/* ===================== legacy_unchanged ===================== */
typedef struct { int mod, tx, rx; long conn; uint32_t txh, oh, ch; long on, cn; int end; } leg_t;
static unsigned leg_opts;                /* legacy_run: the answerer's options (V90M_OPT_NO_V8 in no_v8) */

static void leg_cal_init(int kind)
{
    memset(&C, 0, sizeof C);
    C.kind = kind;
    C.back_at = C.lr_start = C.lr_end = C.drop_at = -1;
    if (kind == K_ORIG) {
        v90m_cfg c; int err;
        v90m_cfg_default(&c);
        c.role = V90M_ROLE_ORIGINATE;
        c.modulations = V90M_MOD_V90 | V90M_MOD_V34 | V90M_MOD_V22;
        c.getbit = cal_get; c.putbit = cal_put; c.user = &C;
        C.o = v90m_create(&c, &err);
        CHECK(C.o != NULL);
    } else if (kind == K_AA) {
        vc_cfg cc;
        memset(&cc, 0, sizeof cc);
        cc.level = 3000; cc.rates = 0x1Fu; cc.trn_len = 1280;
        cc.getbit = cal_get; cc.putbit = cal_put; cc.user = &C;
        v32call_init(&C.vc, &cc);
    } else if (kind == K_V22) {
        callpeer_init(&C.cp, 0, V8_MOD_V22, 1, 3000);
        callpeer_set_pump(&C.cp, cal_get, cal_put, &C);
    } else {
        fsk_init(&C.f, kind == K_B103);
    }
}

static int cal_connected(void)
{
    switch (C.kind) {
    case K_ORIG: { v90m_state st; v90m_get_state(C.o, &st); return st.moving; }
    case K_AA: return C.vc.connected && C.vc.state == VCS_DATA;
    case K_V22: return C.cp.connected;
    default: return C.f.carrier;
    }
}

static void legacy_run(int kind, int v34, int hst, int xid, leg_t *r)
{
    our_cfg oc;
    long both = -1;
    memset(&oc, 0, sizeof oc);
    oc.mods = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V32BIS | V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_BELL103;
    if (hst) oc.mods |= V90M_MOD_HST;
    if (xid) oc.mods |= V90M_OPT_HST_XID;
    oc.link = hst; oc.raw = 1; oc.opts = leg_opts;
    our_init(&O, &oc);
    line_init(0, 440u + (uint32_t)kind);
    leg_cal_init(kind);
    if (kind == K_ORIG && v34) {
        /* the V.34 caller: no V.90 */
        v90m_cfg c; int err;
        v90m_destroy(C.o);
        v90m_cfg_default(&c);
        c.role = V90M_ROLE_ORIGINATE; c.modulations = V90M_MOD_V34 | V90M_MOD_V22;
        c.getbit = cal_get; c.putbit = cal_put; c.user = &C;
        C.o = v90m_create(&c, &err);
    }
    run_start();
    while (now_ms < 40000) {
        block(8, 8);
        our_ms(&O);
        if (both < 0 && O.conn_ms >= 0 && cal_connected()) {
            both = now_ms;
            if (C.kind == K_V21 || C.kind == K_B103) { static const char msg[] = "the caller says hello"; v14_write(&C.f.dte, (const uint8_t *)msg, (int)strlen(msg)); }
            O.rawn = 0; O.rawh = 2166136261u; C.rawn = 0; C.rawh = 2166136261u;
        }
        if (both >= 0 && now_ms >= both + 3000) break;
        if (O.end_ms >= 0) break;
    }
    if (C.kind == K_V21 || C.kind == K_B103) {
        uint8_t buf[256]; int n = v14_read(&C.f.dte, buf, (int)sizeof buf);
        C.rawh = fnv(2166136261u, buf, n > 0 ? (size_t)n : 0); C.rawn = n;
    }
    r->mod = O.conn_mod; r->tx = O.conn_tx; r->rx = O.conn_rx; r->conn = O.conn_ms; r->txh = txhash;
    r->oh = O.rawh; r->on = O.rawn; r->ch = C.rawh; r->cn = C.rawn; r->end = O.end;
    if (C.kind == K_ORIG) { v90m_destroy(C.o); C.o = NULL; }
}

static void legacy_unchanged(void)
{
    static const struct { int kind, v34; const char *name; int same_samples; } cl[] = {
        { K_ORIG, 0, "V.90 (V.8)", 1 }, { K_ORIG, 1, "V.34 (V.8)", 1 }, { K_AA, 0, "V.32bis (AA)", 1 },
        { K_V22, 0, "V.22bis (no V.8)", 0 }, { K_V21, 0, "V.21 (no V.8)", 0 }, { K_B103, 0, "Bell 103", 0 }
    };
    unsigned i, xid;
    /* and again with HST through the XID offered too (0.8.0): the same lines */
    for (xid = 0; xid < 2; xid++)
    for (i = 0; i < sizeof cl / sizeof cl[0]; i++) {
        leg_t off, on;
        char what[96];
        legacy_run(cl[i].kind, cl[i].v34, 0, 0, &off);
        legacy_run(cl[i].kind, cl[i].v34, 1, (int)xid, &on);
        printf("legacy_unchanged: %s: modulation %d, %d / %d bit/s; with HST offered modulation %d, %d / %d bit/s; data %s; connected %s\n",
               cl[i].name, off.mod, off.tx, off.rx, on.mod, on.tx, on.rx,
               off.oh == on.oh && off.ch == on.ch && off.on == on.on && off.cn == on.cn ? "the same" : "different",
               on.conn == off.conn ? "at the same ms" : on.conn > off.conn && on.conn - off.conn <= HST_W_MS ? "later, within W" : "otherwise");
        if (verbose) printf("  (connected at %ld / %ld ms, %ld bits in, %ld bits out)\n", off.conn, on.conn, off.on, off.cn);
        snprintf(what, sizeof what, "%s: the same modulation, rates and data", cl[i].name);
        bound(what, off.conn >= 0 && off.mod == on.mod && off.tx == on.tx && off.rx == on.rx && off.on > 0 && off.cn > 0
                    && off.oh == on.oh && off.ch == on.ch && off.on == on.on && off.cn == on.cn && off.end == on.end);
        if (cl[i].same_samples) {
            snprintf(what, sizeof what, "%s: sample for sample the same", cl[i].name);
            bound(what, off.txh == on.txh && off.conn == on.conn);
        } else {
            snprintf(what, sizeof what, "%s: connected at most HST_W_MS later", cl[i].name);
            bound(what, on.conn >= off.conn && on.conn - off.conn <= HST_W_MS);
        }
    }
}

/* ===================== no_v8 ===================== */
/* our answer tone, from the first sample on (the first 3 s): ANSam or ANS */
static anst_t ansd;
static long ansd_n;
static anst_result ansd_res;
static void tx_ans(int16_t x) { if (++ansd_n <= 3L * FS && ansd_res == ANST_NONE) ansd_res = anst_tick(&ansd, x); }
static void ans_watch(void) { anst_init(&ansd, 0); ansd_n = 0; ansd_res = ANST_NONE; tx_tap = tx_ans; }

/* the V.8 caller of an HST caller (v8hst_tick), its CM offering modes */
static void v8_hst_init(const hstcall_cfg *hc, unsigned modes, int callf, uint32_t seed)
{
    v8_menu_t cm;
    cal_init_hst(hc, DATA_BACK, DATA_FWD, seed);
    memset(&cm, 0, sizeof cm);
    cm.call_function = (uint8_t)callf; cm.modes = (uint16_t)modes; cm.n_mod_octets = 3;
    v8call_init(&C.v8, FS, 3000, &cm);
    C.v8_on = 1;
}

/* no_v8 (0.9.0, V90M_OPT_NO_V8): the answerer without V.8. Our tone is plain
 * ANS (the tone detector of a calling modem says ANS, ANSam without the
 * option); V.32bis (AA), V.22bis and HST callers connect as they do with V.8
 * on (the same modulation, rates and data); a V.8 caller's CM is not
 * answered (no JM) and the call goes on as for a caller without V.8: our
 * back channel listened to at the end of the tone */
static void no_v8(void)
{
    static const struct { int kind, mod; const char *name; } cl[] = {
        { K_AA, V90M_CONN_V32BIS, "V.32bis (AA)" }, { K_V22, V90M_CONN_V22BIS, "V.22bis (no V.8)" }
    };
    unsigned i;
    for (i = 0; i < sizeof cl / sizeof cl[0]; i++) {
        leg_t off, on;
        anst_result r_off, r_on;
        char what[96];
        leg_opts = 0; ans_watch(); legacy_run(cl[i].kind, 0, 0, 0, &off); r_off = ansd_res;
        leg_opts = V90M_OPT_NO_V8; ans_watch(); legacy_run(cl[i].kind, 0, 0, 0, &on); r_on = ansd_res;
        leg_opts = 0; tx_tap = NULL;
        printf("no_v8: %s: modulation %d, %d / %d bit/s; without V.8 modulation %d, %d / %d bit/s; data %s; answer tone %s, with V.8 %s\n",
               cl[i].name, off.mod, off.tx, off.rx, on.mod, on.tx, on.rx,
               off.oh == on.oh && off.ch == on.ch && off.on == on.on && off.cn == on.cn ? "the same" : "different",
               r_on == ANST_ANS ? "ANS" : r_on == ANST_ANSAM ? "ANSam" : "cut short by the AA", r_off == ANST_ANS ? "ANS" : r_off == ANST_ANSAM ? "ANSam" : "cut short by the AA");
        snprintf(what, sizeof what, "%s: connected, the same modulation, rates and data as with V.8", cl[i].name);
        bound(what, on.conn >= 0 && on.mod == cl[i].mod && off.mod == on.mod && off.tx == on.tx && off.rx == on.rx && on.on > 0 && on.cn > 0
                    && off.oh == on.oh && off.ch == on.ch && off.on == on.on && off.cn == on.cn && on.end == off.end);
        snprintf(what, sizeof what, "%s: our tone is ANS with the option, ANSam without", cl[i].name);
        bound(what, cl[i].kind == K_AA ? r_on != ANST_ANSAM && r_off != ANST_ANS : r_on == ANST_ANS && r_off == ANST_ANSAM);
    }
    {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        anst_result r;
        printf("no_v8: an HST caller\n");
        hc_defaults(&hc);
        oc.opts = V90M_OPT_NO_V8;
        ans_watch();
        hst_call(&hc, &oc, DATA_BACK, DATA_FWD, 4101u, 1200000L);
        r = ansd_res; tx_tap = NULL;
        printf("  HST %d, tx %d rx %d; data %ld of %ld to the caller, %ld of %ld to us, %ld wrong\n", O.conn_mod == V90M_CONN_HST,
               O.conn_tx, O.conn_rx, C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
        bound("the HST caller connects as HST, the data both ways intact", O.conn_mod == V90M_CONN_HST && C.r == O.to_send
              && O.r == C.to_send && C.bad == 0 && O.bad == 0 && O.end_ms < 0);
        bound("our tone is ANS", r == ANST_ANS);
    }
    {
        /* the caller that sends CM: unanswered, 9 s of it; then (a caller
         * that sent CM, HST offered and linked) we listen for its back
         * channel; with V.8 on, the same caller gets its JM */
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        int k, got[2], cms[2], waiting[2];
        hc_defaults(&hc);
        for (k = 0; k < 2; k++) {
            oc.mods = V90M_MOD_V34 | V90M_MOD_HST; oc.opts = k ? 0 : V90M_OPT_NO_V8;
            our_init(&O, &oc);
            line_init(0, 4102u);
            v8_hst_init(&hc, V8_MOD_V34, V8_CALLF_DATA, 4102u);
            rv_init();
            run_start();
            waiting[k] = 0;
            while (now_ms < 9000 && !C.v8_done) { block(8, 8); our_ms(&O); if (ans()->phase == ANS_HST_WAIT) waiting[k] = 1; }
            got[k] = C.v8.got_jm; cms[k] = C.v8.cm_sent;
        }
        printf("  a V.8 caller (CM offering V.34), 9 s: without V.8 its CM sent %d times, JM %s; with V.8 JM %s\n",
               cms[0], got[0] ? "heard" : "never", got[1] ? "heard" : "never");
        bound("with the option its CM is never answered by a JM, we wait for its back channel", got[0] == 0 && cms[0] > 3 && waiting[0]);
        bound("without it the same caller gets its JM", got[1] == 1);
    }
}

/* ===================== v8_nocommon ===================== */
/* v8_nocommon (0.9.0): V.8 ends with no mode in common. With a start-up of a
 * caller without V.8 to go to (HST's back channel, or V.22 / V.21 / V.23),
 * the call goes on as if the caller had not used V.8: an HST-only answerer
 * reaches an HST caller that sent CM (V.34 only). With none, the end it
 * always was, V90M_END_NO_COMMON */
static void v8_nocommon(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    hc_defaults(&hc);
    printf("v8_nocommon: a V.8 caller whose CM (V.34) shares nothing with an HST-only answerer\n");
    oc.mods = V90M_MOD_HST;
    our_init(&O, &oc);
    line_init(0, 4103u);
    v8_hst_init(&hc, V8_MOD_V34, V8_CALLF_DATA, 4103u);
    rv_init();
    run_start();
    run_ms(1200000L, data_done);
    printf("  V.8 done %d, its JM %s; HST %d, tx %d rx %d; data %ld of %ld to the caller, %ld of %ld to us, %ld wrong\n", C.v8_done,
           C.v8.got_jm ? "heard" : "never", O.conn_mod == V90M_CONN_HST, O.conn_tx, O.conn_rx, C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
    bound("V.8 ran its course, then the HST caller connects as HST, the data both ways intact", C.v8_done && C.v8.got_jm
          && O.conn_mod == V90M_CONN_HST && C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0 && O.end_ms < 0);
    printf("v8_nocommon: nothing to fall back to: V.34 and V.90 offered, a CM with V.22 only\n");
    oc.mods = V90M_MOD_V34 | V90M_MOD_V90; oc.link = 0;
    our_init(&O, &oc);
    line_init(0, 4104u);
    v8_hst_init(&hc, V8_MOD_V22, V8_CALLF_DATA, 4104u);
    rv_init();
    run_start();
    run_ms(30000L, ended);
    printf("  ended %d, end %d (V90M_END_NO_COMMON %d), diag error %d\n", O.end_ms >= 0, O.end, V90M_END_NO_COMMON, diag_err());
    bound("the call ends with V90M_END_NO_COMMON", O.end_ms >= 0 && O.end == V90M_END_NO_COMMON && O.conn_ms < 0);
    /* what falls back, and what does not (0.9.0): the fall-back is HST's alone,
     * for a data call. V.22 and V.21 have code points in V.8: a CM without them
     * says the caller lacks them. Each ends V90M_END_NO_COMMON, at the end of V.8
     * or, with HST's back channel listened for, 650 ms later */
    {
        static const struct { unsigned mods; int link; unsigned cm; int callf, only; const char *what; } nc[] = {
            { V90M_MOD_HST, 1, V8_MOD_V34, V8_CALLF_DATA, 1, "HST linked, a data CM (V.34), no back channel comes" },
            { V90M_MOD_HST, 1, V8_MOD_V34, 5, 0, "HST linked, a CM of another call function (not data), an HST caller" },
            { V90M_MOD_V21 | V90M_MOD_V22, 0, V8_MOD_V32, V8_CALLF_DATA, 0, "V.22 and V.21 offered, no HST, a CM of V.32 only" },
            { V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_HST, 0, V8_MOD_V32, V8_CALLF_DATA, 0, "V.22 and V.21 offered, HST not linked" }
        };
        unsigned i;
        for (i = 0; i < sizeof nc / sizeof nc[0]; i++) {
            char what[128];
            hc_defaults(&hc);
            oc = hst_ours();
            oc.mods = nc[i].mods; oc.link = nc[i].link;
            our_init(&O, &oc);
            line_init(0, 4110u + i);
            v8_hst_init(&hc, nc[i].cm, nc[i].callf, 4110u + i);
            C.v8_only = nc[i].only;
            rv_init();
            run_start();
            run_ms(40000L, ended);
            printf("v8_nocommon: %s: ended %d, end %d (V90M_END_NO_COMMON %d)\n", nc[i].what, O.end_ms >= 0, O.end, V90M_END_NO_COMMON);
            snprintf(what, sizeof what, "%s: V90M_END_NO_COMMON, never connected", nc[i].what);
            bound(what, O.end_ms >= 0 && O.end == V90M_END_NO_COMMON && O.conn_ms < 0);
        }
    }
}

/* ===================== block_size ===================== */
typedef struct { uint32_t txh; int nev, ev[NEV], tx[NEV], rx[NEV]; v90m_ec_status es; v90m_state st; long got_us, got_hc, bad; } bs_t;
static void bs_run(int b, bs_t *r)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long total = 40L * FS;
    hc_defaults(&hc);
    oc.bittime = 1;
    our_init(&O, &oc);
    line_init(0, 450u);
    cal_init_hst(&hc, 1024, 8192, 450u);
    run_start();
    while (nsamp < total) {
        int n = total - nsamp < b ? (int)(total - nsamp) : b;
        block(n, 4000);
        our_ms(&O);
    }
    memset(r, 0, sizeof *r);
    r->txh = txhash; r->nev = O.nev;
    memcpy(r->ev, O.ev, sizeof r->ev); memcpy(r->tx, O.ev_tx, sizeof r->tx); memcpy(r->rx, O.ev_rx, sizeof r->rx);
    memset(&r->es, 0, sizeof r->es);
    v90m_ec_get_status(O.ec, &r->es);
    v90m_get_state(O.m, &r->st);
    r->got_us = O.r; r->got_hc = C.r; r->bad = O.bad + C.bad;
}
static int status_same(const v90m_ec_status *a, const v90m_ec_status *b)
{
    return a->state == b->state && a->reason == b->reason && a->protocol == b->protocol && a->hst == b->hst
        && a->hst_rates == b->hst_rates && a->hst_back300 == b->hst_back300 && a->tx_queued == b->tx_queued
        && a->rx_avail == b->rx_avail && a->unacked == b->unacked && a->rx_frames == b->rx_frames
        && a->rx_frames_bad == b->rx_frames_bad && a->tx_i == b->tx_i && a->tx_i_retx == b->tx_i_retx
        && a->rx_i == b->rx_i && a->rx_i_dropped == b->rx_i_dropped && a->t401_expiries == b->t401_expiries
        && a->violations == b->violations && a->attn_tx == b->attn_tx && a->attn_rx == b->attn_rx;
}
static void block_size(void)
{
    static bs_t r[3];
    static const int bs[3] = { 1, 160, 4000 };
    int k, same = 1;
    for (k = 0; k < 3; k++) {
        bs_run(bs[k], &r[k]);
        printf("block_size %d: %d events, in data %d at %d / %d; %ld octets to the caller, %ld to us, %ld wrong\n",
               bs[k], r[k].nev, r[k].st.moving, r[k].st.tx_bps, r[k].st.rx_bps, r[k].got_hc, r[k].got_us, r[k].bad);
        if (k > 0)
            same &= r[k].txh == r[0].txh && r[k].nev == r[0].nev && !memcmp(r[k].ev, r[0].ev, sizeof r[0].ev)
                    && !memcmp(r[k].tx, r[0].tx, sizeof r[0].tx) && !memcmp(r[k].rx, r[0].rx, sizeof r[0].rx)
                    && status_same(&r[k].es, &r[0].es) && r[k].got_us == r[0].got_us && r[k].got_hc == r[0].got_hc;
    }
    bound("in data at 14400 / 450, data intact", r[0].st.moving && r[0].st.tx_bps == 14400 && r[0].st.rx_bps == 450 && r[0].bad == 0 && r[0].got_hc > 0 && r[0].got_us > 0);
    bound("blocks of 1, 160 and 4000: the same samples, events and endpoint status", same);
}

/* ===================== reversals (Task 21) ===================== */
static int index_at(int ev, int from, long ms_lo, long ms_hi)
{
    int i;
    for (i = from; i < O.nev; i++) if (O.ev[i] == ev && O.ev_ms[i] >= ms_lo && O.ev_ms[i] <= ms_hi) return i;
    return -1;
}
static int count_ev(int ev, int from) { int i, n = 0; for (i = from; i < O.nev; i++) n += O.ev[i] == ev; return n; }

/* the switch k, to the back channel (we granted the caller's 0x1R): HST_REV_HOLD_MS
 * after the LNA drained and the tail's ones (+1 for the ms grid, and the
 * frame that may have begun in them) our forward carrier stops; our back
 * transmitter, at the agreed speed, silent until the caller's training is
 * heard, then starts (rev_quiet); RATES there with tx and rx exchanged */
static void rev_to_back(int k, int code, int back)
{
    int ie;
    long d = RV.sw[k] - RV.pre[k];
    if (verbose) printf("  (switch %d at %ld ms, %ld ms after the LNA drained, %ld ms after the host's last bit)\n", k, RV.sw[k], d, RV.ones_ms[k]);
    bound(HST_LONG_V17 ? "to the back channel HST_REV_HOLD_MS and V.17's turn-off after our LNA drained"
                       : "to the back channel HST_REV_HOLD_MS and 20 symbols of ones after our LNA drained",
          RV.to[k] == HST_ROLE_BACK && RV.pre[k] >= 0 && d >= EXP_SW_LO && d <= EXP_SW_HI);
    bound("ones, no host bit, from the cut to the switch", RV.ones_ms[k] >= EXP_ONES_LO && RV.ones_ms[k] <= EXP_ONES_HI);
    bound("there our forward carrier stops, our back transmitter silent at the agreed speed",
          RV.ftx_off[k] && !RV.btx_on[k] && RV.btx_bps[k] == back);
    bound("our back transmitter starts once the caller trains forward, within 3 s",
          RV.btx_at[k] > RV.sw[k] && RV.btx_at[k] <= RV.sw[k] + 3000 && RV.btx_hc[k]);
    ie = index_at(V90M_EV_RATES, 0, RV.sw[k], RV.sw[k]);
    bound("RATES with tx and rx exchanged", ie >= 0 && O.ev_tx[ie] == back && O.ev_rx[ie] == 2400 * code);
}
/* the switch k, to the forward channel (the caller granted our 0x1R): our
 * back transmitter stopped at the LNA, our short training 200 ms on */
static void rev_to_fwd(int k, int code, int back)
{
    int ie;
    if (verbose) printf("  (switch %d at %ld ms, our training at %ld, S3 %d)\n", k, RV.sw[k], RV.tr[k], RV.tr_len[k]);
    bound("to the forward channel at the caller's LNA: our back transmitter stopped",
          RV.to[k] == HST_ROLE_FWD && !RV.took_back[k] && RV.pre[k] == RV.sw[k] && !RV.btx_on[k]);
    bound("200 ms on, our forward training, the short one",
          RV.tr[k] >= 0 && RV.tr[k] - RV.sw[k] >= 200 && RV.tr[k] - RV.sw[k] <= 201 && RV.tr_len[k] == EXP_OURS(ans()->u.hst.code));
    ie = index_at(V90M_EV_RATES, 0, RV.sw[k], RV.sw[k]);
    bound("RATES with tx and rx exchanged", ie >= 0 && O.ev_tx[ie] == 2400 * code && O.ev_rx[ie] == back);
}

/* what every reversal case checks at its end: no data stopped after the
 * post-agreement retrain, the counters, the data */
static void rev_end_checks(unsigned nrev, int moved_at)
{
    v90m_stats ss; v90m_state st;
    v90m_get_stats(O.m, &ss);
    v90m_get_state(O.m, &st);
    printf("  reversals %u (the caller's %d), retrains %u, renegotiations %u; data %ld of %ld to the caller, %ld of %ld to us, %ld wrong\n",
           ss.reversals, HC.reversals, ss.retrains, ss.renegotiations, C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
    bound("data never stopped after the post-agreement retrain", moved_at >= 0 && count_ev(V90M_EV_DATA_STOPPED, moved_at) == 0 && st.moving);
    CHECK_EQ_I(ss.reversals, nrev);
    CHECK_EQ_I((unsigned)HC.reversals, nrev);
    CHECK_EQ_I(ss.retrains, 1);
    CHECK_EQ_I(ss.renegotiations, 0);
    CHECK_EQ_I(st.end, V90M_END_NONE);
    bound("the data both ways, intact", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0);
}

static int moved_index(void)
{
    int i0 = index_of(V90M_EV_DATA_STOPPED, 0);
    return i0 < 0 ? -1 : index_of(V90M_EV_DATA_MOVING, i0);
}

/* the caller's reversal: it asks once our data is in (its backlog over
 * 64, we have held the forward channel 2 s); then, with `ours`, our
 * backlog for one back; `back` the agreed back speed */
static void rev_run(int ours, int back, int la, uint32_t seed)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t0;
    hc_defaults(&hc);
    hc.back_bps = back; hc.rev_backlog = 64; hc.la_after_rev = la;
    our_init(&O, &oc);
    line_init(0, seed);
    cal_init_hst(&hc, 2048, 2048, seed);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(300000L, data_done);
    if (ours) {
        /* holding the back channel: our backlog over 64 for 2 s */
        t0 = now_ms;
        O.to_send += 2048;
        run_ms(t0 + 300000L, data_done);
    }
}

static void rev_caller(void)
{
    printf("rev_caller: the caller's backlog: its 0x1R, our LNA, its training\n");
    rev_run(0, 450, 0, 501u);
    printf("  switches %d; the caller's training S3 %d at code %d\n", RV.n, RV.nhc ? RV.hc_len[0] : 0, RV.nhc ? RV.hc_code[0] : 0);
    bound("one reversal: to the back channel", RV.n == 1);
    if (RV.n >= 1) rev_to_back(0, 6, 450);
    bound("the caller trains forward at the rate in force, the long training", RV.nhc == 1 && RV.hc_code[0] == 6 && RV.hc_len[0] == EXP_S3_LONG);
    rev_end_checks(1, moved_index());
}

static void rev_ours_one(int back, int la, uint32_t seed)
{
    v90m_ec_status es;
    rev_run(1, back, la, seed);
    v90m_ec_get_status(O.ec, &es);
    printf("  switches %d; our 0x1R 0x%02X; the caller's receiver from its kept equaliser on %d of %d of our trainings\n",
           RV.n, es.attn_tx, RV.warm_ok, RV.warm_n);
    bound("two reversals: to the back channel and back", RV.n == 2);
    if (RV.n >= 2) { rev_to_back(0, 6, back); rev_to_fwd(1, 6, back); }
    bound("our 0x1R at the forward rate in force", es.attn_tx == 0x16);
    bound("the caller's receiver started from its kept equaliser", RV.warm_n == 1 && RV.warm_ok == 1);
    rev_end_checks(2, moved_index());
}

/* the final review's m1: an LNA still owed to a change of ours made
 * holding back (rc_late) belongs to that role; a switch forgets it, so
 * that after reversing back a holder's change of that code is followed.
 * White box: rc_late planted (0x37, no order any end sends) while we hold
 * the back channel; at our switch to the forward channel it is 0 */
static void rc_late_switch(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    int ok = -1;
    printf("rc_late_switch: rc_late planted holding back, then our reversal\n");
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    our_init(&O, &oc);
    line_init(0, 504u);
    cal_init_hst(&hc, 2048, 2048, 504u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    while (now_ms < 600000L && ok < 0 && O.end_ms < 0) {
        answer_t *a;
        run_ms(now_ms + 1, NULL);
        a = ans();
        if (RV.n == 1 && a->phase == ANS_HST && a->u.hst.link.role == HST_ROLE_BACK) {
            a->u.hst.rc_late = 0x37;
            if (O.to_send == 2048 && C.r >= O.to_send) O.to_send += 2048;   /* our backlog: our 0x1R */
        }
        if (RV.n >= 2) ok = a->u.hst.rc_late == 0;
    }
    printf("  switches %d; rc_late after our switch to the forward channel %s\n", RV.n, ok == 1 ? "0" : "kept");
    bound("a switch of role forgets rc_late", RV.n >= 2 && RV.to[1] == HST_ROLE_FWD && ok == 1);
}

static void rev_ours(void)
{
    printf("rev_ours: then our backlog: our 0x1R, its LNA, our training\n");
    rev_ours_one(450, 0, 502u);
}

static void rev_back300(void)
{
    printf("rev_back300: the same, the back channel at 300\n");
    rev_ours_one(300, 0, 503u);
}

/* rev_ours against a caller that acknowledges anew after each switch, as
 * our endpoint does (hstcall la_after_rev): the same two reversals */
static void rev_ours_la(void)
{
    printf("rev_ours_la: rev_ours, the caller sending an LA first after each switch\n");
    rev_ours_one(450, 1, 507u);
}

/* BinModem's turnaround (hstcall stale_3r and ignore_2r): its 0x1R, our
 * LNA; in its wait before its training its fallback asks 0x35, which comes
 * once it holds forward; it changes nothing for it, nor for an 0x2R. Our
 * receiver, in data at 14400 throughout, follows the holder's 0x35: no
 * training by HST_RC_BOUND_MS, no change made, none failed: no LN of ours,
 * the call goes on at 14400, no retrain and data never stopped for it;
 * 40 s on, the data both ways intact. In the release profile
 * too: the receiver stays armed past the pump's HST_RC_BOUND_MS, so the
 * change not made is dropped first (audit 2 HST-B3) */
static void rev_stale_3r(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss; v90m_state st; v90m_ec_status es;
    long t0;
    int mi;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.stale_3r = 5; hc.ignore_2r = 1;
    printf("rev_stale_3r: the caller's 0x1R, then its 0x35 once it holds forward, never carried out\n");
    our_init(&O, &oc);
    line_init(0, 508u);
    cal_init_hst(&hc, 2048, 2048, 508u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(300000L, data_done);
    mi = moved_index();
    /* more from the caller, then 40 s on */
    t0 = now_ms;
    C.to_send += 30000;
    run_ms(t0 + 40000L, ended);
    v90m_get_stats(O.m, &ss);
    v90m_get_state(O.m, &st);
    v90m_ec_get_status(O.ec, &es);
    printf("  switches %d; reversals %u (the caller's %d), retrains %u; our LN 0x%02X, the caller's 0x%02X; rx %d, end %d; data %ld of %ld to the caller, %ld of %ld to us, %ld wrong\n",
           RV.n, ss.reversals, HC.reversals, ss.retrains, es.attn_tx, es.attn_rx, st.rx_bps, (int)st.end,
           C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
    bound("one reversal: to the back channel; the caller's 0x35 had", RV.n == 1 && ss.reversals == 1 && HC.reversals == 1 && es.attn_rx == 0x35);
    bound("no LN of ours, the call up at 14400", es.attn_tx == 0 && st.end == V90M_END_NONE && O.end_ms < 0 && st.rx_bps == 14400 && st.moving);
#if HST_LONG_V17
    /* this profile's receiver reaches data again by itself: the follow's
     * retrain and its one stop are counted, though nothing failed */
    bound("one retrain more, data stopped that once", ss.retrains == 2 && count_ev(V90M_EV_DATA_STOPPED, mi) == 1);
#else
    bound("no retrain and data never stopped for it", ss.retrains == 1 && count_ev(V90M_EV_DATA_STOPPED, mi) == 0);
#endif
    bound("the data both ways, intact", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0);
}

/* both ends always behind: reversals back and forth, 20 within 120 s;
 * then no more data, the backlogs drained */
#ifdef TEST_SHORT
#define MANY 6
#else
#define MANY 20
#endif
static int many_done(void) { v90m_stats ss; v90m_get_stats(O.m, &ss); return ss.reversals >= MANY || O.end_ms >= 0; }
static void rev_many(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    unsigned at;
    int k, hc_at, shorts = 0;
    long t_at;
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    printf("rev_many: both ends behind, %d reversals\n", MANY);
    our_init(&O, &oc);
    line_init(0, 504u);
    cal_init_hst(&hc, 100000000L, 100000000L, 504u);
    rv_init();
    run_start();
    run_ms(120000L, many_done);
    v90m_get_stats(O.m, &ss);
    at = ss.reversals; hc_at = HC.reversals; t_at = now_ms;
    /* no more data: what is written is delivered */
    C.to_send = C.w; O.to_send = O.w;
    run_ms(t_at + 300000L, data_done);
    for (k = 1; k < RV.nhc; k++) shorts += RV.hc_len[k] == EXP_S3_SHORT;
    printf("  %u reversals (the caller's %d)%s; the caller's trainings %d, the long one first %d, short after %d\n",
           at, hc_at, at >= MANY ? " within 120 s" : "", RV.nhc, RV.nhc > 0 && RV.hc_len[0] == EXP_S3_LONG, shorts == RV.nhc - 1);
    if (verbose) printf("  (the %dth at %ld ms)\n", MANY, t_at);
    CHECK_EQ_I(at, MANY);
    CHECK_EQ_I(hc_at, MANY);
    bound("the caller's trainings: long the first time, short after", RV.nhc > 1 && RV.hc_len[0] == EXP_S3_LONG && shorts == RV.nhc - 1);
    v90m_get_stats(O.m, &ss);
    printf("  then: reversals %u (the caller's %d); data %ld octets to the caller, %ld to us, %ld wrong\n",
           ss.reversals, HC.reversals, C.r, O.r, C.bad + O.bad);
    bound("then the data delivered, intact; both ends count the same", ss.reversals == (unsigned)HC.reversals
          && C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0 && O.to_send > 0 && C.to_send > 0);
    bound("data never stopped after the post-agreement retrain", count_ev(V90M_EV_DATA_STOPPED, moved_index()) == 0);
}

/* the caller takes no notice of our LNA (as if lost): it never trains;
 * within 3 s of the switch we hold the forward channel again (the
 * watchdogs; Task 23 adds the end) */
static void rev_lost(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long d;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.ignore_lna = 1;
    printf("rev_lost: the caller never trains after our LNA\n");
    our_init(&O, &oc);
    line_init(0, 505u);
    cal_init_hst(&hc, 2048, 2048, 505u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(300000L, data_done);
    d = RV.n >= 2 ? RV.sw[1] - RV.sw[0] : -1;
    printf("  switches %d: to the back channel, then the forward one taken back %s\n", RV.n,
           d >= 0 && d <= 3000 ? "within 3 s" : "not within 3 s");
    if (verbose) printf("  (switches at %ld and %ld ms)\n", RV.sw[0], RV.n >= 2 ? RV.sw[1] : -1L);
    bound("the forward channel taken back within 3 s of the switch", RV.n >= 2 && RV.to[0] == HST_ROLE_BACK
          && RV.to[1] == HST_ROLE_FWD && RV.took_back[1] && d >= 0 && d <= 3000);
    bound("then the data both ways, intact", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0 && O.end_ms < 0);
    {
        /* the taking back is a retrain, not a reversal (the caller never
         * switched): ours the switch to back and the caller's later one */
        v90m_stats ss;
        v90m_get_stats(O.m, &ss);
        printf("  reversals %u (the caller's %d), retrains %u\n", ss.reversals, HC.reversals, ss.retrains);
        CHECK_EQ_I(ss.reversals, 2);
        CHECK_EQ_I(HC.reversals, 1);
        CHECK_EQ_I(ss.retrains, 2);
    }
}

/* rev_quiet (the bench call on 5a751bb, hst-5a751bb-call3, [REC]): the
 * Courier's 0x04 granted, our LNA missed (it went on asking every 2.5 s,
 * its back channel never stopped), while our back channel ran from our
 * switch; 3 s on we took the forward channel back, and so on to the call's
 * end. When our LD left the line silent it trained forward 50 ms after our
 * carrier stopped. Here the caller misses our LNA and takes the forward
 * channel once the line from us is quiet 80 ms (hstcall quiet_take_ms):
 * our back channel waits for its training, so it does, and the reversal
 * completes with no taking back */
static void rev_quiet(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.ignore_lna = 1; hc.quiet_take_ms = 80;
    printf("rev_quiet: the caller misses our LNA, then trains on a quiet line\n");
    our_init(&O, &oc);
    line_init(0, 509u);
    cal_init_hst(&hc, 2048, 2048, 509u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(300000L, data_done);
    v90m_get_stats(O.m, &ss);
    printf("  switches %d, the first to the %s channel; the caller's reversals %d; retrains %u\n", RV.n,
           RV.n && RV.to[0] == HST_ROLE_BACK ? "back" : "forward", HC.reversals, ss.retrains);
    if (verbose) printf("  (switches at %ld and %ld ms)\n", RV.n ? RV.sw[0] : -1L, RV.n >= 2 ? RV.sw[1] : -1L);
    bound("to the back channel, and the caller took the forward channel: no taking back", RV.n >= 1 && RV.to[0] == HST_ROLE_BACK
          && HC.reversals >= 1 && ss.retrains == 1 && !(RV.n >= 2 && RV.took_back[1]));
    bound("the data both ways, intact", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0 && O.end_ms < 0);
}

/* holding the back channel, the SNR is the forward receiver's: within 1 dB
 * of the line's (the caller's signal in 500-3100 Hz at our input, the
 * noise in the 2400 Hz of a symbol), the line flat (the loop's equaliser
 * noise costs some 0.6 dB more), noise -40 dBm0 at our end, 9600 bit/s
 * (the forward receiver in data throughout); snr_db10
 * read every 100 ms over 2 s, averaged (the receiver's figure is over 64
 * symbols or so) */
#define SNR_TAPS 255
static double snr_bp[SNR_TAPS], snr_xh[SNR_TAPS], snr_ps;
static long snr_n, snr_xp;
static double snr_rd; static long snr_nrd;     /* snr_db10 read every 100 ms: their sum, their number */
static void snr_tap(int16_t x)
{
    double v = 0;
    long i;
    if (snr_n % 800 == 799) { v90m_stats ss; v90m_get_stats(O.m, &ss); snr_rd += ss.snr_db10; snr_nrd++; }
    snr_xh[snr_xp] = x; snr_xp = (snr_xp + 1) % SNR_TAPS;
    for (i = 0; i < SNR_TAPS; i++) v += snr_bp[i] * snr_xh[(snr_xp + i) % SNR_TAPS];
    snr_ps += v * v; snr_n++;
}
static void snr(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v32line_cfg c;
    double ps, nrms = v32line_rms(-40), sline;
    long n, k;
    v90m_stats ss;
    int ok;
    printf("snr: holding the back channel, the forward receiver's SNR\n");
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.rates = (uint8_t)rates_mask(4);        /* 9600: well inside 21 dB */
    our_init(&O, &oc);
    memset(&c, 0, sizeof c);
    c.mulaw = 1; c.loss_db = 6; c.delay = 200;
    c.near_db = 15; c.c_near_db = 15; c.far_db = c.c_far_db = 300;
    c.noise_a_dbm0 = -40; c.noise_c_dbm0 = -60; c.seed = 506u;
    v32line_init(&L, &c);
    cal_init_hst(&hc, 1000000L, 2048, 506u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    /* until we hold the back channel, the caller's training in; 1 s of its data */
    while (now_ms < 300000L && !(RV.n == 1 && ans()->u.hst.rev == HST_REV_NONE) && O.end_ms < 0) run_ms(now_ms + 1, NULL);
    run_ms(now_ms + 1000, ended);
    /* 500-3100 Hz, windowed sinc (Blackman) */
    for (k = 0; k < SNR_TAPS; k++) {
        double m = k - (SNR_TAPS - 1) / 2.0, h;
        h = m == 0 ? (3100.0 - 500.0) * 2 / FS : (sin(2 * PI * 3100 * m / FS) - sin(2 * PI * 500 * m / FS)) / (PI * m);
        snr_bp[k] = h * (0.42 - 0.5 * cos(2 * PI * k / (SNR_TAPS - 1)) + 0.08 * cos(4 * PI * k / (SNR_TAPS - 1)));
    }
    /* 2 s of our input, filtered */
    snr_ps = 0; snr_n = 0; snr_xp = 0; snr_rd = 0; snr_nrd = 0;
    memset(snr_xh, 0, sizeof snr_xh);
    rx_tap = snr_tap;
    run_ms(now_ms + 2000, ended);
    rx_tap = NULL;
    ps = snr_ps; n = snr_n;
    ps = n > 0 ? ps / n : 0;
    /* the noise in the band, and in a symbol's 2400 Hz */
    sline = 10 * log10((ps - nrms * nrms * 2600 / 4000) / (nrms * nrms * 2400 / 4000));
    v90m_get_stats(O.m, &ss);
    ok = RV.n == 1 && ans()->u.hst.link.role == HST_ROLE_BACK && hst_frx_state(&ans()->u.hst.frx) == HST_FRX_DATA && snr_nrd > 0 && fabs(snr_rd / snr_nrd / 10.0 - sline) <= 1.0;
    printf("  holding the back channel: %s\n", RV.n == 1 && ans()->u.hst.link.role == HST_ROLE_BACK ? "yes" : "no");
    if (verbose) printf("  (switches %d, the caller wrote %ld, at %ld ms, end %d)\n", RV.n, C.w, now_ms, O.end);
    if (verbose) printf("  (snr_db10 %d at the end, %.1f on average over %ld readings; the line's %.2f dB)\n", ss.snr_db10,
                        snr_nrd ? snr_rd / snr_nrd : 0.0, snr_nrd, sline);
    bound("v90m_stats.snr_db10 within 1 dB of the line's SNR", ok);
}

/* ===================== rate changes (Task 22b) ===================== */
/* what the rate cases watch, a ms at a time: our LNs (as our endpoint
 * puts them out), our forward trainings and switches by marks, the
 * pump's epochs, the forward receiver's code while we hold the back
 * channel, and MNP's T401 through every retrain (held: the endpoint
 * stopped, T401 where it stood) */
#define NRC 64
typedef struct {
    int nln; int ln[NRC]; long ln_ms[NRC]; unsigned long ln_bad[NRC];   /* our LNs; frame errors then */
    int ntr; long tr_ms[NRC]; int tr_len[NRC], tr_code[NRC];            /* our trainings */
    int nmk; long mk_ms[NRC]; int mk_from[NRC], mk_to[NRC];             /* our switches by marks */
    int nep; long ep_ms[NRC];                                           /* epochs */
    int nrx; long rx_ms[NRC]; int rx_code[NRC], rx_trained[NRC];        /* the forward receiver's code, holding back */
    int last_ln, last_seg, last_mk, last_rx, left_data, last_st, last_rc, last_hseg, last_hfrx; unsigned last_ep;
    int rt_on, rt_t401; unsigned long rt_exp; long rt_ticks, rt_bad, rt_running;              /* T401 through the retrains */
    int nhtr; long htr_ms[NRC]; int htr_code[NRC], last_hfs;            /* the caller's forward trainings */
} rcw_t;
static rcw_t RC;
static void rc_init(void) { memset(&RC, 0, sizeof RC); RC.last_ln = -1; RC.last_rx = -1; }
static mnp_t *our_mnp(void)
{
    v42ec_t *e = v90m__ec(O.ec);
    return e->protocol == V42EC_PROTO_MNP ? &e->l.mnp : NULL;
}
static void rc_watch(void)
{
    answer_t *a = ans();
    hst_t *h;
    mnp_t *m = our_mnp();
    int seg, mk;
    if (a->phase != ANS_HST) return;
    h = &a->u.hst;
    if (m && m->ln_code != RC.last_ln) {
        if (m->ln_code >= 0 && RC.nln < NRC) {
            RC.ln[RC.nln] = m->ln_code; RC.ln_ms[RC.nln] = now_ms; RC.ln_bad[RC.nln] = m->rx_bad; RC.nln++;
            if (verbose) printf("  (%ld ms: our LN 0x%02X)\n", now_ms, m->ln_code);
        }
        RC.last_ln = m->ln_code;
    }
    seg = hst_ftx_seg(&h->ftx);
    if (seg == HST_SEG_S1 && RC.last_seg != HST_SEG_S1 && RC.ntr < NRC) {
        RC.tr_ms[RC.ntr] = now_ms; RC.tr_len[RC.ntr] = h->ftx.len[2]; RC.tr_code[RC.ntr] = h->ftx.code; RC.ntr++;
        if (verbose) printf("  (%ld ms: our training, code %d, S3 %d)\n", now_ms, (int)h->ftx.code, (int)h->ftx.len[2]);
    }
    RC.last_seg = seg;
    mk = hst_ftx_marking(&h->ftx) > 0;
    if (mk && !RC.last_mk && RC.nmk < NRC) {
        RC.mk_ms[RC.nmk] = now_ms; RC.mk_from[RC.nmk] = h->ftx.code; RC.mk_to[RC.nmk] = h->ftx.mcode; RC.nmk++;
        if (verbose) printf("  (%ld ms: our marks, %d to %d)\n", now_ms, (int)h->ftx.code, (int)h->ftx.mcode);
    }
    RC.last_mk = mk;
    if (h->link.epoch != RC.last_ep) {
        if (RC.nep < NRC) RC.ep_ms[RC.nep++] = now_ms;
        if (verbose) printf("  (%ld ms: epoch %u)\n", now_ms, h->link.epoch);
        RC.last_ep = h->link.epoch;
    }
    if (verbose && h->link.role == HST_ROLE_BACK && hst_frx_state(&h->frx) != RC.last_st)
        printf("  (%ld ms: the forward receiver's state %d, code %d, armed %d; rc %d)\n", now_ms, hst_frx_state(&h->frx),
               (int)h->frx.code, hst_frx_armed(&h->frx), (int)h->rc);
    RC.last_st = h->link.role == HST_ROLE_BACK ? hst_frx_state(&h->frx) : -1;
    if (verbose && (int)h->rc != RC.last_rc)
        printf("  (%ld ms: rc %d, order 0x%02X, rct %d, left %d, fails %d, retraining %d)\n", now_ms, (int)h->rc, (int)h->rc_order,
               (int)h->rct, (int)h->rc_left, (int)h->fl_n, a->retraining);
    RC.last_rc = h->rc;
    if (HC.ftx.seg == HC_FS_S1 && RC.last_hfs != HC_FS_S1 && RC.nhtr < NRC) {
        RC.htr_ms[RC.nhtr] = now_ms; RC.htr_code[RC.nhtr] = HC.ftx.code; RC.nhtr++;
    }
    RC.last_hfs = HC.ftx.seg;
    if (verbose && HC.ftx.seg != RC.last_hseg) printf("  (%ld ms: the caller's forward segment %d, code %d)\n", now_ms, HC.ftx.seg, HC.ftx.code);
    RC.last_hseg = HC.ftx.seg;
    if (verbose && HC.frx.state != RC.last_hfrx) printf("  (%ld ms: the caller's forward receiver %d, code %d, next %d)\n", now_ms, HC.frx.state, HC.frx.d.code, HC.frx.next_code);
    RC.last_hfrx = HC.frx.state;
    if (h->link.role == HST_ROLE_BACK) {
        if (hst_frx_state(&h->frx) != HST_FRX_DATA) RC.left_data = 1;
        else if ((int)h->frx.code != RC.last_rx) {
            if (RC.nrx < NRC) { RC.rx_ms[RC.nrx] = now_ms; RC.rx_code[RC.nrx] = h->frx.code; RC.rx_trained[RC.nrx] = RC.left_data; RC.nrx++; }
            if (verbose) printf("  (%ld ms: the forward receiver in data at code %d%s)\n", now_ms, (int)h->frx.code, RC.left_data ? ", trained" : "");
            RC.last_rx = h->frx.code; RC.left_data = 0;
        } else RC.left_data = 0;
    } else RC.last_rx = -1;
    /* T401 through a retrain: from the tick after DATA_STOPPED (the host's
     * line_stopped) to DATA_MOVING, never counted down, never expired */
    if (m && a->retraining && m->state == MNP_S_CONNECTED) {
        if (!RC.rt_on) { RC.rt_on = 1; RC.rt_t401 = m->t401; RC.rt_exp = m->t401_expiries; RC.rt_running += m->t401 > 0; }
        else {
            /* held: where it stood, or stopped by an LA (the back channel goes on) */
            int bad = !m->stopped || (m->t401 != RC.rt_t401 && m->t401 != 0) || m->t401_expiries != RC.rt_exp;
            RC.rt_ticks++; RC.rt_bad += bad;
            if (verbose && bad)
                printf("  (%ld ms: retraining, the endpoint stopped %d, T401 %d, %d at the start)\n", now_ms, m->stopped, m->t401, RC.rt_t401);
        }
    } else RC.rt_on = 0;
}
static int rc_ln_index(int code, int from) { int i; for (i = from; i < RC.nln; i++) if (RC.ln[i] == code) return i; return -1; }
/* the first RATES at or after ms with rx (rx_bps; 0 any) and tx (0 any) */
static int rates_at(long ms, int tx, int rx)
{
    int i;
    for (i = 0; i < O.nev; i++)
        if (O.ev[i] == V90M_EV_RATES && O.ev_ms[i] >= ms && (!tx || O.ev_tx[i] == tx) && (!rx || O.ev_rx[i] == rx)) return i;
    return -1;
}
static void rc_data_line(void)
{
    v90m_stats ss; v90m_ec_status es;
    v90m_get_stats(O.m, &ss);
    v90m_ec_get_status(O.ec, &es);
    printf("  retrains %u, reversals %u; LNs ours %d, last 0x%02X, the caller's last 0x%02X, violations %lu; data %ld to the caller, %ld to us, %ld wrong\n",
           ss.retrains, ss.reversals, RC.nln, es.attn_tx, es.attn_rx, es.violations, C.r, O.r, C.bad + O.bad);
}
/* the caller's data to us, unbounded: runs end on time */
static void rc_call(const hstcall_cfg *hc, const our_cfg *oc, long to_us, long to_hc, uint32_t seed)
{
    our_init(&O, oc);
    line_init(0, seed);
    cal_init_hst(hc, to_us, to_hc, seed);
    rv_init();
    run_start();
}
static int holding_back_data(void)
{
    answer_t *a = ans();
    return (a->phase == ANS_HST && a->u.hst.link.role == HST_ROLE_BACK && a->u.hst.rev == HST_REV_NONE
            && hst_frx_state(&a->u.hst.frx) == HST_FRX_DATA) || O.end_ms >= 0;
}

/* v90m_get_restarts (0.7.1): who began our retrains, a line for the log;
 * the split adds up to v90m_stats' */
static void restarts(v90m_restarts *r)
{
    v90m_stats ss;
    v90m_get_restarts(O.m, r);
    v90m_get_stats(O.m, &ss);
    printf("  restarts: retrains ours %u (host %u), far %u; renegotiations %u; the last %s\n", r->retrain_ours, r->retrain_host,
           r->retrain_far, r->reneg_ours + r->reneg_far, v90m_cause_name(r->last));
    CHECK_EQ_I(r->retrain_ours + r->retrain_far, ss.retrains);
    CHECK_EQ_I(r->reneg_ours + r->reneg_far, ss.renegotiations);
    CHECK(r->last == V90M_CAUSE_NONE || r->last_retrain);
}

/* up: holding forward, the caller's 0x34: our switch by marks 6 -> 4, no
 * retrain; then its reversal at 9600: we hold the back channel at 4 on a
 * good line, and every 10 s our 0x3R to the next agreed rate, 0x35 then
 * 0x36, each carried out by the caller's marks and followed by our
 * receiver without a retrain */
static void up(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t_back, t0;
    int i35, i36, ok_t35, ok_t36, e35, e36, k;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.force_kind = 0x30; hc.force_rate_code = 4; hc.force_rate_at_ms = 6000;
    printf("up: our switch %s to 9600 as holder; then holding back, 10 s good: our 0x35, then 0x36\n", R3_HOW);
    rc_call(&hc, &oc, 100000000L, 2048, 2201u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    t_back = now_ms;
    if (verbose) printf("  (holding the back channel in data at %ld ms)\n", t_back);
    run_ms(t_back + 32000L, ended);
    printf("  our switches by marks %d: %d to %d; our trainings %d; switches %d\n", RC.nmk, RC.nmk ? RC.mk_from[0] : 0,
           RC.nmk ? RC.mk_to[0] : 0, RC.ntr, RV.n);
#if HST_3R_TRAINS
    {
        int k, kt = -1;
        for (k = 0; k < RC.ntr; k++) if (RC.tr_ms[k] >= 6000 && RC.tr_code[k] == 4 && kt < 0) kt = k;
        bound("holding forward, the caller's 0x34: our short training at 9600 (HST_3R_TRAINS), RATES tx 9600",
              RC.nmk == 0 && kt >= 0 && RC.tr_code[kt] == 4 && RC.tr_len[kt] == EXP_OURS(4) && rates_at(RC.tr_ms[kt], 9600, 0) >= 0);
    }
#else
    bound("holding forward, the caller's 0x34: our switch by marks, 14400 to 9600, RATES tx 9600",
          RC.nmk == 1 && RC.mk_from[0] == 6 && RC.mk_to[0] == 4 && rates_at(RC.mk_ms[0], 9600, 0) >= 0);
#endif
    bound("then its reversal: we hold the back channel at 9600", RV.n == 1 && RV.to[0] == HST_ROLE_BACK && rates_at(RV.sw[0], 0, 9600) >= 0);
    i35 = rc_ln_index(0x35, 0); i36 = rc_ln_index(0x36, i35 < 0 ? 0 : i35);
    printf("  our LNs %d: 0x35 %s, 0x36 %s\n", RC.nln, i35 >= 0 ? "sent" : "not sent", i36 >= 0 ? "sent" : "not sent");
    /* the epochs: the reversal's (the receiver in data), then each switch's */
    e35 = -1; e36 = -1;
    for (k = 0; k < RC.nep; k++) {
        if (RC.ep_ms[k] <= t_back + 1) e35 = k;
        if (i35 >= 0 && RC.ep_ms[k] > RC.ln_ms[i35] && e36 < 0) e36 = k;
    }
    t0 = e35 >= 0 ? RC.ep_ms[e35] : -1;
    ok_t35 = i35 >= 0 && t0 >= 0 && RC.ln_ms[i35] - t0 >= 10000 && RC.ln_ms[i35] - t0 <= 10050;
    ok_t36 = i36 >= 0 && e36 >= 0 && RC.ln_ms[i36] - RC.ep_ms[e36] >= 10000 && RC.ln_ms[i36] - RC.ep_ms[e36] <= 10050;
    if (verbose) printf("  (0x35 at %ld, %ld ms after the reversal's epoch; 0x36 at %ld, %ld after 0x35's)\n",
                        i35 >= 0 ? RC.ln_ms[i35] : -1L, i35 >= 0 && t0 >= 0 ? RC.ln_ms[i35] - t0 : -1L,
                        i36 >= 0 ? RC.ln_ms[i36] : -1L, i36 >= 0 && e36 >= 0 ? RC.ln_ms[i36] - RC.ep_ms[e36] : -1L);
    bound("our 0x35 10 s after the receiver came into data, our first LN", ok_t35 && i35 == 0);
    bound("our 0x36 10 s after the switch to 12000 was in", ok_t36 && i36 == 1);
    bound(HST_3R_TRAINS ? "the receiver retrained at 12000, then 14400; RATES rx 12000, rx 14400"
                        : "the receiver switched by marks to 12000, then 14400, untrained; RATES rx 12000, rx 14400",
          RC.nrx == 3 && RC.rx_code[0] == 4 && RC.rx_code[1] == 5 && RC.rx_code[2] == 6
          && RC.rx_trained[1] == HST_3R_TRAINS && RC.rx_trained[2] == HST_3R_TRAINS
          && i35 >= 0 && rates_at(RC.ln_ms[i35], 0, 12000) >= 0 && i36 >= 0 && rates_at(RC.ln_ms[i36], 0, 14400) >= 0);
    rc_data_line();
    bound(HST_3R_TRAINS ? "data stopped for each of the three changes (trainings), not otherwise"
                        : "data never stopped after the post-agreement retrain",
          count_ev(V90M_EV_DATA_STOPPED, moved_index()) == 3 * HST_3R_TRAINS);
    bound("no more LNs (14400 is the top); the data both ways intact, ours all in", RC.nln == 2 && C.bad == 0 && O.bad == 0
          && C.r == O.to_send && O.r > 20000 && O.end_ms < 0);
    {
        /* the post-agreement retrain ours; with HST_3R_TRAINS, the
         * caller's 0x34 the far end's, our 0x35 and 0x36 ours (upshifts) */
        v90m_restarts r;
        restarts(&r);
        bound(HST_3R_TRAINS ? "restarts: ours 3, the far end's 1 (its 0x34); the last ours" : "restarts: ours 1, none the far end's",
              r.retrain_ours == (HST_3R_TRAINS ? 3u : 1u) && r.retrain_far == (HST_3R_TRAINS ? 1u : 0u) && r.retrain_host == 0
              && r.last == V90M_CAUSE_OURS);
    }
}

/* down: holding back at 14400, frame errors (a bit of what we receive
 * turned over now and then): 10 of them, then nothing for 11 s, no
 * downshift (the window opened by the first has closed); then 15 in a new
 * window: our 0x25, the caller's short training at 12000, a retrain
 * (DATA_STOPPED, DATA_MOVING, retrains + 1); our next LN, 0x36, no sooner
 * than 10 s after the 0x25 */
static void down(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    mnp_t *m;
    unsigned long b0, b1;
    long t_a, t_b, t_first = -1;
    int i25, i36, n0, ok;
    v90m_stats ss;
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    printf("down: holding back at 14400, 15 frame errors in 10 s: our 0x25\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2202u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 2000, ended);
    m = our_mnp();
    /* 10 frame errors, then a pause */
    b0 = m->rx_bad; t_a = now_ms;
    O.flip_every = 1999;
    while (now_ms < t_a + 20000 && m->rx_bad < b0 + 10 && O.end_ms < 0) run_ms(now_ms + 1, NULL);
    O.flip_every = 0;
    if (verbose) printf("  (%lu frame errors from %ld to %ld ms)\n", m->rx_bad - b0, t_a, now_ms);
    run_ms(now_ms + 11000, ended);
    n0 = RC.nln;
    bound("10 frame errors, then 11 s: no LN", n0 == 0 && m->rx_bad - b0 >= 10 && m->rx_bad - b0 <= 11);
    /* again until our LN */
    b1 = m->rx_bad; t_b = now_ms;
    O.flip_every = 1999;
    while (now_ms < t_b + 20000 && RC.nln == n0 && O.end_ms < 0) {
        run_ms(now_ms + 1, NULL);
        if (t_first < 0 && m->rx_bad > b1) t_first = now_ms;
    }
    O.flip_every = 0;
    i25 = rc_ln_index(0x25, 0);
    printf("  then frame errors until our LN: %lu; our first LN 0x%02X\n", RC.nln ? RC.ln_bad[0] - b1 : 0UL, RC.nln ? RC.ln[0] : 0);
    if (verbose) printf("  (the first at %ld ms, our LN at %ld)\n", t_first, RC.nln ? RC.ln_ms[0] : -1L);
    bound("15 frame errors within 10 s of the first: our 0x25", i25 == 0 && RC.ln_bad[0] - b1 == 15 && RC.ln_ms[0] - t_first <= 10000);
    n0 = O.nev;
    run_ms(now_ms + 30000, ended);
    v90m_get_stats(O.m, &ss);
    i36 = rc_ln_index(0x36, 1);
    ok = i25 == 0 && index_of(V90M_EV_DATA_STOPPED, n0) >= 0 && index_of(V90M_EV_DATA_MOVING, index_of(V90M_EV_DATA_STOPPED, n0)) >= 0;
    bound("the caller's training at 12000: a retrain, DATA_STOPPED then DATA_MOVING, RATES rx 12000, retrains 2",
          ok && RC.nrx >= 2 && RC.rx_code[1] == 5 && RC.rx_trained[1] && rates_at(RC.ln_ms[0], 0, 12000) >= 0 && ss.retrains == 2);
    if (verbose) printf("  (0x36 at %ld, %ld ms after the 0x25)\n", i36 >= 0 ? RC.ln_ms[i36] : -1L, i36 >= 0 ? RC.ln_ms[i36] - RC.ln_ms[0] : -1L);
    bound("our next LN 0x36, no sooner than 10 s after the downshift; back at 14400 by marks",
          i36 == 1 && RC.ln_ms[1] - RC.ln_ms[0] >= 10000 && RC.nrx == 3 && RC.rx_code[2] == 6 && !RC.rx_trained[2]);
    {
        v90m_restarts r;
        restarts(&r);
        bound("restarts: our 0x25 ours for the receiver's errors, the last; none the far end's",
              r.retrain_ours == 2 && r.retrain_far == 0 && r.retrain_host == 0 && r.last == V90M_CAUSE_RX_ERRORS);
    }
    rc_data_line();
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r > 20000 && O.end_ms < 0);
}

/* retrain_by_2R: holding forward at 14400, the caller's 0x25: our short
 * training at 12000 once our LNA has gone, a retrain (DATA_STOPPED,
 * DATA_MOVING, retrains + 1, RATES tx 12000), MNP's T401 held through it */
static void retrain_by_2R(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    int n0, i1, i2, k = -1, i;
    hc_defaults(&hc);
    hc.force_kind = 0x20; hc.force_rate_code = 5; hc.force_rate_at_ms = 12000;
    printf("retrain_by_2R: holding forward, the caller's 0x25: our short training at 12000\n");
    rc_call(&hc, &oc, 512, 100000000L, 2203u);
    run_ms(11900, ended);
    n0 = O.nev;
    run_ms(now_ms + 15000, ended);
    v90m_get_stats(O.m, &ss);
    i1 = index_of(V90M_EV_DATA_STOPPED, n0); i2 = i1 < 0 ? -1 : index_of(V90M_EV_DATA_MOVING, i1);
    for (i = 0; i < RC.ntr; i++) if (RC.tr_ms[i] >= 11900) { k = i; break; }
    printf("  our trainings after 12 s: %d, code %d, S3 %d; retrains %u\n", k >= 0 ? RC.ntr - k : 0, k >= 0 ? RC.tr_code[k] : 0,
           k >= 0 ? RC.tr_len[k] : 0, ss.retrains);
    if (verbose) printf("  (training at %ld ms; STOPPED %ld, MOVING %ld; T401 over %ld ticks, %ld moved, running at the stop %ld)\n",
                        k >= 0 ? RC.tr_ms[k] : -1L, i1 >= 0 ? O.ev_ms[i1] : -1L, i2 >= 0 ? O.ev_ms[i2] : -1L, RC.rt_ticks, RC.rt_bad, RC.rt_running);
    bound("one training at 12000", k >= 0 && RC.ntr - k == 1 && RC.tr_code[k] == 5 && RC.tr_len[k] == EXP_OURS(5));
    bound("a retrain: DATA_STOPPED, then DATA_MOVING at tx 12000; retrains 2", i1 >= 0 && i2 > i1 && O.ev_tx[i2] == 12000 && ss.retrains == 2);
    bound("MNP's T401 held through both retrains (running at this one's start)", RC.rt_ticks > 0 && RC.rt_bad == 0 && RC.rt_running >= 1);
    bound("the caller's receiver in data at 12000", HC.frx.state == HC_FRX_DATA && HC.frx.d.code == 5);
    {
        v90m_restarts r;
        restarts(&r);
        bound("restarts: the caller's 0x25 the far end's, the last; ours 1 (after MNP's agreement)",
              r.retrain_ours == 1 && r.retrain_far == 1 && r.retrain_host == 0 && r.last == V90M_CAUSE_FAR);
    }
    rc_data_line();
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && O.r == C.to_send && C.r > 8000 && O.end_ms < 0);
}

/* rc_lna_hold (the bench, a2eceec calls 3 and 4, [REC]): holding forward
 * at 14400, the Courier's 0x24: our LNA, 20 ms of ones, our training at
 * 9600; three times of three it asked again with the same N(SA) (it never
 * had that LNA), its receiver did not follow, and none of our LTs got
 * through. Here the caller's receiver holds its bits 40 ms (hstcall
 * rx_hold_ms) and loses what it holds at a training: our LNA to its 0x24
 * must have ones enough after it. Checked: one LN of the caller's, our one
 * training at 9600, its receiver in data at 9600, the data intact */
static void rc_lna_hold(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    int k = -1, i;
    hc_defaults(&hc);
    hc.ln_nsa_fixed = 1; hc.rx_hold_ms = 40;
    hc.force_kind = 0x20; hc.force_rate_code = 4; hc.force_rate_at_ms = 12000;
    printf("rc_lna_hold: holding forward at 14400, the caller's 0x24, its decoder 40 ms long\n");
    rc_call(&hc, &oc, 512, 100000000L, 2213u);
    run_ms(11900, ended);
    run_ms(now_ms + 15000, ended);
    v90m_get_stats(O.m, &ss);
    for (i = 0; i < RC.ntr; i++) if (RC.tr_ms[i] >= 11900) { k = i; break; }
    printf("  our trainings after 12 s: %d, code %d; the caller's LNs sent %d; its receiver code %d, state %d; retrains %u\n",
           k >= 0 ? RC.ntr - k : 0, k >= 0 ? RC.tr_code[k] : 0, HC.mnp.ln_tries, HC.frx.d.code, HC.frx.state, ss.retrains);
    bound("one training of ours at 9600, the caller's LN once", k >= 0 && RC.ntr - k == 1 && RC.tr_code[k] == 4 && HC.mnp.ln_tries == 1);
    bound("the caller's receiver in data at 9600", HC.frx.state == HC_FRX_DATA && HC.frx.d.code == 4);
    rc_data_line();
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r > 4000 && O.end_ms < 0);
}

/* max_up: max_up_bps 9600. The caller's reversal at 14400 (0x16): our LNA,
 * its training, then our 0x24 and its training at 9600; its 0x36 later:
 * an LNA, a count (violations), our 0x24 again */
static void max_up(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    int i1, i2, ok, k, hi = 0;
    oc.max_up = 9600;
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    hc.force_more[0].kind = 0x30; hc.force_more[0].code = 6; hc.force_more[0].at_ms = 30000;
    printf("max_up: max_up_bps 9600; the caller's 0x16, then its 0x36\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2204u);
    C.after_fwd = 1;
    run_ms(29000, ended);
    i1 = rc_ln_index(0x24, 0);
    bound("the caller's 0x16 granted: we hold back at 14400 (RATES rx 14400)", RV.n == 1 && RV.to[0] == HST_ROLE_BACK && rates_at(RV.sw[0], 0, 14400) >= 0);
    if (verbose) printf("  (switch at %ld ms; epochs:%s", RV.sw[0], RC.nep ? "" : " none");
    if (verbose) { for (k = 0; k < RC.nep; k++) printf(" %ld", RC.ep_ms[k]); printf("; our 0x24 at %ld)\n", i1 >= 0 ? RC.ln_ms[i1] : -1L); }
    ok = i1 == 0 && RC.nep >= 1 && RC.ln_ms[i1] >= RC.ep_ms[0] && RC.ln_ms[i1] - RC.ep_ms[0] <= 100;
    bound("once its training is in, our 0x24, our first LN", ok);
    bound("its training at 9600: our receiver in data there, RATES rx 9600", RC.nrx >= 2 && RC.rx_code[0] == 6 && RC.rx_code[1] == 4
          && RC.rx_trained[1] && rates_at(RV.sw[0] + 1, 0, 9600) >= 0);
    run_ms(45000, ended);
    v90m_ec_get_status(O.ec, &es);
    i2 = rc_ln_index(0x24, i1 + 1);
    for (k = 2; k < RC.nrx; k++) hi |= RC.rx_code[k] != 4;
    printf("  the caller's last LN 0x%02X; violations %lu; our LNs %d\n", es.attn_rx, es.violations, RC.nln);
    bound("its 0x36: an LNA, a count, our 0x24 again; never above 9600", es.attn_rx == 0x36 && es.violations == 1 && i2 == 1
          && RC.nln == 2 && !hi && RC.rx_code[RC.nrx - 1] == 4);
    rc_data_line();
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r > 10000 && O.end_ms < 0);
}

/* recovery: holding forward, nothing acknowledged while the caller's back
 * channel goes on; 2 x T401 on (within 1 s more), our short training at
 * the rate in force, a retrain, the data moving again. The default
 * profile: at 14400 the caller's 0x35, which it carries out by a training
 * and listens for one (BinModem's way) where we switch by marks to 12000.
 * HST_3R_TRAINS (the BinModem profile, where we train for a 0x3R too):
 * the caller's receiver drops out of data at 14400 (hc_frx_relisten) */
static void recovery(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    mnp_t *m;
    int t401 = 0, n0, i1, i2, k = -1, i, n_tr, code = HST_3R_TRAINS ? 6 : 5;
    long d = -1, c_at, o_at, t_stall = -1;
    hc_defaults(&hc);
#if HST_3R_TRAINS
    printf("recovery: the caller's receiver drops out of data; 2 x T401: our short training\n");
#else
    hc.retrain_3r = 1; hc.force_kind = 0x30; hc.force_rate_code = 5; hc.force_rate_at_ms = 12000;
    printf("recovery: the caller expects a training where we switch by marks; 2 x T401: our short training\n");
#endif
    rc_call(&hc, &oc, 100000000L, 100000000L, 2205u);
    run_ms(11900, ended);
    m = our_mnp();
    n0 = O.nev;
#if HST_3R_TRAINS
    run_ms(12000, ended);
    hc_frx_relisten(&HC.frx);
    t_stall = now_ms;
#else
    while (now_ms < 30000 && RC.nmk == 0 && O.end_ms < 0) run_ms(now_ms + 1, NULL);
    if (RC.nmk) t_stall = RC.mk_ms[0];
#endif
    t401 = m ? m->t401_ms : 0;
    /* to 1 s after our next training, then 10 s more: the data moving again */
    n_tr = RC.ntr;
    while (now_ms < 60000 && RC.ntr == n_tr && O.end_ms < 0) run_ms(now_ms + 1, NULL);
    run_ms(now_ms + 1000, ended);
    c_at = C.r; o_at = O.r;
    run_ms(now_ms + 10000, ended);
    v90m_get_stats(O.m, &ss);
    for (i = 0; i < RC.ntr; i++) if (t_stall >= 0 && RC.tr_ms[i] >= t_stall) { k = i; break; }
    if (k >= 0) d = RC.tr_ms[k] - t_stall;
    i1 = index_of(V90M_EV_DATA_STOPPED, n0); i2 = i1 < 0 ? -1 : index_of(V90M_EV_DATA_MOVING, i1);
#if HST_3R_TRAINS
    printf("  our switches by marks %d; then our trainings %d, code %d, S3 %d\n", RC.nmk,
           k >= 0 ? RC.ntr - k : 0, k >= 0 ? RC.tr_code[k] : 0, k >= 0 ? RC.tr_len[k] : 0);
    if (verbose) printf("  (the caller's receiver out at %ld ms, our training %ld ms later; T401 %d ms)\n", t_stall, d, t401);
    bound("no switch, no retrain until then", RC.nmk == 0 && (i1 < 0 || O.ev_ms[i1] > t_stall + 1000));
#else
    printf("  our switch by marks: %d to %d; then our trainings %d, code %d, S3 %d\n", RC.nmk ? RC.mk_from[0] : 0, RC.nmk ? RC.mk_to[0] : 0,
           k >= 0 ? RC.ntr - k : 0, k >= 0 ? RC.tr_code[k] : 0, k >= 0 ? RC.tr_len[k] : 0);
    if (verbose) printf("  (marks at %ld ms, our training %ld ms later; T401 %d ms)\n", t_stall, d, t401);
    bound("the caller's 0x35: our switch by marks to 12000, no retrain there", RC.nmk == 1 && RC.mk_from[0] == 6 && RC.mk_to[0] == 5
          && (i1 < 0 || O.ev_ms[i1] > RC.mk_ms[0] + 1000));
#endif
    bound(HST_3R_TRAINS ? "2 x T401 on (within 1 s more), our short training at 14400"
                        : "2 x T401 on (within 1 s more), our short training at 12000",
          k >= 0 && RC.ntr - k == 1 && RC.tr_code[k] == code
          && RC.tr_len[k] == EXP_OURS(code) && t401 > 0 && d >= 2 * t401 && d <= 2 * t401 + 1000);
    bound(HST_3R_TRAINS ? "a retrain: DATA_STOPPED, DATA_MOVING; retrains 2; the caller's receiver at 14400"
                        : "a retrain: DATA_STOPPED, DATA_MOVING; retrains 2; the caller's receiver at 12000",
          i1 >= 0 && i2 > i1 && ss.retrains == 2 && HC.frx.state == HC_FRX_DATA && HC.frx.d.code == code);
    rc_data_line();
    if (verbose) printf("  (then in 10 s: %ld octets to the caller, %ld to us)\n", C.r - c_at, O.r - o_at);
    bound("the data both ways intact, and moving again", C.bad == 0 && O.bad == 0 && C.r - c_at > 2000 && O.r - o_at > 200 && O.end_ms < 0);
}

/* fallback (Task 16's): holding back at 12000, the forward channel at our
 * input falls to 15 dB SNR, where trainings at 9600 fail: the policy ends
 * at 7200 (frame errors and failed retrains), in data there, and stays:
 * no retrain, no LN in the last 15 s. The line's seed is picked: at 15 dB a
 * short training at 7200 often fails 3 times in a row, and the policy then
 * goes on to 4800, for the training and not for the policy */
static void fallback(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss0, ss;
    answer_t *a;
    long t_deg, n_ln, t_last, t_stop = -1;
    int k;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.rates = (uint8_t)rates_mask(5); hc.no_lna_rate = 1;   /* a Courier: no LNA for a 0x2R/0x3R, V(RA) kept, each repeat carried out ([REC]) */
    oc.opts |= V90M_OPT_HST_FULL_LEVEL;   /* the seed below was picked at the configured level (an edge case) */
    printf("fallback: holding back at 12000, the line at 15 dB SNR: down to 7200, and staying there\n");
    /* seed 2215: the 15 dB line sits at the 7200 / 4800 edge, and the outcome
     * turns on the noise: of the seeds 2205 to 2230, 13 end at 7200 */
    rc_call(&hc, &oc, 100000000L, 2048, 2215u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    xn_meas = 1;
    run_ms(now_ms + 1000, ended);
    xn_meas = 0;
    xn_rms = sqrt(xn_pw / (xn_n ? xn_n : 1)) * pow(10, -15.0 / 20);
    t_deg = now_ms;
    v90m_get_stats(O.m, &ss0);
    run_ms(t_deg + 45000L, ended);
    v90m_get_stats(O.m, &ss);
    a = ans();
    n_ln = 0; t_last = -1;
    for (k = 0; k < RC.nln; k++) { n_ln++; t_last = RC.ln_ms[k]; }
    printf("  our LNs %ld:", n_ln);
    for (k = 0; k < RC.nln; k++) printf(" 0x%02X", RC.ln[k]);
    printf("; retrains %u\n", ss.retrains - ss0.retrains);
    if (verbose) { printf("  (LNs at"); for (k = 0; k < RC.nln; k++) printf(" %ld", RC.ln_ms[k] - t_deg); printf(" ms after the noise)\n"); }
    bound("in data at 7200, holding back", a->phase == ANS_HST && a->u.hst.link.role == HST_ROLE_BACK
          && hst_frx_state(&a->u.hst.frx) == HST_FRX_DATA && a->u.hst.frx.code == 3 && a->rx_bitrate == 7200);
    for (k = 0; k < O.nev; k++) if (O.ev[k] == V90M_EV_DATA_STOPPED) t_stop = O.ev_ms[k];
    bound("no loop: at most HST_RC_FAILS retrains a rate (a Courier carries out each), none and no LN in the last 15 s", ss.retrains - ss0.retrains <= 3 * HST_RC_FAILS && n_ln <= 10
          && t_last >= 0 && t_last < t_deg + 30000 && t_stop < t_deg + 30000);
    rc_data_line();
    bound("the data intact", C.bad == 0 && O.bad == 0 && O.end_ms < 0);
}

/* ===================== retrain, watchdogs, cleardown, end codes (Task 23) ===================== */
/* the largest of our transmitted samples over the last ms ms */
static int tx_peak(long ms)
{
    long s;
    int m = 0;
    for (s = nsamp - ms * 8; s < nsamp; s++) { int v = txq[s & (TXQ - 1)]; if (v < 0) v = -v; if (v > m) m = v; }
    return m;
}
/* the caller's trainings from ms on */
static int htr_from(long ms, int code)
{
    int k, n = 0;
    for (k = 0; k < RC.nhtr; k++) n += RC.htr_ms[k] >= ms && (!code || RC.htr_code[k] == code);
    return n;
}

/* retrain_back: holding the back channel at 14400, v90m_retrain: our 0x26
 * (the rate in force), the caller's short training at 14400, a retrain
 * (DATA_STOPPED, DATA_MOVING at rx 14400, retrains 2); one at a time
 * (V90M_ESTATE while it is pending) */
static void retrain_back(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    long t0;
    int n0, i1, i2;
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    printf("retrain_back: holding the back channel at 14400, v90m_retrain: our 0x26\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2301u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 2000, ended);
    n0 = O.nev; t0 = now_ms;
    CHECK_EQ_I(v90m_retrain(O.m), V90M_OK);
    CHECK_EQ_I(v90m_retrain(O.m), V90M_ESTATE);
    run_ms(now_ms + 10000, ended);
    v90m_get_stats(O.m, &ss);
    i1 = index_of(V90M_EV_DATA_STOPPED, n0); i2 = i1 < 0 ? -1 : index_of(V90M_EV_DATA_MOVING, i1);
    rc_data_line();
    if (verbose) printf("  (v90m_retrain at %ld ms; our LN at %ld; STOPPED %ld, MOVING %ld)\n", t0, RC.nln ? RC.ln_ms[0] : -1L,
                        i1 >= 0 ? O.ev_ms[i1] : -1L, i2 >= 0 ? O.ev_ms[i2] : -1L);
    bound("our 0x26 at once, our only LN", RC.nln == 1 && RC.ln[0] == 0x26 && RC.ln_ms[0] - t0 <= 2);
    bound("the caller's training at 14400: DATA_STOPPED, then DATA_MOVING at rx 14400; retrains 2",
          htr_from(t0, 6) == 1 && htr_from(t0, 0) == 1 && i1 >= 0 && i2 > i1 && O.ev_rx[i2] == 14400 && ss.retrains == 2);
    {
        v90m_restarts r;
        restarts(&r);
        bound("restarts: our 0x26 the host's, the last; none the far end's",
              r.retrain_ours == 2 && r.retrain_host == 1 && r.retrain_far == 0 && r.last == V90M_CAUSE_HOST);
    }
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r > 4000 && O.end_ms < 0);
}

/* tone_retrain (hst-facts `Rate changes`, [IM]): holding forward, the
 * caller has lost our signal and asks for a training without a frame: 100 ms
 * of a plain tone on the back channel, half the symbol rate above its
 * carrier (or below it, [OURS]), at 450 and at 300 bit/s: one training of
 * ours at the rate in force, a retrain the far end's, data whole */
static void tone_retrain(void)
{
    int c;
    for (c = 0; c < 4; c++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        v90m_stats ss;
        v90m_restarts r;
        int n0, i1, i2, k, i;
        hc_defaults(&hc);
        if (c & 1) hc.back_bps = hc.start_bps = 300;
        hc.tone_at_ms = 14000; hc.tone_below = c >> 1;
        printf("tone_retrain: holding forward, the back channel at %d, the caller's tone %s its carrier\n",
               c & 1 ? 300 : 450, c >> 1 ? "below" : "above");
        rc_call(&hc, &oc, 512, 100000000L, 2210u + (uint32_t)c);
        run_ms(13900, ended);
        n0 = O.nev; k = RC.ntr;
        run_ms(now_ms + 15000, ended);
        v90m_get_stats(O.m, &ss);
        restarts(&r);
        i1 = index_of(V90M_EV_DATA_STOPPED, n0); i2 = i1 < 0 ? -1 : index_of(V90M_EV_DATA_MOVING, i1);
        i = RC.ntr > k ? k : -1;
        printf("  our trainings from the tone on: %d, code %d, TRN %d; our back lane %d\n", RC.ntr - k,
               i >= 0 ? RC.tr_code[i] : 0, i >= 0 ? RC.tr_len[i] : 0, ans()->u.hst.lane ? 300 : 450);
        if (verbose) printf("  (training at %ld ms, STOPPED %ld, MOVING %ld)\n", i >= 0 ? RC.tr_ms[i] : -1L,
                            i1 >= 0 ? O.ev_ms[i1] : -1L, i2 >= 0 ? O.ev_ms[i2] : -1L);
        bound("one training at 14400, begun within 100 ms of the tone's 100 ms",
              RC.ntr - k == 1 && RC.tr_code[i] == 6 && RC.tr_len[i] == EXP_OURS(6) && RC.tr_ms[i] >= 14000 && RC.tr_ms[i] <= 14200);
        bound("a retrain, the far end's: DATA_STOPPED, then DATA_MOVING", i1 >= 0 && i2 > i1 && ss.retrains == 2
              && r.retrain_far == 1 && r.last == V90M_CAUSE_FAR);
        bound("the caller's receiver in data at 14400", HC.frx.state == HC_FRX_DATA && HC.frx.d.code == 6);
        rc_data_line();
        bound("the data both ways intact", C.bad == 0 && O.bad == 0 && O.r == C.to_send && C.r > (c & 1 ? 3000 : 8000) && O.end_ms < 0);
    }
}

/* retrain_no_lna (the bench, 072280f calls 1 and 6, and every call since
 * 5a751bb where the Courier held forward, [REC]): our 0x2R holding back;
 * the Courier carried it out (its training at R) but sent no LNA, so our
 * LN stayed out: sent again every T401 (some 11 s) for the rest of the
 * call, each time another training of its (1.3 s of data stopped), and no
 * attention of ours (our reversal request) could go. Here the caller
 * (hstcall no_lna_rate) acts on each 0x2R and never acknowledges one: the
 * holder's training for our LN is its acknowledgement. Checked over 40 s:
 * one LN of ours, one training of the caller's, none outstanding after */
static void retrain_no_lna(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t0;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.no_lna_rate = 1;
    printf("retrain_no_lna: holding back, our 0x26 carried out with no LNA\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2302u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 2000, ended);
    t0 = now_ms;
    CHECK_EQ_I(v90m_retrain(O.m), V90M_OK);
    run_ms(now_ms + 40000, ended);
    printf("  our LNs %d (0x%02X); the caller's trainings %d; our LN outstanding %d\n", RC.nln, RC.nln ? RC.ln[0] : 0,
           htr_from(t0, 0), v90m__ec(O.ec)->l.mnp.ln_code >= 0);
    bound("our 0x26 once, the caller's one training, nothing outstanding",
          RC.nln == 1 && RC.ln[0] == 0x26 && htr_from(t0, 0) == 1 && v90m__ec(O.ec)->l.mnp.ln_code < 0);
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && O.end_ms < 0);
}

/* retrain_no_lna_rev (the bench, 32c9f41 call 2, [REC]): holding back,
 * our 0x35 and 0x25 carried out with no LNA, then our backlog: our 0x15
 * went one N(SA) past the Courier's V(RA), which it keeps on a 0x2R or
 * 0x3R, and it ignored it, ten times in 104 s, while our LTs waited
 * (a PPP round trip over 3 s: IPCP restarted, 24 of 60 pings lost).
 * Here the caller (hstcall no_lna_rate) keeps V(RA) on our 0x26 and
 * ignores an LN ahead of it: our 0x1R after the 0x26 must be granted */
static void retrain_no_lna_rev(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t0, t_rev = -1;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.no_lna_rate = 1;
    printf("retrain_no_lna_rev: holding back, our 0x26 carried out with no LNA, then our 0x1R\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2311u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 2000, ended);
    CHECK_EQ_I(v90m_retrain(O.m), V90M_OK);
    run_ms(now_ms + 8000, ended);
    t0 = now_ms;
    O.to_send += 4096;                                   /* our backlog: our 0x1R */
    while (now_ms < t0 + 30000L && O.end_ms < 0 && t_rev < 0) {
        run_ms(now_ms + 1, NULL);
        if (ans()->u.hst.link.role == HST_ROLE_FWD) t_rev = now_ms;
    }
    printf("  our LNs %d (", RC.nln);
    { int i; for (i = 0; i < RC.nln; i++) printf(" %02X", RC.ln[i]); }
    printf(" ); the forward channel ours %ld ms after the backlog, at code %d\n", t_rev >= 0 ? t_rev - t0 : -1L,
           ans()->u.hst.code);
    bound("our 0x1R granted within 8 s of the backlog", t_rev >= 0 && t_rev - t0 <= 8000);
    run_ms(now_ms + 60000L, ended);
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && O.end_ms < 0);
}

/* retrain_untaken (the final review's m2): holding back at 14400, our
 * backlog: our 0x1R, which the caller never receives (hstcall drop_ln: no
 * LNA), so it stays out; then v90m_retrain: our 0x26 waits for the
 * endpoint, which takes no request while that LN is out. Untaken
 * HST_RC_UNTAKEN_MS it counts as a failed retrain (asked again, as
 * failed() does), so the policy moves on: V90M_END_RETRAIN_FAILED after
 * HST_RC_FAILS of them at each agreed rate (5 x 3 x 3 s), long before the
 * 0x1R's N400 x T401 (some 2 min); the endpoint never sent a 0x2R */
static void retrain_untaken(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    mnp_t *m;
    long t0, t_fail = -1;
    int sent_2r = 0;
    v90m_state st;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.drop_ln = 1000;
    printf("retrain_untaken: holding back, our 0x1R never acknowledged, then v90m_retrain\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2305u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    O.to_send += 4096;                                   /* our backlog: our 0x1R */
    m = our_mnp();
    while (now_ms < 120000L && O.end_ms < 0 && !(m && m->ln_code == 0x16 && m->ln_tries > 0)) { run_ms(now_ms + 1, NULL); m = our_mnp(); }
    run_ms(now_ms + 200, ended);
    t0 = now_ms;
    CHECK_EQ_I(v90m_retrain(O.m), V90M_OK);
    while (now_ms < t0 + 120000L && O.end_ms < 0) {
        hst_t *h;
        run_ms(now_ms + 1, NULL);
        h = &ans()->u.hst;
        if (t_fail < 0 && h->fl_n > 0) t_fail = now_ms;
        if (m && (m->attn_tx >> 4) == 2) sent_2r = 1;
    }
    v90m_get_state(O.m, &st);
    printf("  our 0x1R out (tries %d); v90m_retrain's request untaken: counted failed %ld ms on; the end %d %ld ms on; a 0x2R of ours sent: %s\n",
           m ? m->ln_tries : -1, t_fail >= 0 ? t_fail - t0 : -1L, st.end, O.end_ms >= 0 ? O.end_ms - t0 : -1L, sent_2r ? "yes" : "no");
    bound("the untaken request a failed retrain HST_RC_UNTAKEN_MS on", t_fail >= 0 && t_fail - t0 >= HST_RC_UNTAKEN_MS && t_fail - t0 <= HST_RC_UNTAKEN_MS + 2);
    bound("V90M_END_RETRAIN_FAILED within 50 s, no 0x2R ever sent",
          st.end == V90M_END_RETRAIN_FAILED && O.end_ms - t0 <= 50000 && !sent_2r);
}

/* rev_ours_pending (audit 2 HST-B2): holding the back channel, our 0x1R
 * out, and before its LNA a change of ours asked (the host's
 * v90m_retrain: our 0x26, waiting in the mailbox). The LNA grants our
 * reversal: the caller has stopped its forward carrier for our training,
 * so the change pending is withdrawn and we switch at once (before, the
 * change blocked the switch: the forward channel taken back by the 5 s
 * watchdog, 5041 ms after the LNA, a retrain, the reversal counts apart) */
static void rev_ours_pending(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    v90m_stats ss;
    long t0, t_ask = -1, t_lna = -1, t_sw = -1;
    int nsw, r = -99;
    printf("rev_ours_pending: our 0x1R out, then v90m_retrain before its LNA\n");
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    our_init(&O, &oc);
    line_init(0, 505u);
    cal_init_hst(&hc, 2048, 2048, 505u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(300000L, data_done);
    nsw = RV.n;
    t0 = now_ms;
    O.to_send += 2048;                    /* our backlog: our 0x1R */
    while (now_ms < t0 + 60000L && O.end_ms < 0 && RV.n == nsw) {
        answer_t *a;
        run_ms(now_ms + 1, NULL);
        a = ans();
        v90m_ec_get_status(O.ec, &es);
        if (t_ask < 0 && a->u.hst.link.role == HST_ROLE_BACK && es.attn_tx == 0x16) { r = v90m_retrain(O.m); t_ask = now_ms; }
        if (t_ask >= 0 && t_lna < 0 && our_mnp()->ln_code != 0x16) t_lna = now_ms;   /* its LNA */
    }
    if (RV.n > nsw) t_sw = RV.sw[nsw];
    if (verbose) printf("  (our 0x1R out and v90m_retrain at %ld ms, its LNA at %ld, the switch at %ld)\n", t_ask, t_lna, t_sw);
    run_ms(now_ms + 300000L, data_done);
    v90m_get_stats(O.m, &ss);
    printf("  switches %d, v90m_retrain %d; reversals %u (the caller's %d); data %ld of %ld to the caller, %ld of %ld to us, %ld wrong\n",
           RV.n, r, ss.reversals, HC.reversals, C.r, O.to_send, O.r, C.to_send, C.bad + O.bad);
    bound("v90m_retrain taken while our 0x1R waits for its LNA", t_ask >= 0 && r == V90M_OK);
    bound("our reversal at its LNA, within 300 ms, not a take-back", t_lna >= 0 && t_sw >= t_lna && t_sw - t_lna < 300
          && RV.to[nsw] == HST_ROLE_FWD && !RV.took_back[nsw]);
    bound("the reversals counted alike at both ends", ss.reversals == 2 && HC.reversals == 2);
    bound("the data both ways, intact; the call up", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0 && O.end_ms < 0);
}

/* retrain_ignored: retrain_back against a caller that acknowledges our
 * 0x2R and never trains (hstcall ignore_2r, BinModem's way): each counts
 * as a failed retrain HST_RC_BOUND_MS on, HST_RC_FAILS at a rate then one
 * agreed rate lower, and at the lowest V90M_END_RETRAIN_FAILED; only 0x2R
 * of ours, never up, each rate tried HST_RC_FAILS times (the stale-0x3R
 * rule, rev_stale_3r, drops an 0x3R alone) */
static void retrain_ignored(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_state st;
    long t0;
    int k, n_at[7] = { 0 }, mono = 1, only2r = 1;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.ignore_2r = 1;
    printf("retrain_ignored: holding the back channel at 14400, v90m_retrain; the caller never trains for our 0x2R\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2302u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 2000, ended);
    t0 = now_ms;
    CHECK_EQ_I(v90m_retrain(O.m), V90M_OK);
    run_ms(now_ms + 150000L, ended);
    v90m_get_state(O.m, &st);
    for (k = 0; k < RC.nln; k++) {
        if (RC.ln_ms[k] < t0) continue;
        if ((RC.ln[k] & 0xF0) != 0x20) only2r = 0;
        else n_at[RC.ln[k] & 7]++;
        if (k > 0 && RC.ln_ms[k - 1] >= t0 && (RC.ln[k] & 15) > (RC.ln[k - 1] & 15)) mono = 0;
    }
    printf("  our LNs from the retrain: 0x26 %d, 0x25 %d, 0x24 %d, 0x23 %d, 0x22 %d; end %d%s\n",
           n_at[6], n_at[5], n_at[4], n_at[3], n_at[2], (int)st.end, O.end_ms >= 0 ? "" : " (still up)");
    if (verbose) printf("  (v90m_retrain at %ld ms, the end at %ld)\n", t0, O.end_ms);
    bound("only 0x2R of ours, never a rate up", only2r && mono);
    bound("each agreed rate HST_RC_FAILS times, 14400 down to 4800",
          n_at[6] == HST_RC_FAILS && n_at[5] == HST_RC_FAILS && n_at[4] == HST_RC_FAILS && n_at[3] == HST_RC_FAILS && n_at[2] == HST_RC_FAILS);
    bound("then V90M_END_RETRAIN_FAILED", O.end_ms >= 0 && st.end == V90M_END_RETRAIN_FAILED);
}

/* back_silent: the watchdogs. Holding the back channel, every carrier of
 * the caller's off: our 0x26 1 s on, the forward channel taken back 5 s
 * on (a retrain), V90M_END_LOST 5 s after that (ANS_ERR_HST_CARRIER); and
 * the caller gone at our switch to the back channel (its training never
 * comes): the forward channel taken back within 3 s, then LOST. Holding
 * the back channel, the caller gone, then a reorder tone (480 + 620 Hz,
 * -24 dBm0 each) from 3 s on, or white noise at -40 dBm0 from the drop:
 * power is not the far modem's signal, the same watchdogs, the same end
 * (audit 2 HST-B1: 61 s and V90M_END_RETRAIN_FAILED before). None stays
 * connected more than 12 s without a far signal */
static const char *const back_silent_what[4] = {
    "holding the back channel, the caller gone", "the caller gone at our switch to the back channel",
    "holding the back channel, the caller gone, a reorder tone 3 s on", "holding the back channel, the caller gone, white noise -40 dBm0"
};
static void back_silent(void)
{
    int k;
    for (k = 0; k < 4; k++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        long t_drop, d_ln = -1, d_back = -1, d_end;
        int i26, nsw;
        hc_defaults(&hc);
        hc.rev_backlog = 64;
        printf("back_silent: %s\n", back_silent_what[k]);
        rc_call(&hc, &oc, 100000000L, 2048, 2302u + (uint32_t)(k & 1));
        C.after_fwd = 1;
        if (k != 1) { run_ms(60000L, holding_back_data); run_ms(now_ms + 2000, ended); }
        else while (now_ms < 60000L && RV.n == 0 && O.end_ms < 0) run_ms(now_ms + 1, NULL);
        t_drop = now_ms; nsw = RV.n;
        HC.cfg.drop_at_ms = (int)HC.ms + 1;
        if (k == 2) { run_ms(now_ms + 3000, ended); tone_amp = v32line_rms(-24) * sqrt(2.0); }
        if (k == 3) xn_rms = v32line_rms(-40);
        run_ms(t_drop + 20000, ended);
        xn_rms = 0; tone_amp = 0;
        i26 = rc_ln_index(0x26, 0);
        if (i26 >= 0) d_ln = RC.ln_ms[i26] - t_drop;
        if (RV.n > nsw) d_back = RV.sw[nsw] - t_drop;
        d_end = O.end_ms - t_drop;
        printf("  the forward channel taken back %s; end %d (%s)\n", RV.n > nsw && RV.to[nsw] == HST_ROLE_FWD && RV.took_back[nsw] ? "yes" : "no",
               O.end, v90m_err_name(diag_err()));
        if (verbose) printf("  (the caller gone at %ld ms; our 0x26 %ld ms on, taken back %ld, ended %ld)\n", t_drop, d_ln, d_back, d_end);
        CHECK_EQ_I(O.end, V90M_END_LOST);
        CHECK(strcmp(v90m_err_name(diag_err()), "ANS_ERR_HST_CARRIER") == 0);
        if (k != 1) {
            if (k != 3) bound("our 0x26 1 s after the forward carrier went (+ its detection, < 100 ms)", d_ln >= 1000 && d_ln < 1100);
            bound("the forward channel taken back 5 s after it went", RV.n == nsw + 1 && RV.took_back[nsw] && d_back >= 5000 && d_back < 5100);
            bound("V90M_END_LOST 5 s after that (+ the back receivers' release, < 300 ms)", d_end >= 10000 && d_end < 10300);
        } else {
            bound("the forward channel taken back 3 s after the switch", RV.n == nsw + 1 && RV.took_back[nsw] && d_back >= 3000 && d_back < 3100);
            bound("V90M_END_LOST 5 s after that", d_end >= 8000 && d_end < 8300);
        }
        bound("connected without a far signal at most 12 s", d_end > 0 && d_end <= 12000);
    }
}

/* back_silent_pending: holding the back channel, the caller's carrier gone,
 * a change followed or asked is pending when the 1 s are up: our 0x2R at the
 * rate in force does not replace it (the carrier may be back within 5 s) */
static void back_silent_pending(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t_drop;
    hst_t *h;
    int n26, rc_before;
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    printf("back_silent_pending: the caller gone with a followed change pending at 1 s\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2306u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data); run_ms(now_ms + 2000, ended);
    t_drop = now_ms;
    HC.cfg.drop_at_ms = (int)HC.ms + 1;
    run_ms(t_drop + 500, ended);
    h = &ans()->u.hst;
    n26 = RC.nln;
    h->rc = HST_RC_FOLLOW; h->rc_order = 0x20 | ((h->code % 14) + 1); h->rct = 0; h->rc_st = HST_FRX_NOCARRIER;
    rc_before = h->rc_order;
    run_ms(t_drop + 1300, ended);
    bound("no 0x2R of ours at 1 s over the pending change", RC.nln == n26 && h->rc == HST_RC_FOLLOW && h->rc_order == rc_before);
}

/* retrain_failed: holding the back channel at 9600, the one rate agreed,
 * the line falls to 3 dB SNR: our 0x24, the caller's training, again and
 * again; 3 failed retrains within 10 s at the lowest agreed rate end the
 * call V90M_END_RETRAIN_FAILED (ANS_ERR_RETRAINS) */
static void retrain_failed(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t_deg;
    int k, only24 = 1;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.rates = 0x10; hc.no_lna_rate = 1;   /* a Courier: no LNA for a 0x2R/0x3R, V(RA) kept, each repeat carried out ([REC]) */
    printf("retrain_failed: holding the back channel at 9600, the one rate agreed; the line at 3 dB SNR\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2304u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    xn_meas = 1;
    run_ms(now_ms + 1000, ended);
    xn_meas = 0;
    xn_rms = sqrt(xn_pw / (xn_n ? xn_n : 1)) * pow(10, -3.0 / 20);
    t_deg = now_ms;
    run_ms(t_deg + 60000L, ended);
    for (k = 0; k < RC.nln; k++) only24 &= RC.ln[k] == 0x24;
    printf("  our LNs 0x24 only %d; the caller's trainings %d, at 9600 %d; end %d (%s)\n", only24, htr_from(t_deg, 0),
           htr_from(t_deg, 4), O.end, v90m_err_name(diag_err()));
    if (verbose) printf("  (the noise at %ld ms, the end %ld ms on)\n", t_deg, O.end_ms - t_deg);
    CHECK_EQ_I(O.end, V90M_END_RETRAIN_FAILED);
    CHECK(strcmp(v90m_err_name(diag_err()), "ANS_ERR_RETRAINS") == 0);
    bound("our 0x24 alone; the caller's trainings at 9600, three", RC.nln >= 1 && only24 && htr_from(t_deg, 0) == 3 && htr_from(t_deg, 4) == 3);
    bound("the end within 15 s of the noise", O.end_ms >= 0 && O.end_ms - t_deg <= 15000);
    bound("the data intact", C.bad == 0 && O.bad == 0);
}

/* far_ld: the caller's LD 255 (hstcall ld_at_ms), its carrier held
 * ld_hold_ms after it: holding the forward channel, 1 s: the call ends
 * V90M_END_CLEARDOWN_FAR when the back carrier goes (within 300 ms); 5 s:
 * 2 s after our endpoint had the LD; holding the back channel, 1 s: when
 * the forward carrier goes (within 100 ms). No error (an orderly end) */
static void far_ld(void)
{
    static const int hold[3] = { 1000, 5000, 1000 };
    int k;
    for (k = 0; k < 3; k++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        long t0, t_ld = -1;
        hc_defaults(&hc);
        if (k == 2) hc.rev_backlog = 64;
        hc.ld_hold_ms = hold[k];
        printf("far_ld: holding the %s channel, the caller's carrier held %d ms after its LD\n", k == 2 ? "back" : "forward", hold[k]);
        rc_call(&hc, &oc, k == 2 ? 100000000L : 2048, 2048, 2305u + (uint32_t)k);
        if (k == 2) { C.after_fwd = 1; run_ms(60000L, holding_back_data); }
        else run_ms(12000L, ended);
        run_ms(now_ms + 1000, ended);
        t0 = now_ms;
        HC.cfg.ld_at_ms = (int)HC.ms + 1;
        while (now_ms < t0 + 20000 && O.end_ms < 0) {
            run_ms(now_ms + 1, NULL);
            if (t_ld < 0 && ans()->phase == ANS_HST && ans()->u.hst.link.far_ld) t_ld = now_ms;
        }
        printf("  our endpoint had the LD: %s; end %d, error %d\n", t_ld >= 0 ? "yes" : "no", O.end, diag_err());
        if (verbose) printf("  (the LD asked at %ld ms, our endpoint had it at %ld, the caller's carriers off at %ld, ended %ld)\n",
                            t0, t_ld, C.drop_at, O.end_ms);
        CHECK_EQ_I(O.end, V90M_END_CLEARDOWN_FAR);
        CHECK_EQ_I(diag_err(), 0);
        if (k == 1) bound("2 s after our endpoint had the LD", t_ld >= 0 && O.end_ms - t_ld >= 2000 && O.end_ms - t_ld <= 2001);
        else bound(k ? "when the forward carrier went (within 100 ms)" : "when the back carrier went (within 300 ms)",
                   t_ld >= 0 && C.drop_at > t_ld && O.end_ms >= C.drop_at && O.end_ms - C.drop_at < (k ? 100 : 300));
    }
}

/* ours: v90m_ec_release (LD 255), v90m_ec_tx_busy 0 within 1 s, then
 * v90m_cleardown: V90M_END_CLEARDOWN_OURS within 200 ms (the LD's tail
 * out), then both our carriers silent; the caller has the LD; holding the
 * forward channel and holding the back one */
static void ours(void)
{
    int k;
    for (k = 0; k < 2; k++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        long t_rel, t_idle, t_clr;
        int pk;
        hc_defaults(&hc);
        if (k) hc.rev_backlog = 64;
        printf("ours: holding the %s channel: v90m_ec_release, then v90m_cleardown\n", k ? "back" : "forward");
        rc_call(&hc, &oc, k ? 100000000L : 2048, k ? 2048 : 100000000L, 2308u + (uint32_t)k);
        if (k) { C.after_fwd = 1; run_ms(60000L, holding_back_data); }
        else run_ms(12000L, ended);
        run_ms(now_ms + 1000, ended);
        t_rel = now_ms;
        if (verbose) printf("  (at the release: the caller's frames %d, bits %ld)\n", HC.mnp.rx_frames, HC.rx_bits);
        v90m_ec_release(O.ec);
        while (now_ms < t_rel + 2000 && v90m_ec_tx_busy(O.ec) > 0) run_ms(now_ms + 1, NULL);
        t_idle = now_ms;
        CHECK_EQ_I(v90m_cleardown(O.m), V90M_OK);
        t_clr = now_ms;
        run_ms(now_ms + 1000, NULL);
        pk = tx_peak(500);
        printf("  end %d, error %d; the caller had LD %d; our transmit's peak in the last 500 ms %d\n", O.end, diag_err(),
               HC.mnp.rx_ld_reason, pk);
        if (verbose) printf("  (released at %ld ms, tx_busy 0 at %ld, cleardown at %ld, ended %ld; the caller's frames bad %d, all %d, bits %ld, role %d)\n",
                            t_rel, t_idle, t_clr, O.end_ms, HC.mnp.rx_bad, HC.mnp.rx_frames, HC.rx_bits, HC.role);
        CHECK_EQ_I(O.end, V90M_END_CLEARDOWN_OURS);
        CHECK_EQ_I(diag_err(), 0);
        bound("v90m_ec_tx_busy 0 within 1 s of the release", t_idle - t_rel <= 1000);
        bound("ended within 200 ms of v90m_cleardown, both carriers stopped", O.end_ms >= t_clr && O.end_ms - t_clr <= 200 && pk == 0);
        bound("the caller had our LD 255", HC.mnp.rx_ld_reason == 255);
    }
}

/* unlock_loop (the Task 22b review's M2): holding the back channel at
 * 12000 (9600 and 12000 agreed), the caller's data stopped (no frame to
 * lose), the line at 10 dB SNR for 0.8 s every 4 s: each time our receiver
 * loses its lock, our 0x25 has the caller retrain it, and the data mode
 * that follows holds more than 2 s (no failed retrain). Not for ever: the
 * 4th loss of lock within 30 s asks one rate lower (our 0x24) instead, 3
 * retrains at 12000 before it; at 9600, the lowest agreed, 3 more and the 4th ends the
 * call V90M_END_RETRAIN_FAILED (ANS_ERR_RETRAINS) */
static void unlock_loop(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    double rms;
    long t0, t, t4 = -1;
    int k, n5 = 0, n4 = 0;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.rates = 0x30; hc.no_lna_rate = 1;   /* a Courier: no LNA for a 0x2R/0x3R, V(RA) kept, each repeat carried out ([REC]) */
    printf("unlock_loop: holding the back channel at 12000, its lock lost every 4 s\n");
    rc_call(&hc, &oc, 100000000L, 2048, 2307u);
    C.after_fwd = 1;
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 1000, ended);
    C.to_send = C.w;
    xn_meas = 1;
    run_ms(now_ms + 1000, ended);
    xn_meas = 0;
    rms = sqrt(xn_pw / (xn_n ? xn_n : 1)) * pow(10, -10.0 / 20);
    t0 = now_ms;
    for (t = 0; t < 70000 && O.end_ms < 0; t += 4000) {
        xn_rms = rms;
        run_ms(t0 + t + 800, ended);
        xn_rms = 0;
        run_ms(t0 + t + 4000, ended);
    }
    xn_rms = 0;
    /* the caller's trainings from the first loss of lock: at 12000, then at 9600 */
    for (k = 0; k < RC.nhtr; k++) {
        if (RC.htr_ms[k] < t0) continue;
        if (RC.htr_code[k] == 5 && n4 == 0) n5++;
        else if (RC.htr_code[k] == 4) { if (!n4) t4 = RC.htr_ms[k]; n4++; }
        else n5 = 100;
    }
    printf("  the caller's trainings: %d at 12000, then %d at 9600; end %d (%s)\n", n5, n4, O.end, v90m_err_name(diag_err()));
    if (verbose) printf("  (the noise from %ld ms; 9600's first training at %ld, the end at %ld)\n", t0, t4, O.end_ms);
    bound("3 retrains at 12000, then one rate lower", n5 == 3 && n4 >= 1);
    bound("4 at 9600 (the downshift and 3 retrains), then the end", n4 == 4);
    CHECK_EQ_I(O.end, V90M_END_RETRAIN_FAILED);
    CHECK(strcmp(v90m_err_name(diag_err()), "ANS_ERR_RETRAINS") == 0);
    bound("the end within 30 s of the downshift", t4 >= 0 && O.end_ms >= 0 && O.end_ms - t4 <= 30000);
    bound("the data intact", C.bad == 0 && O.bad == 0);
}

/* levels: -9 to -33 dBm0 in 6 dB steps (both ends' transmit level, the
 * line without loss), the caller's clock +-100 ppm, 25 dB SNR both ways,
 * 60 s each (TEST_SHORT: 10 s) with both ends always behind (reversals)
 * and, whenever the caller holds the back channel, its 0x3R and 0x2R in
 * turn every 8 s (rate changes); then the backlogs drained: every octet
 * delivered, intact, the call up */
#ifdef TEST_SHORT
#define LEVELS_MS 10000L
#else
#define LEVELS_MS 60000L
#endif
static void levels(void)
{
    static const int lv[5] = { -9, -15, -21, -27, -33 };
    static const double loop4[] = { 0.3, 1.0, -0.5, 0.3 };
    int i, p;
    for (i = 0; i < 5; i++)
        for (p = 0; p < 2; p++) {
            hstcall_cfg hc;
            our_cfg oc = hst_ours();
            v32line_cfg c;
            v90m_stats ss;
            long next = 0;
            int forced = 0, changes = 0, kind = 0, last_role = -1, last_code = -1;
            uint32_t seed = 2400u + 10u * (uint32_t)i + (uint32_t)p;
            hc_defaults(&hc);
            hc.rev_backlog = 64; hc.level_dbm0 = lv[i];
            oc.level = (int)lrint(v32line_rms(lv[i]));
            oc.opts |= V90M_OPT_HST_FULL_LEVEL;   /* lv[i] the level on the line, not 6 dB under */
            our_init(&O, &oc);
            memset(&c, 0, sizeof c);
            c.mulaw = 1; c.loss_db = 0; c.delay = 200; c.taps = loop4; c.ntaps = 4;
            c.near_db = 15; c.c_near_db = 15; c.far_db = c.c_far_db = 300;
            c.noise_a_dbm0 = c.noise_c_dbm0 = lv[i] - 25; c.ppm = p ? -100 : 100; c.seed = seed;
            v32line_init(&L, &c);
            cal_init_hst(&hc, 100000000L, 100000000L, seed);
            rv_init();
            run_start();
            while (now_ms < LEVELS_MS && O.end_ms < 0) {
                answer_t *a;
                run_ms(now_ms + 1, NULL);
                a = ans();
                if (a->phase != ANS_HST || !a->connected) continue;
                /* the rate changes: the forward rate, within one role, after the post-agreement retrain */
                if (a->retrains >= 1 && !a->retraining) {
                    hst_t *h = &a->u.hst;
                    if (h->link.role == last_role && h->link.fwd_code != last_code) changes++;
                    last_role = h->link.role; last_code = h->link.fwd_code;
                }
                if (HC.linked && HC.role == HC_ROLE_BACK && HC.phase == HC_BACK && HC.ln_pend < 0 && now_ms >= next
                    && a->u.hst.link.role == HST_ROLE_FWD && a->u.hst.rev == HST_REV_NONE && a->u.hst.rc == HST_RC_NONE
                    && !a->retraining && a->retrains >= 1) {
                    int code = (kind ? 0x20 : 0x30) | (HC.fwd_code == 6 ? 5 : 6);
                    if (mnppeer_send_ln(&HC.mnp, code)) {
                        HC.ln_pend = code;
                        kind ^= 1; forced++; next = now_ms + 8000;
                    }
                }
            }
            C.to_send = C.w; O.to_send = O.w;
            run_ms(now_ms + 120000L, data_done);
            v90m_get_stats(O.m, &ss);
            printf("levels %d dBm0, %+d ppm: reversals %u, rate changes %d (the caller asked %d), retrains %u; data %ld to the caller, %ld to us, %ld wrong\n",
                   lv[i], p ? -100 : 100, ss.reversals, changes, forced, ss.retrains, C.r, O.r, C.bad + O.bad);
            bound("every octet delivered both ways, intact; the call up", C.r == O.to_send && O.r == C.to_send && C.bad == 0 && O.bad == 0
                  && O.to_send > 0 && C.to_send > 0 && O.end_ms < 0);
#ifndef TEST_SHORT
            bound("reversals and rate changes on the way (2 each at least)", ss.reversals >= 2 && changes >= 2);
#endif
        }
}

/* courier (0.7.3): a caller as a Courier was recorded (hst-facts.md,
 * [REC]): its back preamble 17 symbols, its attentions all with N(SA) 1,
 * its forward training AB 72, CD 8, TRN 192 with the scrambler carried
 * on. Holding forward, its 0x34, 0x35 and 0x36 1.9 s apart (the
 * recording's cadence; from 12 s, past the post-agreement retrain): each a new attention, our switches 14400 -> 9600
 * -> 12000 -> 14400 (0.7.2 took the 0x35 and 0x36 for repeats: LNAs, no
 * switch). Then its reversal, its short training: our receiver in data
 * on it at 14400, the data both ways intact */
static void courier(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    long t_back;
    int ok;
    hc_defaults(&hc);
    hc.ln_nsa_fixed = 1; hc.bpre_syms = 17; hc.courier_train = !HST_LONG_V17;
    hc.force_kind = 0x30; hc.force_rate_code = 4; hc.force_rate_at_ms = 12000;
    hc.force_more[0].kind = 0x30; hc.force_more[0].code = 5; hc.force_more[0].at_ms = 13900;
    hc.force_more[1].kind = 0x30; hc.force_more[1].code = 6; hc.force_more[1].at_ms = 15800;
    hc.rev_backlog = 64;
    printf("courier: N(SA) 1 on every LN: its 0x34, 0x35, 0x36 %s; then its reversal, its training\n", R3_HOW);
    our_init(&O, &oc);
    line_init(0, 3901u);
    cal_init_hst(&hc, 2048, 12288, 3901u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(60000L, holding_back_data);
    t_back = now_ms;
    run_ms(t_back + 3000L, ended);
    run_ms(60000L, data_done);
    v90m_ec_get_status(O.ec, &es);
    printf("  our switches by marks %d: %d to %d, %d to %d, %d to %d; the caller's last LN 0x%02X, its V(SA) %d; violations %lu\n",
           RC.nmk, RC.mk_from[0], RC.mk_to[0], RC.mk_from[1], RC.mk_to[1], RC.mk_from[2], RC.mk_to[2], es.attn_rx,
           (int)HC.mnp.vsa, es.violations);
    if (verbose) printf("  (holding back in data at %ld ms; the caller's training S3 %d at code %d)\n", t_back,
                        RV.nhc ? RV.hc_len[0] : 0, RV.nhc ? RV.hc_code[0] : 0);
#if HST_3R_TRAINS
    ok = RC.nmk == 0;
#else
    ok = RC.nmk == 3 && RC.mk_from[0] == 6 && RC.mk_to[0] == 4 && RC.mk_from[1] == 4 && RC.mk_to[1] == 5
      && RC.mk_from[2] == 5 && RC.mk_to[2] == 6;
#endif
    bound("each of its three LNs with N(SA) 1 carried out (RATES tx 9600, 12000, 14400)", ok && HC.mnp.vsa == 1 && es.violations == 0
          && (HST_3R_TRAINS || (rates_at(RC.mk_ms[0], 9600, 0) >= 0 && rates_at(RC.mk_ms[1], 12000, 0) >= 0
                                && rates_at(RC.mk_ms[2], 14400, 0) >= 0)));
    bound("its reversal: we hold the back channel, its training the Courier's",
          RV.n == 1 && RV.to[0] == HST_ROLE_BACK && RV.nhc == 1 && RV.hc_len[0] == (HST_LONG_V17 ? 64 : HC_CR_TRN(RV.hc_code[0])));
    bound("our receiver in data on it at 14400 (RATES rx 14400)", RC.nrx >= 1 && RC.rx_code[0] == 6 && rates_at(RV.sw[0], 0, 14400) >= 0);
    rc_data_line();
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}

/* courier_cap (the bench, 2026-12-05..08, [REC]): `courier` without
 * V90M_OPT_HST_FWD_FULL. The Courier lost some 80 % of our LTs at 12000
 * and 14400 while asking for them, where its own at 14400 reached us
 * whole: our forward channel at most 9600 (HST_FWD_MAX_CODE) from its
 * first rate change on. The retrain after the LRs is at the best agreed
 * rate, as the caller expects; its 0x34 then switches us by marks to
 * 9600, its 0x35 and 0x36 are acknowledged and leave us there; its
 * forward channel after its reversal still at 14400 (RATES rx 14400);
 * the data both ways intact */
static void courier_cap(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    int top = 0;
    hc_defaults(&hc);
    hc.ln_nsa_fixed = 1; hc.bpre_syms = 17; hc.courier_train = !HST_LONG_V17;
    hc.force_kind = 0x30; hc.force_rate_code = 4; hc.force_rate_at_ms = 12000;
    hc.force_more[0].kind = 0x30; hc.force_more[0].code = 5; hc.force_more[0].at_ms = 13900;
    hc.force_more[1].kind = 0x30; hc.force_more[1].code = 6; hc.force_more[1].at_ms = 15800;
    hc.rev_backlog = 64;
    oc.opts = 0;                                         /* our ceiling: 9600 */
    printf("courier_cap: as courier, our forward channel at most 9600\n");
    our_init(&O, &oc);
    line_init(0, 3901u);
    cal_init_hst(&hc, 2048, 12288, 3901u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    while (now_ms < 60000L && O.end_ms < 0 && !holding_back_data()) {
        const hst_t *h;
        run_ms(now_ms + 1, NULL);
        h = &ans()->u.hst;
        if (RC.nmk && h->link.role == HST_ROLE_FWD && hst_ftx_in_data(&h->ftx) && !hst_ftx_marking(&h->ftx) && h->ftx.code > top)
            top = h->ftx.code;
    }
    run_ms(now_ms + 3000L, ended);
    run_ms(60000L, data_done);
    v90m_ec_get_status(O.ec, &es);
    printf("  our switches by marks %d: %d to %d; our forward channel's highest code in data after %d; the caller's V(SA) %d,"
           " its last LN 0x%02X; violations %lu\n", RC.nmk, RC.mk_from[0], RC.mk_to[0], top, (int)HC.mnp.vsa, es.attn_rx,
           es.violations);
    bound("its 0x34 our one switch by marks, 14400 to 9600; at 9600 after it, its three LNs taken",
          RC.nmk == 1 && RC.mk_from[0] == 6 && RC.mk_to[0] == 4 && top == 4 && HC.mnp.vsa == 1 && es.violations == 0);
    bound("its reversal: our receiver in data on it at 14400 (RATES rx 14400)",
          RV.n == 1 && RV.to[0] == HST_ROLE_BACK && RC.nrx >= 1 && RC.rx_code[0] == 6 && rates_at(RV.sw[0], 0, 14400) >= 0);
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}

/* courier_lift (#51): `courier_cap` with V90M_OPT_HST_ADAPT and no
 * reversal. Its 0x34 at 12 s switches us by marks to 9600 and its 0x36 at
 * 15.8 s leaves us there, as without the option; our LTs then go 30 s
 * from the switch with none sent again: our ceiling lifted to 14400 (a
 * decision, rule hst_cap, rate_up, to 14400), and its next 0x36, at 52 s,
 * takes us up by marks (RATES tx 14400). The 0x36 at 15.8 s, held at our
 * ceiling, changes nothing on the line and does not restart the window
 * (#66, suphst_same): the lift comes 30 s after the switch, at about 42.7
 * s, not 30 s after that ask. The data both ways intact */
static void courier_lift(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_decision d;
    long lift_ms = -1;
    int top = 0, nrec = 0, lift_on;
    hc_defaults(&hc);
    hc.bpre_syms = 17; hc.courier_train = !HST_LONG_V17;
    hc.force_kind = 0x30; hc.force_rate_code = 4; hc.force_rate_at_ms = 12000;
    hc.force_more[0].kind = 0x30; hc.force_more[0].code = 6; hc.force_more[0].at_ms = 15800;
    hc.force_more[1].kind = 0x30; hc.force_more[1].code = 6; hc.force_more[1].at_ms = 52000;
    oc.opts = V90M_OPT_HST_ADAPT;                        /* our ceiling: 9600, then the supervisor's */
    printf("courier_lift: as courier_cap with V90M_OPT_HST_ADAPT, no reversal; its 0x36 again at 52 s\n");
    our_init(&O, &oc);
    line_init(0, 3907u);
    cal_init_hst(&hc, 2048, 36000, 3907u);
    rv_init();
    run_start();
    while (now_ms < 120000L && !data_done()) {
        const hst_t *h;
        run_ms(now_ms + 1, NULL);
        while (v90m_get_decision(O.m, &d, sizeof d) > 0) {
            nrec++;
            if (d.rule == V90M_RULE_HST_CAP && d.action == V90M_ACT_RATE_UP && d.cause == V90M_CAUSE_RATE_UP && d.rx_bps_to == 14400)
                lift_ms = now_ms;
        }
        h = &ans()->u.hst;
        if (RC.nmk && h->link.role == HST_ROLE_FWD && hst_ftx_in_data(&h->ftx) && !hst_ftx_marking(&h->ftx) && h->ftx.code > top)
            top = h->ftx.code;
    }
    lift_on = RC.nmk >= 1 && lift_ms - RC.mk_ms[0] >= 30000 && lift_ms - RC.mk_ms[0] < 31000;
    printf("  our switches by marks %d: %d to %d, %d to %d; the lift's decision %s (of %d); our highest code in data"
           " after the first %d\n", RC.nmk, RC.mk_from[0], RC.mk_to[0], RC.mk_from[1], RC.mk_to[1],
           lift_on ? "30000..31000 ms after our switch to 9600" : "at ?", nrec, top);
    rc_data_line();
    if (verbose) printf("  (the lift at %ld ms; switches at %ld, %ld ms)\n", lift_ms, RC.mk_ms[0], RC.mk_ms[1]);
    bound("its 0x34 to 9600; its first 0x36 leaves us there", RC.nmk >= 1 && RC.mk_from[0] == 6 && RC.mk_to[0] == 4
          && RC.mk_ms[0] < 15800 && (RC.nmk < 2 || RC.mk_ms[1] >= 52000));
    bound("30 s on from our switch to 9600, none sent again: the ceiling lifted, one decision (hst_cap, rate_up, 14400)",
          nrec == 1 && lift_on);
    bound("its second 0x36: by marks to 14400 (RATES tx 14400)", RC.nmk == 2 && RC.mk_from[1] == 4 && RC.mk_to[1] == 6 && top == 6
          && rates_at(RC.mk_ms[1], 14400, 0) >= 0);
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}

/* courier_level (#51): V90M_OPT_HST_ADAPT at 9600 at most (max_down_bps:
 * the ceiling has nothing to do), the caller losing every 10th of our LTs
 * (lose_all). A bad window (9 % of those sent were resends): our level a
 * step quieter, 9 dB under the configured one (a decision, hst_quieter,
 * repair, cause tx_again), carried by our short training at the rate in
 * force (counted ours); the forward transmitter's gain 91/128 of what it
 * was. The next bad window, no better, at the bound: back to 6 dB under
 * (hst_louder). The data both ways intact */
#define G9_OK (g6 > 0 && g9 > 0 && (long)g9 * 1000 / g6 >= 700 && (long)g9 * 1000 / g6 <= 720)   /* 91/128 */
static void courier_level(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_decision d;
    v90m_restarts rs;
    long q_ms = -1, l_ms = -1;
    int nrec = 0, other = 0;
    int32_t g6 = 0, g9 = 0;
    hc_defaults(&hc);
    hc.bpre_syms = 17; hc.courier_train = !HST_LONG_V17;
    hc.lose_all = 10;
    oc.opts = V90M_OPT_HST_ADAPT;
    oc.max_down = 9600;                                  /* the level alone: no rate above the ceiling */
    printf("courier_level: V90M_OPT_HST_ADAPT at 9600 at most; the caller loses every 10th of our LTs\n");
    our_init(&O, &oc);
    line_init(0, 3917u);
    cal_init_hst(&hc, 1024, 4000, 3917u);
    rv_init();
    run_start();
    while (now_ms < 120000L && (!data_done() || l_ms < 0)) {
        const hst_t *h;
        run_ms(now_ms + 1, NULL);
        while (v90m_get_decision(O.m, &d, sizeof d) > 0) {
            nrec++;
            if (d.rule == V90M_RULE_HST_QUIETER && d.action == V90M_ACT_REPAIR && d.cause == V90M_CAUSE_TX_AGAIN && q_ms < 0)
                q_ms = now_ms;
            else if (d.rule == V90M_RULE_HST_LOUDER && d.action == V90M_ACT_REPAIR && q_ms >= 0 && l_ms < 0) l_ms = now_ms;
            else other++;
        }
        h = &ans()->u.hst;
        if (q_ms < 0) g6 = h->ftx.tx.gain;
        else if (l_ms < 0 && h->lv_db == 9 && h->lvl == suphst_level_db(ans()->cfg.level, 9)) g9 = h->ftx.tx.gain;
    }
    v90m_get_restarts(O.m, &rs);
    printf("  a step quieter %s, then louder %s (of %d decisions, %d else); the gain at 9 dB under %s; retrains ours %u,"
           " the far end's %u\n", q_ms >= 20000 ? "at 20 s or later" : "?", l_ms > q_ms ? "after it" : "?", nrec, other,
           G9_OK ? "right" : "wrong",
           rs.retrain_ours, rs.retrain_far);
    rc_data_line();
    if (verbose) printf("  (quieter at %ld ms, louder at %ld ms)\n", q_ms, l_ms);
    bound("a bad window: a step quieter (hst_quieter, repair, tx_again), our gain that of 9 dB under", q_ms >= 20000 && G9_OK);
    bound("as bad again, at the bound: a step louder (hst_louder)", l_ms > q_ms);
    bound("each carried by our short training (retrains ours, the far end's none)", rs.retrain_ours >= 3 && rs.retrain_far == 0);
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}
#undef G9_OK

/* courier_fall (#51): V90M_OPT_HST_ADAPT, the caller holding back loses
 * every 5th of our LTs while its receiver is above 9600 (lose_above). The
 * retrain after the LRs is at 14400, as without the option; 10 s of 20 %
 * sent again put the ceiling back at 9600 (a decision, hst_cap,
 * rate_down, cause tx_again, to 9600) and we send our own 0x24 as holder:
 * once it is out, our short training at 9600 (counted ours), the caller's
 * receiver in data there; no lift until the hold is over. The data both
 * ways intact */
static void courier_fall(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_decision d;
    v90m_restarts rs;
    long fall_ms = -1, lift_ms = -1, i24, kt = -1;
    int nfall = 0, k, lost;
    hc_defaults(&hc);
    hc.bpre_syms = 17; hc.courier_train = !HST_LONG_V17;
    hc.lose_above = 5;
    oc.opts = V90M_OPT_HST_ADAPT;
    printf("courier_fall: V90M_OPT_HST_ADAPT; the caller loses every 5th of our LTs above 9600\n");
    our_init(&O, &oc);
    line_init(0, 3911u);
    cal_init_hst(&hc, 2048, 30000, 3911u);
    rv_init();
    run_start();
    while (now_ms < 90000L && !data_done()) {
        run_ms(now_ms + 1, NULL);
        while (v90m_get_decision(O.m, &d, sizeof d) > 0) {
            if (verbose) printf("  (%ld ms: decision %s %s %s, to %d)\n", now_ms, v90m_rule_name(d.rule),
                                v90m_action_name(d.action), v90m_cause_name(d.cause), d.rx_bps_to);
            if (d.rule == V90M_RULE_HST_CAP && d.action == V90M_ACT_RATE_UP && lift_ms < 0) lift_ms = now_ms;
            if (d.rule == V90M_RULE_HST_CAP && d.action == V90M_ACT_RATE_DOWN && d.cause == V90M_CAUSE_TX_AGAIN && d.rx_bps_to == 9600 && !nfall++)
                fall_ms = now_ms;
        }
    }
    lost = HC.mnp.rx_lost;
    run_ms(now_ms + 3000L, NULL);
    v90m_get_restarts(O.m, &rs);
    i24 = rc_ln_index(0x24, 0);
    for (k = 0; k < RC.ntr; k++) if (i24 >= 0 && RC.tr_ms[k] >= RC.ln_ms[i24] && RC.tr_code[k] == 4 && kt < 0) kt = k;
    printf("  falls %d; a lift %s; our LNs %d, the first 0x%02X; our training at 9600 after it %s; retrains ours %u,"
           " the far end's %u; LTs lost %d\n", nfall,
           lift_ms < 0 ? "none" : lift_ms - fall_ms >= HST_AD_HOLD_MS ? "after the hold" : "too soon", RC.nln,
           RC.nln ? RC.ln[0] : 0, kt >= 0 ? "made" : "none", rs.retrain_ours, rs.retrain_far, lost);
    rc_data_line();
    if (verbose) printf("  (the fall at %ld ms; our 0x24 at %ld ms; our training at %ld ms)\n", fall_ms, i24 >= 0 ? RC.ln_ms[i24] : -1L,
                        kt >= 0 ? RC.tr_ms[kt] : -1L);
    bound("20 % sent again at 14400: the ceiling back at 9600, one fall (hst_cap, rate_down, tx_again, 9600), no lift in the hold",
          nfall == 1 && fall_ms > 0 && (lift_ms < 0 || lift_ms - fall_ms >= HST_AD_HOLD_MS));
    bound("our own 0x24, then our short training at 9600 (RATES tx 9600), counted ours", RC.nln == 1 && i24 == 0 && kt >= 0
          && RC.ln_ms[i24] >= fall_ms - 1 && rates_at(RC.tr_ms[kt], 9600, 0) >= 0 && rs.retrain_ours >= 2 && rs.retrain_far == 0);
    bound("the caller's receiver in data at 9600 (where none is lost)", hc_frx_state(&HC.frx) == HC_FRX_DATA && HC.frx.d.code == 4);
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}

/* courier_take (the bench, 2026-12-04, hst-facts `Reversal`, [REC]): the
 * Courier as in `courier`, holding back, our forward channel at 14400. Its
 * 0x35 is a plain upshift's LN: carried out by marks, nothing else (no
 * switch, still holding forward 1.8 s on). Its 0x36 it takes for a
 * reversal once our LNA is in, with no 0x1R: its back channel stops and it
 * trains forward at 9600. We follow (HST_TAKE_MS): on its training our
 * forward carrier stops, our back channel starts, our receiver in data at
 * 9600 (RATES tx 450, rx 9600); its LTs taken, the data both ways intact
 * (our backlog later takes the forward channel back with our 0x1R) */
static void courier_take_run(int ln_ms, int gap_ms, uint32_t seed)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_ec_status es;
    v90m_stats ss;
    long t_back;
    int before;
    hc_defaults(&hc);
    hc.ln_nsa_fixed = 1; hc.bpre_syms = 17; hc.courier_train = !HST_LONG_V17;
    hc.force_kind = 0x30; hc.force_rate_code = 5; hc.force_rate_at_ms = 12000;
    hc.force_more[0].kind = 0x30; hc.force_more[0].code = 6; hc.force_more[0].at_ms = 13900;
    hc.rev_on_3r_ms = 13900; hc.rev_on_3r_ln = ln_ms; hc.rev_gap_ms = gap_ms;
    our_init(&O, &oc);
    line_init(0, seed);
    cal_init_hst(&hc, 2048, 12288, seed);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(13850L, ended);
    before = RV.n;
    bound("its 0x35 carried out by marks, 14400 -> 12000, and no switch: still holding forward",
          before == 0 && ans()->u.hst.link.role == HST_ROLE_FWD
          && (HST_3R_TRAINS || (RC.nmk == 1 && RC.mk_from[0] == 6 && RC.mk_to[0] == 5 && rates_at(RC.mk_ms[0], 12000, 0) >= 0)));
    run_ms(60000L, holding_back_data);
    t_back = now_ms;
    run_ms(t_back + 3000L, ended);
    run_ms(90000L, data_done);
    v90m_ec_get_status(O.ec, &es);
    if (verbose) {
        int i;
        printf("  (switch at %ld ms; holding back in data at %ld; the caller's training at code %d)\n",
               RV.n ? RV.sw[0] : -1L, t_back, RV.nhc ? RV.hc_code[0] : 0);
        for (i = 0; i < O.nev; i++)
            if (O.ev[i] == V90M_EV_RATES && O.ev_ms[i] >= 13900) printf("  (%ld ms: RATES tx %d rx %d)\n", O.ev_ms[i], O.ev_tx[i], O.ev_rx[i]);
    }
    bound("its training followed: to the back channel, within 1.6 s of its LN",
          RV.n >= 1 && RV.to[0] == HST_ROLE_BACK && RV.sw[0] >= 13900 && RV.sw[0] <= 15500 && HC.reversals >= 1);
    bound("the caller trains forward at 9600, its first forward training", RV.nhc >= 1 && RV.hc_code[0] == 4);
    bound("RATES there: tx 450, rx 9600", RV.n >= 1 &&rates_at(RV.sw[0], 450, 9600) >= 0);
    v90m_get_stats(O.m, &ss);
    bound("no retrain but the post-agreement one (its training was not missed)", ss.retrains == 1);
    rc_data_line();
    bound("no violation, the data both ways intact", es.violations == 0 && C.bad == 0 && O.bad == 0
          && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}
static void courier_take(void)
{
    printf("courier_take: its 0x35 an upshift; the LNA to its 0x36 taken for a reversal, its training at 9600 unasked\n");
    courier_take_run(0, 0, 3907u);
}
/* flag_after_ones (the bench call on 183e45e, hst-183e45e-fwdfail, [REC]):
 * at a switch or a training the endpoint's bits stop where they are, and
 * the training's ones end the flag it was in: the frame it starts next
 * needs an opening flag of its own. On the bench, twice (53.09 and 65.82
 * s) our switch to the forward channel came while our back channel sent
 * flags, and the LA the epoch made due (05 27 08, 05 39 08) went out
 * straight after our training's ones, no flag: the Courier never had it.
 * Here rev_ours 12 times, our backlog written at 12 moments, so that our
 * switch finds the back channel's frames and flags at as many points (in
 * 8 of them the epoch's LA followed the ones at once before the pump told
 * the endpoint): every LA we build from our switch to the forward channel
 * on reaches the caller */
static void flag_after_ones(void)
{
    int k, built = 0, got = 0, sw = 0;
    printf("flag_after_ones: our switch to the forward channel from flags: the epoch's LA reaches the caller\n");
    for (k = 0; k < 12; k++) {
        hstcall_cfg hc;
        our_cfg oc = hst_ours();
        v42ec_t *e;
        unsigned long la0 = 0;
        int r0 = 0, armed = 0;
        long t_end = -1;
        hc_defaults(&hc);
        hc.rev_backlog = 64;
        our_init(&O, &oc);
        line_init(0, 4500u + (uint32_t)k);
        cal_init_hst(&hc, 2048, 2048, 4500u + (uint32_t)k);
        C.after_fwd = 1;
        rv_init();
        run_start();
        run_ms(300000L, data_done);
        run_ms(now_ms + 1 + 29 * k, NULL);
        O.to_send += 2048 + 61 * k;
        e = v90m__ec(O.ec);
        while (now_ms < 600000L && O.end_ms < 0 && (t_end < 0 || now_ms < t_end)) {
            answer_t *a;
            run_ms(now_ms + 1, NULL);
            a = ans();
            if (!armed && RV.n == 2 && a->phase == ANS_HST && a->u.hst.link.role == HST_ROLE_FWD) {
                /* our training under way: nothing of the endpoint's goes until its end */
                armed = 1;
                la0 = e->l.mnp.tx_la;
                r0 = HC.mnp.rx_la;
                t_end = now_ms + 600 + (HST_CR_AB + EXP_OURS(a->u.hst.code)) * 10 / 24;
                sw++;
            }
        }
        if (armed) {
            built += (int)(e->l.mnp.tx_la - la0);
            got += HC.mnp.rx_la - r0;
        }
    }
    printf("  switches to the forward channel %d; LAs we built from there %d, the caller had %d\n", sw, built, got);
    bound("a switch to the forward channel in every run", sw == 12);
    bound("every LA after the switch reaches the caller", built >= 12 && got == built);
}

/* rev_splice (the bench call on e388491, hst-e388491-call1, [REC]): the
 * Courier holding forward, its LTs 246 octets long and back to back, our
 * 0x1R at 64.6 s: it cut the LT in hand and ran its LNA 07 05 on after it,
 * no flag between, then stopped its carrier. We dropped the whole as a bad
 * FCS, never had the grant, and 5 s on took the forward channel back (the
 * caller's signal lost) while it waited for our training. Here the caller
 * splices its LNA so (mnppeer lna_splice), streamlined, its data going on
 * when our backlog asks: the reversal ours by its LNA, no taking back */
static void rev_splice(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    v90m_stats ss;
    v42ec_t *e;
    hc_defaults(&hc);
    hc.rev_backlog = 64; hc.send_opt = 1; hc.lna_splice = 1;
    printf("rev_splice: the caller's LNA run on after the LT it cuts\n");
    our_init(&O, &oc);
    line_init(0, 510u);
    cal_init_hst(&hc, 1L << 20, 2048, 510u);
    C.after_fwd = 1;
    rv_init();
    run_start();
    run_ms(60000L, holding_back_data);
    run_ms(now_ms + 2090, NULL);                        /* its 2 s over, an LT of its under way */
    O.to_send += 4096;                                  /* our backlog: our 0x1R, its LT cut by its LNA */
    while (now_ms < 120000L && O.end_ms < 0 && RV.n < 2) run_ms(now_ms + 1, NULL);
    run_ms(now_ms + 2000, NULL);
    v90m_get_stats(O.m, &ss);
    e = v90m__ec(O.ec);
    printf("  switches %d; LNAs it ran on after an LT %d; our frames taken so %lu; retrains %u\n", RV.n,
           HC.mnp.lna_spliced, e->hrx.resynced, ss.retrains);
    if (verbose) printf("  (switches at %ld and %ld ms; streamlined %d)\n", RV.n ? RV.sw[0] : -1L, RV.n >= 2 ? RV.sw[1] : -1L, e->l.mnp.streamlined);
    bound("its LNA run on after a cut LT", HC.mnp.lna_spliced >= 1);
    bound("to the forward channel at that LNA (not taken back), no retrain but the post-agreement one",
          RV.n >= 2 && RV.to[1] == HST_ROLE_FWD && !RV.took_back[1] && ss.retrains == 1);
    bound("the call goes on", O.end_ms < 0);
}

/* courier_take_ln (the next bench call, a7a9368, [REC]): as courier_take,
 * but at our LNA to its 0x36 it also sends LN 0x14 (N(SA) 1 again), its back
 * channel on 450 ms for it (behind its frames at 450 bit/s it reaches us
 * some 430 ms on), and trains 480 ms after that LNA: after our LNA to the
 * 0x14, inside HST_REV_HOLD_MS, before our switch, as the Courier did. The
 * receiver has its training from its AB (the watch goes on through the
 * grant, and the switch keeps it): no 3 s of listening, no retrain */
static void courier_take_ln(void)
{
    printf("courier_take_ln: its LN 0x14 after our LNA to its 0x36, its training before our switch\n");
    courier_take_run(450, 480, 3911u);
}

#define NCASES 66
/* The program is built as several (make: api_test_answer_hst_<k>, from
 * this file with -DHST_PART=k), so that none runs much over 30 s on
 * x86-64 (the whole set took 187 s; the final review's m7). With no case
 * named, part k runs its share of the cases, in the whole set's order;
 * `rates` is shared out by code (its sub-cases RATES_23, RATES_45,
 * RATES_6). Any part, given a case number (1..NCASES; 1 the whole of
 * `rates`), runs that case alone. HST_PART 0 (a build without it) is the
 * whole set. The BinModem profile's build (-DHST_PROFILE_BM, make
 * check-hst-bm) runs its own set, likewise shared out over parts 1..3 */
#ifndef HST_PART
#define HST_PART 0
#endif
enum { RATES_23 = 101, RATES_45, RATES_6 };
#if HST_LONG_V17
/* the BinModem profile's set (Task 21, Task 22b review M4, Task 23):
 * `rates`, `rev_caller`, `rev_stale_3r`, `retrain_ignored`, `up` and
 * `recovery` (the 0x3R by training both ways, recovery) */
static int in_part(int c)
{
    switch (HST_PART) {
    case 1: return c == RATES_23;
    case 2: return c == RATES_45;
    case 3: return c == RATES_6 || c == 12 || c == 33 || c == 34 || c == 19 || c == 23;
    default: return c >= RATES_23 || c == 12 || c == 33 || c == 34 || c == 19 || c == 23;
    }
}
#else
static int in_part(int c)
{
    switch (HST_PART) {
    case 1: return c == RATES_23;
    case 2: return c == RATES_45;
    case 3: return c == RATES_6;
    case 4: return (c >= 2 && c <= 11) || c == 41 || c == 42;
    case 5: return (c >= 12 && c <= 24) || c == 40 || c == 58 || c == 59 || c == 60 || c == 61 || c == 62 || c == 63 || c == 64 || c == 65 || c == 66;
    case 6: return (c >= 25 && c <= 39) || c == 43 || c == 44 || c == 45 || c == 46 || c == 47 || c == 48 || c == 49 || c == 56 || c == 57;
    default: return 1;
    }
}
#endif
/* reversal policy under interactive load (the tuning of 2026-12): both
 * ends write `pkt` octets every `every` ms for `secs` s (a ping each way),
 * then drain. Counts the switches and whether all arrived intact */
#ifndef HST_TEST_CALLER_HOLD
#define HST_TEST_CALLER_HOLD 2000
#endif
static void rev_interactive(long pkt, long every, long secs, uint32_t seed)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long end_s = secs * 1000L, drained = -1;
    hc_defaults(&hc);
    hc.back_bps = 450; hc.rev_backlog = 64; hc.rev_hold_ms = HST_TEST_CALLER_HOLD;
    our_init(&O, &oc);
    line_init(0, seed);
    cal_init_hst(&hc, 0, 0, seed);
    rv_init();
    run_start();
    while (now_ms < end_s) {
        run_ms(now_ms + every, NULL);
        C.to_send += pkt; O.to_send += pkt;
    }
    while (now_ms < end_s + 600000L) {
        run_ms(now_ms + 200, NULL);
        if (drained < 0 && data_done()) drained = now_ms;
        if (drained >= 0 || O.end_ms >= 0) break;
    }
    printf("rev_interactive pkt %ld every %ld ms, %ld s, caller hold %d, our backlog %d / hold %d: switches %d (%.1f a minute)\n",
           pkt, every, secs, HST_TEST_CALLER_HOLD, (int)MNP_HST_BACKLOG, (int)MNP_HST_FAR_MS, (int)RV.n, RV.n * 60000.0 / (double)end_s);
    printf("  data: %ld of %ld to the caller, %ld of %ld to us, %ld wrong; drained %ld ms after the load; end %ld\n",
           C.r, O.to_send, O.r, C.to_send, C.bad + O.bad, drained < 0 ? -1L : drained - end_s, O.end_ms);
}

/* rev_ping (the bench, 7f5e84c calls 1 to 4, light load): the caller's
 * pppd pings every 2.5 s (a 70-octet frame), ours replies once the request
 * is in. Each end asks for the forward channel above 64 octets queued (the
 * caller as a Courier did: 15 to 22 0x04s in 2 min). The bench gave 37 to
 * 49 reversals in 2 min and round trips of 3.8 to 16 s; a ping and its
 * reply fit the back channel (70 octets, about 1.4 s at 450 bit/s) */
static void rev_ping(void)
{
    enum { PKT = 70, EVERY = 2500, SECS = 120, NP = SECS * 1000 / EVERY };
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long req_at[NP], req_end[NP], rep_end[NP], next = 5000, rtt_sum = 0, rtt_max = 0, rtt_late = 0, t0;
    int nreq = 0, nrep = 0, nans = 0, sw0;
    hc_defaults(&hc);
    hc.back_bps = 450; hc.rev_backlog = 64; hc.rev_hold_ms = HST_TEST_CALLER_HOLD; hc.no_lna_rate = 1;
    our_init(&O, &oc);
    line_init(0, 5811u);
    cal_init_hst(&hc, 0, 0, 5811u);
    rv_init();
    run_start();
    t0 = now_ms; sw0 = RV.n;
    while (now_ms < t0 + SECS * 1000L + 15000L && O.end_ms < 0) {
        run_ms(now_ms + 20, NULL);
        if (nreq < NP && now_ms >= t0 + next) {
            C.to_send += PKT; req_at[nreq] = now_ms; req_end[nreq] = C.to_send; nreq++; next += EVERY;
        }
        while (nrep < nreq && O.r >= req_end[nrep]) { O.to_send += PKT; rep_end[nrep] = O.to_send; nrep++; }
        while (nans < nrep && C.r >= rep_end[nans]) {
            long rtt = now_ms - req_at[nans];
            rtt_sum += rtt; if (rtt > rtt_max) rtt_max = rtt;
            if (req_at[nans] - t0 >= 20000 && rtt > rtt_late) rtt_late = rtt;
            if (verbose) printf("  (ping %d at %ld ms: %ld ms, reversals so far %d)\n", nans, req_at[nans] - t0, rtt, RV.n - sw0);
            nans++;
        }
    }
    printf("rev_ping: a %d-octet ping every %d ms for %d s, our reply when it is in\n", PKT, EVERY, SECS);
    printf("  answered %d of %d; round trip mean %ld ms, max %ld ms (%ld ms from 20 s on); reversals %d; %ld wrong\n",
           nans, nreq, nans ? rtt_sum / nans : -1L, rtt_max, rtt_late, RV.n - sw0, C.bad + O.bad);
    bound("every ping answered, none wrong", nreq == NP && nans == nreq && C.bad + O.bad == 0);
    /* the first pings wait out the caller's own hold (2 s) before its 0x1R */
    bound("round trip under 3 s on the mean; from 20 s on, under 3 s each", nans > 0 && rtt_sum / nans < 3000 && rtt_late < 3000);
    bound("fewer than 15 reversals in 2 min", RV.n - sw0 < 15);
}

/* one-way bulk (the tuning's regression): `bytes` from us, nothing back,
 * on the same policy: switches and the time to drain */
static void rev_bulk(long bytes, int from_caller, uint32_t seed)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long drained = -1;
    hc_defaults(&hc);
    hc.back_bps = 450; hc.rev_backlog = 64; hc.rev_hold_ms = HST_TEST_CALLER_HOLD;
    our_init(&O, &oc);
    line_init(0, seed);
    if (from_caller) cal_init_hst(&hc, bytes, 0, seed);
    else cal_init_hst(&hc, 0, bytes, seed);
    rv_init();
    run_start();
    while (now_ms < 900000L) {
        run_ms(now_ms + 200, NULL);
        if (drained < 0 && data_done()) drained = now_ms;
        if (drained >= 0 || O.end_ms >= 0) break;
    }
    printf("rev_bulk %ld bytes from %s: switches %d, drained at %ld ms; got %ld of %ld, %ld wrong\n",
           bytes, from_caller ? "the caller" : "us", (int)RV.n, drained, from_caller ? O.r : C.r, from_caller ? C.to_send : O.to_send, C.bad + O.bad);
}

/* a caller that asks a retrain above our ceiling (0x25, our ceiling 9600),
 * after its 0x34 took us there. `insists`: it takes no notice of our own
 * 0x24 (hstcall ignore_2r), its receiver waiting at 12000, and asks again */
static void far_above(int insists)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    int i, n4 = 0, n5 = 0, last = 0, i24;
    hc_defaults(&hc);
    hc.ignore_2r = insists;
    hc.force_kind = 0x30; hc.force_rate_code = 4; hc.force_rate_at_ms = 12000;
    hc.force_more[0].kind = 0x20; hc.force_more[0].code = 5; hc.force_more[0].at_ms = 14000;
    if (insists) { hc.force_more[1].kind = 0x20; hc.force_more[1].code = 5; hc.force_more[1].at_ms = 18000; }
    oc.opts = 0;                                         /* our ceiling: 9600 */
    rc_call(&hc, &oc, 2048, 60000, insists ? 4003u : 4001u);
    run_ms(150000L, data_done);
    for (i = 0; i < RC.ntr; i++) if (RC.tr_ms[i] >= 13900) { n4 += RC.tr_code[i] == 4; n5 += RC.tr_code[i] == 5; last = RC.tr_code[i]; }
    i24 = rc_ln_index(0x24, 0);
    printf("  our 0x24 %s; our trainings after its 0x25: at 9600 %d, at 12000 %d, the last at %d; its receiver's code %d, state %d\n",
           i24 >= 0 ? "sent" : "not sent", n4, n5, 2400 * last, HC.frx.d.code, HC.frx.state);
    bound("we say 9600 (our own 0x24) before we train there", i24 >= 0 && n4 >= 1);
    if (insists) bound("asked again: our training at 12000, as asked, and we stay there", n5 == 1 && last == 5);
    else bound("told, one training, at 9600", n4 == 1 && n5 == 0);
    bound("its receiver in data at our rate", HC.frx.state == HC_FRX_DATA && HC.frx.d.code == last);
    rc_data_line();
    bound("the data both ways intact", C.bad == 0 && O.bad == 0 && C.r == O.to_send && O.r == C.to_send && O.end_ms < 0);
}
static void far_above_told(void)
{
    printf("far_above_told: our ceiling 9600, the caller's 0x25: our 0x24, both at 9600\n");
    far_above(0);
}
static void far_above_insists(void)
{
    printf("far_above_insists: the same, a caller that takes no 0x2R: its second 0x25 carried out\n");
    far_above(1);
}

/* far_above_told, then the caller's turn on the forward channel and ours
 * again: our 0x24's LNA came after our training, when our endpoint was done
 * with that LN. Our next one, the 0x1R, needs the next N(SA): with the same
 * the caller takes it for a repeat, an LNA alone, and both ends hold the
 * forward channel until we give the call up */
static void far_above_turn(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t_ln = -1, r0, t0;
    int k, i;
    hc_defaults(&hc);
    hc.force_kind = 0x30; hc.force_rate_code = 4; hc.force_rate_at_ms = 12000;
    hc.force_more[0].kind = 0x20; hc.force_more[0].code = 5; hc.force_more[0].at_ms = 14000;
    hc.force_more[1].kind = 0x10; hc.force_more[1].code = 4; hc.force_more[1].at_ms = 20000;
    oc.opts = 0;                                         /* our ceiling: 9600 */
    printf("far_above_turn: the same, then the caller's turn and ours again\n");
    rc_call(&hc, &oc, 2048, 100000000L, 4007u);
    run_ms(60000L, holding_back_data);
    t0 = now_ms;
    for (k = 1; k <= 7; k++) { i = rc_ln_index(0x10 | k, 0); if (i >= 0) t_ln = RC.ln_ms[i]; }
    CHECK(t_ln < 0);                                     /* none of ours yet */
    run_ms(t0 + 8000L, ended);
    for (k = 1; k <= 7 && t_ln < 0; k++) { i = rc_ln_index(0x10 | k, 0); if (i >= 0) t_ln = RC.ln_ms[i]; }
    r0 = C.r;
    run_ms(t0 + 20000L, ended);
    printf("  our 0x1R %s; the caller holds the %s channel; %s\n", t_ln >= 0 ? "sent" : "not sent",
           HC.role == HC_ROLE_FWD ? "forward" : "back", O.end_ms >= 0 ? "the call ended" : "the call is up");
    if (verbose) printf("  (we held back at %ld, 0x1R at %ld, the caller had %ld octets then, %ld after, end %ld)\n", t0, t_ln, r0, C.r, O.end_ms);
    bound("our 0x1R taken: the caller gives the forward channel back", t_ln >= 0 && HC.role != HC_ROLE_FWD);
    bound("our data goes on", C.r - r0 > 4000 && C.bad == 0 && O.end_ms < 0);
}

/* the far end's 2 s (MNP_HST_FAR_MS) are of data: from its training's end,
 * not from the switch */
static void turn_from_data(void)
{
    hstcall_cfg hc;
    our_cfg oc = hst_ours();
    long t_data = -1, t_ln = -1;
    int k, i;
    hc_defaults(&hc);
    hc.rev_backlog = 64;
    printf("turn_from_data: both ends behind; our 0x1R 2 s after the caller's data began\n");
    rc_call(&hc, &oc, 100000000L, 100000000L, 4005u);
    run_ms(60000L, holding_back_data);
    t_data = now_ms;
    run_ms(t_data + 4000L, ended);
    for (k = 1; k <= 7 && t_ln < 0; k++) { i = rc_ln_index(0x10 | k, 0); if (i >= 0) t_ln = RC.ln_ms[i]; }
    printf("  our 0x1R %s\n", t_ln - t_data >= 2000 && t_ln - t_data <= 2100 ? "2000..2100 ms after" : "at another time");
    if (verbose) printf("  (data at %ld, 0x1R at %ld)\n", t_data, t_ln);
    bound("the far end had its 2 s of data", t_ln - t_data >= 2000 && t_ln - t_data <= 2100);
}

static void run_case(int c)
{
    switch (c) {
    case RATES_23: rates_part(2, 3, 0); break;
    case RATES_45: rates_part(4, 5, 0); break;
    case RATES_6: rates_part(6, 7, 1); rates_ceiling(); break;
    case 1: rates(); break;
    case 2: hst96(); break;
    case 3: plain_mnp(); break;
    case 4: unlinked(); break;
    case 5: max_down(); break;
    case 6: lr_in_training(); break;
    case 7: no_lr(); break;
    case 8: lost_fwd(); break;
    case 9: legacy_unchanged(); break;
    case 10: alaw(); break;
    case 11: block_size(); break;
    case 12: rev_caller(); break;
    case 13: rev_ours(); break;
    case 14: rev_back300(); break;
    case 15: rev_many(); break;
    case 16: rev_lost(); break;
    case 17: snr(); break;
    case 18: rev_ours_la(); break;
    case 19: up(); break;
    case 20: down(); break;
    case 21: retrain_by_2R(); break;
    case 22: max_up(); break;
    case 23: recovery(); break;
    case 24: fallback(); break;
    case 25: retrain_back(); break;
    case 26: back_silent(); break;
    case 27: retrain_failed(); break;
    case 28: far_ld(); break;
    case 29: ours(); break;
    case 30: unlock_loop(); break;
    case 31: levels(); break;
    case 32: back_silent_pending(); break;
    case 33: rev_stale_3r(); break;
    case 34: retrain_ignored(); break;
    case 35: max_down_low(); break;
    case 36: rc_late_switch(); break;
    case 37: retrain_untaken(); break;
    case 38: max_down_4800(); break;
    case 39: courier(); break;
    case 40: rev_ours_pending(); break;
    case 41: no_v8(); break;
    case 42: v8_nocommon(); break;
    case 43: courier_take(); break;
    case 44: courier_take_ln(); break;
    case 45: flag_after_ones(); break;
    case 46: rev_quiet(); break;
    case 47: rev_splice(); break;
    case 48: rc_lna_hold(); break;
    case 49: retrain_no_lna(); break;
    case 50: rev_interactive(64, 3000, 120, 601u); break;
    case 51: rev_interactive(128, 2000, 120, 601u); break;
    case 52: rev_interactive(256, 3000, 120, 601u); break;
    case 53: rev_interactive(64, 1000, 120, 601u); break;
    case 54: rev_bulk(16384, 0, 611u); break;
    case 55: rev_bulk(16384, 1, 613u); break;
    case 56: retrain_no_lna_rev(); break;
    case 57: courier_cap(); break;
    case 58: rev_ping(); break;
    case 59: courier_lift(); break;
    case 60: courier_level(); break;
    case 61: courier_fall(); break;
    case 62: tone_retrain(); break;
    case 63: far_above_told(); break;
    case 64: far_above_insists(); break;
    case 65: turn_from_data(); break;
    case 66: far_above_turn(); break;
    default: break;
    }
}

int main(int argc, char **argv)
{
    /* the whole set's order; the BinModem profile's (its own, below) */
    static const int order[] = { RATES_23, RATES_45, RATES_6, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17,
                                 18, 40, 58, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 34, 33, 35, 38, 36, 37, 39, 43, 44, 45, 46, 47, 48, 49, 56, 57, 59, 60, 61, 62, 63, 64, 65, 66, 41, 42 };
    static const int order_bm[] = { RATES_23, RATES_45, RATES_6, 12, 33, 34, 19, 23 };
    int only;
    size_t i;
    if (argc > 1 && !strcmp(argv[1], "--cases")) { printf("%d\n", NCASES); return 0; }
    only = argc > 1 ? atoi(argv[1]) : 0;
    verbose = getenv("HST_VERBOSE") != NULL;
#if HST_LONG_V17
    if (!only) {
        printf("test_answer_hst: the HST answering branch through the API, the BinModem profile (W %d ms)\n", HST_W_MS);
        if (HST_PART) printf("  (part %d of 3)\n", HST_PART);
        for (i = 0; i < sizeof order_bm / sizeof order_bm[0]; i++) if (in_part(order_bm[i])) run_case(order_bm[i]);
        CHECK_EQ_I(proc_err, 0);
        if (O.m) v90m_destroy(O.m);
        if (O.ec) v90m_ec_destroy(O.ec);
        T_REPORT("test_answer_hst");
    }
#else
    (void)order_bm;
#endif
    printf("test_answer_hst: the HST answering branch through the API (W %d ms)\n", HST_W_MS);
#if HST_PART
    if (!only) printf("  (part %d of 6)\n", HST_PART);
#endif
    CHECK_EQ_I(V90M_END_HST_FAILED, V90M_END_K56_FAILED + 1);
    if (only) run_case(only);
    else for (i = 0; i < sizeof order / sizeof order[0]; i++) if (in_part(order[i])) run_case(order[i]);
    CHECK_EQ_I(proc_err, 0);
    printf("v90m_get_status against the getters: %ld moments, %ld off\n", sc_points, sc_bad);
    CHECK(sc_points > 0); CHECK_EQ_I(sc_bad, 0);
    if (O.m) v90m_destroy(O.m);
    if (O.ec) v90m_ec_destroy(O.ec);
    T_REPORT("test_answer_hst");
}
