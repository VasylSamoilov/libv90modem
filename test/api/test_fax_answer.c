/* v90m_set_fax_answer: a fax caller's V.8, answered to its end (T.30
 * Appendix VII, V.8 8.2.3). The simulated caller (sim/v8call.h) sends its CM,
 * takes the JM and sends CJ; the answerer is the public API in blocks of 10 ms,
 * and the call begins at different places within a block. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "v8call.h"

#define BLOCK 80
#define FAX_SEND 4      /* V.8 Table 3: transmit facsimile from call terminal */
#define FAX_POLL 5      /* receive facsimile at call terminal */
#define G3 (V8_MOD_V17 | V8_MOD_V29 | V8_MOD_V27TER)
#define ALL (V90M_FAX_V27TER | V90M_FAX_V29 | V90M_FAX_V17)

typedef struct {
    int end, ended;             /* v90m_state.end; how often V90M_EV_ENDED came */
    int since;                  /* v90m_fax_since at the end of the block that ended the call */
    int last;                   /* the samples after the last one that is not silence, in that block */
    int after;                  /* samples that are not silence in the 4 s after it */
    int cj_ms;                  /* from the CJ's end to the JM's; -1 none */
    int jm;                     /* the caller took a JM */
    v8_menu_t menu;             /* it */
    v90m_negotiation n;
} outcome;

static int ended_events;
static void on_event(void *u, v90m_event ev) { (void)u; ended_events += ev == V90M_EV_ENDED; }

static v90m_t *answerer(unsigned mods, int fax)
{
    v90m_cfg g;
    v90m_t *m;
    v90m_cfg_default(&g);
    g.role = V90M_ROLE_ANSWER; g.modulations = mods; g.on_event = on_event;
    m = v90m_create(&g, NULL);
    CHECK(m != NULL);
    if (fax >= 0) CHECK_EQ_I(v90m_set_fax_answer(m, fax), V90M_OK);
    return m;
}

/* shift: samples of silence before the caller begins to listen; cut, stop:
 * v8call_t.cj_cut and .cm_stop */
static outcome run(unsigned mods, int fax, int function, unsigned modes, int shift, int cut, int stop)
{
    static uint8_t rx[BLOCK], tx[BLOCK];
    v90m_t *m = answerer(mods, fax);
    v90m_state st;
    v8call_t c;
    v8_menu_t cm;
    outcome o;
    long t = 0, cj = -1, loud = -1, over = -1;
    int i;
    memset(&o, 0, sizeof o);
    o.since = o.last = o.cj_ms = -1;
    memset(&cm, 0, sizeof cm);
    cm.call_function = (uint8_t)function; cm.modes = (uint16_t)modes; cm.n_mod_octets = 3;
    v8call_init(&c, 8000, 5600, &cm);
    c.cj_cut = cut; c.cm_stop = stop;
    ended_events = 0;
    memset(rx, 0xFF, sizeof rx); memset(tx, 0xFF, sizeof tx);
    for (; t < 8000L * 20 && (over < 0 || t < over + 32000); t += BLOCK) {
        v90m_process_g711(m, rx, tx, BLOCK);
        for (i = 0; i < BLOCK; i++) {
            int16_t x = v90m_g711_decode(0, tx[i]), y = 0;
            v8c_state was = c.state;
            if (x) { if (over < 0) loud = t + i; else o.after++; }
            if (t + i >= shift) v8call_tick(&c, x, &y);
            if (was != V8C_POST && c.state == V8C_POST) cj = t + i;
            rx[i] = v90m_g711_encode(0, y);
        }
        v90m_get_state(m, &st);
        if (over < 0 && st.end != V90M_END_NONE) {
            over = t;
            o.since = v90m_fax_since(m);
            o.last = (int)(t + BLOCK - 1 - loud);
            if (cj >= 0) o.cj_ms = (int)((loud - cj) / 8);
        }
    }
    if (over >= 0 && o.since >= 0) CHECK_EQ_I(v90m_fax_since(m), o.since + (int)(t - BLOCK - over));
    o.end = (int)st.end; o.ended = ended_events;
    o.jm = c.got_jm; o.menu = c.jm;
    v90m_get_negotiation(m, &o.n);
    v90m_destroy(m);
    return o;
}

static void fax_taken(const char *what, const outcome *o, unsigned modes)
{
    printf("  %s: end %d, JM function %d modes %04x, %d samples since it\n", what, o->end, o->menu.call_function, o->menu.modes, o->since);
    CHECK_EQ_I(o->end, V90M_END_FAX); CHECK_EQ_I(o->ended, 1);
    CHECK_EQ_I(o->jm, 1);
    CHECK_EQ_I(o->menu.call_function, FAX_SEND); CHECK_EQ_I(o->menu.modes, modes);
    CHECK_EQ_I(o->menu.has_pcm, 0); CHECK_EQ_I(o->menu.has_prot, 0);
    /* the JM's last sample may itself be silence */
    CHECK(o->since >= 0 && o->since < BLOCK && o->last >= o->since && o->last <= o->since + 2);
    CHECK_EQ_I(o->after, 0);
}

