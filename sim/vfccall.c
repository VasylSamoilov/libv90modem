/* sim/vfccall: a V.FC caller for the tests (sim/vfccall.h) */
#include <math.h>
#include <string.h>
#include "vfccall.h"
#include "../modem/sintab.h"

#define FS        8000
#define TWO_PI    6.283185307179586
#define ONSET_TO_800 11540      /* our 800 Hz at the answer tone's onset + 1.4425 s (spec 10 row 2) */
#define C_800_LEN 2416          /* 302 ms */
#define C_CH_GAP  4600          /* then the 1025 Hz channel: the answerer's alternation goes out
                                   116 + 423 ms after the 800 Hz ends, ours 40 ms after it */
#define CH_ALT    85            /* alternation symbols */
#define CH_ONES   203           /* where a real caller sends its message */
#define C1_AFTER_A0 520         /* C1 at the first frame boundary 65 ms after A0 is heard (its
                                   first copy's end): some 90 ms after A0 began (spec 4.3) */
static const uint32_t c_default[5] = {    /* spec 10 row 5, bit i = frame bit 15 + i */
    0x1C13EF0u, 0x1E25E55u, 0x1417E12u, 0x1C00E03u, 0x1207EF7u
};
static const uint8_t step_of[4] = { 3, 0, 2, 1 };       /* spec 3.4: first | second << 1 -> step */
/* our training 1's S-bar not before A0 heard + 5,855 (5,628 + 427 - 200):
 * our frames before it, scrambled on from the idle ones (as many as the
 * onset heard set), can pass for S and a reversal to the detector, as one
 * did with the onset 30 samples earlier (test_ans's line calls with the
 * 800 Hz reversed). Not heard as S until then: vfc_call's RX_S_FROM */
#define S_FROM_A0 5400
#define RX_PRE    (VFC_S1_LEN + VFC_SBAR_LEN)
#define RX_KNOWN  (VFC_TWO_LEN + VFC_ABS_LEN)       /* our training 1's symbols before its ones */
/* the WebTV box's frames (a field call, 2026-12-09): its C0 (frame bits 20
 * and 36 not the Courier's), and the frame it sends after C3 */
#define WEBTV_C0  0x1E13ED0u
#define WEBTV_CX  0x1700E08u

void vfccall_init(vfccall_t *c, v34_getbit_fn get, v34_putbit_fn put, void *user)
{
    memset(c, 0, sizeof *c);
    vfc_msgrx_init(&c->msg);
    c->n0 = -1;
    memcpy(c->c_cf, c_default, sizeof c->c_cf);
    c->ch_n = -30; c->ch_k = 0;
    v34_scr_init(&c->ch_scr, V34_GPC);
    c->ch_scr.sr = 0x555555u;       /* the alternation's channel bits, 0 1 a symbol */
    c->a0_heard = -1;
    vfc_f8rx_init(&c->f8, 2400, V34_GPA);
    c->s2.ones1 = 34; c->s2.ones2 = 404; c->s2.r_reps = 8; c->s2.e_reps = 4;
    vfccall_rate(c, VFC_R14400);
    vfc_rx_init(&c->rx, &c->sh, V34_GPA, put, user);
    c->get = get; c->user = user;
    c->t1_s = VFC_S1_LEN; c->t1_sw = 8628;
    c->ours_sw_at = 8628; c->ours_sw = -1;
    c->tx_gain = 4096;
}

void vfccall_webtv(vfccall_t *c)
{
    c->t1_s = 256;
    c->abs_extra = 1;
    c->t1_sw = 256 + VFC_SBAR_LEN + 7936;
    c->zeros_min = 506;
    c->c_cf[0] = WEBTV_C0;
    c->cx = WEBTV_CX; c->cx_reps = 5;
    c->ours_sw_at = RX_PRE + 7936;
}

void vfccall_restart_webtv(vfccall_t *c, v34_getbit_fn get, v34_putbit_fn put, void *user)
{
    vfccall_init(c, get, put, user);
    vfccall_webtv(c);
    c->n0 = 0;
    c->n = C_800_LEN + C_CH_GAP - 1;
}

