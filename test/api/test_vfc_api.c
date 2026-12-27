/* V.FC through the public API (V90M_MOD_VFC, issue #43, experimental):
 * the numbers and the configuration rules (either role, not in the
 * defaults), then our answerer against sim/vfccall (a V.FC caller, 4-wire,
 * one sample each way): V90M_CONN_VFC at 14400 both ways (its rate), a
 * line of text each way read back whole, the phase names on the way, and
 * the caller's loss (VFCA_ERR_LOST). Then our caller against our answerer,
 * both through the API: V.FC both ways with the frames each logs, at 28800
 * (the line clean), and under each end's rate ceilings (#72); the answerer
 * as the Courier forced to V.FC (V.FC and V.21 without V.8: the plain
 * tone); against an answerer with V.8 and V.FC (ANSam with the ID), V.8
 * and V.34, or V.FC with V.FC alone on offer (#70); our caller
 * with V.FC against an answerer without it (the same modulation as
 * without V.FC, CM at the same time), and with V.FC alone (V90M_END_NO_COMMON).
 * Then the levels: the ID under our answer tone, each end's data under
 * tx_level. Then the cleardowns, either role: ours (a Courier's), and the
 * hearing end's carrier held until the far one has gone (700 ms at most).
 * Last the link supervisor.
 * Linked with the development archive (sim/vfccall). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "../../api/v90modem_priv.h"
#include "../../sim/vfccall.h"

/* the noise of supervised(): our receiver's mean about 16 dB */
#define VFC_SUP_SIGMA 220.0

static v90m_t *an; static v90m_async_t *an_a, *cl_a;
static vfccall_t cl;
static int16_t a_rx;
static int connects, gone, mute;
static void on_event(void *u, v90m_event ev) { (void)u; if (ev == V90M_EV_CONNECTED) connects++; if (ev == V90M_EV_ENDED) gone++; }

static void step(void)
{
    int16_t a_tx;
    v90m_process_linear(an, &a_rx, &a_tx, 1);
    a_rx = mute ? 0 : vfccall_tick(&cl, a_tx);
}

static void test_cfg(void)
{
    v90m_cfg c;
    v90m_t *m;
    int err;
    printf("the numbers and the rules\n");
    CHECK_EQ_I(V90M_MOD_VFC, 0x4000);
    {
        /* no call yet: nothing valid */
        v90m_vfc f;
        v90m_t *m0;
        v90m_cfg_default(&c);
        c.modulations |= V90M_MOD_VFC;
        m0 = v90m_create(&c, &err);
        CHECK(m0 != NULL);
        if (m0) {
            CHECK_EQ_I(v90m_get_vfc(m0, &f, sizeof f), (int)sizeof f);
            CHECK_EQ_I(f.valid, 0); CHECK_EQ_I(f.idle_bits, -1); CHECK_EQ_I(f.onset_ms, -1); CHECK_EQ_I(f.c[0], 0);
            v90m_destroy(m0);
        }
    }
    {
        /* (0.8.11) the start-up's diagnosis: nothing before a call, nor
         * calling; V90M_OPT_NO_VFC_WEBTV_T1 in .options, either role */
        v90m_vfc_start st;
        v90m_t *m0;
        unsigned role;
        CHECK_EQ_I(V90M_OPT_NO_VFC_WEBTV_T1, 0x0001);
        /* (0.8.12) appended after reserved0, e_after_sw the last octets: no
         * padding before or after them */
        CHECK_EQ_I(offsetof(v90m_vfc_start, s_late), offsetof(v90m_vfc_start, e_after_sw) + sizeof(int));
        /* (0.8.13) appended after e_after_sw, rec the last octets */
        /* (0.9.0) clock_ppm and rockwell appended after rec */
        CHECK_EQ_I(offsetof(v90m_vfc_start, clock_ppm), offsetof(v90m_vfc_start, rec) + 6 * sizeof(uint32_t));
        CHECK_EQ_I(offsetof(v90m_vfc_start, rockwell) + sizeof(int), offsetof(v90m_vfc_start, post_ones));
        CHECK_EQ_I(offsetof(v90m_vfc_start, r_repeated) + sizeof(int), offsetof(v90m_vfc_start, retrain_requests));
        CHECK_EQ_I(offsetof(v90m_vfc_start, s_ms), offsetof(v90m_vfc_start, reserved0) + sizeof(int));
        for (role = 0; role < 2; role++) {
            v90m_cfg_default(&c);
            if (role) c.role = V90M_ROLE_ORIGINATE;
            c.modulations |= V90M_MOD_VFC; c.options = V90M_OPT_NO_VFC_WEBTV_T1;
            err = 99; m0 = v90m_create(&c, &err);
            CHECK(m0 != NULL); CHECK_EQ_I(err, V90M_OK);
            if (!m0) continue;
            CHECK_EQ_I(v90m_get_vfc_start(m0, &st, sizeof st), (int)sizeof st);
            CHECK_EQ_I(st.size, sizeof st); CHECK_EQ_I(st.valid, 0); CHECK_EQ_I(st.error, 0);
            CHECK_EQ_I(st.rx_sw, -1); CHECK_EQ_I(st.line_db10, -1); CHECK_EQ_I(st.t1_sw, 0);
            CHECK_EQ_I(st.r_ours, 0); CHECK_EQ_I(st.win_bits, 0); CHECK_EQ_I(st.reserved0, 0);
            CHECK_EQ_I(st.s_ms, -1); CHECK_EQ_I(st.s_dbm10, -999); CHECK_EQ_I(st.res_dbm10, -999); CHECK_EQ_I(st.e_after_sw, -1);
            v90m_destroy(m0);
        }
    }
    CHECK_EQ_I(V90M_CONN_VFC, V90M_CONN_V23 + 1);
    CHECK(strcmp(v90m_conn_name(V90M_CONN_VFC), "V.FC") == 0);
    CHECK_EQ_I(V90M_CONN_V32, V90M_CONN_VFC + 1);      /* (Unreleased: appended after it) */
    /* off by default, either role */
    v90m_cfg_default(&c);
    CHECK(!(c.modulations & V90M_MOD_VFC));
    c.role = V90M_ROLE_ORIGINATE; v90m_cfg_default(&c);
    CHECK(!(c.modulations & V90M_MOD_VFC));
    /* answering: with the defaults, or alone */
    v90m_cfg_default(&c); c.modulations |= V90M_MOD_VFC;
    err = 99; m = v90m_create(&c, &err); CHECK(m != NULL); CHECK_EQ_I(err, V90M_OK);
    c.modulations = V90M_MOD_VFC;
    CHECK_EQ_I(v90m_reset(m, &c), V90M_OK);
    v90m_destroy(m);
    /* calling (0.9.0): with the defaults, or alone */
    v90m_cfg_default(&c); c.role = V90M_ROLE_ORIGINATE; c.modulations |= V90M_MOD_VFC;
    err = 99; m = v90m_create(&c, &err); CHECK(m != NULL); CHECK_EQ_I(err, V90M_OK);
    c.modulations = V90M_MOD_VFC;
    CHECK_EQ_I(v90m_reset(m, &c), V90M_OK);
    v90m_destroy(m);
}

static void print_bits(uint32_t b) { int i; for (i = 0; i < 25; i++) putchar('0' + (int)((b >> i) & 1u)); }

/* v90m_get_vfc: the caller's frames, ours, as a call log would print them */
static void check_frames(void)
{
    static const uint32_t fixed[7] = { 0x1C13EF0u, 0x1E25E55u, 0x1404E61u, 0x1417E12u, 0x1C00E03u, 0x1800E07u, 0x1207EF7u };
    v90m_vfc f;
    v90m_status st;
    int i;
    CHECK_EQ_I(v90m_get_vfc(an, &f, sizeof f), (int)sizeof f);
    CHECK_EQ_I(f.size, sizeof f);
    printf("  V.FC frames: onset %d ms, idle %d bits, other %d\n", f.onset_ms, f.idle_bits, f.c_other);
    for (i = 0; i < 5; i++) {
        printf("    C%d ", i); print_bits(f.c[i]); printf(" x%d\n", f.c_copies[i]);
        CHECK_EQ_I(f.c[i], cl.c_cf[i]);
        CHECK(f.c_copies[i] >= 3);
    }
    for (i = 0; i < 7; i++) { printf("    A%d ", i); print_bits(f.a[i]); printf("\n"); CHECK_EQ_I(f.a[i], fixed[i]); }
    CHECK_EQ_I(f.valid, 1);
    CHECK_EQ_I(f.reserved0, 0);
    CHECK_EQ_I(f.c_other, 0);
    CHECK(f.onset_ms > 300 && f.onset_ms < 700);
    CHECK(f.idle_bits >= 0 && f.idle_bits % 2 == 0);
    /* v90m_status.vfc: the same */
    CHECK_EQ_I(v90m_get_status(an, &st, sizeof st), (int)sizeof st);
    CHECK(memcmp(&st.vfc, &f, sizeof f) == 0);
    /* a short size: the prefix; NULLs refused */
    memset(&f, 0xAA, sizeof f);
    CHECK_EQ_I(v90m_get_vfc(an, &f, sizeof f.size + sizeof f.valid), (int)sizeof f);
    CHECK_EQ_I(f.size, sizeof f.size + sizeof f.valid); CHECK_EQ_I(f.valid, 1);
    CHECK_EQ_I(f.c[0], 0xAAAAAAAAu);
    CHECK_EQ_I(v90m_get_vfc(NULL, &f, sizeof f), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_vfc(an, NULL, sizeof f), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_vfc(an, &f, sizeof f.size - 1), V90M_EINVAL);
}

