/* The short way of V.34 in data mode (ans_v34_run, orig_v34_run) against the
 * full tick: the same call twice, the second time each sample by the short
 * way wherever ans_v34_steady or orig_v34_steady allows it. Every sample sent,
 * every bit and the state of both ends after each sample must be the same:
 * through data, retrains and renegotiations begun by either end, repeated
 * bursts of noise with the retrain limits' rates, a retrain asked for by a
 * bit callback, the watch for lost samples, cleardown and a line that goes
 * dead. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "line34.h"
#include "../modem/orig.h"
#include "../modem/answer.h"

typedef struct { uint32_t seq, sum; long tx, rx, ask_at; answer_t *a; orig_t *o; int asked; } bits_t;
typedef struct { answer_t a; orig_t o; line34_t l; bits_t ua, uo; long fast_a, fast_o; int quick; uint32_t h; } call_t;
static call_t C[2];

static int get(void *u) { bits_t *b = u; b->tx++; b->seq = b->seq * 1664525u + 1013904223u; return (int)(b->seq >> 24) & 1; }
static void put(void *u, int bit)
{
    bits_t *b = u;
    b->rx++; b->sum = (b->sum ^ (uint32_t)bit) * 16777619u;
    if (b->ask_at && b->rx == b->ask_at) b->asked = b->a ? answer_retrain(b->a) : orig_retrain(b->o);
}

static int16_t a_tick(void *u, int16_t rx)
{
    call_t *c = u;
    int16_t tx;
    if (!c->quick || !ans_v34_steady(&c->a)) return answer_tick(&c->a, rx);
    c->fast_a++;
    (void)ans_v34_run(&c->a, rx, &tx);
    return tx;
}
static int16_t o_tick(void *u, int16_t rx)
{
    call_t *c = u;
    int16_t tx;
    if (!c->quick || !orig_v34_steady(&c->o)) return orig_tick(&c->o, rx);
    c->fast_o++;
    (void)orig_v34_run(&c->o, rx, &tx);
    return tx;
}

static void start(const line34_cfg *lc, unsigned modes, unsigned opts, int slip)
{
    int k;
    for (k = 0; k < 2; k++) {
        call_t *c = &C[k];
        answer_cfg ac; orig_cfg oc;
        memset(c, 0, sizeof *c);
        c->quick = k;
        c->ua.seq = 1; c->uo.seq = 2; c->ua.a = &c->a; c->uo.o = &c->o;
        memset(&ac, 0, sizeof ac); memset(&oc, 0, sizeof oc);
        ac.level = 3000; ac.modes = modes; ac.getbit = get; ac.putbit = put; ac.user = &c->ua;
        if (slip) ac.v8_opts = ANS_V8_OPT_UP_SLIP;
        oc.level = 3000; oc.modes = modes; oc.getbit = get; oc.putbit = put; oc.user = &c->uo; oc.opts = opts;
        answer_init(&c->a, &ac);
        answer_v90_line(&c->a, lc->io_delay, 0, 0);
        orig_init(&c->o, &oc);
        line34_init(&c->l, lc);
    }
}

static int same(void)
{
    const answer_t *a = &C[0].a, *b = &C[1].a;
    const orig_t *o = &C[0].o, *p = &C[1].o;
    return a->phase == b->phase && a->t == b->t && a->t_phase == b->t_phase
           && a->connected == b->connected && a->retraining == b->retraining && a->bitrate == b->bitrate
           && a->rx_bitrate == b->rx_bitrate && a->retrains == b->retrains && a->rt_recent == b->rt_recent
           && (a->phase != ANS_V34 || (a->v34.state == b->v34.state && a->v34.dx.state == b->v34.dx.state && a->v34.dx.t == b->v34.dx.t))
           && memcmp(&a->loop, &b->loop, sizeof a->loop) == 0 && memcmp(&a->ev, &b->ev, sizeof a->ev) == 0
           && answer_end(a) == answer_end(b)
           && o->phase == p->phase && o->t == p->t && (o->phase != ORIG_V34 || o->e.v34.state == p->e.v34.state) && o->end == p->end
           && o->connected == p->connected && o->bitrate == p->bitrate && o->rx_bitrate == p->rx_bitrate
           && o->rt_seen == p->rt_seen && memcmp(&o->loop, &p->loop, sizeof o->loop) == 0
           && memcmp(&o->ev, &p->ev, sizeof o->ev) == 0;
}

/* n samples of both calls; 0 at the first sample after which they differ */
static int run(long n)
{
    long i;
    int k;
    for (i = 0; i < n; i++) {
        int32_t y[2];
        for (k = 0; k < 2; k++) y[k] = line34_step(&C[k].l, a_tick, &C[k], o_tick, &C[k]);
        if (y[0] != y[1] || C[0].l.c_last != C[1].l.c_last || !same()) return 0;
        if (C[0].ua.sum != C[1].ua.sum || C[0].uo.sum != C[1].uo.sum || C[0].ua.tx != C[1].ua.tx || C[0].uo.tx != C[1].uo.tx) return 0;
    }
    return 1;
}

