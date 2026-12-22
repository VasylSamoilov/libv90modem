/* The answering modem's switch from V.22bis to HST through the V.42 XID
 * (modem/ans_hst.c ans_start_hst_xid, ans_legacy.c tick_v22; the HST-XID
 * spec, "The switch"), module level: answer_t with V.22bis, V.21 and the
 * three HST mode bits; a v42ec_t linked to it through answer_hst_link,
 * reset at CONNECTED, ticked every ms, line_stopped and _restored on the
 * data's stops and starts, as a host does (docs/error-control.md). The
 * caller is sim/hstxid (the Courier as recorded, [REC]) on test_answer_hst's
 * line (sim/v32line: mu-law at our side, 6 dB loss, a mild loop, 25 ms,
 * our hybrid's echo 15 dB down, -60 dBm0 of noise). Per sample.
 *
 *   xid_switch       XID from CONNECTED; commit at the DM; our V.22bis off
 *                    within 800 samples; our first AB exactly MS(935) after;
 *                    data 273 symbols later; the back lane locked within
 *                    500 ms of the caller's back channel; connected all the
 *                    while, retraining from the commit to the lock; HST
 *                    9600 / 450; 4 KiB to the caller, 256 octets from it;
 *                    no retrain counted
 *   back_on_ab       the caller's back channel on our AB: the same
 *   back300          flags 0x09: 300 back, lane 1 alone
 *   no_back          no back channel: ANS_END_HST_FAILED at our first AB +
 *                    3 s; the endpoint NO_EC at trained + 5 s
 *   dm_lost          the DM lost: commit by CARRIER (its carrier off, the line,
 *                    our carrier detect's release, HST_XID_CD_MS), then data
 *   dm_late_carrier  the DM 3.2 s after: NONE at 3 s; the caller's carrier
 *                    off: ANS_END_LOST after V22_LOSS_MS, never ANS_HST
 *   v22_1200         V.22 at 1200: NONE from CONNECTED, no set, LAPM
 *   retrain_after    answer_retrain after the switch: the Courier's training
 *                    again (AB 72, A C C B), data moving again
 *   mode_off         without ANS_MODE_HST_XID: NONE, no set, LAPM; our
 *                    samples and the endpoint's status as with no HST bit */
#include <stdint.h>
#include <math.h>
#include "../modem/answer.h"
#include "../v42/v42.h"
#include "../sim/hstxid.h"
#include "../sim/v32line.h"
#include "test.h"

#define MS(ms) ((long)(ms) * 8)

static answer_t A;
static v42ec_t E;
static v42ec_cfg_t EC;
static hstxid_t X;
static v32line_t LN;

static hst_link_t *get(void *ctx, int *state) { return answer_hst_link((answer_t *)ctx, state); }
static int our_get(void *u) { return v42ec_tx_bit((v42ec_t *)u); }
static void our_put(void *u, int b) { v42ec_rx_bit((v42ec_t *)u, b); }
static int16_t sat16(double v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : floor(v + 0.5)); }
static double peer(void *u, double rx) { return hstxid_tick((hstxid_t *)u, sat16(rx)); }

/* what a run saw, in samples (-1 never) */
typedef struct {
    long conn, commit, stop, ab, data, back, lock, moved, end, trained, noec, none_at, hst_at;
    int conn_state, by, lane_other, ended_conn, retr_bad, retrains, mod, bitrate, rx_bitrate, end_code;
    int got_set, cp_phase, comp;
    long rt_at, rt_moved;            /* retrain_after: answer_retrain's sample; data moving again */
    int rt_ret, rt_s1, rt_accb;
    uint32_t txh;
    size_t to_c, from_c;
    int ok_to, ok_from;
    v42ec_status_t st;
} run_t;

static uint8_t pat(size_t i, int k) { return (uint8_t)(i * 29u + (size_t)k * 77u + (i >> 7)); }

static void line_init(void)
{
    static const double loop4[] = { 0.3, 1.0, -0.5, 0.3 };
    v32line_cfg c;
    memset(&c, 0, sizeof c);
    c.mulaw = 1; c.loss_db = 6; c.delay = 200; c.taps = loop4; c.ntaps = 4;
    c.near_db = 15; c.c_near_db = 15; c.far_db = c.c_far_db = 300;
    c.noise_a_dbm0 = -60; c.noise_c_dbm0 = -60; c.seed = 7;
    v32line_init(&LN, &c);
}

