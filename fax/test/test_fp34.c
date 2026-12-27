/* The V.34 fax pump (fp34.h), two of them over the simulated line: V.8 and
 * its fallbacks, every symbol rate and data rate, both roles, impaired lines,
 * lost and late packets at every stage, the requests, and giving up. PPh is
 * held against V.34 10.2.4.5 by a transmitter of the test's own. */
#include <math.h>
#include <string.h>
#include "test.h"
#include "../fp34.h"
#include "../fpump.h"
#include "v32line.h"
#include "noise.h"
#include "../../modem/v8orig.h"
#include "../../modem/v8ans.h"

#define MS(n) ((n) * 8)
#define NB 4000                 /* bits a block, at least */
#define MAXB 40000
#ifdef TEST_SHORT
#define NREQ 2                  /* blocks in the calls with a request */
#else
#define NREQ 3
#endif

typedef struct {
    fp34_t p;
    int      source, blocks, pend, dead, cnt[8];
    int32_t  due, since, longest;   /* RETRAIN to CC_UP, samples */
    uint32_t lf, hist;          /* control channel: PRBS-7 sent; the last bits received */
    long     ccb, cce;
    int      hn, run, frozen, ng;
    uint8_t  eb[64];
} side_t;

typedef struct {                /* one call */
    v32line_cfg line;
    int src_calls, blocks, late, gap_ms, limit_s;
    fp34_cfg cfg, cfg2;         /* the source's, the recipient's */
    int cut_at[2], cut_n[2];    /* silence instead of the signal: [0] towards the caller, in samples */
    int hiss;                   /* ... or loud noise in its place */
    int slip_at[2], slip_n[2];  /* the delay changes by so much */
    int rates_at, rates, retrain_at, control_at, by_source;
    int down_rates;             /* the recipient asks for it inside its first PC_DOWN */
} call_t;

static side_t A, C;             /* answers, calls */
static struct { uint8_t sent[MAXB], got[MAXB]; int n, nb, ok, bad, asked, rate[8]; int32_t now, prim; uint32_t hs; uint32_t lf; } S;
static const call_t *K;
static int16_t dl[2][4000];
static int di[2], dd[2];

static uint32_t rnd(uint32_t *s) { *s = *s * 1103515245u + 12345u; return *s >> 16; }

static int cc_get(void *u)
{
    side_t *s = u;
    int b = (int)((s->lf >> 6 ^ s->lf >> 5) & 1);
    s->lf = (s->lf << 1 | (uint32_t)b) & 127;
    return b;
}

/* PRBS-7 has no run of 12 ones: that is the other pump's turn-off, and the 64
 * bits before it are not judged */
static void cc_put(void *u, int b)
{
    side_t *s = u;
    int w = (int)((s->hist >> 6 ^ s->hist >> 5) & 1);
    if (s->frozen) return;
    s->run = b ? s->run + 1 : 0;
    if (s->run >= 12) { s->frozen = 1; return; }
    if (s->hn >= 14 + 64) { s->ccb++; s->cce += s->eb[s->hn & 63]; }
    s->eb[s->hn & 63] = (uint8_t)(s->hn >= 14 && w != b);
    s->hn++;
    s->hist = s->hist << 1 | (uint32_t)b;
}

static int pc_get(void *u) { (void)u; return S.n < S.nb ? S.sent[S.n++] : -1; }
static void pc_put(void *u, int b) { side_t *s = u; if (s->ng < MAXB) S.got[s->ng++] = (uint8_t)b; }

static void event(void *u, fp34_event e)
{
    side_t *s = u;
    int i, bad = 0;
    s->cnt[e]++;
    if (e == FP34_EV_CC_UP) {
        s->hn = s->run = s->frozen = 0;
        if (s->since && S.now - s->since > s->longest) s->longest = S.now - s->since;
        s->since = 0;
        if (s->source) { s->pend = 1; s->due = S.now + MS(K->gap_ms); }
    } else if (e == FP34_EV_RETRAIN) { s->pend = 0; s->since = S.now; }
    else if (e == FP34_EV_PC_UP) {
        if (!s->source) { s->ng = 0; return; }
        S.nb = fp34_rate(&s->p) / 5 > NB ? fp34_rate(&s->p) / 5 : NB;   /* 200 ms */
        for (i = 0; i < S.nb; i++) S.sent[i] = (uint8_t)(rnd(&S.lf) & 1);
        if (s->blocks < 8) S.rate[s->blocks] = fp34_rate(&s->p);
        S.n = 0; s->blocks++;
    } else if (e == FP34_EV_PC_DOWN && !s->source) {
        for (i = 0; i < S.nb; i++) bad += i >= s->ng || S.got[i] != S.sent[i];
        if (K->down_rates && S.ok + S.bad == 0) CHECK_EQ_I(fp34_rates(&s->p, K->down_rates), 0);
        if (bad) S.bad++; else S.ok++;
        s->ng = 0;
    } else if (e == FP34_EV_FAILED || e == FP34_EV_V8_NONE) s->dead = 1;
}

