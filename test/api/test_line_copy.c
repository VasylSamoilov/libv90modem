/* A packet of the line that comes twice (modem/linecopy.h): added to the
 * stream, so that all after it comes later, or in the place of the next
 * packet. Two modems, octets between them, and both send numbered HDLC frames
 * without a pause, every second one as short as a supervisory frame. Nothing
 * that the copy holds may reach the host a second time: a number not above
 * the last is an old frame. 10, 20 and 30 ms, both laws, V.34 at 3429 and
 * 3200 symbols/s and V.90, the caller with octets and with linear samples, the
 * copy at many places of the data frames; then calls without a copy, which
 * may lose nothing, down to V.90's low rates. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"
#include "../../modem/linecopy.h"
#include "../../v42/v42_hdlc.h"
#include "../../v90/v90_pcm.h"

typedef struct {
    v90m_t *m;
    v42hdlc_tx_t tx;
    v42hdlc_rx_t rx;
    uint32_t next, last;    /* numbers sent and got */
    long good, old, lost, at_last;
    int  run;               /* frames are sent and judged */
    uint8_t q[65536];       /* the octets on their way to this end */
    uint32_t r, w;
} end_t;
static end_t A, B;
static long now;
static uint32_t options;     /* for both ends */
static int linear;           /* the caller hears linear samples, 1 dB down */
static int A_law;

static int get(void *u)
{
    end_t *e = u;
    if (e->run && v42hdlc_tx_need_frame(&e->tx)) {
        uint8_t f[64];
        int i, n = e->next & 1 ? 4 : 40;
        for (i = 4; i < n; i++) f[i] = (uint8_t)(e->next * 7 + (unsigned)i);
        for (i = 0; i < 4; i++) f[i] = (uint8_t)(e->next >> (8 * i));
        v42hdlc_tx_frame(&e->tx, f, n, 0);
        e->next++;
    }
    return v42hdlc_tx_bit(&e->tx);
}
static void put(void *u, int bit)
{
    end_t *e = u;
    uint32_t k;
    if (v42hdlc_rx_bit(&e->rx, bit) < 4 || !e->run) return;
    k = (uint32_t)e->rx.buf[0] | (uint32_t)e->rx.buf[1] << 8 | (uint32_t)e->rx.buf[2] << 16 | (uint32_t)e->rx.buf[3] << 24;
    if (e->good && k <= e->last) { e->old++; return; }
    if (e->good) e->lost += (long)(k - e->last - 1);
    e->last = k; e->good++; e->at_last = now;
}

static int open_end(end_t *e, v90m_role role, unsigned mods, int alaw, int down, int up)
{
    v90m_cfg c;
    int i;
    memset(e, 0, sizeof *e);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = mods; c.alaw = alaw; c.getbit = get; c.putbit = put; c.user = e;
    c.max_down_bps = down; c.max_up_bps = up; c.options = options;
    v42hdlc_tx_init(&e->tx); v42hdlc_rx_init(&e->rx);
    for (i = 0; i < 200; i++) e->q[e->w++] = alaw ? 0xD5 : 0xFF;
    return (e->m = v90m_create(&c, NULL)) ? 0 : -1;
}

/* n octets to the end e, one direction's packet of len again */
static void copy(end_t *e, int len, int in_place, int *skip)
{
    int i;
    for (i = 0; i < len; i++) { e->q[e->w & 65535] = e->q[(e->w - (uint32_t)len) & 65535]; e->w++; }
    if (in_place) *skip = len;
}

static void step(int *skip_a, int *skip_b)
{
    uint8_t a, b, ra = A.q[A.r++ & 65535], rb = B.q[B.r++ & 65535];
    v90m_process_g711(A.m, &ra, &a, 1);
    if (linear) {
        int16_t x = (int16_t)(v90_octet_linear(A_law, rb) * 9 / 10);
        v90m_process_lin_rx(B.m, &x, &b, 1);
    } else v90m_process_g711(B.m, &rb, &b, 1);
    if (*skip_b) --*skip_b; else B.q[B.w++ & 65535] = a;
    if (*skip_a) --*skip_a; else A.q[A.w++ & 65535] = b;
    now++;
}

/* a call to data mode and 1 s on: 0 */
static int start(unsigned mods, int alaw, int down)
{
    v90m_state a, b;
    int sa = 0, sb = 0, k;
    now = 0; A_law = alaw;
    if (open_end(&A, V90M_ROLE_ANSWER, mods, alaw, down, 0) || open_end(&B, V90M_ROLE_ORIGINATE, mods, alaw, 0, down)) return -1;
    do {
        step(&sa, &sb);
        v90m_get_state(A.m, &a); v90m_get_state(B.m, &b);
        if (now > 8000L * 60) return -1;
    } while (!a.moving || !b.moving);
    for (k = 0; k < 8000; k++) step(&sa, &sb);
    A.run = B.run = 1;
    for (k = 0; k < 8000; k++) step(&sa, &sb);
    A.lost = B.lost = 0;
    return 0;
}
static void stop(void) { v90m_destroy(A.m); v90m_destroy(B.m); }

