/* Frames lost all the time on a link that lives (v42ec_want_retrain's second
 * rule). Two endpoints back to back, a delay of 60 ms each way, both loaded;
 * bit errors put into what one of them sends.
 *   - most frames broken (a bit error rate of 1e-3): the retrain wanted within
 *     20 s, by the end whose frames get lost and by the one that sends the
 *     REJs, LAPM; by the sending one, MNP; at 2400 bit/s within 3 minutes;
 *   - the same where the far end sends no REJ, so that T401 alone finds the
 *     losses: within 20 s;
 *   - no errors, or a bit error rate of 1e-5 or 3e-5, for 20 minutes: never,
 *     2400 bit/s too, where T401 runs out on every full window;
 *   - single bursts of 20, 300 and 1000 ms, one a minute: never;
 *   - an idle link, then one burst as data begins again; the far user reading
 *     nothing for 30 s, with and without a burst just before: never;
 *   - two asked for at most, forgotten after a minute without losses. */
#include <stdint.h>
#include <string.h>
#include "v42.h"
#include "test.h"

#define DELAY_MAX 8192
static v42ec_t A, B;
static uint8_t qa[DELAY_MAX], qb[DELAY_MAX];   /* bits on their way to B, to A */
static uint32_t at, rnd;
static int rate, frac, delay, burst;            /* bit/s; bits left over; bits; ms of noise to come */
static int idle, noread;                        /* A's user sends nothing; B's reads nothing */
static int no_rej;                              /* B sends no REJ */
static double ber;                              /* in what A sends */
static uint32_t wa, wb;

static double rn(void) { rnd = rnd * 1664525u + 1013904223u; return (double)(rnd >> 8) / 16777216.0; }
static void put(v42ec_t *e, uint32_t *w)
{
    uint8_t o = (uint8_t)(*w * 7u + (*w >> 8));
    while (v42ec_write(e, &o, 1) == 1) { ++*w; o = (uint8_t)(*w * 7u + (*w >> 8)); }
}
static void ms(void)
{
    uint8_t b[256];
    int i, n = (rate + frac) / 1000;
    if (no_rej) B.l.lapm.rej_exc = 2;           /* as if both had gone out */
    frac = (rate + frac) % 1000;
    for (i = 0; i < n; i++, at++) {
        int a = v42ec_tx_bit(&A), c = v42ec_tx_bit(&B);
        if (burst > 0 ? rn() < 0.5 : ber > 0 && rn() < ber) a ^= 1;
        qa[at % DELAY_MAX] = (uint8_t)a; qb[at % DELAY_MAX] = (uint8_t)c;
        v42ec_rx_bit(&B, qa[(at - (uint32_t)delay) % DELAY_MAX]);
        v42ec_rx_bit(&A, qb[(at - (uint32_t)delay) % DELAY_MAX]);
    }
    if (burst > 0) burst--;
    v42ec_tick(&A, 1); v42ec_tick(&B, 1);
    if (!idle) put(&A, &wa);
    put(&B, &wb);
    while (v42ec_read(&A, b, sizeof b) > 0) ;
    while (!noread && v42ec_read(&B, b, sizeof b) > 0) ;
}
static void start(int bps, int mnp)
{
    v42ec_cfg_t ca, cb;
    int t;
    v42ec_cfg_default(&ca, 1); v42ec_cfg_default(&cb, 0);
    if (mnp) { cb.mnp.enable = 1; cb.t400_ms = V42EC_T400_ANS_MS; }
    v42ec_init(&A, &ca); v42ec_init(&B, &cb);
    if (mnp) { A.mnp_orig = V42EC_MNP_ORIG_DIRECT; A.t400 = 1; }
    rate = bps; frac = 0; delay = bps * 60 / 1000; at = DELAY_MAX; ber = 0; burst = no_rej = idle = noread = 0; wa = wb = 0; rnd = 1;
    memset(qa, 1, sizeof qa); memset(qb, 1, sizeof qb);
    CHECK_EQ_I(v42ec_set_rates(&A, bps, bps), 0); CHECK_EQ_I(v42ec_set_rates(&B, bps, bps), 0);
    for (t = 0; t < 20000 && (v42ec_state(&A) != V42EC_CONNECTED || v42ec_state(&B) != V42EC_CONNECTED); t++) ms();
    CHECK_EQ_I(v42ec_state(&A), V42EC_CONNECTED); CHECK_EQ_I(v42ec_state(&B), V42EC_CONNECTED);
    CHECK_EQ_I(A.protocol, mnp ? V42EC_PROTO_MNP : V42EC_PROTO_LAPM);
    for (t = 0; t < 5000; t++) ms();
}
/* ms until e wants a retrain, -1 not within max or the link gone */
static int wants(const v42ec_t *e, int max)
{
    int t;
    for (t = 1; t <= max && v42ec_state(&A) == V42EC_CONNECTED && v42ec_state(&B) == V42EC_CONNECTED; t++) {
        ms();
        if (v42ec_want_retrain(e)) return t;
    }
    return -1;
}