static void test_call(void)
{
    static const char to_an[] = "V.FC, caller to answerer: 0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n";
    static const char to_cl[] = "V.FC, answerer to caller: abcdefghijklmnopqrstuvwxyz 9876543210\r\n";
    v90m_cfg c;
    v90m_state s;
    v90m_diag d;
    char ga[128], gc[128];
    size_t na = 0, nc = 0;
    long k, at = -1;
    int err, saw_tone = 0, saw_train = 0;
    printf("a V.FC caller\n");
    an_a = v90m_async_create(&err); cl_a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.modulations |= V90M_MOD_VFC;
    c.getbit = v90m_async_getbit; c.putbit = v90m_async_putbit; c.user = an_a; c.on_event = on_event;
    an = v90m_create(&c, &err);
    CHECK(an != NULL);
    if (!an) return;
    vfccall_init(&cl, v90m_async_getbit, v90m_async_putbit, cl_a);
    for (k = 0; k < 8000L * 20; k++) {
        step();
        v90m_get_state(an, &s);
        v90m_get_diag(an, &d);
        saw_tone |= d.selected == V90M_CONN_VFC && d.phase == V90M_PHASE_TONE;
        saw_train |= d.selected == V90M_CONN_VFC && d.phase == V90M_PHASE_TRAIN;
        if (s.moving && vfccall_data(&cl)) { at = k; break; }
    }
    v90m_get_diag(an, &d);
    printf("  moving at %.2f s: %s, %d / %d bit/s; diag: %s, %s, error %s\n", at / 8000.0, v90m_conn_name(s.modulation),
           (int)s.tx_bps, (int)s.rx_bps, v90m_conn_name(d.selected), v90m_phase_name(d.phase), v90m_err_name(d.error));
    CHECK(at > 0);
    CHECK_EQ_I(s.modulation, V90M_CONN_VFC);
    CHECK_EQ_I(d.selected, V90M_CONN_VFC); CHECK_EQ_I(d.phase, V90M_PHASE_DATA); CHECK_EQ_I(d.error, 0);
    CHECK_EQ_I(s.tx_bps, 14400); CHECK_EQ_I(s.rx_bps, 14400);
    CHECK_EQ_I(saw_tone, 1); CHECK_EQ_I(saw_train, 1);
    CHECK_EQ_I(connects, 1);
    check_frames();
    /* a line each way */
    CHECK_EQ_I((int)v90m_async_write(cl_a, (const uint8_t *)to_an, strlen(to_an)), (int)strlen(to_an));
    CHECK_EQ_I((int)v90m_async_write(an_a, (const uint8_t *)to_cl, strlen(to_cl)), (int)strlen(to_cl));
    for (k = 0; k < 8000 && (na < strlen(to_an) || nc < strlen(to_cl)); k++) {
        step();
        na += v90m_async_read(an_a, (uint8_t *)ga + na, sizeof ga - 1 - na);
        nc += v90m_async_read(cl_a, (uint8_t *)gc + nc, sizeof gc - 1 - nc);
    }
    ga[na] = 0; gc[nc] = 0;
    printf("  the answerer read %d octets, the caller %d\n", (int)na, (int)nc);
    CHECK(strcmp(ga, to_an) == 0); CHECK(strcmp(gc, to_cl) == 0);
    /* the caller gone: lost after 1 s, its cause named */
    mute = 1;
    for (k = 0; k < 8000L * 3 && !gone; k++) step();
    v90m_get_diag(an, &d);
    printf("  the caller gone: ended after %.2f s, %s, %s, data reached %d\n", k / 8000.0, v90m_err_name(d.error),
           v90m_conn_name(d.selected), d.data_reached);
    CHECK_EQ_I(gone, 1);
    CHECK(strcmp(v90m_err_name(d.error), "VFCA_ERR_LOST") == 0);
    CHECK_EQ_I(d.selected, V90M_CONN_VFC); CHECK_EQ_I(d.data_reached, 1);
    {
        /* kept after the end */
        v90m_vfc f;
        (void)v90m_get_vfc(an, &f, sizeof f);
        CHECK_EQ_I(f.valid, 1); CHECK_EQ_I(f.c[4], cl.c_cf[4]);
    }
    v90m_destroy(an);
    v90m_async_destroy(an_a); v90m_async_destroy(cl_a);
}

/* (0.9.0) the caller's retrain requests in data mode (vfccall_retrain, as
 * a Courier's after ATO1; vfc/README.md, "A retrain of the Courier's"):
 * each answered, v90m_state.retraining while it runs and data stopped
 * (V90M_EV_DATA_STOPPED, then V90M_EV_DATA_MOVING), counted in
 * v90m_stats.retrains, a line each way read back whole after it; three in
 * a row go through, the fourth ends the call V90M_END_RETRAIN_FAILED */
static int stops, moves;
static void on_event_rt(void *u, v90m_event ev)
{
    on_event(u, ev);
    if (ev == V90M_EV_DATA_STOPPED) stops++;
    if (ev == V90M_EV_DATA_MOVING) moves++;
}
/* A caller switching to C0 late cannot start a new 30 s timer. */
static void restart_deadline(void)
{
    v90m_state s;
    v90m_diag d;
    long k, req = -1;
    CHECK_EQ_I(vfccall_retrain(&cl), 0);
    for (k = 0; k < 32 * 8000L; k++) {
        if (k == 28 * 8000L)
            vfccall_restart_webtv(&cl, v90m_async_getbit, v90m_async_putbit, cl_a);
        step();
        v90m_get_state(an, &s);
        if (s.retraining && req < 0) req = k;
        if (s.end != V90M_END_NONE) break;
    }
    v90m_get_diag(an, &d);
    CHECK(req > 0 && cl.a0_heard > 0);
    CHECK_EQ_I(k - req, 30 * 8000L);
    CHECK_EQ_I(s.end, V90M_END_RETRAIN_FAILED);
    CHECK(strcmp(v90m_err_name(d.error), "VFCA_ERR_RETRAIN") == 0);
    CHECK_EQ_I(connects, 1); CHECK_EQ_I(stops, 1); CHECK_EQ_I(moves, 1);
}

enum { RT_SHORT, RT_RESTART, RT_3200, RT_3200_SHORT_S, RT_PROFILE, RT_VARIANT, RT_OTHER_C2, RT_FALLBACK, RT_DEADLINE };
static void test_retrain(int restart)
{
    static const char to_an[] = "V.FC after its retrain, caller to answerer\r\n";
    static const char to_cl[] = "V.FC after its retrain, answerer to caller\r\n";
    v90m_cfg c;
    v90m_state s;
    v90m_stats st;
    v90m_diag d;
    long k, at = -1;
    int err, i;
    int profile = restart == RT_FALLBACK || restart == RT_PROFILE || restart == RT_VARIANT || restart == RT_OTHER_C2;
    int overlap = restart == RT_3200 || restart == RT_3200_SHORT_S || (profile && restart != RT_OTHER_C2);
    printf("a V.FC caller's retrains%s\n", restart == RT_PROFILE ? " with repeated WebTV frames at 3200 baud" :
           restart == RT_FALLBACK ? " with a short R followed by a full restart" :
           restart == RT_VARIANT ? " with a different C3 at 3200 baud" :
           restart == RT_OTHER_C2 ? " with a different C2 at the original baud rate" :
           restart == RT_3200_SHORT_S ? " with a shorter S at 3200 baud" :
           restart == RT_3200 ? " with overlapping WebTV training at 3200 baud" :
           restart == RT_DEADLINE ? " at the deadline" : restart ? " starting with a full WebTV restart" : "");
    an_a = v90m_async_create(&err); cl_a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.modulations |= V90M_MOD_VFC;
    c.getbit = v90m_async_getbit; c.putbit = v90m_async_putbit; c.user = an_a; c.on_event = on_event_rt;
    connects = gone = mute = stops = moves = 0;
    an = v90m_create(&c, &err);
    CHECK(an != NULL);
    if (!an) return;
    vfccall_init(&cl, v90m_async_getbit, v90m_async_putbit, cl_a);
    if (restart) { vfccall_webtv(&cl); cl.rt_min_alt = UINT16_MAX; }
    for (k = 0; k < 8000L * 20; k++) {
        step();
        v90m_get_state(an, &s);
        if (s.moving && vfccall_data(&cl)) { at = k; break; }
    }
    CHECK(at > 0);
    for (k = 0; k < 8000; k++) step();      /* a second of data */
    if (restart == RT_DEADLINE) restart_deadline();
    for (i = 1; restart != RT_DEADLINE && i <= 4; i++) {
        uint32_t original = cl.c_cf[0];
        long req = -1, back = -1;
        int saw_rt = 0, full = (restart == RT_RESTART || overlap || profile) && i == 1, decoy_checked = 0;
        int fallback = full && restart == RT_FALLBACK;
        if (fallback) cl.rt_early_r = 0x89c5;
        CHECK_EQ_I(vfccall_retrain(&cl), 0);
        for (k = 0; k < 8000L * (full ? 16 : 3); k++) {
            if (fallback && k == 8000) {
                v90m_vfc_start log;
                CHECK_EQ_I(v90m_get_vfc_start(an, &log, sizeof log), (int)sizeof log);
                CHECK(s.retraining && !s.moving);
                CHECK_EQ_I(log.retrain_r, cl.rt_early_r);
                cl.rt_early_r = 0;  /* abandon R and hold the carrier */
            }
            if (full && k == 2 * 8000) {
                vfccall_restart_webtv(&cl, v90m_async_getbit, v90m_async_putbit, cl_a);
                if (profile) {
                    cl.c_cf[1] = 0x01125e25u;
                    if (restart != RT_OTHER_C2) cl.c_cf[2] = 0x01c5ce02u;
                    cl.c_cf[3] = restart == RT_VARIANT ? 0x01200ea3u : 0x01e00ee3u;
                } else if (overlap) {
                    cl.c_cf[3] = restart == RT_3200 ? 0x01a01e13u : 0x01000ec3u;
                }
                if (overlap) {
                    /* The shorter S puts its switch before our zeros end. */
                    cl.t1_s = restart == RT_3200 ? 336 : 180;
                    cl.t1_sw = cl.t1_s + VFC_SBAR_LEN + 7936;
                    vfccall_rate(&cl, &vfc_3200_14400);
                    vfc_rx_3200(&cl.rx);
                }
                vfccall_late(&cl, 2174);
                cl.s2.ones2 = 8; cl.wait_sync = 1;
            }
            /* Two correct copies followed by mismatches must not trigger
             * an answer. Then allow an uninterrupted run of matching C0. */
            if (full && k >= 2 * 8000 && !cl.ch_frame) {
                if (cl.ch_copy == 2) cl.c_cf[0] = original ^ 0x20u;
                if (cl.ch_copy == 20 && cl.c_cf[0] != original) {
                    CHECK_EQ_I(cl.a0_heard, -1);
                    CHECK(s.connected && s.retraining && !s.moving);
                    decoy_checked = 1;
                    cl.c_cf[0] = original;
                }
            }
            step();
            v90m_get_state(an, &s);
            saw_rt |= s.retraining;
            if (req < 0 && s.retraining) req = k;
            if (s.end != V90M_END_NONE) break;
            if (saw_rt && s.moving && vfccall_data(&cl)) { back = k; break; }
        }
        v90m_get_stats(an, &st);
        v90m_get_diag(an, &d);
        printf("  retrain %d: retraining from %.3f s after its request, moving again at %.3f s; %s %d / %d, retrains %u,"
               " stopped %d moving %d, the end %d (%s)\n", i, req / 8000.0, back / 8000.0, v90m_conn_name(s.modulation),
               (int)s.tx_bps, (int)s.rx_bps, st.retrains, stops, moves, (int)s.end, v90m_err_name(d.error));
        {
            v90m_vfc_start log;
            CHECK_EQ_I(v90m_get_vfc_start(an, &log, sizeof log), (int)sizeof log);
            CHECK_EQ_I(log.retrain_requests, i);
            CHECK_EQ_I(log.retrain_retries, full && !fallback ? 2 : 0);
            if (full) {
                CHECK(decoy_checked);
                if (overlap) {
                    CHECK_EQ_I(log.r_ours, VFC_RATE_14400);
                    CHECK_EQ_I(log.rx_sw, 7936);
                    CHECK(log.s_ms >= 60 && log.s_ms < 200);
                }
                CHECK(log.webtv && log.c0_webtv);
                CHECK_EQ_I(log.r_far, cl.s2.r);
                CHECK(cl.a0_heard > 0);
            }
            CHECK_EQ_I(log.retrain_rx, i < 4 ? 2 : 0);
            CHECK_EQ_I(log.retrain_r, !full && i < 4 ? cl.s2.r : 0);
            CHECK_EQ_I(log.retrain_e, !full && i < 4 ? cl.s2.e : 0);
        }
        if (i < 4) {
            CHECK(req > 0 && req < 8000 / 10);
            CHECK(back > req && back < (full ? 16 * 8000 : 8000 / 2));
            CHECK_EQ_I(s.end, V90M_END_NONE); CHECK_EQ_I(s.connected, 1); CHECK_EQ_I(s.retraining, 0);
            CHECK_EQ_I(s.modulation, V90M_CONN_VFC); CHECK_EQ_I(s.tx_bps, 14400); CHECK_EQ_I(s.rx_bps, 14400);
            CHECK_EQ_I(st.retrains, (unsigned)i); CHECK_EQ_I(stops, i); CHECK_EQ_I(moves, i + 1);
            CHECK_EQ_I(connects, 1);
            {
                /* a line each way, after it (what each receiver made of the
                 * other's signals before its request was heard, read and
                 * dropped first: V.42's to discard) */
                char ga[96], gc[96];
                size_t na = 0, nc = 0;
                for (k = 0; k < 800; k++) {
                    step();
                    (void)v90m_async_read(an_a, (uint8_t *)ga, sizeof ga);
                    (void)v90m_async_read(cl_a, (uint8_t *)gc, sizeof gc);
                }
                CHECK_EQ_I((int)v90m_async_write(cl_a, (const uint8_t *)to_an, strlen(to_an)), (int)strlen(to_an));
                CHECK_EQ_I((int)v90m_async_write(an_a, (const uint8_t *)to_cl, strlen(to_cl)), (int)strlen(to_cl));
                for (k = 0; k < 8000 && (na < strlen(to_an) || nc < strlen(to_cl)); k++) {
                    step();
                    na += v90m_async_read(an_a, (uint8_t *)ga + na, sizeof ga - 1 - na);
                    nc += v90m_async_read(cl_a, (uint8_t *)gc + nc, sizeof gc - 1 - nc);
                }
                ga[na] = 0; gc[nc] = 0;
                CHECK(strcmp(ga, to_an) == 0); CHECK(strcmp(gc, to_cl) == 0);
            }
        } else {
            /* the fourth in a row: the call ends as it begins */
            CHECK_EQ_I(s.end, V90M_END_RETRAIN_FAILED);
            CHECK_EQ_I(gone, 1);
            CHECK_EQ_I(st.retrains, 3u);
        }
    }
    v90m_destroy(an);
    v90m_async_destroy(an_a); v90m_async_destroy(cl_a);
}