/* > 0: answer_retrain this long after HST data first moved (retrain_after) */
static long retrain_after_ms = -1;

/* one call: modes, the caller's config, max samples; data to and from the
 * caller once HST data moves (to, from octets) */
static void call(run_t *r, unsigned modes, const hstxid_cfg *xc, long max, size_t to, size_t from, long stop_after_end)
{
    answer_cfg ac;
    long n, ended = -1;
    int was_conn = 0, was_moving = 0;
    int16_t last_tx = 0;
    size_t wr_e = 0, wr_c = 0, k;
    static uint8_t got_c[8192], got_e[4096];
    memset(r, 0, sizeof *r);
    r->conn = r->commit = r->stop = r->ab = r->data = r->back = r->lock = r->moved = r->end = -1;
    r->trained = r->noec = r->none_at = r->hst_at = -1;
    r->rt_at = r->rt_moved = -1;
    r->conn_state = -1;
    r->txh = 2166136261u;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = modes; ac.getbit = our_get; ac.putbit = our_put; ac.user = &E;
    answer_init(&A, &ac);
    v42ec_cfg_default(&EC, 0);
    EC.mnp.enable = 1;
    v42ec_init(&E, &EC);
    if (modes & ANS_MODE_HST_LINKED) v42ec_set_link(&E, get, &A);
    line_init();
    hstxid_init(&X, xc);
    for (n = 0; n < max; n++) {
        int moving, st;
        int16_t rx = v32line_tick(&LN, last_tx, peer, &X);
        int16_t tx = answer_tick(&A, rx);
        last_tx = tx;
        r->txh = (r->txh ^ (uint16_t)tx) * 16777619u;
        if (n % 8 == 7) v42ec_tick(&E, 1);
        if (A.connected && !was_conn) {
            was_conn = 1; r->conn = n;
            v42ec_reset(&E, &EC);
            (void)answer_hst_link(&A, &r->conn_state);
        }
        if (was_conn && !A.connected && A.phase != ANS_FAILED) r->ended_conn = 1;
        moving = A.connected && !A.retraining && A.phase != ANS_FAILED;
        if (moving != was_moving) {
            if (moving) {
                v42ec_line_restored(&E);
                /* the rates when HST data first moves (the caller's 0x3R
                 * upshifts follow) */
                if (r->moved < 0 && A.modulation == ANS_MOD_HST) {
                    r->moved = n; r->mod = A.modulation; r->bitrate = A.bitrate; r->rx_bitrate = A.rx_bitrate;
                }
            }
            else if (A.connected) v42ec_line_stopped(&E);
            was_moving = moving;
        }
        (void)answer_hst_link(&A, &st);
        /* the commit and ans_start_hst_xid fall in the same sample */
        if (r->commit < 0 && A.phase == ANS_HST && A.u.hst.xid) { r->commit = n; r->by = A.u.hst.link.xid_by; }
        if (was_conn && st == HST_LINK_NONE && r->none_at < 0 && A.phase != ANS_FAILED) r->none_at = n;
        if (A.phase == ANS_HST) {
            hst_t *h = &A.u.hst;
            if (r->hst_at < 0) r->hst_at = n;
            if (r->stop < 0 && h->xs == HST_XS_GAP) r->stop = n;
            if (r->ab < 0 && h->xs == HST_XS_WAIT) r->ab = n;
            if (r->data < 0 && r->ab >= 0 && hst_ftx_in_data(&h->ftx)) r->data = n;
            if (r->trained < 0 && h->link.trained) r->trained = n;
            if (r->lock < 0 && r->ab >= 0 && hst_brx_locked(&h->det.rx[h->lane])) r->lock = n;
            if (h->xs == HST_XS_WAIT && hst_brx_locked(&h->det.rx[1 - h->lane])) r->lane_other++;
            if (r->commit >= 0 && r->lock < 0 && !A.retraining) r->retr_bad++;
        }
        if (retrain_after_ms > 0 && r->moved >= 0 && r->rt_at < 0 && n >= r->moved + MS(retrain_after_ms)) {
            r->rt_at = n;
            r->rt_ret = answer_retrain(&A);
        }
        if (r->rt_at >= 0 && A.phase == ANS_HST) {
            hst_t *h = &A.u.hst;
            /* not at the retrain's own sample: its newsym is the data
             * symbol begun there, before answer_retrain (on a symbol
             * boundary it read as a 73rd AB) */
            if (n > r->rt_at && h->ftx.tx.newsym && hst_ftx_seg(&h->ftx) == HST_SEG_S1) r->rt_s1++;
            if (hst_ftx_seg(&h->ftx) == HST_SEG_ACCB) r->rt_accb = 1;
            if (r->rt_moved < 0 && n > r->rt_at && moving) r->rt_moved = n;
        }
        if (r->back < 0 && hstxid_phase(&X) == HXP_HST && hstcall_state(hstxid_hst(&X)) == HC_BACK) r->back = n;
        if (r->noec < 0 && v42ec_state(&E) == V42EC_DISCONNECTED) {
            v42ec_status_t s; v42ec_get_status(&E, &s);
            if (s.reason == V42EC_R_NO_EC) r->noec = n;
        }
        /* data once HST data moves */
        if (moving && A.modulation == ANS_MOD_HST) {
            while (wr_e < to) {
                uint8_t d[64];
                size_t m = to - wr_e < sizeof d ? to - wr_e : sizeof d, room = v42ec_write_space(&E);
                if (room == 0) break;
                if (m > room) m = room;
                for (k = 0; k < m; k++) d[k] = pat(wr_e + k, 0);
                wr_e += v42ec_write(&E, d, m);
            }
            while (wr_c < from) {
                uint8_t b = pat(wr_c, 1);
                if (hstxid_write(&X, &b, 1) != 1) break;
                wr_c++;
            }
        }
        if (r->to_c < sizeof got_c) r->to_c += hstxid_read(&X, got_c + r->to_c, sizeof got_c - r->to_c);
        if (r->from_c < sizeof got_e) r->from_c += v42ec_read(&E, got_e + r->from_c, sizeof got_e - r->from_c);
        if (A.phase == ANS_FAILED && r->end < 0) { r->end = n; r->end_code = A.end; ended = n; }
        if (ended >= 0 && n - ended >= stop_after_end) break;
        if (to > 0 && r->to_c >= to && r->from_c >= from) break;
    }
    r->ok_to = r->to_c >= to;
    for (k = 0; k < to && r->ok_to; k++) if (got_c[k] != pat(k, 0)) r->ok_to = 0;
    r->ok_from = r->from_c >= from;
    for (k = 0; k < from && r->ok_from; k++) if (got_e[k] != pat(k, 1)) r->ok_from = 0;
    r->retrains = A.retrains;
    if (r->moved < 0) { r->mod = A.modulation; r->bitrate = A.bitrate; r->rx_bitrate = A.rx_bitrate; }
    r->got_set = X.v42.got_set;
    r->cp_phase = hstxid_phase(&X);
    v42ec_get_status(&E, &r->st);
    r->comp = r->st.comp_alg;
}

