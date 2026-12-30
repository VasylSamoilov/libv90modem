/* The public API (include/v90mfax.h): T.30's session (t30.h), the signals
 * (fpump.h) and the V.34 pump (fp34.h) put together. The page coders are in
 * v90mfax_pic.c; only these two files allocate. With V90MFAX_NO_V34 defined
 * the V.34 pump is left out and V90MFAX_V34 refused, as a rate that is not
 * known. */
#include <stdlib.h>
#include <string.h>
#pragma GCC visibility push(default)
#include "../include/v90mfax.h"
#pragma GCC visibility pop
#include "../modem/sintab.h"
#include "fpump.h"
#include "t4.h"
#include "t30.h"
#include "t30_frame.h"
#ifndef V90MFAX_NO_V34
#include "fp34.h"
#include "../modem/v34mod.h"
#endif

#define LEVEL_MAX 11000         /* V.17's peaks still fit 16 bits */

struct v90mfax {
    t30_t       s;
    fp_tx_t     tx;
    fp_rx_t     rx21, rx;
#ifndef V90MFAX_NO_V34
    fp34_t      p34;
    unsigned    modes;          /* what V.8 names beside V.34 */
    fp34_ci_t   ci;             /* called: the caller asks for V.8 after our DIS */
#endif
    v90mfax_cfg cfg;
    v90mfax_event_fn on_event;
    t30_line    what;
    fp_mode     mode;           /* sent, or the page's listened for */
    fp_rxstate  st21, st;       /* what the session was told last */
    int         sent;
    uint32_t    ph, dph;        /* CNG, CED */
    int         snr, level;
    /* a page's signal that its receiver never knew (missed()) */
    int32_t     dc, pw;         /* the line's mean and power, smoothed over 128 samples */
    int         loud;           /* samples as loud as the far end, less those that are not; -1 told */
};

/* T.30's CNG 1100 Hz (4.2.3.1), CED 2100 Hz (4.1.1) */
#define TONE(hz) ((uint32_t)(((uint64_t)(hz) << 32) / 8000u))

#ifndef V90MFAX_NO_V34
static void on_event34(void *user, fp34_event what)
{
    v90mfax_t *f = user;
    switch (what) {
    case FP34_EV_V8_NONE: t30_v34_event(&f->s, T30_EV_NO_V34, fp34_v8(&f->p34)); break;
    case FP34_EV_CC_UP:   t30_v34_event(&f->s, T30_EV_CC_UP, fp34_rate(&f->p34)); break;
    case FP34_EV_PC_UP:   t30_v34_event(&f->s, T30_EV_PC_UP, 0); break;
    case FP34_EV_PC_DOWN:
        if (!f->cfg.calling) { f->snr = fp34_snr_db10(&f->p34); f->level = fp34_level(&f->p34); }
        t30_v34_event(&f->s, T30_EV_PC_DOWN, fp34_fit(&f->p34));
        break;
    case FP34_EV_RETRAIN: t30_v34_event(&f->s, T30_EV_RETRAIN, 0); break;
    case FP34_EV_FAILED:  t30_v34_event(&f->s, T30_EV_FAILED, 0); break;
    default: break;
    }
}

/* first: the caller sends CNG and waits a minute; after a DIS that says V.8:
 * CI, and the far end answers it soon or not at all */
static void start34(v90mfax_t *f, int ci)
{
    static const fp34_cb cb = { t30_cc_get, t30_cc_put, t30_getbit, t30_putbit_page, on_event34 };
    fp34_cfg c;
    memset(&c, 0, sizeof c);
    c.level = v34_nominal_level(f->cfg.tx_level);
    c.modes = f->modes;
    c.cng = !ci; c.ci = ci;
    c.tone_ms = ci ? 8000 : 60000;
    fp34_init(&f->p34, f->cfg.calling != 0, f->cfg.calling != 0, &c, &cb, f);
}

static void on_v34(void *user, t30_v34 what, int arg)
{
    v90mfax_t *f = user;
    switch (what) {
    case T30_V34_PRIMARY: fp34_primary(&f->p34); break;
    case T30_V34_CONTROL: fp34_control(&f->p34); break;
    case T30_V34_RATES:   fp34_rates(&f->p34, arg); break;
    case T30_V34_RETRAIN: fp34_retrain(&f->p34); break;
    }
}
#endif

