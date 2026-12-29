/* v90m_retrain, v90m_renegotiate and v90m_cleardown from inside getbit and
 * putbit, as the top of v90modem.h allows, both ends the library's own over
 * a line of 16-bit samples. In each call one end asks, at a different bit
 * of its frames every time, for a renegotiation from getbit, one from
 * putbit, a retrain from getbit, one from putbit, and a cleardown from
 * getbit where the modulation has one. Each is accepted, a retrain asked for
 * a second time in the same callback is refused, the bits that putbit still
 * gets in that sample are right, data moves again on both ends with the
 * O.150 sequence right, both ends count the same, and the cleardown ends the
 * call. Then what else may happen in the sample of a retrain, V.90 calling:
 * a cleardown asked for before or after it, the digital modem's cleardown or
 * renegotiation received (set in the engine by its handle: linked with the
 * development archive alone). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "../../sim/bert.h"
#include "../../api/v90modem_priv.h"
#include "../../modem/v90a_priv.h"

enum { ASK_RENEG, ASK_RETRAIN, ASK_CLEARDOWN, RETRAIN_CLEARDOWN, CLEARDOWN_RETRAIN, RETRAIN_FAR_CLEARDOWN, RETRAIN_FAR_RENEG };
static const struct { int what, put; } steps[] = {
    { ASK_RENEG, 0 }, { ASK_RENEG, 1 }, { ASK_RETRAIN, 0 }, { ASK_RETRAIN, 1 }, { ASK_CLEARDOWN, 0 }
};
#define CLEARDOWN_STEP 4

typedef struct {
    v90m_t *m;
    bert_gen_t g;
    bert_chk_t k;
    int due;            /* bits until the call below is made, 0: none */
    int what, put;
    int rc, again;      /* what the call returned, and the second one in that callback */
} end_t;

static void ask(end_t *e)
{
    if (e->what > ASK_CLEARDOWN) {
        v90a_t *a = &v90m__orig(e->m)->e.v90;
        if (e->what == CLEARDOWN_RETRAIN) { e->rc = v90m_cleardown(e->m); e->again = v90m_retrain(e->m); return; }
        e->rc = v90m_retrain(e->m);
        if (e->what == RETRAIN_CLEARDOWN) e->again = v90m_cleardown(e->m);
        if (e->what == RETRAIN_FAR_CLEARDOWN) v90a__end(a, V90A_ERR_CLEARDOWN);
        if (e->what == RETRAIN_FAR_RENEG) a->state = V90A_RENEG;
        return;
    }
    e->rc = e->what == ASK_RENEG ? v90m_renegotiate(e->m) : e->what == ASK_RETRAIN ? v90m_retrain(e->m) : v90m_cleardown(e->m);
    if (e->what == ASK_RETRAIN) e->again = v90m_retrain(e->m);
}
static int get(void *u)
{
    end_t *e = u;
    if (e->due > 0 && !e->put && --e->due == 0) ask(e);
    return bert_gen_bit(&e->g);
}
static void put(void *u, int b)
{
    end_t *e = u;
    bert_chk_bit(&e->k, b);
    if (e->due > 0 && e->put && --e->due == 0) ask(e);
}

static void end_init(end_t *e, v90m_role role, unsigned mods, uint32_t seed)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    bert_gen_init(&e->g, seed); bert_chk_init(&e->k);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods;
    c.getbit = get; c.putbit = put; c.user = e;
    e->m = v90m_create(&c, &err);
    CHECK(e->m != NULL);
}

static void call(const char *name, unsigned mods, v90m_conn conn, int by_answerer, int cleardown)
{
    static end_t cl, an;
    end_t *asker = by_answerer ? &an : &cl;
    int16_t c_rx = 0, a_rx = 0, c_tx, a_tx;
    long errs;          /* wrong bits before the call from a callback */
    int k, step = 0, asked = 0, stopped = 0, rn = 0, rt = 0, quiet = 0, up = 0;
    v90m_state s1, s2;
    v90m_stats sc, sa;
    v90m_restarts r;
    end_init(&cl, V90M_ROLE_ORIGINATE, mods, 0x4321);
    end_init(&an, V90M_ROLE_ANSWER, mods, 0x1234);
    memset(&s1, 0, sizeof s1); memset(&s2, 0, sizeof s2);
    if (cl.m && an.m) {
        for (k = 0; k < 8000 * 120 && (s1.end == V90M_END_NONE || s2.end == V90M_END_NONE); k++) {
            v90m_process_linear(cl.m, &c_rx, &c_tx, 1);
            v90m_process_linear(an.m, &a_rx, &a_tx, 1);
            a_rx = c_tx; c_rx = a_tx;
            v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
            if (asked && asker->due == 0 && !(s1.moving && s2.moving)) stopped = 1;
            quiet = s1.moving && s2.moving && s1.modulation == conn ? quiet + 1 : 0;
            if (quiet < 8000 || (asked && !stopped)) continue;
            /* data has moved for a second */
            if (!up) { up = 1; printf("  %s, the %s: %d / %d bit/s\n", name, by_answerer ? "answerer" : "caller", s1.tx_bps, s1.rx_bps); }
            if (asked) {
                v90m_get_stats(cl.m, &sc); v90m_get_stats(an.m, &sa);
                CHECK_EQ_I(sc.renegotiations, rn); CHECK_EQ_I(sa.renegotiations, rn);
                CHECK_EQ_I(sc.retrains, rt); CHECK_EQ_I(sa.retrains, rt);
                v90m_get_restarts(asker->m, &r);
                CHECK_EQ_I(r.retrain_host, rt); CHECK_EQ_I(r.last, V90M_CAUSE_HOST);
                CHECK(cl.k.locked && an.k.locked);
                asked = stopped = 0; step++;
            }
            if (step == CLEARDOWN_STEP + cleardown) break;
            asker->what = steps[step].what; asker->put = steps[step].put;
            asker->rc = asker->again = 99;
            asker->due = 101 + 37 * step;
            asked = 1; quiet = 0; errs = asker->k.errs;
            rn += asker->what == ASK_RENEG; rt += asker->what == ASK_RETRAIN;
            while (asker->due > 0 && k < 8000 * 120) {
                v90m_process_linear(cl.m, &c_rx, &c_tx, 1);
                v90m_process_linear(an.m, &a_rx, &a_tx, 1);
                a_rx = c_tx; c_rx = a_tx; k++;
            }
            CHECK_EQ_I(asker->rc, V90M_OK);
            CHECK_EQ_I(asker->k.errs, errs);
            if (asker->what == ASK_RETRAIN) CHECK_EQ_I(asker->again, V90M_ESTATE);
        }
        printf("    %d renegotiations, %d retrains asked for in callbacks, ends %d / %d\n", rn, rt,
               s1.end, s2.end);
        CHECK_EQ_I(step, CLEARDOWN_STEP);
        if (cleardown) CHECK_EQ_I((by_answerer ? s2 : s1).end, V90M_END_CLEARDOWN_OURS);
    }
    v90m_destroy(cl.m); v90m_destroy(an.m);
}

