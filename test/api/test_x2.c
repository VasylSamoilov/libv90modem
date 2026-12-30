/* x2 answering through the public API (0.8.0): v90m_get_x2, and the
 * retrains of spec X1 in v90m_get_restarts and v90m_get_data_end, against
 * the simulated client (sim/x2call, dev archive) over a digital link.
 *   - v90m_get_x2 before a call, without x2, calling, NULL: all 0, marker
 *     -1 (offered 1 once x2 is offered); V90M_OPT_X2_SERVER_RETRAIN is
 *     taken;
 *   - the client's retrain 3 s into data mode: answered, data again; the
 *     fields after it (marker 0x4d, one retrain of the client's, our
 *     record F33C 7FFF, index 1, 24000 up); restarts: retrain_far 1, last
 *     far; our cleardown: data_end cleardown_ours in data;
 *   - its rate changes' B1 as HDLC flags, every time (the owner's addition
 *     to Task 7): our retrain twice (restarts retrain_ours 2, three
 *     rate changes of its), the third past the limit: V90M_END_RETRAIN_FAILED,
 *     data_end "retrains" in "reneg_b1";
 *   - an A-law client with V90M_OPT_X2_ALAW: data, law 1;
 *   - V90M_OPT_X2_UP31200: our record F37C;
 *   - its retrain marker 0x4d: V90M_END_RETRAIN_FAILED, data_end
 *     "retrain_failed" in a retrain's Phase 2. */
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "x2call.h"

static int ones_get(void *u) { (void)u; return 1; }
static void bits_put(void *u, int b) { (void)u; (void)b; }

static void x2_zero(const v90m_x2 *x, int offered)
{
    CHECK_EQ_I(x->offered, offered); CHECK_EQ_I(x->law, 0); CHECK_EQ_I(x->marker, -1);
    CHECK_EQ_I(x->retrains_far, 0); CHECK_EQ_I(x->retrains_ours, 0);
    CHECK_EQ_I(x->rec_w0, 0); CHECK_EQ_I(x->rec_w1, 0);
    CHECK_EQ_I(x->asked_index, 0); CHECK_EQ_I(x->cap_ignored, 0); CHECK_EQ_I(x->up_bps, 0);
}

static void test_before(void)
{
    v90m_cfg c; v90m_t *m; v90m_x2 x;
    int err;
    v90m_get_x2(NULL, &x);
    v90m_cfg_default(&c);
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    v90m_get_x2(m, NULL);
    memset(&x, 0x55, sizeof x); v90m_get_x2(m, &x); x2_zero(&x, 0);           /* without x2 */
    c.modulations |= V90M_MOD_X2 | V90M_OPT_X2_SERVER_RETRAIN;
    CHECK_EQ_I(v90m_reset(m, &c), V90M_OK);
    memset(&x, 0x55, sizeof x); v90m_get_x2(m, &x); x2_zero(&x, 1);           /* offered, nothing yet */
    c.role = V90M_ROLE_ORIGINATE; c.modulations = V90M_MOD_V34;
    CHECK_EQ_I(v90m_reset(m, &c), V90M_OK);
    memset(&x, 0x55, sizeof x); v90m_get_x2(m, &x); x2_zero(&x, 0);           /* calling */
    v90m_destroy(m);
    printf("  v90m_get_x2 before a call, without x2, offered, calling: as zero, marker -1\n");
}

typedef struct {
    v90m_state s; v90m_x2 x; v90m_restarts r; v90m_data_end e; v90m_x2_refused no;
    long data_at, rt_at, back_at, end_at;
} call_t;

/* one call through the API against the client of xc, for up to secs;
 * cleardown_at: our v90m_cleardown this far in (0 none) */
