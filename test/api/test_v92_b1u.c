/* (0.9.4) V.92's B1u gate through the public API (v92/v92_p34d.h
 * V92D_B1U_MIN): a start-up whose B1u sits on no scale's points has no PCM
 * upstream. Our
 * answerer against our caller, both V.92 with a V.42 endpoint on their bits
 * (started at V90M_EV_CONNECTED, as docs/error-control.md says), over a
 * digital mu-law link. The downstream as sent; the upstream as sent, or
 * through a resampler (sim/resamp's lresamp) and back to mu-law: the
 * caller's PCM upstream off the network's sampling instants, as from an
 * unlocked clock or through an ATA's rate converter (ticket 196, a Courier
 * reported some 5000 ppm off the gateway's codec, whose start-up reached
 * data mode and then lost PCM upstream). 0.5 % for the whole call is more
 * than this answerer's training follows (our caller gives up in Phase 4),
 * so the 0.5 % cases drift from two data frames into B1u on, as a
 * start-up that got through training would; the start-up after the gate
 * has the line as before (its V.34 upstream recovers timing of its own):
 *   - as sent: V.92 with PCM upstream, B1u's fit at least V92D_B1U_MIN and
 *     9/10 of the symbols, no retrain, V.42 up, data both ways;
 *   - +0.5 % and -0.5 % from B1u on, and +2 ppm for the whole call (the
 *     phase gone off since TRN1u's timing, which is never measured again):
 *     the first start-up's B1u under V92D_B1U_MIN, v92d failed with
 *     V92D_ERR_B1_FIT before any data mode, one retrain, its INFO1d with
 *     no PCM upstream (Table 17 bit 70 = 0), and the call in V.90 (V.34
 *     upstream) with V.42 up and data both ways, every octet right.
 * Built with V92D_B1U_REJECT=1 (make check-b1u-reject, the bench's switch):
 * the call as sent fails the gate all the same, its fit as high as ever,
 * and goes on in V.90 as above.
 * Printed per case: B1u's fit, the gate, the connection, the rates, the
 * retrains, INFO1d's bit 70, V.42 and its octets. The fit is computed here
 * as the engine computed it (v92d_up_scale on the training receiver's
 * samples, read where the engine leaves them), and the host's figure
 * (v90m_phase2_t.b1u_fit, 0.9.4) must be the same, with build_b1u_min the
 * build's gate (145 with V92D_B1U_REJECT). With arguments PPM[:WHEN]
 * (WHEN 0 the whole call, 1 from B1u to the end of the start-up, 2 from
 * B1u to the end of the call): those cases printed, nothing checked.
 * Linked with the development archive (sim/resamp, api/v90modem_priv.h). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "v90modem.h"
#include "v90modem_priv.h"
#include "test.h"
#include "../sim/resamp.h"
#include "../sim/g711.h"
#include "../modem/v90a_priv.h"     /* P_DATA: the caller's B1u and data */

#define MODS   (V90M_MOD_V34 | V90M_MOD_V90 | V90M_MOD_V92)
#define FIFO   32768            /* upstream samples in flight: 0.5 % fast adds 40 a second */
#define PREFIL 4000             /* the slow cases start with this many (0.5 s; 100 s at 0.5 %) */
#define LIMIT  (8000L * 90)     /* to V.42 up at both ends */
#define DATA   (8000L * 8)      /* then data both ways */
#define B1U_IN 24               /* the drift begins so many symbols into B1u: E2u before it, decided
                                   some symbols late, is not to be touched */

typedef struct {
    v90m_t *m;
    v90m_ec_t *ec;
    v90m_ec_cfg cfg;
    int ec_on;
    uint32_t tx_r, rx_r;        /* PRBS-23 state of what we write, of what we expect */
    long got, bad;
} end_t;

static int e_get(void *u) { end_t *e = u; return e->ec_on ? v90m_ec_tx_bit(e->ec) : 1; }
static void e_put(void *u, int b) { end_t *e = u; if (e->ec_on) v90m_ec_rx_bit(e->ec, b); }
static void e_event(void *u, v90m_event ev)
{
    end_t *e = u;
    v90m_state st;
    if (ev == V90M_EV_DATA_STOPPED && e->ec_on) v90m_ec_line_stopped(e->ec);
    if (ev == V90M_EV_DATA_MOVING && e->ec_on) {
        /* a retrain before V.42 was up (our caller was in data mode an
         * instant, in V.92, when the answerer's gate shut): detection
         * begins again, at the rates the reset forgets */
        if (v90m_ec_state(e->ec) != V90M_EC_CONNECTED) {
            CHECK_EQ_I(v90m_ec_reset(e->ec, &e->cfg), V90M_OK);
            v90m_get_state(e->m, &st);
            CHECK_EQ_I(v90m_ec_set_rates(e->ec, st.tx_bps, st.rx_bps), V90M_OK);
        } else v90m_ec_line_restored(e->ec);
    }
    if (ev != V90M_EV_CONNECTED && ev != V90M_EV_RATES) return;
    v90m_get_state(e->m, &st);
    if (ev == V90M_EV_CONNECTED) { CHECK_EQ_I(v90m_ec_reset(e->ec, &e->cfg), V90M_OK); e->ec_on = 1; }
    CHECK_EQ_I(v90m_ec_set_rates(e->ec, st.tx_bps, st.rx_bps), V90M_OK);
}

