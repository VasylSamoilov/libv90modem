/* A far end that stops answering LAPM's polls on a line that stays up, in
 * whole calls through the public API: v90m_ec_tick_modem has the modem
 * retrain in place of losing the link at N400 (V90M_CAUSE_EC_SILENT). Our
 * answerer against our caller, V.42 on both, over a digital mu-law link;
 * the caller's endpoint gets random bits in the place of ours (a receiver
 * that has lost its place in the data, its carrier good), and the answerer
 * hears it as before. Per modulation:
 *   - until the caller retrains: one retrain, ours, its cause ec_silent and
 *     not the host's; the link kept, data both ways after it, every octet
 *     right;
 *   - hearing 60 ms in every 150 until it retrains: some
 *     frames get through and polls are answered; one retrain all the same;
 *   - for good: at most V42EC_SILENT_ASKS retrains, then N400, the whole
 *     within 2 minutes;
 *   - V.34 in noise that stays: the modem's own rate steps come first, error
 *     control asks for nothing; and the far end's host asking for a retrain
 *     within 400 ms of ours: one retrain;
 *   - the caller deaf, v90m_ec_tick (the modem not given): no retrain, N400
 *     some 11 s in, as before.
 * Simulation only: what a real modem does is not shown here. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "v90modem.h"
#include "test.h"
#include "../../sim/g711.h"

typedef struct {
    v90m_t *m;
    v90m_ec_t *ec;
    v90m_ec_cfg cfg;
    int ec_on, deaf, heals, part; /* heals: hears again once its data has stopped;
                                     part: hears some of the time until then */
    uint32_t tx_r, rx_r, rnd;
    long got, bad;
} end_t;

static int e_get(void *u) { end_t *e = u; return e->ec_on ? v90m_ec_tx_bit(e->ec) : 1; }
static void e_put(void *u, int b)
{
    end_t *e = u;
    if (e->deaf) { e->rnd = e->rnd * 1103515245u + 12345u; b = (int)(e->rnd >> 16) & 1; }
    if (e->ec_on) v90m_ec_rx_bit(e->ec, b);
}
static void e_event(void *u, v90m_event ev)
{
    end_t *e = u;
    v90m_state st;
    if (ev == V90M_EV_DATA_STOPPED && e->ec_on) { v90m_ec_line_stopped(e->ec); if (e->heals) e->deaf = e->part = 0; }
    if (ev == V90M_EV_DATA_MOVING && e->ec_on) v90m_ec_line_restored(e->ec);
    if (ev != V90M_EV_CONNECTED && ev != V90M_EV_RATES) return;
    if (ev == V90M_EV_CONNECTED) { CHECK_EQ_I(v90m_ec_reset(e->ec, &e->cfg), V90M_OK); e->ec_on = 1; }
    v90m_get_state(e->m, &st);
    CHECK_EQ_I(v90m_ec_set_rates(e->ec, st.tx_bps, st.rx_bps), V90M_OK);
}
static void e_init(end_t *e, v90m_role role, uint32_t mods)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    e->tx_r = e->rx_r = 0x2B5A3Cu; e->rnd = 1;
    v90m_ec_cfg_default(&e->cfg, role == V90M_ROLE_ORIGINATE);
    e->ec = v90m_ec_create(&e->cfg, &err); CHECK(e->ec != NULL);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods;
    c.getbit = e_get; c.putbit = e_put; c.on_event = e_event; c.user = e;
    e->m = v90m_create(&c, &err); CHECK(e->m != NULL);
}
static uint8_t prbs(uint32_t *r)
{
    unsigned o = 0; int b;
    for (b = 0; b < 8; b++) {
        unsigned x = ((*r >> 22) ^ (*r >> 17)) & 1u;
        *r = ((*r << 1) | x) & 0x7FFFFFu;
        o |= x << b;
    }
    return (uint8_t)o;
}
static void e_data(end_t *e)
{
    uint8_t buf[64];
    size_t n, i;
    while (v90m_ec_write_space(e->ec) > 0) {
        uint32_t save = e->tx_r;
        uint8_t o = prbs(&e->tx_r);
        if (v90m_ec_write(e->ec, &o, 1) != 1) { e->tx_r = save; break; }
    }
    while ((n = v90m_ec_read(e->ec, buf, sizeof buf)) > 0)
        for (i = 0; i < n; i++) { if (buf[i] != prbs(&e->rx_r)) e->bad++; e->got++; }
}