static void x2_api_call(const x2call_cfg *xc_in, unsigned opts, int secs, long cleardown_at, call_t *o)
{
    static x2call_t x;
    static uint8_t down[4096];
    static int16_t up[4096];
    x2call_cfg xc = *xc_in;
    v90m_cfg c; v90m_t *m;
    int err, rts = 0;
    long n;
    uint8_t rx = xc_in->alaw ? 0xd5 : 0xff, tx;
    memset(o, 0, sizeof *o);
    o->data_at = o->rt_at = o->back_at = o->end_at = -1;
    v90m_cfg_default(&c);
    c.modulations |= V90M_MOD_X2 | opts;
    c.alaw = xc_in->alaw;
    c.getbit = ones_get; c.putbit = bits_put;
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    xc.level = 3000; xc.getbit = ones_get; xc.putbit = bits_put;
    x2call_init(&x, &xc);
    memset(down, 0x7f, sizeof down); memset(up, 0, sizeof up);
    for (n = 0; n < 8000L * secs; n++) {
        v90m_process_g711(m, &rx, &tx, 1);
        down[n & 4095] = tx;
        up[n & 4095] = x2call_tick(&x, down[(n - 37) & 4095]);
        rx = v90m_g711_encode(xc.alaw, (int16_t)(up[(n - 41) & 4095] / 2));
        if (cleardown_at && n == cleardown_at) CHECK_EQ_I(v90m_cleardown(m), V90M_OK);
        if (n % 80 == 0) {
            v90m_get_state(m, &o->s);
            if (o->data_at < 0 && o->s.connected) o->data_at = n;
            if (x.seen.retrains > rts) { rts = x.seen.retrains; o->rt_at = n; o->back_at = -1; }
            if (o->rt_at >= 0 && o->back_at < 0 && n > o->rt_at + 8000 && x2call_state(&x) == X2C_DATA && o->s.connected)
                o->back_at = n;
            if (o->s.end != V90M_END_NONE) { o->end_at = n; break; }
        }
    }
    v90m_get_state(m, &o->s); v90m_get_x2(m, &o->x); v90m_get_restarts(m, &o->r); v90m_get_data_end(m, &o->e);
    CHECK_EQ_I(v90m_get_x2_refused(m, &o->no, sizeof o->no), (int)sizeof o->no);
    v90m_destroy(m);
}

static void show(const char *what, const call_t *o)
{
    printf("  %s: end %d at %.2f s; x2 offered %d marker %#x retrains %d + %d record %04X %04X index %d up %d\n", what,
           (int)o->s.end, o->end_at / 8000.0, o->x.offered, (unsigned)o->x.marker, o->x.retrains_far, o->x.retrains_ours,
           o->x.rec_w0, o->x.rec_w1, o->x.asked_index, o->x.up_bps);
    printf("     restarts far %u ours %u last %s; data_end %s in %s (phase %d), reneg_far %d, asks %d bit/s\n",
           o->r.retrain_far, o->r.retrain_ours, v90m_cause_name(o->r.last), v90m_stop_name(o->e.check),
           v90m_stage_name(o->e.stage), (int)o->e.retrain_phase, o->e.reneg_far, o->e.far_ask_bps);
}