static void e_init(end_t *e, v90m_role role)
{
    v90m_cfg c; int err;
    memset(e, 0, sizeof *e);
    e->tx_r = e->rx_r = 0x2B5A3Cu;
    v90m_ec_cfg_default(&e->cfg, role == V90M_ROLE_ORIGINATE);
    e->ec = v90m_ec_create(&e->cfg, &err);
    CHECK(e->ec != NULL);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = MODS;
    c.getbit = e_get; c.putbit = e_put; c.on_event = e_event; c.user = e;
    e->m = v90m_create(&c, &err);
    CHECK(e->m != NULL);
}

static uint8_t prbs(uint32_t *r)
{
    unsigned o = 0; int b;
    for (b = 0; b < 8; b++) {
        unsigned x = ((*r >> 22) ^ (*r >> 17)) & 1u;
        *r = ((*r << 1) | x) & 0x7FFFFFu;
        o |= x << b;
    }
    return (uint8_t)o;
}

/* octets through the endpoint: written while there is room, read and checked */
static void e_data(end_t *e)
{
    uint8_t buf[64];
    size_t n, i;
    while (v90m_ec_write_space(e->ec) > 0) {
        uint32_t save = e->tx_r;
        uint8_t o = prbs(&e->tx_r);
        if (v90m_ec_write(e->ec, &o, 1) != 1) { e->tx_r = save; break; }
    }
    while ((n = v90m_ec_read(e->ec, buf, sizeof buf)) > 0)
        for (i = 0; i < n; i++) { if (buf[i] != prbs(&e->rx_r)) e->bad++; e->got++; }
}

typedef struct {
    int fit_seen, fit;          /* B1u's fit (of V92D_UP_EST) in the first start-up that measured it */
    int api_fit, api_min;       /* the same as v90m_phase2_t.b1u_fit gave it, its first figure
                                   (-1 none), and build_b1u_min */
    int gate;                   /* v92d failed with V92D_ERR_B1_FIT */
    int gate_data;              /* ... after a data mode of the call's */
    int retrains;
    int conn, up_bps, down_bps;
    int pcm_up_offer;           /* the last INFO1d's bit 70 (Table 17); -1 not that form */
    int ec_up;                  /* V.42 up at both ends */
    long a_got, b_got, bad;     /* octets each end received after that, wrong ones */
} res_t;

/* B1u's fit as the engine took it: its first V92D_UP_EST symbols, on the
 * samples the training receiver still holds (where up_measure found them;
 * a caller off the level whose B1u had leading data frames is measured
 * from its first data frame instead) */
static int b1u_fit(const v92d_t *p)
{
    int fit = -1;
    int32_t k0 = p->m_b1u + p->dsn.dly;
    if (p->dsn.i <= 0 || p->trn.k - k0 > 255) return -1;
    (void)v92d_up_scale(&p->cpd.map, &p->trn, k0,
                        (uint32_t)(((uint64_t)p->dsn.usum << 14) / (uint32_t)p->dsn.i), &fit);
    return fit;
}

/* when the upstream is off the network's instants */
enum { W_CALL,      /* the whole call */
       W_B1U,       /* from B1U_IN into the caller's B1u to the end of the answerer's
                       start-up: what the gate reads; the start-up after it has the
                       line as before */
       W_REST };    /* from B1U_IN into the caller's B1u to the end of the call */