enum { HEALS, PARTLY, FOR_GOOD, NOT_GIVEN };
static const char *const what_name[] = { "until the retrain", "partly", "for good", "modem not given" };
#define S 8000L

static void run(const char *name, uint32_t mods, v90m_conn conn, int what)
{
    static end_t A, B;
    long k, deaf_at = -1, rt_at = -1, back_at = -1, lost_at = -1, a0 = 0, b0 = 0;
    uint8_t ar = 0xFF, br = 0xFF, at, bt;
    v90m_state sa, sb;
    v90m_stats st;
    v90m_restarts rs;
    v90m_ec_status es;

    e_init(&A, V90M_ROLE_ANSWER, mods); e_init(&B, V90M_ROLE_ORIGINATE, mods);
    if (!A.m || !B.m || !A.ec || !B.ec) return;
    memset(&sa, 0, sizeof sa);
    for (k = 0; k < 240 * S; k++) {
        v90m_process_g711(A.m, &ar, &at, 1);
        v90m_process_g711(B.m, &br, &bt, 1);
        ar = bt; br = at;
        if (k % 8) continue;
        if (A.ec_on) {
            if (what == NOT_GIVEN) v90m_ec_tick(A.ec, 1);
            else CHECK_EQ_I(v90m_ec_tick_modem(A.ec, A.m, 1), V90M_OK);
        }
        if (B.ec_on) v90m_ec_tick(B.ec, 1);
        v90m_get_state(A.m, &sa); v90m_get_state(B.m, &sb);
        if (sa.end != V90M_END_NONE || sb.end != V90M_END_NONE) break;
        if (A.ec_on && B.ec_on && v90m_ec_state(A.ec) == V90M_EC_CONNECTED && v90m_ec_state(B.ec) == V90M_EC_CONNECTED) {
            e_data(&A); e_data(&B);
            if (deaf_at < 0 && A.got > 4000 && B.got > 4000) { deaf_at = k; B.deaf = 1; B.heals = what <= PARTLY; B.part = what == PARTLY; }
            if (B.part) B.deaf = k % 1200 >= 480;
        }
        if (deaf_at < 0) { if (k > 90 * S) break; continue; }
        v90m_get_stats(A.m, &st);
        if (rt_at < 0 && st.retrains) rt_at = k;
        if (rt_at >= 0 && back_at < 0 && sa.moving && k > rt_at + 80) { back_at = k; a0 = A.got; b0 = B.got; }
        if (v90m_ec_state(A.ec) != V90M_EC_CONNECTED) { lost_at = k; break; }
        if (what <= PARTLY && back_at >= 0 && k > back_at + 15 * S) break;
    }
    v90m_get_stats(A.m, &st); v90m_get_restarts(A.m, &rs); v90m_ec_get_status(A.ec, &es);
    CHECK(deaf_at >= 0); CHECK_EQ_I(sa.modulation, conn); CHECK_EQ_I(sa.end, V90M_END_NONE);
    if (what <= PARTLY) {
        CHECK_EQ_I(lost_at, -1); CHECK(back_at > 0);
        CHECK(rt_at - deaf_at > 3 * S && rt_at - deaf_at < (what == PARTLY ? 20 : 7) * S);
        CHECK_EQ_I(st.retrains, 1); CHECK_EQ_I(rs.retrain_ours, 1); CHECK_EQ_I(rs.retrain_host, 0);
        CHECK_EQ_I(rs.last, V90M_CAUSE_EC_SILENT); CHECK_EQ_I(rs.last_retrain, 1);
        CHECK(strcmp(v90m_cause_name(rs.last), "ec_silent") == 0);
        CHECK(A.got - a0 > 5000 && B.got - b0 > 5000); CHECK_EQ_I(A.bad + B.bad, 0);
    } else {
        CHECK(lost_at > 0); CHECK_EQ_I(es.reason, V90M_EC_R_N400);
        CHECK_EQ_I(st.retrains, what == FOR_GOOD ? 2 : 0);
        CHECK(lost_at - deaf_at < (what == FOR_GOOD ? 120 : 14) * S);
    }
    printf("  %-8s %-17s: retrain after %ld ms, data back after %ld ms, link %s",
           name, what_name[what], rt_at < 0 ? -1 : (rt_at - deaf_at) / 8, back_at < 0 ? -1 : (back_at - deaf_at) / 8,
           lost_at < 0 ? "kept" : "lost");
    if (lost_at >= 0) printf(" after %ld ms", (lost_at - deaf_at) / 8);
    printf("; retrains %u; octets wrong %ld\n", st.retrains, A.bad + B.bad);
    v90m_destroy(A.m); v90m_destroy(B.m); v90m_ec_destroy(A.ec); v90m_ec_destroy(B.ec);
}

