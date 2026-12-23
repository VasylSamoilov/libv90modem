/* Phase 2 of V.34's half-duplex start-up (12.2): INFO0 both ways, the tone
 * exchange, then the source's line probing alone and the recipient's INFOh.
 * 12.2.1 and 12.2.2 are one procedure told twice: who called only settles
 * who has Tone B and who has Tone A, so it is written once here, for the
 * source and for the recipient. */
#include <string.h>
#include "fp34_priv.h"
#include "../modem/p2common.h"
#include "../modem/sintab.h"

#define TX_FLUSH 60             /* from the start of the last bit to its end on the line */
#define TX_DECAY 80             /* the shaped end of the carrier */
#define INFOH_BITS 51           /* Table 22 */
#define FLOOR_DB10 360          /* noise that follows the signal: 36 dB under it at best */
#define HI_DB10 10              /* the high carrier must be better by 1 dB */
#define PRE_DB10 2              /* a pre-emphasis filter must gain 0.2 dB */
#define TRN_35MS 30             /* TRN asked for: 1.05 s */
#define LIMIT_MS 20000          /* the whole of phase 2 */

static void go(fp34_p2_t *p, fp34_p2state s) { p->state = s; p->t = 0; }

static void send_info0(fp34_p2_t *p)
{
    info0_t i;
    uint8_t bits[INFO_MAX_BITS];
    memset(&i, 0, sizeof i);
    i.sr2743 = (p->sr_mask & FP34_SR_2743) != 0;
    i.sr2800 = (p->sr_mask & FP34_SR_2800) != 0;
    i.lo3000 = i.hi3000 = (p->sr_mask & FP34_SR_3000) != 0;
    i.lo3200 = i.hi3200 = (p->sr_mask & FP34_SR_3200) != 0;
    i.sr3429 = i.allow3429 = (p->sr_mask & FP34_SR_3429) != 0;
    i.pwr_reduce = 1;
    i.c1664 = 1;
    i.ack = p->got0;
    dpsktx_send(&p->tx, bits, info0a_build(&i, bits));
    p->had_tone = 0;
}

/* Table 22 */
static void send_infoh(fp34_p2_t *p)
{
    info0_t none;
    uint8_t bits[INFO_MAX_BITS];
    int n = INFO_HDR_BITS, k;
    unsigned crc;
#define PUT(v, w) do { for (k = 0; k < (w); k++) bits[n++] = (uint8_t)(((unsigned)(v) >> k) & 1); } while (0)
    memset(&none, 0, sizeof none);
    (void)info0a_build(&none, bits);            /* for the fill and the sync, the same */
    PUT(p->line.pwr_red, 3);
    PUT(p->line.trn_len, 7);
    PUT(p->line.hi, 1);
    PUT(p->line.preemph, 4);
    PUT(p->line.sr, 3);
    PUT(p->line.trn16, 1);
    crc = info_crc(bits + INFO_HDR_BITS, n - INFO_HDR_BITS);
    PUT(crc, 16);
    PUT(15, 4);
#undef PUT
    dpsktx_send(&p->tx, bits, n);
}

static int take_infoh(fp34_p2_t *p)
{
    const uint8_t *b = p->rx.frame;
    fp34_line l;
#define GET(at, w) (uint8_t)(b[at] | ((w) > 1 ? b[(at) + 1] << 1 : 0) | ((w) > 2 ? b[(at) + 2] << 2 : 0) \
                             | ((w) > 3 ? b[(at) + 3] << 3 : 0))
    l.pwr_red = GET(0, 3);
    l.trn_len = (uint8_t)(GET(3, 4) | GET(7, 3) << 4);
    l.hi = GET(10, 1);
    l.preemph = GET(11, 4);
    l.sr = GET(15, 3);
    l.trn16 = GET(18, 1);
#undef GET
    if (l.sr > 5 || l.preemph > 10) return 0;
    p->line = l;
    return 1;
}

