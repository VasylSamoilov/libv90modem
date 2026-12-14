/* V90M_OPT_V23_EARLY and v90m_get_step (0.9.0): the answerer's steps for a
 * caller without V.8, and V.23 tried early in them. The far ends: a V.23
 * terminal (modem/v23 as a videotex terminal: silent until it has heard
 * our forward channel's mark), V.21 callers that wait silent for our
 * channel 2 mark (a strict one, and one that takes 1300 Hz for it, as a
 * V.21 receiver may: modem/orig.c tick_legacy), and the library's own
 * caller for Bell 103, V.22bis and V.8. Four-wire, one sample each way,
 * with our own signal's echo added where a case says so. */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "v21.h"
#include "v23.h"
#include "tonedet.h"

#define FS 8000
#define FAR_AMP 5000
#define HEARD_BLOCKS 30     /* 300 ms of the tone: a V.21 caller's carrier detect */
#define ISP_MODS 0x5fffu    /* the ISP's mask */

enum { FAR_V23, FAR_V21, FAR_V21_ANY, FAR_ORIG, FAR_SILENT, FAR_MARK, FAR_BURST };

typedef struct { v90m_conn step; int ms; } step_rec;

static struct {
    v90m_t *an, *orig;
    int far, echo256, far_amp;
    v23_t v23;
    v21mod_t mod;
    tonedet_t t1650, t1300;
    int marking;
    step_rec st[16];
    int n;
} w;

static int  one(void *u) { (void)u; return 1; }
static void drop(void *u, int bit) { (void)u; (void)bit; }

static void an_event(void *u, v90m_event ev)
{
    v90m_step s;
    (void)u;
    if (ev != V90M_EV_NEGOTIATION) return;
    CHECK_EQ_I(v90m_get_step(w.an, &s, sizeof s), (int)sizeof s);
    if (s.step == V90M_CONN_NONE) return;
    if (w.n > 0 && w.st[w.n - 1].step == s.step && w.st[w.n - 1].ms == s.step_ms) return;
    if (w.n < 16) { w.st[w.n].step = s.step; w.st[w.n].ms = s.step_ms; w.n++; }
}

static v90m_t *open_m(v90m_role role, unsigned mods, uint32_t options, v90m_event_fn ev)
{
    v90m_cfg c;
    v90m_t *m;
    int err;
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods; c.options = options;
    c.getbit = one; c.putbit = drop; c.on_event = ev;
    m = v90m_create(&c, &err);
    CHECK_EQ_I(err, V90M_OK);
    return m;
}

static void far_open(int far, unsigned orig_mods)
{
    w.far = far; w.marking = 0;
    if (far == FAR_V23) {
        v23_cfg c;
        memset(&c, 0, sizeof c);
        c.plan = V23_SEND_BWD; c.start = V23_START_LISTEN; c.answering = 0;
        c.amp = (int)w.far_amp; c.wait = 60 * FS; c.getbit = one; c.putbit = drop;
        v23_init(&w.v23, &c);
    } else if (far == FAR_ORIG) {
        w.orig = open_m(V90M_ROLE_ORIGINATE, orig_mods, 0, NULL);
    } else {
        v21mod_init(&w.mod, V21L_MARK, V21L_SPACE, FS, 300, (int16_t)w.far_amp);
        tonedet_init(&w.t1650, (uint32_t)(((uint64_t)V21H_MARK << 32) / FS));
        tonedet_init(&w.t1300, (uint32_t)(((uint64_t)V23H_MARK << 32) / FS));
    }
}

static int16_t far_tick(int16_t rx)
{
    int16_t out = 0;
    int done;
    switch (w.far) {
    case FAR_V23: return v23_tick(&w.v23, rx);
    case FAR_ORIG: (void)v90m_process_linear(w.orig, &rx, &out, 1); return out;
    case FAR_SILENT: return 0;
    default:
        (void)tonedet_tick(&w.t1650, rx);
        (void)tonedet_tick(&w.t1300, rx);
        if (w.t1650.blocks >= HEARD_BLOCKS || (w.far == FAR_V21_ANY && w.t1300.blocks >= HEARD_BLOCKS)) w.marking = 1;
        return w.marking ? v21mod_tick(&w.mod, 1, &done) : 0;
    }
}

