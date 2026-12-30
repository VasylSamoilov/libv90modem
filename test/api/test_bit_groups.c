/* v90m_set_bit_groups against the bit callbacks: the same V.34 call twice, a
 * modem with V.42 at each end, one of the calls with groups of bits. Through a
 * renegotiation, a retrain, a packet of the line repeated and a cleardown
 * every sample sent and every octet received must be the same, and in the
 * second call no bit may go by the bit callbacks. */
#include <stdint.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"

#define FS 8000
#define PKT 160                 /* the repeated packet, samples */

typedef struct {
    v90m_t *m;
    v90m_ec_t *ec;
    int up;
    long bit_calls, group_calls, group_bits;
    int retrain_in;             /* bits from now at which the callback asks for a retrain, 0 none */
    uint8_t data;               /* the next octet to write */
} end_t;
static end_t E[2][2];           /* [bits, groups][answering, calling] */

/* the line, blocks of 8 samples: line[g][s] what end s of call g hears */
static uint8_t line[2][2][PKT];
static int same_line, same_data;
static long octets[2];
static long now, drop_at = -1;  /* samples since begin(); from when on the caller hears 6 % less, -1 never */

static int getbit(void *u) { end_t *e = u; e->bit_calls++; return e->up ? v90m_ec_tx_bit(e->ec) : 1; }
static void putbit(void *u, int bit) { end_t *e = u; e->bit_calls++; if (e->up) v90m_ec_rx_bit(e->ec, bit); }
static uint32_t getbits(void *u, int n)
{
    end_t *e = u;
    CHECK(n >= 1 && n <= 32);
    e->group_calls++; e->group_bits += n;
    return e->up ? v90m_ec_tx_bits(e->ec, n) : 0xFFFFFFFFu;     /* the bits above n are ignored */
}
static void putbits(void *u, uint32_t bits, int n)
{
    end_t *e = u;
    CHECK(n >= 1 && n <= 32);
    if (n < 32) CHECK_EQ_I(bits >> n, 0);
    e->group_calls++; e->group_bits += n;
    if (e->up) v90m_ec_rx_bits(e->ec, bits, n);
    if (e->retrain_in > 0 && (e->retrain_in -= n) <= 0) { e->retrain_in = 0; CHECK_EQ_I(v90m_retrain(e->m), V90M_OK); }
}
static void on_event(void *u, v90m_event ev)
{
    end_t *e = u;
    if (ev == V90M_EV_CONNECTED) e->up = 1;
    else if (ev == V90M_EV_DATA_STOPPED) v90m_ec_line_stopped(e->ec);
    else if (ev == V90M_EV_DATA_MOVING) v90m_ec_line_restored(e->ec);
}

static void cfg_of(v90m_cfg *c, int call, end_t *e)
{
    v90m_cfg_default(c);
    c->role = call ? V90M_ROLE_ORIGINATE : V90M_ROLE_ANSWER;
    c->modulations = V90M_MOD_V34;
    c->getbit = getbit; c->putbit = putbit; c->on_event = on_event; c->user = e;
}

static void begin(void)
{
    int g, s, err;
    memset(E, 0, sizeof E);
    memset(line, 0xFF, sizeof line);
    now = 0; drop_at = -1; same_line = same_data = 1;
    for (g = 0; g < 2; g++)
        for (s = 0; s < 2; s++) {
            end_t *e = &E[g][s];
            v90m_cfg c;
            v90m_ec_cfg ec;
            cfg_of(&c, s, e);
            v90m_ec_cfg_default(&ec, s);
            e->m = v90m_create(&c, &err);
            e->ec = v90m_ec_create(&ec, &err);
            CHECK(e->m && e->ec);
            if (!e->m || !e->ec) exit(1);
            if (g) CHECK_EQ_I(v90m_set_bit_groups(e->m, getbits, putbits), V90M_OK);
        }
}

static void finish(void)
{
    int g, s;
    for (g = 0; g < 2; g++) for (s = 0; s < 2; s++) { v90m_destroy(E[g][s].m); v90m_ec_destroy(E[g][s].ec); }
}

/* n samples; repeat: what is heard is the PKT samples before them once more */
static void run(long n, int repeat)
{
    long k;
    int g, s, i;
    for (k = 0; k < n; k += 8, now += 8) {
        long at = now % PKT;
        uint8_t tx[2][2][8], d[2][64];
        size_t len[2];
        for (g = 0; g < 2; g++) for (s = 0; s < 2; s++) v90m_process_g711(E[g][s].m, &line[g][s][at], tx[g][s], 8);
        if (memcmp(tx[0], tx[1], sizeof tx[0]) != 0) same_line = 0;
        if (!repeat) for (g = 0; g < 2; g++) for (s = 0; s < 2; s++) {
            memcpy(&line[g][s][at], tx[g][!s], 8);
            if (s && drop_at >= 0 && now >= drop_at)
                for (i = 0; i < 8; i++) line[g][s][at + i] = v90m_g711_encode(0, (int16_t)(v90m_g711_decode(0, tx[g][0][i]) * 94 / 100));
        }
        for (s = 0; s < 2; s++) {
            for (g = 0; g < 2; g++) {
                end_t *e = &E[g][s];
                v90m_ec_tick(e->ec, 1);
                if (k % 64 == 0 && e->up) {
                    for (i = 0; i < 24; i++) d[g][i] = (uint8_t)(e->data + (i & 3 ? 0 : 0xF8));
                    e->data++;
                    v90m_ec_write(e->ec, d[g], 24);
                }
                len[g] = v90m_ec_read(e->ec, d[g], sizeof d[g]);
            }
            if (len[0] != len[1] || memcmp(d[0], d[1], len[0]) != 0) same_data = 0;
            octets[s] += (long)len[0];
        }
    }
}