/* two things in one sample of a V.90 caller's data mode; retrains: how many
 * begin; end: the caller's, V90M_END_NONE where data moves again */
static void same_sample(const char *name, int what, int again, int retrains, v90m_end end)
{
    static end_t cl, an;
    int16_t c_rx = 0, a_rx = 0, c_tx, a_tx;
    int k, quiet = 0, asked = 0;
    v90m_state s1, s2;
    v90m_stats sc;
    end_init(&cl, V90M_ROLE_ORIGINATE, V90M_MOD_V90, 0x4321);
    end_init(&an, V90M_ROLE_ANSWER, V90M_MOD_V90, 0x1234);
    memset(&s1, 0, sizeof s1); memset(&s2, 0, sizeof s2);
    if (cl.m && an.m) {
        cl.what = what;
        for (k = 0; k < 8000 * 60 && s1.end == V90M_END_NONE; k++) {
            v90m_process_linear(cl.m, &c_rx, &c_tx, 1);
            v90m_process_linear(an.m, &a_rx, &a_tx, 1);
            a_rx = c_tx; c_rx = a_tx;
            v90m_get_state(cl.m, &s1); v90m_get_state(an.m, &s2);
            quiet = s1.moving && s2.moving ? quiet + 1 : 0;
            if (quiet < 8000) continue;
            if (asked) break;
            cl.due = 101; asked = 1; quiet = 0;
        }
        v90m_get_stats(cl.m, &sc);
        printf("  %s: %u retrains, end %d\n", name, sc.retrains, s1.end);
        CHECK_EQ_I(cl.rc, V90M_OK); CHECK_EQ_I(cl.again, again);
        CHECK_EQ_I(sc.retrains, retrains); CHECK_EQ_I(s1.end, end);
        if (end == V90M_END_NONE) CHECK(quiet >= 8000 && cl.k.locked && an.k.locked);
    }
    v90m_destroy(cl.m); v90m_destroy(an.m);
}

#define NCALLS 13
int main(int argc, char **argv)
{
    static const struct { const char *name; unsigned mods; v90m_conn conn; int answerer, cleardown; } t[] = {
        { "V.90", V90M_MOD_V90, V90M_CONN_V90, 1, 1 },
        { "V.92", V90M_MOD_V90 | V90M_MOD_V92, V90M_CONN_V92, 1, 1 },
        { "V.34", V90M_MOD_V34, V90M_CONN_V34, 1, 1 },
        /* x2: its client alone asks for rate changes; no cleardown there */
        { "x2", V90M_MOD_V34 | V90M_MOD_X2, V90M_CONN_X2, 0, 0 },
        { "V.32bis", V90M_MOD_V32BIS, V90M_CONN_V32BIS, 1, 0 },
    };
    int i, by, n = 0;
    (void)t_case_arg(argc, argv, NCALLS);
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("retrain, renegotiation and cleardown asked for in getbit and putbit\n");
    for (i = 0; i < (int)(sizeof t / sizeof t[0]); i++)
        for (by = 0; by <= t[i].answerer; by++) {
            n++;
            if (!T_CASE(t_one_case, n)) continue;
            call(t[i].name, t[i].mods, t[i].conn, by, t[i].cleardown);
        }
    if (T_CASE(t_one_case, 10)) same_sample("retrain, then cleardown", RETRAIN_CLEARDOWN, V90M_ESTATE, 1, V90M_END_NONE);
    if (T_CASE(t_one_case, 11)) same_sample("cleardown, then retrain", CLEARDOWN_RETRAIN, V90M_ESTATE, 0, V90M_END_CLEARDOWN_OURS);
    if (T_CASE(t_one_case, 12)) same_sample("retrain, then the far end's cleardown", RETRAIN_FAR_CLEARDOWN, 0, 0, V90M_END_CLEARDOWN_FAR);
    if (T_CASE(t_one_case, 13)) same_sample("retrain, then the far end's renegotiation", RETRAIN_FAR_RENEG, 0, 1, V90M_END_NONE);
    T_REPORT("calls from callbacks");
}