/* what the page's receiver says of its signal, as of the last sample of data.
 * It costs as much as the equaliser: when it is asked for, or about to go */
static void signal_of(const v90mfax_t *f, int *snr, int *level)
{
    *snr = f->snr; *level = f->level;
    if (f->what != T30_LINE_LISTEN || f->mode == FP_NONE || f->st != FP_RX_DATA) return;
    *snr = fp_rx_snr_db10(&f->rx); *level = fp_rx_level(&f->rx);
}

static void on_line(void *user, t30_line what, fp_mode mode, int short_train)
{
    v90mfax_t *f = user;
    signal_of(f, &f->snr, &f->level);
    f->what = what;
    f->mode = mode;
    switch (what) {
    case T30_LINE_CNG: f->ph = 0; f->dph = TONE(1100); break;
    case T30_LINE_CED: f->ph = 0; f->dph = TONE(2100); break;
    case T30_LINE_SEND:
        fp_tx_init(&f->tx, mode, short_train, f->cfg.tep && mode != FP_V21, f->cfg.tx_level, t30_getbit, &f->s);
        f->sent = 0;
        break;
    case T30_LINE_LISTEN:
        fp_rx_init(&f->rx21, FP_V21, 0, 0, t30_putbit_v21, &f->s);
        f->st21 = FP_RX_WAIT;
        if (mode != FP_NONE) {
            /* V.17's short train starts from the last good long one */
            fp_rx_init(&f->rx, mode, short_train, short_train, t30_putbit_page, &f->s);
            f->st = FP_RX_WAIT;
        }
        f->dc = f->pw = 0;
        f->loud = 0;
#ifndef V90MFAX_NO_V34
        fp34_ci_init(&f->ci);
#endif
        break;
#ifndef V90MFAX_NO_V34
    case T30_LINE_V34: start34(f, short_train); break;
#endif
    default: break;
    }
}

/* A page whose training was lost in noise leaves its receiver waiting, and
 * the session would take the command after it for the last one again. So it is
 * told when the line was as loud as the far end's last page or training,
 * less 9 dB, for 240 ms (a talker echo protection tone is 200 ms at most), and
 * V.21 knew nothing of it */
static void missed(v90mfax_t *f, int16_t x)
{
    int32_t d = x - (f->dc >> 7), lim = f->level / 3;
    f->dc += d;
    d = (d < 0 ? -d : d) >> 1;                      /* 15 bits: the square fits */
    f->pw += (int32_t)((uint32_t)(d * d) >> 7) - (f->pw >> 7);
    if (f->loud < 0 || !f->level) return;
    if (f->st21 != FP_RX_WAIT) { f->loud = 0; return; }
    if (f->pw > (lim * lim) >> 2) f->loud++;
    else if (f->loud) f->loud--;
    if (f->loud < 1920) return;
    f->loud = -1;
    t30_rx_missed(&f->s);
}

static void listen21(v90mfax_t *f, int16_t x)
{
    fp_rxstate st = fp_rx_tick(&f->rx21, x);
    if (st != f->st21) t30_rx_state(&f->s, FP_V21, f->st21 = st);
    if (st == FP_RX_LOST || st == FP_RX_FAILED) {
        /* on for the next one: this may have been our own echo, or a frame
         * that the session goes on waiting after */
        fp_rx_init(&f->rx21, FP_V21, 0, 0, t30_putbit_v21, &f->s);
        f->st21 = FP_RX_WAIT;
    }
}