/* the packets' way: [0] to the caller, [1] to the answerer */
static int16_t net(int w, int16_t x)
{
    int16_t y;
    if (K->slip_n[w] && S.now == K->slip_at[w]) dd[w] += K->slip_n[w];
    dl[w][di[w] % 4000] = x;
    y = dl[w][(di[w] + 4000 - dd[w]) % 4000];
    di[w]++;
    if (S.now < K->cut_at[w] || S.now >= K->cut_at[w] + K->cut_n[w]) return y;
    return K->hiss ? (int)(rnd(&S.hs) & 16383) - 8192 : 0;
}

static double caller(void *u, double rx)
{
    long q = lrint(rx);
    (void)u;
    return net(1, fp34_tick(&C.p, (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q)));
}

static void plain(call_t *k, int src_calls)
{
    memset(k, 0, sizeof *k);
    k->src_calls = src_calls; k->blocks = 2; k->gap_ms = 200; k->limit_s = 40;
    k->line.mulaw = 1; k->line.loss_db = 10; k->line.delay = 80; k->line.seed = 1;
    k->line.noise_a_dbm0 = k->line.noise_c_dbm0 = -70;
    k->line.near_db = k->line.c_near_db = 12; k->line.far_db = k->line.c_far_db = 200;
    k->cfg.level = 2800; k->cfg.cng = 1;
    k->cfg.modes = 1u << FP_V17_14400 | 1u << FP_V29_9600 | 1u << FP_V27_4800 | 1u << FP_V21;
    k->cfg2 = k->cfg;
}

static void run(const call_t *k)
{
    static v32line_t line;
    static const fp34_cb cb = { cc_get, cc_put, pc_get, pc_put, event };
    side_t *s = k->src_calls ? &C : &A, *r = k->src_calls ? &A : &C, *w = k->by_source ? s : r;
    int16_t x = 0;
    int i;
    K = k;
    memset(&A, 0, sizeof A); memset(&C, 0, sizeof C); memset(&S, 0, sizeof S);
    memset(dl, 0, sizeof dl); di[0] = di[1] = 0; dd[0] = dd[1] = 400;
    S.lf = (uint32_t)k->line.seed; A.lf = 1; C.lf = 5; s->source = 1;
    v32line_init(&line, &k->line);
    fp34_init(&A.p, 0, !k->src_calls, k->src_calls ? &k->cfg2 : &k->cfg, &cb, &A);
    fp34_init(&C.p, 1, k->src_calls, k->src_calls ? &k->cfg : &k->cfg2, &cb, &C);
    for (i = 0; i < k->late; i++) (void)fp34_tick(&C.p, 0);
    for (S.now = 0; S.now < k->limit_s * 8000 && !(s->dead && r->dead); S.now++) {
        if (s->pend && S.now >= s->due) {
            if (S.ok + S.bad >= k->blocks || s->blocks >= 3 * k->blocks) break;
            s->pend = fp34_primary(&s->p) != 0;
            if (!s->pend && !S.prim) S.prim = S.now;
        }
        if (k->rates_at && S.now == k->rates_at) CHECK_EQ_I(fp34_rates(&w->p, k->rates), 0);
        if (k->retrain_at && S.now == k->retrain_at) S.asked = fp34_retrain(&w->p) == 0;
        if (k->control_at && S.now == k->control_at) (void)fp34_control(&w->p);
        x = v32line_tick(&line, net(0, fp34_tick(&A.p, x)), caller, NULL);
    }
}

static int trouble(void)        /* anything but a clean call? */
{
    side_t *s = K->src_calls ? &C : &A;
    return S.bad || S.ok != K->blocks || s->blocks != S.ok || A.cce || C.cce || A.dead || C.dead ||
           A.cnt[FP34_EV_RETRAIN] || C.cnt[FP34_EV_RETRAIN];
}