void vfccall_late(vfccall_t *c, int32_t s2_abs_more)
{
    c->t1_late = 1;
    c->s2_abs_more = s2_abs_more < 0 ? 0 : s2_abs_more;
}

/* a training's next symbol (vfc_trn_next), the absolute segment abs_n
 * symbols longer (abs_extra; in sequence 2 s2_abs_more too): spec 5.2's
 * rule on (the scrambler on ones, the absolute map), the differential
 * segment from the symbol after them */
static unsigned trn_next(vfccall_t *c, unsigned d)
{
    static const uint8_t abs_q[4] = { 2, 1, 3, 0 };     /* index first | second << 1 */
    if (c->abs_done < c->abs_n && c->trn.seg == VFC_TS_DIFF && c->trn.k == 0) {
        unsigned b1 = (unsigned)vfc_scr_startup(&c->trn.scr, 1), b2 = (unsigned)vfc_scr_startup(&c->trn.scr, 1);
        c->abs_done++;
        c->trn.q = abs_q[b1 | b2 << 1];
        return c->trn.q;
    }
    return vfc_trn_next(&c->trn, d);
}

void vfccall_rate(vfccall_t *c, const vfc_rate_t *rate)
{
    unsigned i, bits = 0;
    for (i = 0; i < VFC_NRATES && vfc_rates[i].bps <= rate->bps; i++) bits |= vfc_rates[i].bit;
    c->rate = rate;
    c->s2.r = (uint16_t)vfc_r_of(bits); c->s2.e = (uint16_t)vfc_e_of(rate);
    vfc_shell_init(&c->sh, rate);
}

static void mod_begin(vfccall_t *c)
{
    vfc_mod_init(&c->mod, c->tx_gain);
    if (c->rx.b3200) vfc_mod_3200(&c->mod);
}

/* its sequence 2: the two bits of its symbol k (ones before the differential segment) */
static unsigned seq2_d(const vfccall_t *c, int k)
{
    const vfc_seq2_t *s = &c->s2;
    int pre = (int)vfc_trn_pre(VFC_S2_LEN) + c->abs_extra + c->s2_abs_more;
    if (k < pre) return 3;
    return (unsigned)vfc_seq2_bit(s, (uint32_t)(2 * (k - pre))) | (unsigned)vfc_seq2_bit(s, (uint32_t)(2 * (k - pre) + 1)) << 1;
}

/* its sequence 2, once ours has been heard and zeros_min of its zeros
 * have gone */
static void s2_begin(vfccall_t *c)
{
    if (c->s2_heard && c->stage == 2 && c->sym >= (uint32_t)(c->t1_sw + c->zeros_min)) {
        c->stage = 3; mod_begin(c); vfc_trn_init(&c->trn, V34_GPC, VFC_S2_LEN); c->sym = 0;
        c->abs_done = 0; c->abs_n = c->abs_extra + c->s2_abs_more;
    }
}

/* its training 1, from its first symbol */
static void t1_begin(vfccall_t *c)
{
    c->stage = 1; mod_begin(c); vfc_trn_init(&c->trn, V34_GPC, c->t1_s); c->sym = 0;
    c->abs_done = 0; c->abs_n = c->abs_extra;
}

/* ---- (0.9.0) its retrain request (vfccall_retrain) ---- */
#define RT_ALT    32        /* our alternation's symbols in a row: our answer */
#define RT_R_REPS 6         /* its R's copies before its E (a Courier's 6 or 7, vfcrt-2, -3) */
#define RT_SYNC   (2 + 23)

int vfccall_retrain(vfccall_t *c)
{
    if (!vfccall_data(c)) return -1;
    c->rt = 1; c->rt_sym = 0; c->rt_alt = 0; c->rt_px = c->rt_py = 0;
    c->rt_r = c->rt_e = c->rt_e_sent = 0;
    return 0;
}

