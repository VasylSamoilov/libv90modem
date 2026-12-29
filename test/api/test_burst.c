/* A loud disturbance in data mode, and the line there all the while: a click
 * or burst of some ms on it, or noise of some hundred. Two of this library's
 * modems (test/callpair.h) on a quiet line, one end hears it 2 s into data
 * mode. The call goes on: at once, by a renegotiation or by a retrain, and
 * its data is free of errors again at the end.
 *
 * A receiver that is told a silence by the level (0.9.9, 0.9.10) must not
 * take this for one. The burst put up the level the line was measured
 * against, so that the line itself was 12 dB under it (modem/linegone.h,
 * and V.32bis calling); the noise put down the equaliser, so that what came
 * out of it was weak (v34up_watch). Each ended calls that were good.
 *
 * And short bursts well under the signal, many of them (hits): the receiver
 * is back in step after each by itself. V.34's carrier loop, steered by the
 * wrong decisions, left after 1 in 20 to 100 of them at 33600, and the data
 * stopped until the error watch renegotiated, a second or two later (seen on
 * a real line; v34up.c, hit_held). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"
#include "../sim/noise.h"
#include "../../modem/linegone.h"
#include "../../api/v90modem_priv.h"   /* (the V.34 MPs pushed to 33600) */

enum { ANSWERER, CALLER };
typedef struct {
    const char *name;
    unsigned mods;
    v90m_conn conn;
    int hears, ms, rms;         /* rms 0: a square wave at full scale */
} case_t;
static const case_t CASES[] = {
    { "V.32bis", V90M_MOD_V32BIS, V90M_CONN_V32BIS, ANSWERER, 20, 0 },
    { "V.32bis", V90M_MOD_V32BIS, V90M_CONN_V32BIS, CALLER, 20, 0 },
    { "V.34", V90M_MOD_V34, V90M_CONN_V34, ANSWERER, 20, 0 },
    { "V.34", V90M_MOD_V34, V90M_CONN_V34, CALLER, 20, 0 },
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, ANSWERER, 20, 0 },
    { "x2", V90M_MOD_X2 | V90M_MOD_V34, V90M_CONN_X2, ANSWERER, 20, 0 },
    { "K56flex", V90M_MOD_K56 | V90M_MOD_V34, V90M_CONN_K56FLEX, ANSWERER, 20, 0 },
    { "V.34", V90M_MOD_V34, V90M_CONN_V34, ANSWERER, 300, 3000 },
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, ANSWERER, 300, 3000 },
};
#define NCASES ((int)(sizeof CASES / sizeof CASES[0]))

static int hears;
static cpair_t p;
/* the line 12 dB down: where there is room above it for a disturbance */
static int step(double add)
{
    int r = cp_step(&p);
    int16_t *x = hears == CALLER ? &p.b_rx : &p.a_rx;
    *x = cp_clip(*x * 0.25 + add);
    return r;
}

static void one(const case_t *c)
{
    bearer_cfg bc;
    rng_t r;
    cp_end_t *e = c->hears == CALLER ? &p.b : &p.a;
    cp_ber_t t0, tail;
    v90m_stats s;
    long k0, k, end;
    bearer_cfg_clear(&bc);
    bc.echo_b = 0.1; bc.echo_b_delay = 24;
    rng_seed(&r, 7);
    hears = c->hears;
    if (cp_init(&p, c->mods, c->mods, c->conn, &bc)) { CHECK(0); return; }
    while (p.t_data < 0 && p.k < 8000L * 40 && step(0)) ;
    if (p.t_data < 0) { printf("  %s: no data mode\n", c->name); CHECK(0); cp_free(&p); return; }
    for (k0 = p.k + 16000; p.k < k0; ) step(0);
    for (k = 0; k < c->ms * 8L; k++) step(c->rms ? c->rms * rng_gauss(&r) : (k / 4) & 1 ? 30000 : -30000);
    /* a call given up as silent ends after 2.7 s; V.32bis takes 6 s to agree
     * on another rate, a retrain is over in 14 */
    for (end = p.k + 8000L * 18; p.k < end && step(0); ) ;
    t0 = cp_ber(e);
    for (end = p.k + 8000L * 2; p.k < end && step(0); ) ;
    tail = cp_ber_since(e, t0);
    v90m_get_stats(e->m, &s);
    printf("  %-7s the %s hears %3d ms: ended %d and %d, %s; last 2 s %ld bits, %ld wrong\n", c->name,
           c->hears == CALLER ? "caller" : "answerer", c->ms, (int)p.a.s.end, (int)p.b.s.end,
           s.retrains ? "retrained" : s.renegotiations ? "renegotiated" : "carried on", tail.bits, tail.errs + tail.unlocked);
    CHECK_EQ_I(p.a.s.end, V90M_END_NONE); CHECK_EQ_I(p.b.s.end, V90M_END_NONE);
    /* V.34 runs at the rate its limits allow, where one error event of the
     * trellis decoder in 5000 blocks of 1000 bits is expected */
    CHECK(tail.bits > 0 && tail.losses <= (c->mods == V90M_MOD_V34));
    CHECK(tail.errs + tail.unlocked <= (c->mods == V90M_MOD_V34 ? 100 : 0));
    cp_free(&p);
}

