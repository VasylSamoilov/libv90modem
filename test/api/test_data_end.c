/* v90m_get_data_end (0.7.5): how a call ended after data mode, on both
 * ends of a call between this library's own calling and answering modems
 * (V.34, V.90):
 *  - nothing while the call goes on, nor after a start-up that failed;
 *  - the far end's signal gone in data mode: our receiver's signal watch,
 *    in data mode, the level under -12 dB for 2.5 s;
 *  - a cleardown (a renegotiation whose MP carries no rate): ours at one
 *    end, the far end's at the other, in the renegotiation's MP exchange,
 *    begun by the end that cleared down;
 *  - a retrain into a line gone silent: a failed retrain, in its Phase 2;
 *  - the caller gone and noise or a reorder tone on the line in its place
 *    (V.90 and V.92 answering): our renegotiation that nothing answers, a
 *    lost call within the bound of docs/answering.md (V.92: no report);
 *  - the names, NULL, v90m_reset.
 * The engines' own stages (a renegotiation's E and B1, a renegotiation
 * that became a retrain) are test_v34dx's and test_p34's; this is the
 * report the host reads. Linked with the development archive alone, for
 * the engine's handles (api/v90modem_priv.h: the stage at the engine). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "../../api/v90modem_priv.h"

typedef struct { v90m_t *m; v90m_async_t *a; } end_t;
static int end_get(void *u) { return v90m_async_getbit(((end_t *)u)->a); }
static void end_put(void *u, int b) { v90m_async_putbit(((end_t *)u)->a, b); }

static void end_init(end_t *e, v90m_role role, unsigned mods)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    e->a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods;
    c.getbit = end_get; c.putbit = end_put; c.user = e;
    e->m = v90m_create(&c, &err);
    CHECK(e->m != NULL);
}
static void end_free(end_t *e) { v90m_destroy(e->m); v90m_async_destroy(e->a); }

/* the report with nothing in it */
static int is_none(const v90m_data_end *d)
{
    return d->check == V90M_STOP_NONE && d->stage == V90M_STAGE_NONE && d->retrain_phase == V90M_PHASE_NONE
           && d->reneg_far == -1 && d->reneg_ms == -1 && d->tx_again == 0 && d->rx_again == 0 && d->far_ask_bps == 0
           && d->our_rx_bps == 0 && d->snr_db10 == -1 && d->level_db10 == 0 && d->quiet_ms == 0;
}

static void show(const char *who, const v90m_t *m, v90m_data_end *d)
{
    v90m_state s; v90m_diag g;
    v90m_get_data_end(m, d); v90m_get_state(m, &s); v90m_get_diag(m, &g);
    printf("    %-8s end %d (%s): %s in %s%s%s, renegotiation %s, %d ms in; again tx %d rx %d; asked %d, offered %d;"
           " SNR %.1f dB, level %.1f dB, quiet %d ms\n", who, (int)s.end, v90m_err_name(g.error), v90m_stop_name(d->check),
           v90m_stage_name(d->stage), d->stage == V90M_STAGE_RETRAIN ? " " : "",
           d->stage == V90M_STAGE_RETRAIN ? v90m_phase_name(d->retrain_phase) : "",
           d->reneg_far < 0 ? "-" : d->reneg_far ? "the far end's" : "ours", d->reneg_ms, d->tx_again, d->rx_again,
           d->far_ask_bps, d->our_rx_bps, d->snr_db10 / 10.0, d->level_db10 / 10.0, d->quiet_ms);
}

enum { EV_SILENCE, EV_CLEAR_ANSWERER, EV_CLEAR_CALLER, EV_RETRAIN_SILENCE, EV_NOISE, EV_REORDER, EV_NOISY,
       EV_GONE_SILENT_AFTER_RD };

/* what the answerer hears once the caller has gone (EV_NOISE, EV_REORDER):
 * noise of RMS 1000 (about -24 dBm0), or a reorder tone, 480 and 620 Hz of
 * RMS 1000 each, 0.25 s on and 0.25 s off; n counts from the event. And a
 * caller still there on a line gone noisy (EV_NOISY): its signal and noise
 * of RMS 30 (more than V.92's PCM upstream at its rate stands). And the
 * caller gone, that noise for 5 s (our Rd goes out in it), then silence
 * (EV_GONE_SILENT_AFTER_RD) */