int main(void)
{
    const unsigned all = V90M_MOD_V90 | V90M_MOD_V34 | V90M_MOD_V32BIS | V90M_MOD_V22 | V90M_MOD_V21;
    outcome o;
    v90m_t *m;
    v90m_cfg g;
    uint8_t b[BLOCK];
    int i;

    printf("fax_answer: what is taken\n");
    m = answerer(all, ALL);
    CHECK_EQ_I(v90m_set_fax_answer(m, V90M_FAX_V27TER), V90M_OK); CHECK_EQ_I(v90m_set_fax_answer(m, 0), V90M_OK);
    CHECK_EQ_I(v90m_set_fax_answer(m, V90M_FAX_V17), V90M_EINVAL); CHECK_EQ_I(v90m_set_fax_answer(m, 8 | V90M_FAX_V27TER), V90M_EINVAL);
    CHECK_EQ_I(v90m_set_fax_answer(m, -1), V90M_EINVAL); CHECK_EQ_I(v90m_set_fax_answer(NULL, ALL), V90M_EINVAL);
    CHECK_EQ_I(v90m_fax_since(m), -1); CHECK_EQ_I(v90m_fax_since(NULL), -1);
    memset(b, 0xFF, sizeof b);
    v90m_process_g711(m, b, b, BLOCK);
    CHECK_EQ_I(v90m_set_fax_answer(m, ALL), V90M_ESTATE);
    v90m_destroy(m);
    v90m_cfg_default(&g); g.role = V90M_ROLE_ORIGINATE;
    m = v90m_create(&g, NULL);
    CHECK_EQ_I(v90m_set_fax_answer(m, ALL), V90M_EINVAL);
    v90m_destroy(m);
    m = answerer(all | V90M_MOD_K56, ALL);
    v90m_destroy(m);

    printf("fax_answer: the whole JM, then silence\n");
    for (i = 0; i < 6; i++) {
        o = run(all, ALL, FAX_SEND, G3 | V8_MOD_V34HD, i * 13, 0, 0);
        fax_taken("a Super G3 caller", &o, G3);
        /* V.8 8.2.3: until all three octets of the CJ have come, whose last
         * stop bit takes 3.3 ms and reaches us a block later */
        printf("    the JM ended %d ms after the CJ\n", o.cj_ms);
        CHECK(o.cj_ms >= 10 - 4 && o.cj_ms <= 10 + 4);
        CHECK_EQ_I(o.n.far_menu, 1);
    }
    o = run(all, ALL, FAX_SEND, G3 | V8_MOD_V21, 0, 0, 0); fax_taken("V.21 in the menu", &o, G3);
    o = run(all, ALL, FAX_SEND, V8_MOD_V27TER | V8_MOD_V29, 0, 0, 0); fax_taken("a caller to 9600", &o, V8_MOD_V27TER | V8_MOD_V29);
    o = run(all, V90M_FAX_V27TER, FAX_SEND, G3, 0, 0, 0); fax_taken("V.27 ter alone here", &o, V8_MOD_V27TER);
    o = run(all, ALL, FAX_SEND, V8_MOD_V34HD, 0, 0, 0); fax_taken("only V.34 named", &o, 0);
    o = run(all | V90M_MOD_HST, ALL, FAX_SEND, G3, 0, 0, 0); fax_taken("HST on offer", &o, G3);
    o = run(V90M_MOD_V22, ALL, FAX_SEND, G3, 0, 0, 0); fax_taken("a V.22 answerer", &o, G3);
    o = run(all, ALL, FAX_SEND, G3, 5, 650, 0); fax_taken("CJ cut short", &o, G3);
    o = run(all, ALL, FAX_SEND, G3, 5, 0, 1); fax_taken("no CJ", &o, G3);

    printf("fax_answer: what is not\n");
    o = run(all, -1, FAX_SEND, G3, 0, 0, 0);
    CHECK_EQ_I(o.end, V90M_END_NO_COMMON); CHECK_EQ_I(o.menu.call_function, V8_CALLF_DATA); CHECK_EQ_I(o.menu.modes, 0); CHECK_EQ_I(o.since, -1);
    o = run(all, 0, FAX_SEND, G3, 0, 0, 0);
    CHECK_EQ_I(o.end, V90M_END_NO_COMMON); CHECK_EQ_I(o.menu.call_function, V8_CALLF_DATA); CHECK_EQ_I(o.since, -1);
    o = run(all, ALL, FAX_POLL, G3, 0, 0, 0);
    CHECK_EQ_I(o.end, V90M_END_NO_COMMON); CHECK_EQ_I(o.menu.call_function, V8_CALLF_DATA); CHECK_EQ_I(o.since, -1);
    o = run(V90M_MOD_V22 | V90M_MOD_V21, ALL, V8_CALLF_DATA, V8_MOD_V22 | V8_MOD_V21, 0, 0, 0);
    CHECK(o.end != V90M_END_FAX); CHECK_EQ_I(o.since, -1);
    CHECK_EQ_I(o.menu.call_function, V8_CALLF_DATA); CHECK_EQ_I(o.menu.modes, V8_MOD_V22 | V8_MOD_V21);
    T_REPORT("test_fax_answer");
}
