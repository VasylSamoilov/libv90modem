/* The supervisor's rules for HST (modem/suphst.c, #51) driven directly,
 * holding the back channel, with the forward receiver's state and error
 * scripted (the engine's mechanics are test_hstcall's and
 * test_answer_hst's, which reach them through a call):
 *
 *   level, cap     6 dB under (half), or the configured level; 9600 or 14400
 *   up             10 s of a good receiver (under the next rate's
 *                  hst_good_mse) asks 0x3R a rate up, at the 10 s mark,
 *                  why ours; 89 % good does not; the next agreed rate,
 *                  passing over one not agreed; none over max_up
 *   up_hold        no upshift within 10 s of a downshift
 *   frame_errs     15 frame errors within 10 s ask 0x2R a rate lower, why
 *                  the errors; 14 and then one more 10 s on do not; at the
 *                  lowest agreed rate nothing
 *   unlock         the receiver unlocked: a retrain at the rate in force
 *                  three times, the fourth within 30 s a rate lower, at the
 *                  lowest the end; on probation (hold_t) a failed retrain
 *   failed         a retrain failed: again twice, the third within 10 s a
 *                  rate lower, at the lowest the end; the window lapses
 *                  after 10 s of the clock and the count starts again
 *   role           a switch of role clears probation and the windows
 *   ceiling        (V90M_OPT_HST_ADAPT) holding forward: 30 s and 50 LTs
 *                  sent with under 2 % of them resends lift it to 14400,
 *                  2.2 % does not, fewer wait; a change begins the window
 *                  again; above 9600, 10 s and 20 sent at 10 % or more
 *                  put it back, 8.3 % does not; no lift for the hold,
 *                  which doubles to 16 min and halves on a good window
 *                  above
 *   level          (V90M_OPT_HST_ADAPT) from 6 dB under, a
 *                  bad window (2 % or more resends of 20 s and 20 sent)
 *                  steps 3 dB, back when worse than before the step, the
 *                  other way at 3 or 9 dB; a clean one keeps it; a step
 *                  that did not help doubles the next window to 320 s,
 *                  a clean one puts it back at 20 s */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "suphst.h"
#include "callev.h"

#define MS(ms) ((int32_t)(ms) * 8)
#define ALL_RATES 0x7Cu                   /* codes 2..6: 4800 .. 14400 */

static hst_t h;

/* holding back at code, the agreed rates and max_up as given, the rules
 * afresh, the receiver in data with error mse */
static void begin(const char *name, int code, unsigned rates, int cap_up, int32_t mse)
{
    if (*name) printf("%s\n", name);
    memset(&h, 0, sizeof h);
    h.code = code;
    h.link.agreed_rates = (uint8_t)rates;
    h.link.cap_up_code = (uint8_t)cap_up;
    h.frx.state = HST_FRX_DATA;
    h.frx.mlock = mse * 256;
    suphst_start(&h);
}

/* samples of the back channel's clock and rules with st and d each, until
 * a decision or n; the decision, its sample in *at */
static int run(long n, int st, int d, long *at)
{
    long k;
    int dec = 0;
    for (k = 1; k <= n; k++) {
        suphst_clock(&h);
        dec = suphst_back(&h, st, d);
        if (dec) break;
    }
    if (at) *at = dec ? k : -1;
    return dec;
}

static void level_cap(void)
{
    printf("level, cap\n");
    CHECK_EQ_I(suphst_level(2000, 0), 1000);
    CHECK_EQ_I(suphst_level(2000, 1), 2000);
    CHECK_EQ_I(suphst_level(2001, 0), 1000);
    CHECK_EQ_I(suphst_fwd_cap(0, 0), HST_FWD_MAX_CODE); CHECK_EQ_I(suphst_fwd_cap(0, 1), HST_FWD_MAX_CODE);
    CHECK_EQ_I(HST_FWD_MAX_CODE, 4);
    CHECK_EQ_I(suphst_fwd_cap(1, 0), 6); CHECK_EQ_I(suphst_fwd_cap(1, 1), 7);
}

