/* V.90 Phases 3 and 4 and data mode end to end: the digital modem against the
 * analogue test peer. Downstream the peer reads our PCM octets as sent;
 * upstream is a real line: delay, loss, noise, and the echo of our own PCM
 * signal through the hybrid into our receiver. */
#include <string.h>
#include <stdlib.h>
#include "test.h"
#include "../modem/p34d.h"
#include "../sim/p34a.h"
#include "../sim/noise.h"
#include "../v90/v90_pcm.h"

#define MAXD 2048
#define START_MAX_S 30    /* a start-up that never gets to data mode ends a run with mid-call events */

typedef struct { uint32_t s; long n, bad; } prbs_t;
static int prbs_next(prbs_t *p) { p->s = p->s * 1103515245u + 12345u; return (int)((p->s >> 16) & 1); }
typedef struct { prbs_t src, sink; } io_t;
static int  src_bit(void *u) { prbs_t *p = &((io_t *)u)->src; p->n++; return prbs_next(p); }
static void sink_bit(void *u, int bit) { prbs_t *p = &((io_t *)u)->sink; p->n++; if (prbs_next(p) != (bit & 1)) p->bad++; }

typedef struct {
    int rate, cn, cd;
    double ppm, gain, snr_db, echo, rot;
    int d_down, d_up;
    int dil_n, scr_in_dil, scr_syms, sr_d, ld_d, alaw;
    int seconds;            /* length of the run; with one of the mid-call events below: from the
                               moment the digital modem first reaches data mode */
    int echo_auto;          /* let the modem measure the echo delay */
    int echo_bulk;          /* extra delay of the echo path, samples (a line driver's buffering) */
    int echo_spread;        /* the echo path is a weak, smeared one with a long tail instead of one tap and a
                               small second one */
    int nseed;              /* another noise sequence */
    /* rate renegotiation and cleardown, ms after data mode was first reached (0 = never):
     * how long the start-up takes is then no business of these scenarios */
    int snr2_ms; double snr2_db;                /* the line noise changes in mid-call */
    int snr3_ms; double snr3_db;                /* ... and again (up_after_drop) */
    int a_reneg_sil;                            /* ... with a request for silence (CPs) */
    int a_reneg_ms, a_reneg_kd, a_reneg_scr;    /* the caller asks, optionally for a new K, with SCR before CP */
    int a_clear_ms;                             /* the caller clears down */
    int d_reneg_ms, d_clear_ms;                 /* we do */
    int a_tone_ms;                              /* the caller gives the start-up up this long after we began MP:
                                                   70 ms of silence, then Tone A with its guard tone (0 = never) */
    int a_tone_dil;                             /* use the same test stimulus after first S-bar in DIL */
    int a_tone_jd;                              /* ... as our Jd begins, the S that answers it never sent */
    int a_tone_p3;                              /* ... 1 from our first sample, its first S never sent; 2 in our
                                                   P34_TRAIN, its Ja lost with it */
    int a_guard;                                /* that guard tone: 0 at the nominal power and Tone A 1 dB under
                                                   it (V.34 10.1.2.1), 1 at 7 dB under the nominal power (the
                                                   INFO sequences' ratio), 2 none */
    int a_mute_ms;                              /* the caller falls silent this long after we began MP, for good */
    int a_trn2d_ms;                             /* the caller trains on TRN2d as a known sequence and needs this
                                                   much of it: an MP that comes sooner makes it give up the same way */
    int shift_ms[2], shift_n;                   /* the caller's stream to us shift_n samples later at each of
                                                   these ms into data mode (a late packet; 0 = none) */
    int ignore_rd;                              /* the caller never answers our Rd in data mode */
    int b1_bad;                                 /* the caller's first B1 is wrong in its bits (p34a_cfg.b1_bad) */
    int b1_ones;                                /* the caller's first B1 is ones for this many mapping frames,
                                                   then other bits (p34a_cfg.b1_ones) */
    int rd_spent;                               /* the engine of a later start-up of a call that has retrained once
                                                   for an unanswered Rd (P34_RD_SPENT, set as the answerer does) */
    int max_up;                                 /* the digital modem's upstream ceiling, bit/s (0: none) */
    int gone_ms; int gone_rms;                  /* the caller hangs up: from then on the line brings noise of this
                                                   RMS in its place, or (gone_rms < 0) a reorder tone, 480 and
                                                   620 Hz of RMS -gone_rms each, 0.25 s on and 0.25 s off */
} scen_t;

typedef struct {
    int state, error, d_data_at, a_tx, a_rx, up_rate, down_rate;
    long up_bits, up_bad, down_bits, down_bad;
    int snr_db10;
    int echo_delay;         /* what the modem used */
    int32_t worst_mse;      /* largest smoothed error of the upstream receiver from 1 s into data mode */
    /* around a renegotiation */
    long up_bad_before;     /* upstream errors until 100 ms before it */
    long up_bits2, up_bad2; /* upstream after it */
    int d_data2_at;         /* sample at which the digital modem was back in data mode */
    int ev_at;              /* sample at which the mid-call event came */
    int d_end_at;           /* sample at which it gave up */
    int silent_after_end;   /* it sent only silence from then on */
    int retrain_ours, rd_unanswered;    /* as it stopped: why its retrain, P34_RD_* */
    int shifts;             /* the shifts made */
    long fr_leak;           /* upstream bits delivered from the first frames event to the B1
                               that renegotiation brings (-1: no frames event) */
    int up_rate1, up_rate_low, up_back_at;  /* snr2 and snr3: the upstream rate as each came, and the
                                       sample it was back within a step of the first (-1 never) */
    int req_rc;
    int tone_at;            /* sample at which the caller's Tone A began (a_tone_ms) */
    int far_renegs;         /* renegotiations the digital modem took for the caller's (its S in data mode)
                               after the mid-call event */
    p34a_t *a; p34d_t *d;
} out_t;

