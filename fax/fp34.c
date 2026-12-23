/* The V.34 fax pump's course of events: V.8, phase 2 (fp34_p2.c), phase 3,
 * then the control channel (fp34_cc.c) and the primary channel (fp34_pc.c)
 * by turns, and the ways back when something is not heard (V.34 12.2-12.8).
 *
 * The recoveries form a ladder. A control channel start that stalls for 3 s
 * is tried again from signal AC (12.8), twice; then the whole of V.34 from
 * the tones (12.7), twice; then the call is given up. */
#include <string.h>
#include "fpump.h"
#include "fp34_priv.h"
#include "../modem/p2common.h"
#include "../modem/sintab.h"

enum { ST_V8, ST_P2, ST_TRAIN, ST_START, ST_CC, ST_LEAVE, ST_PC, ST_OVER };
enum { REQ_PRIMARY = 1, REQ_CONTROL = 2, REQ_RETRAIN = 4, REQ_STOP = 8 };
enum { HEAR_ANY, HEAR_MPH, HEAR_E };            /* what the start waits for */
#define STALL FP34_MS(3000)
#define AC_TRIES 2
#define FULL_TRIES 2
#define REDO_TRIES 3

static void event(fp34_t *p, fp34_event e) { if (p->cb.event) p->cb.event(p->user, e); }
static void over(fp34_t *p, fp34_event e) { p->state = ST_OVER; event(p, e); }

/* ---- V.8 ---- */

static void v8_begin(fp34_t *p)
{
    v8_menu_t m;
    int amp = (int)(((int64_t)p->cfg.level * 46341) >> 15);
    unsigned f = p->cfg.modes;
    memset(&m, 0, sizeof m);
    if (amp > 32767) amp = 32767;
    /* Table 3: 0 0 1 the call terminal sends the fax, 1 0 1 it receives it */
    m.call_function = p->calling == p->source ? 4 : 5;
    m.modes = V8_MOD_V34HD;
    if (f & (1u << FP_V17_7200 | 1u << FP_V17_9600 | 1u << FP_V17_12000 | 1u << FP_V17_14400)) m.modes |= V8_MOD_V17;
    if (f & (1u << FP_V29_7200 | 1u << FP_V29_9600)) m.modes |= V8_MOD_V29;
    if (f & (1u << FP_V27_2400 | 1u << FP_V27_4800)) m.modes |= V8_MOD_V27TER;
    if (f & 1u << FP_V21) m.modes |= V8_MOD_V21;
    m.n_mod_octets = 3;
    p->state = ST_V8;
    if (p->calling) {
        v8orig_cfg c;
        memset(&c, 0, sizeof c);
        c.amp = (int16_t)amp; c.local = m; c.send_ci = p->cfg.ci;
        c.tone_ms = p->cfg.tone_ms > 0 ? p->cfg.tone_ms : 200000000;
        v8orig_init(&p->u.v8.v.o, &c);
        v21demod_init(&p->u.v8.dem, V21H_MARK, V21H_SPACE, 8000, 300);
        p->u.v8.bits = 0; p->u.v8.bt = 0; p->u.v8.last = 1; p->u.v8.flags = 0;
        p->u.v8.cng_ph = 0; p->u.v8.cng_t = 0;
    } else v8ans_init(&p->u.v8.v.a, 8000, (int16_t)amp, &m);
}

/* V.21 flags where the answer tone should be: a machine that sends none.
 * Its DIS follows them */
static int flags_heard(fp34_t *p, int16_t x)
{
    int lev = v21demod_tick(&p->u.v8.dem, x);
    if (p->u.v8.dem.energy < v21demod_energy_of(&p->u.v8.dem, 110)) { p->u.v8.flags = 0; return 0; }
    /* thirds of a sample: a bit is 80. A change of level is a bit's edge */
    if (lev != p->u.v8.last) { p->u.v8.last = lev; p->u.v8.bt = 40; }
    p->u.v8.bt -= 3;
    if (p->u.v8.bt > 0) return 0;
    p->u.v8.bt += 80;
    p->u.v8.bits = p->u.v8.bits << 1 | (unsigned)lev;
    if ((p->u.v8.bits & 0xffff) == 0x7e7e) p->u.v8.flags++;
    return p->u.v8.flags >= 4;
}

