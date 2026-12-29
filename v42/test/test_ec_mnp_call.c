/* MNP asked for by the originator (V.42 A.7.1.2): two endpoints on a line
 * with a delay each way, and the initiator's negotiation against LRs built
 * here. One line per case. */
#include <stdint.h>
#include "v42.h"
#include "test.h"

#define DELAY_MAX 4096

typedef struct {
    v42ec_t o, a;
    uint8_t to_a[DELAY_MAX], to_o[DELAY_MAX];
    int d, w;                    /* the delay in bits, the lines' index */
    int bps, acc;
    int hide;                    /* the answerer hears mark until the originator asks for MNP */
    int deaf;                    /* the answerer hears mark, always */
    int cut_from, cut_to;        /* ms between which the answerer's bits are inverted */
    int cut_la;                  /* the originator's bits are inverted for so many ms from its link up */
    int ms;
} rig_t;

static rig_t R;

static void rig(int mode, int bps, int delay_ms, int fallback, int opt_o, int opt_a, int fr_o, int fr_a)
{
    v42ec_cfg_t c;
    memset(&R, 0, sizeof R);
    v42ec_cfg_default(&c, 1);
    c.fallback = fallback;
    c.mnp.link.opt = opt_o; c.mnp.link.framing = fr_o;
    v42ec_init(&R.o, &c);
    R.o.mnp_orig = (uint8_t)mode;
    if (mode == V42EC_MNP_ORIG_DIRECT) R.o.t400 = 1;
    v42ec_cfg_default(&c, 0);
    c.mnp.enable = 1; c.t400_ms = V42EC_T400_ANS_MS;
    c.mnp.link.opt = opt_a; c.mnp.link.framing = fr_a;
    v42ec_init(&R.a, &c);
    (void)v42ec_set_rates(&R.o, bps, bps);
    (void)v42ec_set_rates(&R.a, bps, bps);
    R.bps = bps;
    R.d = (int)((long)bps * delay_ms / 1000);
    memset(R.to_a, 1, sizeof R.to_a); memset(R.to_o, 1, sizeof R.to_o);
    R.cut_from = -1;
}

static void step(void)
{
    v42ec_tick(&R.o, 1); v42ec_tick(&R.a, 1);
    for (R.acc += R.bps; R.acc >= 1000; R.acc -= 1000) {
        int x = v42ec_tx_bit(&R.o), y = v42ec_tx_bit(&R.a), r;
        if (R.deaf || (R.hide && R.o.protocol != V42EC_PROTO_MNP)) x = 1;
        if (R.ms >= R.cut_from && R.ms < R.cut_to) y ^= 1;
        if (R.cut_la > 0 && R.o.l.mnp.state == MNP_S_CONNECTED) x ^= 1;
        R.to_a[R.w] = (uint8_t)x; R.to_o[R.w] = (uint8_t)y;
        r = (R.w + DELAY_MAX - R.d) % DELAY_MAX;
        v42ec_rx_bit(&R.a, R.to_a[r]); v42ec_rx_bit(&R.o, R.to_o[r]);
        R.w = (R.w + 1) % DELAY_MAX;
    }
    if (R.cut_la > 0 && R.o.l.mnp.state == MNP_S_CONNECTED) R.cut_la--;
    R.ms++;
}

static uint8_t pat(unsigned i, unsigned seed) { return (uint8_t)((i * 2654435761u + seed) >> 13); }

/* n octets each way; the ms it took, -1 when it did not end, wrong octets in *bad */
static int data(unsigned n, int max_ms, int *bad)
{
    unsigned wo = 0, wa = 0, ro = 0, ra = 0;
    int t0 = R.ms;
    *bad = 0;
    while (R.ms - t0 < max_ms) {
        uint8_t b[64];
        size_t k, i;
        while (wo < n) { uint8_t c = pat(wo, 1); if (!v42ec_write(&R.o, &c, 1)) break; wo++; }
        while (wa < n) { uint8_t c = pat(wa, 99); if (!v42ec_write(&R.a, &c, 1)) break; wa++; }
        step();
        while ((k = v42ec_read(&R.a, b, sizeof b)) > 0) for (i = 0; i < k; i++) *bad += b[i] != pat(ra++, 1);
        while ((k = v42ec_read(&R.o, b, sizeof b)) > 0) for (i = 0; i < k; i++) *bad += b[i] != pat(ro++, 99);
        if (ro >= n && ra >= n) return R.ms - t0;
    }
    return -1;
}