static void up(void)
{
    long at;
    int d;
    begin("up: 10 s good", 4, ALL_RATES, 6, hst_good_mse[5] - 1);
    d = run(MS(30000), HST_FRX_DATA, 0, &at);
    printf("  0x%02x why %d at %ld\n", (unsigned)SUPHST_ORDER(d), SUPHST_WHY(d), at);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x35); CHECK_EQ_I(SUPHST_WHY(d), WHY_OURS); CHECK_EQ_I(at, MS(HST_UP_MS));
    begin("up: at the threshold, never", 4, ALL_RATES, 6, hst_good_mse[5]);
    CHECK_EQ_I(run(MS(30000), HST_FRX_DATA, 0, NULL), 0);
    begin("up: 89 % good, never", 4, ALL_RATES, 6, hst_good_mse[5] - 1);
    {
        long k;
        int dec = 0;
        for (k = 1; k <= MS(30000) && !dec; k++) {
            /* bad for 11 ms in each 100: 89 % of the ms good */
            h.frx.mlock = (k / 8) % 100 < 11 ? hst_good_mse[5] * 256 : hst_good_mse[5] * 256 - 1;
            suphst_clock(&h);
            dec = suphst_back(&h, HST_FRX_DATA, 0);
        }
        CHECK_EQ_I(dec, 0);
    }
    begin("up: 4800 not agreed, 2400 x 3 to 2400 x 5", 3, ALL_RATES & ~(1u << 4), 6, hst_good_mse[5] - 1);
    d = run(MS(30000), HST_FRX_DATA, 0, &at);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x35);
    begin("up: none over max_up", 4, ALL_RATES, 4, 0);
    CHECK_EQ_I(run(MS(30000), HST_FRX_DATA, 0, NULL), 0);
    begin("up: none over the top", 6, ALL_RATES, 6, 0);
    CHECK_EQ_I(run(MS(30000), HST_FRX_DATA, 0, NULL), 0);
}

static void frame_errs(void)
{
    long at;
    int d;
    begin("frame errors: 15 at once", 5, ALL_RATES, 6, 4 << 16);
    d = run(1, HST_FRX_DATA, 15, &at);
    printf("  0x%02x why %d at %ld\n", (unsigned)SUPHST_ORDER(d), SUPHST_WHY(d), at);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x24); CHECK_EQ_I(SUPHST_WHY(d), WHY_RX_ERRORS);
    begin("frame errors: 14, then one 10 s on", 5, ALL_RATES, 6, 4 << 16);
    CHECK_EQ_I(run(1, HST_FRX_DATA, 14, NULL), 0);
    CHECK_EQ_I(run(MS(HST_DOWN_MS), HST_FRX_DATA, 0, NULL), 0);
    CHECK_EQ_I(run(1, HST_FRX_DATA, 1, NULL), 0);
    begin("frame errors: 14, then one 9.9 s on", 5, ALL_RATES, 6, 4 << 16);
    CHECK_EQ_I(run(1, HST_FRX_DATA, 14, NULL), 0);
    CHECK_EQ_I(run(MS(HST_DOWN_MS) - 800, HST_FRX_DATA, 0, NULL), 0);
    CHECK_EQ_I(SUPHST_ORDER(run(1, HST_FRX_DATA, 1, NULL)), 0x24);
    begin("frame errors: at the lowest, nothing", 2, ALL_RATES, 6, 4 << 16);
    CHECK_EQ_I(run(1, HST_FRX_DATA, 15, NULL), 0);
}

static void up_hold(void)
{
    long at;
    int d;
    begin("up after a downshift: 10 s on", 5, ALL_RATES, 6, hst_good_mse[5] - 1);
    d = run(1, HST_FRX_DATA, 15, NULL);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x24);
    h.code = 4;
    suphst_win_reset(&h);                 /* the request (ans_hst.c ask) */
    d = run(MS(60000), HST_FRX_DATA, 0, &at);
    printf("  0x%02x at %ld\n", (unsigned)SUPHST_ORDER(d), at);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x35); CHECK_EQ_I(at, MS(HST_UP_MS));
    begin("up after a downshift: not before the hold-off", 5, ALL_RATES, 6, hst_good_mse[5] - 1);
    run(1, HST_FRX_DATA, 15, NULL);
    h.code = 4;
    suphst_win_reset(&h);
    h.up_t = MS(HST_UP_MS) - 1;           /* the window full at the next sample: the hold-off decides */
    h.up_all = h.up_good = MS(HST_UP_MS) / 8 - 1;
    CHECK_EQ_I(run(1, HST_FRX_DATA, 0, NULL), 0);
}