/* T.30 6.1.4: ten ONEs, a zero octet, the call function (V.8 Table 3) */
void fp34_ci_init(fp34_ci_t *c)
{
    memset(c, 0, sizeof *c);
    v21demod_init(&c->dem, V21L_MARK, V21L_SPACE, 8000, 300);
    arx_init(&c->u, 8000, 300);
    c->since = FP34_MS(1000);
}

int fp34_ci_tick(fp34_ci_t *c, int16_t x)
{
    int lev = v21demod_tick(&c->dem, x), o, first;
    if (c->since < FP34_MS(1000)) c->since++;
    if (c->dem.energy < v21demod_energy_of(&c->dem, 110)) lev = 1;
    o = arx_tick(&c->u, lev);
    if (o == ARX_NONE) return 0;
    first = o != ARX_FRAMEERR && arx_pre_bits(&c->u) >= 8;
    if (first) { c->sync = o == V8_SYNC_CI; return 0; }
    if (!c->sync) return 0;
    c->sync = 0;
    if (o != (1 | 4 << 5) && o != (1 | 5 << 5)) { c->n = 0; return 0; }
    /* a sequence is 30 bits, 100 ms */
    if (c->n && o == c->last && c->since < FP34_MS(120)) { c->n = 0; c->since = 0; return 1; }
    c->n = c->since >= FP34_MS(120);            /* (not the rest of a burst already told of) */
    c->last = (uint8_t)o; c->since = 0;
    return 0;
}

static void p2_begin(fp34_t *p, int entry)
{
    int have = entry != FP34_P2_START;
    p->state = ST_P2;
    fp34_p2_init(&p->u.p2, &p->cfg, p->calling, p->source, entry, have ? &p->far : NULL, have ? &p->line : NULL);
}

static int16_t v8_tick(fp34_t *p, int16_t x)
{
    int16_t y = 0;
    if (!p->calling) {
        v8ans_t *a = &p->u.v8.v.a;
        if (v8ans_tick(a, x, &y) != V8A_DONE) return y;
        p->v8 = a->result != V8A_RES_NO_CM;
        /* without CJ the caller may still have heard the JM: its INFO0 says */
        if (a->result != V8A_RES_NO_CM && a->selected == 2) p2_begin(p, FP34_P2_START);
        else over(p, FP34_EV_V8_NONE);
    } else {
        v8orig_t *o = &p->u.v8.v.o;
        int listening = o->state == V8O_LISTEN;
        if (listening && flags_heard(p, x)) { over(p, FP34_EV_V8_NONE); return 0; }
        if (v8orig_tick(o, x, &y) == V8O_DONE) {
            p->v8 = o->jm_seen != 0;
            if (o->result == V8O_RES_OK && o->selected == 2) p2_begin(p, FP34_P2_START);
            else over(p, FP34_EV_V8_NONE);
            return y;
        }
        /* T.30's CNG: 1100 Hz, half a second in 3.5 */
        if (listening && p->cfg.cng && !p->cfg.ci) {
            if (p->u.v8.cng_t < FP34_MS(500)) {
                y = (int16_t)(((int64_t)p->cfg.level * 46341 / 32768 * sintab[(p->u.v8.cng_ph >> 22) & SIN_MASK]) >> 15);
                p->u.v8.cng_ph += 0x23333333u;
            }
            if (++p->u.v8.cng_t >= FP34_MS(3500)) { p->u.v8.cng_t = 0; p->u.v8.cng_ph = 0; }
        }
    }
    return y;
}

/* ---- the control channel's start ---- */