/* V.34, both endpoints with their modems, data both ways, 40 s from the
 * start of the trouble:
 *   snr > 0: noise that many dB under the signal in what the answerer hears,
 *     to the end;
 *   snr 0: the caller hears 60 ms in every 150 until it retrains; its host
 *     asks for a retrain of its own at sample ask of the call, -1 never.
 * asked: the retrains error control asked for, both ends counted (they can
 * ask for the same one); *first: when the answerer's
 * retrain began. */
typedef struct { long first; unsigned asked, ours, reneg; int kept, rate0, rate, moving; long bad, got; } hard_t;

static double gauss(uint32_t *r)
{
    double v = 0; int i;
    for (i = 0; i < 12; i++) { *r = *r * 1664525u + 1013904223u; v += (*r >> 8) / 16777216.0; }
    return v - 6;
}

static unsigned ec_asked(v90m_t *m, unsigned *seen)
{
    v90m_restarts rs;
    unsigned n;
    v90m_get_restarts(m, &rs);
    n = rs.reneg_ours + rs.reneg_far + rs.retrain_ours + rs.retrain_far;
    if (n == *seen) return 0;
    *seen = n;
    return rs.last == V90M_CAUSE_EC_SILENT;
}

static void hard(int snr, long ask, hard_t *o)
{
    static end_t A, B;
    long k, t0 = -1;
    uint8_t ar = 0xFF, br = 0xFF, at, bt;
    uint32_t nz = 1;
    unsigned na = 0, nb = 0;
    double pw = 0, rms = 0;
    v90m_state sa, sb;
    v90m_stats st;
    v90m_restarts rs;

    memset(o, 0, sizeof *o); o->first = -1;
    e_init(&A, V90M_ROLE_ANSWER, V90M_MOD_V34); e_init(&B, V90M_ROLE_ORIGINATE, V90M_MOD_V34);
    if (!A.m || !B.m || !A.ec || !B.ec) { CHECK(0); return; }
    for (k = 0; k < 90 * S && (t0 < 0 || k < t0 + 40 * S); k++) {
        v90m_process_g711(A.m, &ar, &at, 1);
        v90m_process_g711(B.m, &br, &bt, 1);
        if (A.ec_on && t0 < 0) { double x = ulaw_to_linear(bt); pw += (x * x - pw) / 4000; }
        if (t0 >= 0 && snr) {
            double x = ulaw_to_linear(bt) + rms * gauss(&nz);
            bt = linear_to_ulaw((int16_t)(x > 32000 ? 32000 : x < -32000 ? -32000 : x));
        }
        ar = bt; br = at;
        if (k % 8) continue;
        if (A.ec_on) v90m_ec_tick_modem(A.ec, A.m, 1);
        if (B.ec_on) v90m_ec_tick_modem(B.ec, B.m, 1);
        v90m_get_state(A.m, &sa); v90m_get_state(B.m, &sb);
        if (sa.end != V90M_END_NONE || sb.end != V90M_END_NONE) break;
        if (!A.ec_on || !B.ec_on) continue;
        if (v90m_ec_state(A.ec) == V90M_EC_CONNECTED && v90m_ec_state(B.ec) == V90M_EC_CONNECTED) {
            e_data(&A); e_data(&B);
            if (t0 < 0 && A.got > 4000 && B.got > 4000) {
                t0 = k; o->rate0 = sa.rx_bps; o->got = -A.got - B.got;
                if (snr) rms = sqrt(pw) * pow(10, -snr / 20.0);
                else B.heals = B.part = 1;
            }
        } else if (t0 >= 0) break;
        if (B.part) B.deaf = k % 1200 >= 480;
        if (k == ask) (void)v90m_retrain(B.m);
        o->asked += ec_asked(A.m, &na); o->asked += ec_asked(B.m, &nb);
        v90m_get_stats(A.m, &st);
        if (o->first < 0 && st.retrains) o->first = k;
    }
    v90m_get_state(A.m, &sa); v90m_get_restarts(A.m, &rs);
    o->kept = t0 >= 0 && k >= t0 + 40 * S;
    o->rate = sa.rx_bps; o->moving = sa.moving;
    o->ours = rs.retrain_ours + rs.retrain_far; o->reneg = rs.reneg_ours + rs.reneg_far;
    o->bad = A.bad + B.bad; o->got += A.got + B.got;
    v90m_destroy(A.m); v90m_destroy(B.m); v90m_ec_destroy(A.ec); v90m_ec_destroy(B.ec);
}

