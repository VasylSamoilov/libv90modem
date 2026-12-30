/* Whole V.34 calls over test/line34.h's line, shared by the tests of the
 * symbol rates: the answerer (V.8, then modem/v34ans) against the test peer
 * sim/v34peer, and our caller (modem/orig) against our answerer
 * (modem/answer); bit sources and sinks, transmit hashes. Test side only. */
#ifndef V90D_TEST_CALL34_H
#define V90D_TEST_CALL34_H
#include <stdio.h>
#include "test.h"
#include "dxline.h"
#include "line34.h"
#include "../modem/v8ans.h"
#include "../modem/v8msg.h"
#include "../modem/v34ans.h"
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "../sim/v34peer.h"

/* FNV-1a over 16-bit samples; `after` from the first sample `from` says so */
typedef struct { uint32_t all, after; int on; } hh_t;
static void hh_init(hh_t *h) { h->all = h->after = 2166136261u; h->on = 0; }
static void hh(hh_t *h, int16_t s, int from)
{
    h->all = (h->all ^ (uint16_t)s) * 16777619u;
    if (from) h->on = 1;
    if (h->on) h->after = (h->after ^ (uint16_t)s) * 16777619u;
}

/* 1: `after` begins at the end of the sender's Phase 2, not of its INFO0
 * state */
static int hh_from_training;

/* ---------------- the answering side: V.8, then v34ans ---------------- */
typedef struct { v8ans_t v8; v34ans_t m; v34ans_cfg cfg; int phase; } ans_t;
static ans_t A; static v34peer_t C; static line34_t L; static bend_t UA, UC; static hh_t HA, HC;

/* noise bursts into the answerer: from sample burst_from on,
 * burst_len samples of it every burst_period, RMS burst_rms */
static long burst_from = -1, burst_len, burst_period; static double burst_rms; static rng_t burst_rng;
/* a hole in the far signal the answerer hears, hole_len samples
 * from hole_at in each burst_period (burst_period - hole_len: just before
 * the burst), as silence or comfort noise at RMS hole_rms; our echo stays */