static int src_calls(const fp34_t *p) { return p->calling == p->source; }

/* our MPh, from the ceiling as it is now */
static void load_mph(fp34_t *p)
{
    v34_mp_t *m = &p->mine;
    unsigned mask;
    int max = p->max;
    memset(m, 0, sizeof *m);
    do { mask = fp34_ratemask(p->line.sr, max, p->source || p->far.c1664); max += 2400; } while (!mask);
    m->rates = (uint16_t)mask;
    while (mask >> m->max_ca) m->max_ca++;
    m->max_ac = p->cfg.cc_1200 ? 0 : 8;         /* bit 27: 2400 bit/s */
    p->u.run.cctx.mphlen = v34_mp_build(m, p->u.run.cctx.mphbits);
}

/* the far MPh is in: the rates (12.4.1.3, 12.4.2.4) */
static int settle(fp34_t *p)
{
    unsigned both = p->mine.rates & p->theirs.rates;
    int n = p->mine.max_ca < p->theirs.max_ca ? p->mine.max_ca : p->theirs.max_ca;
    while (n > 0 && !((both >> (n - 1)) & 1)) n--;
    if (n < 1) return -1;
    p->rate = n * 2400;
    p->cc_rate = p->mine.max_ac >= 8 && p->theirs.max_ac >= 8 ? 2400 : 1200;
    return 0;
}

static void cc_send(fp34_t *p, int sil, fp34_cctsig sig, fp34_cctsig after, int go)
{
    if (sig == CCT_PPH) { load_mph(p); p->sent_pph = 1; }
    p->u.run.cctx.pts = (uint8_t)(p->cc_rate == 2400 ? 16 : 4);
    fp34_cctx_start(&p->u.run.cctx, sil, sig, after, go);
    p->tx_up = 0; p->t = 0;
}

static void cc_listen(fp34_t *p)
{
    fp34_ccrx_hunt(&p->u.run.ccrx);
    p->hear = HEAR_ANY; p->rx_up = 0; p->ones = 0; p->fn = -1; p->sh.ones = 0; p->t = 0;
}

static void interrupted(fp34_t *p)
{
    int up = p->cc_up || p->pc_up || p->state == ST_LEAVE;      /* (the recipient has let go of cc_up there) */
    p->cc_up = p->pc_up = 0;
    if (up) event(p, FP34_EV_RETRAIN);
}

static void full_retrain(fp34_t *p, int entry)
{
    interrupted(p);
    if (p->state == ST_OVER) return;
    p->tries = 0;
    if (++p->full > FULL_TRIES) { over(p, FP34_EV_FAILED); return; }
    p2_begin(p, entry);
}

/* 12.8.1 */
static void ac_retrain(fp34_t *p)
{
    if (++p->tries > AC_TRIES) { full_retrain(p, FP34_P2_RETRAIN); return; }
    interrupted(p);
    if (p->state == ST_OVER) return;
    p->state = ST_START; p->first = 0; p->sent_pph = 0; p->ac = 1;
    cc_send(p, 0, CCT_AC, CCT_OFF, 0);
    cc_listen(p);
}

static void cc_init(fp34_t *p)
{
    fp34_cctx_init(&p->u.run.cctx, p->calling, p->cfg.level, p->cb.cc_get, p->user);
}

/* after phase 3 and after every block: the source begins, the recipient waits */
static void cc_start(fp34_t *p)
{
    p->state = ST_START; p->ac = 0; p->sent_pph = 0;
    if (p->source) {
        if (p->want_mph) cc_send(p, FP34_MS(70), CCT_PPH, CCT_MPH, 0);
        else cc_send(p, FP34_MS(70), CCT_SH, CCT_E, 0);
    }
    cc_listen(p);
}