static void test_calls(void)
{
    x2call_cfg xc;
    call_t o;

    /* the client's retrain 3 s into data mode, then our cleardown */
    memset(&xc, 0, sizeof xc);
    xc.max_index = 1; xc.up_mask = 0x03FE; xc.retrain_ms = 3000;
    x2_api_call(&xc, 0, 40, 8000L * 32, &o);
    show("its retrain, then our cleardown", &o);
    CHECK(o.data_at > 0); CHECK(o.rt_at > o.data_at); CHECK(o.back_at > o.rt_at); CHECK(o.back_at - o.rt_at <= 8000L * 12);
    CHECK_EQ_I(o.s.end, V90M_END_CLEARDOWN_OURS);
    CHECK_EQ_I(o.x.offered, 1); CHECK_EQ_I(o.x.marker, 0x4d);
    CHECK_EQ_I(o.x.retrains_far, 1); CHECK_EQ_I(o.x.retrains_ours, 0);
    CHECK_EQ_I(o.x.rec_w0, 0xF33C); CHECK_EQ_I(o.x.rec_w1, 0x7FFF);
    CHECK_EQ_I(o.x.asked_index, 1); CHECK_EQ_I(o.x.up_bps, 24000);
    CHECK_EQ_I(o.r.retrain_far, 1); CHECK_EQ_I(o.r.retrain_ours, 0); CHECK_EQ_I(o.r.last, V90M_CAUSE_FAR);
    CHECK_EQ_I(o.e.check, V90M_STOP_CLEARDOWN_OURS); CHECK_EQ_I(o.e.stage, V90M_STAGE_DATA);

    /* its rate changes' B1 as HDLC flags, each time: our retrain twice,
     * the third past the limit */
    memset(&xc, 0, sizeof xc);
    xc.max_index = 1; xc.up_mask = 0x03FE;
    xc.reneg_ms = 2000; xc.reneg_index = 8; xc.reneg_mask = 0x1FFE; xc.reneg_b1_flags = 1; xc.reneg_again = 1;
    x2_api_call(&xc, 0, 60, 0, &o);
    show("its rate changes' B1 as flags", &o);
    CHECK_EQ_I(o.s.end, V90M_END_RETRAIN_FAILED);
    CHECK_EQ_I(o.x.retrains_far, 0); CHECK_EQ_I(o.x.retrains_ours, 2); CHECK_EQ_I(o.x.asked_index, 8);
    /* (begun last: its third rate change, the far end's) */
    CHECK_EQ_I(o.r.retrain_far, 0); CHECK_EQ_I(o.r.retrain_ours, 2); CHECK_EQ_I(o.r.reneg_far, 3);
    CHECK_EQ_I(o.r.last, V90M_CAUSE_FAR);
    CHECK_EQ_I(o.e.check, V90M_STOP_RETRAINS); CHECK_EQ_I(o.e.stage, V90M_STAGE_RENEG_B1);
    CHECK_EQ_I(o.e.retrain_phase, V90M_PHASE_NONE);
    CHECK_EQ_I(o.e.reneg_far, 1); CHECK_EQ_I(o.e.far_ask_bps, 46666);
    CHECK(strcmp(v90m_stage_name(o.e.stage), "reneg_b1") == 0);

    /* ... once (not again after the retrain): the cause of our retrain */
    xc.reneg_again = 0;
    x2_api_call(&xc, 0, 30, 0, &o);
    show("its rate change's B1 as flags, once", &o);
    CHECK_EQ_I(o.s.end, V90M_END_NONE); CHECK(o.s.connected);
    CHECK_EQ_I(o.r.retrain_ours, 1); CHECK_EQ_I(o.r.reneg_far, 1); CHECK_EQ_I(o.r.last, V90M_CAUSE_RX_ERRORS);
    CHECK_EQ_I(o.r.last_retrain, 1);

    /* an A-law client with V90M_OPT_X2_ALAW: law 1 */
    memset(&xc, 0, sizeof xc);
    xc.max_index = 1; xc.up_mask = 0x03FE; xc.alaw = 1;
    x2_api_call(&xc, V90M_OPT_X2_ALAW, 20, 8000L * 18, &o);
    show("an A-law client, the option", &o);
    CHECK(o.data_at > 0); CHECK_EQ_I(o.s.end, V90M_END_CLEARDOWN_OURS);
    CHECK_EQ_I(o.x.offered, 1); CHECK_EQ_I(o.x.law, 1); CHECK_EQ_I(o.x.marker, 0x4d);

    /* V90M_OPT_X2_UP31200: our record F37C (the default is F33C, above) */
    memset(&xc, 0, sizeof xc);
    xc.max_index = 1; xc.up_mask = 0x03FE;
    x2_api_call(&xc, V90M_OPT_X2_UP31200, 20, 8000L * 18, &o);
    show("the option V90M_OPT_X2_UP31200", &o);
    CHECK(o.data_at > 0); CHECK_EQ_I(o.x.rec_w0, 0xF37C); CHECK_EQ_I(o.x.rec_w1, 0x7FFF);

    /* its retrain marker 0x4d: refused */
    memset(&xc, 0, sizeof xc);
    xc.max_index = 1; xc.up_mask = 0x03FE; xc.retrain_ms = 3000; xc.rt_marker = 0x4d;
    x2_api_call(&xc, 0, 30, 0, &o);
    show("its retrain marker 0x4d", &o);
    CHECK_EQ_I(o.s.end, V90M_END_RETRAIN_FAILED);
    CHECK_EQ_I(o.x.retrains_far, 1);
    CHECK_EQ_I(o.e.check, V90M_STOP_RETRAIN_FAILED); CHECK_EQ_I(o.e.stage, V90M_STAGE_RETRAIN);
    CHECK_EQ_I(o.e.retrain_phase, V90M_PHASE_PHASE2);
}