/* in data mode with its request out: our pattern, the answerer's two
 * points 180 degrees apart, RT_ALT symbols in a row (each a half turn
 * from the last, within 26.6 degrees; no more than 9 dB under the
 * training's ring); then our R and E on 4-point decisions */
static void rt_watch(vfccall_t *c)
{
    int32_t x = c->rx.q.zr / 64, y = c->rx.q.zi / 64, pr = x * c->rt_px + y * c->rt_py, pi = y * c->rt_px - x * c->rt_py;
    c->rt_px = x; c->rt_py = y;
    if (x * x + y * y >= 2 * 64 * 64 / 8 && pr < 0 && 2 * (pi < 0 ? -pi : pi) <= -pr) c->rt_alt++;
    else c->rt_alt = 0;
    if (c->rt_alt < (c->rt_min_alt ? c->rt_min_alt : RT_ALT)) return;
    {
        unsigned q = c->rx.q.zr >= 0 ? (c->rx.q.zi >= 0 ? 0u : 3u) : (c->rx.q.zi >= 0 ? 1u : 2u);
        vfc_tdem_init(&c->rt_tdem, V34_GPA, q);
        c->rt_win = 0; c->rt_bits = 0;
        c->rx_stage = 6;
    }
}

/* its rate for its E: its own (rt_bps if set) if our R offers it, else the
 * fastest of ours under it (14400 at worst) */
static const vfc_rate_t *rt_rate(const vfccall_t *c)
{
    const vfc_rate_t *r, *own = c->rt_bps ? vfc_rate_of_bps(c->rt_bps) : c->rate;
    unsigned i, bits = 0;
    if (!own) own = c->rate;
    if (c->rt_r & own->bit) return own;
    for (i = 0; i < VFC_NRATES && vfc_rates[i].bps <= own->bps; i++) bits |= vfc_rates[i].bit;
    r = vfc_rate_best(c->rt_r & bits);
    return r ? r : VFC_R14400;
}

/* our answer on 4-point decisions: our R (two alike) starts its own
 * answer; our E (four alike) its data receiver from the next symbol */
static void rt_receive(vfccall_t *c)
{
    unsigned q = vfc_rx_dec4(&c->rx, QRX_CARRIER | QRX_TIMING, 12), b = vfc_tdem_put(&c->rt_tdem, q), i;
    for (i = 0; i < 2; i++) {
        unsigned w0;
        c->rt_win = c->rt_win >> 1 | (uint64_t)((b >> i) & 1u) << 63;
        if (++c->rt_bits < RT_SYNC + 32) continue;
        w0 = (unsigned)(c->rt_win >> 48);
        if (((unsigned)(c->rt_win >> 32) & 0xFFFFu) != w0) continue;
        if (vfc_rate_ok(w0)) {
            c->rt_r = (uint16_t)w0;
            if (c->rt == 1) {
                /* its answer from its next symbol, its E's rate now */
                const vfc_rate_t *r = rt_rate(c);
                c->rt = 2;
                /* Finish the current R on its original word boundary. */
                c->rt_sym = c->rt_early_r ? VFC_CD_REV + ((c->rt_sym - VFC_CD_PRE - VFC_CD_REV) & 7u) : 0;
                c->rt_e_sent = (uint16_t)(c->rt_e_none ? VFC_E_NONE : vfc_e_of(r));
                if (r != c->rate) vfccall_rate(c, r);
            }
            continue;
        }
        if (c->rt_bits >= RT_SYNC + 64 && ((unsigned)(c->rt_win >> 16) & 0xFFFFu) == w0 && ((unsigned)c->rt_win & 0xFFFFu) == w0
            && vfc_rate_e_bps(w0) == c->rate->bps) {
            c->rt_e = (uint16_t)w0;
            vfc_rx_data_begin(&c->rx, c->rate);
            c->rx_stage = 4;
            return;
        }
    }
}

/* its answer's next symbol, from its reversal (vfc_rn_q's i from
 * VFC_CD_PRE: its pattern went out before); 1: data from this symbol */