static void hard_cases(void)
{
    static const int SNR[] = { 36, 34, 32, 30, 28, 26 };
    static const int AT[] = { -400, -100, 0, 40, 100, 400 };     /* ms */
    hard_t h;
    unsigned i;
    long first;
    printf("V.34, noise that stays, in what the answerer hears\n");
    for (i = 0; i < sizeof SNR / sizeof SNR[0]; i++) {
        hard(SNR[i], -1, &h);
        printf("  %d dB: %d to %d bit/s, renegotiations %u, retrains %u, of them for error control %u, link %s, %ld octets, %ld wrong\n",
               SNR[i], h.rate0, h.rate, h.reneg, h.ours, h.asked, h.kept ? "kept" : "lost", h.got, h.bad);
        CHECK(h.kept); CHECK(h.moving); CHECK_EQ_I(h.asked, 0); CHECK_EQ_I(h.bad, 0);
    }
    printf("V.34, the caller hears some of the time, and its host asks for a retrain as well\n");
    hard(0, -1, &h);
    first = h.first;
    CHECK(first > 0); CHECK(h.asked >= 1); CHECK_EQ_I(h.ours, 1);
    for (i = 0; i < sizeof AT / sizeof AT[0]; i++) {
        hard(0, first + AT[i] * 8, &h);
        printf("  %+4d ms from ours: retrains %u, of them for error control %u, link %s, %ld octets, %ld wrong\n",
               AT[i], h.ours, h.asked, h.kept ? "kept" : "lost", h.got, h.bad);
        CHECK(h.kept); CHECK(h.moving); CHECK_EQ_I(h.ours, 1); CHECK_EQ_I(h.bad, 0);
    }
}

int main(void)
{
    static const struct { const char *n; uint32_t mods; v90m_conn c; } t[] = {
        { "V.92", V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_V92, V90M_CONN_V92 },
        { "V.90", V90M_MOD_V34 | V90M_MOD_V90, V90M_CONN_V90 },
        { "V.34", V90M_MOD_V34, V90M_CONN_V34 },
        { "V.32bis", V90M_MOD_V32BIS, V90M_CONN_V32BIS },
    };
    unsigned i; int w;
    printf("ec_silence: the far end answers no poll, its line good\n");
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        for (w = HEALS; w <= NOT_GIVEN; w++) run(t[i].n, t[i].mods, t[i].c, w);
    hard_cases();
    T_REPORT("test_ec_silence");
}