static void call(const char *name, int mode, int bps, int delay, int hide,
                 int opt_o, int opt_a, int fr_o, int fr_a, int want_proto, int want_n401)
{
    v42ec_status_t s, t;
    int bad, ms;
    rig(mode, bps, delay, 1, opt_o, opt_a, fr_o, fr_a);
    R.hide = hide;
    ms = data((unsigned)bps, 60000, &bad);
    v42ec_get_status(&R.o, &s); v42ec_get_status(&R.a, &t);
    printf("%s: %d ms, proto %d/%d framing %d n401 %d opt %d\n", name, ms, s.protocol, t.protocol,
           s.mnp_framing, (int)R.o.l.mnp.n401, s.mnp_opt);
    CHECK(ms > 0);
    CHECK_EQ_I(bad, 0);
    CHECK_EQ_I(s.protocol, want_proto);
    CHECK_EQ_I(t.protocol, want_proto);
    if (want_proto != V42EC_PROTO_MNP) return;
    CHECK_EQ_I(s.mnp_framing, fr_o < fr_a ? fr_o : fr_a);
    CHECK_EQ_I(s.mnp_opt, opt_o & opt_a);
    CHECK_EQ_I(R.o.l.mnp.n401, want_n401);
    CHECK_EQ_I(R.a.l.mnp.n401, want_n401);
    CHECK_EQ_I((int)(R.o.l.mnp.tx_retx + R.a.l.mnp.tx_retx), 0);
    CHECK_EQ_I((int)(s.rx_frames_bad + t.rx_frames_bad), 0);
}

/* class 5 is used when both ends offer it, and only then */
static void mnp5(int orig, int ans)
{
    v42ec_status_t s;
    int bad, ms;
    rig(V42EC_MNP_ORIG_DIRECT, 9600, 20, 1, 3, 3, 3, 3);
    R.o.mnp5_enabled = (uint8_t)orig; R.a.mnp5_enabled = (uint8_t)ans;
    ms = data(9600, 60000, &bad);
    v42ec_get_status(&R.o, &s);
    CHECK(ms > 0);
    CHECK_EQ_I(bad, 0);
    CHECK_EQ_I(s.comp_alg == V42EC_COMP_MNP5, orig && ans);
    CHECK_EQ_I((int)s.rx_frames_bad, 0);
    v42ec_get_status(&R.a, &s);
    CHECK_EQ_I((int)s.rx_frames_bad, 0);
}

/* the answerer's first LR is spoiled: ours goes again and the call comes up */
static void lost_lr(void)
{
    int bad, ms;
    rig(V42EC_MNP_ORIG_DIRECT, 9600, 20, 1, 3, 3, 3, 3);
    R.cut_from = 0; R.cut_to = 1000;
    ms = data(4800, 60000, &bad);
    CHECK(ms > 0);
    CHECK_EQ_I(bad, 0);
    CHECK_EQ_I(R.o.protocol, V42EC_PROTO_MNP);
    CHECK(R.o.l.mnp.lr_tries > 1);
}

/* the LA that ends the establishment is spoiled: the answerer's LR comes
 * again and is confirmed again */
static void lost_la(void)
{
    int bad, ms;
    rig(V42EC_MNP_ORIG_DIRECT, 9600, 20, 1, 3, 3, 3, 3);
    R.cut_la = 200;
    while (R.ms < 8000) step();          /* no data, which would confirm the link too */
    ms = data(4800, 60000, &bad);
    CHECK(ms > 0);
    CHECK_EQ_I(bad, 0);
    CHECK_EQ_I(R.a.protocol, V42EC_PROTO_MNP);
    CHECK(R.a.l.mnp.lr_tries > 1);
    CHECK_EQ_I(R.o.l.mnp.confirming, 0);
}

/* no MNP in the far end: start-stop with what has arrived, or the end */
static void no_reply(int fallback)
{
    static const char hello[] = "login: ";
    char got[32];
    size_t n = 0;
    int i;
    rig(V42EC_MNP_ORIG_DIRECT, 9600, 20, fallback, 3, 3, 3, 3);
    R.deaf = 1; R.a.cfg.mnp.enable = 0;
    (void)v42ec_write(&R.a, (const uint8_t *)hello, sizeof hello - 1);
    for (i = 0; i < 12000; i++) {
        step();
        n += v42ec_read(&R.o, (uint8_t *)got + n, sizeof got - n);
    }
    CHECK_EQ_I(R.o.state, fallback ? V42EC_ASYNC : V42EC_DISCONNECTED);
    if (!fallback) { CHECK_EQ_I(R.o.reason, V42EC_R_NO_EC); return; }
    CHECK_EQ_I(n, sizeof hello - 1);
    CHECK(memcmp(got, hello, sizeof hello - 1) == 0);
}