static int rt_push(vfccall_t *c)
{
    uint32_t i = VFC_CD_PRE + c->rt_sym, j;
    unsigned w;
    if (i >= VFC_CD_PRE + VFC_CD_REV) {
        j = (i - VFC_CD_PRE - VFC_CD_REV) / 8u;
        if (j >= RT_R_REPS + 4u && c->rt_e_none) { c->rt = 4; return 1; }
        if (j >= RT_R_REPS + 4u) {
            vfc_enc_init(&c->enc, &c->sh, c->rate, V34_GPC, c->get, c->user);
            c->rt = 3;
            return 1;
        }
        w = j < RT_R_REPS ? (c->rt_early_r ? c->rt_early_r : c->s2.r) : c->rt_e_sent;
    } else w = 0;
    vfc_mod_push_q(&c->mod, vfc_rn_q(&c->trn, i, 0, w));
    c->rt_sym++;
    return 0;
}

static void receive(vfccall_t *c, int16_t x)
{
    int32_t k;
    /* its zeros held past our sequence 2's S-bar (zeros_min): its
     * receiver already on our sequence 2 */
    if (c->rx_stage > 2) s2_begin(c);
    /* The 3200 restart sends S about 120 ms into the answer's T1. */
    if (c->rx.b3200 && !c->stage && c->a0_heard >= 0 && c->n >= c->a0_heard + 6360) t1_begin(c);
    /* a late caller (vfccall_late): its training 1 once ours has ended */
    if (c->t1_late && c->stage == 0 && c->ours_sw >= 0) {
        c->q_acc += (int32_t)x * x;
        if (++c->q_n == 40) {
            if (c->q_acc < 12400LL * 40 && c->t1_wait <= 0) t1_begin(c);
            else if (c->q_acc < 12400LL * 40) c->t1_wait -= 40;
            c->q_acc = 0; c->q_n = 0;
        }
    }
    /* our frames on 2400 Hz, from our start-up on */
    if (c->n0 >= 0 && c->n >= c->n0 && vfc_f8rx_tick(&c->f8, x)) {
        uint32_t f = c->f8.frame;
        if (c->n_heard < VFCCALL_HEARD) c->heard[c->n_heard++] = f;
        if (vfc_f8_step(f) == 0 && c->a0_heard < 0) c->a0_heard = c->n;
        if (f == c->c_cf[4]) c->a6_heard++;
    }
    /* our training's S: not before our frames (the start-up's probe is no S) */
    if (c->rx_stage == 0 && c->a0_heard < 0) return;
    if (c->rx_stage == 0 || c->rx_stage == 2) {
        if (c->rx_stage == 2) {
            /* our sequence 2's S after our silence: cut its zeros (once
             * zeros_min have gone) */
            c->e_acc += (int32_t)x * x;
            if (++c->e_n == 40) {
                if (c->stage == 2 && c->e_acc > 78000LL * 40) c->s2_heard = 1;
                c->e_acc = 0; c->e_n = 0;
            }
            s2_begin(c);
            if (!c->s2_heard) return;
        }
        if (vfc_rx_sdet(&c->rx, x) && (c->rx_stage != 0 || c->n >= c->a0_heard + S_FROM_A0)) {
            int i;
            vfc_rx_sync(&c->rx, 2 * VFC_SBAR_LEN + 1);
            if (c->rx_stage == 0) { vfc_trn_init(&c->known, V34_GPA, VFC_S1_LEN); for (i = 0; i < RX_PRE; i++) vfc_trn_next(&c->known, 3); }
            else { vfc_trn_init(&c->known, V34_GPA, VFC_S2_LEN); for (i = 0; i < VFC_S2_LEN + VFC_SBAR_LEN; i++) vfc_trn_next(&c->known, 3); }
            c->rx_stage++;
        }
        (void)vfc_rx_tick(&c->rx, x);
        return;
    }
    if (!vfc_rx_tick(&c->rx, x)) return;
    k = c->rx.q.nsym - 1;
    if (c->rx_stage == 1) {
        unsigned q = vfc_trn_next(&c->known, k + RX_PRE < c->ours_sw_at ? 3u : 0u);
        if (k >= RX_KNOWN && c->ours_sw < 0) {
            /* our switch in the bits of its decisions (as vfc_ans hears a
             * caller's), whatever it trains on */
            unsigned d = c->rx.q.zr >= 0 ? (c->rx.q.zi >= 0 ? 0u : 3u) : (c->rx.q.zi >= 0 ? 1u : 2u);
            unsigned b = vfc_tdem_put(&c->tdem, d), i;
            for (i = 0; i < 2 && c->ours_sw < 0; i++) {
                if ((b >> i) & 1u) { if (c->sw_ones < 1000) c->sw_ones++; c->sw_zeros = 0; }
                else if (c->sw_ones >= 1000 && ++c->sw_zeros == 16) c->ours_sw = k - 7;
            }
        }
        vfc_rx_known(&c->rx, q, QRX_EQ | QRX_CARRIER | (k > 300 ? QRX_TIMING : 0), k < 600 ? 10 : 11);
        if (k == RX_KNOWN - 1) vfc_tdem_init(&c->tdem, V34_GPA, q);
        /* its training 1: 25 ms after our switch reaches it (spec 5.3) */
        if (c->ours_sw >= 0 && k == c->ours_sw + 74 && !c->stage && !c->t1_late) t1_begin(c);
        if (c->ours_sw >= 0 && k == c->ours_sw + 200) {
            c->rx_stage = 2;
            if (c->rx.b3200) sdet_init(&c->rx.sd, 3200, 3, 5);
            else sdet_init(&c->rx.sd, 3429, 4, 7);
        }
    } else if (c->rx_stage == 3) {
        /* our sequence 2 after its S-bar: known through the absolute
         * segment, then 4-point decisions to our E (vfc_call.c's) */
        if (k < (int32_t)(VFC_TWO_LEN + VFC_ABS_LEN)) {
            unsigned q = vfc_trn_next(&c->known, 3);
            vfc_rx_known(&c->rx, q, QRX_EQ | QRX_CARRIER | (k > 300 ? QRX_TIMING : 0), k < 600 ? 10 : 11);
            if (k == (int32_t)(VFC_TWO_LEN + VFC_ABS_LEN) - 1) vfc_tdem_init(&c->tdem, V34_GPA, q);
        } else {
            unsigned q = vfc_rx_dec4(&c->rx, QRX_EQ | QRX_CARRIER | QRX_TIMING, 11), b = vfc_tdem_put(&c->tdem, q), i;
            for (i = 0; i < 2; i++) {
                unsigned e;
                c->win = (c->win >> 1) | ((uint64_t)((b >> i) & 1u) << 63);
                if (++c->nbits < 64 + 23) continue;
                e = (unsigned)(c->win >> 48);
                if (c->wait_sync) {
                    vfc_msgrx_bit(&c->msg, (b >> i) & 1u);
                    if (vfc_msgrx_done(&c->msg)) {
                        if (vfc_msgrx_zero(&c->msg)) c->messages++;
                        vfc_msgrx_init(&c->msg);
                    }
                }
                if (c->wait_sync && (uint32_t)c->win == 0xAAFFFFFFu &&
                    ((c->win >> 32) & 0xFFFFu) == e && vfc_rate_ok(e))
                    c->syncs++;
                if (((unsigned)(c->win >> 32) & 0xFFFFu) == e && ((unsigned)(c->win >> 16) & 0xFFFFu) == e
                    && ((unsigned)c->win & 0xFFFFu) == e && vfc_rate_e_bps((unsigned)e)) {
                    /* our E: data at its rate from the next symbol (an E on
                     * the first bit of a symbol pair: R and E are 16 bits) */
                    c->e_heard = (uint16_t)e;
                    if (vfc_rate_e_bps(e) == c->rate->bps) vfc_rx_data_begin(&c->rx, c->rate);
                    c->rx_stage = vfc_rate_e_bps(e) == c->rate->bps ? 4 : 5;
                    break;
                }
            }
        }
    } else if (c->rx_stage == 5) {
        qamrx_update(&c->rx.q, 0, 0, 0, 0);     /* our E not its rate: nothing to decode */
    } else if (c->rx_stage == 6) {
        rt_receive(c);
    } else {
        vfc_rx_data(&c->rx, QRX_EQ | QRX_CARRIER | QRX_TIMING, 12);
        if (c->rt == 1) rt_watch(c);
    }
}