static void listen(v90mfax_t *f, int16_t x)
{
    fp_rxstate st;
    /* while a page's bits come there is no V.21, and both receivers begin anew
     * when its signal has gone */
    if (f->mode == FP_NONE || f->st != FP_RX_DATA) listen21(f, x);
#ifndef V90MFAX_NO_V34
    if (f->mode == FP_NONE && !f->cfg.calling && (f->cfg.rates & V90MFAX_V34) && fp34_ci_tick(&f->ci, x)) t30_rx_ci(&f->s);
#endif
    if (f->mode == FP_NONE) return;
    st = f->st;
    if (st == FP_RX_WAIT) missed(f, x);             /* it begins anew with each LISTEN */
    if (st == FP_RX_LOST || st == FP_RX_FAILED) return;
    st = fp_rx_tick(&f->rx, x);
    if (st == f->st) return;
    signal_of(f, &f->snr, &f->level);               /* a signal that ends changes them no more */
    t30_rx_state(&f->s, f->mode, f->st = st);
}

int v90mfax_run(v90mfax_t *f, const int16_t *rx, int16_t *tx, int n)
{
    int i;
    if (!f || n < 0 || (n && (!rx || !tx))) return V90MFAX_EINVAL;
    for (i = 0; i < n; i++) {
        int16_t x = rx[i], y = 0;
        t30_tick(&f->s);
        switch (f->what) {
        case T30_LINE_CNG: case T30_LINE_CED:
            y = (int16_t)((tab_sin(f->ph) * ((f->cfg.tx_level * 181) >> 7)) >> 15);
            f->ph += f->dph;
            break;
        case T30_LINE_SEND:
            y = fp_tx_tick(&f->tx);
            if (!f->sent && fp_tx_done(&f->tx)) { f->sent = 1; t30_sent(&f->s); }
            break;
        case T30_LINE_LISTEN: listen(f, x); break;
#ifndef V90MFAX_NO_V34
        case T30_LINE_V34: y = fp34_tick(&f->p34, x); break;
#endif
        default: break;
        }
        tx[i] = y;
    }
    return V90MFAX_OK;
}

/* ---- the session's callbacks, its page made the API's ---- */

#define CODINGS 0x7Fu           /* 1u << V90MFAX_*, all */
#define KINDS 0xFFFFu           /* V90MFAX_K_*, all */
/* the ones for V90MFAX_TAKES */
#define TAKES (0x7Fu | V90MFAX_K_PLANES | V90MFAX_K_LONG)

static void page_out(v90mfax_page *q, const t30_page *p)
{
    memset(q, 0, sizeof *q);
    q->width = p->width; q->xres = p->xres; q->yres = p->yres;
    q->coding = p->coding; q->length_mm = p->length_mm;
    q->reserved[V90MFAX_PAGE_KIND] = (int)p->kind;
    q->reserved[V90MFAX_PAGE_AGAIN] = p->again;
}
static void page_in(t30_page *p, const v90mfax_page *q)
{
    if (q->coding < V90MFAX_MH || q->coding > V90MFAX_T44) { p->width = -1; return; }
    p->width = q->width; p->xres = q->xres; p->yres = q->yres;
    p->coding = (t4_coding)q->coding; p->length_mm = q->length_mm;
    p->again = T30_NEXT; p->max_rate = 0;
    /* only a program that knows of JBIG and on writes anything there */
    p->kind = q->coding > V90MFAX_MMR ? (unsigned)q->reserved[V90MFAX_PAGE_KIND] & KINDS : 0;
}

/* A page with a coding that is none gets a width that no far end takes:
 * V90MFAX_INCOMPATIBLE. It must not look like the document's end */