void fp34_p2_init(fp34_p2_t *p, const fp34_cfg *cfg, int calling, int source, int entry,
                  const info0_t *far, const fp34_line *line)
{
    memset(p, 0, sizeof *p);
    p->calling = (uint8_t)calling; p->source = (uint8_t)source;
    p->level = cfg->level; p->max_rate = cfg->max_rate;
    p->sr_mask = cfg->sr_mask ? cfg->sr_mask : 0x3f;
    dpsktx_init(&p->tx, calling ? DPSK_FC_B : DPSK_FC_A, cfg->level, !calling);
    dpskrx_init(&p->rx, calling ? DPSK_FC_A : DPSK_FC_B);
    dpskrx_expect(&p->rx, INFO_PAYLOAD(INFO0A_BITS));
    if (far) { p->far = *far; p->got0 = 1; }
    if (line) p->line = *line;
    if (entry == FP34_P2_RETRAIN) go(p, P2H_SILENCE);
    else if (entry == FP34_P2_REDO) {
        dpsktx_on(&p->tx);
        dpskrx_expect(&p->rx, INFO_PAYLOAD(INFOH_BITS));
        go(p, source ? P2H_WAIT_INFOH : P2H_WAIT_TONE);
    } else { send_info0(p); go(p, P2H_INFO0); }
}

/* back to our tone, the far tone and its reversal awaited */
static void tones_again(fp34_p2_t *p)
{
    p->probing = 0; p->had_tone = 0; p->act_at = 0;
    dpsktx_on(&p->tx);
    dpskrx_expect(&p->rx, INFO_PAYLOAD(INFO0A_BITS));
    go(p, P2H_INFO0);
}

/* ---- what INFOh asks for ---- */

static int floor_db10(int sdr, int r)
{
    int64_t q = ((int64_t)1 << 40) / db10_lin(FLOOR_DB10), d = ((int64_t)1 << 40) / db10_lin(sdr);
    int64_t ovl = d > q ? d - q : 0;
    return probe_db10((int64_t)1 << 40, q + ovl / db10_lin(20 * r));
}

typedef struct { int snr[PROBE_NBIN + 1], lvl[PROBE_NBIN + 1], share[PROBE_NBIN + 1], sdr; } probed;

/* symbol rate k with r dB less power: what the equaliser would have, 0.1 dB,
 * on the better carrier with the best filter; -1: the source cannot send it */
static int choose(const fp34_p2_t *p, const probed *q, int k, int r, int filters, int *hi, int *pre)
{
    const info0_t *i = &p->far;
    int c, idx, ok[2], cs[2] = { -1, -1 }, cp[2] = { 0, 0 }, f = floor_db10(q->sdr, r);
    if (!((p->sr_mask >> k) & 1) && k != 0) return -1;      /* (2400 is every modem's) */
    ok[0] = k == 0 ? 1 : k == 1 ? i->sr2743 : k == 2 ? i->sr2800 : k == 3 ? i->lo3000 : k == 4 ? i->lo3200
          : i->sr3429 && i->allow3429;
    ok[1] = k == 3 ? i->hi3000 : k == 4 ? i->hi3200 : k == 5 ? 0 : ok[0];
    if (!ok[0] && !ok[1]) return -1;
    for (c = 0; c < 2; c++) {
        int none;
        if (!ok[c]) continue;
        cs[c] = none = band(q->snr, q->lvl, k, c, 0, r, f, q->share);
        for (idx = 1; filters && idx <= 10; idx++) {
            int v = band(q->snr, q->lvl, k, c, idx, r, f, q->share);
            if (v > cs[c]) { cs[c] = v; cp[c] = idx; }
        }
        if (cs[c] <= none + PRE_DB10) { cs[c] = none; cp[c] = 0; }
    }
    *hi = !ok[0] || (ok[1] && cs[1] > cs[0] + HI_DB10);
    *pre = cp[*hi];
    return cs[*hi];
}

/* the rate at that SNR: whole steps of 2400 bit/s under the ceilings first,
 * then what is in hand (9 dB and 3 dB a bit, as p2call) */
static int32_t score(const fp34_p2_t *p, int k, int snr)
{
    int fine = (int)((int64_t)(snr - 90) * p2_sr[k] * 16 / (30 * 2400)), n;
    int top = p2_top[k], cap = p->far.c1664 ? 14 : 12;
    if (top > cap) top = cap;
    if (p->max_rate && top > p->max_rate / 2400) top = p->max_rate / 2400;
    if (top < 1) top = 1;
    if (fine < 0) fine = 0;
    n = fine >> 4;
    return (int32_t)(n > top ? top : n < 1 ? 1 : n) * 4096 + fine;
}