static int16_t tone(vfccall_t *c, double hz, double amp)
{
    int16_t y = (int16_t)lrint(amp * sin(c->ph * (TWO_PI / 4294967296.0)));
    c->ph += (uint32_t)(hz / FS * 4294967296.0);
    return y;
}

/* the frame being sent: C0-C4, and between C3 and C4 the extra one (cx) */
static uint32_t ch_cur(const vfccall_t *c) { return c->ch_frame == 4 && c->ch_x < c->cx_reps ? c->cx : c->c_cf[c->ch_frame]; }

/* its channel's next data bit (after the alternation); -1: none (the end) */
static int ch_data(vfccall_t *c)
{
    int b;
    if (c->ch_bit < CH_ONES) { c->ch_bit++; return 1; }
    if (c->ch_end) return -1;
    b = c->ch_fbit < 15 ? (0x121B >> (14 - c->ch_fbit)) & 1 : (int)((ch_cur(c) >> (c->ch_fbit - 15)) & 1u);
    c->ch_bit++;
    if (++c->ch_fbit < 40) return b;
    /* a copy ends: the next (spec 10 row 5) */
    c->ch_fbit = 0; c->ch_copy++;
    if (c->ch_frame == 0) {
        if (c->a0_heard >= 0 && c->n >= c->a0_heard + C1_AFTER_A0) { c->ch_frame = 1; c->ch_copy = 0; }
    } else if (c->ch_frame < 4) {
        if (c->ch_copy == 4) { c->ch_frame++; c->ch_copy = 0; }
    } else if (c->ch_x < c->cx_reps) c->ch_x++;     /* an extra copy sent: C4 once all have */
    else if (c->a6_heard >= 2) c->ch_end = 1;
    return b;
}