static uint32_t lcg;
static int16_t gone_line(int what, long n, int16_t caller)
{
    if (what == EV_GONE_SILENT_AFTER_RD) {
        if (n >= 8000L * 5) return 0;
        what = EV_NOISE;
    }
    if (what == EV_NOISE || what == EV_NOISY) {
        int32_t s = 0; int i;
        for (i = 0; i < 12; i++) { lcg = lcg * 1664525u + 1013904223u; s += (int32_t)(lcg >> 16) - 32768; }
        if (what == EV_NOISY) return (int16_t)(caller + (int64_t)s * 30 / 65536);
        return (int16_t)((int64_t)s * 1000 / 65536);
    }
    if ((n / 2000) % 2) return 0;
    return (int16_t)floor(1414.2136 * (sin(6.283185307179586 * 480.0 * n / 8000.0) + sin(6.283185307179586 * 620.0 * n / 8000.0)) + 0.5);
}

static long gone_ms;        /* the answerer's end, ms after the event */
static v90m_end an_end;
static v90m_restarts an_rs; /* the answerer's restarts as the run ended */
static v90m_stats an_st;    /* ... its status, and the SNR its last MP was built on (E15) */
static int an_mp_snr;

/* the call to data mode in conn; one event 1 s into it; then until both
 * ends have ended (at most 60 s). While data moves, neither end reports */
static void call(const char *name, unsigned mods, v90m_conn conn, int what, v90m_data_end *dc, v90m_data_end *da)
{
    static end_t cl, an;
    int16_t c_rx = 0, a_rx = 0;
    long k, k_ev = -1;
    int fired = 0, none_while = 1;
    v90m_state s1, s2;
    end_init(&cl, V90M_ROLE_ORIGINATE, mods);
    end_init(&an, V90M_ROLE_ANSWER, mods);
    printf("  %s, %s:\n", name, what == EV_SILENCE ? "the caller's signal stops in data mode"
           : what == EV_CLEAR_ANSWERER ? "the answerer clears down" : what == EV_CLEAR_CALLER ? "the caller clears down"
           : what == EV_NOISE ? "the caller gone, noise in its place" : what == EV_REORDER ? "the caller gone, a reorder tone"
           : what == EV_NOISY ? "the caller there, the line noisy"
           : what == EV_GONE_SILENT_AFTER_RD ? "the caller gone, noise for 5 s, then silence"
           : "the answerer retrains into a line gone silent");
    lcg = 12345u; gone_ms = -1;
    if (cl.m && an.m) {
        for (k = 0; k < 8000L * 60; k++) {
            int16_t c_tx, a_tx;
            v90m_process_linear(cl.m, &c_rx, &c_tx, 1);
            v90m_process_linear(an.m, &a_rx, &a_tx, 1);
            /* from the event on (silence, retrain) the answerer hears nothing */
            a_rx = fired && (what == EV_SILENCE || what == EV_RETRAIN_SILENCE) ? 0
                 : fired && what >= EV_NOISE ? gone_line(what, k - k_ev, c_tx) : c_tx;
            c_rx = a_tx;
            v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
            if (k_ev < 0 && s1.moving && s2.moving && s1.modulation == conn) k_ev = k + 8000;
            if (k_ev >= 0 && !fired && (k & 255) == 0) {
                v90m_get_data_end(an.m, da); v90m_get_data_end(cl.m, dc);
                if (!is_none(da) || !is_none(dc)) none_while = 0;
            }
            if (k == k_ev) {
                fired = 1;
                switch (what) {
                case EV_CLEAR_ANSWERER: CHECK_EQ_I(v90m_cleardown(an.m), V90M_OK); break;
                case EV_CLEAR_CALLER: CHECK_EQ_I(v90m_cleardown(cl.m), V90M_OK); break;
                case EV_RETRAIN_SILENCE: CHECK_EQ_I(v90m_retrain(an.m), V90M_OK); break;
                default: break;
                }
            }
            if (s2.end != V90M_END_NONE && gone_ms < 0) gone_ms = (k - k_ev) / 8;
            if (s1.end != V90M_END_NONE && s2.end != V90M_END_NONE) break;
            /* the caller may hold on in its own retrain after the answerer
             * ended: the answerer is what is looked at then */
            if (what != EV_CLEAR_ANSWERER && what != EV_CLEAR_CALLER && s2.end != V90M_END_NONE && k > k_ev + 8000L * 5) break;
        }
        CHECK(fired); CHECK(none_while);
        an_end = s2.end;
        v90m_get_restarts(an.m, &an_rs);
        v90m_get_stats(an.m, &an_st); an_mp_snr = v90m_get_mp_snr(an.m);
        if (what == EV_NOISE || what == EV_REORDER || what == EV_GONE_SILENT_AFTER_RD)
            printf("    the answerer ended %ld ms after the caller went; retrains %u of ours (last %s), %u the caller's\n",
                   gone_ms, an_rs.retrain_ours, v90m_cause_name(an_rs.last), an_rs.retrain_far);
        if (what == EV_NOISE || what == EV_REORDER)
            printf("    its status after the end: round trip %d samples, SNR %.1f dB; the SNR its last MP was built on %.1f dB\n",
                   an_st.rtd, an_st.snr_db10 / 10.0, an_mp_snr / 10.0);
        if (what == EV_NOISY) {
            v90m_stats st; v90m_get_stats(an.m, &st);
            printf("    the answerer after %ld s: modulation %d, moving %d, %d bit/s up; retrains %u, renegotiations %u\n",
                   (k - k_ev) / 8000, (int)s2.modulation, s2.moving, s2.rx_bps, st.retrains, st.renegotiations);
        }
        show("answerer", an.m, da);
        show("caller", cl.m, dc);
    }
    end_free(&cl); end_free(&an);
}