static void unlock(void)
{
    int i, d;
    begin("unlock: three retrains, then a rate lower", 5, ALL_RATES, 6, 0);
    for (i = 0; i < 3; i++) {
        d = run(1, HST_FRX_UNLOCKED, 0, NULL);
        CHECK_EQ_I(SUPHST_ORDER(d), 0x25); CHECK_EQ_I(SUPHST_WHY(d), WHY_RX_LOST);
    }
    d = run(1, HST_FRX_UNLOCKED, 0, NULL);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x24); CHECK_EQ_I(SUPHST_WHY(d), WHY_RX_LOST);
    begin("unlock: the window lapses after 30 s", 5, ALL_RATES, 6, 0);
    for (i = 0; i < 3; i++) run(1, HST_FRX_UNLOCKED, 0, NULL);
    for (i = 0; i <= MS(HST_CY_MS); i++) suphst_clock(&h);
    CHECK_EQ_I(SUPHST_ORDER(run(1, HST_FRX_UNLOCKED, 0, NULL)), 0x25);
    begin("unlock: at the lowest, the end", 2, ALL_RATES, 6, 0);
    for (i = 0; i < 3; i++) CHECK_EQ_I(SUPHST_ORDER(run(1, HST_FRX_TRAINFAIL, 0, NULL)), 0x22);
    CHECK_EQ_I(run(1, HST_FRX_TRAINFAIL, 0, NULL), SUPHST_END);
    begin("unlock: no carrier, nothing (the watchdogs')", 5, ALL_RATES, 6, 0);
    h.frx.state = HST_FRX_NOCARRIER;      /* pw 0: no carrier */
    CHECK_EQ_I(run(MS(1000), HST_FRX_NOCARRIER, 0, NULL), 0);
    begin("unlock on probation: a failed retrain", 5, ALL_RATES, 6, 0);
    h.hold_t = 10;
    d = run(1, HST_FRX_UNLOCKED, 0, NULL);
    CHECK_EQ_I(SUPHST_ORDER(d), 0x25); CHECK_EQ_I(SUPHST_WHY(d), WHY_OURS);
    CHECK_EQ_I(h.hold_t, 0); CHECK_EQ_I(h.fl_n, 1); CHECK_EQ_I(h.cy_t, -1);
}

static void failed(void)
{
    int i, d;
    begin("failed: twice again, then a rate lower", 5, ALL_RATES, 6, 0);
    for (i = 0; i < 2; i++) CHECK_EQ_I(suphst_failed(&h, 5), SUPHST_ASK(0x25, WHY_OURS));
    d = suphst_failed(&h, 5);
    printf("  0x%02x why %d\n", (unsigned)SUPHST_ORDER(d), SUPHST_WHY(d));
    CHECK_EQ_I(d, SUPHST_ASK(0x24, WHY_OURS));
    CHECK_EQ_I(h.fl_t, -1); CHECK_EQ_I(h.since_down, 0);
    begin("failed: at the lowest, the end", 2, ALL_RATES, 6, 0);
    for (i = 0; i < 2; i++) CHECK_EQ_I(suphst_failed(&h, 2), SUPHST_ASK(0x22, WHY_OURS));
    CHECK_EQ_I(suphst_failed(&h, 2), SUPHST_END);
    begin("failed: the window lapses after 10 s", 5, ALL_RATES, 6, 0);
    for (i = 0; i < 2; i++) suphst_failed(&h, 5);
    for (i = 0; i <= MS(HST_DOWN_MS); i++) suphst_clock(&h);
    CHECK_EQ_I(suphst_failed(&h, 5), SUPHST_ASK(0x25, WHY_OURS));
}

static void role(void)
{
    begin("role: probation and the windows cleared", 5, ALL_RATES, 6, 0);
    h.hold_t = 7; h.cy_t = 3; h.cy_n = 2; h.fe_t = 5; h.fe_n = 9; h.up_t = 11; h.up_all = 4; h.up_good = 3;
    suphst_role(&h);
    CHECK_EQ_I(h.hold_t, 0); CHECK_EQ_I(h.cy_t, -1); CHECK_EQ_I(h.cy_n, 0);
    CHECK_EQ_I(h.fe_t, -1); CHECK_EQ_I(h.fe_n, 0); CHECK_EQ_I(h.up_t + h.up_all + h.up_good, 0);
}

/* ---- holding forward: our ceiling (V90M_OPT_HST_ADAPT, suphst_fwd) ---- */

/* holding forward at code under the ceiling cap, the option on, the rules
 * afresh */
static void fbegin(const char *name, int code, int cap)
{
    begin(name, code, ALL_RATES, 6, 0);
    h.ad = HST_AD_CAP;
    h.link.cap_fwd_code = (uint8_t)cap;
}

/* n samples of a rule (the ceiling's, the level's), a new LT every lt_every samples and
 * every again-th of them sent again too (0 none: 1 in again + 1 of those
 * sent is a resend); the first decision, its
 * sample in *at */