static void run(const scen_t *s, out_t *o)
{
    static p34d_t d; static p34a_t a;
    static uint8_t dl_o[MAXD]; static double dl_u[MAXD]; static int16_t dl_e[MAXD];
    static io_t dio, aio;
    p34d_cfg dc; p34a_cfg ac; rng_t rng;
    double nrms = s->snr_db > 0 ? s->gain / pow(10.0, s->snr_db / 20.0) : 0;
    uint8_t oct = v90_pcm_octet(s->alaw, 0, 1);
    int i, k, a_starts = 0, d_rx = 0, d_was = 0, up_shift = 0, fr_state = 0;
    long fr_n0 = 0; uint32_t fr_steps = 0;
    const int first = s->a_reneg_ms ? s->a_reneg_ms : s->a_clear_ms ? s->a_clear_ms : s->d_reneg_ms ? s->d_reneg_ms : s->d_clear_ms ? s->d_clear_ms
                    : s->gone_ms ? s->gone_ms : s->snr2_ms;
    rng_t grng;
    long sink0_n = 0, sink0_bad = 0;

    memset(&dc, 0, sizeof dc); memset(&ac, 0, sizeof ac);
    memset(dl_u, 0, sizeof dl_u); memset(dl_e, 0, sizeof dl_e);
    for (k = 0; k < MAXD; k++) dl_o[k] = oct;
    memset(&dio, 0, sizeof dio); memset(&aio, 0, sizeof aio);
    dio.src.s = 11; aio.sink.s = 11; aio.src.s = 23; dio.sink.s = 23;

    dc.alaw = s->alaw; dc.sym_rate = s->rate; dc.car_num = s->cn; dc.car_den = s->cd;
    dc.uinfo = 91; dc.md_len = 0; dc.rtd = s->d_down + s->d_up; dc.echo_delay = s->echo_auto ? -1 : s->echo_bulk;
    dc.getbit = src_bit; dc.putbit = sink_bit; dc.user = &dio;
    dc.max_up_rate = s->max_up;
    CHECK_EQ_I(p34d_init(&d, &dc), 0);
    if (s->rd_spent) d.rd_unanswered = P34_RD_SPENT;

    ac.alaw = s->alaw; ac.uinfo = 91; ac.sym_rate = s->rate; ac.fc = (double)s->rate * s->cn / s->cd;
    ac.ppm = s->ppm; ac.gain = s->gain; ac.sil0 = 224; ac.ntrn = 600; ac.jd_wait = 100;
    ac.dil_n = s->dil_n; ac.dil_syms = 1500; ac.scr_in_dil = s->scr_in_dil; ac.scr_syms = s->scr_syms;
    ac.rot2 = s->rot;
    ac.Kt = 12; ac.Mt = 4; ac.Kd = 32; ac.Md = 41; ac.sr_d = s->sr_d; ac.ld_d = s->ld_d;
    ac.up_rates = 0x1FFF;
    ac.ignore_rd = s->ignore_rd;
    ac.b1_bad = s->b1_bad;
    ac.b1_ones = s->b1_ones;
    ac.getbit = src_bit; ac.putbit = sink_bit; ac.user = &aio;
    p34a_init(&a, &ac);

    rng_seed(&rng, 99 + (uint32_t)s->nseed); rng_seed(&grng, 7);
    memset(o, 0, sizeof *o); o->d_data_at = -1; o->up_back_at = -1; o->fr_leak = -1; o->a = &a; o->d = &d;
    for (i = 0; ; i++) {
        if (i >= (!first ? s->seconds * 8000 : o->d_data_at < 0 ? START_MAX_S * 8000 : o->d_data_at + s->seconds * 8000)) break;
        double rx;
        if (s->echo_spread) {
            /* as measured: a start that changes sign from sample to sample, then a long flat tail
             * (the low frequencies of what we send, through the modem's line transformer) */
            static const double head[7] = { 0.010, 0.011, -0.015, 0.007, 0.012, -0.005, 0.014 }; int k;
            rx = dl_u[(i - s->d_up - up_shift + MAXD) % MAXD] + nrms * rng_gauss(&rng);
            for (k = 0; k < 7; k++) rx += head[k] * dl_e[(i - 9 - k - s->echo_bulk + MAXD) % MAXD];
            for (k = 0; k < 600; k++) rx += 0.010 * exp(-k / 300.0) * dl_e[(i - 16 - k - s->echo_bulk + MAXD) % MAXD];
        } else
        rx = dl_u[(i - s->d_up - up_shift + MAXD) % MAXD] + s->echo * dl_e[(i - 9 - s->echo_bulk + MAXD) % MAXD]
           + 0.3 * s->echo * dl_e[(i - 14 - s->echo_bulk + MAXD) % MAXD] + nrms * rng_gauss(&rng);
        if (rx > 32767) rx = 32767;
        if (rx < -32768) rx = -32768;
        for (k = 0; k < 2; k++)
            if (s->shift_ms[k] && o->d_data_at >= 0 && i == o->d_data_at + s->shift_ms[k] * 8) { up_shift += s->shift_n; o->shifts++; }
        if (s->snr2_ms && o->d_data_at >= 0 && i == o->d_data_at + s->snr2_ms * 8) {
            nrms = s->gain / pow(10.0, s->snr2_db / 20.0); o->up_rate1 = d.up_rate;
        }
        if (s->snr3_ms && o->d_data_at >= 0 && i == o->d_data_at + s->snr3_ms * 8) {
            nrms = s->gain / pow(10.0, s->snr3_db / 20.0); o->up_rate_low = d.up_rate;
        }
        if (s->snr3_ms && o->d_data_at >= 0 && i > o->d_data_at + s->snr3_ms * 8 && o->up_back_at < 0 && d.state == P34_DATA
            && d.up_rate >= o->up_rate1 - 2400 && d.up_rate > o->up_rate_low) o->up_back_at = i;
        oct = p34d_tick(&d, (int16_t)floor(rx + 0.5));
        /* nothing delivered from a frames event to its renegotiation's B1
         * (0.8.0 review I1): the bits the sink took from the event (the hold)
         * until the new B1 has passed: the decoder begun again (its 4D symbol
         * count back to 0), then ready; with the old B1's count not cleared the
         * old decoder's output would show here */
        if (fr_state == 0 && (d.up_flags & P34_HOLD)) { fr_state = 1; fr_n0 = dio.sink.n; fr_steps = d.up.vrx.nsteps; o->fr_leak = 0; }
        else if (fr_state == 1 && d.up.vrx.nsteps < fr_steps) fr_state = 2;       /* the decoder begun again (the new B1) */
        else if (fr_state == 1) fr_steps = d.up.vrx.nsteps;
        if (fr_state == 2 && d.up.rx_ready) { fr_state = 3; o->fr_leak = dio.sink.n - fr_n0; }   /* that B1 passed */
        dl_o[i % MAXD] = oct; dl_e[i % MAXD] = (int16_t)v90_octet_linear(s->alaw, oct);
        dl_u[i % MAXD] = p34a_tick(&a, dl_o[(i - s->d_down + MAXD) % MAXD]);
        if (s->gone_ms && o->d_data_at >= 0 && i >= o->d_data_at + s->gone_ms * 8) {
            int g = i - o->d_data_at - s->gone_ms * 8;
            dl_u[i % MAXD] = s->gone_rms > 0 ? s->gone_rms * rng_gauss(&grng)
                           : (g / 2000) % 2 ? 0.0
                           : -s->gone_rms * 1.4142136 * (sin(6.283185307179586 * 480.0 * g / 8000.0)
                                                         + sin(6.283185307179586 * 620.0 * g / 8000.0));
        }
        if (s->a_tone_ms || s->a_trn2d_ms || s->a_mute_ms) {
            static int mp_at, trn_at; int since;
            if (i == 0) mp_at = trn_at = -1;
            if (trn_at < 0 && d.state == P34_TRN2D) trn_at = i;
            if (mp_at < 0 && (s->a_tone_p3 ? s->a_tone_p3 == 1 || d.state == P34_TRAIN : s->a_tone_jd ? d.state == P34_JD : s->a_tone_dil ? d.state == P34_DIL && d.s_events == 1 : d.state == P34_MP))
                mp_at = i;
            since = mp_at < 0 ? -1 : i - mp_at - s->a_tone_ms * 8;
            if (s->a_trn2d_ms && (mp_at < 0 || mp_at - trn_at >= s->a_trn2d_ms * 8)) since = -1;
            if (s->a_mute_ms) {
                if (mp_at >= 0 && i >= mp_at + s->a_mute_ms * 8) dl_u[i % MAXD] = 0.0;
                since = -1;
            }
            if (since >= 0 && o->tone_at == 0) o->tone_at = i + 560;
            if (since >= 0) {
                /* the guard at the nominal power (amplitude 2 gain), Tone A 1 dB under it */
                static const double guard[3] = { 1.0, 0.44668359, 0.0 };     /* 0, -7 dB, none */
                dl_u[i % MAXD] = since < 560 ? 0.0
                               : s->gain * 2.0 * (0.89125094 * sin(6.283185307179586 * 2400.0 * i / 8000.0)
                                                  + guard[s->a_guard] * sin(6.283185307179586 * 1800.0 * i / 8000.0));
            }
        }
        if (o->d_data_at < 0 && d.state == P34_DATA) o->d_data_at = i;
        if (o->d_data_at >= 0 && i > o->d_data_at + 8000 && d.up.rx.mse > o->worst_mse) o->worst_mse = d.up.rx.mse;
        {
            /* milliseconds of data mode, and the first sample of each */
            int ms = o->d_data_at < 0 ? -1 : (i - o->d_data_at) / 8, ev = ms >= 0 && ((i - o->d_data_at) % 8) == 0;
            if (ev && first && ms == first) o->ev_at = i;
            if (ev && s->a_reneg_ms && ms == s->a_reneg_ms) { a.reneg_scr = s->a_reneg_scr; a.reneg_silence = s->a_reneg_sil; o->req_rc = p34a_renegotiate(&a, s->a_reneg_kd, 0); }
            if (ev && s->a_clear_ms && ms == s->a_clear_ms) o->req_rc = p34a_renegotiate(&a, 0, 1);
            if (ev && s->d_reneg_ms && ms == s->d_reneg_ms) o->req_rc = p34d_renegotiate(&d);
            if (ev && s->d_clear_ms && ms == s->d_clear_ms) o->req_rc = p34d_cleardown(&d);
            if (ev && first && ms == first - 100) o->up_bad_before = dio.sink.bad;
            /* the two data streams restart with the modems' data pumps */
            if (a.data_starts != a_starts) { a_starts = a.data_starts; aio.src.s = 23; }
            if (d.up.rx_ready && !d_rx) { dio.sink.s = 23; sink0_n = dio.sink.n; sink0_bad = dio.sink.bad; }
            d_rx = d.up.rx_ready;
            if (first && ms > first && o->d_data2_at == 0 && d_was != P34_DATA && d.state == P34_DATA) o->d_data2_at = i;
            if (first && ms >= first && d_was != P34_RENEG_S && d.state == P34_RENEG_S) o->far_renegs++;
            d_was = d.state;
        }
        if (d.state == P34_RETRAIN) { o->d_end_at = i; break; }
        if (d.state == P34_FAILED) {
            int j;
            o->d_end_at = i; o->silent_after_end = 1;
            /* a signal of fixed length in progress (Rd: 48 ms) is completed first */
            for (j = 0; j < 480 + 800; j++)
                if (v90_octet_ucode(s->alaw, p34d_tick(&d, 0)) != 0 && j >= 480) o->silent_after_end = 0;
            break;
        }
    }
    o->up_bits2 = dio.sink.n - sink0_n; o->up_bad2 = dio.sink.bad - sink0_bad;
    if (fr_state == 1 || fr_state == 2) o->fr_leak = dio.sink.n - fr_n0;  /* (no new B1: all since the event) */
    o->echo_delay = d.ecd.delay;
    o->state = d.state; o->error = d.error; o->a_tx = a.tx_ready; o->a_rx = a.rx_ready;
    o->retrain_ours = d.retrain_ours; o->rd_unanswered = d.rd_unanswered;
    o->up_rate = d.up_rate; o->down_rate = d.down_rate; o->snr_db10 = d.snr_db10;
    o->up_bits = dio.sink.n; o->up_bad = dio.sink.bad; o->down_bits = aio.sink.n; o->down_bad = aio.sink.bad;
}