/* its 1025 Hz channel: Re{ exp(j w n) SUM_k j^q[k] g[n - 10 k] } */
static int16_t ch_tx(vfccall_t *c)
{
    int32_t br = 0, bi = 0, k, lo, n = c->ch_n, cs, sn, y;
    while (10 * c->ch_k <= n + 30) {
        int32_t kk = c->ch_k;
        unsigned q = VFC_M8_OFF;
        if (kk == 0) q = c->ch_qq = 0;
        else if (kk < CH_ALT) q = c->ch_qq = (uint8_t)((c->ch_qq + 2u) & 3u);
        else {
            int d1 = ch_data(c), d2 = d1 < 0 ? -1 : ch_data(c);
            if (d1 >= 0) {
                int b1 = vfc_scr_startup(&c->ch_scr, d1), b2 = vfc_scr_startup(&c->ch_scr, d2 < 0 ? 1 : d2);
                q = c->ch_qq = (uint8_t)((c->ch_qq + step_of[b1 | b2 << 1]) & 3u);
            }
        }
        c->ch_q[kk & 7] = (uint8_t)q;
        c->ch_k++;
    }
    lo = n - 30 <= 0 ? 0 : (n - 30 + 9) / 10;
    for (k = lo; k < c->ch_k && 10 * k <= n + 30; k++) {
        const int16_t *g = vfc_c8_g[n - 10 * k + 30];
        switch (c->ch_q[k & 7]) {
        case 0: br += g[0]; bi += g[1]; break;
        case 1: br -= g[1]; bi += g[0]; break;
        case 2: br -= g[0]; bi -= g[1]; break;
        case 3: br += g[1]; bi -= g[0]; break;
        default: break;
        }
    }
    cs = sintab[((c->ch_ph >> 22) + SIN_N / 4) & SIN_MASK]; sn = sintab[(c->ch_ph >> 22) & SIN_MASK];
    c->ch_ph += (uint32_t)(((uint64_t)1025 << 32) / FS);
    c->ch_n++;
    y = (br * cs - bi * sn) >> 16;          /* g in Q1, the carrier Q15 */
    return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}