/* ---- our caller against our answerer, both through the API ---- */
typedef struct { v90m_t *m; v90m_async_t *a; char got[128]; size_t n; int connects; } end_t;
static int  e_get(void *u) { return v90m_async_getbit(((end_t *)u)->a); }
static void e_put(void *u, int bit) { v90m_async_putbit(((end_t *)u)->a, bit); }
static void e_event(void *u, v90m_event ev) { if (ev == V90M_EV_CONNECTED) ((end_t *)u)->connects++; }
static end_t ec, ea;
static int16_t ec_rx, ea_rx;
static int end_level;   /* v90m_cfg.tx_level of the ends opened, 0: the default */
/* an answerer as the Courier forced to V.FC (S54=128 S56=64): V.FC and
 * nothing V.8 can offer, its tone plain ANS (no V.8) with the ID; our caller,
 * with V.8 to offer, takes V.FC only from such an answerer (#70) */
#define FORCED_VFC (V90M_MOD_V21 | V90M_MOD_VFC)
static int end_down, end_up;    /* v90m_cfg.max_down_bps, max_up_bps of the ends opened */

static void open_end(end_t *e, v90m_role role, unsigned mods)
{
    v90m_cfg c;
    int err;
    memset(e, 0, sizeof *e);
    e->a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods;
    if (role == V90M_ROLE_ANSWER && (mods == FORCED_VFC || mods == V90M_MOD_VFC)) c.options |= V90M_OPT_NO_V8;
    if (end_level) c.tx_level = end_level;
    c.max_down_bps = end_down; c.max_up_bps = end_up;
    c.getbit = e_get; c.putbit = e_put; c.on_event = e_event; c.user = e;
    e->m = v90m_create(&c, &err);
    CHECK(e->m != NULL);
}
static void close_ends(void)
{
    v90m_destroy(ec.m); v90m_async_destroy(ec.a);
    v90m_destroy(ea.m); v90m_async_destroy(ea.a);
}
static double ec_ss, ea_ss;     /* each end's sent, summed squares (step2) */
static void step2(long n)
{
    while (n-- > 0) {
        int16_t ct, at;
        v90m_process_linear(ec.m, &ec_rx, &ct, 1);
        v90m_process_linear(ea.m, &ea_rx, &at, 1);
        ec_ss += (double)ct * ct; ea_ss += (double)at * at;
        ea_rx = ct; ec_rx = at;
        ec.n += v90m_async_read(ec.a, (uint8_t *)ec.got + ec.n, sizeof ec.got - 1 - ec.n);
        ea.n += v90m_async_read(ea.a, (uint8_t *)ea.got + ea.n, sizeof ea.got - 1 - ea.n);
    }
}
/* samples to both ends moving, or -1 (an end, or 20 s) */
static long to_data(void)
{
    long k;
    v90m_state a, b;
    for (k = 0; k < 8000L * 20; k++) {
        step2(1);
        v90m_get_state(ec.m, &a); v90m_get_state(ea.m, &b);
        if (a.moving && b.moving) return k;
        if (a.end || b.end) return -1;
    }
    return -1;
}

static const char to_an2[] = "V.FC, our caller to our answerer\r\n";
static const char to_cl2[] = "V.FC, our answerer to our caller\r\n";

/* the answerer's modulations: V.FC and V.21, or V.FC alone */
static void both_vfc(unsigned answerer)
{
    static const uint32_t fixed_a[7] = { 0x1C13EF0u, 0x1E25E55u, 0x1404E61u, 0x1417E12u, 0x1C00E03u, 0x1800E07u, 0x1207EF7u };
    static const uint32_t fixed_c[5] = { 0x1C13EF0u, 0x1E25E55u, 0x1417E12u, 0x1C00E03u, 0x1207EF7u };
    static const int copies[5] = { 0, 4, 4, 4, 11 };   /* C0's: until A0 is heard */
    v90m_state sc, sa;
    v90m_diag d;
    v90m_vfc fc, fa;
    long k;
    int i;
    printf("our caller and our answerer, both with V.FC, the answerer forced to it%s\n", answerer == V90M_MOD_VFC ? ", nothing else" : "");
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_V34 | V90M_MOD_V32BIS | V90M_MOD_V22 | V90M_MOD_V21 | V90M_MOD_VFC);
    open_end(&ea, V90M_ROLE_ANSWER, answerer);
    if (!ec.m || !ea.m) return;
    k = to_data();
    v90m_get_state(ec.m, &sc); v90m_get_state(ea.m, &sa);
    v90m_get_diag(ec.m, &d);
    printf("  moving at %.2f s: caller %s %d/%d, answerer %s %d/%d; caller's diag %s, %s\n", k / 8000.0,
           v90m_conn_name(sc.modulation), sc.tx_bps, sc.rx_bps, v90m_conn_name(sa.modulation), sa.tx_bps, sa.rx_bps,
           v90m_conn_name(d.selected), v90m_phase_name(d.phase));
    CHECK(k > 0);
    CHECK_EQ_I(sc.modulation, V90M_CONN_VFC); CHECK_EQ_I(sa.modulation, V90M_CONN_VFC);
    CHECK_EQ_I(sc.tx_bps, 28800); CHECK_EQ_I(sc.rx_bps, 28800);
    CHECK_EQ_I(sa.tx_bps, 28800); CHECK_EQ_I(sa.rx_bps, 28800);
    CHECK_EQ_I(sc.used_v8, 0);
    CHECK_EQ_I(d.selected, V90M_CONN_VFC); CHECK_EQ_I(d.phase, V90M_PHASE_DATA);
    CHECK_EQ_I(ec.connects, 1); CHECK_EQ_I(ea.connects, 1);
    /* the frames: the caller's log has ours fixed and the answerer's heard;
     * the answerer's has ours decoded */
    CHECK_EQ_I(v90m_get_vfc(ec.m, &fc, sizeof fc), (int)sizeof fc);
    CHECK_EQ_I(v90m_get_vfc(ea.m, &fa, sizeof fa), (int)sizeof fa);
    printf("  caller's log: valid %d, alternation at %d ms, other %d; C x", fc.valid, fc.onset_ms, fc.c_other);
    for (i = 0; i < 5; i++) printf(" %d", fc.c_copies[i]);
    printf("\n");
    CHECK_EQ_I(fc.valid, 1); CHECK_EQ_I(fc.idle_bits, -1); CHECK_EQ_I(fc.c_other, 0); CHECK_EQ_I(fc.reserved0, 0);
    CHECK(fc.onset_ms > 700 && fc.onset_ms < 1000);     /* its alternation, after our 800 Hz and marker */
    CHECK(fc.c_copies[0] >= 3);
    for (i = 0; i < 5; i++) {
        CHECK_EQ_I(fc.c[i], fixed_c[i]); CHECK_EQ_I(fa.c[i], fixed_c[i]);
        if (i) CHECK_EQ_I(fc.c_copies[i], copies[i]);
    }
    for (i = 0; i < 7; i++) CHECK_EQ_I(fc.a[i], fixed_a[i]);
    /* a line each way */
    v90m_async_write(ec.a, (const uint8_t *)to_an2, strlen(to_an2));
    v90m_async_write(ea.a, (const uint8_t *)to_cl2, strlen(to_cl2));
    step2(8000);
    ec.got[ec.n] = ea.got[ea.n] = 0;
    printf("  the answerer read %d octets, the caller %d\n", (int)ea.n, (int)ec.n);
    CHECK(!strcmp(ea.got, to_an2)); CHECK(!strcmp(ec.got, to_cl2));
    /* the answerer gone: the caller's carrier lost after 1 s, its cause named */
    {
        int16_t z = 0, ct;
        v90m_state s;
        for (k = 0; k < 8000L * 3; k++) { v90m_process_linear(ec.m, &z, &ct, 1); v90m_get_state(ec.m, &s); if (s.end) break; }
        v90m_get_diag(ec.m, &d);
        printf("  the answerer gone: the caller ended after %.2f s, %s, %s, data reached %d\n", k / 8000.0,
               v90m_err_name(d.error), v90m_conn_name(d.selected), d.data_reached);
        CHECK_EQ_I(s.end, V90M_END_LOST);
        CHECK(strcmp(v90m_err_name(d.error), "VFCC_ERR_LOST") == 0);
        CHECK_EQ_I(d.selected, V90M_CONN_VFC); CHECK_EQ_I(d.data_reached, 1);
        CHECK_EQ_I(v90m_get_vfc(ec.m, &fc, sizeof fc), (int)sizeof fc);
        CHECK_EQ_I(fc.valid, 1); CHECK_EQ_I(fc.a[6], fixed_a[6]);   /* kept after the end */
    }
    close_ends();
}