typedef struct { int connected_ms, ans_ms, end; v90m_conn mod; int far_up; } outcome;

/* answerer and far end until the answerer connects or ends, or max_s;
 * connected_ms after our answer tone began, -1 none */
static outcome run(const char *what, unsigned mods, uint32_t options, int far, unsigned orig_mods, int echo256, long max_s)
{
    outcome o;
    v90m_state s;
    v90m_step st;
    int16_t an_tx = 0, far_tx = 0;
    long k;
    int i;
    memset(&w, 0, sizeof w);
    w.echo256 = echo256; w.far_amp = FAR_AMP;
    w.an = open_m(V90M_ROLE_ANSWER, mods, options | V90M_OPT_NEG_EVENTS, an_event);
    far_open(far, orig_mods);
    if (far == FAR_MARK || far == FAR_BURST) v21mod_init(&w.mod, orig_mods % 1000, V23L_SPACE, FS, 75, FAR_AMP);
    o.connected_ms = -1; o.mod = V90M_CONN_NONE; o.far_up = 0;
    for (k = 0; k < max_s * FS; k++) {
        int32_t in = far_tx + (int32_t)an_tx * w.echo256 / 256;
        int16_t rx = (int16_t)(in > 32767 ? 32767 : in < -32768 ? -32768 : in), out;
        (void)v90m_process_linear(w.an, &rx, &out, 1);
        if (far == FAR_MARK || far == FAR_BURST) {
            int done;
            far_tx = (far != FAR_BURST || k < 6 * FS + 800) && k >= (long)(orig_mods / 1000) * FS ? v21mod_tick(&w.mod, 1, &done) : 0;
        } else far_tx = far_tick(an_tx);
        an_tx = out;
        if ((k & 63) == 0) {
            v90m_get_state(w.an, &s);
            if (s.connected || s.end) break;
        }
    }
    v90m_get_state(w.an, &s);
    CHECK_EQ_I(v90m_get_step(w.an, &st, sizeof st), (int)sizeof st);
    o.ans_ms = st.ans_ms;
    o.end = (int)s.end;
    if (s.connected) { o.connected_ms = (int)(k / 8) - st.ans_ms; o.mod = s.modulation; }
    if (far == FAR_V23) o.far_up = w.v23.connected;
    if (far == FAR_ORIG) { v90m_state f; v90m_get_state(w.orig, &f); o.far_up = f.connected; }
    printf("%s: answer tone at %d ms; steps", what, o.ans_ms);
    for (i = 0; i < w.n; i++) printf(" %s@%d", v90m_conn_name(w.st[i].step), w.st[i].ms);
    printf("; %s %s at %d ms after the tone\n", s.connected ? "connected" : "no connection", v90m_conn_name(o.mod), o.connected_ms);
    v90m_destroy(w.an);
    if (far == FAR_ORIG) v90m_destroy(w.orig);
    return o;
}

static void check_steps(const step_rec *want, int n)
{
    int i;
    CHECK_EQ_I(w.n, n);
    for (i = 0; i < n && i < w.n; i++) {
        CHECK_EQ_I(w.st[i].step, want[i].step);
        CHECK_EQ_I(w.st[i].ms, want[i].ms);
    }
}

/* the ISP's mask: V.22bis's wait from 5075 ms (the 5 s tone and its 75 ms),
 * Bell 212A's tone 4 s into it, V.21 8 s into it, V.23 after V.21's 20 s;
 * with the option the trial at 8 s, V.21 3 s later */