/* 200 bursts of 20 ms, db dB under the signal, 0.4 to 1.2 s apart: no
 * renegotiation, no retrain, and the data right at the end. V.34 at 33600, which both MPs ask for whatever the codec's noise
 * says (test_getters_compat.c); V.90's upstream at the rate it takes */
typedef struct { const char *name; unsigned mods; v90m_conn conn; int hears, db; } hits_t;
static const hits_t HITS[] = {
    { "V.34", V90M_MOD_V34, V90M_CONN_V34, ANSWERER, 20 },
    { "V.34", V90M_MOD_V34, V90M_CONN_V34, ANSWERER, 26 },
    { "V.34", V90M_MOD_V34, V90M_CONN_V34, CALLER, 26 },
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, ANSWERER, 26 },
};
#define NHITS ((int)(sizeof HITS / sizeof HITS[0]))

static void ask_33600(v34dx_t *d)
{
    if (d->state != DX_P4_MP || !d->tx_next || d->in_reneg) return;
    if (d->cfg.answer) d->mp.max_ca = 14; else d->mp.max_ac = 14;
}

static void hits(const hits_t *c)
{
    bearer_cfg bc;
    rng_t r;
    cp_end_t *e = c->hears == CALLER ? &p.b : &p.a;
    int16_t *x = c->hears == CALLER ? &p.b_rx : &p.a_rx;
    v90m_stats s;
    cp_ber_t t0, tail;
    double pw = 0, rms;
    long k, next, end;
    int i, over = 0;
    bearer_cfg_clear(&bc);
    rng_seed(&r, 11);
    if (cp_init(&p, c->mods, c->mods, c->conn, &bc)) { CHECK(0); return; }
    while (p.t_data < 0 && p.k < 8000L * 40 && cp_step(&p)) {
        if (c->conn != V90M_CONN_V34) continue;
        ask_33600(&v90m__answer(p.a.m)->v34.dx);
        if (v90m__orig(p.b.m)->phase == ORIG_V34) ask_33600(&v90m__orig(p.b.m)->e.v34.dx);
    }
    if (p.t_data < 0) { printf("  %s: no data mode\n", c->name); CHECK(0); cp_free(&p); return; }
    for (k = 0; k < 16000; k++) { cp_step(&p); pw += (double)*x * *x; }
    rms = sqrt(pw / 16000) * pow(10, -c->db / 20.0);
    for (i = 0; i < 200 && !over; i++) {
        for (k = 0; k < 160 && !over; k++) { *x = cp_clip(*x + rms * rng_gauss(&r)); over = !cp_step(&p); }
        next = 3200 + (long)(rng_uniform(&r) * 6400);
        for (k = 0; k < next && !over; k++) over = !cp_step(&p);
    }
    t0 = cp_ber(e);
    for (end = p.k + 8000L * 2; p.k < end && !over; ) over = !cp_step(&p);
    tail = cp_ber_since(e, t0);
    v90m_get_stats(e->m, &s);
    printf("  %-7s the %s hears 200 x 20 ms, %d dB under it, at %d bit/s: %u renegotiations, %u retrains; last 2 s %ld bits, %ld wrong\n",
           c->name, c->hears == CALLER ? "caller" : "answerer", c->db, e->s.rx_bps, s.renegotiations, s.retrains, tail.bits, tail.errs + tail.unlocked);
    CHECK(!over); CHECK_EQ_I((int)s.renegotiations, 0); CHECK_EQ_I((int)s.retrains, 0);
    if (c->conn == V90M_CONN_V34) CHECK_EQ_I(e->s.rx_bps, 33600);
    CHECK(tail.bits > 0 && !tail.errs && !tail.unlocked && !tail.losses);
    cp_free(&p);
}

/* linegone() alone, over a line of noise at rms: its measure stays the line's
 * after 60 s, a silence is told, and a burst is none */
static void level(int rms)
{
    linegone_t g;
    rng_t r;
    long i, silent = 0;
    memset(&g, 0, sizeof g);
    rng_seed(&r, (unsigned)rms);
    for (i = 0; i < 8000L * 60; i++) silent += linegone(&g, (int16_t)(rms * rng_gauss(&r)), 1);
    CHECK_EQ_I(silent, 0);
    CHECK(g.ref > rms * rms / 2 && g.ref < rms * rms * 3 / 2);
    for (i = 0; i < 160; i++) silent += linegone(&g, i & 4 ? 32767 : -32768, 1);
    for (i = 0; i < 16000; i++) silent += linegone(&g, (int16_t)(rms * rng_gauss(&r)), 1);
    CHECK_EQ_I(silent, 0);
    for (i = 0; i < 1600; i++) silent += linegone(&g, 0, 1);
    CHECK(silent > 1600 - (LINEGONE_MS + 60) * 8);
}

int main(int argc, char **argv)
{
    int only = t_case_arg(argc, argv, NCASES + 1 + NHITS), k;
    for (k = 1; k <= NCASES; k++) if (T_CASE(only, k)) one(&CASES[k - 1]);
    if (T_CASE(only, NCASES + 1)) { level(150); level(1000); level(6000); }
    for (k = 1; k <= NHITS; k++) if (T_CASE(only, NCASES + 1 + k)) hits(&HITS[k - 1]);
    T_REPORT("burst");
}
