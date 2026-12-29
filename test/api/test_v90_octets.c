/* V.90's downstream read from the octets (v90m_v90_transparent) through
 * v90m_process_g711: our caller and our answerer with 20 ms of network each
 * way and nothing else between them, or a fault put into the downstream.
 *   - an exact path in either law, or one with every sign inverted: found
 *     transparent, no bit wrong;
 *   - the same path given as linear samples, and one with a robbed bit:
 *     not transparent, the call as ever;
 *   - one octet changed, a packet of 20 ms lost: the call goes on, no
 *     retrain;
 *   - a 3 dB pad from some moment on: one retrain, and the receiver decides
 *     from there;
 *   - a slip the host reports: the receiver decides, no retrain;
 *   - linear samples again, one octet changed every second, twenty of them:
 *     no retrain;
 *   - HDLC frames, and 1 to 800 octets lost or doubled that nobody reports:
 *     the frames come again within 250 ms, no retrain; an octet or a packet
 *     garbled moves nothing;
 *   - upstream: 33600 from the start, at several delays, and still after a
 *     renegotiation of either end, no bit wrong. */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"
#include "../sim/bert.h"
#include "../sim/g711.h"
#include "../v42/v42_hdlc.h"

#define NET 160                 /* octets each way */
enum { EXACT, LINEAR, INVERT, ROBBED, ONE, PACKET, PAD, SLIP, LINEAR_ONES };

typedef struct { v90m_t *m; bert_gen_t g; bert_chk_t k; } end_t;
static int get(void *u) { return bert_gen_bit(&((end_t *)u)->g); }
static void put(void *u, int b) { bert_chk_bit(&((end_t *)u)->k, b); }

static void end_init(end_t *e, v90m_role role, int alaw, uint32_t seed)
{
    v90m_cfg c;
    int err;
    memset(e, 0, sizeof *e);
    bert_gen_init(&e->g, seed); bert_chk_init(&e->k);
    v90m_cfg_default(&c);
    c.role = role; c.modulations = V90M_MOD_V90 | V90M_MOD_V34; c.alaw = alaw;
    c.getbit = get; c.putbit = put; c.user = e;
    e->m = v90m_create(&c, &err);
    CHECK(e->m != NULL);
}

static uint8_t pad(int alaw, uint8_t o)
{
    int16_t v = (int16_t)(v90m_g711_decode(alaw, o) * 724 / 1024);
    return v90m_g711_encode(alaw, v);
}