/* v90m_get_x2_refused: what the MP asked for that ended the call */
static void test_refused(void)
{
    static const struct { int pad, index, md, why; const char *what; } no[] = {
        { 0, 0, 0, 1, "index 0" }, { 0, 1, 6, 2, "MD 6" }, { 3, 1, 0, 3, "pad mode 3" }, { 0, 1, 0, 0, "served" } };
    x2call_cfg xc; call_t o; v90m_x2_refused r; v90m_cfg c; v90m_t *m;
    int i, j, err;
    for (i = 0; i < 4; i++) {
        memset(&xc, 0, sizeof xc);
        xc.max_index = no[i].index; xc.up_mask = 0x03FE; xc.pad_mode = no[i].pad; xc.md = no[i].md;
        x2_api_call(&xc, 0, 20, 8000L * 18, &o);
        printf("  its MP, %s: end %d, why %d index %d md %d pad %d words %04X %04X %04X %04X\n", no[i].what, (int)o.s.end,
               o.no.why, o.no.index, o.no.md, o.no.pad_mode, o.no.mp[0], o.no.mp[1], o.no.mp[2], o.no.mp[3]);
        CHECK_EQ_I(o.no.why, no[i].why);
        CHECK(o.x.marker == 0x4d);
        if (!no[i].why) {
            CHECK(o.data_at > 0); CHECK_EQ_I(o.no.index, 0); CHECK_EQ_I(o.no.md, 0);
            for (j = 0; j < 4; j++) CHECK_EQ_I((int)o.no.mp[j], 0);
            continue;
        }
        CHECK(o.data_at < 0); CHECK(o.end_at > 0); CHECK_EQ_I(o.x.asked_index, 0);
        CHECK_EQ_I(o.no.index, no[i].index); CHECK_EQ_I(o.no.pad_mode, no[i].pad);
        CHECK_EQ_I(o.no.md, no[i].md ? no[i].md : 5);
        CHECK_EQ_I((int)(o.no.mp[0] >> 2 & 15), no[i].index);
    }
    v90m_cfg_default(&c);
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    CHECK_EQ_I(v90m_get_x2_refused(NULL, &r, sizeof r), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_x2_refused(m, NULL, sizeof r), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_x2_refused(m, &r, sizeof r.size - 1), V90M_EINVAL);
    memset(&r, 0x55, sizeof r);
    CHECK_EQ_I(v90m_get_x2_refused(m, &r, sizeof r), (int)sizeof r); CHECK_EQ_I(r.why, 0); CHECK_EQ_I((int)r.mp[3], 0);
    memset(&r, 0x55, sizeof r);
    CHECK_EQ_I(v90m_get_x2_refused(m, &r, offsetof(v90m_x2_refused, index)), (int)sizeof r); CHECK_EQ_I(r.index, 0x55555555);
    v90m_destroy(m);
}

int main(void)
{
    test_before();
    test_calls();
    test_refused();
    T_REPORT("api_x2");
}