int16_t vfccall_tick(vfccall_t *c, int16_t x)
{
    int16_t y = 0;
    c->n++;
    receive(c, x);
    switch (c->stage) {
    case 0:
        if (c->n0 < 0 || c->n < c->n0) {
            /* the answer tone: 5 ms blocks above -40 dBm0 or so; our 800 Hz
             * at its onset (the first block's start) + 1.4425 s */
            c->t_acc += (int32_t)x * x;
            if (++c->t_n == 40) {
                if (c->t_acc > 100000LL * 40) {
                    if (c->tone == 0) c->n0 = c->n - 39 + ONSET_TO_800;
                    c->tone += 40;
                } else { c->tone = 0; c->n0 = -1; }
                c->t_acc = 0; c->t_n = 0;
            }
            break;
        } else {
            int32_t t = c->n - c->n0;
            c->tone = -1;
            /* (0.8.13) its phase reversed rev800 samples before its end */
            if (c->rev800 > 0 && t == C_800_LEN - c->rev800) c->ph += 0x80000000u;
            if (t < C_800_LEN) y = tone(c, 800, 6000);
            else if (t >= C_800_LEN + C_CH_GAP) y = ch_tx(c);
        }
        break;
    case 1: case 2:
        while (vfc_mod_want(&c->mod)) {
            vfc_mod_push_q(&c->mod, trn_next(c, c->sym < (uint32_t)c->t1_sw ? 3u : 0u));
            if (++c->sym == (uint32_t)c->t1_sw) c->stage = 2;
        }
        y = vfc_mod_out(&c->mod);
        break;
    case 3:
        while (vfc_mod_want(&c->mod)) {
            uint32_t end = 1991u + (uint32_t)c->abs_n;
            if (c->wait_sync) {
                uint32_t pre = vfc_trn_pre(VFC_S2_LEN) + (uint32_t)c->abs_n;
                if (c->syncs < c->wait_sync && c->s2.ones2 < 65534 &&
                    c->sym == pre + (c->s2.ones1 + VFC_MSG_BITS + c->s2.ones2) / 2u)
                    c->s2.ones2 += 2;
                end = pre + vfc_seq2_len(&c->s2) / 2u;
            }
            if (c->sym >= end) { c->stage = 4; vfc_enc_init(&c->enc, &c->sh, c->rate, V34_GPC, c->get, c->user); break; }
            vfc_mod_push_q(&c->mod, trn_next(c, seq2_d(c, (int)c->sym)));
            c->sym++;
        }
        if (c->stage == 3) { y = vfc_mod_out(&c->mod); break; }
        /* fall through: data from this very symbol (one not pushed would go out as a zero) */
    default:
        while (vfc_mod_want(&c->mod)) {
            /* (0.9.0) its retrain request: its point held, then its answer */
            if (c->rt == 1) {
                unsigned q = c->rt_early_r ? vfc_rn_q(&c->trn, c->rt_sym++, 0, c->rt_early_r) : c->trn.q;
                vfc_mod_push_q(&c->mod, q);
                continue;
            }
            if (c->rt == 2 && !rt_push(c)) continue;
            if (c->rt == 4) { vfc_mod_push(&c->mod, 0, 0); continue; }
            vfc_mod_push_pt(&c->mod, c->tx_units && c->tx_units->bps == c->rate->bps ? c->tx_units : c->rate,
                            vfc_enc_symbol(&c->enc), (c->trn.q + 2u) & 3u);
        }
        y = vfc_mod_out(&c->mod);
        break;
    }
    return y;
}