/* our caller against an answerer that offers V.8 as well as V.FC (ANSam
 * with the ID, as the Courier at its defaults: es69-we-call-best went V.FC
 * at 14400 where V.8 gave V.34): V.8, no later; our caller with V.FC
 * alone (nothing V.8 can offer) still takes V.FC from it (#70) */
static void ansam_answerer(void)
{
    static const unsigned mods = V90M_MOD_V34 | V90M_MOD_V32BIS | V90M_MOD_V22 | V90M_MOD_V21;
    v90m_state sc, sa;
    v90m_diag d;
    long k;
    printf("an answerer with V.8 and V.FC (ANSam and the ID)\n");
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, mods | V90M_MOD_VFC); open_end(&ea, V90M_ROLE_ANSWER, mods | V90M_MOD_VFC);
    if (!ec.m || !ea.m) return;
    k = to_data();
    v90m_get_state(ec.m, &sc); v90m_get_state(ea.m, &sa);
    v90m_get_diag(ec.m, &d);
    printf("  our caller with V.8 to offer: moving at %.2f s, %s %d/%d (V.8 %d), the answerer %s; caller's diag %s\n", k / 8000.0,
           v90m_conn_name(sc.modulation), sc.tx_bps, sc.rx_bps, sc.used_v8, v90m_conn_name(sa.modulation), v90m_conn_name(d.selected));
    CHECK(k > 0);
    CHECK_EQ_I(sc.used_v8, 1); CHECK_EQ_I(sa.used_v8, 1);
    CHECK_EQ_I(sc.modulation, V90M_CONN_V34); CHECK_EQ_I(sa.modulation, V90M_CONN_V34);
    CHECK_EQ_I(d.selected, V90M_CONN_V34);
    close_ends();
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_VFC); open_end(&ea, V90M_ROLE_ANSWER, mods | V90M_MOD_VFC);
    if (!ec.m || !ea.m) return;
    k = to_data();
    v90m_get_state(ec.m, &sc); v90m_get_state(ea.m, &sa);
    printf("  our caller with V.FC alone: moving at %.2f s, %s %d/%d (V.8 %d), the answerer %s\n", k / 8000.0,
           v90m_conn_name(sc.modulation), sc.tx_bps, sc.rx_bps, sc.used_v8, v90m_conn_name(sa.modulation));
    CHECK(k > 0);
    CHECK_EQ_I(sc.modulation, V90M_CONN_VFC); CHECK_EQ_I(sa.modulation, V90M_CONN_VFC);
    CHECK_EQ_I(sc.tx_bps, 28800); CHECK_EQ_I(sc.used_v8, 0);     /* the line clean: V.FC's fastest (#72) */
    close_ends();
}

/* our caller with V.FC on, against an answerer without it: the call goes as
 * without (the same modulation), CM at the same time; with V.FC alone, ended */
static void caller_others(void)
{
    static const unsigned mods = V90M_MOD_V34 | V90M_MOD_V32BIS | V90M_MOD_V22 | V90M_MOD_V21;
    v90m_state sc, sa;
    long k0, k1;
    printf("our caller with V.FC, an answerer without\n");
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, mods); open_end(&ea, V90M_ROLE_ANSWER, mods);
    if (!ec.m || !ea.m) return;
    k0 = to_data();
    v90m_get_state(ec.m, &sc);
    close_ends();
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, mods | V90M_MOD_VFC); open_end(&ea, V90M_ROLE_ANSWER, mods);
    if (!ec.m || !ea.m) return;
    k1 = to_data();
    v90m_get_state(ec.m, &sa);
    printf("  without V.FC: %s at %.2f s; with: %s at %.2f s (%+.2f s), V.8 %d\n", v90m_conn_name(sc.modulation), k0 / 8000.0,
           v90m_conn_name(sa.modulation), k1 / 8000.0, (k1 - k0) / 8000.0, sa.used_v8);
    CHECK(k0 > 0); CHECK(k1 > 0);
    CHECK_EQ_I(sa.modulation, sc.modulation); CHECK_EQ_I(sa.used_v8, 1);
    CHECK_EQ_I((int)(k1 - k0), 0);
    {
        v90m_vfc f;
        CHECK_EQ_I(v90m_get_vfc(ec.m, &f, sizeof f), (int)sizeof f);
        CHECK_EQ_I(f.valid, 0);
    }
    close_ends();
    /* V.FC alone: nothing in common once the tone has no ID */
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_VFC); open_end(&ea, V90M_ROLE_ANSWER, mods);
    if (!ec.m || !ea.m) return;
    k1 = to_data();
    v90m_get_state(ec.m, &sc);
    printf("  V.FC alone: end %d (V90M_END_NO_COMMON %d)\n", (int)sc.end, (int)V90M_END_NO_COMMON);
    CHECK(k1 < 0); CHECK_EQ_I(sc.end, V90M_END_NO_COMMON);
    close_ends();
}

/* the levels (vfc/vfc.h VFC_ANS_RMS), at the bench's tx_level 3961
 * (-12 dBm0): our answer tone at it; the ID under the tone 11.0 dB as the
 * spec's (the tone with V.FC less the tone without: the same tone, so the
 * difference is the ID); each end's data 7.1 dB under tx_level (the
 * spec's -17.3 dBm0 under its -10.2 tone). With the ID 4 dB under the
 * tone a Courier missed a V.32bis start-up (vfc/README.md, "Level") */
static double db(double a, double b) { return 10.0 * log10(a / b); }
static void levels(void)
{
    const int lv = 3961;
    end_t *with = &ea, *without = &ec;
    double tone = 0, id = 0;
    long k;
    printf("the levels at tx_level %d\n", lv);
    end_level = lv;
    open_end(with, V90M_ROLE_ANSWER, V90M_MOD_V34 | V90M_MOD_VFC);
    open_end(without, V90M_ROLE_ANSWER, V90M_MOD_V34);
    if (!with->m || !without->m) return;
    for (k = 0; k < 8000L * 2; k++) {
        int16_t z = 0, a, b;
        v90m_process_linear(with->m, &z, &a, 1);
        v90m_process_linear(without->m, &z, &b, 1);
        tone += (double)b * b; id += (double)(a - b) * (a - b);
    }
    printf("  the answer tone %.1f dB re tx_level, the ID %.1f dB under it\n",
           db(tone / (8000.0 * 2), (double)lv * lv), db(tone, id));
    CHECK(id > 0);
    CHECK(fabs(db(tone, id) - 11.0) < 0.3);
    close_ends();
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_V34 | V90M_MOD_VFC);
    open_end(&ea, V90M_ROLE_ANSWER, FORCED_VFC);
    end_level = 0;
    if (!ec.m || !ea.m) return;
    k = to_data();
    CHECK(k > 0);
    step2(4000);
    ec_ss = ea_ss = 0;
    step2(16000);
    printf("  data: the caller's %.1f dB re tx_level, the answerer's %.1f dB\n",
           db(ec_ss / 16000.0, (double)lv * lv), db(ea_ss / 16000.0, (double)lv * lv));
    CHECK(fabs(db(ec_ss / 16000.0, (double)lv * lv) + 7.1) < 0.3);
    CHECK(fabs(db(ea_ss / 16000.0, (double)lv * lv) + 7.1) < 0.3);
    close_ends();
}

/* Cleardowns in data mode, either role, our two ends on a clean 4-wire
 * line (vfc/vfc.h VFC_CD_*, VFC_HOLD_MS):
 * - one end's v90m_cleardown: V90M_OK, 80 ms more of the host's bits, then
 *   a Courier's own cleardown (a pattern, its reversal, R with no rate 150
 *   times), its carrier on to the end, then V90M_END_CLEARDOWN_OURS
 *   (VFC_CD_END symbols, 451 ms). The other hears it (vfc_rx_data) and
 *   holds its carrier, the host's bits, until that carrier has gone (its
 *   20 ms blocks) and VFC_HOLD_TAIL_MS more, then ends
 *   V90M_END_CLEARDOWN_FAR; its own
 *   v90m_cleardown in the hold is V90M_OK and changes nothing.
 * - the far end's carrier on after its cleardown (noise on the line once
 *   it has ended): the hold's cap, VFC_HOLD_MS from the hearing.
 * - both ends' cleardowns, the second 20 ms after the first: each hears
 *   the other's while its own goes, and its R goes on while the other's
 *   carrier is on, so neither lets go before the cap: both end
 *   V90M_END_CLEARDOWN_OURS, the later hearer at its cap, the other within
 *   two blocks of it.
 * Before data mode, V90M_ESTATE */
#define CD_END_SAMPLES (VFC_CD_END * 7 / 3)
#define CD_R_SAMPLES   ((VFC_CD_DATA + VFC_CD_PRE + VFC_CD_REV) * 7 / 3)  /* our R's first sample */
#define CD_HEARD_MIN   (CD_R_SAMPLES + 39 * 7 / 3)     /* the far's R heard (vfc_rx_data): 3 Rs and the line, */
#define CD_HEARD_MAX   (CD_R_SAMPLES + 100 * 7 / 3)    /* within 100 symbols of its start */
#define CD_HOLD        (8L * VFC_HOLD_MS)
#define CD_BLOCKS      (2 * 160 + 40)                  /* the quiet seen: two 20 ms blocks and the line */
#define CD_TAIL        (8L * VFC_HOLD_TAIL_MS)         /* then this much more */
typedef struct { long loud_to, end_at; int end; } cd_seen_t;
static uint32_t cd_lcg = 777u;
static double cd_noise(void)
{
    double s = 0;
    int i;
    for (i = 0; i < 12; i++) { cd_lcg = cd_lcg * 1103515245u + 12345u; s += (cd_lcg >> 8) / 16777216.0; }
    return s - 6.0;
}
/* from data mode: the first end's v90m_cleardown at sample 0, the
 * second's at b_at (-1 never; its result in *b_rc), both ends run sample
 * by sample until both have ended (2 s at most); once the first has
 * ended, noise of rms sigma into the second (0 none). Each end's last
 * sample over 200 and its end */