static void run(const char *name, int alaw, int kind, int transparent, int transparent_end, int retrains)
{
    static end_t a, b;
    static uint8_t dn[1024], up[NET];
    v90m_state sa, sb;
    v90m_stats st;
    long k, t = -1, from, bits, errs;
    int found = 0, clr;
    uint8_t oa, ob;
    end_init(&a, V90M_ROLE_ANSWER, alaw, 0x1234); end_init(&b, V90M_ROLE_ORIGINATE, alaw, 0x4321);
    if (!a.m || !b.m) return;
    memset(dn, alaw ? 0xD5 : 0xFF, sizeof dn); memset(up, alaw ? 0xD5 : 0xFF, NET);
    memset(&sb, 0, sizeof sb);
    for (k = 0; k < 8000L * 60; k++) {
        long d = t < 0 ? -1 : k - t - 16000;            /* from 2 s into data mode */
        uint8_t in = dn[(k + 1024 - NET - (kind == SLIP && d >= 0 ? 80 : 0)) % 1024];
        if (kind == INVERT) in ^= 0x80;
        if (kind == ROBBED && k % 6 == 2) in = alaw ? (uint8_t)(in & ~1) : (uint8_t)(in | 1);
        if (kind == ONE && d == 0) in ^= 0x7F;
        if (kind == LINEAR_ONES && d >= 0 && d < 160000 && d % 8000 == 0) in ^= (uint8_t)(0x55 + 11 * (d / 8000));
        if (kind == PACKET && d >= 0 && d < 160) in = alaw ? 0xD5 : 0xFF;
        if (kind == PAD && d >= 0) in = pad(alaw, in);
        v90m_process_g711(a.m, &up[k % NET], &oa, 1);
        if (kind == LINEAR || kind == LINEAR_ONES) {
            int16_t x = v90m_g711_decode(alaw, in);
            v90m_process_lin_rx(b.m, &x, &ob, 1);
        } else {
            if (kind == SLIP && d >= 0 && d < 80) {     /* 80 samples of silence put in */
                uint8_t q = alaw ? 0xD5 : 0xFF;
                if (d == 0) CHECK_EQ_I(v90m_line_slip(b.m, 80, (uint32_t)k), 0);
                in = q;
            }
            v90m_process_g711(b.m, &in, &ob, 1);
        }
        dn[k % 1024] = oa; up[k % NET] = ob;
        v90m_get_state(a.m, &sa); v90m_get_state(b.m, &sb);
        if (t < 0 && sa.moving && sb.moving) { t = k; found = v90m_v90_transparent(b.m); }
        if (sb.end != V90M_END_NONE || (t >= 0 && k > t + 8000L * 25)) { k++; break; }
    }
    clr = sb.end == V90M_END_NONE && v90m_v90_transparent(b.m);
    v90m_get_stats(b.m, &st);
    /* the last seconds: no bit wrong */
    from = k; bits = b.k.bits; errs = b.k.errs;
    if (sb.end == V90M_END_NONE)
        for (; k < from + 24000; k++) {
            uint8_t in = dn[(k + 1024 - NET - (kind == SLIP ? 80 : 0)) % 1024];
            if (kind == INVERT) in ^= 0x80;
            if (kind == ROBBED && k % 6 == 2) in = alaw ? (uint8_t)(in & ~1) : (uint8_t)(in | 1);
            if (kind == PAD) in = pad(alaw, in);
            v90m_process_g711(a.m, &up[k % NET], &oa, 1);
            if (kind == LINEAR || kind == LINEAR_ONES) { int16_t x = v90m_g711_decode(alaw, in); v90m_process_lin_rx(b.m, &x, &ob, 1); }
            else v90m_process_g711(b.m, &in, &ob, 1);
            dn[k % 1024] = oa; up[k % NET] = ob;
        }
    printf("  %-34s %s: data at %ld ms, transparent %d, at the end %d; down %d up %d; retrains %d; wrong in 25 s %ld, then %ld of %ld; up wrong %ld\n",
           name, alaw ? "A-law " : "mu-law", t / 8, found, clr, (int)sb.rx_bps, (int)sb.tx_bps, (int)st.retrains,
           errs, b.k.errs - errs, b.k.bits - bits, (long)a.k.errs);
    CHECK(t >= 0);
    CHECK_EQ_I(sb.end, V90M_END_NONE);
    CHECK_EQ_I(sb.modulation, V90M_CONN_V90);
    CHECK_EQ_I(found, transparent);
    CHECK_EQ_I(clr, transparent_end);
    CHECK_EQ_I((int)st.retrains, retrains);
    CHECK(b.k.bits - bits > 3 * 25000L && b.k.errs == errs);
    v90m_destroy(a.m); v90m_destroy(b.m);
}

/* ---- HDLC frames over a path that loses or doubles octets ---- */

#define RING 8192
typedef struct {
    v90m_t *m;
    v42hdlc_tx_t tx; v42hdlc_rx_t rx;
    uint32_t rnd;
    long now, last, gap, from;      /* octets; the longest time without a good frame since from */
    int moved;                      /* V90M_RULE_V90A_SLIP decisions */
} hd_t;

static int hd_get(void *u)
{
    hd_t *h = u;
    if (v42hdlc_tx_need_frame(&h->tx)) {
        uint8_t f[131];
        int i;
        for (i = 0; i < 131; i++) { h->rnd = h->rnd * 1664525u + 1013904223u; f[i] = (uint8_t)(h->rnd >> 24); }
        v42hdlc_tx_frame(&h->tx, f, 131, 0);
    }
    return v42hdlc_tx_bit(&h->tx);
}

