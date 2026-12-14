/* V.32terbo through the public API (V90M_MOD_V32TERBO, issue #42): our
 * caller against our answerer back to back (4-wire, one sample each way).
 * Both with it: 19200 both ways, reported as V.32bis at 19200; a
 * renegotiation to 14400 asked for by the caller through the engine
 * (orig_renegotiate; the public API has no call for it): V90M_EV_RATES at
 * both ends, 14400, v90m_stats.renegotiations 1 / 1, no retrain. The
 * answerer's ceilings: 16800, and 14400, where terbo is not offered at all.
 * Either end without it: 14400. (Unreleased) v90m_get_conn at both ends:
 * V.32terbo at 16800 and 19200, V.32bis at 14400 (after the renegotiation
 * too); a V.32 caller (its engine made V.32 as it starts): 9600, V.32 at
 * both ends, v90m_state.modulation V.32bis. Linked with the development archive alone,
 * for the engines' handles (api/v90modem_priv.h). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "../../api/v90modem_priv.h"

typedef struct { v90m_t *m; v90m_async_t *a; int rates_ev; } end_t;
static int  end_get(void *u) { return v90m_async_getbit(((end_t *)u)->a); }
static void end_put(void *u, int b) { v90m_async_putbit(((end_t *)u)->a, b); }
static void end_event(void *u, v90m_event ev) { if (ev == V90M_EV_RATES) ((end_t *)u)->rates_ev++; }

static end_t cl, an;
static int16_t c_rx, a_rx;
static void conn_is(v90m_conn want);

#define BASE (V90M_MOD_V32BIS | V90M_MOD_V22)
#define TERBO (BASE | V90M_MOD_V32TERBO)

static void end_init(end_t *e, v90m_role role, unsigned mods, int max_down)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    e->a = v90m_async_create(&err);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods; c.max_down_bps = max_down;
    c.getbit = end_get; c.putbit = end_put; c.on_event = end_event; c.user = e;
    e->m = v90m_create(&c, &err);
    CHECK(e->m != NULL);
}

static void done(void)
{
    if (cl.m) v90m_destroy(cl.m);
    if (an.m) v90m_destroy(an.m);
    v90m_async_destroy(cl.a); v90m_async_destroy(an.a);
}

static void step(void)
{
    int16_t c_tx, a_tx;
    v90m_process_linear(cl.m, &c_rx, &c_tx, 1);
    v90m_process_linear(an.m, &a_rx, &a_tx, 1);
    a_rx = c_tx; c_rx = a_tx;
}

/* samples until both ends move user data (V.32bis), or -1 */
static long to_data(long max)
{
    long k;
    v90m_state s1, s2;
    for (k = 0; k < max; k++) {
        step();
        v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
        if (s1.moving && s2.moving && s1.modulation == V90M_CONN_V32BIS && s2.modulation == V90M_CONN_V32BIS) return k;
    }
    return -1;
}

/* a line of text each way, read back whole within 1 s */
static void exchange(const char *tag)
{
    static const char to_an[] = "V.32terbo, caller to answerer: 0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n";
    static const char to_cl[] = "V.32terbo, answerer to caller: abcdefghijklmnopqrstuvwxyz 9876543210\r\n";
    char ga[128], gc[128];
    size_t na = 0, nc = 0;
    long k;
    CHECK_EQ_I((int)v90m_async_write(cl.a, (const uint8_t *)to_an, strlen(to_an)), (int)strlen(to_an));
    CHECK_EQ_I((int)v90m_async_write(an.a, (const uint8_t *)to_cl, strlen(to_cl)), (int)strlen(to_cl));
    for (k = 0; k < 8000 && (na < strlen(to_an) || nc < strlen(to_cl)); k++) {
        step();
        na += v90m_async_read(an.a, (uint8_t *)ga + na, sizeof ga - 1 - na);
        nc += v90m_async_read(cl.a, (uint8_t *)gc + nc, sizeof gc - 1 - nc);
    }
    ga[na] = gc[nc] = 0;
    printf("    %s: %u and %u octets across, %s\n", tag, (unsigned)na, (unsigned)nc,
           !strcmp(ga, to_an) && !strcmp(gc, to_cl) ? "both as sent" : "NOT as sent");
    CHECK(!strcmp(ga, to_an)); CHECK(!strcmp(gc, to_cl));
}