static int xrun(int (*rule)(hst_t *), long n, long lt_every, int again, long *at)
{
    long k;
    int dec = 0;
    for (k = 1; k <= n; k++) {
        if (k % lt_every == 0) {
            h.link.tx_lt++;
            if (again && h.link.tx_lt % (unsigned long)again == 0) h.link.tx_retx++;
        }
        dec = rule(&h);
        if (dec) break;
    }
    if (at) *at = dec ? k : -1;
    return dec;
}
static int frun(long n, long lt_every, int again, long *at) { return xrun(suphst_fwd, n, lt_every, again, at); }
static int lrun(long n, long lt_every, int again, long *at) { return xrun(suphst_lvl, n, lt_every, again, at); }

static void ceiling(void)
{
    long at;
    fbegin("ceiling: 30 s of LTs none again lift it to 14400", 4, 4);
    CHECK_EQ_I(frun(MS(40000), 80, 0, &at), SUPHST_LIFT);
    CHECK_EQ_I(at, MS(HST_AD_LIFT_MS) + 1);
    CHECK_EQ_I(h.link.cap_fwd_code, 6);
    CHECK_EQ_I(frun(MS(100000), 80, 0, NULL), 0);          /* lifted: no more, at 9600 */

    fbegin("ceiling: 2.2 % of those sent sent again does not lift it, 1.96 % does", 4, 4);
    CHECK_EQ_I(frun(MS(95000), 80, 45, NULL), 0);
    CHECK_EQ_I(h.link.cap_fwd_code, 4);
    fbegin("", 4, 4);
    CHECK_EQ_I(frun(MS(31000), 80, 50, NULL), SUPHST_LIFT);

    fbegin("ceiling: under 50 LTs the window goes on", 4, 4);
    CHECK_EQ_I(frun(MS(60000), 8000, 0, &at), SUPHST_LIFT);   /* one a second: the 50th at 50 s */
    CHECK_EQ_I(at, MS(50000));

    fbegin("ceiling: a rate change or a reversal begins the window again", 4, 4);
    CHECK_EQ_I(frun(MS(20000), 80, 0, NULL), 0);
    h.link.epoch++;
    CHECK_EQ_I(frun(MS(30000), 80, 0, NULL), 0);
    CHECK_EQ_I(frun(MS(1000), 80, 0, &at), SUPHST_LIFT);
    suphst_role(&h);
    CHECK_EQ_I(h.ad_t, -1);

    fbegin("ceiling: above 9600, 11 % again over 10 s puts it back", 6, 6);
    CHECK_EQ_I(frun(MS(11000), 80, 8, &at), SUPHST_FALL);
    CHECK_EQ_I(at, MS(HST_AD_FALL_MS) + 1);
    CHECK_EQ_I(h.link.cap_fwd_code, 4);
    CHECK_EQ_I(h.ad_hold, MS(HST_AD_HOLD_MS));
    CHECK_EQ_I(h.ad_hold_len, 2 * MS(HST_AD_HOLD_MS));
    fbegin("ceiling: 8.3 % does not; 20 sent at the least", 6, 6);
    CHECK_EQ_I(frun(MS(60000), 80, 11, NULL), 0);
    fbegin("", 6, 6);
    CHECK_EQ_I(frun(MS(10000) + 1, 8889, 1, NULL), 0);                  /* 9 LTs, each again: 18 sent */
    CHECK_EQ_I(frun(MS(2000), 8889, 1, NULL), SUPHST_FALL);

    fbegin("ceiling: after a fall, no lift for the hold", 6, 6);
    CHECK_EQ_I(frun(MS(11000), 80, 5, NULL), SUPHST_FALL);
    h.code = 4; h.link.epoch++;                             /* the far end took us down */
    CHECK_EQ_I(frun(MS(HST_AD_HOLD_MS) - MS(1000), 80, 0, NULL), 0);
    CHECK_EQ_I(frun(MS(31000), 80, 0, NULL), SUPHST_LIFT);

    fbegin("ceiling: the hold doubles to 16 min, halves on a good window above", 6, 6);
    {
        int i;
        for (i = 0; i < 6; i++) {
            h.link.cap_fwd_code = 6; h.ad_hold = 0;
            CHECK_EQ_I(frun(MS(11000), 80, 2, NULL), SUPHST_FALL);
        }
        CHECK_EQ_I(h.ad_hold, MS(HST_AD_HOLD_MAX_MS));
        CHECK_EQ_I(h.ad_hold_len, MS(HST_AD_HOLD_MAX_MS));
        h.link.cap_fwd_code = 6;
        CHECK_EQ_I(frun(MS(10000) + 1, 80, 0, NULL), 0);
        CHECK_EQ_I(h.ad_hold_len, MS(HST_AD_HOLD_MAX_MS) / 2);
        CHECK_EQ_I(frun(MS(60000), 80, 0, NULL), 0);
        CHECK_EQ_I(h.ad_hold_len, MS(HST_AD_HOLD_MS));
    }
}