/* a signal of the control channel's start */
static void cc_heard(fp34_t *p, int ev)
{
    if (ev & CCRX_PPH) {
        p->hear = HEAR_MPH; p->fn = -1; p->sh.ones = 0; p->ones = 0; p->t = 0; p->first = 0; p->ac = 0;
        v34_tdem_init(&p->u.run.ccrx.dem, p->calling ? V34_GPA : V34_GPC, 4);
        if (p->sent_pph) p->u.run.cctx.go = 1;          /* ours was first */
        else cc_send(p, 0, CCT_PPH, CCT_MPH, 1);
    } else if ((ev & CCRX_SH) && !p->sent_pph && !p->ac) {
        p->first = 0;
        if (p->source) { p->u.run.cctx.go = 1; p->hear = HEAR_E; p->t = 0; }
        else if (p->want_mph) {                         /* 12.6.2.3 */
            cc_send(p, 0, CCT_PPH, CCT_MPH, 0);
            cc_listen(p);
        } else {
            cc_send(p, 0, CCT_SH, CCT_E, 1);
            p->hear = HEAR_E; p->ones = 0;
        }
    } else if (ev & CCRX_SH) fp34_ccrx_hunt(&p->u.run.ccrx);    /* it is PPh that must come */
}

/* received control channel bits, a symbol's at a time */
static void cc_bits(void *user, unsigned b, int n)
{
    fp34_t *p = user;
    int i;
    if (p->rx_up) {
        if (fp34_ccrx_silent(&p->u.run.ccrx)) return;
        for (i = 0; i < n; i++) {
            int bit = (int)(b >> i) & 1;
            p->ones = bit ? (p->ones < 1000 ? p->ones + 1 : p->ones) : 0;
            p->cb.cc_put(p->user, bit);
        }
        return;
    }
    if (p->hear == HEAR_ANY) return;
    for (i = 0; i < n; i++) {
        int bit = (int)(b >> i) & 1;
        p->ones = bit ? p->ones + 1 : 0;
        if (p->hear != HEAR_MPH) continue;
        if (seqhunt_bit(&p->sh, bit)) { memset(p->fbuf, 1, 17); p->fbuf[17] = 0; p->fn = 18; continue; }
        if (p->fn < 0) continue;
        p->fbuf[p->fn++] = (uint8_t)bit;
        {
            int r = v34_mp_parse(p->fbuf, p->fn, &p->theirs);
            if (r == V34_MP_SHORT && p->fn < V34_MP_MAX_BITS) continue;
            p->fn = -1;
            if (r <= 0) continue;
        }
        if (settle(p) != 0) { p->bad = 1; return; }
        /* (only the recipient says how the source is to send) */
        p->u.run.cctx.pts = (uint8_t)(p->cc_rate == 2400 ? 16 : 4);
        p->u.run.cctx.got_mph = 1;
        p->hear = HEAR_E; p->t = 0;
    }
    /* E: tested between symbols, since the ALT before it can end in a one */
    if (p->hear == HEAR_E && p->ones >= 20) {
        p->rx_up = 1; p->ones = 0;
        fp34_ccrx_points(&p->u.run.ccrx, p->cc_rate == 2400 ? 16 : 4);
    }
}

/* ---- the primary channel ---- */

static int pc_get(void *user)
{
    fp34_t *p = user;
    if (!p->pc_up) { p->pc_up = 1; event(p, FP34_EV_PC_UP); }
    if (p->state != ST_PC) return -1;
    return p->cb.pc_get(p->user);
}

static void pc_put(void *user, int bit)
{
    fp34_t *p = user;
    if (p->pc_up) p->cb.pc_put(p->user, bit);
}

/* how the source sends: what the recipient's MPh asked for */
static void block_cfg(const fp34_t *p, v34_cfg_t *c)
{
    const v34_mp_t *m = p->source ? &p->theirs : &p->mine;
    memset(c, 0, sizeof *c);
    c->symbol_rate = (uint16_t)p2_sr[p->line.sr];
    c->data_rate = (uint16_t)p->rate;
    c->trellis = m->trellis; c->nonlinear = m->nonlinear; c->expanded = m->shaping;
    c->scrambler = (uint8_t)(src_calls(p) ? V34_GPC : V34_GPA);
    if (m->type) memcpy(c->h, m->h, sizeof c->h);
}

