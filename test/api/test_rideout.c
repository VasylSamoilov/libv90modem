/* Riding out a missing packet in data mode. A packet bearer's jitter buffer
 * that runs dry plays fill where a packet should be: zero, or comfort
 * noise. Another softmodem's V.32bis receiver dropped its carrier on one
 * such 20 ms frame and retrained into a training the far modem never sent
 * (the call lost); it was fixed by holding carrier for up to 60 ms in data
 * mode (V.32bis 3.1: circuit 109's thresholds do not apply in data).
 *
 * Here two of this library's modems (test/callpair.h: the public API both
 * ends, each sending the O.150 2^15 - 1 sequence and checking the other's)
 * meet 10, 20, 40 and 60 ms of fill 2 s into data mode, heard by the
 * answerer or by the caller, in V.32bis, V.22bis, V.34 and V.90, in two
 * forms:
 *   lost  the packets' audio replaced by the fill, the timing kept (the
 *         late packet thrown away, or an RTP loss);
 *   late  the fill inserted and the late packet played after it: the rest
 *         of the stream that much later (a buffer that waits for it, the
 *         case of the report above).
 * Expected: the carrier held and the call goes on, possibly with a retrain
 * or a renegotiation and the bits of the gap lost; and 12 s on, 2 s of data
 * with no error. Each case prints what the receiver did (data stopped, for
 * how long, retrains, renegotiations, the bits lost) and the verdict:
 *   held        data never stopped, error free again
 *   recovered   a retrain or renegotiation, error free again
 *   GARBLED     the call up, data moving, but the last 2 s not error free
 *               (nothing noticed it)
 *   LOST        the call ended
 * The cases that fail today are listed (XFAIL, docs/limits.md "A packet
 * bearer's faults"); the check is that each case does what the list says,
 * so that a fix shows as an unexpected pass. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"

typedef struct { const char *name; unsigned mods; v90m_conn conn; } mod_t;
static const mod_t MODS[] = {
    { "V.32bis", V90M_MOD_V32BIS, V90M_CONN_V32BIS },
    { "V.22bis", V90M_MOD_V22, V90M_CONN_V22BIS },
    { "V.34", V90M_MOD_V34 | V90M_MOD_V22, V90M_CONN_V34 },
    { "V.90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90 },
    { "V.92", V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V92 },     /* the long gaps alone */
    { "V.22", V90M_MOD_V22, V90M_CONN_V22 },                                   /* ... too */
};
#define NMODS ((int)(sizeof MODS / sizeof MODS[0]))
enum { LOST, LATE };
enum { HELD, RECOVERED, GARBLED, ENDED };
static const char *const VERDICT[] = { "held", "recovered", "GARBLED", "LOST" };

/* the cases that fail today: modulation, who hears, form, ms, fill. None
 * since 0.7.7's frame watch: the fourteen V.34 and V.90 late-packet cases
 * (Bug A) listed here before it now recover by a retrain */
static const char *const XFAIL[] = {
    NULL,
};

static int is_xfail(const char *key)
{
    size_t i;
    for (i = 0; i < sizeof XFAIL / sizeof XFAIL[0]; i++) if (XFAIL[i] && !strcmp(XFAIL[i], key)) return 1;
    return 0;
}

static int tally[NMODS][4];

/* the gateway's hybrid: the answerer's own signal back at this gain (0: none).
 * A silence of the bearer takes it away with the caller's, and the echo
 * canceller then makes a signal of our own out of nothing */
static double hybrid;