static void cd_run(int caller_first, long b_at, int *b_rc, double sigma, cd_seen_t *sa, cd_seen_t *sb)
{
    end_t *a = caller_first ? &ec : &ea, *b = caller_first ? &ea : &ec;
    int16_t *b_rx = b == &ec ? &ec_rx : &ea_rx;
    v90m_state st;
    long k;
    sa->loud_to = sb->loud_to = sa->end_at = sb->end_at = -1;
    sa->end = sb->end = 0;
    CHECK_EQ_I(v90m_cleardown(a->m), V90M_OK);
    for (k = 0; k < 8000L * 2 && (sa->end_at < 0 || sb->end_at < 0); k++) {
        int16_t ct, at, xa, xb;
        if (k == b_at) *b_rc = v90m_cleardown(b->m);
        v90m_process_linear(ec.m, &ec_rx, &ct, 1);
        v90m_process_linear(ea.m, &ea_rx, &at, 1);
        ea_rx = ct; ec_rx = at;
        xa = caller_first ? ct : at; xb = caller_first ? at : ct;
        if (xa > 200 || xa < -200) sa->loud_to = k;
        if (xb > 200 || xb < -200) sb->loud_to = k;
        if (sigma > 0 && sa->end_at >= 0) {
            double x = *b_rx + sigma * cd_noise();
            *b_rx = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
        }
        if (sa->end_at < 0) { v90m_get_state(a->m, &st); if (st.end) { sa->end_at = k; sa->end = st.end; } }
        if (sb->end_at < 0) { v90m_get_state(b->m, &st); if (st.end) { sb->end_at = k; sb->end = st.end; } }
    }
}
static int cd_open(void)
{
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_V34 | V90M_MOD_VFC);
    open_end(&ea, V90M_ROLE_ANSWER, FORCED_VFC);
    if (!ec.m || !ea.m) return 0;
    CHECK_EQ_I(v90m_cleardown(ec.m), V90M_ESTATE);
    CHECK_EQ_I(v90m_cleardown(ea.m), V90M_ESTATE);
    CHECK(to_data() > 0);
    step2(8000);
    return 1;
}
static void cd_print(const char *what, int caller_first, const cd_seen_t *sa, const cd_seen_t *sb)
{
    printf("  %s, the %s first: its carrier to %.4f s, ended at %.4f s, %d; the %s's to %.4f s, ended at %.4f s, %d\n",
           what, caller_first ? "caller" : "answerer", sa->loud_to / 8000.0, sa->end_at / 8000.0, sa->end,
           caller_first ? "answerer" : "caller", sb->loud_to / 8000.0, sb->end_at / 8000.0, sb->end);
}
/* (0.8.12) a connected call's end, a cleardown either way: the answerer's
 * v90m_vfc_start error 0, the start-up's (0.8.11 showed the engine's
 * VFCA_ERR_CLEARDOWN once it had heard the caller's: the end
 * V90M_END_CLEARDOWN_FAR, modem/ans_vfc.c) */
static void cd_start_error(void)
{
    v90m_vfc_start st;
    v90m_diag d;
    CHECK_EQ_I(v90m_get_vfc_start(ea.m, &st, sizeof st), (int)sizeof st);
    v90m_get_diag(ea.m, &d);
    printf("    the answerer's v90m_vfc_start: valid %d, error %d; v90m_diag %s\n", st.valid, st.error,
           d.error ? v90m_err_name(d.error) : "none");
    CHECK_EQ_I(st.valid, 1); CHECK_EQ_I(st.error, 0);
    CHECK(st.e_after_sw > 0);
}
static void hangup_one(int caller_first)
{
    cd_seen_t sa, sb;
    int b_rc = -99;
    /* ours, and the far end's hold */
    if (!cd_open()) return;
    cd_run(caller_first, 8L * 300, &b_rc, 0, &sa, &sb);
    cd_print("one cleardown", caller_first, &sa, &sb);
    cd_start_error();       /* the caller first: the engine's VFCA_ERR_CLEARDOWN (V90M_END_CLEARDOWN_FAR) */
    CHECK_EQ_I(sa.end, V90M_END_CLEARDOWN_OURS);
    CHECK(sa.end_at >= CD_END_SAMPLES - 8 && sa.end_at <= CD_END_SAMPLES + 8);
    CHECK(sa.loud_to >= CD_END_SAMPLES - 8 * VFC_CD_TAIL * 7 / 3);    /* its carrier on to the tail */
    CHECK_EQ_I(b_rc, V90M_OK);                                        /* in the hold: changes nothing */
    CHECK_EQ_I(sb.end, V90M_END_CLEARDOWN_FAR);
    CHECK(sb.loud_to >= sa.loud_to);                                  /* held to the other's end */
    CHECK(sb.end_at > sa.loud_to + CD_TAIL && sb.end_at <= sa.loud_to + CD_BLOCKS + CD_TAIL);
    close_ends();
    /* the far carrier on after its cleardown: the cap */
    if (!cd_open()) return;
    cd_run(caller_first, -1, &b_rc, 2000.0, &sa, &sb);
    cd_print("its carrier on", caller_first, &sa, &sb);
    cd_start_error();
    CHECK_EQ_I(sa.end, V90M_END_CLEARDOWN_OURS);
    CHECK_EQ_I(sb.end, V90M_END_CLEARDOWN_FAR);
    CHECK(sb.end_at >= CD_HEARD_MIN + CD_HOLD && sb.end_at <= CD_HEARD_MAX + CD_HOLD);
    CHECK(sb.loud_to >= sb.end_at - 8);
    close_ends();
    /* both, 20 ms apart */
    if (!cd_open()) return;
    cd_run(caller_first, 8L * 20, &b_rc, 0, &sa, &sb);
    cd_print("both, 20 ms apart", caller_first, &sa, &sb);
    cd_start_error();
    CHECK_EQ_I(b_rc, V90M_OK);
    CHECK_EQ_I(sa.end, V90M_END_CLEARDOWN_OURS);
    CHECK_EQ_I(sb.end, V90M_END_CLEARDOWN_OURS);
    /* the second hears the first's R first, and lets go at its cap */
    CHECK(sb.end_at >= CD_HEARD_MIN + CD_HOLD && sb.end_at <= CD_HEARD_MAX + CD_HOLD);
    CHECK(sa.end_at > sb.end_at && sa.end_at <= sb.end_at + CD_BLOCKS);
    CHECK(sa.loud_to >= sb.loud_to && sb.loud_to >= sb.end_at - 8);
    close_ends();
}
static void hangup(void)
{
    printf("cleardowns\n");
    hangup_one(0);
    hangup_one(1);
}

/* the link supervisor (#52, stage 7), either role: the measurements and
 * the records. A clean line: none. Noise into one end at once, its mean
 * 1 dB under vfc_limit_db10(14400), the decoder still in step: one shadow
 * record, the cause a step (it came within a second), give up (V.FC's one
 * rung), the margin under 0; none at the other end. The far
 * carrier gone: the engine's own record, vfc_lost, give up, and the call
 * ends V90M_END_LOST a second on */
static uint32_t nz_lcg = 12345u;
static double gauss(void)
{
    double a = 0;
    int i;
    for (i = 0; i < 12; i++) { nz_lcg = nz_lcg * 1103515245u + 12345u; a += (nz_lcg >> 8) / 16777216.0; }
    return a - 6.0;
}
/* n samples, noise of rms sigma (or silence: sigma < 0) into the end us */
static void step2n(long n, const end_t *us, double sigma)
{
    while (n-- > 0) {
        int16_t ct, at;
        double x;
        v90m_process_linear(ec.m, &ec_rx, &ct, 1);
        v90m_process_linear(ea.m, &ea_rx, &at, 1);
        ea_rx = ct; ec_rx = at;
        if (sigma != 0) {
            int16_t *in = us == &ec ? &ec_rx : &ea_rx;
            x = sigma < 0 ? 0 : *in + sigma * gauss();
            *in = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
        }
    }
}
static int records(v90m_t *m, v90m_decision *d, int max)
{
    int k = 0;
    v90m_decision x;
    while (v90m_get_decision(m, &x, sizeof x) > 0) {
        printf("    %s%s, %s (cause %d); SNR %.1f mean %.1f margin %.1f, evidence %03x\n", x.shadow ? "shadow: " : "",
               v90m_rule_name(x.rule), v90m_action_name(x.action), (int)x.cause, x.snr_db10 / 10.0, x.avg_db10 / 10.0,
               x.margin_db10 / 10.0, x.evid);
        if (k < max) d[k] = x;
        k++;
    }
    return k;
}
static void sup_one(int caller_hears)
{
    end_t *us = caller_hears ? &ec : &ea, *far = caller_hears ? &ea : &ec;
    v90m_decision d[8];
    v90m_state st;
    int n;
    printf("  the %s's receiver\n", caller_hears ? "caller" : "answerer");
    ec_rx = ea_rx = 0;
    open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_V34 | V90M_MOD_VFC);
    open_end(&ea, V90M_ROLE_ANSWER, FORCED_VFC);
    if (!ec.m || !ea.m) return;
    CHECK(to_data() > 0);
    step2n(8000L * 3, us, 0);
    CHECK_EQ_I(records(us->m, d, 8), 0);
    CHECK_EQ_I(records(far->m, d, 8), 0);
    step2n(8000L * 3, us, VFC_SUP_SIGMA);
    n = records(us->m, d, 8);
    CHECK_EQ_I(n, 1);
    if (n >= 1) {
        CHECK_EQ_I(d[0].shadow, 1);
        CHECK_EQ_I(d[0].rule, V90M_RULE_SUP_STEP);
        CHECK_EQ_I(d[0].action, V90M_ACT_GIVE_UP);
        CHECK_EQ_I(d[0].modulation, V90M_CONN_VFC);
        CHECK(d[0].margin_db10 < 0 && d[0].avg_db10 > 110);
        CHECK_EQ_I(d[0].fit_bps, V90M_NA);
        CHECK(!(d[0].evid & (V90M_EVID_DEAD | V90M_EVID_LOST)));
    }
    CHECK_EQ_I(records(far->m, d, 8), 0);
    step2n(8000L * 2, us, 0);
    (void)records(us->m, d, 8);
    step2n(8000L * 3 / 2, us, -1);
    v90m_get_state(us->m, &st);
    CHECK_EQ_I(st.end, V90M_END_LOST);
    n = records(us->m, d, 8);
    CHECK(n >= 1 && n <= 8);
    if (n >= 1 && n <= 8) {
        CHECK_EQ_I(d[n - 1].shadow, 0);
        CHECK_EQ_I(d[n - 1].rule, V90M_RULE_VFC_LOST);
        CHECK_EQ_I(d[n - 1].action, V90M_ACT_GIVE_UP);
        CHECK_EQ_I(d[n - 1].cause, V90M_CAUSE_RX_LOST);
        CHECK(d[n - 1].evid & V90M_EVID_LOST);
    }
    close_ends();
}
static void supervised(void)
{
    printf("the link supervisor (14400: VFC_SUP_SIGMA is set for its limit)\n");
    end_down = 14400;
    sup_one(0);
    sup_one(1);
    end_down = 0;
}

/* each end's ceilings (v90m_cfg max_down_bps, max_up_bps): one rate both
 * ways, under the lower of each end's two; the fastest both offer */