static void v23_terminal(void)
{
    static const step_rec off[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V21, 13075 },
                                    { V90M_CONN_V23, 33075 } };
    static const step_rec on[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V23, 13075 } };
    outcome o = run("V.23 terminal, as before", ISP_MODS, 0, FAR_V23, 0, 0, 45);
    check_steps(off, 4);
    CHECK_EQ_I(o.mod, V90M_CONN_V23); CHECK(o.far_up);
    CHECK(o.connected_ms > 33075 && o.connected_ms < 34575);
    o = run("V.23 terminal, V.23 early", ISP_MODS, V90M_OPT_V23_EARLY, FAR_V23, 0, 0, 45);
    check_steps(on, 3);
    CHECK_EQ_I(o.mod, V90M_CONN_V23); CHECK(o.far_up);
    CHECK(o.connected_ms > 13075 && o.connected_ms < 14575);
    /* with our own mark's echo as loud as the terminal's */
    o = run("V.23 terminal, V.23 early, echo at 0 dB", ISP_MODS, V90M_OPT_V23_EARLY, FAR_V23, 0, 256, 45);
    check_steps(on, 3);
    CHECK_EQ_I(o.mod, V90M_CONN_V23); CHECK(o.far_up);
}

/* V.21 callers that wait for our mark: V.21 3 s later, or at once on the
 * 980 Hz of one that took our 1300 Hz for its mark */
static void v21_callers(void)
{
    static const step_rec off[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V21, 13075 } };
    static const step_rec late[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V23, 13075 },
                                     { V90M_CONN_V21, 16075 } };
    outcome o = run("V.21 caller, as before", ISP_MODS, 0, FAR_V21, 0, 0, 45);
    check_steps(off, 3);
    CHECK_EQ_I(o.mod, V90M_CONN_V21);
    CHECK(o.connected_ms > 13075 && o.connected_ms < 14075);
    o = run("V.21 caller, V.23 early", ISP_MODS, V90M_OPT_V23_EARLY, FAR_V21, 0, 0, 45);
    check_steps(late, 4);
    CHECK_EQ_I(o.mod, V90M_CONN_V21);
    CHECK(o.connected_ms > 16075 && o.connected_ms < 17075);
    /* one that takes 1300 Hz for its mark: heard in the trial */
    o = run("V.21 caller on 1300 Hz, V.23 early", ISP_MODS, V90M_OPT_V23_EARLY, FAR_V21_ANY, 0, 0, 45);
    CHECK_EQ_I(w.n, 4);
    if (w.n == 4) {
        CHECK_EQ_I(w.st[2].step, V90M_CONN_V23); CHECK_EQ_I(w.st[3].step, V90M_CONN_V21);
        CHECK(w.st[3].ms > 13075 + 300 && w.st[3].ms < 13075 + 1000);
    }
    CHECK_EQ_I(o.mod, V90M_CONN_V21);
    /* ... with our mark's echo 6 dB over its 980 Hz: not heard in the
     * trial, which goes its 3 s; V.21 then, all the same */
    o = run("V.21 caller on 1300 Hz, V.23 early, echo 6 dB over it", ISP_MODS, V90M_OPT_V23_EARLY, FAR_V21_ANY, 0, 1024, 45);
    check_steps(late, 4);
    CHECK_EQ_I(o.mod, V90M_CONN_V21);
    CHECK(o.connected_ms > 16075 && o.connected_ms < 17075);
}