static void decide(fp34_p2_t *p)
{
    probed q;
    int m, r, k, hi, pre, best_r = 0;
    int32_t best = -1;
    int64_t ptot = 0, gap = 0;
    for (m = 0; m <= PROBE_NBIN; m++) q.snr[m] = q.lvl[m] = 0;
    for (m = 1; m <= PROBE_NBIN; m++) {
        int snr, lvl;
        int64_t pw;
        proberx_bin(&p->prx, m, &snr, &lvl, &pw);
        if (probe_has_tone(m)) { q.snr[m] = snr; q.lvl[m] = lvl; ptot += pw; } else gap += pw;
    }
    q.sdr = gap > 0 ? probe_db10(ptot * 12, gap * 80) : 600;
    if (q.sdr > 600) q.sdr = 600;
    if (q.sdr < 0) q.sdr = 0;
    band_shares(q.lvl, q.share);
    for (r = 0; r <= (p->far.pwr_reduce ? 7 : 0); r++) {
        int32_t s = -1;
        for (k = 0; k < 6; k++) {
            int v = choose(p, &q, k, r, 0, &hi, &pre);
            int32_t c = v < 0 ? -1 : score(p, k, v);
            if (c > s) s = c;
        }
        if (s > best + 4) { best = s; best_r = r; }     /* less power has to be worth something */
    }
    best = -1;
    p->line.pwr_red = (uint8_t)best_r;
    for (k = 0; k < 6; k++) {
        int v = choose(p, &q, k, best_r, 1, &hi, &pre);
        int32_t c = v < 0 ? -1 : score(p, k, v);
        if (c <= best) continue;
        best = c;
        p->line.sr = (uint8_t)k; p->line.hi = (uint8_t)hi; p->line.preemph = (uint8_t)pre;
    }
    p->line.trn_len = TRN_35MS; p->line.trn16 = 0;
}

/* ---- the far tone's reversal, at the source ----
 * A repeated INFO0 and INFOh begin with reversals too. After a true one the
 * recipient is silent 10 ms later: its tone's power, 5 ms at a time (our own
 * tone and the guard tone fall in that filter's nulls), tells them apart
 * before our own reversal is due. */
static void tone_power(fp34_p2_t *p, int16_t x)
{
    int k;
    p->bre += ((int32_t)x * sintab[((p->bph >> 22) + SIN_N / 4) & SIN_MASK]) >> 15;
    p->bim += ((int32_t)x * sintab[(p->bph >> 22) & SIN_MASK]) >> 15;
    p->bph += p->calling ? TONEDET_2400 : TONEDET_1200;
    if (++p->bn < 40) return;
    for (k = 5; k > 0; k--) p->bpw[k] = p->bpw[k - 1];
    p->bpw[0] = (int64_t)p->bre * p->bre + (int64_t)p->bim * p->bim;
    p->bre = p->bim = 0; p->bn = 0;
}

/* 1: our own reversal is due now */
static int reversal(fp34_p2_t *p, int ev)
{
    if ((ev & DPSK_EV_REVERSAL) && !p->act_at) {
        p->act_at = p->now - DPSK_RX_REV_DELAY + TURN - DPSK_TX_DELAY;
        p->tone_pw = p->bpw[4];         /* before it */
    }
    if (!p->act_at || p->now < p->act_at) return 0;
    p->act_at = 0;
    return p->bpw[0] < p->tone_pw / 8;
}

static void reply(fp34_p2_t *p)
{
    dpsktx_reverse(&p->tx);
    p->probing = 0;
    go(p, P2H_REPLY);
}