static void pc_over(fp34_t *p)
{
    int up = p->pc_up;
    p->pc_up = 0;
    if (up) event(p, FP34_EV_PC_DOWN);
}

/* the recipient's line, block over: was the rate right for it? */
static void judge(fp34_t *p)
{
    const fp34_pcrx_t *r = &p->u.run.pc.rx;
    /* its beginning was never heard: one step, there is no error to go by */
    int n = r->got_data ? fp34_fit(p) : p->rate - 2400;
    /* (a slip of the stream spoils a block at any rate: only the error seen
     * at its beginning counts) */
    if (r->got_data && (!n || (!r->slow && !r->b1_bad))) return;
    if (n >= p->rate) return;
    p->max = n < 2400 ? 2400 : n;
    p->want_mph = 1;
}

/* ---- phases ---- */

static void run_begin(fp34_t *p)
{
    v34_cfg_t c;
    p->line = p->u.p2.line; p->far = p->u.p2.far;
    p->ref_level = dpskrx_level(&p->u.p2.rx);
    memset(&p->u.run, 0, sizeof p->u.run);
    cc_init(p);
    fp34_ccrx_init(&p->u.run.ccrx, p->calling, cc_bits, p);
    p->state = ST_TRAIN; p->t = 0; p->ref_pw = 0; p->want_mph = 1; p->tries = 0;
    memset(&c, 0, sizeof c);
    c.scrambler = (uint8_t)(src_calls(p) ? V34_GPC : V34_GPA);
    if (p->source) {
        int s = p2_sr[p->line.sr], syms = (int)((int64_t)p->line.trn_len * 35 * v34sr_num(s) / (1000 * v34sr_den(s)));
        if (fp34_pctx_start(&p->u.run.pc.tx, &p->line, p->cfg.level, syms > 0 ? syms : 1, &c, NULL, NULL) != 0)
            over(p, FP34_EV_FAILED);
    } else {
        fp34_pcrx_init(&p->u.run.pc.rx, &p->line, src_calls(p), pc_put, p);
        fp34_pcrx_wait(&p->u.run.pc.rx, p->ref_level);
    }
}

/* 12.3.3: INFOh again, from the tones that go before it */
static void redo(fp34_t *p)
{
    if (++p->redo > REDO_TRIES) { full_retrain(p, FP34_P2_RETRAIN); return; }
    p2_begin(p, FP34_P2_REDO);
}

static void train_tick(fp34_t *p, int16_t x)
{
    p->t++;
    if (p->source) {
        if (!fp34_pctx_done(&p->u.run.pc.tx)) return;
        p->first = 1;
        cc_start(p);
        return;
    }
    fp34_pcrx_tick(&p->u.run.pc.rx, x);
    if (p->u.run.pc.rx.mode == PCR_TRAIN) p->ref_pw += (p->pw - p->ref_pw) / 1024;
    if (p->u.run.pc.rx.mode == PCR_WAIT_S && p->t > FP34_MS(2000)) redo(p);
    else if (p->u.run.pc.rx.mode == PCR_TRAINED) {
        int snr = fp34_pcrx_snr_db10(&p->u.run.pc.rx), n;
        if (snr < 90) { redo(p); return; }
        n = v34up_rate_n(snr + FP34_NEARER_DB10, p2_sr[p->line.sr]) * 2400;
        if (n < 2400) n = 2400;
        if (n < p->max) p->max = n;
        cc_start(p);
    }
}