/* the callers that answer before 8 s: as before, option or not */
static void early_callers(void)
{
    outcome a = run("Bell 103 caller, as before", ISP_MODS, 0, FAR_ORIG, V90M_MOD_BELL103, 0, 30);
    step_rec was[16];
    int n = w.n, i;
    outcome b;
    memcpy(was, w.st, sizeof was);
    b = run("Bell 103 caller, V.23 early", ISP_MODS, V90M_OPT_V23_EARLY, FAR_ORIG, V90M_MOD_BELL103, 0, 30);
    CHECK_EQ_I(a.mod, V90M_CONN_BELL103); CHECK_EQ_I(b.mod, V90M_CONN_BELL103);
    CHECK_EQ_I(b.connected_ms, a.connected_ms);
    CHECK_EQ_I(w.n, n);
    for (i = 0; i < n && i < w.n; i++) { CHECK_EQ_I(w.st[i].step, was[i].step); CHECK_EQ_I(w.st[i].ms, was[i].ms); }
    CHECK_EQ_I(w.st[w.n - 1].step, V90M_CONN_BELL103);
    a = run("V.22bis caller (no V.8), V.23 early", ISP_MODS, V90M_OPT_V23_EARLY | V90M_OPT_NO_V8, FAR_ORIG, V90M_MOD_V22, 0, 30);
    CHECK_EQ_I(a.mod, V90M_CONN_V22BIS);
    CHECK_EQ_I(w.n, 1);
    CHECK_EQ_I(w.st[0].step, V90M_CONN_V22BIS);
}

/* V.21 not offered: V.23 from 8 s without Bell 103, at 30 s with it;
 * half duplex and the other way round keep V.23 last */
static void other_offers(void)
{
    static const step_rec at8[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_V23, 13075 } };
    static const step_rec at30[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_V23, 35075 } };
    static const step_rec bell30[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V23, 35075 } };
    static const step_rec v21[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V21, 13075 } };
    outcome o = run("V.22bis and V.23 offered, V.23 early", V90M_MOD_V22 | V90M_MOD_V23, V90M_OPT_V23_EARLY, FAR_V23, 0, 0, 45);
    check_steps(at8, 2);
    CHECK_EQ_I(o.mod, V90M_CONN_V23); CHECK(o.connected_ms > 13075 && o.connected_ms < 14575);
    o = run("V.22bis and V.23 offered, as before", V90M_MOD_V22 | V90M_MOD_V23, 0, FAR_V23, 0, 0, 45);
    check_steps(at30, 2);
    CHECK_EQ_I(o.mod, V90M_CONN_V23);
    o = run("V.22bis, Bell and V.23 offered, V.23 early", V90M_MOD_V22 | V90M_MOD_BELL103 | V90M_MOD_BELL212A | V90M_MOD_V23,
            V90M_OPT_V23_EARLY, FAR_V23, 0, 0, 45);
    check_steps(bell30, 3);
    CHECK_EQ_I(o.mod, V90M_CONN_V23);
    o = run("half duplex, V.23 early", ISP_MODS | V90M_OPT_V23_HALF, V90M_OPT_V23_EARLY, FAR_V21, 0, 0, 30);
    check_steps(v21, 3);
    CHECK_EQ_I(o.mod, V90M_CONN_V21);
    o = run("the other way round, V.23 early", ISP_MODS | V90M_OPT_V23_CALLER_FWD, V90M_OPT_V23_EARLY, FAR_V21, 0, 0, 30);
    check_steps(v21, 3);
    CHECK_EQ_I(o.mod, V90M_CONN_V21);
}

/* nobody answers: the whole ladder to its end, with and without */
static void silent_caller(void)
{
    static const step_rec off[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V21, 13075 },
                                    { V90M_CONN_V23, 33075 } };
    static const step_rec on[] = { { V90M_CONN_V22BIS, 5075 }, { V90M_CONN_BELL212A, 9075 }, { V90M_CONN_V23, 13075 },
                                   { V90M_CONN_V21, 16075 }, { V90M_CONN_V23, 36075 } };
    outcome o = run("nobody, as before", ISP_MODS, 0, FAR_SILENT, 0, 0, 80);
    check_steps(off, 4);
    CHECK_EQ_I(o.connected_ms, -1); CHECK(o.end != 0);
    o = run("nobody, V.23 early", ISP_MODS, V90M_OPT_V23_EARLY, FAR_SILENT, 0, 0, 80);
    check_steps(on, 5);
    CHECK_EQ_I(o.connected_ms, -1); CHECK(o.end != 0);
}