int main(void)
{
    v90m_data_end c, a;
    const unsigned v34 = V90M_MOD_V34 | V90M_MOD_V22, v90 = V90M_MOD_V90 | V90M_MOD_V34;

    printf("data end: how a call ended after data mode\n");

    /* the far end's signal gone: our receiver's signal watch, in data mode */
    call("V.34", v34, V90M_CONN_V34, EV_SILENCE, &c, &a);
    CHECK_EQ_I(a.check, V90M_STOP_SIGNAL); CHECK_EQ_I(a.stage, V90M_STAGE_DATA);
    CHECK_EQ_I(a.retrain_phase, V90M_PHASE_NONE); CHECK_EQ_I(a.reneg_far, -1); CHECK_EQ_I(a.reneg_ms, -1);
    /* the loss watch: 2.5 s at every symbol rate (0.9.9) */
    CHECK(a.level_db10 < -120); CHECK(a.quiet_ms >= 2460 && a.quiet_ms < 2600);
    CHECK(a.snr_db10 >= 0 && a.snr_db10 <= 600);
    call("V.90", v90, V90M_CONN_V90, EV_SILENCE, &c, &a);
    CHECK_EQ_I(a.check, V90M_STOP_SIGNAL); CHECK_EQ_I(a.stage, V90M_STAGE_DATA);
    /* (the same watch on V.90's upstream, at 3429 since 0.9.0) */
    CHECK(a.level_db10 < -120); CHECK(a.quiet_ms >= 2460 && a.quiet_ms < 2600);

    /* a cleardown: the renegotiation's MP exchange, the one that cleared
     * down began it; ours at that end, the far end's at the other */
    call("V.34", v34, V90M_CONN_V34, EV_CLEAR_ANSWERER, &c, &a);
    CHECK_EQ_I(a.check, V90M_STOP_CLEARDOWN_OURS); CHECK_EQ_I(a.stage, V90M_STAGE_RENEG_MP);
    CHECK_EQ_I(a.reneg_far, 0); CHECK(a.reneg_ms > 0 && a.reneg_ms < 3000);
    CHECK_EQ_I(c.check, V90M_STOP_CLEARDOWN_FAR); CHECK_EQ_I(c.stage, V90M_STAGE_RENEG_MP);
    CHECK_EQ_I(c.reneg_far, 1); CHECK(c.reneg_ms > 0 && c.reneg_ms < 3000);
    CHECK_EQ_I(c.far_ask_bps, 0); CHECK_EQ_I(c.our_rx_bps, 0);     /* the cleardown's MPs carry no rate */
    CHECK_EQ_I(a.far_ask_bps, 0); CHECK_EQ_I(a.our_rx_bps, 0);
    call("V.34", v34, V90M_CONN_V34, EV_CLEAR_CALLER, &c, &a);
    CHECK_EQ_I(c.check, V90M_STOP_CLEARDOWN_OURS); CHECK_EQ_I(c.reneg_far, 0);
    CHECK_EQ_I(a.check, V90M_STOP_CLEARDOWN_FAR); CHECK_EQ_I(a.reneg_far, 1);
    CHECK(a.stage == V90M_STAGE_RENEG_MP);
    call("V.90", v90, V90M_CONN_V90, EV_CLEAR_ANSWERER, &c, &a);
    CHECK_EQ_I(a.check, V90M_STOP_CLEARDOWN_OURS); CHECK_EQ_I(a.stage, V90M_STAGE_RENEG_MP);
    CHECK_EQ_I(a.reneg_far, 0); CHECK(a.reneg_ms > 0 && a.reneg_ms < 3000);
    CHECK_EQ_I(c.check, V90M_STOP_NONE);                /* the calling V.90 modem: no report */
    CHECK_EQ_I(c.stage, V90M_STAGE_NONE);

    /* a retrain into silence: it failed in its Phase 2 */
    call("V.34", v34, V90M_CONN_V34, EV_RETRAIN_SILENCE, &c, &a);
    CHECK_EQ_I(a.check, V90M_STOP_RETRAIN_FAILED); CHECK_EQ_I(a.stage, V90M_STAGE_RETRAIN);
    CHECK_EQ_I(a.retrain_phase, V90M_PHASE_PHASE2); CHECK_EQ_I(a.snr_db10, -1); CHECK_EQ_I(a.reneg_far, -1);
    call("V.90", v90, V90M_CONN_V90, EV_RETRAIN_SILENCE, &c, &a);
    CHECK_EQ_I(a.check, V90M_STOP_RETRAIN_FAILED); CHECK_EQ_I(a.stage, V90M_STAGE_RETRAIN);
    CHECK_EQ_I(a.retrain_phase, V90M_PHASE_PHASE2);

    /* the caller gone, noise or a reorder tone in its place: our receiver's
     * error begins our renegotiation, nothing answers our Rd, and at 9.6.1's
     * time we retrain once (0.8.0: a caller still there whose S we missed
     * comes back that way). Its Phase 2 fails, nobody being there: a lost
     * call, reported where it was found (in the MP of our renegotiation,
     * our receiver's signal), never a failed retrain. The bound: 0.7.7's
     * end (about 7.1 s after the caller went) plus the retrain's 70 ms of
     * silence and Phase 2's whole limit (P2D_EXCHANGE_MS, 20 s): 28 s. One
     * retrain, ours, rx_lost; never a loop of them */
    {
        int w;
        for (w = EV_NOISE; w <= EV_REORDER; w++) {
            call("V.90", v90, V90M_CONN_V90, w, &c, &a);
            CHECK_EQ_I(an_end, V90M_END_LOST); CHECK(gone_ms > 0 && gone_ms < 28000);
            CHECK_EQ_I(a.check, V90M_STOP_SIGNAL); CHECK_EQ_I(a.stage, V90M_STAGE_RENEG_MP);
            CHECK_EQ_I(a.reneg_far, 0); CHECK(a.reneg_ms > 5000 && a.reneg_ms < 6500);   /* 9.6.1: 5000 ms + 2 RTD (review M8) */
            CHECK_EQ_I(an_rs.retrain_ours, 1); CHECK_EQ_I(an_rs.retrain_far, 0);
            CHECK_EQ_I(an_rs.last, V90M_CAUSE_RX_LOST); CHECK_EQ_I(an_rs.last_retrain, 1);
            /* the status after a retrain (0.8.0, E15): the round trip Phase 2
             * measured, not 0; the SNR the last MP was built on, apart */
            CHECK(an_st.rtd > 0); CHECK(an_mp_snr > 200);
        }
        /* the caller gone, its noise gone silent 5 s later (before 9.6.1's
         * time): a second of silence as that time runs out ends the call, with no
         * retrain and no wait for one */
        call("V.90", v90, V90M_CONN_V90, EV_GONE_SILENT_AFTER_RD, &c, &a);
        CHECK_EQ_I(an_end, V90M_END_LOST); CHECK(gone_ms > 5000 && gone_ms < 6500);
        CHECK_EQ_I(a.check, V90M_STOP_SIGNAL); CHECK_EQ_I(an_rs.retrain_ours, 0);
        /* V.92: the decoder's decisions no longer on the points start our
         * renegotiation, nothing answers its Rd with Ru: the same rule, one
         * retrain, then lost (V.92: no report) */
        for (w = EV_NOISE; w <= EV_REORDER; w++) {
            call("V.92", V90M_MOD_V92 | v90, V90M_CONN_V92, w, &c, &a);
            CHECK_EQ_I(an_end, V90M_END_LOST); CHECK(gone_ms > 0 && gone_ms < 31000);
            CHECK(is_none(&a));
            CHECK_EQ_I(an_rs.retrain_ours, 1); CHECK_EQ_I(an_rs.last, V90M_CAUSE_RX_LOST);
        }
        call("V.92", V90M_MOD_V92 | v90, V90M_CONN_V92, EV_GONE_SILENT_AFTER_RD, &c, &a);
        CHECK_EQ_I(an_end, V90M_END_LOST); CHECK_EQ_I(an_rs.retrain_ours, 0);
        /* and no lost call while the caller is there: the noisy line drops
         * the rate, or retrains, and the call goes on (to the 60 s end of
         * the run) */
        call("V.92", V90M_MOD_V92 | v90, V90M_CONN_V92, EV_NOISY, &c, &a);
        CHECK_EQ_I(an_end, V90M_END_NONE);
        call("V.90", v90, V90M_CONN_V90, EV_NOISY, &c, &a);
        CHECK_EQ_I(an_end, V90M_END_NONE);
    }

    /* the names, NULL, nothing before a call and after v90m_reset */
    CHECK(!strcmp(v90m_stop_name(V90M_STOP_SIGNAL), "signal")); CHECK(!strcmp(v90m_stop_name(V90M_STOP_OTHER), "other"));
    CHECK(!strcmp(v90m_stop_name((v90m_stop)99), "?"));
    CHECK(!strcmp(v90m_stage_name(V90M_STAGE_RENEG_B1), "reneg_b1")); CHECK(!strcmp(v90m_stage_name(V90M_STAGE_RETRAIN), "retrain"));
    CHECK(!strcmp(v90m_stage_name((v90m_stage)-1), "?"));
    {
        end_t e;
        v90m_cfg cfg;
        v90m_data_end d;
        int16_t rx = 0, tx;
        long k;
        memset(&d, 0x55, sizeof d);
        end_init(&e, V90M_ROLE_ANSWER, v34);
        v90m_get_data_end(e.m, &d);
        CHECK(is_none(&d));
        memset(&d, 0x55, sizeof d);
        v90m_get_data_end(NULL, &d);                    /* NULL: nothing */
        CHECK_EQ_I(d.check, 0x55555555); v90m_get_data_end(e.m, NULL);
        /* a start-up that fails (no caller at all): no report */
        for (k = 0; k < 8000L * 60; k++) {
            v90m_state s;
            v90m_process_linear(e.m, &rx, &tx, 1);
            v90m_get_state(e.m, &s);
            if (s.end != V90M_END_NONE) break;
        }
        v90m_get_data_end(e.m, &d);
        CHECK(is_none(&d));
        v90m_cfg_default(&cfg); cfg.modulations = v34;
        CHECK_EQ_I(v90m_reset(e.m, &cfg), V90M_OK);
        v90m_get_data_end(e.m, &d);
        CHECK(is_none(&d));
        end_free(&e);
    }
    T_REPORT("data_end");
}