static int cb_next(void *user, t30_page *p, const t30_page *want)
{
    v90mfax_t *f = user;
    v90mfax_page q, w;
    memset(&q, 0, sizeof q);
    if (want) page_out(&w, want);
    if (!f->cfg.next_page(f->cfg.user, &q, want ? &w : NULL)) return 0;
    page_in(p, &q);
    if (f->cfg.reserved[V90MFAX_CFG_HOLD]) p->max_rate = q.reserved[V90MFAX_PAGE_MAX_RATE];
    return 1;
}
static int cb_peek(void *user, t30_page *p)
{
    v90mfax_t *f = user;
    v90mfax_page q;
    memset(&q, 0, sizeof q);
    if (!f->cfg.peek_page(f->cfg.user, &q)) return 0;
    page_in(p, &q);
    return 1;
}
static int cb_read(void *user, uint8_t *buf, int max)
{
    v90mfax_t *f = user;
    int n = f->cfg.read(f->cfg.user, buf, max);
    return n < 0 ? 0 : n > max ? max : n;
}
static void cb_rewind(void *user) { v90mfax_t *f = user; f->cfg.rewind(f->cfg.user); }
static void cb_begin(void *user, const t30_page *p)
{
    v90mfax_t *f = user;
    v90mfax_page q;
    page_out(&q, p);
    if (f->cfg.page_begin) f->cfg.page_begin(f->cfg.user, &q);
}
static void cb_write(void *user, const uint8_t *buf, int n)
{
    v90mfax_t *f = user;
    if (f->cfg.write) f->cfg.write(f->cfg.user, buf, n);
}
static void cb_end(void *user, int good, long rows, long bad)
{
    v90mfax_t *f = user;
    if (f->cfg.page_end) f->cfg.page_end(f->cfg.user, good, rows, bad);
}

static v90mfax_end end_of(t30_end e)
{
    switch (e) {
    case T30_OK:             return V90MFAX_DONE;
    case T30_RUNNING:        return V90MFAX_RUNNING;
    case T30_NO_ANSWER:      return V90MFAX_NO_ANSWER;
    case T30_NOT_FAX:        return V90MFAX_NOT_FAX;
    case T30_INCOMPATIBLE:   return V90MFAX_INCOMPATIBLE;
    case T30_TRAIN_FAILED:   return V90MFAX_TRAIN_FAILED;
    case T30_NO_REPLY:       return V90MFAX_NO_REPLY;
    case T30_PAGE_REJECTED:  return V90MFAX_PAGE_REJECTED;
    case T30_FAR_DISCONNECT: return V90MFAX_FAR_DISCONNECT;
    case T30_LOST:           return V90MFAX_LOST;
    case T30_OUR_STOP:       return V90MFAX_STOPPED;
    case T30_PAGE_LOST:      return V90MFAX_PAGE_LOST;
    default:                 return V90MFAX_PROTOCOL;
    }
}
static void cb_ended(void *user, t30_end why)
{
    v90mfax_t *f = user;
    if (f->cfg.ended) f->cfg.ended(f->cfg.user, end_of(why));
}

static int rate_bit(int mode)
{
    return mode >= FP_V17_7200 ? V90MFAX_V17 : mode >= FP_V29_7200 ? V90MFAX_V29 : mode >= FP_V27_2400 ? V90MFAX_V27TER : 0;
}

static void cb_log(void *user, int what, int tx, int fcf, const uint8_t *fif, int len, int value)
{
    v90mfax_t *f = user;
    v90mfax_event e;
    if (!f->on_event) return;
    memset(&e, 0, sizeof e);
    e.size = sizeof e;
    switch (what) {
    case T30_LOG_TONE:      e.type = V90MFAX_EV_TONE; break;
    case T30_LOG_FRAME:     e.type = V90MFAX_EV_FRAME; break;
    case T30_LOG_BAD_FRAME: e.type = V90MFAX_EV_BAD_FRAME; break;
    case T30_LOG_TCF:       e.type = V90MFAX_EV_TCF; break;
    case T30_LOG_SIGNAL:    e.type = V90MFAX_EV_SIGNAL; break;
    case T30_LOG_REPEAT:    e.type = V90MFAX_EV_REPEAT; break;
    case T30_LOG_NO_RTC:    e.type = V90MFAX_EV_NO_RTC; break;
    default:                e.type = V90MFAX_EV_TIMEOUT; break;
    }
    e.tx = tx;
    e.ms = f->s.now / 8u;
    e.fcf = fcf;
    e.fif = len ? fif : NULL; e.fif_len = len;
    e.bitrate = t30_bitrate(&f->s);
    e.modulation = f->s.sg ? (int)V90MFAX_V34 : rate_bit(f->s.mode);
    e.value = value;
    e.snr_db10 = e.rx_level = -1;
    if (!tx && ((e.type == V90MFAX_EV_TCF && value > 0) || (e.type == V90MFAX_EV_SIGNAL && !value)))
        signal_of(f, &e.snr_db10, &e.rx_level);
    f->on_event(f->cfg.user, &e);
}