static int moving(void)
{
    v90m_state a, b;
    v90m_get_state(E[1][0].m, &a); v90m_get_state(E[1][1].m, &b);
    return a.moving && b.moving;
}
static int wait_data(int s)
{
    int i;
    for (i = 0; i < s * 50 && !moving(); i++) run(PKT, 0);
    return moving();
}

static void report(const char *what)
{
    v90m_state st;
    int s;
    v90m_get_state(E[1][0].m, &st);
    printf("  %s: %d/%d bit/s, octets %ld %ld; samples %s, data %s\n", what, st.tx_bps, st.rx_bps, octets[0], octets[1],
           same_line ? "the same" : "DIFFER", same_data ? "the same" : "DIFFER");
    CHECK(same_line); CHECK(same_data);
    CHECK(octets[0] > 1000 && octets[1] > 1000);
    for (s = 0; s < 2; s++) {
        CHECK_EQ_I(E[1][s].bit_calls, 0);
        CHECK_EQ_I(E[0][s].group_calls, 0);
        CHECK_EQ_I(E[1][s].group_bits, E[0][s].bit_calls);
    }
    octets[0] = octets[1] = 0;
}

int main(void)
{
    v90m_cfg c;
    v90m_state st;
    long was, data_at;
    int g, s, i;

    CHECK_EQ_I(v90m_set_bit_groups(NULL, getbits, putbits), V90M_EINVAL);
    begin();
    CHECK(wait_data(20)); data_at = now; run(4 * FS, 0);
    report("start-up");
    for (g = 0; g < 2; g++) CHECK_EQ_I(v90m_renegotiate(E[g][0].m), V90M_OK);
    run(PKT, 0); CHECK(!moving());
    CHECK(wait_data(10)); run(2 * FS, 0);
    report("renegotiation");
    run(PKT, 1); run(FS, 0);
    run(PKT, 1); run(FS, 0);
    CHECK(wait_data(20)); run(2 * FS, 0);
    report("repeated packets");
    for (g = 0; g < 2; g++) CHECK_EQ_I(v90m_retrain(E[g][1].m), V90M_OK);
    run(PKT, 0); CHECK(!moving());
    CHECK(wait_data(20)); run(2 * FS, 0);
    report("retrain");

    /* one direction by groups, the other bit by bit */
    was = E[1][0].bit_calls;
    CHECK_EQ_I(v90m_set_bit_groups(E[1][0].m, NULL, putbits), V90M_OK);
    CHECK_EQ_I(v90m_set_bit_groups(E[1][1].m, getbits, NULL), V90M_OK);
    run(2 * FS, 0);
    printf("  one direction by groups: samples %s, data %s\n", same_line ? "the same" : "DIFFER", same_data ? "the same" : "DIFFER");
    CHECK(same_line); CHECK(same_data); CHECK(E[1][0].bit_calls > was);
    for (g = 0; g < 2; g++) CHECK_EQ_I(v90m_cleardown(E[g][0].m), V90M_OK);
    run(4 * FS, 0);
    v90m_get_state(E[1][1].m, &st);
    CHECK_EQ_I(st.end, V90M_END_CLEARDOWN_FAR);
    CHECK(same_line); CHECK(same_data);

    /* reset: bit by bit again */
    for (g = 0; g < 2; g++) for (s = 0; s < 2; s++) {
        end_t *e = &E[g][s];
        cfg_of(&c, s, e);
        CHECK_EQ_I(v90m_reset(e->m, &c), V90M_OK);
        e->up = 0; e->bit_calls = e->group_calls = 0;
    }
    memset(line, 0xFF, sizeof line);
    CHECK(wait_data(20)); run(FS / 2, 0);
    CHECK(same_line);
    for (s = 0; s < 2; s++) { CHECK_EQ_I(E[1][s].group_calls, 0); CHECK_EQ_I(E[1][s].bit_calls, E[0][s].bit_calls); }

    /* a retrain asked for in putbits */
    CHECK_EQ_I(v90m_set_bit_groups(E[1][0].m, getbits, putbits), V90M_OK);
    E[1][0].retrain_in = 5000;
    run(FS / 2, 0);
    v90m_get_state(E[1][0].m, &st);
    CHECK_EQ_I(st.moving, 0);
    CHECK(wait_data(20));
    finish();

    /* a caller whose level drops just before data mode: the decoder is
     * started again on B1's first symbols with the gain put right */
    for (i = 0; i < 24; i++) {
        begin();
        drop_at = data_at - 80 * i;
        if (!wait_data(20)) { CHECK(0); break; }
        run(FS / 2, 0);
        for (s = 0; s < 2; s++) CHECK_EQ_I(E[1][s].bit_calls, 0);
        CHECK(same_line); CHECK(same_data);
        finish();
    }
    printf("  level drops before data mode: samples %s, data %s\n", same_line ? "the same" : "DIFFER", same_data ? "the same" : "DIFFER");
    T_REPORT("test_bit_groups");
}