/* ---- PPh against the text ---- */

static int none(void *u) { (void)u; return 1; }

static double rrc(double t)     /* 5.4's square root raised cosine is ours to choose: 75 % (10.2.4) */
{
    const double a = 0.75, pi = 3.14159265358979;
    double d = 1 - 16 * a * a * t * t;
    if (fabs(t) < 1e-9) return 1 - a + 4 * a / pi;
    if (fabs(d) < 1e-9) return a / sqrt(2) * ((1 + 2 / pi) * sin(pi / 4 / a) + (1 - 2 / pi) * cos(pi / 4 / a));
    return (sin(pi * t * (1 - a)) + 4 * a * t * cos(pi * t * (1 + a))) / (pi * t * d);
}

static void t_alt(int part);

static void t_pph(int part)
{
    static fp34_cctx_t t;
    static double x[8000];
    const double pi = 3.14159265358979, fc = part ? 1200 : 2400;    /* the caller's carrier: 1200 */
    double best = 0, e = 0, gr = 0, gi = 0, all = 0;
    int n, lag, N = 440;
    fp34_cctx_init(&t, part, 2800, none, NULL);
    fp34_cctx_start(&t, 0, CCT_PPH, CCT_ALT, 0);
    for (n = 0; n < 800; n++) x[n] = fp34_cctx_tick(&t);
    /* the answerer's guard tone, 1800 Hz 7 dB below the nominal power
     * (40 ms are whole periods of it and of PPh) */
    for (n = 90; n < 410; n++) {
        gr += x[n] * cos(2 * pi * 1800 * n / 8000) / 160; gi += x[n] * sin(2 * pi * 1800 * n / 8000) / 160;
        all += x[n] * x[n] / 320;
    }
    if (!part) {
        CHECK_NEAR(20 * log10(sqrt((gr * gr + gi * gi) / 2) / 2800), -7, 0.3);
        for (n = 0; n < 800; n++) x[n] -= gr * cos(2 * pi * 1800 * n / 8000) + gi * sin(2 * pi * 1800 * n / 8000);
        all -= (gr * gr + gi * gi) / 2;
    }
    CHECK_NEAR(10 * log10(all / 2800 / 2800), part ? 0 : -1, 0.5);
    /* 10.2.4.5: 32 symbols, PPh(2k + I) = exp(j pi (2k(k - I) + 1) / 4), period 8 */
    for (lag = 0; lag < 200; lag++) {
        double cr = 0, ci = 0, er = 0;
        e = 0;
        for (n = 80; n < 80 + N - 120; n++) {
            double re = 0, im = 0, w = 2 * pi * fc * n / 8000;
            int i;
            for (i = 0; i < 32; i++) {
                int k = i % 8 / 2, I = i % 2;
                double tt = (n - 40) * 600 / 8000.0 - i, p = pi * (2 * k * (k - I) + 1) / 4, g;
                if (fabs(tt) > 5) continue;
                g = rrc(tt); re += g * cos(p); im += g * sin(p);
            }
            { double yr = re * cos(w) - im * sin(w), yi = re * sin(w) + im * cos(w), v = x[n + lag];
              cr += v * yr; ci += v * yi; er += yr * yr; e += v * v; }
        }
        { double c = sqrt((cr * cr + ci * ci) / (er * e)); if (c > best) best = c; }
    }
    CHECK(best > 0.97);
    t_alt(part);
}

/* ALT before E and before MPh, in symbols (40/3 samples each): 24, 16 */
static void t_alt(int part)
{
    static fp34_cctx_t t;
    int n, k, alt = 0;
    fp34_cctx_init(&t, part, 2800, none, NULL);
    for (k = 0; k < 2; k++, alt = 0) {
        fp34_cctx_start(&t, 0, k ? CCT_PPH : CCT_SH, k ? CCT_MPH : CCT_E, 1);
        for (n = 0; n < MS(200); n++) { (void)fp34_cctx_tick(&t); alt += t.sig == CCT_ALT; }
        CHECK_NEAR(alt * 3 / 40.0, k ? 16 : 24, 0.2);
    }
}

/* ---- V.8 ---- */

static fp_tx_t ftx;
static int fbit, fcount;
static int flag_bit(void *u) { (void)u; fcount++; return 0x7e >> (fbit++ & 7) & 1; }