static void hd_put(void *u, int b)
{
    hd_t *h = u;
    if (v42hdlc_rx_bit(&h->rx, b) <= 0) return;
    if (h->from && h->now - h->last > h->gap) h->gap = h->now - h->last;
    h->last = h->now;
}

static void hd_ev(void *u, v90m_event e)
{
    hd_t *h = u;
    v90m_decision d;
    if (e == V90M_EV_DECISION)
        while (v90m_get_decision(h->m, &d, sizeof d) > 0) if (d.rule == V90M_RULE_V90A_SLIP) h->moved++;
}

/* n octets lost (below 0) or doubled, or garbled octets in their place */
static void hdlc(int alaw, int n, int garbled, int move, uint32_t seed)
{
    static hd_t e[2];
    static uint8_t dn[RING], up[NET];
    v90m_state s[2];
    v90m_stats st;
    long k, t = -1, delay = 1000;
    int i, err;
    memset(e, 0, sizeof e); memset(dn, alaw ? 0xD5 : 0xFF, sizeof dn); memset(up, alaw ? 0xD5 : 0xFF, sizeof up);
    for (i = 0; i < 2; i++) {
        v90m_cfg c;
        v90m_cfg_default(&c);
        c.role = i ? V90M_ROLE_ORIGINATE : V90M_ROLE_ANSWER;
        c.modulations = V90M_MOD_V90 | V90M_MOD_V34; c.alaw = alaw; c.options = V90M_OPT_DECISION_EVENTS;
        c.getbit = hd_get; c.putbit = hd_put; c.on_event = hd_ev; c.user = &e[i];
        e[i].rnd = seed + (uint32_t)i; e[i].last = 1;
        v42hdlc_tx_init(&e[i].tx); v42hdlc_rx_init(&e[i].rx);
        e[i].m = v90m_create(&c, &err);
        CHECK(e[i].m != NULL);
        if (!e[i].m) return;
    }
    for (k = 0; k < 8000L * 60 && (t < 0 || k < t + 8000L * 6); k++) {
        long d = t < 0 ? -1 : k - t - 16000 - (long)(seed % 160);
        uint8_t in, oa, ob;
        if (d == 0 && !garbled) delay += n;
        in = dn[(k + RING - delay) % RING];
        if (d >= 0 && d < garbled) in ^= (uint8_t)(1 + (e[0].rnd >> 9) % 255);
        if (d == 0) { e[1].from = k; e[1].gap = 0; }
        e[0].now = e[1].now = k;
        v90m_process_g711(e[0].m, &up[k % NET], &oa, 1);
        v90m_process_g711(e[1].m, &in, &ob, 1);
        dn[k % RING] = oa; up[k % NET] = ob;
        v90m_get_state(e[0].m, &s[0]); v90m_get_state(e[1].m, &s[1]);
        if (t < 0 && s[0].moving && s[1].moving) t = k;
    }
    v90m_get_stats(e[1].m, &st);
    printf("  %s %d octets %s: longest %ld ms without a good frame, last %ld ms before the end; moved %d, retrains %d\n",
           alaw ? "A-law " : "mu-law", garbled ? garbled : n < 0 ? -n : n, garbled ? "garbled" : n < 0 ? "lost" : "doubled",
           e[1].gap / 8, (k - e[1].last) / 8, e[1].moved, (int)st.retrains);
    CHECK(t >= 0);
    CHECK(s[1].moving && v90m_v90_transparent(e[1].m));
    CHECK_EQ_I((int)st.retrains, 0);
    CHECK_EQ_I(e[1].moved, move);
    CHECK(e[1].from && e[1].gap <= 2000 && k - e[1].last <= 800);
    v90m_destroy(e[0].m); v90m_destroy(e[1].m);
}