static unsigned xid_modes(void)
{
    return V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_HST | ANS_MODE_HST_LINKED | ANS_MODE_HST_XID;
}

static run_t R;

static void switch_checks(const char *name, const run_t *r, int rx_bps)
{
    printf("%s: CONNECTED at %ld (link %d); commit at %ld by %d; V.22bis off %ld later; first AB %ld after; "
           "data %ld after (symbols %ld); the caller's back at %ld, our lane locked %ld ms on; moving at %ld; "
           "HST %d / %d; %zu octets to it, %zu from it; retrains %d\n",
           name, r->conn, r->conn_state, r->commit, r->by, r->stop - r->commit, r->ab - r->stop,
           r->data - r->ab, (r->data - r->ab) * 3 / 10, r->back, (r->lock - r->back) / 8, r->moved,
           r->bitrate, r->rx_bitrate, r->to_c, r->from_c, r->retrains);
    CHECK_EQ_I(r->conn_state, HST_LINK_XID);
    CHECK(r->commit > r->conn);
    CHECK(r->stop >= r->commit && r->stop - r->commit <= 800);
    CHECK_EQ_I(r->ab - r->stop, MS(935));
    CHECK(labs(r->data - r->ab - 910) <= 4);
    /* the lock: 281 to 451 ms in these runs (0.7's back receiver); the bound is
     * half of HST_XID_BACK_MS, the switch's real limit, not the plan's 500 ms,
     * which left some 10 % margin (the line A review's Minor 4) */
    CHECK(r->back >= 0 && r->lock >= r->back && r->lock - r->back <= MS(HST_XID_BACK_MS / 2));
    CHECK_EQ_I(r->ended_conn, 0);
    CHECK_EQ_I(r->retr_bad, 0);
    CHECK_EQ_I(r->mod, ANS_MOD_HST);
    CHECK_EQ_I(r->bitrate, 9600);
    CHECK_EQ_I(r->rx_bitrate, rx_bps);
    CHECK(r->ok_to); CHECK(r->ok_from);
    CHECK_EQ_I(r->retrains, 0);
    CHECK_EQ_I(r->lane_other, 0);
}

