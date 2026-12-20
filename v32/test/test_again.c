/* A retrain that does not go through the first time, either mode, over
 * sim/v32line: the far modem asks for it again in the middle of it (7.1,
 * 7.2: its AA or AC, as in data mode), a step of it meets its limit (a piece
 * of the signal cut out), or the E is damaged. Each goes into another
 * retrain; the modem gives up, as before, after three of its own in a row.
 * A first start-up is left as it was, and no round trip of a clean call is
 * taken for such a request. */
#include <string.h>
#include "test.h"
#include "v32_priv.h"
#include "v32line.h"

static v32_t C, A;                 /* caller, answerer */
static v32line_t L;
static int16_t c_rx;
static long now, cut_from, cut_to; /* the caller's signal off in [cut_from, cut_to) */
static int  a_cut;                 /* ... the answerer's instead */
static uint32_t lf;
static long na, nc;                /* the longest far tone measured in training (half symbols), where it counts */

static int  gb(void *u) { (void)u; lf = lf * 1103515245u + 12345u; return (int)((lf >> 16) & 1); }
static void pb(void *u, int b) { (void)u; (void)b; }
static int  off(void) { return now >= cut_from && now < cut_to; }

static double peer(void *u, double rx)
{
    long q = lrint(rx);
    int16_t y = v32_tick(&A, (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q));
    (void)u;
    return a_cut && off() ? 0 : y;
}

static void run1(void)
{
    int16_t y = v32_tick(&C, c_rx);
    c_rx = v32line_tick(&L, !a_cut && off() ? 0 : y, peer, NULL);
    now++;
    if (A.state >= V32S_SILENCE && A.state <= V32S_B1 && A.rx.pure_run > na) na = A.rx.pure_run;
    if (C.state > V32S_C_LISTEN && C.state <= V32S_C_B1 && C.rx.ac_pure > nc) nc = C.rx.ac_pure;
}

static int both(void)
{
    return C.state == V32S_DATA && A.state == V32S_DATA && C.connected && A.connected && !C.retraining && !A.retraining;
}
static int over(void) { return C.state == V32S_FAILED || A.state == V32S_FAILED; }

static double edge;                /* begin(): the high-pass corner of both ways, Hz (0: none) */
static void begin(int delay, unsigned rates)
{
    v32line_cfg lc;
    v32_cfg c;
    memset(&lc, 0, sizeof lc); memset(&c, 0, sizeof c);
    lc.mulaw = 1; lc.loss_db = 6; lc.delay = delay; lc.seed = 1;
    lc.near_db = 12; lc.far_db = 15; lc.c_near_db = 12; lc.c_far_db = 15;
    lc.noise_a_dbm0 = lc.noise_c_dbm0 = -60;
    c.level = 3000; c.rates = rates; c.getbit = gb; c.putbit = pb;
    lf = 1; now = 0; cut_from = cut_to = -1; a_cut = 0; c_rx = 0; na = nc = 0;
    v32_init_call(&C, &c); v32_init(&A, &c);
    lc.edge_hp_hz = edge; lc.edge_both = 1;
    v32line_init(&L, &lc);
}

/* both ends a second into data mode (the last line's kept, to start the next
 * case on the same line from there) */
static int start(int delay, unsigned rates)
{
    static v32_t kC, kA; static v32line_t kL;
    static int16_t k_rx; static long k_now; static uint32_t k_lf;
    static int k_delay = -1; static unsigned k_rates; static double k_edge;
    long t0;
    if (delay == k_delay && rates == k_rates && !(edge < k_edge) && !(edge > k_edge)) {
        C = kC; A = kA; L = kL; c_rx = k_rx; now = k_now; lf = k_lf;
        cut_from = cut_to = -1; a_cut = 0;
        return 1;
    }
    begin(delay, rates);
    while (now < 8000L * 40 && !both() && !over()) run1();
    if (!both()) return 0;
    for (t0 = now; now - t0 < 8000; ) run1();
    kC = C; kA = A; kL = L; k_rx = c_rx; k_now = now; k_lf = lf;
    k_delay = delay; k_rates = rates; k_edge = edge;
    return 1;
}

/* one end begins a retrain in data mode and, the other in state st for
 * `at` ms, begins it again */