static long hole_len, hole_at; static double hole_rms;
static int16_t a_tick(void *u, int16_t rx)
{
    ans_t *a = (ans_t *)u;
    int16_t tx = 0;
    if (burst_from >= 0 && L.n >= burst_from && (L.n - burst_from) % burst_period < burst_len) {
        double v = rx + burst_rms * rng_gauss(&burst_rng);
        rx = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (burst_from >= 0 && hole_len > 0 && L.n >= burst_from) {
        /* the far signal muted (the line's mute, before our echo is added:
         * what our canceller works on keeps the echo) over the next hole;
         * comfort noise in it, the far signal replaced */
        long ph = (L.n - burst_from) % burst_period, start = L.n - ph + hole_at;
        if (start + hole_len <= L.n) start += burst_period;
        L.c.mute_ca_from = start; L.c.mute_ca_to = start + hole_len;
        if (hole_rms > 0 && L.n > start && L.n <= start + hole_len) {
            double v = rx + hole_rms * rng_gauss(&burst_rng);
            rx = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    if (a->phase == 0) {
        if (v8ans_tick(&a->v8, rx, &tx) == V8A_DONE) {
            if (a->v8.result == V8A_RES_OK && a->v8.selected == 1) { v34ans_init(&a->m, &a->cfg); a->phase = 1; }
            else a->phase = 2;
        }
    } else if (a->phase == 1) {
        tx = v34ans_tick(&a->m, rx);
    }
    hh(&HA, tx, a->phase == 1 && (hh_from_training ? a->m.state != V34A_PHASE2 : a->m.p2.state != P2N_INFO0));
    return tx;
}
static int16_t c_tick(void *u, int16_t rx)
{
    v34peer_t *c = (v34peer_t *)u;
    int16_t t = v34peer_tick(c, rx);
    hh(&HC, t, hh_from_training && c->state > VP_PHASE2);
    return t;
}

static void ans_start(const line34_cfg *lc, v34ans_cfg *ac, v34peer_cfg *pc)
{
    v8_menu_t local;
    memset(&A, 0, sizeof A);
    bend_init(&UA, &A.m.dx, 0xACE1, 0xBEEF1); bend_init(&UC, &C.dx, 0xBEEF1, 0xACE1);
    ac->getbit = bend_get; ac->putbit = bend_put; ac->user = &UA;
    pc->dx.getbit = bend_get; pc->dx.putbit = bend_put; pc->dx.user = &UC;
    A.cfg = *ac;
    memset(&local, 0, sizeof local);
    local.call_function = V8_CALLF_DATA; local.modes = V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21; local.n_mod_octets = 3;
    local.has_pcm = 1; local.pcm = V8_PCM_DIGITAL;
    v8ans_init(&A.v8, 8000, (int16_t)(ac->level * 181 / 128), &local);
    v34peer_init(&C, pc); line34_init(&L, lc);
    hh_init(&HA); hh_init(&HC);
}

/* force_n > 0: both ends' MPs ask at least force_n x 2400 bit/s for what
 * they receive, also where the error measured on Phase 4's TRN allows less.
 * It is set between v34dx's set_mp_limits and the first bit of the MP, so
 * that a test can carry a chosen rate over its line.
 * past: how many MPs asked less before they were raised */
static int force_n, past;
static void top_mp(v34dx_t *d)
{
    uint8_t *rx;
    if (!force_n || d->state != DX_P4_MP || !d->tx_next || d->in_reneg) return;
    rx = d->cfg.answer ? &d->mp.max_ca : &d->mp.max_ac;
    if (*rx < force_n) { *rx = (uint8_t)force_n; past++; }
}

static void ans_run(long samples)
{
    long i;
    for (i = 0; i < samples; i++) {
        (void)line34_step(&L, a_tick, &A, c_tick, &C);
        if (A.m.dx.tx_starts == 0) UA.seen_tx = 0;
        if (A.m.dx.rx_starts == 0) UA.seen_rx = 0;
        if (C.dx.tx_starts == 0) UC.seen_tx = 0;
        if (C.dx.rx_starts == 0) UC.seen_rx = 0;
        top_mp(&A.m.dx); top_mp(&C.dx);
    }
}

static int ans_to_data(int max_ms)
{
    long end = L.n + 8L * max_ms;
    while (L.n < end) {
        ans_run(8);
        if (A.phase == 1 && A.m.state == V34A_DATA && C.state == VP_DATA) return 1;
        if (A.phase == 2 || (A.phase == 1 && A.m.state == V34A_ENDED) || C.state == VP_ENDED) return 0;
    }
    return 0;
}

/* data both ways for secs seconds: every bit, none wrong */
static void ans_data_ok(int secs, long *bits_a, long *bits_c)
{
    UA.sink.n = UA.sink.errs = UC.sink.n = UC.sink.errs = 0;
    ans_run(8000L * secs);
    CHECK_EQ_I(A.m.state, V34A_DATA); CHECK_EQ_I(C.state, VP_DATA);
    CHECK(UA.sink.n > (long)(secs - 1) * A.m.dx.rx_rate); CHECK(UC.sink.n > (long)(secs - 1) * A.m.dx.tx_rate);
    CHECK_EQ_I(UA.sink.errs, 0); CHECK_EQ_I(UC.sink.errs, 0);
    if (bits_a) *bits_a = UA.sink.n;
    if (bits_c) *bits_c = UC.sink.n;
}

/* ---------------- the calling side: modem/orig against modem/answer ---------------- */
static answer_t AA; static orig_t O; static bend_t U2a, U2o; static hh_t H2a, H2o;

static int16_t aa_tick(void *u, int16_t rx)
{
    int16_t t = answer_tick((answer_t *)u, rx);
    hh(&H2a, t, AA.phase == ANS_V34 && (hh_from_training ? AA.v34.state != V34A_PHASE2
                                        : AA.v34.state == V34A_PHASE2 && AA.v34.p2.state != P2N_INFO0));
    return t;
}
static int16_t o_tick(void *u, int16_t rx)
{
    int16_t t = orig_tick((orig_t *)u, rx);
    hh(&H2o, t, O.phase == ORIG_V34 && (hh_from_training ? O.e.v34.state != V34O_PHASE2 : O.e.v34.p2.state != P2L_INFO0));
    return t;
}

#define MODES (V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21)
/* P2N_SR_2743, P2N_SR_2800: offered too by the answerer, by the caller */
static uint8_t a_sr_on, o_sr_on;

static void orig_start(const line34_cfg *lc, int law, int o_law, unsigned a_modes, unsigned o_opts, int max_bps)
{
    answer_cfg ac; orig_cfg oc;
    memset(&AA, 0, sizeof AA); memset(&O, 0, sizeof O);
    bend_init(&U2a, &AA.v34.dx, 0xACE1, 0xBEEF1); bend_init(&U2o, &O.e.v34.dx, 0xBEEF1, 0xACE1);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = MODES | a_modes; ac.getbit = bend_get; ac.putbit = bend_put; ac.user = &U2a;
    ac.v34_sr_on = a_sr_on;
    answer_init(&AA, &ac);
    if (law == 2) { p2d_cfg pc = AA.p2cfg; pc.alaw = 1; answer_v90_cfg(&AA, &pc); }
    answer_v90_line(&AA, lc->io_delay, max_bps, max_bps);
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = MODES; oc.getbit = bend_get; oc.putbit = bend_put; oc.user = &U2o;
    oc.law = o_law; oc.opts = o_opts; oc.max_tx_bps = oc.max_rx_bps = max_bps;
    oc.v34_sr_on = o_sr_on;
    orig_init(&O, &oc);
    line34_init(&L, lc);
    hh_init(&H2a); hh_init(&H2o);
}

static void orig_run(long samples)
{
    long i;
    for (i = 0; i < samples; i++) {
        (void)line34_step(&L, aa_tick, &AA, o_tick, &O);
        if (AA.v34.dx.tx_starts == 0) U2a.seen_tx = 0;
        if (AA.v34.dx.rx_starts == 0) U2a.seen_rx = 0;
        if (O.e.v34.dx.tx_starts == 0) U2o.seen_tx = 0;
        if (O.e.v34.dx.rx_starts == 0) U2o.seen_rx = 0;
        top_mp(&AA.v34.dx);
        if (O.phase == ORIG_V34) top_mp(&O.e.v34.dx);
    }
}

static int both_moving(void) { return O.connected && orig_moving(&O) && AA.connected && answer_moving(&AA); }

static int orig_to_data(int max_ms)
{
    long end = L.n + 8L * max_ms;
    while (L.n < end) {
        orig_run(8);
        if (both_moving()) return 1;
        if (AA.phase == ANS_FAILED || O.phase == ORIG_FAILED) return 0;
    }
    return 0;
}

static void orig_data_ok(int secs)
{
    U2a.sink.n = U2a.sink.errs = U2o.sink.n = U2o.sink.errs = 0;
    orig_run(8000L * secs);
    CHECK_EQ_I(both_moving(), 1);
    CHECK(U2a.sink.n > (long)(secs - 1) * O.bitrate); CHECK(U2o.sink.n > (long)(secs - 1) * O.rx_bitrate);
    CHECK_EQ_I(U2a.sink.errs, 0); CHECK_EQ_I(U2o.sink.errs, 0);
}

/* test_v34call's base line: mu-law or A-law at the answerer, 3 ms each way,
 * an echo at each end */
static void line_base(line34_cfg *lc, int law)
{
    memset(lc, 0, sizeof *lc);
    lc->law = law; lc->d_ca = 24; lc->d_ac = 20; lc->gain = 0.5; lc->echo_a = 0.3; lc->echo_c = 0.3;
}
#endif