int main(void)
{
    static const int RATE[2] = { 33600, 2400 }, LEN[3] = { 20, 300, 1000 };
    static const double RARE[3] = { 0, 1e-5, 3e-5 };
    int t, u, i, j, mnp;

    for (mnp = 0; mnp < 2; mnp++)
        for (i = 0; i < 2; i++) {
            int max = i ? 400000 : 20000;
            start(RATE[i], mnp); ber = 1e-3;
            t = wants(&A, max);
            CHECK(t > 0);
            for (j = 0; j < 3; j++) {
                start(RATE[i], mnp); ber = RARE[j];
                u = wants(&A, 1200000);
                CHECK_EQ_I(u, -1); CHECK_EQ_I(v42ec_state(&A), V42EC_CONNECTED);
            }
            printf("  %s, %5d bit/s, a bit error rate of 1e-3: wanted after %d ms; 0, 1e-5, 3e-5: never\n",
                   mnp ? "MNP" : "LAPM", RATE[i], t);
        }
    start(33600, 0); ber = 1e-3;
    u = wants(&B, 30000);
    printf("  LAPM, 33600 bit/s, 1e-3: the receiving end after %d ms\n", u);
    CHECK(u > 0);

    start(33600, 0); ber = 1e-3; no_rej = 1;
    t = wants(&A, 20000);
    printf("  LAPM, 33600 bit/s, 1e-3, no REJ: after %d ms, REJs %lu, T401 %lu\n", t, A.l.lapm.rx_rej, A.l.lapm.t401_expiries);
    CHECK(t > 0); CHECK_EQ_I(A.l.lapm.rx_rej, 0);
    start(33600, 0); ber = 1e-5; no_rej = 1;
    CHECK_EQ_I(wants(&A, 1200000), -1); CHECK_EQ_I(A.l.lapm.rx_rej, 0);

    for (mnp = 0; mnp < 2; mnp++)
        for (i = 0; i < 3; i++) {
            start(33600, mnp);
            for (j = 0, t = -1; j < 10 && t < 0; j++) { burst = LEN[i]; t = wants(&A, 60000 + 37 * j); }
            start(33600, mnp);
            for (j = 0, u = -1; j < 10 && u < 0; j++) { burst = LEN[i]; u = wants(&B, 60000 + 37 * j); }
            CHECK_EQ_I(t, -1); CHECK_EQ_I(u, -1); CHECK_EQ_I(v42ec_state(&A), V42EC_CONNECTED);
        }

    for (mnp = 0; mnp < 2; mnp++)
        for (i = 0; i < 2; i++) {
            static const int BPS[2] = { 33600, 14400 };
            start(BPS[i], mnp); idle = 1;
            CHECK_EQ_I(wants(&A, 30000), -1);
            idle = 0; burst = 40; t = wants(&A, 20000);
            for (j = 0; j < 2; j++) {
                start(BPS[i], mnp); burst = j ? 40 : 0; if (j) (void)wants(&A, 40);
                noread = 1; u = wants(&A, 30000);
                noread = 0; if (u < 0) u = wants(&A, 20000);
                printf("  %s, %5d bit/s, 30 s without reading%s: wanted after %d ms; 30 s idle, then a loss: %d\n",
                       mnp ? "MNP" : "LAPM", BPS[i], j ? ", a loss before" : "", u, t);
                CHECK_EQ_I(u, -1);
            }
            CHECK_EQ_I(t, -1); CHECK_EQ_I(v42ec_state(&A), V42EC_CONNECTED);
        }

    start(33600, 0); ber = 1e-3;
    for (i = 0; i < 2; i++) { CHECK(wants(&A, 20000) > 0); v42ec_retrain_asked(&A, 1); CHECK(!v42ec_want_retrain(&A)); }
    CHECK_EQ_I(wants(&A, 30000), -1);
    if (v42ec_state(&A) == V42EC_CONNECTED) {
        ber = 0; (void)wants(&A, 80000);
        ber = 1e-3;
        CHECK(wants(&A, 20000) > 0);
    }
    T_REPORT("test_ec_loss");
}