static void report(const char *name, const scen_t *s, const out_t *o)
{
    printf("  %s: state %d err %d, data at %.2f s, down %d bit/s (%ld bits, %ld bad), up %d bit/s (%ld bits, %ld bad), up SNR %.1f dB\n",
           name, o->state, o->error, o->d_data_at / 8000.0, o->down_rate, o->down_bits, o->down_bad,
           o->up_rate, o->up_bits, o->up_bad, o->snr_db10 / 10.0);
    if (o->state != P34_DATA) {
        const p34a_t *a = o->a; const p34d_t *d = o->d;
        printf("    peer: up state %d, down state %d; sdbar %d jd %d jd' %d ri %d ribar %d mp %d mp' %d ed %d\n",
               a->us, a->ds, a->sdbar_seen, a->jd_ok, a->jdp_seen, a->ri_seen, a->ribar_seen, a->mp_seen, a->mpack_seen, a->ed_seen);
        printf("    digital: rxmode %d, s_events %d, cpt %d cp %d cp' %d e %d, tx signal %d, mse %d\n",
               d->rxmode, d->s_events, d->got_cpt, d->got_cp, d->got_cp_ack, d->got_e, (int)v90tx_signal(&d->tx), (int)d->up.rx.mse);
    }
    (void)s;
}

static void check_good(const scen_t *s, const out_t *o)
{
    const p34a_t *a = o->a;
    CHECK_EQ_I(o->state, P34_DATA); CHECK_EQ_I(o->error, 0);
    CHECK(o->a_tx); CHECK(o->a_rx);
    /* what the digital modem sent, as the peer saw it */
    CHECK(a->trn1d_n >= 2040); CHECK_EQ_I(a->trn1d_bad, 0); CHECK_EQ_I(a->sign_bad, 0);
    CHECK(a->jd_ok >= 1); CHECK(a->jdp_seen);
    if (s->dil_n) { CHECK(a->dil_n_ok >= s->dil_n); }
    CHECK_EQ_I(a->dil_bad, 0);
    CHECK(a->ri_n >= 192); CHECK_EQ_I(a->ri_bad, 0);
    CHECK(a->trn2d_frames >= 340); CHECK_EQ_I(a->trn2d_bad, 0);
    CHECK(a->mp_n >= 2); CHECK_EQ_I(a->dec_bad, 0);
    CHECK_EQ_I(a->b1d_frames, 48); CHECK_EQ_I(a->b1d_bad, 0);
    /* rates */
    CHECK_EQ_I(o->down_rate, (32 + 6 - s->sr_d) * 8000 / 6);
    CHECK(o->up_rate >= 4800); CHECK_EQ_I(o->up_rate, a->up_rate);
    /* data both ways */
    CHECK(o->down_bits > 20000); CHECK_EQ_I(o->down_bad, 0);
    CHECK(o->up_bits > 5000); CHECK_EQ_I(o->up_bad, 0);
}

/* each run and its checks is a case (test/test.h, t_case_arg); the scenario
 * is set up as the whole program sets it up, whichever case runs */
#define NCASES 57

/* spec 4.3: sd_phase48, (our first Sd at our port - the start of the
 * caller's Ja at our port) mod 48, against what the test knows: the
 * simulated caller's first Ja symbol is centred qammod_delay + ja_sym
 * symbol periods after its first sample, d_up samples before our port;
 * our first Sd octet left at the tick whose now is sd_at (now counts from
 * 1). Our receiver times the first Ja frame it decodes, which on these
 * lines is the second (the first decodes wrong, as it always has): that
 * frame's start, a whole descriptor (ja_bits, 2 a symbol) after Ja's,
 * is what the figure is checked against (within 2 samples: it comes from
 * the receiver's timing) and printed beside it */
static void sd_phase_check(const scen_t *s, const out_t *o)
{
    const p34a_t *a = o->a; const p34d_t *d = o->d;
    double ja = qammod_delay(&a->mod) + (double)a->ja_sym * a->mod.sps + s->d_up;
    double frame = (double)a->ja_bits / 2 * a->mod.sps, at;
    double sd = (double)d->sd_at - 1;
    int k = (int)floor((d->ja_at - ja) / frame + 0.5), want, got = d->sd_ph1 - 1, diff;
    at = ja + k * frame;
    want = ((int)floor(sd - at + 0.5) % 48 + 48) % 48;
    diff = ((got - want) % 48 + 48 + 24) % 48 - 24;
    printf("  sd_phase48: %d (the simulated caller's Ja frame %d of its Ja: %d; from Ja's onset itself %d)\n",
           got, k, want, ((int)floor(sd - ja + 0.5) % 48 + 48) % 48);
    CHECK(d->sd_ph1 > 0); CHECK(a->ja_sym > 0); CHECK(k >= 0 && k <= 2);
    CHECK(diff >= -2 && diff <= 2);
}