static void again(int delay, unsigned rates, int by_answerer, int st, int at)
{
    v32_t *who = by_answerer ? &A : &C, *other = by_answerer ? &C : &A;
    long t0, t1 = -1;
    CHECK(start(delay, rates));
    CHECK_EQ_I(v32_retrain(who), 0);
    for (t0 = now; now - t0 < 8000L * 90; ) {
        run1();
        if (t1 < 0 && (int)other->state == st && other->retraining && other->t_state >= MS(at)) { t1 = now; v32_restart(who, V32_WHY_OURS); }
        if (t1 >= 0 && (over() || (both() && now - t1 > 800))) break;
    }
    printf("  round trip %4d ms, %s again, the other in state %2d: %s %5.2f s later; %d bit/s, retrains C %d A %d\n", delay / 4,
           by_answerer ? "AC" : "AA", st, t1 < 0 ? "NOT REACHED" : both() ? "data" : "LOST", (now - t1) / 8000.0, C.bitrate, C.retrains, A.retrains);
    CHECK(both());
    CHECK(C.bitrate >= 9600); CHECK_EQ_I(A.bitrate, C.bitrate);
    CHECK_EQ_I(A.rt_again, 0); CHECK_EQ_I(C.rt_again, 0);
}

/* the caller begins a retrain; one end's signal is off for `ms`, from `at`
 * ms after the answerer is in state st */
static void cut(int ans, int st, int at, int ms)
{
    long t0;
    int seen = 0;
    CHECK(start(160, V32_RALL));
    CHECK_EQ_I(v32_retrain(&C), 0);
    a_cut = ans;
    for (t0 = now; now - t0 < 8000L * 90; ) {
        run1();
        if (!seen && (int)A.state == st && A.retraining) { seen = 1; cut_from = now + at * 8L; cut_to = cut_from + ms * 8L; }
        if (over() || (seen && both())) break;
    }
    printf("  the %s's signal off %5d ms, %2d ms into the answerer's state %2d: %s after %5.2f s; retrains C %d A %d, errors C %d A %d\n",
           ans ? "answerer" : "caller", ms, at, st, both() ? "data" : "LOST", (now - t0) / 8000.0, C.retrains, A.retrains, C.error, A.error);
    CHECK(seen);
    CHECK(both());
}

/* a damaged E (no rate in it) heard in R3 */
static void bad_e(uint16_t w)
{
    long t0;
    int done = 0;
    CHECK(start(160, V32_RALL));
    CHECK_EQ_I(v32_retrain(&C), 0);
    for (t0 = now; now - t0 < 8000L * 60; ) {
        run1();
        if (!done && A.state == V32S_R3 && A.retraining && A.rx.mode == V32_RX_DD4) { done = 1; A.rx.e_word = w; }
        if (over() || (done && both())) break;
    }
    printf("  E %04x: %s after %.2f s, error %d\n", w, both() ? "data" : "ended", (now - t0) / 8000.0, A.error);
    CHECK(done);
    CHECK(both());
}

/* the far modem gone in a retrain: how long until we give up; and a first
 * start-up's limit, as it always was */
static void gone(int call, int first)
{
    v32_t *m = call ? &C : &A;
    long t0;
    if (first) begin(160, V32_RALL);
    else {
        CHECK(start(160, V32_RALL));
        CHECK_EQ_I(v32_retrain(m), 0);
    }
    while (now < 8000L * 60 && m->state != (call ? V32S_C_LISTEN : V32S_R1)) run1();
    a_cut = call; cut_from = now; cut_to = now + 8000L * 300;
    for (t0 = now; now - t0 < 8000L * 200 && m->state != V32S_FAILED; ) run1();
    printf("  the far modem gone in %s's %s: given up after %.2f s, retrains %d, error %d\n", call ? "the caller" : "the answerer",
           first ? "first start-up" : "retrain", (now - t0) / 8000.0, m->retrains, m->error);
    CHECK_EQ_I(m->state, V32S_FAILED);
    if (first) { CHECK_EQ_I(m->retrains, 0); CHECK(now - t0 < 8000L * 11); CHECK_EQ_I(m->error, V32_ERR_TRAIN); }
    else { CHECK(m->retrains <= 4); CHECK(now - t0 < 8000L * 45); }
}

/* the caller is there, but its S never gets through: three more retrains of
 * ours, then the end */