int16_t fp34_p2_tick(fp34_p2_t *p, int16_t x)
{
    int ev = dpskrx_tick(&p->rx, x), far_bin = p->calling ? 16 : 8;
    int32_t out;

    if (p->state == P2H_DONE || p->state == P2H_FAILED) return dpsktx_tick(&p->tx);
    if (++p->t_all > MS(LIMIT_MS)) { dpsktx_off(&p->tx); p->probing = 0; go(p, P2H_FAILED); }
    if (p->source) tone_power(p, x);

    switch (p->state) {
    case P2H_INFO0:
        if (ev & DPSK_EV_FRAME) {
            int again = p->got0;
            info0a_parse(p->rx.frame, &p->far);
            p->got0 = 1;
            p->resend = again && !p->far.ack;
            p->tone_since = p->now;             /* its tone afresh */
            p->act_at = 0;
        }
        if (dpsktx_busy(&p->tx)) break;
        if (!p->had_tone) { p->had_tone = 1; p->own_from = p->now; }
        if (p->source && reversal(p, ev) && p->got0) { reply(p); break; }
        if (p->resend || (!p->got0 && p->rx.steady >= MS(50))) {
            send_info0(p);                      /* 12.2.1.3.1, 12.2.1.4.1 */
            p->resend = 0;
        } else if (!p->source && p->got0 && p->rx.steady >= TONE_SEEN && p->now - p->tone_since >= TONE_SEEN
                   && p->now - p->own_from >= MS(50) + TX_FLUSH) {
            dpsktx_reverse(&p->tx);             /* 12.2.1.2.3 */
            go(p, P2H_WAIT_REV);
        }
        break;

    case P2H_WAIT_REV:          /* 12.2.1.2.3, .4 */
        if (p->t == TAIL) dpsktx_off(&p->tx);
        if (ev & DPSK_EV_FRAME) {               /* INFO0 once more */
            info0a_parse(p->rx.frame, &p->far);
            p->resend = !p->far.ack;
            p->tone_since = p->now;
            dpsktx_on(&p->tx);
            p->had_tone = 0;
            go(p, P2H_INFO0);
        } else if (ev & DPSK_EV_REVERSAL) {
            /* 10 ms of its tone, L1, and 10 ms into L2 */
            p->probe_from = p->now - DPSK_RX_REV_DELAY + TAIL + MS(160) + MS(10);
            proberx_init(&p->prx);
            go(p, P2H_PROBE);
        } else if (p->t > MS(2000)) tones_again(p);     /* 12.2.1.4.2 */
        break;

    case P2H_PROBE:
        if (ev & DPSK_EV_FRAME) {               /* that was no reversal */
            info0a_parse(p->rx.frame, &p->far);
            p->resend = !p->far.ack;
            tones_again(p);
            p->tone_since = p->now;
            break;
        }
        if (p->now < p->probe_from) break;
        proberx_tick(&p->prx, x);
        if (p->prx.nblk >= PROBE_BLOCKS) {
            decide(p);
            dpsktx_on(&p->tx);
            go(p, P2H_WAIT_TONE);
        }
        break;

    case P2H_WAIT_TONE:         /* 12.2.1.2.6; without the tone: 12.2.1.4.3 */
        if ((p->t > MS(50) && p->rx.steady >= TONE_SEEN) || p->t > MS(2000)) go(p, P2H_INFOH);
        break;

    case P2H_INFOH:
        if (p->t == MS(25)) send_infoh(p);
        if (p->t < MS(25)) break;
        if (dpsktx_busy(&p->tx)) p->t = MS(25);
        else if (p->t == MS(25) + TX_FLUSH) dpsktx_off(&p->tx);
        else if (p->t == MS(25) + TX_FLUSH + TX_DECAY) go(p, P2H_DONE);
        break;

    case P2H_REPLY:             /* 12.2.1.1.3 */
        if (p->t == TAIL) dpsktx_off(&p->tx);
        if (p->t == TAIL + DPSK_TX_DELAY) {
            probetx_init(&p->ptx, p->level);
            proberx_init(&p->prx);
            p->tone_blocks = 0; p->probing = 1;
            go(p, P2H_L1);
        }
        break;

    case P2H_L1:
        if (p->t >= MS(160)) { p->probing = 2; go(p, P2H_L2); }
        break;

    case P2H_L2:
        if (tone_under_probe(&p->prx, &p->tone_blocks, x, far_bin)) {   /* 12.2.1.1.4 */
            p->probing = 0; p->act_at = 0;
            dpsktx_on(&p->tx);
            dpskrx_expect(&p->rx, INFO_PAYLOAD(INFOH_BITS));
            go(p, P2H_WAIT_INFOH);
        } else if (p->t > MS(2700 - 170)) tones_again(p);               /* 12.2.1.3.3 */
        break;

    case P2H_WAIT_INFOH:        /* 12.2.1.3.4: our tone goes on until it comes */
        if ((ev & DPSK_EV_FRAME) && take_infoh(p)) { dpsktx_off(&p->tx); go(p, P2H_DONE); }
        /* the recipient missed our reversal and begins again */
        else if (reversal(p, ev)) { dpskrx_expect(&p->rx, INFO_PAYLOAD(INFO0A_BITS)); reply(p); }
        break;

    case P2H_SILENCE:           /* 12.7 */
        if (p->t >= MS(70)) tones_again(p);
        break;

    default:
        break;
    }
    out = dpsktx_tick(&p->tx);
    if (p->probing) out += probetx_tick(&p->ptx, p->probing == 1);
    p->now++; p->t++;
    return (int16_t)(out > 32767 ? 32767 : out < -32768 ? -32768 : out);
}