int v90mfax_on_event(v90mfax_t *f, v90mfax_event_fn fn)
{
    if (!f) return V90MFAX_EINVAL;
    f->on_event = fn;
    return V90MFAX_OK;
}

int v90mfax_read_caps(v90mfax_caps *c, const unsigned char *fif, int len, int dcs)
{
    t30_caps t;
    int m;
    if (!c || c->size != sizeof *c || !fif || len < 3) return V90MFAX_EINVAL;
    memset(c, 0, sizeof *c);
    c->size = sizeof *c;
    t30_get_caps(&t, fif, len, dcs);
    for (m = FP_V27_2400; m < FP_NMODES; m++)
        if (t.modes >> m & 1u) {
            c->rates |= (unsigned)rate_bit(m);
            if (t30_rate(m) > c->bitrate) c->bitrate = t30_rate(m);
        }
    c->ecm = t.ecm; c->ecm_frame = t.frame;
    c->codings = t.codings; c->resolutions = t.resolutions;
    c->width = t.width; c->length_mm = t.length_mm; c->scan_ms = t.scan_ms;
    return V90MFAX_OK;
}

/* ---- life ---- */

void v90mfax_cfg_default(v90mfax_cfg *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof *cfg);
    cfg->size = sizeof *cfg;
    cfg->rates = V90MFAX_RATES_ALL;
    cfg->codings = 1u << V90MFAX_MH | 1u << V90MFAX_MR | 1u << V90MFAX_MMR;
    cfg->ecm = 1;
    cfg->max_width = 1728;
    cfg->resolutions = V90MFAX_RES_FINE | V90MFAX_RES_SFINE;
    cfg->tx_level = 3000;
}

/* a string that ends within n */
static int ends(const char *s, size_t n)
{
    while (n && *s) { s++; n--; }
    return n != 0;
}

/* From JBIG on they need ecm (T.30 Table 2 notes 17, 25), taking JPEG 200
 * dots an inch as well, taking T.43 or T.44 JPEG (notes 25, 50), T.44 colour;
 * V.34 needs ecm (Annex F) */
static int codings_ok(const v90mfax_cfg *c)
{
    const unsigned jpeg = 1u << V90MFAX_JPEG, t43 = 1u << V90MFAX_T43, t44 = 1u << V90MFAX_T44;
    if (!(c->codings & 1u << V90MFAX_MH) || (c->codings & ~(CODINGS | V90MFAX_TAKES(TAKES)))) return 0;
    if ((c->codings & CODINGS) >> V90MFAX_JBIG && !c->ecm) return 0;
    if (c->calling) return 1;
    if ((c->codings & jpeg) && !(c->resolutions & V90MFAX_RES_FINE)) return 0;
    if ((c->codings & (t43 | t44)) && !(c->codings & jpeg)) return 0;
    return !(c->codings & t44) || (c->codings & V90MFAX_TAKES(V90MFAX_K_COLOUR));
}
static int rates_ok(const v90mfax_cfg *c)
{
    unsigned all = V90MFAX_RATES_ALL;
#ifndef V90MFAX_NO_V34
    if (c->ecm) all |= V90MFAX_V34;
#endif
    return (c->rates & V90MFAX_V27TER) && !(c->rates & ~all);
}

/* An option of a later version, which we do not have, is refused and not
 * passed over */
static int reserved_ok(const v90mfax_cfg *c)
{
    unsigned i;
    int max = c->reserved[V90MFAX_CFG_MAX_RATE];
    int after = c->reserved[V90MFAX_CFG_AFTER_V8], hold = c->reserved[V90MFAX_CFG_HOLD];
    if (max && (max < 2400 || (c->rates & V90MFAX_V34))) return 0;
    if (after < 0 || after > 8000 || (after && (c->calling || (c->rates & V90MFAX_V34)))) return 0;
    if (hold < 0 || hold > 1 || (hold && c->ecm)) return 0;
    for (i = V90MFAX_CFG_HOLD + 1; i < sizeof c->reserved / sizeof *c->reserved; i++) if (c->reserved[i]) return 0;
    for (i = 0; i < sizeof c->reserved_ptr / sizeof *c->reserved_ptr; i++) if (c->reserved_ptr[i]) return 0;
    return 1;
}