static void one(int mi, int hears, int form, int ms, int fill)
{
    static cpair_t p;
    const mod_t *m = &MODS[mi];
    bearer_cfg bc;
    impair_t *st;
    cp_end_t *e;
    cp_ber_t t0, mid, tail;
    v90m_stats sa, sb;
    long k_end;
    int verdict, xf, pass;
    char key[64];

    bearer_cfg_clear(&bc);
    bc.echo_b = hybrid; bc.echo_b_delay = 24;
    cp_hdlc = m->conn == V90M_CONN_V92;
    if (cp_init(&p, m->mods, m->mods, m->conn, &bc)) { CHECK(0); return; }
    if (m->conn == V90M_CONN_V22) CHECK_EQ_I(v90m_set_legacy(p.b.m, V90M_CONN_V22), V90M_OK);
    if (cp_to_data(&p, 8000L * 40)) { printf("  %s: no data mode\n", m->name); CHECK(0); cp_free(&p); return; }
    k_end = p.k + 8000L * 2;
    while (p.k < k_end) cp_step(&p);
    st = hears ? &p.line.ab : &p.line.ba;
    e = hears ? &p.b : &p.a;
    st->c.fill = fill ? IMP_FILL_NOISE : IMP_FILL_ZERO;
    if (form == LOST) { st->c.loss_at = st->n; st->c.loss_n = ms / 10; }
    else { st->c.late_at = st->n; st->c.late_len = ms * 8; }
    t0 = cp_ber(e);
    k_end = p.k + 8000L * (ms > 60 ? 20 : 12);     /* (V.92 after a long gap: a retrain, up to 13 s from its start) */
    while (p.k < k_end && cp_step(&p)) ;
    mid = cp_ber_since(e, t0);
    t0 = cp_ber(e);
    k_end = p.k + 8000L * 2;
    while (p.k < k_end && cp_step(&p)) ;
    tail = cp_ber_since(e, t0);
    v90m_get_stats(p.a.m, &sa); v90m_get_stats(p.b.m, &sb);

    if (p.a.s.end != V90M_END_NONE || p.b.s.end != V90M_END_NONE) verdict = ENDED;
    else if (tail.bits == 0 || tail.errs || tail.losses || tail.unlocked) verdict = GARBLED;
    else if (p.a.stops || p.b.stops || sa.retrains || sb.retrains || sa.renegotiations || sb.renegotiations) verdict = RECOVERED;
    else verdict = HELD;
    snprintf(key, sizeof key, "%s/%s/%s/%d/%s", m->name, hears ? "caller" : "answerer", form == LOST ? "lost" : "late", ms,
             fill ? "noise" : "zero");
    xf = is_xfail(key);
    /* a lost packet (no shift) is held by every modulation, with no
     * restart: zero fill or comfort noise alike (0.8.0 line E2: V.90's
     * calling receiver took comfort noise for a lost line and retrained) */
    pass = form == LOST && ms <= 60 ? verdict == HELD : verdict == HELD || verdict == RECOVERED;
    tally[mi][verdict]++;

    printf("  %-7s %-8s hears %2d ms %s, %-4s: data stopped %ldx (longest %ld ms), retrains %u, renegotiations %u;"
           " %ld bits unchecked, %ld wrong; last 2 s %ld bits, %ld wrong -> %s%s\n",
           m->name, hears ? "caller" : "answerer", ms, fill ? "noise" : "zero", form == LOST ? "lost" : "late",
           p.a.stops + p.b.stops, (p.a.held_max > p.b.held_max ? p.a.held_max : p.b.held_max) / 8,
           sa.retrains + sb.retrains, sa.renegotiations + sb.renegotiations,
           mid.unlocked + mid.burst, mid.errs, tail.bits, tail.errs + tail.unlocked, VERDICT[verdict],
           xf ? (pass ? " (UNEXPECTED PASS: take it off XFAIL)" : " (expected failure)") : "");
    CHECK(pass != xf);
    cp_free(&p);
}