static void xid_switch(void)
{
    hstxid_cfg c;
    hstxid_defaults(&c);
    call(&R, xid_modes(), &c, MS(40000), 4096, 256, 0);
    switch_checks("xid_switch", &R, 450);
    CHECK_EQ_I(R.by, HST_XID_BY_DM);
}

static void back_on_ab(void)
{
    hstxid_cfg c;
    hstxid_defaults(&c);
    c.gap_ms = -1;
    call(&R, xid_modes(), &c, MS(40000), 4096, 256, 0);
    switch_checks("back_on_ab", &R, 450);
}

static void back300(void)
{
    hstxid_cfg c;
    hstxid_defaults(&c);
    c.v42.flags = 0x09;
    c.hc.flags = 0x09;
    call(&R, xid_modes(), &c, MS(50000), 2048, 128, 0);
    switch_checks("back300", &R, 300);
    CHECK_EQ_I(A.u.hst.lane, 1);
}

static void no_back(void)
{
    hstxid_cfg c;
    hstxid_defaults(&c);
    c.no_back = 1;
    call(&R, xid_modes(), &c, MS(30000), 0, 0, MS(7000));
    printf("no_back: our first AB at %ld; the end %d at %ld (%ld ms after the AB); trained at %ld, NO_EC at %ld (%ld ms on)\n",
           R.ab, R.end_code, R.end, (R.end - R.ab) / 8, R.trained, R.noec, (R.noec - R.trained) / 8);
    CHECK_EQ_I(R.end_code, ANS_END_HST_FAILED);
    CHECK(labs(R.end - R.ab - MS(3000)) <= 8);
    CHECK(R.trained >= 0 && R.noec >= 0 && labs(R.noec - R.trained - MS(5000)) <= 16);
}

static void dm_lost(void)
{
    hstxid_cfg c;
    long dm_end;
    hstxid_defaults(&c);
    c.v42.lose_dm = 1;
    call(&R, xid_modes(), &c, MS(40000), 2048, 128, 0);
    dm_end = X.off_at - MS(113);          /* its carrier off is 113 ms after the DM's end */
    printf("dm_lost: the DM's end (its carrier off - 113 ms) at %ld; commit by %d at %ld (%ld ms on); our first AB "
           "%ld ms after its carrier off; data %zu / %zu\n",
           dm_end, R.by, R.commit, (R.commit - dm_end) / 8, (R.ab - X.off_at) / 8, R.to_c, R.from_c);
    CHECK_EQ_I(R.by, HST_XID_BY_CARRIER);
    /* its carrier off 113 ms after the DM, 25 ms of line, our V.22bis
     * carrier detect's release (some 85 ms), then HST_XID_CD_MS */
    CHECK(R.commit > dm_end && R.commit - dm_end <= MS(113 + 25 + 100 + HST_XID_CD_MS));
    /* the gap counted from where the DM would have ended (cd_run, our
     * carrier detect's release, its 113 ms to carrier off): our first AB
     * some 0.85 s after its carrier off, as after a DM (the recording:
     * 0.89 s), ahead of its back channel on its 969 ms timer; not 1.1 s */
    CHECK(R.ab - X.off_at >= MS(800) && R.ab - X.off_at <= MS(900));
    CHECK(R.ok_to); CHECK(R.ok_from);
    CHECK_EQ_I(R.mod, ANS_MOD_HST);
}

static void dm_late_carrier(void)
{
    hstxid_cfg c;
    long offered;
    hstxid_defaults(&c);
    c.v42.dm_ms = 3200;
    call(&R, xid_modes(), &c, MS(30000), 0, 0, MS(100));
    offered = R.none_at;
    printf("dm_late_carrier: NONE at %ld; the end %d at %ld; ANS_HST %s\n", R.none_at, R.end_code, R.end,
           R.hst_at >= 0 ? "entered" : "never");
    CHECK(offered > R.conn);
    CHECK_EQ_I(R.end_code, ANS_END_LOST);
    CHECK_EQ_I(R.hst_at, -1);
    CHECK(R.end > R.none_at);
}