static int moving(void) { return C[0].o.connected && orig_moving(&C[0].o) && C[0].a.connected && answer_moving(&C[0].a); }

/* up to s seconds until both ends carry data */
static int data(int s)
{
    int i;
    for (i = 0; i < s * 100 && !moving(); i++) if (!run(80)) { CHECK(0); return 0; }
    CHECK(moving());
    return moving();
}

static void report(const char *what)
{
    printf("  %-28s A %d/%d bit/s, retrains %d; %ld bits up, %ld down; short way %s at the answerer, %s at the caller\n", what,
           C[0].a.bitrate, C[0].a.rx_bitrate, C[0].a.retrains, C[0].ua.rx, C[0].uo.rx,
           C[1].fast_a > 8000 ? "taken" : "NOT TAKEN", C[1].fast_o > 8000 ? "taken" : "not taken");
    CHECK(C[1].fast_a > 8000);
}
static const double LOOP_LONG[3] = { 0.25, 0.6, 0.25 };     /* -5 dB at 1.9 kHz, -13 dB at 3 kHz */
static void noise(double rms) { int k; for (k = 0; k < 2; k++) C[k].l.c.noise = rms; }

int main(void)
{
    line34_cfg lc;
    int k, i;

    memset(&lc, 0, sizeof lc);
    lc.d_ca = lc.d_ac = 160; lc.gain = 0.5; lc.echo_a = lc.echo_c = 0.3; lc.noise = 4.7;

    for (i = 0; i < 2; i++) {       /* without and with the watch for lost samples */
        start(&lc, V8_MOD_V34, i ? ORIG_OPT_UP_SLIP : 0, i);
        CHECK(data(20)); CHECK(run(3 * 8000)); report(i ? "data, slip watch" : "data");
        for (k = 0; k < 2; k++) CHECK(answer_renegotiate(&C[k].a) >= 0);
        CHECK(run(800)); CHECK(data(10)); CHECK(run(8000)); report("answerer's renegotiation");
        for (k = 0; k < 2; k++) CHECK(orig_renegotiate(&C[k].o, 0) >= 0);
        CHECK(run(800)); CHECK(data(10)); CHECK(run(8000)); report("caller's renegotiation");
        for (k = 0; k < 2; k++) CHECK(answer_retrain(&C[k].a) >= 0);
        CHECK(run(800)); CHECK(!moving()); CHECK(data(20)); CHECK(run(8000)); report("answerer's retrain");
        for (k = 0; k < 2; k++) CHECK(orig_retrain(&C[k].o) >= 0);
        CHECK(run(800)); CHECK(!moving()); CHECK(data(20)); CHECK(run(8000)); report("caller's retrain");
        for (k = 0; k < 2; k++) C[k].ua.ask_at = C[k].ua.rx + 5003;
        CHECK(run(8000)); CHECK(data(20)); CHECK(run(8000)); report("retrain from putbit");
        for (k = 0; k < 2; k++) CHECK(i ? orig_cleardown(&C[k].o) >= 0 : answer_cleardown(&C[k].a) >= 0);
        CHECK(run(3 * 8000)); CHECK(!moving());
        CHECK(C[0].a.phase == ANS_FAILED && C[0].o.phase == ORIG_FAILED);
    }

    /* half a second of noise again and again: the rates go down, then,
     * more than a minute of data later, up */
    lc.law = 1;
    start(&lc, V8_MOD_V34, 0, 0);
    CHECK(data(20));
    for (i = 0; i < 4; i++) { noise(900); CHECK(run(4000)); noise(15); CHECK(run(4000)); (void)data(30); CHECK(run(8000)); }
    report("noise");
    CHECK(run(150L * 8000)); report("... and minutes without");
    for (k = 0; k < 2; k++) C[k].l.c.gain = 0;
    CHECK(run(40L * 8000)); CHECK(!moving());

    /* V.34 after V.90's Phase 2, on a loop too long for V.90 */
    lc.law = 1; lc.noise = 40; lc.loop = LOOP_LONG; lc.nloop = 3;
    start(&lc, V8_MOD_V34 | ANS_MODE_V90, 0, 0);
    CHECK(data(40)); CHECK_EQ_I(C[0].a.v34.from_v90, 1);
    CHECK(run(70L * 8000)); report("after V.90's Phase 2");
    for (k = 0; k < 2; k++) CHECK(answer_retrain(&C[k].a) >= 0);
    CHECK(run(800)); CHECK(!moving()); CHECK(data(40)); CHECK(run(8000)); report("... and its retrain");
    T_REPORT("test_v34_run");
}