static void one(const char *name, unsigned mods, int alaw, int len, int in_place, int n)
{
    int i, k, sa = 0, sb = 0, slow = 0, retrains;
    long old = 0, lost, worst = 0;
    v90m_stats s, t;
    if (start(mods, alaw, 0)) { CHECK(0 && "no start"); return; }
    for (i = 0; i < n; i++) {
        end_t *e = i & 1 ? &A : &B;
        long at;
        for (k = 0; k < 16000 + 37 * i; k++) step(&sa, &sb);
        copy(e, len, in_place, e == &A ? &sa : &sb);
        at = now;
        for (k = 0; k < 16000; k++) { long was = e->at_last; step(&sa, &sb); if (e->at_last != was && was - at < 4000 && e->at_last - was > worst) worst = e->at_last - was; }
        if (e->at_last < now - 800) slow++;
    }
    v90m_get_stats(A.m, &s); v90m_get_stats(B.m, &t);
    old = A.old + B.old; lost = A.lost + B.lost; retrains = (int)(s.retrains + t.retrains);
    printf("  %s%s%s %s-law, %2d ms %s, %d times: %ld old frames, %ld lost, at most %ld ms without a frame, retrains %d\n", name, options ? " 3200" : "", linear ? " linear" : "",
           alaw ? "A" : "u", len / 8, in_place ? "in place" : "added   ", n, old, lost, worst / 8, retrains);
    CHECK_EQ_I((int)old, 0);
    if (in_place) CHECK_EQ_I(slow, 0);      /* an added packet is a slip: up to 2 s to find the place again */
    stop();
}

static void clean(const char *name, unsigned mods, int alaw, int down, int sec)
{
    int sa = 0, sb = 0;
    long k;
    if (start(mods, alaw, down)) { CHECK(0 && "no start"); return; }
    for (k = 0; k < 8000L * sec; k++) step(&sa, &sb);
    printf("  %s %s-law, no copy, %d s, %d bit/s at most: %ld frames, %ld lost, %ld old\n", name, alaw ? "A" : "u", sec, down,
           A.good + B.good, A.lost + B.lost, A.old + B.old);
    CHECK_EQ_I((int)(A.lost + B.lost + A.old + B.old), 0);
    CHECK(A.good + B.good > 1000);
    stop();
}

/* linecopy_word is linecopy_bit for each of its bits */
static void words(void)
{
    static linecopy_t x, y;
    uint32_t r = 1;
    int i, j, bad = 0;
    for (i = 0; i < 20000; i++) {
        int n = 1 + i % 32;
        uint32_t w;
        r = r * 1664525u + 1013904223u;
        w = (r ^ r >> 15) & (0xFFFFFFFFu >> (32 - n));
        for (j = n - 1; j >= 0; j--) bad += linecopy_bit(&x, (int)(w >> j & 1)) != (int)(w >> j & 1);
        linecopy_word(&y, w, n);
        bad += x.bn != y.bn || x.now != y.now || memcmp(x.b, y.b, sizeof x.b) != 0;
        for (j = 0; j < 40; j++) bad += linecopy__bit(&x, x.bn - 1 - (uint32_t)j * 7) != linecopy__bit(&y, y.bn - 1 - (uint32_t)j * 7);
    }
    CHECK_EQ_I(bad, 0);
}

int main(int argc, char **argv)
{
    static const int LEN[] = { 80, 160, 240 }, LOW[] = { 0, 40000, 33333, 28000 };
    const unsigned v34 = V90M_MOD_V34, v90 = V90M_MOD_V34 | V90M_MOD_V90;
    int l, i, p, n = argc > 1 ? atoi(argv[1]) : 12;
    words();
    for (l = 0; l < 2; l++)
        for (p = 0; p < 2; p++)
            for (i = 0; i < 3; i++) {
                one("V.34", v34, l, LEN[i], p, n);
                one("V.90", v90, l, LEN[i], p, n);
            }
    for (l = 0; l < 2; l++) for (i = 0; i < 3; i++) one("V.92", v90 | V90M_MOD_V92, l, LEN[i], 1, n);
    options = V90M_OPT_V34_NO_3429;
    for (l = 0; l < 2; l++) one("V.34", v34, l, 160, 1, n);
    options = 0; linear = 1;
    for (l = 0; l < 2; l++)
        for (i = 0; i < 3; i++) one("V.90", v90, l, LEN[i], 1, n);
    clean("V.90 linear", v90, 0, 0, 30);
    linear = 0;
    for (l = 0; l < 2; l++) {
        clean("V.34", v34, l, 0, 30);
        for (i = 0; i < 4; i++) clean("V.90", v90, l, LOW[i], 30);
    }
    T_REPORT("line_copy");
}
