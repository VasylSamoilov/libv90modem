/* v90m_set_v90_sides (V.90 9.1.1): our caller against our answerer, each as
 * the analogue modem, the digital modem or either. The pair settles who sends
 * PCM; without a pair the call is V.34's. Both laws; data without a wrong bit;
 * in each V.90 pairing a retrain asked for by either end, after which the
 * sides are as before; V.92 the same. Octets in blocks of 40 each way. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"

#define BLOCK 40
#define A V90M_V90_ANALOG
#define D V90M_V90_DIGITAL

typedef struct { v90m_t *m; uint32_t tx, rx; int seen; long bits, bad; } end_t;

/* data: the recurring pattern of x^23 + x^18 + 1, checked against itself */
static int prbs(uint32_t *s, int in)
{
    int b = (int)((*s >> 22 ^ *s >> 17) & 1u);
    *s = *s << 1 | (uint32_t)(in < 0 ? b : in);
    return b;
}
static int end_get(void *u) { return prbs(&((end_t *)u)->tx, -1); }
static void end_put(void *u, int b)
{
    end_t *e = u;
    int want = prbs(&e->rx, b);
    if (e->seen < 400) { e->seen++; return; }
    e->bits++; e->bad += want != b;
}
static end_t e[2];
static uint8_t rx[2][BLOCK];

static void run(double seconds)
{
    uint8_t tx[2][BLOCK];
    long k;
    for (k = 0; k < (long)(seconds * 8000 / BLOCK); k++) {
        v90m_process_g711(e[0].m, rx[0], tx[0], BLOCK);
        v90m_process_g711(e[1].m, rx[1], tx[1], BLOCK);
        memcpy(rx[0], tx[1], BLOCK); memcpy(rx[1], tx[0], BLOCK);
    }
}

/* side: who sends PCM, 0 the caller, 1 the answerer, -1 neither */
static void check(const char *when, int side, unsigned mods)
{
    v90m_state s[2];
    v90m_negotiation n;
    int i;
    for (i = 0; i < 2; i++) {
        v90m_conn want = side < 0 ? V90M_CONN_V34 : mods & V90M_MOD_V92 ? V90M_CONN_V92 : V90M_CONN_V90;
        v90m_get_state(e[i].m, &s[i]);
        v90m_get_negotiation(e[i].m, &n);
        CHECK(s[i].moving); CHECK_EQ_I(s[i].modulation, want); CHECK_EQ_I(s[i].used_v8, 1);
        CHECK_EQ_I(n.far_menu, 1); CHECK_EQ_I(n.jm_pcm, side < 0 ? 0 : side == 1 ? V90M_V8_PCM_DIGITAL : V90M_V8_PCM_ANALOG);
        CHECK(e[i].bits > 5000); CHECK_EQ_I((int)e[i].bad, 0);
        e[i].seen = 0; e[i].bits = 0;
    }
    if (side >= 0) { CHECK(s[side].tx_bps >= 48000); CHECK(s[!side].tx_bps < 48000); }
    printf("    %s: %s, caller sends %d, answerer %d\n", when, v90m_conn_name(s[0].modulation), s[0].tx_bps, s[1].tx_bps);
}

static void call(unsigned mods, int alaw, int cs, int as)
{
    static const char *const name[4] = { "default", "analogue", "digital", "either" };
    int c = cs ? cs : A, a = as ? as : D, i, k, err;
    int side = (c & A) && (a & D) ? 1 : (c & D) && (a & A) ? 0 : -1;
    printf("  %s %s: caller %s, answerer %s\n", mods & V90M_MOD_V92 ? "V.92" : "V.90", alaw ? "A-law" : "mu-law", name[cs], name[as]);
    memset(rx, alaw ? 0xD5 : 0xFF, sizeof rx);
    for (i = 0; i < 2; i++) {
        v90m_cfg g;
        memset(&e[i], 0, sizeof e[i]);
        e[i].tx = 1;
        v90m_cfg_default(&g);
        g.role = i ? V90M_ROLE_ANSWER : V90M_ROLE_ORIGINATE;
        g.modulations = mods; g.alaw = alaw; g.getbit = end_get; g.putbit = end_put; g.user = &e[i];
        e[i].m = v90m_create(&g, &err);
        CHECK_EQ_I(v90m_set_v90_sides(e[i].m, 0), V90M_EINVAL);
        CHECK_EQ_I(v90m_set_v90_sides(e[i].m, 4), V90M_EINVAL);
        if (i ? as : cs) CHECK_EQ_I(v90m_set_v90_sides(e[i].m, i ? as : cs), V90M_OK);
    }
    run(mods & V90M_MOD_V92 ? 28 : 20);
    CHECK_EQ_I(v90m_set_v90_sides(e[0].m, A), V90M_ESTATE);
    check("start", side, mods);
    for (k = 0; k < 2 && side >= 0; k++) {
        v90m_restarts r;
        CHECK_EQ_I(v90m_retrain(e[k].m), V90M_OK);
        run(mods & V90M_MOD_V92 ? 20 : 15);
        for (i = 0; i < 2; i++) { e[i].seen = 0; e[i].bits = e[i].bad = 0; }
        run(1);
        check(k ? "after the answerer's retrain" : "after the caller's retrain", side, mods);
        v90m_get_restarts(e[k].m, &r);
        CHECK_EQ_I((int)r.retrain_ours, 1);
    }
    for (i = 0; i < 2; i++) v90m_destroy(e[i].m);
}

int main(void)
{
    static const unsigned v90 = V90M_MOD_V34 | V90M_MOD_V90;
    v90m_cfg g; v90m_t *m; int err, c, a;
    v90m_cfg_default(&g); g.modulations = V90M_MOD_V34;
    m = v90m_create(&g, &err);
    CHECK_EQ_I(v90m_set_v90_sides(m, A), V90M_EINVAL);
    CHECK_EQ_I(v90m_set_v90_sides(NULL, A), V90M_EINVAL);
    v90m_destroy(m);
    for (c = 0; c < 4; c++) for (a = 0; a < 4; a++) call(v90, 0, c, a);
    call(v90, 1, A, D); call(v90, 1, D, A);
    call(v90 | V90M_MOD_V92, 0, A | D, A | D); call(v90 | V90M_MOD_V92, 0, D, A);
    T_REPORT("v90_sides");
}
