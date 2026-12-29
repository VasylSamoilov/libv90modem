/* The click renegotiation (0.9.0, #29; v90a_cfg.click_reneg, the API's
 * V90M_OPT_CLICK_RENEG) over test/v90link.h's line as test_v92a has it:
 * 2 km, +30 ppm, echo -10 dB, the digital modem restarted on a retrain as
 * answer.c restarts it. One impulse added to one of our A/D samples in data
 * mode loses the calling receiver for good: the line's low frequency tail
 * sits in its decision feedback, and the few wrong decisions the click makes
 * keep making more (T21.9, docs/limits.md). Off, the receiver's watch
 * retrains (12 dB over the design for 250 ms). On, it renegotiates at the
 * same rates and the receiver hunts the digital modem's Rd to fill its
 * feedback with it (v90arx_hunt):
 *
 *   1. V.90, a click of 200: back by the renegotiation, the rate as it was,
 *      no retrain, the data right after; the same click with it off:
 *      the retrain, as before.
 *   2. V.92, a click of 50 (PCM upstream): the same.
 *   3. A second click within 5 s of the renegotiation: the retrain.
 *   4. A hunt that cannot find Rd (put on the wrong frame phase): the
 *      retrain 500 ms into the renegotiation.
 *   5. Hunts through a call's plain data find nothing; ended, the
 *      call goes on with no bit wrong.
 *   6. Lost again in the renegotiation, after the hunt: the retrain 250 ms
 *      on (not the renegotiation's own limit). */
#include <stdio.h>
#include <inttypes.h>
#include "test.h"
#include "v90link.h"
#include "../modem/clock.h"
#include "../modem/supnote.h"

#define MS(x) ((int64_t)(x) * 8)

static vl_t L;

static vl_cfg base(int v92, int seed)
{
    vl_cfg c;
    memset(&c, 0, sizeof c);
    c.loop_km = 2; c.noise_dbm0 = -75; c.ppm = 30; c.phase = 0.3; c.echo_db = -10;
    c.up_loss_db = 6; c.up_noise_dbm0 = -70; c.seed = seed;
    if (v92) { c.up_line = 1; c.v92 = 1; c.caller_v92 = 1; }
    c.d_retrain = 1;
    return c;
}

static int32_t ms(int64_t t) { return (int32_t)(t / 8); }

/* the supervisor's decisions as they are taken (v90a_t.note: the last one) */
static uint8_t seen_seq;
static int n_dec, dec_rule[8], dec_act[8];
static void watch_notes(const vl_t *l)
{
    if (l->va.note.seq == seen_seq) return;
    seen_seq = l->va.note.seq;
    if (n_dec < 8) { dec_rule[n_dec] = l->va.note.rule; dec_act[n_dec] = l->va.note.action; }
    n_dec++;
}

static void tick(vl_t *l) { vl_tick(l); watch_notes(l); }

static int start(vl_t *l, int v92, int seed, int on)
{
    vl_cfg c = base(v92, seed);
    int64_t e;
    vl_init(l, &c);
    l->va.cfg.click_reneg = on;
    seen_seq = l->va.note.seq; n_dec = 0;
    while (l->k < MS(40000) && l->va.state != V90A_DATA && l->va.state != V90A_ENDED) tick(l);
    e = l->k + MS(1000);
    while (l->k < e && l->va.state != V90A_ENDED) tick(l);
    return l->va.state == V90A_DATA;
}

typedef struct {
    int64_t left, back;             /* samples from the click: data mode left, back (-1 never) */
    int rate0, rate1;               /* the downstream before and after */
    int64_t bits, fails;            /* 2 s from 500 ms after data was back */
} click_res;

/* a click of amp at now + 10 ms; run until 2.5 s after data mode is back,
 * or t_max after the click */
static click_res click(vl_t *l, int amp, int64_t t_max)
{
    click_res r;
    int64_t t0 = l->k + MS(10), d0 = 0, f0 = 0;
    r.left = r.back = -1; r.rate0 = v90a_rx_rate(&l->va); r.bits = r.fails = 0;
    l->cfg.imp_ms = (int)(t0 / 8); l->cfg.imp_amp = amp;
    while (l->k < t0 + t_max && l->va.state != V90A_ENDED) {
        tick(l);
        if (l->k > t0 && r.left < 0 && l->va.state != V90A_DATA) r.left = l->k - t0;
        if (r.left >= 0 && r.back < 0 && l->va.state == V90A_DATA) r.back = l->k - t0;
        if (r.back >= 0 && l->k == t0 + r.back + MS(500)) { d0 = l->down.got; f0 = l->down.fails + l->up.fails; }
        if (r.back >= 0 && l->k >= t0 + r.back + MS(2500)) break;
    }
    r.rate1 = v90a_rx_rate(&l->va);
    if (r.back >= 0) { r.bits = l->down.got - d0; r.fails = l->down.fails + l->up.fails - f0; }
    return r;
}