static void ceilings(void)
{
    static const struct { int cd, cu, ad, au, want; } k[] = {
        { 0, 19200, 24000, 0, 19200 },          /* the caller's max_up, the lower */
        { 26400, 0, 0, 21600, 21600 },          /* the answerer's max_up */
        { 16800, 16800, 0, 0, 16800 },
        { 0, 0, 1, 0, 14400 },                  /* under 14400: 14400, V.FC's lowest */
    };
    unsigned i;
    printf("rate ceilings, our caller to our answerer\n");
    for (i = 0; i < sizeof k / sizeof k[0]; i++) {
        v90m_state sc, sa;
        long n;
        ec_rx = ea_rx = 0;
        end_down = k[i].cd; end_up = k[i].cu;
        open_end(&ec, V90M_ROLE_ORIGINATE, V90M_MOD_V34 | V90M_MOD_VFC);
        end_down = k[i].ad; end_up = k[i].au;
        open_end(&ea, V90M_ROLE_ANSWER, FORCED_VFC);  /* V.FC, not V.8's V.34 (#70) */
        end_down = end_up = 0;
        if (!ec.m || !ea.m) return;
        n = to_data();
        v90m_get_state(ec.m, &sc); v90m_get_state(ea.m, &sa);
        printf("  caller %d / %d, answerer %d / %d: moving at %.2f s, %s %d/%d and %d/%d\n", k[i].cd, k[i].cu, k[i].ad,
               k[i].au, n / 8000.0, v90m_conn_name(sc.modulation), sc.tx_bps, sc.rx_bps, sa.tx_bps, sa.rx_bps);
        CHECK(n > 0);
        CHECK_EQ_I(sc.modulation, V90M_CONN_VFC); CHECK_EQ_I(sa.modulation, V90M_CONN_VFC);
        CHECK_EQ_I(sc.tx_bps, k[i].want); CHECK_EQ_I(sc.rx_bps, k[i].want);
        CHECK_EQ_I(sa.tx_bps, k[i].want); CHECK_EQ_I(sa.rx_bps, k[i].want);
        close_ends();
    }
}

/* ---- v90m_get_vfc_start (0.8.11): the start-up's diagnosis ---- */
enum { SD_COURIER, SD_NO_E, SD_WEBTV, SD_MARK, SD_LATE, SD_RETRY, SD_WIDE };
#define WEBTV_CX 0x1700E08u     /* the frame a WebTV sends after its C3 (sim/vfccall.c) */

/* our answerer (with options) against sim/vfccall as peer says, to both
 * ends in data mode or the answerer's end: its diagnosis then */
static void sd_run(unsigned options, int peer, v90m_vfc_start *st, v90m_diag *d)
{
    v90m_cfg c;
    int err;
    long k;
    an_a = v90m_async_create(&err); cl_a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.modulations |= V90M_MOD_VFC; c.options = options;
    c.getbit = v90m_async_getbit; c.putbit = v90m_async_putbit; c.user = an_a; c.on_event = on_event;
    connects = gone = mute = 0; a_rx = 0;
    an = v90m_create(&c, &err);
    CHECK_EQ_I(err, V90M_OK);
    vfccall_init(&cl, v90m_async_getbit, v90m_async_putbit, cl_a);
    if (peer == SD_NO_E) cl.s2.e_reps = 0;
    if (peer == SD_WIDE) {
        vfccall_webtv(&cl);
        cl.s2.r = VFC_RATE_ALL;
    }
    if (peer == SD_WEBTV || peer == SD_LATE || peer == SD_RETRY) vfccall_webtv(&cl);
    if (peer == SD_LATE) { vfccall_late(&cl, 18000); cl.tx_gain = 2053; }    /* (0.8.12) after us, -6 dB, its E 6 s late */
    if (peer == SD_RETRY) {
        vfccall_late(&cl, 2174); cl.tx_gain = 2053;
        cl.s2.ones2 = 8; cl.wait_sync = 2;
    }
    if (peer == SD_MARK) { cl.cx = WEBTV_CX; cl.cx_reps = 5; }
    for (k = 0; k < 8000L * 20 && !gone && !(connects && vfccall_data(&cl)); k++) step();
    CHECK_EQ_I(v90m_get_vfc_start(an, st, sizeof *st), (int)sizeof *st);
    v90m_get_diag(an, d);
    printf("  %s: %s at %.2f s; switch heard %d, R %04X, ours %04X (line %.1f dB), misses %d, our switch %d%s,"
           " the mark %d (C0 the WebTV's %d), last %d bits %016llX\n",
           peer == SD_WIDE ? "wide offer" : peer == SD_NO_E ? "no E" : peer == SD_WEBTV ? "a WebTV" : peer == SD_MARK ? "the mark" : peer == SD_LATE ? "a late WebTV" : peer == SD_RETRY ? "a stalled WebTV" : "a Courier",
           st->error ? v90m_err_name(st->error) : "data", k / 8000.0, st->rx_sw, (unsigned)st->r_far,
           (unsigned)st->r_ours, st->line_db10 / 10.0, st->known_bad, st->t1_sw,
           (options & V90M_OPT_NO_VFC_WEBTV_T1) ? " (V90M_OPT_NO_VFC_WEBTV_T1)" : "", st->webtv, st->c0_webtv,
           st->win_bits, (unsigned long long)st->win);
    CHECK_EQ_I(st->size, sizeof *st); CHECK_EQ_I(st->valid, 1); CHECK_EQ_I(st->reserved0, 0);
    printf("    its S at %d ms (%.1f dBm0, our residue %.1f dBm0), its E %d symbols after its switch\n", st->s_ms, st->s_dbm10 / 10.0,
           st->res_dbm10 / 10.0, st->e_after_sw);
    CHECK_EQ_I(st->c0, cl.c_cf[0]);
    CHECK_EQ_I(st->known_bad < 10, 1);
    /* (0.9.0) the caller's clock: ours here (no line between), so not a
     * Rockwell's (test_ans has one); measured once our sequence 2 began */
    printf("    its clock %+d ppm, a Rockwell's %d\n", st->clock_ppm, st->rockwell);
    CHECK_EQ_I(st->rockwell, 0);
    CHECK_EQ_I(st->r_repeated, peer == SD_RETRY);
    CHECK(st->clock_ppm > -100 && st->clock_ppm < 100);
}
static void sd_close(void)
{
    v90m_destroy(an);
    v90m_async_destroy(an_a); v90m_async_destroy(cl_a);
}

static void held_request(int initial_r, int retries)
{
    long k;
    v90m_vfc_start again;
    v90m_diag d;
    /* Hold the request through all answers, then drop the carrier. */
    cl.rt_min_alt = UINT16_MAX;
    for (k = 0; k < 8000; k++) step();
    CHECK_EQ_I(vfccall_retrain(&cl), 0);
    for (k = 0; k < 4 * 8000 && !gone; k++) {
        if (k == 1330 * 8) mute = 1;
        step();
    }
    v90m_get_diag(an, &d);
    CHECK_EQ_I(gone, 1);
    CHECK(strcmp(v90m_err_name(d.error), "VFCA_ERR_LOST") == 0);
    CHECK_EQ_I(v90m_get_vfc_start(an, &again, sizeof again), (int)sizeof again);
    CHECK_EQ_I(again.error, 0); CHECK_EQ_I(again.r_far, initial_r);
    CHECK_EQ_I(again.retrain_requests, 1); CHECK_EQ_I(again.retrain_retries, retries);
    CHECK_EQ_I(again.retrain_rx, 0); CHECK_EQ_I(again.retrain_r, 0); CHECK_EQ_I(again.retrain_e, 0);
    CHECK(again.retrain_symbols > 2 * VFC_CD_LEN);
    /* Old callers still receive exactly the original prefix. */
    again.retrain_requests = -1;
    CHECK_EQ_I(v90m_get_vfc_start(an, &again, offsetof(v90m_vfc_start, retrain_requests)), (int)sizeof again);
    CHECK_EQ_I(again.size, offsetof(v90m_vfc_start, retrain_requests));
    CHECK_EQ_I(again.retrain_requests, -1);
}