int main(int argc, char **argv)
{
    out_t o;
    scen_t s;
    const int only = t_case_arg(argc, argv, NCASES);

    /* 1. no DIL, clean line */
    memset(&s, 0, sizeof s);
    s.rate = 3200; s.cn = 3; s.cd = 5; s.gain = 2000; s.d_down = 20; s.d_up = 24; s.seconds = 8;
    if (T_CASE(only, 1)) {
        run(&s, &o); report("no DIL, clean", &s, &o); check_good(&s, &o);
        sd_phase_check(&s, &o);
    }

    /* 2. DIL, echo of our own signal, noise, clock offset, carrier phase jump */
    s.dil_n = 12; s.echo = 0.1; s.snr_db = 38; s.ppm = 60; s.rot = 2.2; s.seconds = 10;
    if (T_CASE(only, 2)) {
        run(&s, &o); report("DIL, echo -20 dB, 38 dB, +60 ppm", &s, &o); check_good(&s, &o);
        CHECK(o.up_rate >= 24000);
    }

    /* 3. the same with SCR during the DIL and before CP, shaping in data mode, A-law, 3000 symbols/s */
    s.rate = 3000; s.cn = 2; s.cd = 3; s.scr_in_dil = 1; s.scr_syms = 400; s.sr_d = 1; s.ld_d = 2; s.alaw = 1;
    s.ppm = -60; s.rot = -1.1;
    if (T_CASE(only, 3)) {
        run(&s, &o); report("3000, SCR, shaping, A-law", &s, &o); check_good(&s, &o);
        sd_phase_check(&s, &o);
    }

    /* 4. a poor line: the upstream rate must come down, without errors */
    s.snr_db = 24; s.echo = 0.25;
    if (T_CASE(only, 4)) {
        run(&s, &o); report("24 dB line", &s, &o); check_good(&s, &o);
        CHECK(o.up_rate <= 16800);
    }

    /* 5. a long call on a good line: the receiver's loops must stay quiet on
     * the dense data constellation (they once wandered and cost a burst of
     * errors every 20 s or so) */
    memset(&s, 0, sizeof s);
    s.rate = 3200; s.cn = 3; s.cd = 5; s.gain = 2000; s.d_down = 20; s.d_up = 24; s.seconds = 90;
    s.snr_db = 50; s.echo = 0.1; s.ppm = 30;
    if (T_CASE(only, 5)) {
        run(&s, &o); report("90 s, 50 dB", &s, &o); check_good(&s, &o);
        printf("    worst receiver error in data mode %.1f dB\n", 10 * log10((o.worst_mse + 1e-9) / 65536.0));
        CHECK(o.worst_mse < 65536 / 5000);      /* -37 dB */
        CHECK(o.up_rate >= 28800);              /* the rate is not taken from the moments after re-acquisition */
    }

    /* 6. the echo comes back late: a line driver that buffers 25 ms */
    memset(&s, 0, sizeof s);
    s.rate = 3200; s.cn = 3; s.cd = 5; s.gain = 2000; s.d_down = 20; s.d_up = 24; s.seconds = 10;
    s.snr_db = 45; s.echo = 0.25; s.echo_bulk = 200; s.dil_n = 6;
    if (T_CASE(only, 6)) {
        run(&s, &o); report("echo -12 dB, 25 ms late", &s, &o); check_good(&s, &o);
        CHECK(o.up_rate >= 28800);
    }

    /* 7. nobody tells us how late: the modem measures it during TRN1d */
    s.echo_bulk = 700; s.echo_auto = 1;
    if (T_CASE(only, 7)) {
        run(&s, &o); report("echo 88 ms late, measured", &s, &o); check_good(&s, &o);
        printf("    echo delay found: %d samples (the echo path starts at %d)\n", o.echo_delay, 700 + 9);
        CHECK(o.echo_delay >= 700 + 9 - 12 && o.echo_delay <= 700 + 9);
        CHECK(o.up_rate >= 28800);
    }
    /* the same search on a line without any echo must do no harm */
    s.echo = 0; s.echo_bulk = 0;
    if (T_CASE(only, 8)) {
        run(&s, &o); report("no echo, measured", &s, &o); check_good(&s, &o);
        CHECK(o.up_rate >= 28800);
    }
    /* and a short one */
    s.echo = 0.25; s.echo_bulk = 0;
    if (T_CASE(only, 9)) {
        run(&s, &o); report("echo at once, measured", &s, &o); check_good(&s, &o);
        CHECK(o.echo_delay <= 9);
        CHECK(o.up_rate >= 28800);
    }

    /* a weak echo smeared over many samples, under noise (a U.S. Robotics 5686
     * on the bench: 25 dB below what we send, 34 ms late, no tap standing out
     * and a long tail): the measurement must still find where it starts,
     * on every one of these lines: each line a case (10 .. 21); the last
     * one says on how many of those that ran the start was missed */
    {
        int k, missed = 0;
        for (k = 0; k < 12; k++) {
            if (!T_CASE(only, 10 + k)) continue;
            memset(&s, 0, sizeof s);
            s.rate = 3200; s.cn = 3; s.cd = 5; s.gain = 2000; s.d_down = 20; s.d_up = 24; s.seconds = 10;
            s.snr_db = 22; s.echo_spread = 1; s.echo_bulk = 259; s.echo_auto = 1; s.dil_n = 6; s.nseed = k;
            run(&s, &o);
            if (!(o.echo_delay >= 259 + 9 - 12 && o.echo_delay <= 259 + 11)) {
                missed++;
                printf("    weak smeared echo, noise %d: delay found %d (the echo path starts at %d)\n", k, o.echo_delay, 259 + 9);
            }
            if (only) CHECK(missed == 0);
            if (k == 11) {
                printf("  weak smeared echo 34 ms late: found on %d of 12 lines\n", 12 - missed);
                if (!only) CHECK(12 - missed == 12);
            }
        }
    }

    /* ---- rate renegotiation (9.6) and cleardown (9.7) ---- */
    memset(&s, 0, sizeof s);
    s.rate = 3200; s.cn = 3; s.cd = 5; s.gain = 2000; s.d_down = 20; s.d_up = 24; s.seconds = 6;
    s.snr_db = 45; s.echo = 0.1; s.ppm = 30; s.dil_n = 6;

    /* 8. the caller renegotiates and asks for a lower downstream rate */
    s.a_reneg_ms = 1000; s.a_reneg_kd = 30;
    if (T_CASE(only, 22)) {
        run(&s, &o); report("caller renegotiates, K 32 -> 30", &s, &o);
        printf("    back in data mode %.0f ms after the request; peer saw Rd %d + %d units (%d bad); up after: %ld bits, %ld bad\n",
               (o.d_data2_at - o.ev_at) / 8.0, o.a->rd_units, o.a->rdbar_units, o.a->rd_bad, o.up_bits2, o.up_bad2);
        CHECK_EQ_I(o.req_rc, 0);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK_EQ_I(o.a->renegs, 1);
        CHECK_EQ_I(o.a->rd_units, 64); CHECK_EQ_I(o.a->rdbar_units, 4); CHECK_EQ_I(o.a->rd_bad, 0);   /* 384 T and 24 T */
        CHECK_EQ_I(o.down_rate, (30 + 6) * 8000 / 6);
        CHECK_EQ_I(o.a->dec_bad, 0); CHECK_EQ_I(o.a->b1d_bad, 0);
        CHECK(o.ev_at > 0 && o.d_data2_at > o.ev_at && o.d_data2_at < o.ev_at + 8000);
        /* downstream: data frame alignment kept, no bit lost or invented across it */
        CHECK(o.down_bits > 265000); CHECK_EQ_I(o.down_bad, 0);
        /* upstream: clean before, clean after */
        CHECK_EQ_I(o.up_bad_before, 0);
        CHECK(o.up_bits2 > 80000); CHECK_EQ_I(o.up_bad2, 0);
        CHECK(o.a_tx); CHECK(o.a_rx);
    }

    /* 9. the same with SCR before the CP, as 9.6.2.1.2 allows */
    s.a_reneg_kd = 0; s.a_reneg_scr = 300;
    if (T_CASE(only, 23)) {
        run(&s, &o); report("caller renegotiates, SCR first", &s, &o);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.a->renegs, 1);
        CHECK_EQ_I(o.down_bad, 0); CHECK(o.up_bits2 > 80000); CHECK_EQ_I(o.up_bad2, 0);
    }
    s.a_reneg_ms = 0; s.a_reneg_scr = 0;

    /* 10. the caller clears down: CP with drn = 0 */
    s.a_clear_ms = 1000;
    if (T_CASE(only, 24)) {
        run(&s, &o); report("caller clears down", &s, &o);
        printf("    call ended %.0f ms after the request\n", (o.d_end_at - o.ev_at) / 8.0);
        CHECK_EQ_I(o.state, P34_FAILED); CHECK_EQ_I(o.error, P34_ERR_CLEARDOWN);
        CHECK(o.ev_at > 0 && o.d_end_at > o.ev_at && o.d_end_at < o.ev_at + 4000);
        CHECK_EQ_I(o.up_bad_before, 0); CHECK_EQ_I(o.down_bad, 0);
        CHECK(o.silent_after_end);
    }
    s.a_clear_ms = 0;

    /* 11. we renegotiate (9.6.1.1) */
    s.d_reneg_ms = 1000;
    if (T_CASE(only, 25)) {
        run(&s, &o); report("we renegotiate", &s, &o);
        printf("    back in data mode %.0f ms after the request\n", (o.d_data2_at - o.ev_at) / 8.0);
        CHECK_EQ_I(o.req_rc, 0);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK_EQ_I(o.a->renegs, 1);
        CHECK_EQ_I(o.a->rd_units, 64); CHECK_EQ_I(o.a->rdbar_units, 4); CHECK_EQ_I(o.a->rd_bad, 0);
        CHECK(o.ev_at > 0 && o.d_data2_at > o.ev_at && o.d_data2_at < o.ev_at + 8000);
        CHECK(o.down_bits > 280000); CHECK_EQ_I(o.down_bad, 0);   /* B1d once the caller's CP is in */
        CHECK_EQ_I(o.up_bad_before, 0);
        CHECK(o.up_bits2 > 80000); CHECK_EQ_I(o.up_bad2, 0);
    }
    s.d_reneg_ms = 0;

    /* 12. we clear down: MP with drn = 0, then silence */
    s.d_clear_ms = 1000;
    if (T_CASE(only, 26)) {
        run(&s, &o); report("we clear down", &s, &o);
        printf("    call ended %.0f ms after the request\n", (o.d_end_at - o.ev_at) / 8.0);
        CHECK_EQ_I(o.req_rc, 0);
        CHECK_EQ_I(o.state, P34_FAILED); CHECK_EQ_I(o.error, P34_ERR_HANGUP);
        CHECK(o.a->clear_seen);
        CHECK_EQ_I(o.a->rd_units, 64); CHECK_EQ_I(o.a->rdbar_units, 4);
        CHECK(o.ev_at > 0 && o.d_end_at > o.ev_at && o.d_end_at < o.ev_at + 8000);
        CHECK_EQ_I(o.down_bad, 0); CHECK_EQ_I(o.up_bad_before, 0);
        CHECK(o.silent_after_end);
    }
    s.d_clear_ms = 0;

    /* 14. the caller asks for silence in the renegotiation, to work on its
     * echo canceller (CPs, 9.6.1.2.4 to 9.6.1.2.6, Figure 10) */
    s.a_reneg_ms = 1000; s.a_reneg_sil = 1; s.a_reneg_kd = 31;
    if (T_CASE(only, 27)) {
        run(&s, &o); report("caller renegotiates with silence", &s, &o);
        printf("    back in data mode %.0f ms after the request; silence %d octets (%d not silent), Rt %d + %d units\n",
               (o.d_data2_at - o.ev_at) / 8.0, o.a->sil_octets, o.a->sil_bad, o.a->rt_units, o.a->rtbar_units);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK_EQ_I(o.a->renegs, 1);
        CHECK(o.a->sil_octets >= 6 * 20); CHECK_EQ_I(o.a->sil_bad, 0);
        CHECK_EQ_I(o.a->sil_octets % 6, 0);                     /* data frame alignment kept */
        CHECK_EQ_I(o.a->rt_units, 64); CHECK_EQ_I(o.a->rtbar_units, 4); CHECK_EQ_I(o.a->rd_bad, 0);
        CHECK_EQ_I(o.down_rate, (31 + 6) * 8000 / 6);
        CHECK_EQ_I(o.a->dec_bad, 0); CHECK_EQ_I(o.a->b1d_bad, 0);
        CHECK(o.down_bits > 250000); CHECK_EQ_I(o.down_bad, 0);
        CHECK_EQ_I(o.up_bad_before, 0);
        CHECK(o.up_bits2 > 60000); CHECK_EQ_I(o.up_bad2, 0);
    }
    s.a_reneg_ms = 0; s.a_reneg_sil = 0; s.a_reneg_kd = 0;

    /* 15. the line gets worse in mid-call: the upstream rate we allowed no
     * longer fits. We renegotiate it down (MP with a lower drn) until the
     * receiver is clean again. */
    s.snr2_ms = 1000; s.snr2_db = 28; s.seconds = 11;
    if (T_CASE(only, 28)) {
        run(&s, &o); report("line drops to 28 dB in mid-call", &s, &o);
        printf("    rate lowered %d time(s); after the last: %ld bits, %ld bad\n", o.d->rate_drops, o.up_bits2, o.up_bad2);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK(o.d->rate_drops >= 1 && o.d->rate_drops <= 3);
        CHECK(o.up_rate <= 19200 && o.up_rate >= 9600);
        CHECK_EQ_I(o.up_rate, o.a->up_rate);
        CHECK(o.up_bits2 > 40000); CHECK_EQ_I(o.up_bad2, 0);
        CHECK_EQ_I(o.down_bad, 0);
        CHECK_EQ_I(o.up_bad_before, 0);
    }
    s.snr2_ms = 0; s.seconds = 6;

    /* drop_mean (0.8.0 F20 addendum): the drop of case 28 over 16 noise
     * sequences. The rate it goes to comes from the error's mean over about
     * a second, which is the line's and the same for every sequence; one
     * 64-symbol reading of it was a coin toss between two bands (16800 in
     * 6 of 16, 19200 in the rest, against a mean of 30.4 dB) */
    if (T_CASE(only, 29)) {
        int k, first = -1, same = 1;
        s.snr2_ms = 1000; s.snr2_db = 28; s.seconds = 4;
        printf("  drop_mean: the line drops to 28 dB 1 s into data mode, 16 noise sequences: the rate after the first drop\n   ");
        for (k = 0; k < 16; k++) {
            s.nseed = 100 + k;
            run(&s, &o);
            printf(" %d", o.up_rate);
            if (k == 0) first = o.up_rate;
            if (o.up_rate != first || o.d->rate_drops != 1 || o.state != P34_DATA) same = 0;
        }
        printf("\n");
        CHECK(same); CHECK(first >= 9600 && first <= 19200);
        s.snr2_ms = 0; s.seconds = 6; s.nseed = 0;
    }

    /* slow_line (0.8.0 F20, v90d's WebTV on an HT802): a start-up that took
     * 26400 on a line whose data mode gives about 28.5 dB, under the error
     * watch's limit for that rate (29.2 dB) by less than the error's own
     * swing: the watch must still drop the rate. While any one symbol under
     * the limit started its second again, the rate was never dropped, and
     * the call lost a few per cent of its frames with no retrain */
    if (T_CASE(only, 30)) {
        double snr0 = s.snr_db;
        s.snr_db = 45; s.max_up = 26400; s.snr2_ms = 100; s.snr2_db = 27.4; s.seconds = 12;
        run(&s, &o); report("slow_line: 26400 taken, then the line gives 28.5 dB", &s, &o);
        printf("    rate lowered %d time(s), the receiver's error now %.1f dB, upstream now %d bit/s; worst error from 1 s %.1f dB\n",
               o.d->rate_drops, v34up_snr_db10(o.d->up.rx.mse) / 10.0, o.up_rate, v34up_snr_db10(o.worst_mse) / 10.0);
        CHECK_EQ_I(o.state, P34_DATA);
        CHECK(o.d->rate_drops >= 1); CHECK(o.up_rate <= 24000);
        CHECK_EQ_I(o.up_rate, o.a->up_rate);
        s.snr_db = snr0; s.max_up = 0; s.snr2_ms = 0; s.seconds = 6;
    }

    /* burst_cap (0.8.0 F13): line B's burst at 35 dB (46 to 113 bits in
     * 100 ms, 31200 up, a step over V.34's rule) measured on the receiver
     * here (tools/burst-sweep.sh: SNR 33 to 39 dB, echo -20 to -32 dB, 6
     * alignments, 16 noise sequences, V.90's upstream and V.34's): at the
     * rate TRN's rule gives, no wrong bit in any of the 4032 cells; a step
     * over it, bursts in 8 of 2016 V.90 cells, at 33 to 36 dB, alignments 1
     * and 3. The cap explains it. Pinned at the worst of them, 35 dB and
     * alignment 3, echo -20 dB: 16 noise sequences, each 4 s of data at the
     * rule's rate with no wrong bit */
    if (T_CASE(only, 31)) {
        scen_t b;
        int k, bad = 0, rmin = 99999, rmax = 0;
        memset(&b, 0, sizeof b);
        b.rate = 3200; b.cn = 3; b.cd = 5; b.gain = 2000; b.d_down = 20; b.d_up = 24 + 3;
        b.snr_db = 35; b.echo = 0.1; b.seconds = 4; b.snr2_ms = 4000; b.snr2_db = 35;
        for (k = 0; k < 16; k++) {
            b.nseed = k;
            run(&b, &o);
            if (o.state != P34_DATA || o.up_bad2 != 0 || o.up_bits2 < 3L * o.up_rate) bad++;
            if (o.up_rate < rmin) rmin = o.up_rate;
            if (o.up_rate > rmax) rmax = o.up_rate;
        }
        printf("  burst_cap: 35 dB, alignment 3, echo -20 dB, 16 noise sequences: %d with a wrong bit or no data; up %d to %d bit/s\n",
               bad, rmin, rmax);
        CHECK_EQ_I(bad, 0); CHECK(rmin >= 26400);
    }

    /* frames_rd (line E review I1): a whole-symbol shift of the caller's
     * stream (80 samples, 2 s into data mode) trips the frame watch, and our
     * Rd at the same ceiling follows. A caller that answers it: data again,
     * no retrain. One that ignores it: at 9.6.1's time the retrain 0.7.7
     * made, cause rx_frames, also when the call has already spent its
     * retrain for an unanswered Rd (P34_RD_SPENT): never the caller-gone
     * end, at the second slip or any */
    if (T_CASE(only, 32)) {
        int v;
        s.shift_ms[0] = 2000; s.shift_n = 80; s.seconds = 22;
        for (v = 0; v < 3; v++) {
            s.ignore_rd = v > 0; s.rd_spent = v == 2;
            run(&s, &o);
            report(v == 0 ? "frames_rd: a shift, the caller answers our Rd" : v == 1 ? "frames_rd: a shift, our Rd ignored"
                   : "frames_rd: a shift, our Rd ignored, retrain spent", &s, &o);
            printf("    shifts %d; state %d, retrain why %d, rd_unanswered %d, renegotiations %d; delivered from the frames event to the new B1 %ld\n", o.shifts, o.state,
                   o.retrain_ours, o.rd_unanswered, o.a->renegs, o.fr_leak);
            CHECK_EQ_I(o.fr_leak, 0);
            CHECK_EQ_I(o.shifts, 1);
            if (v == 0) { CHECK_EQ_I(o.state, P34_DATA); CHECK(o.a->renegs >= 1); }
            else {
                CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.retrain_ours, WHY_RX_FRAMES);
                CHECK_EQ_I(o.rd_unanswered, v == 2 ? P34_RD_SPENT : 0);
            }
        }
        s.shift_ms[0] = 0; s.shift_n = 0; s.ignore_rd = 0; s.rd_spent = 0; s.seconds = 6;
    }

    /* up_after_drop (0.8.0, audit §6): the line at 36 dB, 26 dB from 1 s
     * to 6 s into data mode (a drop), then 36 dB again: within 20 s of the
     * recovery our Rd takes the upstream back up, to the rate of before or
     * one step under it (data mode's measure of the line can sit a dB under
     * TRN2d's) */
    if (T_CASE(only, 33)) {
        double snr0 = s.snr_db;
        s.snr_db = 36; s.snr2_ms = 1000; s.snr2_db = 26; s.snr3_ms = 6000; s.snr3_db = 36; s.seconds = 30;
        run(&s, &o); report("up_after_drop: 36, 26, 36 dB", &s, &o);
        printf("    upstream %d bit/s, at 26 dB %d (drops %d), back at %d bit/s %.1f s after the line recovered\n",
               o.up_rate1, o.up_rate_low, o.d->rate_drops, o.up_rate,
               o.up_back_at < 0 ? -1.0 : (o.up_back_at - o.d_data_at - s.snr3_ms * 8) / 8000.0);
        CHECK_EQ_I(o.state, P34_DATA);
        CHECK(o.up_rate_low < o.up_rate1); CHECK(o.d->rate_drops >= 1);
        CHECK(o.up_rate >= o.up_rate1 - 2400 && o.up_rate > o.up_rate_low);
        CHECK(o.up_back_at >= 0 && o.up_back_at - o.d_data_at - s.snr3_ms * 8 <= 8000 * 20);
        CHECK_EQ_I(o.up_bad2, 0);
        s.snr_db = snr0; s.snr2_ms = 0; s.snr3_ms = 0; s.seconds = 6;
    }

    /* 16. and when it becomes unusable altogether: the renegotiation cannot
     * complete either, and that is a retrain */
    s.snr2_ms = 1000; s.snr2_db = 3; s.seconds = 27;
    if (T_CASE(only, 34)) {
        run(&s, &o); report("line drops to 3 dB in mid-call", &s, &o);
        printf("    retrain asked for %.1f s after the line went bad\n", (o.d_end_at - o.ev_at) / 8000.0);
        CHECK_EQ_I(o.state, P34_RETRAIN); CHECK(o.d->retrain_ours);
        CHECK(o.ev_at > 0 && o.d_end_at > o.ev_at && o.d_end_at < o.ev_at + 15000 * 8);
    }
    s.snr2_ms = 0; s.seconds = 6;

    /* 17. the caller gives the start-up up in Phase 4 and asks for a retrain
     * (as a U.S. Robotics 56K did, 0.7 s into our MP, and an Agere modem
     * behind a FRITZ!Box 1 s into it, 2026-11-28): we hear its Tone A there
     * too, not only in data mode. Its guard tone as V.34 10.1.2.1 has it, at
     * the nominal power and 1 dB above Tone A (case 30); at the INFO
     * sequences' ratio, 7 dB under the nominal power (31); none (32) */
    {
        static const char *const what[3] = { "Tone A during our MP, guard 1 dB above",
                                             "Tone A during our MP, guard 7 dB down", "Tone A during our MP, no guard" };
        int g;
        for (g = 0; g < 3; g++) {
            s.a_tone_ms = 1; s.a_guard = g; s.seconds = 30;
            if (!T_CASE(only, 35 + g)) continue;
            run(&s, &o); report(what[g], &s, &o);
            printf("    retrain taken up %.0f ms after the tone began\n", (o.d_end_at - o.tone_at) / 8.0);
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK(!o.d->retrain_ours);
            CHECK(o.tone_at > 0 && o.d_end_at > o.tone_at + 50 * 8 && o.d_end_at < o.tone_at + 200 * 8);
        }
    }
    s.a_tone_ms = 0; s.a_guard = 0; s.seconds = 9;        /* no mid-call event here: the whole run */

    /* 18. a caller that needs 0.8 s of TRN2d before the MP (a U.S. Robotics
     * 56K of 1998 gave up with 0.3 s and connected with 0.9 s) */
    s.a_trn2d_ms = 800;
    if (T_CASE(only, 38)) {
        run(&s, &o); report("a caller that needs 0.8 s of TRN2d", &s, &o);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK(o.up_bits > 10000); CHECK_EQ_I(o.up_bad, 0); CHECK_EQ_I(o.down_bad, 0);
    }
    s.a_trn2d_ms = 0;

    /* 13. a renegotiation that never gets anywhere (the caller sends S,
     * S-bar and then SCR for ever): 9.6.1 asks for a retrain */
    s.a_reneg_ms = 500; s.a_reneg_scr = 1000000; s.seconds = 7;
    if (T_CASE(only, 39)) {
        run(&s, &o); report("renegotiation stalls", &s, &o);
        CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0);
        CHECK(o.d->retrain_ours);
    }
    s.a_reneg_ms = 0; s.a_reneg_scr = 0; s.seconds = 6;

    /* not in data mode: both requests are refused (with case 34) */
    if (T_CASE(only, 39)) {
        static p34d_t d0; p34d_cfg c0;
        memset(&c0, 0, sizeof c0);
        c0.sym_rate = 3200; c0.car_num = 3; c0.car_den = 5; c0.uinfo = 91;
        CHECK_EQ_I(p34d_init(&d0, &c0), 0);
        CHECK_EQ_I(p34d_renegotiate(&d0), -1);
        CHECK_EQ_I(p34d_cleardown(&d0), -1);
        CHECK_EQ_I(p34d_retrain(&d0), -1);
    }

    /* 21. the caller falls silent in our MP, and no CP ever comes: V.90
     * 9.4.1 has us retrain if B1 has not come within 15 s plus 5 round
     * trips of INFO1a (where this engine starts), whatever the state */
    s.a_mute_ms = 1; s.seconds = 30;
    if (T_CASE(only, 40)) {
        long lim = 15000L * 8 + 5L * (s.d_down + s.d_up);
        run(&s, &o); report("the caller silent in our MP", &s, &o);
        printf("    retrain of ours %.3f s after INFO1a (limit %.3f s)\n", o.d_end_at / 8000.0, lim / 8000.0);
        CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK_EQ_I(o.d->retrain_ours, WHY_OURS);
        CHECK(o.d_end_at >= lim && o.d_end_at < lim + 8 * 20);
    }
    s.a_mute_ms = 0; s.seconds = 9;

    /* 9.4.1's limit is from INFO1a, before Ri too: directly at the
     * engine, waiting for the first S with its clock past the limit.
     * Before audit 2 the watch began at Ri and this was no retrain */
    if (T_CASE(only, 41)) {
        static p34d_t d0; p34d_cfg c0;
        memset(&c0, 0, sizeof c0);
        c0.sym_rate = 3200; c0.car_num = 3; c0.car_den = 5; c0.uinfo = 91;
        CHECK_EQ_I(p34d_init(&d0, &c0), 0);
        d0.state = P34_WAIT_S; d0.now = 15001L * 8 + 5 * c0.rtd;
        (void)p34d_tick(&d0, 0);
        printf("  waiting for S past 9.4.1's limit: state %d, retrain ours %d\n", (int)d0.state, (int)d0.retrain_ours);
        CHECK_EQ_I(d0.state, P34_RETRAIN); CHECK_EQ_I(d0.retrain_ours, WHY_OURS);
        /* and in Phase 4's silence (the caller's CPs: Ed, silence, Rt),
         * which outside a renegotiation is a pre-data state too */
        {
            static const p34d_state st[] = { P34_SIL, P34_RT };
            int k;
            for (k = 0; k < 2; k++) {
                CHECK_EQ_I(p34d_init(&d0, &c0), 0);
                d0.state = st[k]; d0.now = 15001L * 8 + 5 * c0.rtd;
                (void)p34d_tick(&d0, 0);
                CHECK_EQ_I(d0.state, P34_RETRAIN); CHECK_EQ_I(d0.retrain_ours, WHY_OURS);
            }
        }
    }

    /* 20. the caller renegotiates just as the upstream gets worse: our MP's
     * upstream ceiling is what the renegotiation's own signals show, not
     * TRN2d's (a caller whose B1 came at a rate nothing could decode any
     * more lost the call, V.34 the same, 2026-11-28) */
    s.a_reneg_ms = 1000; s.snr2_ms = 1000; s.snr2_db = 28; s.seconds = 6;
    if (T_CASE(only, 42)) {
        run(&s, &o); report("caller renegotiates as the line drops to 28 dB", &s, &o);
        printf("    back in data mode %.0f ms after the request; up after: %ld bits, %ld bad\n",
               (o.d_data2_at - o.ev_at) / 8.0, o.up_bits2, o.up_bad2);
        CHECK_EQ_I(o.req_rc, 0);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK_EQ_I(o.a->renegs, 1); CHECK_EQ_I(o.d->rate_drops, 0);
        CHECK(o.up_rate <= 21600 && o.up_rate >= 14400); CHECK_EQ_I(o.up_rate, o.a->up_rate);
        CHECK(o.up_bits2 > 40000); CHECK(o.up_bad2 * 1000 <= o.up_bits2);
        CHECK_EQ_I(o.down_bad, 0);
    }
    s.a_reneg_ms = 0; s.snr2_ms = 0; s.seconds = 6;

    /* 22. we renegotiate behind a 300 ms round trip: MP waits for this
     * renegotiation's CP (9.6.1.1.1), not Phase 4's. Data mode comes back
     * no sooner than the caller's answer can, and the caller's S, which
     * answers our Rd, is not taken for a renegotiation of its own */
    s.d_down = s.d_up = 1200; s.d_reneg_ms = 1000; s.seconds = 6;
    if (T_CASE(only, 43)) {
        run(&s, &o); report("we renegotiate, 300 ms round trip", &s, &o);
        printf("    back in data mode %.0f ms after the request; the caller's own renegotiations seen %d\n",
               (o.d_data2_at - o.ev_at) / 8.0, o.far_renegs);
        CHECK_EQ_I(o.req_rc, 0);
        CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.error, 0);
        CHECK_EQ_I(o.a->renegs, 1); CHECK_EQ_I(o.far_renegs, 0);
        CHECK(o.ev_at > 0 && o.d_data2_at > o.ev_at + s.d_down + s.d_up && o.d_data2_at < o.ev_at + 8000);
        CHECK_EQ_I(o.down_bad, 0); CHECK_EQ_I(o.up_bad_before, 0);
        CHECK(o.up_bits2 > 60000); CHECK_EQ_I(o.up_bad2, 0);
    }
    s.d_down = 20; s.d_up = 24; s.d_reneg_ms = 0;

    /* 23. the caller hangs up in data mode and the line brings noise or a
     * reorder tone in its place, as loud as the caller or louder: nothing
     * that our receiver's signal watch takes for silence. The receiver's
     * error starts our renegotiation, no S answers its Rd, and when 9.6.1's
     * time runs out we retrain, once (0.8.0: noise may have hidden our Rd
     * from a caller still there; the answerer ends the call when that
     * retrain's Phase 2 hears nobody, test_data_end). Case 43: a call that
     * has had that retrain ends as lost at the time limit. (Case 29 is the
     * caller still there under noise, which answers and is retrained) */
    {
        static const int lv[4] = { 600, 2000, 8000, -1000 };
        static const char *const what[4] = { "the caller gone, noise RMS 600", "the caller gone, noise RMS 2000",
                                             "the caller gone, noise RMS 8000", "the caller gone, a reorder tone" };
        int g;
        for (g = 0; g < 4; g++) {
            if (!T_CASE(only, 44 + g)) continue;
            s.gone_ms = 1000; s.gone_rms = lv[g]; s.seconds = 20;
            run(&s, &o); report(what[g], &s, &o);
            printf("    retrain %.2f s after the caller went (why %d), rate lowered %d time(s)\n", (o.d_end_at - o.ev_at) / 8000.0,
                   o.retrain_ours, o.d->rate_drops);
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.retrain_ours, WHY_RX_LOST);
            CHECK_EQ_I(o.rd_unanswered, P34_RD_RETRAIN);
            CHECK(o.ev_at > 0 && o.d_end_at > o.ev_at && o.d_end_at < o.ev_at + 8 * 8000);
        }
        if (T_CASE(only, 48)) {
            s.gone_ms = 1000; s.gone_rms = 2000; s.seconds = 20; s.rd_spent = 1;
            run(&s, &o); report("the caller gone, noise RMS 2000, the call's retrain for an unanswered Rd spent", &s, &o);
            printf("    call ended %.2f s after the caller went\n", (o.d_end_at - o.ev_at) / 8000.0);
            CHECK_EQ_I(o.state, P34_FAILED); CHECK_EQ_I(o.error, P34_ERR_CARRIER);
            CHECK(o.ev_at > 0 && o.d_end_at > o.ev_at && o.d_end_at < o.ev_at + 8 * 8000);
            CHECK(o.silent_after_end);
            s.rd_spent = 0;
        }
        s.gone_ms = 0; s.gone_rms = 0; s.seconds = 6;
    }

    for (int k = 0; k < 2; k++) {
        if (!T_CASE(only, 49 + k)) continue;
        s.a_tone_dil = 1; s.a_tone_ms = 1; s.a_guard = k ? 2 : 0;
        s.dil_n = 2; s.alaw = 1; s.seconds = 16;
        run(&s, &o);
        report(k ? "unguarded 2400 Hz during DIL" : "guarded Tone A during DIL", &s, &o);
        CHECK(o.tone_at > 0);
        if (k) {
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK_EQ_I(o.retrain_ours, WHY_OURS);
            CHECK(o.d_end_at > o.tone_at + 6000 * 8);       /* our limit, not the tone */
        } else {
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK(!o.retrain_ours);
            CHECK(o.d_end_at > o.tone_at + 50 * 8 && o.d_end_at < o.tone_at + 200 * 8);
        }
    }
    /* 51. the start-up's B1 clean on the line but wrong in its bits (a U.S.
     * Robotics Courier, test/fixtures usrb1): a retrain of ours, a step of the
     * start-up failed, where 0.8.2 ended the call (P34_ERR_B1). The caller's B1
     * right, the same scenario reaches data mode */
    for (int k = 0; k < 2; k++) if (T_CASE(only, 51)) {
        memset(&s, 0, sizeof s);
        s.rate = 3200; s.cn = 4; s.cd = 7; s.gain = 4000; s.snr_db = 40; s.d_down = s.d_up = 100;
        s.alaw = 1; s.scr_syms = 100; s.ld_d = 0; s.seconds = 9; s.dil_n = 8;
        s.b1_bad = k;
        run(&s, &o); report(k ? "a wrong B1 in the start-up" : "the same, B1 right", &s, &o);
        if (k) {
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK_EQ_I(o.retrain_ours, WHY_OURS);
            CHECK_EQ_I(o.up_bits, 0);               /* nothing of it delivered */
        } else {
            CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.up_bad, 0); CHECK(o.up_bits > 10000);
        }
    }
    /* 52. the start-up's B1 short: ones for 8 mapping frames (at least half
     * of any data frame), then other bits to the frame's end, the frame and
     * superframe kept (a D-Modem build of 2026-11: 10 of 15). V.34 asks no
     * receiver to reject it: data mode, the data clean, where 0.8.15 failed
     * the whole frame's count (more than 1 in 8 wrong) and retrained. Ones
     * for 2 frames only: more than 1 in 8 wrong at every boundary from half
     * the frame on, a retrain of ours as for a wrong B1 (51) */
    for (int k = 0; k < 2; k++) if (T_CASE(only, 52)) {
        memset(&s, 0, sizeof s);
        s.rate = 3200; s.cn = 4; s.cd = 7; s.gain = 4000; s.snr_db = 40; s.d_down = s.d_up = 100;
        s.alaw = 1; s.scr_syms = 100; s.ld_d = 0; s.seconds = 9; s.dil_n = 8;
        s.b1_ones = k ? 2 : 8;
        run(&s, &o); report(k ? "B1 ones for 2 frames, then other bits" : "B1 ones for 8 frames, then other bits", &s, &o);
        printf("     its B1: %d of %d bits wrong, P %d, passed at %d frames\n", (int)o.d->up.vrx.b1_errors,
               (int)o.d->up.vrx.b1_bits, (int)o.d->up.par.map.P, (int)o.d->up.vrx.b1_ok);
        if (k) {
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK_EQ_I(o.retrain_ours, WHY_OURS);
            CHECK_EQ_I(o.up_bits, 0);
        } else {
            CHECK_EQ_I(o.state, P34_DATA); CHECK_EQ_I(o.up_bad, 0); CHECK(o.up_bits > 10000);
            CHECK(o.d->up.vrx.b1_errors * 8 > o.d->up.vrx.b1_bits);     /* the whole frame's rule failed it */
            CHECK(o.d->up.vrx.b1_ok >= 8);
        }
    }
    /* 53, 54. a caller that never answers our Jd with S and asks for a
     * retrain instead (two callers behind FXS gateways, 2026-12): we
     * retrain, where 0.9.7 heard nothing but S there and ended the call,
     * P34_ERR_NO_S2 (or, the guard tone taken for S beside a carrier of
     * 1829 Hz, P34_ERR_DIL_END). 2400 Hz without the guard tone is not that
     * request: the retrain there is our own, at 9.3.1.5's limit */
    for (int k = 0; k < 2; k++) {
        static const int up[4][3] = { { 3200, 4, 7 }, { 3200, 3, 5 }, { 3000, 3, 5 }, { 3000, 2, 3 } };
        if (!T_CASE(only, 53 + k)) continue;
        for (int c = 0; c < 4; c++) {
            memset(&s, 0, sizeof s);
            s.rate = up[c][0]; s.cn = up[c][1]; s.cd = up[c][2];
            s.gain = 4000; s.snr_db = 40; s.d_down = s.d_up = 100;
            s.alaw = 1; s.scr_syms = 100; s.ld_d = 0; s.seconds = 16; s.dil_n = 2;
            s.a_tone_jd = 1; s.a_tone_ms = 1; s.a_guard = k ? 2 : 0;
            run(&s, &o);
            printf("  %d symbols a second, carrier %d/%d:\n", s.rate, s.cn, s.cd);
            report(k ? "unguarded 2400 Hz in place of S after Jd" : "guarded Tone A in place of S after Jd", &s, &o);
            CHECK(o.tone_at > 0);
            if (k) {
                CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK_EQ_I(o.retrain_ours, WHY_OURS);
                CHECK(o.d_end_at > o.tone_at + 3000 * 8);   /* our limit, not the tone */
            } else {
                CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0); CHECK(!o.retrain_ours);
                CHECK(o.d_end_at > o.tone_at + 50 * 8 && o.d_end_at < o.tone_at + 200 * 8);
            }
        }
    }
    /* 55, 56. the same request before our Sd: in place of the caller's
     * first S, and with its Ja (9.3.2.4: a caller that hears no Sd 1.5 s
     * into its Ja shall retrain). 57. silence there instead: the limits
     * retrain, where 0.9.7 ended the call (P34_ERR_NO_S, P34_ERR_JA) */
    for (int k = 0; k < 3; k++) {
        static const int up[4][3] = { { 3200, 4, 7 }, { 3200, 3, 5 }, { 3000, 3, 5 }, { 3000, 2, 3 } };
        if (!T_CASE(only, 55 + k)) continue;
        for (int c = 0; c < (k == 2 ? 2 : 4); c++) {
            memset(&s, 0, sizeof s);
            s.rate = up[c][0]; s.cn = up[c][1]; s.cd = up[c][2];
            s.gain = 4000; s.snr_db = 40; s.d_down = s.d_up = 100;
            s.alaw = 1; s.scr_syms = 100; s.ld_d = 0; s.seconds = 16; s.dil_n = 2;
            s.a_tone_p3 = k == 2 ? c + 1 : k + 1; s.a_tone_ms = 1;
            if (k == 2) s.a_mute_ms = 1;
            run(&s, &o);
            printf("  %d symbols a second, carrier %d/%d:\n", s.rate, s.cn, s.cd);
            report(k == 2 ? c ? "silence in place of Ja" : "silence in place of the first S"
                          : k ? "guarded Tone A in place of Ja" : "guarded Tone A in place of the first S", &s, &o);
            CHECK_EQ_I(o.state, P34_RETRAIN); CHECK_EQ_I(o.error, 0);
            if (k == 2) {
                CHECK_EQ_I(o.retrain_ours, WHY_OURS);
                CHECK(o.d_end_at > 5000 * 8 && o.d_end_at < 7000 * 8);
            } else {
                CHECK(o.tone_at > 0); CHECK(!o.retrain_ours);
                CHECK(o.d_end_at > o.tone_at + 50 * 8 && o.d_end_at < o.tone_at + 200 * 8);
            }
        }
    }
    T_REPORT("p34");
}