/* ---- holding forward: our level (V90M_OPT_HST_ADAPT, suphst_lvl) ---- */
static void level(void)
{
    long at;
    printf("level: 3, 6, 9 dB under\n");
    CHECK_EQ_I(suphst_level_db(2000, 6), suphst_level(2000, 0));
    CHECK_EQ_I(suphst_level_db(2000, 3), 1414);
    CHECK_EQ_I(suphst_level_db(2000, 9), 710);

    begin("level: from 6 dB under; clean windows leave it", 4, ALL_RATES, 6, 0);
    h.ad = HST_AD_LVL;
    CHECK_EQ_I(h.lv_db, 6);
    CHECK_EQ_I(lrun(MS(70000), 80, 0, NULL), 0);
    CHECK_EQ_I(h.lv_db, 6);

    begin("level: 4.8 % again, a step quieter at 20 s", 4, ALL_RATES, 6, 0);
    h.ad = HST_AD_LVL;
    CHECK_EQ_I(lrun(MS(25000), 80, 20, &at), SUPHST_QUIETER);
    CHECK_EQ_I(at, MS(HST_LV_MS) + 1);
    CHECK_EQ_I(h.lv_db, 9);
    printf("level: worse after it, back; better, on the same way; clean, kept\n");
    CHECK_EQ_I(lrun(MS(25000), 80, 10, NULL), SUPHST_LOUDER);     /* 9.1 %: worse */
    CHECK_EQ_I(h.lv_db, 6);
    CHECK_EQ_I(lrun(MS(40000) + 1, 80, 33, &at), SUPHST_LOUDER); /* 2.9 %: better, still bad (40 s: the step back */
    CHECK_EQ_I(at, MS(40000) + 1);                                  /* did not help) */
    CHECK_EQ_I(h.lv_db, 3);
    CHECK_EQ_I(lrun(MS(20000) + 1, 80, 0, NULL), 0);
    CHECK_EQ_I(h.lv_db, 3);
    printf("level: at a bound, the other way\n");
    CHECK_EQ_I(lrun(MS(25000), 80, 20, NULL), SUPHST_QUIETER);
    CHECK_EQ_I(h.lv_db, 6);
    CHECK_EQ_I(lrun(MS(25000), 80, 20, NULL), SUPHST_QUIETER);    /* as bad: on, and the next window 40 s */
    CHECK_EQ_I(h.lv_db, 9);
    CHECK_EQ_I(lrun(MS(40000) + 1, 80, 20, NULL), SUPHST_LOUDER);   /* the bound, 40 s on; the next window 80 s */
    CHECK_EQ_I(h.lv_db, 6);
    CHECK_EQ_I(h.lv_len, MS(80000));
    printf("level: no better each time, the window doubles to 320 s; clean, 20 s again\n");
    CHECK_EQ_I(lrun(MS(80000) + 1, 80, 20, NULL), SUPHST_LOUDER);
    CHECK_EQ_I(lrun(MS(160000) + 1, 80, 20, NULL), SUPHST_QUIETER);
    CHECK_EQ_I(lrun(MS(320000) + 1, 80, 20, NULL), SUPHST_QUIETER);
    CHECK_EQ_I(h.lv_len, MS(HST_LV_MAX_MS));
    CHECK_EQ_I(lrun(MS(320000) + 1, 80, 0, NULL), 0);
    CHECK_EQ_I(h.lv_len, MS(HST_LV_MS));

    begin("level: under 20 LTs the window goes on; a change begins it again", 4, ALL_RATES, 6, 0);
    h.ad = HST_AD_LVL;
    CHECK_EQ_I(lrun(MS(20000) + 1, 17000, 1, NULL), 0);            /* 20 s, 9 LTs each again: 18 sent ... */
    CHECK_EQ_I(lrun(MS(5000), 17000, 1, &at), SUPHST_QUIETER);     /* ... judged at 20 */
    CHECK_EQ_I(at, 17000);
    h.link.epoch++;
    CHECK_EQ_I(lrun(MS(15000), 80, 1, NULL), 0);
    h.link.epoch++;
    CHECK_EQ_I(lrun(MS(15000), 80, 1, NULL), 0);
    suphst_role(&h);
    CHECK_EQ_I(h.lv_t, -1);
}

int main(void)
{
    level_cap();
    up();
    frame_errs();
    up_hold();
    unlock();
    failed();
    role();
    ceiling();
    level();
    T_REPORT("suphst");
}