static void lapm_case(const char *name, unsigned modes, int v22_1200, int want_mod)
{
    hstxid_cfg c;
    hstxid_defaults(&c);
    c.v22_1200 = v22_1200;
    call(&R, modes, &c, MS(12000), 0, 0, 0);
    printf("%s: CONNECTED %d at %ld, link %d; the caller read a set %d, its phase %d; endpoint %d protocol %d comp %d\n",
           name, R.mod, R.conn, R.conn_state, R.got_set, R.cp_phase, R.st.state, R.st.protocol, R.comp);
    CHECK_EQ_I(R.mod, want_mod);
    CHECK(R.conn_state == HST_LINK_NONE || !(modes & ANS_MODE_HST_LINKED));
    CHECK_EQ_I(R.got_set, 0);
    CHECK_EQ_I(R.cp_phase, HXP_LAPM);
    CHECK_EQ_I(R.st.state, V42EC_CONNECTED);
    CHECK_EQ_I(R.st.protocol, V42EC_PROTO_LAPM);
    CHECK_EQ_I(R.hst_at, -1);
}

static void v22_1200(void)
{
    lapm_case("v22_1200", xid_modes(), 1, ANS_MOD_V22);
}

static void mode_off(void)
{
    uint32_t h1;
    v42ec_status_t s1;
    lapm_case("mode_off", V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_HST | ANS_MODE_HST_LINKED, 0, ANS_MOD_V22BIS);
    h1 = R.txh; s1 = R.st;
    lapm_case("mode_off (no HST bit)", V8_MOD_V22 | V8_MOD_V21, 0, ANS_MOD_V22BIS);
    printf("mode_off: our samples 0x%08X and 0x%08X; the endpoint's status %s\n", (unsigned)h1, (unsigned)R.txh,
           memcmp(&s1, &R.st, sizeof s1) == 0 ? "the same" : "differs");
    CHECK_EQ_I(h1, R.txh);
    CHECK(memcmp(&s1, &R.st, sizeof s1) == 0);
}

/* a retrain of ours after the switch (fwd_retrain: v90m_retrain's path,
 * as a line hit's): the Courier's short training again, the only form a
 * Courier was seen to send and take [REC], not 0.7's; the caller's
 * receiver takes it and data moves again */
static void retrain_after(void)
{
    hstxid_cfg c;
    hstxid_defaults(&c);
    c.hc.force_kind = 0; c.hc.force_more[0].kind = c.hc.force_more[1].kind = 0;
    retrain_after_ms = 2000;
    call(&R, xid_modes(), &c, MS(60000), 8192, 256, 0);
    retrain_after_ms = -1;
    printf("retrain_after: answer_retrain %d at %ld; AB symbols %d, A C C B %s; data moving again %ld ms on; "
           "retrains %d; %zu octets to it, %zu from it\n", R.rt_ret, R.rt_at, R.rt_s1, R.rt_accb ? "sent" : "not sent",
           R.rt_moved >= 0 ? (R.rt_moved - R.rt_at) / 8 : -1, R.retrains, R.to_c, R.from_c);
    CHECK_EQ_I(R.rt_ret, 0);
    CHECK_EQ_I(R.rt_s1, HST_CR_AB);
    CHECK_EQ_I(R.rt_accb, 1);
    CHECK(R.rt_moved > R.rt_at);
    CHECK_EQ_I(R.retrains, 1);
    CHECK(R.ok_to); CHECK(R.ok_from);
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, 9);
    if (T_CASE(only, 1)) xid_switch();
    if (T_CASE(only, 2)) back_on_ab();
    if (T_CASE(only, 3)) back300();
    if (T_CASE(only, 4)) no_back();
    if (T_CASE(only, 5)) dm_lost();
    if (T_CASE(only, 6)) dm_late_carrier();
    if (T_CASE(only, 7)) v22_1200();
    if (T_CASE(only, 8)) mode_off();
    if (T_CASE(only, 9)) retrain_after();
    T_REPORT("test_ans_hstxid");
}