/* a call between a caller with cmods and an answerer with amods (its
 * max_down_bps a_max): data at want both ways, at both ends. Leaves the
 * pair open (0) or closes it on a failure (-1) */
static int call(const char *what, unsigned cmods, unsigned amods, int a_max, int want)
{
    v90m_state s1, s2;
    long k;
    end_init(&cl, V90M_ROLE_ORIGINATE, cmods, 0);
    end_init(&an, V90M_ROLE_ANSWER, amods, a_max);
    c_rx = a_rx = 0;
    if (!cl.m || !an.m) { done(); return -1; }
    k = to_data(8000L * 30);
    v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
    printf("  %s: %s after %.2f s, caller %d/%d, answerer %d/%d bit/s, %s\n", what, k >= 0 ? "data" : "NO DATA", k / 8000.0,
           s1.tx_bps, s1.rx_bps, s2.tx_bps, s2.rx_bps, v90m_conn_name(s1.modulation));
    CHECK(k >= 0);
    if (k < 0) { done(); return -1; }
    CHECK_EQ_I(s1.modulation, V90M_CONN_V32BIS); CHECK_EQ_I(s2.modulation, V90M_CONN_V32BIS);
    CHECK_EQ_I(s1.tx_bps, want); CHECK_EQ_I(s1.rx_bps, want);
    CHECK_EQ_I(s2.tx_bps, want); CHECK_EQ_I(s2.rx_bps, want);
    conn_is(want > 14400 ? V90M_CONN_V32TERBO : V90M_CONN_V32BIS);
    exchange("data");
    return 0;
}

/* (Unreleased) v90m_get_conn at both ends, printed */
static void conn_is(v90m_conn want)
{
    v90m_conn c1 = v90m_get_conn(cl.m), c2 = v90m_get_conn(an.m);
    printf("    v90m_get_conn: caller %s, answerer %s\n", v90m_conn_name(c1), v90m_conn_name(c2));
    CHECK_EQ_I(c1, want); CHECK_EQ_I(c2, want);
}

static void uncoded(void)
{
    int force;
    for (force = 1; force <= 3; force++) {
        v90m_v32_start s;
        c_rx = a_rx = 0;
        end_init(&cl, V90M_ROLE_ORIGINATE, V90M_MOD_V32BIS, 0);
        end_init(&an, V90M_ROLE_ANSWER, V90M_MOD_V32BIS, 0);
        if (force & 1) CHECK_EQ_I(v90m_set_v32_uncoded(cl.m), V90M_OK);
        if (force & 2) CHECK_EQ_I(v90m_set_v32_uncoded(an.m), V90M_OK);
        CHECK(to_data(18 * 8000) > 0);
        conn_is(V90M_CONN_V32);
        CHECK_EQ_I(v90m_set_v32_uncoded(an.m), V90M_ESTATE);
        CHECK_EQ_I(v90m_get_v32_start(an.m, &s, sizeof s), (int)sizeof s);
        CHECK(s.uncoded); CHECK_EQ_I(s.e_word, 0xf311);
        v90m_get_v32_start(cl.m, &s, sizeof s);
        CHECK(s.uncoded); CHECK_EQ_I(s.e_word, 0xf311);
        exchange("nonredundant V.32");
        done();
    }
    end_init(&cl, V90M_ROLE_ORIGINATE, V90M_MOD_V32BIS, 4800);
    end_init(&an, V90M_ROLE_ANSWER, BASE, 0);
    CHECK_EQ_I(v90m_set_v32_uncoded(cl.m), V90M_EINVAL);
    CHECK_EQ_I(v90m_set_v32_uncoded(an.m), V90M_EINVAL);
    done();
}