static void cc_run(fp34_t *p, int16_t x)
{
    int ev = fp34_ccrx_tick(&p->u.run.ccrx, x);
    if (p->state == ST_OVER) return;
    if (p->ac_wait > 0) p->ac_wait--;
    if ((ev & CCRX_AC) && !p->ac_wait) {
        /* 12.8.2; the far AC goes on until it hears us: one answer a second */
        p->ac_wait = FP34_MS(1000);
        interrupted(p);
        if (p->state == ST_OVER) return;
        p->state = ST_START; p->first = 0; p->ac = 0;
        cc_send(p, 0, CCT_PPH, CCT_MPH, 0);
        cc_listen(p);
        return;
    }
    if (p->state == ST_START && (ev & (CCRX_PPH | CCRX_SH))) cc_heard(p, ev);
    if (p->bad) { p->bad = 0; over(p, FP34_EV_FAILED); }
}

static void start_tick(fp34_t *p, int16_t x)
{
    p->t++;
    cc_run(p, x);
    if (p->state != ST_START) return;
    p->tx_up = p->u.run.cctx.sig == CCT_DATA;
    if ((p->tx_up || p->rx_up) && !p->cc_up) {
        p->cc_up = 1;
        event(p, FP34_EV_CC_UP);
        if (p->state != ST_START) return;
    }
    if (p->tx_up && p->rx_up) { p->state = ST_CC; p->t = 0; p->quiet = 0; p->want_mph = p->new_max; p->new_max = 0; p->tries = p->redo = p->full = 0; return; }
    if (p->t > STALL) ac_retrain(p);
}

static void cc_tick(fp34_t *p, int16_t x)
{
    cc_run(p, x);
    if (p->state != ST_CC) return;
    /* T.30 F.3.2.3: 40 ones and the recipient stops */
    if (!p->source && p->ones >= 40) {
        p->state = ST_LEAVE; p->t = 0; p->quiet = 0;
        p->u.run.cctx.sig = CCT_ONES; p->u.run.cctx.n = 0;
        p->cc_up = 0;
        return;
    }
    /* a control channel is never silent: the far end is not in it */
    p->quiet = fp34_ccrx_silent(&p->u.run.ccrx) ? p->quiet + 1 : 0;
    if (p->quiet > STALL) ac_retrain(p);
}

static void leave_tick(fp34_t *p, int16_t x)
{
    fp34_cctx_t *t = &p->u.run.cctx;
    v34_cfg_t c;
    int silent;
    cc_run(p, x);
    if (p->state != ST_LEAVE) return;
    silent = fp34_ccrx_silent(&p->u.run.ccrx);
    p->quiet = silent ? p->quiet + 1 : 0;
    p->t++;
    block_cfg(p, &c);
    if (p->source) {
        if (t->n * (t->pts == 16 ? 4 : 2) >= 44 && p->quiet >= FP34_MS(5)) {
            t->sig = CCT_OFF; t->n = 0;
            p->cc_up = 0; p->pc_up = 0; p->state = ST_PC; p->t = 0;
            if (fp34_pctx_start(&p->u.run.pc.tx, &p->line, p->cfg.level, 0, &c, pc_get, p) != 0) { over(p, FP34_EV_FAILED); return; }
            fp34_ccrx_hunt(&p->u.run.ccrx);
        } else if (p->t > STALL) ac_retrain(p);
    } else {
        if (t->sig == CCT_ONES && t->n >= 4) { t->sig = CCT_OFF; t->n = 0; }
        /* noise can fill the silence before the block: it has begun all the
         * same, and its end is waited for as any other's */
        if (t->sig == CCT_OFF && (p->quiet >= FP34_MS(20) || p->t > FP34_MS(1000))) {
            p->state = ST_PC; p->t = 0; p->quiet = 0; p->listen = 0; p->done = 0;
            fp34_pcrx_block(&p->u.run.pc.rx, &c);
        } else if (p->t > STALL) ac_retrain(p);
    }
}