/* one end silent for good (gone 0: the caller): the other's end, in time */
static void gone(int mi, int who)
{
    static cpair_t p;
    const mod_t *m = &MODS[mi];
    cp_end_t *e = who ? &p.b : &p.a;
    impair_t *st = who ? &p.line.ab : &p.line.ba;
    bearer_cfg bc;
    v90m_stats s0, s1;
    long k0, ms;
    bearer_cfg_clear(&bc);
    bc.echo_b = hybrid; bc.echo_b_delay = 24;
    if (cp_init(&p, m->mods, m->mods, m->conn, &bc)) { CHECK(0); return; }
    if (m->conn == V90M_CONN_V22) CHECK_EQ_I(v90m_set_legacy(p.b.m, V90M_CONN_V22), V90M_OK);
    if (cp_to_data(&p, 8000L * 40)) { CHECK(0); cp_free(&p); return; }
    for (k0 = p.k + 16000; p.k < k0; ) cp_step(&p);
    v90m_get_stats(e->m, &s0);
    st->c.loss_at = st->n; st->c.loss_n = 3000;
    while (p.k < k0 + 8000L * 20 && e->s.end == V90M_END_NONE) cp_step(&p);
    ms = (p.k - k0) / 8;
    printf("  %-7s the %s gone: end %d after %ld ms\n", m->name, who ? "answerer" : "caller", (int)e->s.end, ms);
    CHECK_EQ_I(e->s.end, V90M_END_LOST);
    CHECK(ms >= 2400 && ms <= 2700);
    /* the SNR kept is the line's, not that of the signal's fading end (V.22:
     * calls at 29 dB read 1 and 8 dB until 0.9.10) */
    v90m_get_stats(e->m, &s1);
    printf("          SNR %.1f dB before, %.1f dB after the end\n", s0.snr_db10 / 10.0, s1.snr_db10 / 10.0);
    /* (one reading: V.22bis on this clean line goes between 30 and 46 dB) */
    CHECK(s0.snr_db10 < 0 ? s1.snr_db10 < 0 : s1.snr_db10 >= 300 || s1.snr_db10 >= s0.snr_db10 - 30);
    cp_free(&p);
}

int main(void)
{
    static const int GAPS[] = { 10, 20, 40, 60 };
    static const int LONG[] = { 500, 1200, 2400 };
    int mi, hears, form, g, fill, v;
    printf("ride-out: a missing packet in data mode, the fill zero or comfort noise (-50 dBm0)\n");
    for (mi = 0; mi < 4; mi++)
        for (form = LOST; form <= LATE; form++)
            for (hears = 0; hears < 2; hears++)
                for (g = 0; g < 4; g++) {
#ifdef TEST_SHORT
                    if (GAPS[g] == 10 || GAPS[g] == 40) continue;
#endif
                    for (fill = 0; fill < 2; fill++) {
#ifdef TEST_SHORT
                        if (fill) continue;
#endif
                        one(mi, hears, form, GAPS[g], fill);
                    }
                }
    /* a stall of the bearer, heard by the answerer (0.9.9: over 467 ms ended
     * the call), and a caller who is gone: the end in 2.5 s, not much more */
    for (mi = 2; mi < 5; mi++) {
        for (form = LOST; form <= LATE; form++)
            for (g = 0; g < 3; g++) one(mi, 0, form, LONG[g], g & 1);
        gone(mi, 0);
    }
    /* V.32bis, V.22bis and V.22, at either end (0.9.10: 400 ms ended the call) */
    for (g = 0; g < 3; g++) {
        static const int SLOW[] = { 0, 1, 5 };
        mi = SLOW[g];
        for (hears = 0; hears < 2; hears++) {
            for (form = LOST; form <= LATE; form++)
                for (v = 0; v < 6; v++) one(mi, hears, form, LONG[v / 2], v & 1);
            gone(mi, hears);
        }
    }
    /* the answerer again, its echo gone with the caller's signal (0.9.10: the
     * canceller's leavings were taken for a caller: V.32bis never ended the
     * call, V.34 and V.90 after 16 s) */
    printf(" with the gateway's echo, 10 dB down\n");
    hybrid = 0.3;
    for (mi = 0; mi < 5; mi++) {
        if (mi == 1) continue;                  /* (V.22bis: no canceller) */
        for (v = 0; v < 6; v++) one(mi, 0, LOST, LONG[v / 2], v & 1);
        gone(mi, 0);
    }
    hybrid = 0;
    for (mi = 0; mi < NMODS; mi++) {
        printf("  %-7s:", MODS[mi].name);
        for (v = 0; v < 4; v++) printf(" %s %d%s", VERDICT[v], tally[mi][v], v < 3 ? "," : "\n");
    }
    T_REPORT("rideout");
}