static void t_v8(int part)
{
    call_t k;
    int32_t n;
    int i;
    (void)part;
    for (i = 0; i < 2; i++) {               /* both ends the source, both the recipient */
        static const fp34_cb cb = { cc_get, cc_put, pc_get, pc_put, event };
        int16_t a = 0, c = 0;
        plain(&k, 1); K = &k;
        memset(&A, 0, sizeof A); memset(&C, 0, sizeof C);
        fp34_init(&A.p, 0, i, &k.cfg, &cb, &A); fp34_init(&C.p, 1, i, &k.cfg, &cb, &C);
        for (n = 0; n < 12 * 8000 && !(A.dead && C.dead); n++) { int16_t y = fp34_tick(&A.p, c); c = fp34_tick(&C.p, a); a = y; }
        CHECK_EQ_I(A.cnt[FP34_EV_V8_NONE], 1); CHECK_EQ_I(C.cnt[FP34_EV_V8_NONE], 1);
        CHECK_EQ_I(fp34_v8(&A.p), 1); CHECK_EQ_I(fp34_v8(&C.p), 1);
    }
    for (i = 0; i < 2; i++) {               /* what CM says (V.8 Table 3): 4 the caller sends the fax, 5 it receives */
        static const fp34_cb cb = { cc_get, cc_put, pc_get, pc_put, event };
        static v8ans_t v;
        v8_menu_t m;
        int16_t a = 0, c = 0;
        plain(&k, 1); K = &k;
        memset(&C, 0, sizeof C); memset(&m, 0, sizeof m);
        m.call_function = i ? 4 : 5; m.modes = V8_MOD_V34HD; m.n_mod_octets = 3;
        fp34_init(&C.p, 1, i, &k.cfg, &cb, &C);
        v8ans_init(&v, 8000, 4000, &m);
        for (n = 0; n < 8 * 8000 && v8ans_tick(&v, c, &a) != V8A_DONE; n++) c = fp34_tick(&C.p, a);
        CHECK_EQ_I(v.result, V8A_RES_OK);
        CHECK_EQ_I(v.cm.call_function, i ? 4 : 5);
        CHECK_EQ_I(v.cm.modes, V8_MOD_V34HD | V8_MOD_V17 | V8_MOD_V29 | V8_MOD_V27TER | V8_MOD_V21);
    }
    /* the far end sends V.21 flags and no answer tone */
    plain(&k, 1); K = &k;
    { static const fp34_cb cb = { cc_get, cc_put, pc_get, pc_put, event };
      memset(&C, 0, sizeof C); fbit = fcount = 0;
      fp34_init(&C.p, 1, 1, &k.cfg, &cb, &C);
      for (n = 0; n < MS(700); n++) (void)fp34_tick(&C.p, 0);
      CHECK_EQ_I(C.dead, 0);
      fp_tx_init(&ftx, FP_V21, 0, 0, 1500, flag_bit, NULL);
      for (n = 0; n < MS(1000) && !C.dead; n++) (void)fp34_tick(&C.p, fp_tx_tick(&ftx));
      CHECK_EQ_I(C.cnt[FP34_EV_V8_NONE], 1); CHECK_EQ_I(fp34_v8(&C.p), 0);
      CHECK(n < MS(600));                   /* before the second of preamble is over */
      /* CED, 2100 Hz without V.8's modulation */
      memset(&C, 0, sizeof C);
      fp34_init(&C.p, 1, 1, &k.cfg, &cb, &C);
      for (n = 0; n < MS(4000) && !C.dead; n++) (void)fp34_tick(&C.p, (int16_t)lrint(3000 * sin(2 * 3.14159265358979 * 2100 * n / 8000)));
      CHECK_EQ_I(C.cnt[FP34_EV_V8_NONE], 1); CHECK_EQ_I(fp34_v8(&C.p), 0);
      /* nobody: after tone_ms, and never without it */
      for (i = 0; i < 2; i++) {
          memset(&C, 0, sizeof C);
          k.cfg.tone_ms = i ? 3000 : 0;
          fp34_init(&C.p, 1, 1, &k.cfg, &cb, &C);
          for (n = 0; n < MS(15000) && !C.dead; n++) (void)fp34_tick(&C.p, 0);
          CHECK_EQ_I(C.dead, i);
          if (i) CHECK_NEAR(n, MS(3000), MS(100));
      }
      /* a caller that answers ANSam with nothing */
      memset(&A, 0, sizeof A);
      fp34_init(&A.p, 0, 0, &k.cfg, &cb, &A);
      for (n = 0; n < MS(9000) && !A.dead; n++) (void)fp34_tick(&A.p, 0);
      CHECK_EQ_I(A.cnt[FP34_EV_V8_NONE], 1); CHECK_EQ_I(fp34_v8(&A.p), 0); }
    plain(&k, 0); k.blocks = 1; k.cfg2.cng = 0; k.cfg2.ci = 1; run(&k); CHECK_EQ_I(trouble(), 0);
}