static void print_res(const char *what, const vl_t *l, const click_res *r)
{
    int i;
    printf("  %s: left data %d ms after the click, back %d ms, %d -> %d bit/s; retrains %d (digital %d),"
           " renegotiations %d; 2 s from 500 ms on: %" PRId64 " bits, %" PRId64 " wrong; decisions",
           what, r->left < 0 ? -1 : ms(r->left), r->back < 0 ? -1 : ms(r->back), r->rate0, r->rate1,
           l->va.retrains, l->d_retrains, l->va.renegs, r->bits, r->fails);
    for (i = 0; i < n_dec && i < 8; i++) printf(" %d/%d", dec_rule[i], dec_act[i]);
    printf("\n");
}

/* back by the renegotiation: no retrain either end, the rate as it was,
 * the data right */
static void check_reneg(const vl_t *l, const click_res *r, int64_t within)
{
    CHECK(r->left >= 0);
    CHECK(r->back >= 0 && r->back < within);
    CHECK_EQ_I(l->va.state, V90A_DATA);
    CHECK_EQ_I(l->va.retrains, 0);
    CHECK_EQ_I(l->d_retrains, 0);
    CHECK_EQ_I(l->va.renegs, 1);
    CHECK_EQ_I(r->rate1, r->rate0);
    CHECK(r->bits > 2 * 40000);
    CHECK_EQ_I(r->fails, 0);
    CHECK_EQ_I(n_dec, 1);
    CHECK_EQ_I(dec_rule[0], SUPR_V90A_COLLAPSE);
    CHECK_EQ_I(dec_act[0], SUPA_RENEG_SAME);
}