/* the getter itself: NULL, sizes, before the first sample, calling, after V.8 */
static void getter(void)
{
    v90m_step s;
    v90m_t *m = open_m(V90M_ROLE_ANSWER, ISP_MODS, V90M_OPT_V23_EARLY, NULL);
    outcome o;
    CHECK_EQ_I(v90m_get_step(NULL, &s, sizeof s), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_step(m, NULL, sizeof s), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_step(m, &s, sizeof s.size - 1), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_step(m, &s, sizeof s), (int)sizeof s);
    CHECK_EQ_I((int)s.size, (int)sizeof s);
    CHECK_EQ_I(s.step, V90M_CONN_NONE); CHECK_EQ_I(s.step_ms, -1); CHECK_EQ_I(s.ans_ms, -1);
    memset(&s, 0x55, sizeof s);
    CHECK_EQ_I(v90m_get_step(m, &s, offsetof(v90m_step, step_ms)), (int)sizeof s);
    CHECK_EQ_I((int)s.size, (int)offsetof(v90m_step, step_ms));
    CHECK_EQ_I(s.step_ms, 0x55555555);
    v90m_destroy(m);
    m = open_m(V90M_ROLE_ORIGINATE, ISP_MODS, V90M_OPT_V23_EARLY, NULL);    /* calling: ignored */
    CHECK_EQ_I(v90m_get_step(m, &s, sizeof s), (int)sizeof s);
    CHECK_EQ_I(s.step, V90M_CONN_NONE); CHECK_EQ_I(s.ans_ms, -1);
    v90m_destroy(m);
    /* a V.8 caller: no steps; the answer tone's start is still told */
    o = run("V.34 caller with V.8, V.23 early", V90M_MOD_V34 | V90M_MOD_V22 | V90M_MOD_V21 | V90M_MOD_V23,
            V90M_OPT_V23_EARLY, FAR_ORIG, V90M_MOD_V34, 0, 20);
    CHECK_EQ_I(o.mod, V90M_CONN_V34);
    CHECK_EQ_I(w.n, 0);
    CHECK_EQ_I(o.ans_ms, 200);
}

int main(void)
{
    printf("V.23 early (V90M_OPT_V23_EARLY) and the steps (v90m_get_step)\n");
    getter();
    {
        unsigned mods = V90M_MOD_V23 | V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_BELL103 | V90M_MOD_BELL212A;
        outcome o = run("390 Hz in V.22", mods, V90M_OPT_V23_EARLY, FAR_MARK, 6390, 128, 8);
        CHECK_EQ_I(o.mod, V90M_CONN_V23);
        o = run("390 Hz in V.21", mods, V90M_OPT_V23_EARLY, FAR_MARK, 18390, 64, 20);
        CHECK_EQ_I(o.mod, V90M_CONN_V23);
        o = run("390 Hz before V.22", mods, V90M_OPT_V23_EARLY, FAR_MARK, 2390, 0, 8);
        CHECK_EQ_I(o.mod, V90M_CONN_V23);
        o = run("390 Hz short", mods, V90M_OPT_V23_EARLY, FAR_BURST, 6390, 0, 8);
        CHECK_EQ_I(w.n, 1); CHECK_EQ_I(o.connected_ms, -1);
        o = run("400 Hz progress tone", mods, V90M_OPT_V23_EARLY, FAR_MARK, 6400, 0, 8);
        CHECK_EQ_I(w.n, 1); CHECK_EQ_I(o.connected_ms, -1);
        o = run("450 Hz space", mods, V90M_OPT_V23_EARLY, FAR_MARK, 6450, 0, 8);
        CHECK_EQ_I(w.n, 1); CHECK_EQ_I(o.connected_ms, -1);
        o = run("390 Hz option off", mods, 0, FAR_MARK, 6390, 0, 8);
        CHECK_EQ_I(w.n, 1); CHECK_EQ_I(o.connected_ms, -1);
    }
    v23_terminal();
    v21_callers();
    silent_caller();
    early_callers();
    other_offers();
    T_REPORT("v23_early");
}