static void never(void)
{
    long t0;
    CHECK(start(160, V32_RALL));
    CHECK_EQ_I(v32_retrain(&A), 0);
    for (t0 = now; now - t0 < 8000L * 120 && A.state != V32S_FAILED; ) {
        run1();
        if (A.state == V32S_WAIT || A.state == V32S_RXTRAIN) { cut_from = now; cut_to = now + 2; }
    }
    printf("  the caller's S never heard: given up after %.2f s, retrains %d, error %d\n", (now - t0) / 8000.0, A.retrains, A.error);
    CHECK_EQ_I(A.state, V32S_FAILED); CHECK_EQ_I(A.error, V32_ERR_TRAIN); CHECK_EQ_I(A.retrains, 1 + 3);
}

/* a retrain with nothing wrong, on a line with `hz` as its lower edge */
static void plain(int delay, double hz)
{
    long t0;
    edge = hz;
    CHECK(start(delay, V32_RALL));
    na = nc = 0;
    CHECK_EQ_I(v32_retrain(&C), 0);
    for (t0 = now; now - t0 < 8000L * 60 && !over() && !(now - t0 > 800 && both()); ) run1();
    printf("  round trip %3d ms, edge %3.0f Hz: %s %5.2f s later; retrains C %d A %d; far tone: answerer %ld, caller %ld\n", delay / 4, hz,
           both() ? "data" : "LOST", (now - t0) / 8000.0, C.retrains, A.retrains, na, nc);
    CHECK(both());
    CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(C.retrains, 1);
    CHECK(na < 136); CHECK(nc < 136);
    edge = 0;
}

int main(void)
{
#ifdef TEST_SHORT
#define SOME(i) ((i) % 3 == 2)              /* (under qemu: a few of the steps, one round trip) */
    enum { D0 = 1, D1 = 2 };
#else
#define SOME(i) ((void)(i), 1)
    enum { D0 = 0, D1 = 4 };
#endif
    static const int rtt[] = { 0, 200, 400, 800 };
    static const int as[] = { V32S_AC2, V32S_TRN1, V32S_R1, V32S_WAIT, V32S_RXTRAIN, V32S_S2, V32S_TRN2, V32S_R3 };
    static const int cs[] = { V32S_C_LISTEN, V32S_C_SNT, V32S_C_S, V32S_C_TRN, V32S_C_R2 };
    unsigned i, d;
    printf("the retrain asked for again in the middle of it\n");
    for (d = D0; d < D1; d++) {
        for (i = 0; i < sizeof as / sizeof *as; i++) if (SOME(i)) again(rtt[d] * 4, V32_RALL, 0, as[i], rtt[d] ? 50 : 5);
        for (i = 0; i < sizeof cs / sizeof *cs; i++) if (SOME(i)) again(rtt[d] * 4, V32_RALL, 1, cs[i], rtt[d] ? 50 : 5);
    }
    printf("V.32terbo\n");
    again(160, V32_RALL | V32_RTERBO, 0, V32S_R1, 50);
    again(160, V32_RALL | V32_RTERBO, 0, V32S_RXTRAIN, 50);
    again(160, V32_RALL | V32_RTERBO, 1, V32S_C_LISTEN, 50);
    again(160, V32_RALL | V32_RTERBO, 1, V32S_C_R2, 50);
    printf("a step that fails\n");
    cut(0, V32S_R1, 0, 400);
    cut(0, V32S_WAIT, 0, 200);
    cut(0, V32S_WAIT, 40, 60);
    cut(0, V32S_WAIT, 40, 400);
    cut(0, V32S_R3, 0, 60);
    cut(1, V32S_S1, 0, 400);
    cut(1, V32S_S2, 0, 400);
    cut(1, V32S_R3, 0, 200);
    printf("the E\n");
    bad_e((uint16_t)(v32_rate_word(0) | V32_RW_E));
    printf("giving up\n");
    gone(0, 0); gone(1, 0); gone(0, 1); gone(1, 1);
    never();
    printf("nothing wrong: one retrain; the longest far tone in it (a request is over 272 half symbols)\n");
    for (d = D0; d < D1; d++) plain(rtt[d] * 4, 0);
    plain(160, 800); plain(1600, 800);          /* the caller's S, NT and 256 T of it, nearly all at 1800 Hz */
    T_REPORT("test_again");
}