static void start_diag(void)
{
    v90m_vfc_start st, again;
    v90m_diag d;
    long k;
    printf("the start-up's diagnosis (v90m_get_vfc_start)\n");
    /* a caller with no E: VFCA_ERR_NO_E, the diagnosis frozen there */
    sd_run(0, SD_NO_E, &st, &d);
    CHECK_EQ_I(gone, 1);
    CHECK(strcmp(v90m_err_name(st.error), "VFCA_ERR_NO_E") == 0);
    CHECK_EQ_I(st.error, d.error);
    CHECK_EQ_I(st.rx_sw, 8191); CHECK_EQ_I(st.t1_sw, 8191);
    CHECK_EQ_I(st.r_far, 0x88C5);                   /* the test caller's 14400 */
    CHECK(st.r_ours != 0 && (st.r_ours & 0x8000)); CHECK(st.line_db10 >= 200);
    CHECK_EQ_I(st.win_bits, 64); CHECK(st.win != 0);
    CHECK_EQ_I(st.webtv, 0); CHECK_EQ_I(st.c0_webtv, 0); CHECK_EQ_I(st.cx, 0);
    for (k = 0; k < 8000; k++) step();
    CHECK_EQ_I(v90m_get_vfc_start(an, &again, sizeof again), (int)sizeof again);
    CHECK(memcmp(&st, &again, sizeof st) == 0);
    /* a short size: the prefix; a longer one zeroed past ours; NULLs refused */
    {
        unsigned char big[sizeof st + 16];
        size_t i;
        int zero = 1;
        memset(&again, 0xAA, sizeof again);
        CHECK_EQ_I(v90m_get_vfc_start(an, &again, offsetof(v90m_vfc_start, rx_sw)), (int)sizeof again);
        CHECK_EQ_I(again.size, offsetof(v90m_vfc_start, rx_sw)); CHECK_EQ_I(again.error, st.error);
        CHECK_EQ_I(again.rx_sw, (int)0xAAAAAAAA);
        memset(big, 0xAA, sizeof big);
        CHECK_EQ_I(v90m_get_vfc_start(an, (v90m_vfc_start *)(void *)big, sizeof big), (int)sizeof st);
        for (i = sizeof st; i < sizeof big; i++) zero &= big[i] == 0;
        CHECK_EQ_I(zero, 1);
    }
    CHECK_EQ_I(v90m_get_vfc_start(NULL, &st, sizeof st), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_vfc_start(an, NULL, sizeof st), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_vfc_start(an, &st, sizeof st.size - 1), V90M_EINVAL);
    sd_close();
    /* a Courier: through, nothing of the mark */
    sd_run(0, SD_COURIER, &st, &d);
    CHECK_EQ_I(connects, 1); CHECK_EQ_I(st.error, 0);
    CHECK_EQ_I(st.rx_sw, 8191); CHECK_EQ_I(st.t1_sw, 8191); CHECK_EQ_I(cl.ours_sw, 8191);
    CHECK_EQ_I(st.webtv, 0); CHECK_EQ_I(st.cx, 0);
    /* (0.8.12) its S over our zeros (our switch at 2516 ms, our zeros to
     * 2595 ms), its E some 2700 symbols after its switch */
    CHECK(st.s_ms > 2516 && st.s_ms < 2595);
    CHECK(st.s_dbm10 > st.res_dbm10 + 60 && st.res_dbm10 > -999);
    CHECK(st.e_after_sw > 2000 && st.e_after_sw < 3700);
    /* (0.8.12) then its carrier gone: the call ends (VFCA_ERR_LOST, the
     * end reason's and v90m_diag's), the start-up's error stays 0 */
    mute = 1;
    for (k = 0; k < 8000L * 3 && !gone; k++) step();
    CHECK_EQ_I(gone, 1);
    CHECK_EQ_I(v90m_get_vfc_start(an, &again, sizeof again), (int)sizeof again);
    v90m_get_diag(an, &d);
    printf("  the Courier gone after data: v90m_diag %s, v90m_vfc_start's error %d\n", v90m_err_name(d.error), again.error);
    CHECK(strcmp(v90m_err_name(d.error), "VFCA_ERR_LOST") == 0);
    CHECK_EQ_I(again.error, 0); CHECK_EQ_I(again.e_after_sw, st.e_after_sw);
    sd_close();
    /* (0.8.12) a WebTV that trains after our training 1, 6 dB down, its E
     * 6 s after its switch: through, waited for */
    sd_run(0, SD_LATE, &st, &d);
    CHECK_EQ_I(connects, 1); CHECK_EQ_I(st.error, 0);
    CHECK_EQ_I(st.rx_sw, 7936); CHECK_EQ_I(st.t1_sw, 7936); CHECK_EQ_I(st.webtv, 1);
    CHECK(st.s_ms > 2442 + 79 && st.s_ms < 2442 + 79 + 200);
    CHECK(st.s_dbm10 > st.res_dbm10 + 60 && st.s_dbm10 > -430);
    CHECK(st.e_after_sw > 18000 && st.e_after_sw < 30000);
    sd_close();
    sd_run(0, SD_RETRY, &st, &d);
    CHECK_EQ_I(connects, 1); CHECK_EQ_I(st.error, 0);
    CHECK_EQ_I(st.post_ones, 4096); CHECK_EQ_I(cl.syncs, 2);
    CHECK_EQ_I(st.r_far, 0x88C5); CHECK_EQ_I(st.r_ours, 0xFFC5);
    sd_close();
    /* a WebTV (sim/vfccall's): its mark heard, our switch at its 7936 */
    sd_run(0, SD_WEBTV, &st, &d);
    CHECK_EQ_I(connects, 1); CHECK_EQ_I(st.error, 0);
    CHECK_EQ_I(st.rx_sw, 7936); CHECK_EQ_I(st.t1_sw, 7936); CHECK_EQ_I(cl.ours_sw, 7936);
    CHECK_EQ_I(st.webtv, 1); CHECK_EQ_I(st.cx, WEBTV_CX); CHECK_EQ_I(st.c0_webtv, 1);
    CHECK_EQ_I(st.retrain_requests, 0);
    held_request(st.r_far, 2);
    sd_close();
    /* No extra attempt on a Courier, a mark alone or a wider rate offer. */
    sd_run(0, SD_COURIER, &st, &d);
    CHECK_EQ_I(connects, 1);
    held_request(st.r_far, 1);
    sd_close();
    sd_run(0, SD_MARK, &st, &d);
    CHECK_EQ_I(connects, 1);
    CHECK_EQ_I(st.webtv, 1); CHECK_EQ_I(st.c0_webtv, 0);
    held_request(st.r_far, 1);
    sd_close();
    sd_run(0, SD_WIDE, &st, &d);
    CHECK_EQ_I(connects, 1);
    CHECK_EQ_I(st.webtv, 1); CHECK_EQ_I(st.c0_webtv, 1);
    CHECK(st.r_far != VFC_RATE_14400);
    held_request(st.r_far, 1);
    sd_close();
    /* the mark, V90M_OPT_NO_VFC_WEBTV_T1: heard, our switch a Courier's */
    sd_run(V90M_OPT_NO_VFC_WEBTV_T1, SD_MARK, &st, &d);
    CHECK_EQ_I(connects, 1); CHECK_EQ_I(st.error, 0);
    CHECK_EQ_I(st.rx_sw, 8191); CHECK_EQ_I(st.t1_sw, 8191); CHECK_EQ_I(cl.ours_sw, 8191);
    CHECK_EQ_I(st.webtv, 1); CHECK_EQ_I(st.cx, WEBTV_CX); CHECK_EQ_I(st.c0_webtv, 0);
    sd_close();
}

/* A WebTV layout with a late training and a 14400-only offer. Gate the
 * endpoints at their own connects, as a host does, and clock T400 every
 * eight samples. The delay before ODP is synthetic. */
typedef struct { v90m_ec_t *ec; int active, level; vfc_rate_t units; } ec_side;
static int ec_get(void *p)
{
    ec_side *s = p;
    return s->active ? v90m_ec_tx_bit(s->ec) : 1;
}
static void ec_put(void *p, int bit)
{
    ec_side *s = p;
    if (s->active) v90m_ec_rx_bit(s->ec, bit);
}
/* The short preamble alone must not stop the link. A cleardown has
 * exactly this preamble but its R offers no rates. */
static void short_control(uint16_t word, int webtv, uint16_t last)
{
    v90m_cfg cfg;
    v90m_state s;
    v90m_vfc_start log;
    int n, err;
    v90m_cfg_default(&cfg);
    cfg.modulations |= V90M_MOD_VFC;
    cfg.max_down_bps = cfg.max_up_bps = 19200;
    an = v90m_create(&cfg, &err);
    CHECK(an != NULL);
    if (!an) return;
    cl_a = v90m_async_create(&err);
    CHECK(cl_a != NULL);
    if (!cl_a) { v90m_destroy(an); return; }
    vfccall_init(&cl, v90m_async_getbit, v90m_async_putbit, cl_a);
    if (webtv) vfccall_webtv(&cl);
    a_rx = mute = 0;
    for (n = 0; n < 20 * 8000; n++) {
        step();
        v90m_get_state(an, &s);
        if (s.moving && vfccall_data(&cl)) break;
    }
    CHECK(n < 20 * 8000);
    cl.rt_early_r = word;
    CHECK_EQ_I(vfccall_retrain(&cl), 0);
    for (n = 0; n < 8000; n++) {
        /* Replace only the last of the four checked words and onward. */
        if (last && cl.rt_sym >= VFC_CD_PRE + VFC_CD_REV + 5 * 8) cl.rt_early_r = last;
        step();
        v90m_get_state(an, &s);
        if (s.end || s.retraining) break;
    }
    CHECK_EQ_I(v90m_get_vfc_start(an, &log, sizeof log), (int)sizeof log);
    CHECK_EQ_I(log.retrain_requests, 0);
    if (word == VFC_RATE_NONE) CHECK_EQ_I(s.end, V90M_END_CLEARDOWN_FAR);
    else CHECK(s.moving && !s.end);
    v90m_destroy(an);
    v90m_async_destroy(cl_a);
}

/* Interrupt traffic in both directions. The caller sends its R before
 * hearing ours. Stop each LAPM endpoint only when its own modem stops. */
static int16_t early_lapm(ec_side *a, ec_side *c, int16_t rx, int bps, uint16_t offer, int request)
{
    uint8_t up[1024], down[1024], dst[1024], tx;
    v90m_state s;
    v90m_vfc_start log;
    v90m_stats stats;
    double power = 0;
    int samples = 0;
    int n, stopped = 0, back = 0;
    for (n = 0; n < (int)sizeof up; n++) {
        up[n] = (uint8_t)(n * 27 + n / 3 + request);
        down[n] = (uint8_t)~up[n];
    }
    CHECK_EQ_I(v90m_ec_write(a->ec, down, sizeof down), sizeof down);
    CHECK_EQ_I(v90m_ec_write(c->ec, up, sizeof up), sizeof up);
    cl.rt_bps = offer == 0x8bc5 ? 19200 : (uint16_t)bps;
    cl.rt_early_r = offer;
    for (n = 0; n < 3 * 8000; n++) {
        if (n == 150) {
            CHECK_EQ_I(vfccall_retrain(&cl), 0);
            /* Keep the previous data level until the request begins.
             * The recorded caller changes units on the new data only. */
            if (c->units.bps) {
                c->units = *vfc_rate_of_bps(bps);
                if (bps == 16800) { c->units.u_re = 5160; c->units.u_im = 2573; }
                if (bps == 19200) { c->units.u_re = 4470; c->units.u_im = 2229; }
                cl.tx_units = &c->units;
            }
            c->active = 0;
            v90m_ec_line_stopped(c->ec);
        }
        v90m_process_lin_rx(an, &rx, &tx, 1);
        v90m_get_state(an, &s);
        if (s.end) break;
        if (s.retraining && a->active) {
            stopped = n; a->active = 0;
            v90m_ec_line_stopped(a->ec);
        }
        if (s.moving && !a->active) {
            back = n; a->active = 1;
            CHECK_EQ_I(v90m_ec_set_rates(a->ec, s.tx_bps, s.rx_bps), V90M_OK);
            v90m_ec_line_restored(a->ec);
        }
        if (!c->active && vfccall_data(&cl)) {
            c->active = 1;
            CHECK_EQ_I(v90m_ec_set_rates(c->ec, cl.rate->bps, cl.rate->bps), V90M_OK);
            v90m_ec_line_restored(c->ec);
        }
        if (back && n > back + 100) {
            double z = v90m_g711_decode(0, tx);
            power += z * z; samples++;
        }
        rx = vfccall_tick(&cl, v90m_g711_decode(0, tx));
        if (n % 8 == 7) {
            if (a->active) v90m_ec_tick(a->ec, 1);
            if (c->active) v90m_ec_tick(c->ec, 1);
        }
        if (back && c->active && v90m_ec_tx_idle(a->ec) && v90m_ec_tx_idle(c->ec)) break;
    }
    printf("WebTV short request at %d bit/s, stopped at sample %d, resumed at %d\n", bps, stopped, back);
    CHECK(stopped > 150 && stopped < 950 && back > stopped && back < 4150);
    CHECK(s.moving && !s.end && s.tx_bps == bps && s.rx_bps == bps);
    CHECK_EQ_I(cl.rate->bps, bps);
    v90m_get_stats(an, &stats);
    CHECK_EQ_I(stats.retrains, (unsigned)request);
    if (cl.tx_units && bps != 14400) {
        double rms = sqrt(power / (samples ? samples : 1));
        /* Data sits about 7.1 dB below the configured tone. Only the
         * 19200 short exchange adds the measured ~0.6 dB step. */
        double ratio = rms / a->level;
        if (bps == 19200) CHECK(ratio > 0.46 && ratio < 0.49);
        else CHECK(ratio > 0.43 && ratio < 0.45);
        CHECK(stats.snr_db10 > 330);
    }
    CHECK_EQ_I(v90m_get_vfc_start(an, &log, sizeof log), (int)sizeof log);
    CHECK_EQ_I(log.retrain_requests, request);
    CHECK_EQ_I(log.retrain_r, cl.rt_early_r);
    CHECK_EQ_I(log.retrain_e, cl.rt_e_sent);
    CHECK(n < 3 * 8000);
    CHECK(v90m_ec_read(a->ec, dst, sizeof dst) == sizeof dst && !memcmp(up, dst, sizeof up));
    CHECK(v90m_ec_read(c->ec, dst, sizeof dst) == sizeof dst && !memcmp(down, dst, sizeof down));
    return rx;
}