/* ---- the upstream's rate ---- */

/* net octets each way; at 3 s of data the answerer renegotiates, at 6 s the caller; the end at 9 s */
static void upstream(int alaw, int net)
{
    static end_t e[2];
    static uint8_t q[2][512];
    v90m_state s[2];
    v90m_stats st;
    long k, t = -1;
    int i, first = 0, low = 0;
    end_init(&e[0], V90M_ROLE_ANSWER, alaw, 0x1234 + (uint32_t)net); end_init(&e[1], V90M_ROLE_ORIGINATE, alaw, 0x4321);
    if (!e[0].m || !e[1].m) return;
    memset(q, alaw ? 0xD5 : 0xFF, sizeof q);
    for (k = 0; k < 8000L * 40 && (t < 0 || k < t + 72000); k++) {
        uint8_t o[2];
        for (i = 0; i < 2; i++) { v90m_process_g711(e[i].m, &q[!i][(k + 512 - net) % 512], &o[i], 1); v90m_get_state(e[i].m, &s[i]); }
        q[0][k % 512] = o[0]; q[1][k % 512] = o[1];
        if (t < 0 && s[0].moving && s[1].moving) { t = k; first = (int)s[0].rx_bps; low = first; }
        if (t >= 0 && s[0].moving && (int)s[0].rx_bps < low) low = (int)s[0].rx_bps;
        if (t >= 0 && k == t + 24000) CHECK_EQ_I(v90m_renegotiate(e[0].m), 0);
        if (t >= 0 && k == t + 48000) CHECK_EQ_I(v90m_renegotiate(e[1].m), 0);
    }
    v90m_get_stats(e[0].m, &st);
    printf("  %s %3d octets: up %d, lowest %d; renegotiations %d, retrains %d; wrong %ld of %ld\n", alaw ? "A-law " : "mu-law", net, first, low,
           (int)st.renegotiations, (int)st.retrains, (long)e[0].k.errs, (long)e[0].k.bits);
    CHECK_EQ_I(first, 33600); CHECK_EQ_I(low, 33600);
    CHECK_EQ_I((int)st.retrains, 0);
    CHECK(s[0].moving && e[0].k.bits > 7 * 33600L && e[0].k.errs == 0);
    v90m_destroy(e[0].m); v90m_destroy(e[1].m);
}

int main(void)
{
    static const int N[] = { -160, 160, 1, -1, 2, 3, -320, 80, -800, 6, -240 };
    int l;
    printf("V.90's downstream read from the octets\n");
    for (l = 0; l < 2; l++) {
        run("exact", l, EXACT, 1, 1, 0);
        run("exact, given as linear samples", l, LINEAR, 0, 0, 0);
        run("every sign inverted", l, INVERT, 1, 1, 0);
        run("a robbed bit", l, ROBBED, 0, 0, 0);
        run("one octet changed", l, ONE, 1, 1, 0);
        run("a packet of 20 ms lost", l, PACKET, 1, 1, 0);
        run("a 3 dB pad from 2 s on", l, PAD, 1, 0, 1);
        run("80 samples put in, reported", l, SLIP, 1, 0, 0);
        run("linear, one octet a second changed", l, LINEAR_ONES, 0, 0, 0);
    }
    printf("HDLC frames, octets lost or doubled\n");
    for (l = 0; l < 2; l++) {
        unsigned i;
        for (i = 0; i < sizeof N / sizeof N[0]; i++) hdlc(l, N[i], 0, N[i] % 6 != 0, 77u + 13 * i);
        hdlc(l, 0, 1, 0, 5); hdlc(l, 0, 160, 0, 6);
    }
    printf("the upstream's rate\n");
    for (l = 0; l < 2; l++) {
        static const int D[] = { 1, 40, 97, 333 };
        unsigned i;
        for (i = 0; i < sizeof D / sizeof D[0]; i++) upstream(l, D[i]);
    }
    T_REPORT("v90_octets");
}