static void run(double ppm, int when, res_t *r)
{
    static end_t A, B;
    static int16_t fifo[FIFO];
    static lresamp_t rs;
    long k, data_at = -1, fr = 0, fn = 0, b1u_at = -1;
    const answer_t *an;
    const orig_t *on;
    int v92_last = 0, connected = 0, drift = 0;
    v90m_state sa, sb;
    v90m_stats st;
    v90m_phase2_t p2;
    uint8_t a_rx = 0xFF, b_rx = 0xFF, a_tx, b_tx;

    memset(r, 0, sizeof *r);
    r->fit = r->api_fit = r->api_min = -1;
    e_init(&A, V90M_ROLE_ANSWER); e_init(&B, V90M_ROLE_ORIGINATE);
    if (!A.m || !B.m || !A.ec || !B.ec) return;
    an = v90m__answer(A.m); on = v90m__orig(B.m);
    if (ppm != 0) {
        /* at a ratio of 1 the resampler is a delay of LRESAMP_DELAY that
         * gives back every sample as it was */
        drift = when == W_CALL;
        lresamp_init(&rs, drift ? ppm_ratio(ppm) : 1.0);
        if (ppm < 0) for (fn = 0; fn < PREFIL; fn++) fifo[fn] = 0;
    }
    for (k = 0; k < LIMIT + DATA; k++) {
        v90m_process_g711(A.m, &a_rx, &a_tx, 1);
        v90m_process_g711(B.m, &b_rx, &b_tx, 1);
        b_rx = a_tx;
        if (ppm != 0 && when != W_CALL) {
            /* the caller's first B1u sample comes out of the resampler
             * LRESAMP_DELAY samples after it went in: the ratio changes
             * B1U_IN samples after that */
            if (b1u_at < 0 && on->phase == ORIG_V90 && on->e.v90.us == P_DATA) b1u_at = k;
            if (b1u_at >= 0 && k == b1u_at + LRESAMP_DELAY + B1U_IN) { drift = 1; rs.inv = 1.0 / ppm_ratio(ppm); }
            if (when == W_B1U && drift && an->phase != ANS_P3X) { drift = 0; rs.inv = 1.0; }
        }
        if (ppm == 0) a_rx = b_tx;
        else {
            double o[4];
            int n = lresamp_push(&rs, ulaw_to_linear(b_tx), o, 4), i;
            for (i = 0; i < n && fn < FIFO; i++, fn++) {
                double v = o[i] > 32767 ? 32767 : o[i] < -32768 ? -32768 : o[i];
                fifo[(fr + fn) % FIFO] = (int16_t)(v < 0 ? v - 0.5 : v + 0.5);
            }
            if (fn > 0) { a_rx = linear_to_ulaw(fifo[fr]); fr = (fr + 1) % FIFO; fn--; }
        }
        /* the V.92 engine as it stands after this sample: in its phases,
         * and in the retrain it began (whose silence and Phase 2 leave it
         * in place: modem/ans_v90.c). The gate's failure ends the start-up
         * in the very tick, so the engine is read in ANS_RETRAIN then */
        if (an->phase == ANS_P3X || an->phase == ANS_V92 || (an->phase == ANS_RETRAIN && v92_last)) {
            const v92d_t *p = &an->u.v92;
            v90m_phase2_t q;
            if (r->api_fit < 0 && v90m_get_phase2(A.m, &q, sizeof q) == (int)sizeof q && q.mode == V90M_P2_V92
                && q.b1u_fit >= 0) {
                r->api_fit = q.b1u_fit; r->api_min = q.build_b1u_min;
            }
            if (!r->fit_seen && p->rx_on && p->b1_left > 0 && p->up_scale != 0) { r->fit = b1u_fit(p); r->fit_seen = 1; }
            if (!r->gate && p->state == V92D_FAILED && p->error == V92D_ERR_B1_FIT) {
                r->gate = 1; r->gate_data = connected;
                if (!r->fit_seen) { r->fit = b1u_fit(p); r->fit_seen = 1; }
            }
        }
        v92_last = an->phase == ANS_P3X || an->phase == ANS_V92;
        if (k % 8 == 0) {
            if (A.ec_on) { v90m_ec_tick(A.ec, 1); if (data_at >= 0) e_data(&A); }
            if (B.ec_on) { v90m_ec_tick(B.ec, 1); if (data_at >= 0) e_data(&B); }
        }
        v90m_get_state(A.m, &sa); v90m_get_state(B.m, &sb);
        connected |= sa.connected;
        if (sa.end != V90M_END_NONE || sb.end != V90M_END_NONE) break;
        if (data_at < 0 && A.ec_on && B.ec_on && v90m_ec_state(A.ec) == V90M_EC_CONNECTED
            && v90m_ec_state(B.ec) == V90M_EC_CONNECTED) data_at = k;
        if (data_at < 0 && k >= LIMIT) break;
        if (data_at >= 0 && k - data_at >= DATA) break;
    }
    v90m_get_state(A.m, &sa);
    v90m_get_stats(A.m, &st);
    r->retrains = (int)st.retrains;
    r->conn = sa.modulation; r->up_bps = sa.rx_bps; r->down_bps = sa.tx_bps;
    memset(&p2, 0, sizeof p2);
    r->pcm_up_offer = v90m_get_phase2(A.m, &p2, sizeof p2) > 0 && p2.info1d_table17 ? p2.info1d_pcm_up : -1;
    r->ec_up = data_at >= 0;
    r->a_got = A.got; r->b_got = B.got; r->bad = A.bad + B.bad;
    v90m_destroy(A.m); v90m_destroy(B.m);
    v90m_ec_destroy(A.ec); v90m_ec_destroy(B.ec);
}