/* Repeated command polls at the recorded cadence. Keep both modems
 * running to check the ramp, the peer ACK and the return to baseline. */
static int16_t feedback(ec_side *a, ec_side *c, int16_t rx, int capped, int respond)
{
    v42lapm_t *l = &v90m__ec(a->ec)->l.lapm;
    vfc_ans_t *v = &v90m__answer(an)->u.vfc;
    int base = v->mod.gain, raised = base + (base * 35 + 500) / 1000;
    int n, err = 0;
    uint8_t tx, b = 42;
    v90m_link_status s;
    /* Five polls with a fixed N(R). An unsuccessful trial should
     * already have rolled back before the fifth poll. */
    static const int polls[] = { 681, 1581, 2480, 3380, 4281 };
    int next = 0;
    for (n = 0; n < 4700 * 8; n++) {
        if (next < (respond ? 2 : 5) && n == polls[next] * 8) {
            next++;
            uint8_t rr[3] = { 3, 1, (uint8_t)(2 * l->va + 1) };
            v42lapm_rx_frame(l, rr, 3, l->fcs32);
        }
        if (n == 900 * 8) CHECK_EQ_I(v->mod.gain, base);
        if (n == 1700 * 8) {
            CHECK_EQ_I(v->mod.gain, capped ? base : raised);
            if (respond) CHECK_EQ_I(v90m_ec_write(a->ec, &b, 1), 1);
        }
        if (n == 4100 * 8) CHECK_EQ_I(v->mod.gain, respond && !capped ? raised : base);
        v90m_process_lin_rx(an, &rx, &tx, 1);
        rx = vfccall_tick(&cl, v90m_g711_decode(0, tx));
        if (n % 8 == 7) {
            if (n < 4500 * 8) err |= v90m_ec_tick_modem(a->ec, an, 1);
            else v90m_ec_tick(a->ec, 1);
            v90m_ec_tick(c->ec, 1);
        }
    }
    CHECK_EQ_I(err, V90M_OK);
    CHECK_EQ_I(v->mod.gain, base);
    CHECK_EQ_I(v90m_ec_get_link_status(a->ec, &s), V90M_OK);
    {
        v90m_decision dec;
        int trials = 0, restores = 0;
        while (v90m_get_decision(an, &dec, sizeof dec) > 0) {
            if (!dec.shadow && dec.rule == V90M_RULE_VFC_TX_TRIAL) trials++;
            if (!dec.shadow && dec.rule == V90M_RULE_VFC_TX_RESTORE) restores++;
        }
        CHECK_EQ_I(trials, !capped);
        CHECK_EQ_I(restores, !capped);
    }
    CHECK_EQ_I(s.polls, 1);
    CHECK_EQ_I(s.cuts, 1);
    if (respond) {
        b = 0;
        CHECK_EQ_I(v90m_ec_read(c->ec, &b, 1), 1);
        CHECK_EQ_I(b, 42);
    }
    return rx;
}

static void webtv_lapm(int delay_ms, int expected, int restart_bps, uint32_t c2, int ceiling, int stepped)
{
    v90m_ec_cfg ec;
    v90m_cfg cfg;
    v90m_state st;
    v90m_vfc_start log;
    ec_side a = {0}, c = {0};
    int err, n, start = 0, ready = 0, sent = 0;
    double tone = 0, data = 0;
    int16_t rx = 0;
    uint8_t tx, x = 0x35, y = 0xCA, got = 0;

    v90m_ec_cfg_default(&ec, 0);
    a.ec = v90m_ec_create(&ec, &err);
    v90m_ec_cfg_default(&ec, 1);
    c.ec = v90m_ec_create(&ec, &err);
    v90m_cfg_default(&cfg);
    cfg.modulations = V90M_MOD_VFC | V90M_MOD_V34 | V90M_MOD_V32BIS |
                      V90M_MOD_V22 | V90M_MOD_V21 | V90M_MOD_V23;
    cfg.options = V90M_OPT_NO_V8;
    /* Include the library default, the usual -12 and an existing -10. */
    cfg.tx_level = ceiling ? 4988 : c2 == 0x01b5de02u ? 3000 : 3963;
    a.level = c2 == 0x01b5de02u || c2 == 0x01c5ce02u ? 4988 : cfg.tx_level;
    cfg.max_down_bps = ceiling;
    cfg.getbit = ec_get; cfg.putbit = ec_put; cfg.user = &a;
    an = v90m_create(&cfg, &err);
    CHECK(an && a.ec && c.ec);
    if (!an || !a.ec || !c.ec) goto done;
    vfccall_init(&cl, ec_get, ec_put, &c);
    vfccall_webtv(&cl); vfccall_late(&cl, 3543);
    if (c2) {
        cl.c_cf[1] = 0x01125e25u;
        cl.c_cf[2] = c2;
    }
    cl.rev800 = 170; cl.tx_gain = 2053;
    for (n = 1; n <= 20 * 8000; n++) {
        v90m_process_lin_rx(an, &rx, &tx, 1);
        v90m_get_state(an, &st);
        if (st.end) break;
        if (!start && st.connected) {
            start = n; a.active = 1;
            CHECK_EQ_I(v90m_ec_set_rates(a.ec, st.tx_bps, st.rx_bps), V90M_OK);
        }
        if (!ready && vfccall_data(&cl)) ready = n;
        if (!c.active && ready && n >= ready + delay_ms * 8) {
            c.active = 1;
            CHECK_EQ_I(v90m_ec_set_rates(c.ec, 14400, 14400), V90M_OK);
        }
        {
            int16_t z = v90m_g711_decode(0, tx);
            if (n > 4000 && n <= 12000) tone += (double)z * z;
            if (start && n > start + 8000 && n <= start + 16000) data += (double)z * z;
            rx = vfccall_tick(&cl, z);
        }
        if (n % 8 == 0) {
            if (a.active) v90m_ec_tick(a.ec, 1);
            if (c.active) v90m_ec_tick(c.ec, 1);
        }
        if (!sent && v90m_ec_state(a.ec) == V90M_EC_CONNECTED && v90m_ec_state(c.ec) == V90M_EC_CONNECTED) {
            CHECK_EQ_I(v90m_ec_write(a.ec, &x, 1), 1);
            CHECK_EQ_I(v90m_ec_write(c.ec, &y, 1), 1);
            sent = 1;
        }
        if (start && n - start >= (2000 + delay_ms) * 8) break;
    }
    /* The tone includes the V.FC ID. Only the data uses the profile. */
    CHECK(fabs(sqrt(tone / 8000) / cfg.tx_level - 1.04) < 0.04);
    CHECK(fabs(sqrt(data / 8000) / a.level - 0.44) < 0.015);
    CHECK(start && ready && st.connected && st.tx_bps == 14400 && st.rx_bps == 14400);
    CHECK_EQ_I(v90m_get_vfc_start(an, &log, sizeof log), (int)sizeof log);
    CHECK(log.webtv && log.c0_webtv && log.e_after_sw == 6040);
    CHECK_EQ_I(log.r_ours, ceiling ? ceiling == 14400 ? VFC_RATE_14400 : 0x89c5 : VFC_RATE_ALL);
    CHECK_EQ_I(v90m_ec_state(a.ec), expected);
    CHECK_EQ_I(v90m_ec_state(c.ec), expected);
    if (expected == V90M_EC_CONNECTED) {
        CHECK_EQ_I(sent, 1);
        CHECK_EQ_I(v90m_ec_read(a.ec, &got, 1), 1); CHECK_EQ_I(got, y);
        CHECK_EQ_I(v90m_ec_read(c.ec, &got, 1), 1); CHECK_EQ_I(got, x);
        if (restart_bps) {
            if (stepped) c.units = *VFC_R14400;
            rx = early_lapm(&a, &c, rx, restart_bps, 0x89c5, 1);
            if (stepped) {
                /* The caller adds 19200. Exercise both free and capped calls. */
                for (n = 2; n <= 6; n++) {
                    rx = early_lapm(&a, &c, rx, ceiling ? 16800 : 19200, 0x8bc5, n);
                    if (n == 6) rx = feedback(&a, &c, rx, ceiling, c2 == 0x01c5ce02u);
                }
                early_lapm(&a, &c, rx, 14400, VFC_RATE_14400, 7);
            } else if (restart_bps == 16800) {
                rx = early_lapm(&a, &c, rx, 19200, 0x8bc5, 2);
                early_lapm(&a, &c, rx, 14400, VFC_RATE_14400, 3);
            }
        }
    }
done:
    v90m_destroy(an);
    v90m_ec_destroy(a.ec); v90m_ec_destroy(c.ec);
}

int main(void)
{
    test_cfg();
    test_call();
    test_retrain(RT_SHORT);
    test_retrain(RT_RESTART);
    test_retrain(RT_3200);
    test_retrain(RT_3200_SHORT_S);
    test_retrain(RT_PROFILE);
    test_retrain(RT_VARIANT);
    test_retrain(RT_OTHER_C2);
    test_retrain(RT_FALLBACK);
    test_retrain(RT_DEADLINE);
    start_diag();
    short_control(VFC_RATE_NONE, 1, 0);
    short_control(0x89c5, 1, 0x8bc5);  /* three identical words, then a different valid R */
    short_control(0x8c85, 1, 0);       /* 21600 only, above our ceiling */
    short_control(0x89c4, 1, 0);  /* corrupted R */
    short_control(0x89c5, 0, 0);  /* ordinary caller */
    webtv_lapm(0, V90M_EC_CONNECTED, 14400, 0, 0, 0);
    webtv_lapm(0, V90M_EC_CONNECTED, 16800, 0, 0, 0);
    webtv_lapm(0, V90M_EC_CONNECTED, 16800, 0x01c5ce02u, 0, 1);
    webtv_lapm(0, V90M_EC_CONNECTED, 16800, 0x01b5de02u, 0, 1);
    webtv_lapm(0, V90M_EC_CONNECTED, 16800, 0x01b5de02u, 16800, 1);
    webtv_lapm(0, V90M_EC_CONNECTED, 14400, 0x01b5de02u, 14400, 0);
    webtv_lapm(0, V90M_EC_CONNECTED, 16800, 0x01417e12u, 0, 0);
    webtv_lapm(0, V90M_EC_CONNECTED, 16800, 0x01b5de02u, 0, 0);
    webtv_lapm(719, V90M_EC_CONNECTED, 0, 0, 0, 0);
    webtv_lapm(800, V90M_EC_CONNECTED, 0, 0, 0, 0);    /* answering T400 3000 ms: a late ODP is taken */
    webtv_lapm(2950, V90M_EC_CONNECTED, 0, 0, 0, 0);
    webtv_lapm(3050, V90M_EC_ASYNC, 0, 0, 0, 0);
    both_vfc(FORCED_VFC);
    both_vfc(V90M_MOD_VFC);
    ansam_answerer();
    ceilings();
    caller_others();
    levels();
    hangup();
    supervised();
    T_REPORT("test_vfc_api");
}