static void pc_tick(fp34_t *p, int16_t x)
{
    if (p->source) {
        cc_run(p, x);                   /* only AC means something here */
        if (p->state != ST_PC) return;
        if (fp34_pctx_done(&p->u.run.pc.tx)) {
            pc_over(p);
            if (p->state == ST_PC) cc_start(p);
        }
        return;
    }
    /* The recipient. The block's end is the control channel's first signal
     * after a silence, not the silence, which may be a lost packet */
    p->quiet = p->pw < p->ref_pw / 8 ? p->quiet + 1 : 0;
    if (!p->done) {
        fp34_pcrx_t *r = &p->u.run.pc.rx;
        int was = r->mode;
        fp34_pcrx_tick(r, x);
        if (r->mode == PCR_PP && was != PCR_PP) p->listen = 0;  /* PP's lines can look like PPh's */
        if (r->got_data && !p->pc_up) { p->pc_up = 1; event(p, FP34_EV_PC_UP); }
        if (p->state != ST_PC) return;
        if (p->quiet > FP34_MS(500)) { p->done = 1; judge(p); pc_over(p); }
        if (p->state != ST_PC) return;
    }
    if (p->quiet == FP34_MS(10) && !p->listen) { fp34_ccrx_hunt(&p->u.run.ccrx); p->listen = 1; }
    if (p->quiet >= FP34_MS(10) || p->done) p->listen = FP34_MS(200);
    if (p->listen > 0) {
        int ev;
        p->listen--;
        ev = fp34_ccrx_tick(&p->u.run.ccrx, x);
        if (ev & (CCRX_PPH | CCRX_SH)) {
            if (!p->done) { judge(p); pc_over(p); }
            if (p->state != ST_PC) return;
            p->state = ST_START; p->ac = 0; p->sent_pph = 0; p->rx_up = 0; p->tx_up = 0; p->t = 0;
            cc_heard(p, ev);
            return;
        }
        if (ev & CCRX_AC) {
            p->ac_wait = FP34_MS(1000);
            interrupted(p);
            if (p->state != ST_PC) return;
            p->state = ST_START; p->ac = 0;
            cc_send(p, 0, CCT_PPH, CCT_MPH, 0);
            cc_listen(p);
            return;
        }
    }
    if (p->quiet > STALL) ac_retrain(p);        /* 12.6.2.4 */
}

static void requests(fp34_t *p)
{
    unsigned r = p->req;
    p->req = 0;
    if (r & REQ_STOP) { p->state = ST_OVER; return; }
    if ((r & REQ_RETRAIN) && (p->state == ST_CC || p->state == ST_START || p->state == ST_LEAVE)) {
        p->tries = 0; ac_retrain(p);
        return;
    }
    if (r & REQ_PRIMARY) {
        if (p->state == ST_CC) {
            p->state = ST_LEAVE; p->t = 0; p->quiet = 0;
            p->u.run.cctx.sig = CCT_ONES; p->u.run.cctx.n = 0;
        } else if (p->state == ST_START) p->req = REQ_PRIMARY;  /* asked for at CC_UP: when both ways are up */
    }
    if ((r & REQ_CONTROL) && p->state == ST_PC) {
        if (p->source) p->u.run.pc.tx.ending = 1;
        else if (!p->done) { p->done = 1; judge(p); pc_over(p); }
    }
}

void fp34_init(fp34_t *p, int calling, int source, const fp34_cfg *cfg, const fp34_cb *cb, void *user)
{
    memset(p, 0, sizeof *p);
    p->cfg = *cfg; p->cb = *cb; p->user = user;
    p->calling = calling != 0; p->source = source != 0;
    p->max = cfg->max_rate >= 2400 && cfg->max_rate < 33600 ? cfg->max_rate : 33600;
    tonedet_init(&p->tone, calling ? TONEDET_2400 : TONEDET_1200);
    v8_begin(p);
}