/* ---- CI beside V.21 (T.30 6.1.4) ---- */

static int rbit(void *u) { return (int)(rnd(u) & 1); }

/* the detector on ms of a sender's signal at gain/256: how often it fired */
static int ci_count(v8orig_t *o, fp_tx_t *f, int ms, int gain, double noise, uint32_t seed)
{
    static fp34_ci_t d;
    rng_t ns;
    int32_t n;
    int hits = 0;
    rng_seed(&ns, seed);
    fp34_ci_init(&d);
    for (n = 0; n < MS(ms); n++) {
        int16_t y = 0;
        if (o) (void)v8orig_tick(o, 0, &y); else if (f) y = fp_tx_tick(f);
        hits += fp34_ci_tick(&d, (int16_t)lrint(y * (double)gain / 256 + noise * rng_gauss(&ns)));
    }
    return hits;
}

static void t_ci(int part)
{
    static const fp_mode page[5] = { FP_V21, FP_V27_4800, FP_V29_9600, FP_V17_14400, FP_V17_7200 };
    static const fp34_cb cb = { cc_get, cc_put, pc_get, pc_put, event };
    static v8orig_t o;
    static fp34_ci_t d;
    v8orig_cfg oc;
    call_t k;
    uint32_t s = 5;
    int32_t n;
    int i, up, ms = 20000;
#ifdef TEST_SHORT
    ms = 4000;
#endif
    if (part) {                 /* what else is on the line then */
        for (i = 0; i < 5; i++) {
            fp_tx_init(&ftx, page[i], 0, 0, 3000, rbit, &s);
            CHECK_EQ_I(ci_count(NULL, &ftx, ms, 256, 5, 1), 0);
        }
        CHECK_EQ_I(ci_count(NULL, NULL, ms, 256, 1000, 2), 0);
        fbit = 0;               /* flags */
        fp_tx_init(&ftx, FP_V21, 0, 0, 3000, flag_bit, NULL);
        CHECK_EQ_I(ci_count(NULL, &ftx, ms, 256, 5, 3), 0);
        fp34_ci_init(&d);       /* CNG; then something like speech: pitch pulses through two moving formants, in syllables */
        for (n = 0, up = 0; n < MS(ms); n++) up += fp34_ci_tick(&d, (int16_t)(n % MS(3500) < MS(500) ? lrint(4000 * sin(2 * 3.14159265358979 * 1100 * n / 8000)) : 0));
        CHECK_EQ_I(up, 0);
        fp34_ci_init(&d);
        { double y1[2] = { 0, 0 }, y2[2] = { 0, 0 }, ph = 0;
          for (n = 0, up = 0; n < MS(ms); n++) {
              double tt = n / 8000.0, x, y = 0, env = sin(2 * 3.14159265358979 * 1.9 * tt);
              ph += (120 + 30 * sin(2 * 3.14159265358979 * 0.7 * tt)) / 8000;
              x = ph >= 1 ? 1 : 0; ph -= x;
              for (i = 0; i < 2; i++) {
                  double f = i ? 1300 + 600 * sin(2 * 3.14159265358979 * 1.3 * tt) : 550 + 250 * sin(2 * 3.14159265358979 * 2.1 * tt);
                  double v = x + 2 * 0.97 * cos(2 * 3.14159265358979 * f / 8000) * y1[i] - 0.97 * 0.97 * y2[i];
                  y2[i] = y1[i]; y1[i] = v; y += v;
              }
              up += fp34_ci_tick(&d, (int16_t)lrint(env > 0 ? 5000 * env * y : 0));
          } }
        CHECK_EQ_I(up, 0);
        return;
    }
    for (i = 0; i < 8; i++) {   /* call functions 0 to 7: fax is 4 and 5. Four bursts in 5.2 s, one count each */
        int j;
        for (j = 0; j < 3; j++) {
            static const int gain[3] = { 256, 64, 12 };
            memset(&oc, 0, sizeof oc);
            oc.amp = 4000; oc.send_ci = 1; oc.tone_ms = 100000;
            oc.local.call_function = (uint8_t)i; oc.local.modes = V8_MOD_V34HD; oc.local.n_mod_octets = 3;
            v8orig_init(&o, &oc);
            n = ci_count(&o, NULL, 5200, gain[j], 4, (uint32_t)(i + 1));
            CHECK_EQ_I(n, i == 4 || i == 5 ? o.ci_sent / 3 : 0);
            CHECK(o.ci_sent >= 9);
        }
    }
    for (i = 0; i < 4; i++) {   /* DIS answered with CI: the pump starts there, and it is a V.34 call */
        int16_t a = 0, c = 0;
        up = 0;
        plain(&k, i & 1); K = &k;
        k.cfg.cng = 0; k.cfg.ci = 1;
        memset(&A, 0, sizeof A); memset(&C, 0, sizeof C); A.lf = 1; C.lf = 5;
        fp34_init(&C.p, 1, i & 1, &k.cfg, &cb, &C);
        for (n = 0; n < MS(100 + 370 * i); n++) (void)fp34_tick(&C.p, 0);
        fp34_ci_init(&d);
        for (n = 0; n < MS(15000) && !(A.cnt[FP34_EV_CC_UP] && C.cnt[FP34_EV_CC_UP]); n++) {
            int16_t y = 0;
            if (up) y = fp34_tick(&A.p, c);
            else if (fp34_ci_tick(&d, c)) { up = 1; fp34_init(&A.p, 0, !(i & 1), &k.cfg2, &cb, &A); }
            c = fp34_tick(&C.p, a); a = y;
        }
        CHECK_EQ_I(up, 1); CHECK_EQ_I(A.cnt[FP34_EV_CC_UP], 1); CHECK_EQ_I(C.cnt[FP34_EV_CC_UP], 1);
    }
}