int main(void)
{
    uncoded();

    v90m_state s1, s2;
    v90m_stats sc, sa;
    long k;
    int ev_c, ev_a, again = 0;

    /* both with it: 19200, then the caller's renegotiation to 14400 */
    if (call("V.32terbo both ends", TERBO, TERBO, 0, 19200) == 0) {
        for (k = 0; k < 8000; k++) step();
        ev_c = cl.rates_ev; ev_a = an.rates_ev;
        CHECK_EQ_I(orig_renegotiate(v90m__orig(cl.m), 14400), 0);
        for (k = 0; k < 8000L * 5; k++) {
            step();
            v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
            if (!again && !s1.moving) again = 1;
            if (again == 1 && s1.moving && s2.moving) { again = 2; break; }
        }
        v90m_get_stats(cl.m, &sc); v90m_get_stats(an.m, &sa);
        printf("  the caller's renegotiation to 14400: data again after %.2f s, caller %d/%d, answerer %d/%d bit/s, %s; "
               "RATES events %d / %d; renegotiations %u / %u, retrains %u / %u\n", k / 8000.0, s1.tx_bps, s1.rx_bps,
               s2.tx_bps, s2.rx_bps, v90m_conn_name(s1.modulation), cl.rates_ev - ev_c, an.rates_ev - ev_a,
               sc.renegotiations, sa.renegotiations, sc.retrains, sa.retrains);
        CHECK_EQ_I(again, 2);
        CHECK_EQ_I(s1.modulation, V90M_CONN_V32BIS); CHECK_EQ_I(s2.modulation, V90M_CONN_V32BIS);
        CHECK_EQ_I(s1.tx_bps, 14400); CHECK_EQ_I(s1.rx_bps, 14400);
        CHECK_EQ_I(s2.tx_bps, 14400); CHECK_EQ_I(s2.rx_bps, 14400);
        CHECK(cl.rates_ev > ev_c); CHECK(an.rates_ev > ev_a);
        CHECK_EQ_I(sc.renegotiations, 1); CHECK_EQ_I(sa.renegotiations, 1);
        CHECK_EQ_I(sc.retrains, 0); CHECK_EQ_I(sa.retrains, 0);
        conn_is(V90M_CONN_V32BIS);
        exchange("after it");
        done();
    }

    /* the answerer's ceiling (one rate both ways, as V.32bis): 16800; at
     * 14400 terbo is not offered (its engine without the two rates) */
    if (call("V.32terbo both ends, the answerer's ceiling 16800", TERBO, TERBO, 16800, 16800) == 0) done();
    if (call("V.32terbo both ends, the answerer's ceiling 14400", TERBO, TERBO, 14400, 14400) == 0) {
        CHECK_EQ_I(v90m__answer(an.m)->u.v32.cfg.rates & V32_RTERBO, 0);
        done();
    }

    /* either end without it */
    if (call("V.32terbo the caller only", TERBO, BASE, 0, 14400) == 0) done();
    if (call("V.32terbo the answerer only", BASE, TERBO, 0, 14400) == 0) done();

    /* (Unreleased) a V.32 caller (its engine made V.32, not V.32bis, as it
     * starts: V.32's rate signals, 4800 and 9600): 9600 both ways, and
     * v90m_get_conn names V.32 at both ends, while v90m_state.modulation
     * stays V90M_CONN_V32BIS */
    end_init(&cl, V90M_ROLE_ORIGINATE, BASE, 0);
    end_init(&an, V90M_ROLE_ANSWER, BASE, 0);
    c_rx = a_rx = 0;
    if (cl.m && an.m) {
        for (k = 0; k < 8000L * 10 && v90m__orig(cl.m)->phase != ORIG_V32; k++) step();
        CHECK_EQ_I(v90m__orig(cl.m)->phase, ORIG_V32);
        v32_set_v32(&v90m__orig(cl.m)->e.leg.v32);
        k = to_data(8000L * 30);
        v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
        printf("  a V.32 caller: %s after %.2f s, caller %d/%d, answerer %d/%d bit/s, %s\n", k >= 0 ? "data" : "NO DATA",
               k / 8000.0, s1.tx_bps, s1.rx_bps, s2.tx_bps, s2.rx_bps, v90m_conn_name(s1.modulation));
        CHECK(k >= 0);
        CHECK_EQ_I(s1.modulation, V90M_CONN_V32BIS); CHECK_EQ_I(s2.modulation, V90M_CONN_V32BIS);
        CHECK_EQ_I(s1.tx_bps, 9600); CHECK_EQ_I(s2.tx_bps, 9600);
        conn_is(V90M_CONN_V32);
        if (k >= 0) exchange("data");
    }
    done();
    CHECK_EQ_I(v90m_get_conn(NULL), V90M_CONN_NONE);
    T_REPORT("v32terbo");
}