size_t v90mfax_size(void) { return sizeof(v90mfax_t); }

int v90mfax_init(v90mfax_t *f, const v90mfax_cfg *cfg)
{
    t30_cfg c;
    t30_pump pump;
    int max;
    if (!f || !cfg || cfg->size != sizeof *cfg) return V90MFAX_EINVAL;
    if (cfg->tx_level < 1 || cfg->tx_level > LEVEL_MAX || !rates_ok(cfg) || !codings_ok(cfg)
        || !ends(cfg->id, sizeof cfg->id) || !reserved_ok(cfg)
        || (cfg->max_width != 1728 && cfg->max_width != 2048 && cfg->max_width != 2432)
        || (cfg->calling && (!cfg->next_page || !cfg->read))) return V90MFAX_EINVAL;
    memset(f, 0, sizeof *f);
    f->cfg = *cfg;
    f->snr = -1;
    f->what = T30_LINE_SILENT;
    memset(&c, 0, sizeof c);
    c.calling = cfg->calling != 0; c.sending = c.calling;
    max = cfg->reserved[V90MFAX_CFG_MAX_RATE] ? cfg->reserved[V90MFAX_CFG_MAX_RATE] : 14400;
    c.modes = 1u << FP_V27_2400;
    if (max >= 4800) c.modes |= 1u << FP_V27_4800;
    if ((cfg->rates & V90MFAX_V29) && max >= 9600) c.modes |= 1u << FP_V29_7200 | 1u << FP_V29_9600;
    if ((cfg->rates & V90MFAX_V17) && max >= 14400)
        c.modes |= 1u << FP_V17_7200 | 1u << FP_V17_9600 | 1u << FP_V17_12000 | 1u << FP_V17_14400;
    c.codings = cfg->codings & CODINGS;   /* the same numbers: the check below */
    c.kinds = cfg->codings >> 8 & KINDS;
    c.ecm = cfg->ecm != 0;
    c.max_width = cfg->max_width;
    c.resolutions = T30_RES_STD | cfg->resolutions;
    memcpy(c.id, cfg->id, sizeof c.id);
    c.user = f;
    c.next_page = cfg->next_page ? cb_next : NULL;
    c.peek_page = cfg->peek_page ? cb_peek : NULL;
    c.read = cfg->read ? cb_read : NULL;
    c.rewind = cfg->rewind ? cb_rewind : NULL;
    c.page_begin = cb_begin; c.write = cb_write; c.page_end = cb_end; c.ended = cb_ended; c.log = cb_log;
    pump.user = f; pump.line = on_line;
#ifdef V90MFAX_NO_V34
    pump.v34 = NULL;
#else
    pump.v34 = on_v34;
    f->modes = c.modes;
#endif
    c.v34 = (cfg->rates & V90MFAX_V34) != 0;
    c.after_v8 = cfg->reserved[V90MFAX_CFG_AFTER_V8];
    c.hold = cfg->reserved[V90MFAX_CFG_HOLD];
    return t30_init(&f->s, &c, &pump) ? V90MFAX_EINVAL : V90MFAX_OK;
}
typedef char check_codings[(int)T4_MH == V90MFAX_MH && (int)T4_MR == V90MFAX_MR && (int)T4_MMR == V90MFAX_MMR
    && T30_RES_STD == V90MFAX_RES_STD && T30_RES_FINE == V90MFAX_RES_FINE && T30_RES_SFINE == V90MFAX_RES_SFINE && T30_RES_300 == V90MFAX_RES_300
    && (int)T30_JBIG == V90MFAX_JBIG && (int)T30_JPEG == V90MFAX_JPEG && T30_RES_100 == V90MFAX_RES_100
    && T30_K_COLOUR == V90MFAX_K_COLOUR && T30_K_12BIT == V90MFAX_K_12BIT && T30_K_FULL == V90MFAX_K_FULL
    && T30_K_ILLUM == V90MFAX_K_ILLUM && T30_K_GAMUT == V90MFAX_K_GAMUT && T30_K_TABLES == V90MFAX_K_TABLES
    && T30_K_L0 == V90MFAX_K_L0 && T30_K_PLANES == V90MFAX_K_PLANES && T30_K_ONEBIT == V90MFAX_K_ONEBIT
    && T30_K_LONG == V90MFAX_K_LONG && T30_K_T43 == V90MFAX_K_T43 && T30_K_MR == V90MFAX_K_MR && T30_K_MMR == V90MFAX_K_MMR
    && T30_K_JBIG == V90MFAX_K_JBIG && T30_K_LOW100 == V90MFAX_K_LOW100 && T30_K_LOW200 == V90MFAX_K_LOW200
    && (int)T30_PH_SETUP == V90MFAX_PH_SETUP && (int)T30_PH_TRAIN == V90MFAX_PH_TRAIN
    && (int)T30_PH_PAGE == V90MFAX_PH_PAGE && (int)T30_PH_BETWEEN == V90MFAX_PH_BETWEEN
    && (int)T30_OWN == V90MFAX_OWN && (int)T30_MCF == V90MFAX_MCF && (int)T30_RTN == V90MFAX_RTN && (int)T30_RTP == V90MFAX_RTP
    && (int)T30_T43 == V90MFAX_T43 && (int)T30_T44 == V90MFAX_T44
    && T30_RES_400 == V90MFAX_RES_400 && V90MFAX_MAX_WIDTH == T4_MAX_WIDTH && V90MFAX_ROW_MAX >= T4_ENC_MAX ? 1 : -1];

