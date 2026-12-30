/* The endpoint's group functions (v42ec_tx_bits, v42ec_rx_bits) against its
 * bit functions. Two calls run side by side on the same data, line errors and
 * ticks: one by bits alone, the other by groups of random length with bit
 * calls mixed in. Every group must carry the same bits, and the endpoints
 * must hold the same state after it. */
#include <stdint.h>
#include <string.h>
#include "v42.h"
#include "test.h"

static v42ec_t e[2][2];             /* [bits, groups][calling, answering] */
static uint32_t rs;
static uint32_t rnd(void) { rs = rs * 1664525u + 1013904223u; return rs >> 8; }

/* the whole endpoint but for the addresses of its own buffers */
static int same(int side)
{
    static v42ec_t a, b;
    a = e[0][side]; b = e[1][side];
    a.txr.buf = a.rxr.buf = b.txr.buf = b.rxr.buf = NULL;
    return memcmp(&a, &b, sizeof a) == 0;
}

/* n line bits from one side to the other in both calls */
static void line(int from, int n, uint32_t errors)
{
    int to = !from, i, k;
    uint32_t w = 0, v = 0;
    for (i = 0; i < n; i++) w |= (uint32_t)v42ec_tx_bit(&e[0][from]) << i;
    for (i = 0; i < n; i += k) {
        k = 1 + (int)(rnd() % (unsigned)(n - i));
        if (rnd() % 8 == 0) { k = 1; v |= (uint32_t)v42ec_tx_bit(&e[1][from]) << i; }
        else v |= v42ec_tx_bits(&e[1][from], k) << i;
    }
    CHECK(v == w);
    CHECK(same(from));
    w ^= errors;
    for (i = 0; i < n; i++) v42ec_rx_bit(&e[0][to], (int)(w >> i) & 1);
    for (i = 0; i < n; i += k) {
        k = 1 + (int)(rnd() % (unsigned)(n - i));
        if (rnd() % 8 == 0) { k = 1; v42ec_rx_bit(&e[1][to], (int)(w >> i) & 1); }
        else v42ec_rx_bits(&e[1][to], w >> i, k);
    }
    CHECK(same(to));
}

enum { NONE, V42BIS, V44, FCS32, MNP, NO_DETECT, PLAIN };

static void call(int kind, int errors, uint32_t seed)
{
    static const char *const NAME[] = { "no compression", "V.42bis", "V.44", "FCS-32", "MNP", "no detection", "start-stop" };
    v42ec_cfg_t c[2];
    long groups, got = 0;
    int i, g, connected = 0;
    rs = seed;
    for (i = 0; i < 2; i++) {
        v42ec_cfg_default(&c[i], !i);
        c[i].lapm.comp_tx = c[i].lapm.comp_rx = kind == V42BIS;
        c[i].lapm.v44_tx = c[i].lapm.v44_rx = kind == V44;
        c[i].lapm.fcs32 = kind == FCS32;
        if (kind == NO_DETECT) c[i].detect = 0;
        if (kind == MNP) { c[i].mnp.enable = 1; c[i].t400_ms = V42EC_T400_ANS_MS; }
    }
    if (kind == PLAIN) c[0].t400_ms = c[1].t400_ms = 50;
    memset(e, 0, sizeof e);
    for (g = 0; g < 2; g++) {
        for (i = 0; i < 2; i++) { v42ec_init(&e[g][i], &c[i]); v42ec_set_rates(&e[g][i], 33600, 33600); }
        if (kind == MNP) { e[g][0].mnp_orig = V42EC_MNP_ORIG_DIRECT; e[g][0].t400 = 1; }
    }
    for (groups = 0; groups < 20000; groups++) {
        int n = 1 + (int)(rnd() % 32), idle = groups / 1000 % 4 == 3;
        uint32_t bad[2] = { 0, 0 };
        for (i = 0; i < 2; i++) {
            if (errors && rnd() % 400 == 0) bad[i] = 1u << (rnd() % 32);
            if (errors && rnd() % 6000 == 0) bad[i] = rnd() << 8 ^ rnd();
            if (kind == PLAIN && groups < 1000) bad[i] = rnd() << 8 ^ rnd();
        }
        line(0, n, bad[0]); line(1, n, bad[1]);
        for (i = 0; i < 2; i++) {
            uint8_t d[200], r[2][300];
            size_t len = rnd() % sizeof d, m[2], k;
            int same_char = (int)(rnd() % 3);
            if (!idle && rnd() % 12 == 0) {
                for (k = 0; k < len; k++) d[k] = (uint8_t)(same_char == 0 ? 0xFF : same_char == 1 ? 'a' + rnd() % 4 : rnd());
                CHECK_EQ_I(v42ec_write(&e[0][i], d, len), v42ec_write(&e[1][i], d, len));
            }
            if (rnd() % 5000 == 0) for (g = 0; g < 2; g++) v42ec_send_break(&e[g][i], 1, 10);
            if (rnd() % 8000 == 0) for (g = 0; g < 2; g++) v42ec_line_stopped(&e[g][i]);
            if (e[0][i].stopped && rnd() % 100 == 0) for (g = 0; g < 2; g++) v42ec_line_restored(&e[g][i]);
            if (rnd() % 10 == 0) {
                for (g = 0; g < 2; g++) {
                    int opt, len10;
                    m[g] = v42ec_read(&e[g][i], r[g], sizeof r[0]);
                    (void)v42ec_get_break(&e[g][i], &opt, &len10);
                }
                CHECK_EQ_I(m[0], m[1]);
                CHECK(m[0] == m[1] && memcmp(r[0], r[1], m[0]) == 0);
                got += (long)m[0];
            }
            if (rnd() % 2 == 0) for (g = 0; g < 2; g++) v42ec_tick(&e[g][i], 1);
            if (groups == 19000 && i == 0) for (g = 0; g < 2; g++) v42ec_release(&e[g][i]);
            CHECK(same(i));
        }
        if (v42ec_state(&e[0][0]) == V42EC_CONNECTED) connected = 1;
        if (t_fails) break;
    }
    printf("  %s, %s errors: %s, protocol %d, compression %d, %ld octets\n", NAME[kind], errors ? "with" : "no",
           connected ? "connected" : "not connected", e[0][0].protocol, e[0][0].comp_alg, got);
    CHECK(got > 1000);
    CHECK_EQ_I(connected, kind != PLAIN);
}

int main(void)
{
    int kind, errors;
    for (errors = 0; errors < 2; errors++)
        for (kind = NONE; kind <= PLAIN; kind++) call(kind, errors, 1u + 100u * (uint32_t)kind + (uint32_t)errors);
    T_REPORT("test_ec_groups");
}