int main(void)
{
    vl_t *l = &L;
    click_res r;

    printf("1. V.90, a click of 200 units on one A/D sample in data mode\n");
    CHECK(start(l, 0, 1, 1));
    r = click(l, 200, MS(20000));
    print_res("on", l, &r);
    check_reneg(l, &r, MS(2000));
    CHECK_EQ_I(l->va.rx.hunt_got != 0, 1);
    CHECK(start(l, 0, 1, 0));
    r = click(l, 200, MS(20000));
    print_res("off", l, &r);
    CHECK(r.back >= MS(5000));
    CHECK_EQ_I(l->va.retrains, 1);
    CHECK_EQ_I(l->va.renegs, 0);
    CHECK_EQ_I(n_dec >= 1 && dec_rule[0] == SUPR_V90A_COLLAPSE && dec_act[0] == SUPA_RETRAIN, 1);
    CHECK_EQ_I(r.fails, 0);

    printf("2. V.92 (PCM upstream), a click of 50\n");
    CHECK(start(l, 1, 1, 1));
    CHECK_EQ_I(l->va.pcm, 1);
    r = click(l, 50, MS(20000));
    print_res("on", l, &r);
    check_reneg(l, &r, MS(6000));
    CHECK_EQ_I(l->va.pcm, 1);
    CHECK(l->up.got > 0);

    /* the renegotiation was for the line: a collapse within 5 s of it
     * (AUTO_GRACE) is not taken for another click */
    printf("3. V.90, a second click 2.5 s after the first one's renegotiation\n");
    CHECK(start(l, 0, 2, 1));
    r = click(l, 200, MS(20000));
    check_reneg(l, &r, MS(2000));
    r = click(l, 200, MS(20000));
    print_res("second", l, &r);
    CHECK(r.back >= 0);
    CHECK_EQ_I(l->va.state, V90A_DATA);
    CHECK_EQ_I(l->va.retrains, 1);
    CHECK_EQ_I(l->va.renegs, 1);
    CHECK_EQ_I(n_dec, 2);
    CHECK_EQ_I(dec_rule[1] == SUPR_V90A_COLLAPSE && dec_act[1] == SUPA_RETRAIN, 1);
    CHECK_EQ_I(r.fails, 0);

    /* the hunt on a frame phase one symbol off: neither polarity fits */
    printf("4. V.90, a hunt that finds no Rd\n");
    CHECK(start(l, 0, 3, 1));
    {
        int64_t t0 = l->k + MS(10), at = -1, rt = -1;
        l->cfg.imp_ms = (int)(t0 / 8); l->cfg.imp_amp = 200;
        while (l->k < t0 + MS(3000) && l->va.state != V90A_ENDED && rt < 0) {
            tick(l);
            if (at < 0 && l->va.state == V90A_RENEG) { at = l->k; l->va.rx_hunt.f0 = (int16_t)((l->va.rx_hunt.f0 + 1) % 6); }
            if (at >= 0 && l->va.state == V90A_RETRAIN) rt = l->k;
        }
        printf("  renegotiation %d ms after the click, the retrain %d ms into it; hunt found %d; decisions",
               at < 0 ? -1 : ms(at - t0), rt < 0 || at < 0 ? -1 : ms(rt - at), l->va.rx.hunt_got);
        { int i; for (i = 0; i < n_dec && i < 8; i++) printf(" %d/%d", dec_rule[i], dec_act[i]); }
        printf("\n");
        CHECK(at >= 0 && rt >= 0);
        CHECK(rt - at > MS(500) && rt - at < MS(520));
        CHECK_EQ_I(n_dec, 2);
        CHECK_EQ_I(dec_act[0], SUPA_RENEG_SAME);
        CHECK_EQ_I(dec_rule[1] == SUPR_V90A_COLLAPSE && dec_act[1] == SUPA_RETRAIN, 1);
        r = click(l, 0, MS(20000));     /* (no click: the retrain run to data and 2.5 s on) */
        CHECK_EQ_I(l->va.state, V90A_DATA);
        CHECK_EQ_I(r.fails, 0);
    }

    /* data is no Rd: hunts through it never fit. Each as long as one can
     * run (T_HUNT_MS: then the retrain), four of them 1 s apart, the call
     * going on between */
    printf("5. V.92, four hunts of 500 ms through plain data\n");
    CHECK(start(l, 1, 4, 1));
    {
        int64_t e, d0, f0;
        int i, found = 0;
        for (i = 0; i < 4; i++) {
            v90arx_hunt(&l->va.rx, 1, (int)(l->va.m_b1d % 6), &l->va.rx_hunt);
            e = l->k + MS(500);
            while (l->k < e && l->va.state != V90A_ENDED && !l->va.rx.hunt_got) tick(l);
            found += l->va.rx.hunt_got != 0;
            CHECK_EQ_I(l->va.rx.hunt_on, 1);
            v90arx_hunt(&l->va.rx, 0, 0, NULL);
            CHECK_EQ_I(l->va.rx.hold, 0);
            e = l->k + MS(1000); while (l->k < e && l->va.state != V90A_ENDED) tick(l);
        }
        d0 = l->down.got; f0 = l->down.fails + l->up.fails;
        e = l->k + MS(2000); while (l->k < e && l->va.state != V90A_ENDED) tick(l);
        printf("  hunts that found Rd: %d of 4; then 2 s: %" PRId64 " bits, %" PRId64 " wrong, state %d, retrains %d\n",
               found, l->down.got - d0, l->down.fails + l->up.fails - f0, l->va.state, l->va.retrains);
        CHECK_EQ_I(found, 0);
        CHECK_EQ_I(l->va.state, V90A_DATA);
        CHECK_EQ_I(l->va.retrains, 0);
        CHECK(l->down.got - d0 > 2 * 40000);
        CHECK_EQ_I(l->down.fails + l->up.fails - f0, 0);
    }


    /* lost again in the renegotiation, from TRN2d on: the collapse rule as
     * in data mode (12 dB over the design for 250 ms), the retrain then,
     * not the renegotiation's own limit (6 s; V.92 12 s) */
    printf("6. V.90, a second click 100 ms after the hunt found Rd\n");
    CHECK(start(l, 0, 1, 1));
    {
        int64_t t0 = l->k + MS(10), lk = -1, c2 = -1, rt = -1;
        l->cfg.imp_ms = (int)(t0 / 8); l->cfg.imp_amp = 200;
        while (l->k < t0 + MS(3000) && l->va.state != V90A_ENDED && rt < 0) {
            tick(l);
            if (lk < 0 && l->va.rx.hunt_got) lk = l->k;
            if (lk >= 0 && c2 < 0 && l->k >= lk + MS(100)) { c2 = l->k + 8; l->cfg.imp_ms = (int)(c2 / 8); l->cfg.imp_amp = 20000; }
            if (c2 >= 0 && l->va.state == V90A_RETRAIN) rt = l->k;
        }
        printf("  hunt found Rd %d ms after the click, the second click %d ms, the retrain %d ms after it (state then %d); decisions",
               lk < 0 ? -1 : ms(lk - t0), c2 < 0 ? -1 : ms(c2 - t0), rt < 0 || c2 < 0 ? -1 : ms(rt - c2), l->va.state);
        { int i; for (i = 0; i < n_dec && i < 8; i++) printf(" %d/%d", dec_rule[i], dec_act[i]); }
        printf("\n");
        CHECK(lk >= 0 && c2 >= 0 && rt >= 0);
        CHECK(rt - c2 > MS(250) && rt - c2 < MS(400));
        CHECK_EQ_I(n_dec, 2);
        CHECK_EQ_I(dec_act[0], SUPA_RENEG_SAME);
        CHECK_EQ_I(dec_rule[1] == SUPR_V90A_COLLAPSE && dec_act[1] == SUPA_RETRAIN, 1);
        r = click(l, 0, MS(20000));
        CHECK_EQ_I(l->va.state, V90A_DATA);
        CHECK_EQ_I(r.fails, 0);
    }

    T_REPORT("click_reneg");
}