/* ---- calls ---- */

static void t_rates(int part)   /* one symbol rate, each data rate; the control channel's rates */
{
    static const int sym[6] = { 2400, 2743, 2800, 3000, 3200, 3429 }, top[6] = { 21600, 26400, 26400, 28800, 31200, 33600 };
    call_t k;
    int n, step = 2400;
#ifdef TEST_SHORT
    step = 19200;
#endif
    for (n = top[part]; n >= 2400; n -= step) {
        plain(&k, (n / 2400 + part) & 1);
        k.blocks = 1; k.line.mulaw = 0; k.line.noise_a_dbm0 = k.line.noise_c_dbm0 = -75;
        if (n == 2400 && part) break;       /* Table 8: at 2400 baud only */
        k.cfg.sr_mask = 1u << part; k.cfg.max_rate = n;
        k.cfg.cc_1200 = n / 2400 % 4 == 1; k.cfg2.cc_1200 = n / 2400 % 4 == 2;
        k.late = n / 10;
        run(&k);
        CHECK_EQ_I(trouble(), 0);
        CHECK_EQ_I(fp34_sym_rate(&A.p), sym[part]);
        CHECK_EQ_I(fp34_rate(&A.p), n); CHECK_EQ_I(fp34_rate(&C.p), n);
        CHECK_EQ_I(fp34_cc_rate(&A.p), k.cfg.cc_1200 || k.cfg2.cc_1200 ? 1200 : 2400);
        CHECK_EQ_I(fp34_cc_rate(&A.p), fp34_cc_rate(&C.p));
        CHECK(fp34_snr_db10(k.src_calls ? &A.p : &C.p) > 280);
        CHECK_EQ_I(fp34_snr_db10(k.src_calls ? &C.p : &A.p), -1);
    }
}