/* the initiator alone, a reply LR built here: agreed values, and the LA */
static void reply(const char *name, int framing, int k, int n401, int opt, int want_opt, int want_n401)
{
    mnp_t m; mnp_cfg_t c; mnp_lr_t lr; mnp_hdr_t h;
    uint8_t f[MNP_MAX_BODY], q[MNP_MAX_BODY];
    int n;
    mnp_cfg_default(&c);
    c.opt = 3;
    mnp_init(&m, &c);
    mnp_start_lr(&m, 0);
    n = mnp_tx_frame(&m, f);
    CHECK_EQ_I(mnp_lr_parse(f, n, &lr), 0);
    CHECK_EQ_I(m.tx_framing, 2);
    CHECK_EQ_I(lr.opt, 3);
    memset(&lr, 0, sizeof lr);
    lr.const1 = 2; lr.framing = framing; lr.k = k; lr.n401 = n401;
    lr.have_opt = opt >= 0; lr.opt = opt >= 0 ? opt : 0;
    n = mnp_lr_build(q, sizeof q, &lr);
    CHECK(n > 0);
    mnp_rx_frame(&m, q, n);
    printf("%s: state %d framing %d k %d n401 %d opt %d\n", name, m.state, m.framing, m.k, m.n401, m.opt);
    CHECK_EQ_I(m.state, MNP_S_CONNECTED);
    CHECK_EQ_I(m.framing, framing);
    CHECK_EQ_I(m.k, k < c.k ? k : c.k);
    CHECK_EQ_I(m.opt, want_opt);
    CHECK_EQ_I(m.n401, want_n401);
    n = mnp_tx_frame(&m, f);
    CHECK_EQ_I(mnp_hdr_parse(f, n, m.layout, 1, &h), 0);
    CHECK_EQ_I(h.type, MNP_LA);
    CHECK_EQ_I(h.nr, 0);
    CHECK_EQ_I(m.tx_framing, 2);
    /* its LR again: our LA was lost */
    mnp_rx_frame(&m, q, mnp_lr_build(q, sizeof q, &lr));
    CHECK(mnp_tx_frame(&m, f) > 0);
    CHECK_EQ_I(m.tx_framing, 2);
    /* a frame of the data phase: the agreed framing from here on */
    memset(&h, 0, sizeof h);
    h.type = MNP_LA; h.nr = 0; h.nk = 1;
    mnp_rx_frame(&m, q, mnp_hdr_build(q, sizeof q, m.layout, &h));
    m.la_due = 1;
    CHECK(mnp_tx_frame(&m, f) > 0);
    CHECK_EQ_I(m.tx_framing, framing);
}

static void refused(void)
{
    mnp_t m; mnp_cfg_t c; mnp_hdr_t h;
    uint8_t f[MNP_MAX_BODY];
    int n;
    mnp_cfg_default(&c);
    mnp_init(&m, &c);
    mnp_start_lr(&m, 0);
    (void)mnp_tx_frame(&m, f);
    memset(&h, 0, sizeof h);
    h.type = MNP_LD; h.reason = 3;
    n = mnp_hdr_build(f, sizeof f, MNP_LAYOUT_STD, &h);
    mnp_rx_frame(&m, f, n);
    CHECK_EQ_I(m.state, MNP_S_DISCONNECTED);
    CHECK_EQ_I(m.reason, MNP_R_PEER_DISC);
    CHECK_EQ_I(m.peer_ld_reason, 3);
}

int main(void)
{
    enum { AFTER = V42EC_MNP_ORIG_AFTER, DIRECT = V42EC_MNP_ORIG_DIRECT, MNP = V42EC_PROTO_MNP };
    call("far end with V.42", AFTER, 9600, 20, 0, 3, 3, 3, 3, V42EC_PROTO_LAPM, 0);
    call("far end without V.42", AFTER, 9600, 20, 1, 3, 3, 3, 3, MNP, 256);
    call("at once", DIRECT, 33600, 20, 0, 3, 3, 3, 3, MNP, 256);
    call("blocks of 64", DIRECT, 9600, 20, 0, 2, 3, 3, 3, MNP, 64);
    call("far end offers 64", DIRECT, 9600, 20, 0, 3, 0, 3, 3, MNP, 64);
    call("start-stop framing", DIRECT, 2400, 20, 0, 3, 3, 2, 3, MNP, 256);
    call("far end start-stop", DIRECT, 2400, 20, 0, 3, 3, 3, 2, MNP, 256);
    call("300 bit/s, 300 ms", DIRECT, 300, 300, 0, 3, 3, 3, 3, MNP, 256);
    mnp5(1, 1); mnp5(1, 0); mnp5(0, 1);
    lost_lr();
    lost_la();
    no_reply(1); no_reply(0);
    reply("reply without parameter 8", 3, 8, 64, -1, 0, 64);
    reply("reply with 260", 3, 8, 260, 1, 1, 256);
    reply("reply with a small k", 2, 4, 64, 2, 2, 64);
    refused();
    T_REPORT("test_ec_mnp_call");
}