/* the figure the host reads (v90m_phase2_t) is the engine's, and the build's gate */
static void api_ok(const res_t *r)
{
    CHECK_EQ_I(r->api_fit, r->fit);
    CHECK_EQ_I(r->api_min, V92D_B1U_REJECT ? V92D_UP_EST + 1 : V92D_B1U_MIN);
}

static void show(const char *what, const res_t *r)
{
    printf("  %-10s B1u fit %3d of %d (gate %d): %s%s; %s %d up, %d down; retrains %d; INFO1d bit 70 %d;"
           " V.42 %s, octets %ld up, %ld down, %ld wrong\n",
           what, r->fit, V92D_UP_EST, V92D_B1U_MIN, r->gate ? "shut" : "open", r->gate_data ? " after data" : "",
           r->conn == V90M_CONN_V92 ? "V.92" : r->conn == V90M_CONN_V90 ? "V.90" : "other",
           r->up_bps, r->down_bps, r->retrains, r->pcm_up_offer,
           r->ec_up ? "up" : "not up", r->a_got, r->b_got, r->bad);
}

/* V.42 up at both ends, data both ways, every octet right */
static void data_ok(const res_t *r)
{
    CHECK(r->ec_up);
    CHECK(r->a_got > 1000); CHECK(r->b_got > 1000); CHECK_EQ_I(r->bad, 0);
}

/* the fallback: the gate shut on the first start-up's B1u, before any data
 * mode (off the points, or the bench's switch); V.90 after one retrain */
static void fell_back(const res_t *r, int forced)
{
    CHECK(r->fit_seen); api_ok(r);
    if (forced) CHECK(r->fit >= V92D_UP_EST * 9 / 10);
    else CHECK(r->fit >= 0 && r->fit < V92D_B1U_MIN);
    CHECK(r->gate); CHECK(!r->gate_data);
    CHECK_EQ_I(r->retrains, 1);
    CHECK_EQ_I(r->pcm_up_offer, 0);
    CHECK_EQ_I(r->conn, V90M_CONN_V90);
    CHECK(r->up_bps > 0 && r->up_bps <= 33600);
    data_ok(r);
}

int main(int argc, char **argv)
{
    res_t r;
    if (argc > 1) {
        int j;
        for (j = 1; j < argc; j++) {
            const char *c = strchr(argv[j], ':');
            run(atof(argv[j]), c ? atoi(c + 1) : W_CALL, &r);
            show(argv[j], &r);
        }
        return 0;
    }
    printf("v92_b1u: B1u's gate (V92D_B1U_MIN %d of %d%s), our caller and answerer with V.42\n",
           V92D_B1U_MIN, V92D_UP_EST, V92D_B1U_REJECT ? "; V92D_B1U_REJECT, the bench's switch" : "");
    CHECK(V92D_B1U_MIN > 0 && V92D_B1U_MIN <= V92D_UP_EST);

#if V92D_B1U_REJECT
    run(0, W_CALL, &r);
    show("as sent", &r);
    fell_back(&r, 1);
#else
    run(0, W_CALL, &r);
    show("as sent", &r);
    CHECK(r.fit_seen); api_ok(&r); CHECK(r.fit >= V92D_B1U_MIN); CHECK(r.fit >= V92D_UP_EST * 9 / 10);
    CHECK(!r.gate);
    CHECK_EQ_I(r.retrains, 0);
    CHECK_EQ_I(r.conn, V90M_CONN_V92);
    CHECK(r.up_bps >= 24000);
    CHECK_EQ_I(r.pcm_up_offer, 1);
    data_ok(&r);

    run(5000, W_B1U, &r);
    show("+0.5 % B1u", &r);
    fell_back(&r, 0);

    run(-5000, W_B1U, &r);
    show("-0.5 % B1u", &r);
    fell_back(&r, 0);

    run(2, W_CALL, &r);
    show("+2 ppm", &r);
    fell_back(&r, 0);
#endif

    T_REPORT("v92_b1u");
}