int16_t fp34_tick(fp34_t *p, int16_t x)
{
    int32_t y = 0;
    if (p->req) requests(p);
    if (p->state == ST_OVER) return 0;
    p->pw += ((int32_t)x * x / 4 - p->pw) / 32;             /* 4 ms */
    p->level2 += ((int64_t)x * x - p->level2) / 4096;
    if (p->state == ST_V8) return v8_tick(p, x);
    if (p->state == ST_P2) {
        int16_t o = fp34_p2_tick(&p->u.p2, x);
        if (p->u.p2.state == P2H_FAILED) over(p, FP34_EV_FAILED);
        else if (p->u.p2.state == P2H_DONE) run_begin(p);
        tonedet_init(&p->tone, p->calling ? TONEDET_2400 : TONEDET_1200);
        return o;
    }
    /* the far end asks for a new start: 12.4.3.1 while it may only want
     * phase 3 again, else 12.7. (The recipient still hears the source's tone
     * as phase 3 begins) */
    if (tonedet_tick(&p->tone, x) && (p->state != ST_TRAIN || p->source)) {
        if (p->state == ST_START && p->first && p->redo < REDO_TRIES) { p->redo++; p2_begin(p, FP34_P2_REDO); }
        else full_retrain(p, FP34_P2_RETRAIN);
        return 0;
    }
    switch (p->state) {
    case ST_TRAIN: train_tick(p, x); break;
    case ST_START: start_tick(p, x); break;
    case ST_CC:    cc_tick(p, x); break;
    case ST_LEAVE: leave_tick(p, x); break;
    default:       pc_tick(p, x); break;
    }
    if (p->state <= ST_P2 || p->state == ST_OVER) return 0;
    if (p->u.run.cctx.sig != CCT_OFF || p->u.run.cctx.n < 10) y = fp34_cctx_tick(&p->u.run.cctx);
    if (p->source && (p->state == ST_TRAIN || p->state == ST_PC)) y += fp34_pctx_tick(&p->u.run.pc.tx);
    return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}

int fp34_primary(fp34_t *p)
{
    if (!p->source || !(p->state == ST_CC || (p->state == ST_START && p->cc_up))) return -1;
    p->req |= REQ_PRIMARY;
    return 0;
}

int fp34_control(fp34_t *p)
{
    if (p->state != ST_PC) return -1;
    p->req |= REQ_CONTROL;
    return 0;
}

int fp34_rates(fp34_t *p, int max)
{
    if (max < 2400 || p->state == ST_OVER) return -1;
    p->max = max > 33600 ? 33600 : max;
    if (p->cfg.max_rate >= 2400 && p->max > p->cfg.max_rate) p->max = p->cfg.max_rate;
    p->want_mph = 1;
    if (p->state == ST_START) p->new_max = 1;   /* (this start's MPh may be out already) */
    return 0;
}

int fp34_retrain(fp34_t *p)
{
    if (p->state != ST_CC && p->state != ST_LEAVE && !(p->state == ST_START && p->cc_up)) return -1;
    p->req |= REQ_RETRAIN;
    return 0;
}

void fp34_stop(fp34_t *p) { p->req |= REQ_STOP; }

int fp34_v8(const fp34_t *p) { return p->v8; }
int fp34_rate(const fp34_t *p) { return p->rate; }
int fp34_sym_rate(const fp34_t *p) { return p->rate ? p2_sr[p->line.sr] : 0; }
int fp34_cc_rate(const fp34_t *p) { return p->cc_rate; }
int fp34_snr_db10(const fp34_t *p)
{
    return p->source || p->state < ST_TRAIN || p->state == ST_OVER || !p->rate ? -1 : fp34_pcrx_snr_db10(&p->u.run.pc.rx);
}
int fp34_fit(const fp34_t *p)
{
    const fp34_pcrx_t *r = &p->u.run.pc.rx;
    int n;
    if (p->source || p->state != ST_PC || !r->got_data || r->dmse <= 0) return 0;
    n = v34up_rate_n(v34up_snr_db10(r->dmse) + FP34_NEARER_DB10, p2_sr[p->line.sr]) * 2400;
    return n < 2400 ? 2400 : n;
}
int fp34_level(const fp34_t *p) { return (int)isqrt_s64(p->level2); }
