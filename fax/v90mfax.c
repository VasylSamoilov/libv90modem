/* The public API (include/v90mfax.h): T.30's session (t30.h), the signals
 * (fpump.h) and the page coders (t4.h, jbig.h, jpeg.h, t43.h, t44_page.h)
 * put together. The only file here that allocates. */
#include <stdlib.h>
#include <string.h>
#pragma GCC visibility push(default)
#include "../include/v90mfax.h"
#pragma GCC visibility pop
#include "../modem/sintab.h"
#include "fpump.h"
#include "t4.h"
#include "jbig.h"
#include "jpeg.h"
#include "t43.h"
#include "t44_page.h"
#include "t30.h"
#include "fp34.h"

#define LEVEL_MAX 11000         /* V.17's peaks still fit 16 bits */

struct v90mfax {
    t30_t       s;
    fp_tx_t     tx;
    fp_rx_t     rx21, rx;
    fp34_t      p34;
    unsigned    modes;          /* what V.8 names beside V.34 */
    fp34_ci_t   ci;             /* called: the caller asks for V.8 after our DIS */
    v90mfax_cfg cfg;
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
    c.level = f->cfg.tx_level;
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
        fp34_ci_init(&f->ci);
        break;
    case T30_LINE_V34: start34(f, short_train); break;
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
    if (f->mode == FP_NONE && !f->cfg.calling && (f->cfg.rates & V90MFAX_V34) && fp34_ci_tick(&f->ci, x)) t30_rx_ci(&f->s);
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
        case T30_LINE_V34: y = fp34_tick(&f->p34, x); break;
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
    p->again = T30_NEXT;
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
    if (c->ecm) all |= V90MFAX_V34;
    return (c->rates & V90MFAX_V27TER) && !(c->rates & ~all);
}

/* An option of a later version, which we do not have, is refused and not
 * passed over */
static int reserved_ok(const v90mfax_cfg *c)
{
    unsigned i;
    for (i = 0; i < sizeof c->reserved / sizeof *c->reserved; i++) if (c->reserved[i]) return 0;
    for (i = 0; i < sizeof c->reserved_ptr / sizeof *c->reserved_ptr; i++) if (c->reserved_ptr[i]) return 0;
    return 1;
}

size_t v90mfax_size(void) { return sizeof(v90mfax_t); }