static void t_lines(int part)   /* lines drawn at random */
{
    static const double loss[4] = { 3, 8, 12, 16 }, noise[4] = { -75, -70, -60, -54 }, near[3] = { 8, 12, 20 }, far[3] = { 25, 35, 200 };
    static const int delay[4] = { 40, 80, 400, 1600 };
    uint32_t s = 77u + (uint32_t)part * 1000u;
    call_t k;
    int i, n = 10;
#ifdef TEST_SHORT
    n = 1;
#endif
    for (i = 0; i < n; i++) {
        plain(&k, (i + part) & 1);
        k.line.loss_db = loss[rnd(&s) & 3];
        k.line.noise_a_dbm0 = k.line.noise_c_dbm0 = noise[rnd(&s) & 3];
        k.line.ppm = (int)(rnd(&s) % 201) - 100; k.line.freq_offset = (int)(rnd(&s) % 15) - 7;
        k.line.delay = delay[rnd(&s) & 3];
        { int law = (int)(rnd(&s) % 3); k.line.mulaw = law == 1; k.line.alaw = law == 2; }
        k.line.near_db = k.line.c_near_db = near[rnd(&s) % 3]; k.line.far_db = k.line.c_far_db = far[rnd(&s) % 3];
        k.line.seed = i + 1; k.late = (int)(rnd(&s) % 3000);
        run(&k);
        CHECK_EQ_I(trouble(), 0);
        CHECK(fp34_rate(&A.p) >= 9600);
    }
}

/* a packet of 80 ms lost, or the delay changed, at a time that walks over the
 * whole call: it goes on, and the blocks after the damage are whole */
static void t_packets(int part)
{
    call_t k;
    int at, step = 173, i = part;
#ifdef TEST_SHORT
    step = 2900;
#endif
    for (at = 2600 + part * 43; at < 8000; at += step, i++) {
        plain(&k, part & 1);
        if (part & 2) { static const int by[4] = { 160, -160, 40, -40 }; k.slip_at[i & 1] = MS(at); k.slip_n[i & 1] = by[i / 2 & 3]; }
        else { k.cut_at[i & 1] = MS(at); k.cut_n[i & 1] = 640; }
        run(&k);
        CHECK_EQ_I(A.dead + C.dead, 0);
        CHECK_EQ_I(S.ok + S.bad, 2);
        CHECK(S.bad <= 1);
    }
}

/* a block whose beginning never arrives: the recipient waits for its end,
 * and the next one comes at a lower rate */
static void t_unheard(int part)
{
    call_t k;
    int rate, blocks;
    plain(&k, part & 1); run(&k);
    CHECK_EQ_I(trouble(), 0);
    rate = fp34_rate(&A.p); blocks = (part & 1 ? &C : &A)->blocks;
    k.hiss = part >> 1;         /* from the silence before the block on */
    k.cut_at[part & 1] = S.prim + MS(k.hiss ? 220 : 120); k.cut_n[part & 1] = MS(300);
    run(&k);
    CHECK_EQ_I(A.dead + C.dead, 0); CHECK_EQ_I(S.ok, 2); CHECK_EQ_I(S.bad, 0);
    CHECK_EQ_I((part & 1 ? &C : &A)->blocks, blocks + 1);
    CHECK_EQ_I(A.cnt[FP34_EV_RETRAIN] + C.cnt[FP34_EV_RETRAIN], 0);
    CHECK_EQ_I(fp34_rate(&A.p), rate - 2400); CHECK_EQ_I(fp34_rate(&C.p), rate - 2400);
}

static void t_long(int part)    /* the line gone for seconds; for good */
{
    static const int at[4] = { 3500, 5700, 6100, 6800 };
    call_t k;
    int i, n = 4;
#ifdef TEST_SHORT
    n = 1;
#endif
    for (i = 0; i < n; i++) {
        plain(&k, part & 1);
        k.cut_at[i & 1] = MS(at[i]); k.cut_n[i & 1] = i & 2 ? 64000 : 32000;
        run(&k);
        CHECK_EQ_I(A.dead + C.dead, 0); CHECK_EQ_I(S.ok + S.bad, 2); CHECK(S.bad <= 1);
        /* 12.7: the far tone is answered at once, not when our own start has stalled */
        CHECK(S.now < MS(22000)); CHECK(A.longest < MS(10500)); CHECK(C.longest < MS(10500));
    }
    plain(&k, part & 1);
    k.cut_at[0] = k.cut_at[1] = MS(6100); k.cut_n[0] = k.cut_n[1] = 100 * 8000; k.limit_s = 100;
    run(&k);
    CHECK_EQ_I(A.cnt[FP34_EV_FAILED], 1); CHECK_EQ_I(C.cnt[FP34_EV_FAILED], 1);
}

