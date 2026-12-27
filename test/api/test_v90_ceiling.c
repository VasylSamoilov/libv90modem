/* V.90 under a ceiling, octets on the line: the caller's constellations carry
 * less power the lower the rate, down to 20 dB under training's. Its watch
 * for a lost signal must take that for data, and must still find a downstream
 * that is gone. Both laws, 28000 to 56000 bit/s, 20 s of data each; V.92 at
 * its lowest; and the rate brought down inside the call. Linked with the
 * development archive, for that renegotiation. */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"
#include "../../api/v90modem_priv.h"

static cp_end_t A, B;
static uint8_t to_a[64], to_b[64];
static unsigned at;

static void run(long n, int alaw, int gone)
{
    while (n-- > 0) {
        uint8_t a, b, silent = alaw ? 0xD5 : 0xFF;
        v90m_process_g711(A.m, &to_a[at & 63], &a, 1);
        v90m_process_g711(B.m, gone ? &silent : &to_b[at & 63], &b, 1);
        to_b[at & 63] = a; to_a[at & 63] = b; at++;
    }
}

static int start(int alaw, int cap, unsigned mods)
{
    v90m_state a, b;
    v90m_cfg c;
    int i;
    long k;
    memset(&A, 0, sizeof A); memset(&B, 0, sizeof B);
    memset(to_a, alaw ? 0xD5 : 0xFF, sizeof to_a); memset(to_b, alaw ? 0xD5 : 0xFF, sizeof to_b);
    at = 0;
    if (cp_end_init(&A, V90M_ROLE_ANSWER, mods, 0x1234, alaw)
        || cp_end_init(&B, V90M_ROLE_ORIGINATE, mods, 0x4321, alaw)) return -1;
    for (i = 0; i < 2; i++) {
        v90m_cfg_default(&c);
        c.role = i ? V90M_ROLE_ORIGINATE : V90M_ROLE_ANSWER;
        c.modulations = mods; c.alaw = alaw; c.getbit = cp_get; c.putbit = cp_put;
        c.user = i ? &B : &A;
        if (i) c.max_up_bps = cap; else c.max_down_bps = cap;
        if (v90m_reset(i ? B.m : A.m, &c) != V90M_OK) return -1;
    }
    for (k = 0; k < 8000L * 40; k += 8) {
        run(8, alaw, 0);
        v90m_get_state(A.m, &a); v90m_get_state(B.m, &b);
        if (a.moving && b.moving) return 0;
    }
    return -1;
}

#define V90 (V90M_MOD_V90 | V90M_MOD_V34)
/* 10 s without a wrong bit or a restart */
static void ten(const char *what, int alaw, int bps)
{
    v90m_stats a, b, a0, b0;
    cp_ber_t ea = cp_ber(&A), eb = cp_ber(&B);
    v90m_state s;
    v90m_get_stats(A.m, &a0); v90m_get_stats(B.m, &b0);
    run(8000L * 10, alaw, 0);
    v90m_get_stats(A.m, &a); v90m_get_stats(B.m, &b); v90m_get_state(B.m, &s);
    printf("  %c-law %s: %s at %d bit/s, retrains %d, wrong bits %ld\n", alaw ? 'A' : 'u', what, v90m_conn_name(s.modulation), s.rx_bps,
           (int)(a.retrains + b.retrains - a0.retrains - b0.retrains), (long)(cp_ber_since(&A, ea).errs + cp_ber_since(&B, eb).errs));
    CHECK_EQ_I(s.rx_bps, bps); CHECK(s.moving);
    CHECK_EQ_I((int)(a.retrains + b.retrains + a.renegotiations + b.renegotiations), (int)(a0.retrains + b0.retrains + a0.renegotiations + b0.renegotiations));
    CHECK_EQ_I((int)(cp_ber_since(&A, ea).errs + cp_ber_since(&B, eb).errs), 0);
    CHECK(cp_ber_since(&B, eb).bits > 9L * bps);
}

int main(void)
{
    static const int CAP[] = { 28000, 33333, 34666, 37333, 41333, 46666, 56000 };
    v90m_stats a, b;
    v90m_state s;
    int l, i;
    for (l = 0; l < 2; l++)
        for (i = 0; i < 7; i++) {
            long k;
            CHECK_EQ_I(start(l, CAP[i], V90), 0);
            v90m_get_state(B.m, &s);
            CHECK_EQ_I(s.modulation, V90M_CONN_V90);
            CHECK_EQ_I(s.rx_bps, CAP[i]);
            run(8000L * 20, l, 0);
            v90m_get_stats(A.m, &a); v90m_get_stats(B.m, &b); v90m_get_state(B.m, &s);
            CHECK_EQ_I((int)(a.retrains + b.retrains + a.renegotiations + b.renegotiations), 0);
            CHECK_EQ_I((int)(cp_ber(&A).errs + cp_ber(&B).errs), 0);
            CHECK(cp_ber(&B).bits > 19L * CAP[i]);
            for (k = 0; k < 16000 && s.moving; k += 8) { run(8, l, 1); v90m_get_state(B.m, &s); }
            printf("  %c-law %d: 20 s, retrains %d, wrong bits %ld; downstream gone, noticed after %ld ms\n", l ? 'A' : 'u', CAP[i],
                   (int)(a.retrains + b.retrains), (long)(cp_ber(&A).errs + cp_ber(&B).errs), k / 8);
            CHECK(!s.moving);
            v90m_destroy(A.m); v90m_destroy(B.m);
        }
    for (l = 0; l < 2; l++)
        for (i = 0; i < 2; i++) {
            unsigned mods = i ? V90 | V90M_MOD_V92 : V90;
            CHECK_EQ_I(start(l, 28000, mods), 0);
            ten("from the start", l, 28000);
            v90m_destroy(A.m); v90m_destroy(B.m);
            CHECK_EQ_I(start(l, 0, mods), 0);
            run(16000, l, 0);
            CHECK_EQ_I(orig_renegotiate(v90m__orig(B.m), 30666), 0);
            run(8000L * 6, l, 0);       /* V.92 takes up to 4.4 s for it */
            ten("in the call", l, 30666);
            v90m_destroy(A.m); v90m_destroy(B.m);
        }
    T_REPORT("v90_ceiling");
}