v90mfax_t *v90mfax_create(const v90mfax_cfg *cfg, int *err)
{
    v90mfax_t *f = malloc(sizeof *f);
    int e = f ? v90mfax_init(f, cfg) : V90MFAX_ENOMEM;
    if (err) *err = e;
    if (e) { free(f); return NULL; }
    return f;
}
void v90mfax_destroy(v90mfax_t *f) { free(f); }

void v90mfax_stop(v90mfax_t *f) { if (f) t30_stop(&f->s); }
int v90mfax_answer(v90mfax_t *f, int verdict) { return f && !t30_answer(&f->s, verdict) ? V90MFAX_OK : V90MFAX_EINVAL; }
v90mfax_end v90mfax_ended(const v90mfax_t *f) { return f ? end_of(t30_ended(&f->s)) : V90MFAX_STOPPED; }

int v90mfax_get_status(const v90mfax_t *f, v90mfax_status *st)
{
    long bad;
    if (!f || !st || st->size != sizeof *st) return V90MFAX_EINVAL;
    memset(st, 0, sizeof *st);
    st->size = sizeof *st;
    st->ended = end_of(t30_ended(&f->s));
    st->bitrate = t30_bitrate(&f->s);
    st->ecm = t30_ecm(&f->s);
    st->pages = t30_pages(&f->s);
    signal_of(f, &st->snr_db10, &st->rx_level);
    memcpy(st->far_id, t30_far_id(&f->s), sizeof st->far_id);       /* 21 as well */
    st->reserved[V90MFAX_ST_PHASE] = t30_phase(&f->s);
    st->reserved[V90MFAX_ST_FRAMES] = (int)f->s.frames;
    st->reserved[V90MFAX_ST_BAD_FRAMES] = (int)f->s.bad_frames;
    st->reserved[V90MFAX_ST_ROWS] = (int)t30_rows(&f->s, &bad);
    st->reserved[V90MFAX_ST_BAD_ROWS] = (int)bad;
    st->reserved[V90MFAX_ST_BAD_RUN] = (int)t30_bad_run(&f->s);
    return V90MFAX_OK;
}

int v90mfax_get_block(const v90mfax_t *f, v90mfax_page *page, const uint8_t **data, size_t *octets)
{
    size_t n;
    if (!f || !page || !data || !octets) return 0;
    if (!(n = t30_block(&f->s, data))) return 0;
    page_out(page, &f->s.page);
    *octets = n;
    return 1;
}