static void t_requests(int part)
{
    call_t k;
    int at, step = 400;
#ifdef TEST_SHORT
    step = 4000;
#endif
    for (at = 6000; at < 7600; at += step) {
        plain(&k, part & 1); k.by_source = part >> 1; k.blocks = NREQ;
        k.rates_at = MS(at); k.rates = 9600; run(&k);
        CHECK_EQ_I(S.ok, NREQ); CHECK_EQ_I(S.bad, 0); CHECK_EQ_I(fp34_rate(&A.p), 9600); CHECK_EQ_I(A.cce + C.cce, 0);
        CHECK_EQ_I(A.cnt[FP34_EV_RETRAIN] + C.cnt[FP34_EV_RETRAIN], 0);
        k.rates_at = 0; k.retrain_at = MS(at); run(&k);
        CHECK_EQ_I(S.ok, NREQ); CHECK_EQ_I(S.bad, 0); CHECK_EQ_I(A.dead + C.dead, 0);
        CHECK(A.cnt[FP34_EV_RETRAIN] + C.cnt[FP34_EV_RETRAIN] >= S.asked);
        CHECK(A.longest < MS(1000)); CHECK(C.longest < MS(1000));  /* 12.8.2: AC is answered, not waited out */
        k.retrain_at = 0; k.control_at = MS(at); run(&k);
        CHECK_EQ_I(S.ok + S.bad, NREQ); CHECK(S.bad <= 1); CHECK_EQ_I(A.dead + C.dead, 0);
    }
}

/* a ceiling asked for as the block ends holds for the very next one: the
 * session lowers the rate there, and a block more at the old one is lost */
static void t_down(int part)
{
    call_t k;
    plain(&k, part); k.blocks = 3; k.down_rates = 9600; run(&k);
    CHECK_EQ_I(trouble(), 0); CHECK(S.rate[0] > 9600); CHECK_EQ_I(S.rate[1], 9600); CHECK_EQ_I(S.rate[2], 9600);
}

/* a line without loss and a far end louder than ours may be (11000): PPh is
 * heard up to where the pages' peaks clip */
static void t_loud(int part)
{
    static const int lvl[3] = { 11300, 11600, 11900 };
    call_t k;
    int i;
    /* the most that V.34 is sent at: no peak clips, whatever the data */
    for (i = 0; i < 12; i++) {
        plain(&k, part); k.blocks = 1;
        k.line.loss_db = 0; k.line.near_db = k.line.c_near_db = 40;
        k.cfg.level = k.cfg2.level = V34_LEVEL_MAX; k.line.seed = i + 1;
        run(&k);
        CHECK_EQ_I(trouble(), 0);
    }
    for (i = 0; i < 3; i++) {
        plain(&k, part); k.blocks = 1;
        k.line.loss_db = 0; k.line.near_db = k.line.c_near_db = 40;
        k.cfg.level = k.cfg2.level = lvl[i];
        run(&k);
        /* (above V34_LEVEL_MAX the block itself may come with errors: its peaks clip) */
        CHECK_EQ_I(S.ok + S.bad, 1); CHECK_EQ_I(A.cce + C.cce, 0); CHECK_EQ_I(A.dead + C.dead, 0);
        CHECK_EQ_I(A.cnt[FP34_EV_RETRAIN] + C.cnt[FP34_EV_RETRAIN], 0);
    }
}

int main(int argc, char **argv)
{
    static const struct { void (*f)(int part); int part; } c[] = {
        { t_pph, 0 }, { t_pph, 1 }, { t_v8, 0 }, { t_ci, 0 }, { t_ci, 1 },
        { t_rates, 0 }, { t_rates, 1 }, { t_rates, 2 }, { t_rates, 3 }, { t_rates, 4 }, { t_rates, 5 },
        { t_lines, 0 }, { t_lines, 1 }, { t_packets, 0 }, { t_packets, 1 }, { t_packets, 2 }, { t_packets, 3 },
        { t_long, 0 }, { t_long, 1 }, { t_requests, 0 }, { t_requests, 1 }, { t_requests, 2 }, { t_requests, 3 },
        { t_unheard, 0 }, { t_unheard, 1 }, { t_unheard, 2 }, { t_unheard, 3 },
        { t_down, 0 }, { t_down, 1 }, { t_loud, 0 }, { t_loud, 1 },
    };
    int n = (int)(sizeof c / sizeof *c), only = t_case_arg(argc, argv, n), k;
    for (k = 1; k <= n; k++) if (T_CASE(only, k)) c[k - 1].f(c[k - 1].part);
    T_REPORT("test_fp34");
}