int v90mfax_init(v90mfax_t *f, const v90mfax_cfg *cfg)
{
    t30_cfg c;
    t30_pump pump;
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
    c.modes = 1u << FP_V27_2400 | 1u << FP_V27_4800;
    if (cfg->rates & V90MFAX_V29) c.modes |= 1u << FP_V29_7200 | 1u << FP_V29_9600;
    if (cfg->rates & V90MFAX_V17)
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
    c.page_begin = cb_begin; c.write = cb_write; c.page_end = cb_end; c.ended = cb_ended;
    pump.user = f; pump.line = on_line; pump.v34 = on_v34;
    f->modes = c.modes;
    c.v34 = (cfg->rates & V90MFAX_V34) != 0;
    return t30_init(&f->s, &c, &pump) ? V90MFAX_EINVAL : V90MFAX_OK;
}
typedef char check_codings[(int)T4_MH == V90MFAX_MH && (int)T4_MR == V90MFAX_MR && (int)T4_MMR == V90MFAX_MMR
    && T30_RES_FINE == V90MFAX_RES_FINE && T30_RES_SFINE == V90MFAX_RES_SFINE && T30_RES_300 == V90MFAX_RES_300
    && (int)T30_JBIG == V90MFAX_JBIG && (int)T30_JPEG == V90MFAX_JPEG && T30_RES_100 == V90MFAX_RES_100
    && T30_K_COLOUR == V90MFAX_K_COLOUR && T30_K_12BIT == V90MFAX_K_12BIT && T30_K_FULL == V90MFAX_K_FULL
    && T30_K_ILLUM == V90MFAX_K_ILLUM && T30_K_GAMUT == V90MFAX_K_GAMUT && T30_K_TABLES == V90MFAX_K_TABLES
    && T30_K_L0 == V90MFAX_K_L0 && T30_K_PLANES == V90MFAX_K_PLANES && T30_K_ONEBIT == V90MFAX_K_ONEBIT
    && T30_K_LONG == V90MFAX_K_LONG && T30_K_T43 == V90MFAX_K_T43 && T30_K_MR == V90MFAX_K_MR && T30_K_MMR == V90MFAX_K_MMR
    && T30_K_JBIG == V90MFAX_K_JBIG && T30_K_LOW100 == V90MFAX_K_LOW100 && T30_K_LOW200 == V90MFAX_K_LOW200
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
v90mfax_end v90mfax_ended(const v90mfax_t *f) { return f ? end_of(t30_ended(&f->s)) : V90MFAX_STOPPED; }

int v90mfax_get_status(const v90mfax_t *f, v90mfax_status *st)
{
    if (!f || !st || st->size != sizeof *st) return V90MFAX_EINVAL;
    memset(st, 0, sizeof *st);
    st->size = sizeof *st;
    st->ended = end_of(t30_ended(&f->s));
    st->bitrate = t30_bitrate(&f->s);
    st->ecm = t30_ecm(&f->s);
    st->pages = t30_pages(&f->s);
    signal_of(f, &st->snr_db10, &st->rx_level);
    memcpy(st->far_id, t30_far_id(&f->s), sizeof st->far_id);       /* 21 as well */
    return V90MFAX_OK;
}

/* ---- the page coder ---- */

struct v90mfax_enc { t4_enc_t e; };
struct v90mfax_dec { t4_dec_t d; };

v90mfax_enc_t *v90mfax_enc_create(int coding, int width, int yres)
{
    v90mfax_enc_t *e;
    if (coding < V90MFAX_MH || coding > V90MFAX_MMR) return NULL;
    if (!(e = malloc(sizeof *e))) return NULL;
    /* T.4 4.2.2: K is 2 at the standard resolution, 4 at the fine one */
    if (t4_enc_init(&e->e, (t4_coding)coding, width, yres > 5000 ? 4 : 2, 0)) { free(e); return NULL; }
    return e;
}
void v90mfax_enc_destroy(v90mfax_enc_t *e) { free(e); }
int v90mfax_enc_row(v90mfax_enc_t *e, const uint8_t *row, uint8_t *out, size_t room)
{
    int n;
    if (!e || !row || !out) return V90MFAX_EINVAL;
    n = t4_enc_row(&e->e, row, out, room);
    return n < 0 ? V90MFAX_ENOMEM : n;
}
int v90mfax_enc_end(v90mfax_enc_t *e, uint8_t *out, size_t room)
{
    int n;
    if (!e || !out) return V90MFAX_EINVAL;
    n = t4_enc_end(&e->e, out, room);
    return n < 0 ? V90MFAX_ENOMEM : n;
}

v90mfax_dec_t *v90mfax_dec_create(int coding, int width, v90mfax_row_fn row, void *user)
{
    v90mfax_dec_t *d;
    if (coding < V90MFAX_MH || coding > V90MFAX_MMR) return NULL;
    if (!(d = malloc(sizeof *d))) return NULL;
    if (t4_dec_init(&d->d, (t4_coding)coding, width, row, user)) { free(d); return NULL; }
    return d;
}
void v90mfax_dec_destroy(v90mfax_dec_t *d) { free(d); }
int v90mfax_dec_write(v90mfax_dec_t *d, const uint8_t *data, size_t octets)
{
    if (!d || (octets && !data)) return V90MFAX_EINVAL;
    return t4_dec_bits(&d->d, data, octets);
}
long v90mfax_dec_end(v90mfax_dec_t *d, long *bad)
{
    long rows;
    if (!d) return V90MFAX_EINVAL;
    rows = t4_dec_end(&d->d);
    if (bad) *bad = t4_dec_bad(&d->d);
    return rows;
}

/* ---- the other pages ---- */

/* the struct, then the coder's, then its work, all aligned as malloc's is */
#define ROUND(n) (((n) + 15) / 16 * 16)

/* dots an inch of the resolutions of grey and colour; 0: none of them */
static int page_dpi(const v90mfax_page *p)
{
    const int x = p->xres, y = p->yres;
    return x == 3937 && y == 3937 ? 100 : (x == 7874 && y == 7874) || (x == 8031 && y == 7700) ? 200
         : x == 11811 && y == 11811 ? 300 : (x == 15748 && y == 15748) || (x == 16063 && y == 15400) ? 400 : 0;
}
static int pic_ok(const v90mfax_page *p)
{
    return p && p->coding >= V90MFAX_JBIG && p->coding <= V90MFAX_T44 && p->width >= 1 && p->width <= V90MFAX_MAX_WIDTH;
}
static void *pic_alloc(size_t own, size_t coder, size_t work)
{
    own = ROUND(own) + ROUND(coder);
    return work > (size_t)-1 - own ? NULL : malloc(own + work);
}

struct v90mfax_pic_enc {
    int  coding;
    long rows, y;
    int  onebit, width;
    union { void *any; jbig_enc_t *jbig; jpeg_enc_t *jpeg; t43_enc_t *t43; t44p_t *t44; } u;
    uint8_t *line;                      /* onebit: a row for the coder */
};

v90mfax_pic_enc_t *v90mfax_pic_enc_create(const v90mfax_page *p, long rows, int quality, v90mfax_put_fn put, void *user)
{
    v90mfax_pic_enc_t *e;
    jbig_cfg b;
    jpeg_cfg j;
    t43_cfg t;
    t44p_cfg m;
    size_t coder, work = 0;
    uint8_t *w;
    int kind, bits, dpi, onebit = 0, r;
    if (!pic_ok(p) || !put || rows < 0 || rows > 0x7fffffff) return NULL;
    kind = p->reserved[V90MFAX_PAGE_KIND];
    bits = kind & V90MFAX_K_12BIT ? 12 : 8;
    dpi = page_dpi(p);
    if (kind & (p->coding == V90MFAX_JBIG ? V90MFAX_K_L0 : V90MFAX_K_ILLUM | V90MFAX_K_GAMUT)) return NULL;
    if (p->coding != V90MFAX_JBIG && !dpi) return NULL;
    switch (p->coding) {
    case V90MFAX_JBIG:
        memset(&b, 0, sizeof b);
        b.width = p->width; b.height = rows;
        b.tp = 1;
        b.mx = 32;                      /* dithered pictures repeat within that */
        coder = sizeof(jbig_enc_t);
        break;
    case V90MFAX_JPEG:
        memset(&j, 0, sizeof j);
        if (rows > 65535) return NULL;
        j.space = JPEG_LAB;
        j.width = p->width; j.height = (int)rows;
        j.res = dpi;
        j.colour = (kind & V90MFAX_K_COLOUR) != 0;
        j.bits = bits;
        j.subsample = j.colour && !(kind & V90MFAX_K_FULL);
        j.quality = quality;
        coder = sizeof(jpeg_enc_t);
        if (!(work = jpeg_enc_work(&j))) return NULL;
        break;
    case V90MFAX_T43:
        memset(&t, 0, sizeof t);
        onebit = (kind & V90MFAX_K_COLOUR) && (kind & V90MFAX_K_ONEBIT);
        t.space = onebit ? T43_RAW : T43_SRGB;
        t.type = onebit ? T43_RGB1 : kind & V90MFAX_K_COLOUR ? T43_LAB : T43_GREY;
        t.width = p->width; t.height = rows;
        t.res = dpi;
        t.bits[0] = t.bits[1] = t.bits[2] = onebit ? 0 : bits;
        t.tp = 1;
        t.plane_interleave = (kind & V90MFAX_K_PLANES) != 0;
        coder = sizeof(t43_enc_t);
        if (!(work = t43_enc_work(&t))) return NULL;
        break;
    default:
        memset(&m, 0, sizeof m);
        m.width = p->width; m.res = dpi;
        m.factor = (kind & V90MFAX_K_LOW200) && dpi == 400 ? 2 : (kind & V90MFAX_K_LOW100) ? dpi / 100 : 1;
        m.mask = kind & V90MFAX_K_JBIG ? T44_JBIG : kind & V90MFAX_K_MMR ? T44_MMR : kind & V90MFAX_K_MR ? T44_MR : T44_MH;
        m.t43 = (kind & V90MFAX_K_T43) != 0;
        m.bits = bits;
        m.subsample = !(kind & V90MFAX_K_FULL);
        m.quality = quality;
        coder = sizeof(t44p_t);
        if (!(work = t44p_work(&m))) return NULL;
    }
    if (!(e = pic_alloc(sizeof *e, coder, ROUND(work) + (onebit ? (size_t)p->width : 0)))) return NULL;
    e->coding = p->coding;
    e->rows = rows;
    e->y = 0;
    e->onebit = onebit; e->width = p->width;
    e->u.any = (uint8_t *)e + ROUND(sizeof *e);
    w = (uint8_t *)e->u.any + ROUND(coder);
    e->line = w + ROUND(work);
    switch (p->coding) {
    case V90MFAX_JBIG: r = jbig_enc_init(e->u.jbig, &b, put, user); break;
    case V90MFAX_JPEG: r = jpeg_enc_init(e->u.jpeg, &j, w, work, put, user); break;
    case V90MFAX_T43:  r = t43_enc_init(e->u.t43, &t, w, work, put, user); break;
    default:           r = t44p_init(e->u.t44, &m, w, work, put, user);
    }
    if (r) { free(e); return NULL; }
    return e;
}
void v90mfax_pic_enc_destroy(v90mfax_pic_enc_t *e) { free(e); }
int v90mfax_pic_enc_row(v90mfax_pic_enc_t *e, const uint8_t *row)
{
    int r, x;
    if (!e || !row || (e->rows && e->y >= e->rows)) return V90MFAX_EINVAL;
    if (e->onebit) {
        for (x = 0; x < e->width; x++) e->line[x] = (uint8_t)((row[3*x] >> 7) << 2 | (row[3*x+1] >> 7) << 1 | row[3*x+2] >> 7);
        row = e->line;
    }
    switch (e->coding) {
    case V90MFAX_JBIG: r = jbig_enc_row(e->u.jbig, row); break;
    case V90MFAX_JPEG: r = jpeg_enc_row(e->u.jpeg, row); break;
    case V90MFAX_T43:  r = t43_enc_row(e->u.t43, row); break;
    default:           r = t44p_row(e->u.t44, row);
    }
    if (r) return V90MFAX_EINVAL;
    e->y++;
    return V90MFAX_OK;
}
int v90mfax_pic_enc_end(v90mfax_pic_enc_t *e)
{
    int r;
    if (!e || (e->rows && e->y != e->rows)) return V90MFAX_EINVAL;
    switch (e->coding) {
    case V90MFAX_JBIG: r = jbig_enc_end(e->u.jbig); break;
    case V90MFAX_JPEG: r = jpeg_enc_end(e->u.jpeg); break;
    case V90MFAX_T43:  r = t43_enc_end(e->u.t43); break;
    default:           r = t44p_end(e->u.t44);
    }
    return r ? V90MFAX_EINVAL : V90MFAX_OK;
}

struct v90mfax_pic_dec {
    int  coding, width, colour;
    int  err;                           /* it is not the page it was said to be, or too long */
    long max_rows, rows;
    v90mfax_row_fn row;
    void *user;
    union { void *any; jbig_dec_t *jbig; jpeg_dec_t *jpeg; t43_dec_t *t43; t44_dec_t *t44; } u;
};

/* The program has room for the page it was told of: another is stopped here,
 * before its first row */
static int pic_same(const v90mfax_pic_dec_t *d)
{
    switch (d->coding) {
    case V90MFAX_JBIG: return jbig_dec_info(d->u.jbig)->width == d->width;
    case V90MFAX_JPEG: return jpeg_dec_info(d->u.jpeg)->width == d->width && !jpeg_dec_info(d->u.jpeg)->colour == !d->colour;
    case V90MFAX_T43:  return t43_dec_info(d->u.t43)->width == d->width && (t43_dec_info(d->u.t43)->type == T43_GREY) == !d->colour;
    default:           return t44_dec_info(d->u.t44)->width == d->width;
    }
}
/* its header was read as far as the width and, but for T.44's, the colour */
static int pic_known(const v90mfax_pic_dec_t *d)
{
    switch (d->coding) {
    case V90MFAX_JBIG: return jbig_dec_info(d->u.jbig)->width > 0;
    case V90MFAX_JPEG: return jpeg_dec_info(d->u.jpeg)->width > 0;
    case V90MFAX_T43:  return t43_dec_info(d->u.t43)->width > 0;
    default:           return t44_dec_info(d->u.t44)->width > 0;
    }
}
static void pic_row(void *user, const uint8_t *row)
{
    v90mfax_pic_dec_t *d = user;
    if (d->rows >= d->max_rows || !pic_same(d)) d->err = 1;
    if (d->err) return;
    d->rows++;
    if (d->row) d->row(d->user, row, 0);
}

/* What T.43 may need by the kind: 12 bits are also palettes of 2^16 colours,
 * 8 bits those of 2^12 (T.4 G.1, G.2). stripe: the most rows if it is not
 * made of T.4's stripes of 128 */
static size_t t43_work(int width, int kind, long stripe)
{
    const int colour = kind & V90MFAX_K_COLOUR, deep = kind & V90MFAX_K_12BIT;
    return t43_dec_work(width, kind & V90MFAX_K_PLANES ? stripe : 128, (colour ? 3 : 1) * (deep ? 12 : 8),
                        !colour ? 0 : deep ? 65536L * 6 : 4096L * 3);
}
static size_t t44_work(int width, int kind, long max_rows)
{
    const long stripe = kind & V90MFAX_K_LONG ? max_rows : 256;
    size_t coder = jpeg_dec_work(width, kind & V90MFAX_K_12BIT ? 12 : 8), n;
    if (kind & V90MFAX_K_T43) {
        if (!(n = t43_work(width, kind | V90MFAX_K_COLOUR, stripe))) return 0;
        if (n > coder) coder = n;
    }
    return t44_dec_work(width, stripe, coder);
}

v90mfax_pic_dec_t *v90mfax_pic_dec_create(const v90mfax_page *p, long max_rows, v90mfax_row_fn row, void *user)
{
    v90mfax_pic_dec_t *d;
    size_t coder, work;
    uint8_t *w;
    int kind, r;
    if (!pic_ok(p) || max_rows < 1 || max_rows > 0x7fffffff) return NULL;
    kind = p->reserved[V90MFAX_PAGE_KIND];
    switch (p->coding) {
    case V90MFAX_JBIG: coder = sizeof(jbig_dec_t); work = 0; break;
    case V90MFAX_JPEG: coder = sizeof(jpeg_dec_t); work = jpeg_dec_work(p->width, kind & V90MFAX_K_12BIT ? 12 : 8); break;
    case V90MFAX_T43:  coder = sizeof(t43_dec_t); work = t43_work(p->width, kind, max_rows); break;
    default:           coder = sizeof(t44_dec_t); work = t44_work(p->width, kind, max_rows);
    }
    if ((!work && p->coding != V90MFAX_JBIG) || !(d = pic_alloc(sizeof *d, coder, work))) return NULL;
    d->coding = p->coding;
    d->width = p->width;
    d->colour = (kind & V90MFAX_K_COLOUR) != 0;
    d->err = 0;
    d->max_rows = max_rows;
    d->rows = 0;
    d->row = row; d->user = user;
    d->u.any = (uint8_t *)d + ROUND(sizeof *d);
    w = (uint8_t *)d->u.any + ROUND(coder);
    switch (p->coding) {
    case V90MFAX_JBIG: r = jbig_dec_init(d->u.jbig, max_rows, pic_row, d); break;
    case V90MFAX_JPEG: r = jpeg_dec_init(d->u.jpeg, JPEG_LAB, w, work, pic_row, d); break;
    case V90MFAX_T43:  r = t43_dec_init(d->u.t43, T43_SRGB, max_rows, w, work, pic_row, d); break;
    default:           r = t44_dec_init(d->u.t44, max_rows, w, work, pic_row, d);
    }
    if (r) { free(d); return NULL; }
    return d;
}
void v90mfax_pic_dec_destroy(v90mfax_pic_dec_t *d) { free(d); }
int v90mfax_pic_dec_write(v90mfax_pic_dec_t *d, const uint8_t *data, size_t octets)
{
    int r = 0;
    if (!d || (octets && !data)) return V90MFAX_EINVAL;
    /* In small pieces, so that a page already refused costs no more time, and
     * one by one up to its width: in JBIG two octets more can be all its rows */
    do {
        size_t n = !octets ? 0 : !pic_known(d) ? 1 : octets > 256 ? 256 : octets;
        if (d->err) return V90MFAX_EDATA;
        switch (d->coding) {
        case V90MFAX_JBIG: r = jbig_dec_data(d->u.jbig, data, n); break;
        case V90MFAX_JPEG:
            r = jpeg_dec_data(d->u.jpeg, data, n);
            if (jpeg_dec_info(d->u.jpeg)->height > d->max_rows) d->err = 1;
            break;
        case V90MFAX_T43:  r = t43_dec_data(d->u.t43, data, n); break;
        default:           r = t44_dec_data(d->u.t44, data, n);
        }
        if (r < 0 || (pic_known(d) && !pic_same(d))) d->err = 1;
        if (n) data += n;
        octets -= n;
    } while (octets && !r);
    return d->err ? V90MFAX_EDATA : r;
}
int v90mfax_pic_dec_end(v90mfax_pic_dec_t *d, long *rows)
{
    int r = 1;
    if (!d) return V90MFAX_EINVAL;
    if (!d->err) switch (d->coding) {
    case V90MFAX_JBIG: r = jbig_dec_end(d->u.jbig); break;
    case V90MFAX_JPEG: r = jpeg_dec_end(d->u.jpeg); break;
    case V90MFAX_T43:  r = t43_dec_end(d->u.t43); break;
    default:           r = t44_dec_end(d->u.t44);
    }
    if (r) d->err = 1;                  /* and pic_row() may have set it */
    if (rows) *rows = d->rows;
    return d->err ? V90MFAX_EDATA : V90MFAX_OK;
}
