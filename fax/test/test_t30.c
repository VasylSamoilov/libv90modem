/* T.30: two sessions over a pipe of bits that takes as long as the line
 * would (rates, trainings, delays), with losses, errors and echo; the bits
 * of each frame against the standard's words; and far ends that say
 * anything at all. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../t30.h"
#include "../t30_frame.h"
#include "../../test/test.h"

/* the short run is about a tenth of the work: every kind of call, fewer of each */
#ifdef TEST_SHORT
#define SOME(n) ((n) / 10)
#define SHORT_STEP(n) (n)
#else
#define SOME(n) (n)
#define SHORT_STEP(n) 1
#endif
#ifndef FUZZ_CALLS
#define FUZZ_CALLS (SOME(3000) / SHORT_STEP(2))
#endif
#ifndef HOSTILE_CALLS
#define HOSTILE_CALLS SOME(8000)
#endif

#undef CHECK
#define CHECK(c, ...) do { t_checks++; if (!(c)) { if (t_fails++ < 60) { \
    printf("  FAIL %s:%d %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static uint32_t rnd_state = 1;
static uint32_t rnd(void)
{
    rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5;
    return rnd_state;
}
static uint32_t rn(uint32_t n) { return (uint32_t)((uint64_t)rnd() * n >> 32); }

/* ------------------------------------------------------------ documents */

#define MAXPAGES 8
typedef struct { t30_page p; int rows; uint32_t seed; int dense; } page_t;
typedef struct { uint8_t *d; int n, room; t30_page p; int good; long rows, bad; } got_t;

static int coded(const page_t *g, const t30_page *as, uint8_t **out)
{
    static t4_enc_t e;
    static uint8_t buf[T4_ENC_MAX];
    uint8_t row[T4_ROW_OCTETS], *d = NULL;
    uint32_t r = g->seed;
    int i, k, n = 0, room = 0, w = (as->width + 7) / 8;
    if (as->coding >= T30_JBIG) {
        /* the session does not look into these: any octets, others for each way of coding */
        n = g->rows * 40 + 7;
        *out = d = malloc((size_t)n);
        r ^= (as->kind & ~T30_K_ONEBIT) * 0x01000193u + as->coding * 977u + (uint32_t)as->width;
        for (i = 0; i < n; i++) { r = r * 1103515245u + 12345u; d[i] = i % 9 ? (uint8_t)(r >> 24) : 0xFF; }
        return n;
    }
    t4_enc_init(&e, as->coding, as->width, 4, 0);
    memset(row, 0, sizeof row);
    for (i = 0; i <= g->rows; i++) {
        if (i < g->rows) {
            for (k = 0; k < w; k++) {
                r = r * 1103515245u + 12345u;
                if ((int)(r >> 16 & 255) < g->dense) row[k] = (uint8_t)(r >> 24);
            }
            k = t4_enc_row(&e, row, buf, sizeof buf);
        } else k = t4_enc_end(&e, buf, sizeof buf);
        if (n + k > room) { room = (n + k) * 2; d = realloc(d, (size_t)room); }
        memcpy(d + n, buf, (size_t)k);
        n += k;
    }
    *out = d;
    return n;
}

/* ------------------------------------------------------------ a terminal and its pump */

enum { Y_NONE, Y_CNG, Y_CED, Y_V21, Y_TRAIN, Y_DATA,
       /* V.8 (mode: V.34 fax is in it) and V.34 */
       Y_ANSAM, Y_CI, Y_CM, Y_JM, Y_CCSYNC, Y_CC, Y_ONES, Y_PCSYNC, Y_PC };
/* what the line carries in one sample */
typedef struct { uint8_t what, mode, sh, first, nbits, bits; } sym_t;

#define NFCF 128
typedef struct term {
    t30_t *s;
    /* the document, and what came in */
    page_t doc[MAXPAGES];
    int ndoc, at, given_n, given_pos;
    int as_is;                  /* it has its pages in their own coding only */
    uint8_t *given;
    t30_page given_p;
    got_t got[64];
    int ngot, ended_calls;
    int cur_fcf;
    /* pump */
    t30_line what; int mode, sh;
    long t0;                    /* since when */
    long acc;
    int  over, taken;
    int  rx, rx_mode, trained;  /* receiver: 0 waits, 1 V.21, 2 page training, 3 page data */
    long train_n;
    int  kept;                  /* the mode of the last good long training */
    long last_end; int last_kind;       /* our last signal */
    long far_v21;               /* the far end's V.21 was heard last */
    int  dropping, garble;
    long nbit;
    /* faults to make */
    int  drop_fcf, drop_n, drop_how;    /* the next drop_n sendings of this command are lost (0) or garbled (1) */
    int  sh_wrong;              /* long training met by a receiver set for short, or the other way */
    int  drop_page;             /* this page signal is lost */
    int  drop_train;            /* so many page signals are not trained on */
    int  deaf;                  /* until such a one is over */
    /* what was sent and used */
    int  sent[NFCF], modes_used, short_used, long_used, page_sends;
    int  modes_tcf[16], ntcf;
    char *cap; int ncap, capmax;        /* V.21 bits as sent */
    long gap_bad;
    /* the V.34 pump */
    int  fax34;                 /* it has V.34 fax, not only V.8 */
    int  vp, vsub, maxr, rate, lastr, cc_up_n, retrains;
    long vt, heard_t, hn;       /* the state's beginning; the far end was last heard, for how many samples */
    int  hwhat;                 /* what it was */
    int  asked;                 /* requests for the next sample, 1u << T30_V34_ */
    int  in_call;               /* a request from within an event */
    int  jobdrop;               /* this frame's sending is lost (1) or garbled (2) */
    int  drop_block;            /* the primary signal of this number is not heard */
    int  blocks;
    long retrain_at;            /* the pump starts anew by itself then; 0 never */
    int  deaf34;                /* it does not hear ANSam */
    long junk_at;               /* from then on its control channel brings anything, until the next retrain; 0 never */
} term;

typedef struct {
    term a, b;                  /* a calls and sends */
    sym_t ring[2][16384];
    int  delay[2];
    int  echo;                  /* ms until our own V.21 comes back, 0 none */
    uint32_t ber[FP_NMODES];    /* page bit errors: of 2^32 */
    int  tell21;                /* the pump says when V.21 comes and goes */
    int  missed_at;             /* the receiver does not train on this page signal */
    int  poke;                  /* t30_rx_missed at any time: 1 where it must change nothing, 2 anywhere, at random */
    unsigned poked;             /* the states it met */
    int  tell_missed;           /* and that a page was there that it did not train on */
    long now;
    int  only_pages;            /* errors in pages, not in TCF */
    long cut;                   /* from then on the line is dead, 0 never */
    uint32_t ber34, bercc;      /* bit errors of the primary and the control channel */
    int  ok34;                  /* over this rate every fourth frame is bad, 0 none */
    int  bad34;                 /* over this one every frame is, 0 none */
    int  fit34;                 /* what the pump then says would do, 0 nothing */
    int  slip34;                /* the primary signal of this number is all bad, and not for its rate */
    int  fades;                 /* the line drops out, one way: about so many seconds apart, 0 never */
    long fade_end[2];
} call;
static call C;

static int far_ms(int mode, int sh)     /* trainings, about */
{
    if (mode >= FP_V17_7200) return sh ? 142 : 1393;
    if (mode >= FP_V29_7200) return 253;
    return mode == FP_V27_4800 ? 708 : 943;
}

static int is_v17_mode(int mode) { return mode >= FP_V17_7200; }
static void vp_start(term *t);
static sym_t vp_tx(term *t);
static void vp_rx(term *t, sym_t y);
static void pump_v34(void *user, t30_v34 what, int arg)
{
    term *t = user;
    CHECK(t->what == T30_LINE_V34 && (!t->in_call || what == T30_V34_RATES), "a request without the pump, or from within its events");
    /* the receiver's own, inside PC_DOWN: later it is a block late */
    CHECK(what != T30_V34_RATES || t != &C.b || t->in_call, "the receiver's rate comes late");
    if (what == T30_V34_RATES) { CHECK(arg >= 2400 && arg % 2400 == 0 && arg <= 33600, "rate %d", arg); t->maxr = arg; }
    else t->asked |= 1 << what;
}
static void pump_line(void *user, t30_line what, fp_mode mode, int sh)
{
    term *t = user;
    t->what = what; t->mode = mode; t->sh = sh;
    t->t0 = C.now; t->acc = 0; t->over = 0; t->rx = 0; t->nbit = 0;
    if (what == T30_LINE_V34) { vp_start(t); return; }
    t->hn = 0;
    if (what != T30_LINE_SEND) return;
    if (t->last_end) {
        long gap = C.now - t->last_end;
        int kind = mode == FP_V21 ? 1 : 2;
        /* 5, notes 3 and 4 */
        if (kind != t->last_kind && gap < 55 * 8) t->gap_bad++;
    }
    /* 5.3.2.3 */
    if (mode != FP_V21 && t->far_v21 && C.now - t->far_v21 < 75 * 8 - 8) t->gap_bad++;
    t->dropping = t->garble = 0;
    if (mode == FP_V21) {
        const uint8_t *l = t->s->tbuf;
        int i = 0, last = 0;
        while (i < t->s->tbuf_n) { last = i; i += l[i] + 1; }
        t->cur_fcf = t30_rev8(l[last + 3]) & 0x7F;
        t->sent[t->cur_fcf]++;
        if (t->cur_fcf == t->drop_fcf && t->drop_n) {
            t->drop_n--;
            if (t->drop_how) t->garble = 1; else t->dropping = 1;
        }
    } else {
        t->modes_used |= 1 << mode;
        if (sh) t->short_used++; else t->long_used++;
        if (t->s->job == 4) { if (t->ntcf < 16) t->modes_tcf[t->ntcf++] = mode; }
        else if (++t->page_sends == t->drop_page) t->dropping = 1;
        /* TCF goes with its DCS */
        if (t->drop_fcf == -1 && t->drop_n) { t->drop_n--; t->dropping = 1; }
    }
}

static int doc_next(void *user, t30_page *p, const t30_page *want)
{
    term *t = user;
    if (!want) t->at++;
    if (t->at >= t->ndoc) return 0;
    if (want && t->as_is == 3) { if (want->coding == t->doc[t->at].p.coding) return 0; }
    else if (want && t->as_is && want->coding != t->doc[t->at].p.coding) { t->given_pos = 7; return 0; }
    if (want && t->as_is == 2 && want->kind != t->doc[t->at].p.kind) return 0;
    *p = want ? *want : t->doc[t->at].p;
    p->length_mm = t->doc[t->at].p.length_mm;
    free(t->given);
    t->given_n = coded(&t->doc[t->at], p, &t->given);
    t->given_pos = 0;
    t->given_p = *p;
    return 1;
}
static int doc_peek(void *user, t30_page *p)
{
    term *t = user;
    if (t->at + 1 >= t->ndoc) return 0;
    *p = t->doc[t->at + 1].p;
    return 1;
}
static int doc_read(void *user, uint8_t *b, int max)
{
    term *t = user;
    int n = t->given_n - t->given_pos;
    if (n > max) n = max;
    if (n > 100) n = 100 + (int)rn((uint32_t)(n - 99));     /* files give what they like */
    memcpy(b, t->given + t->given_pos, (size_t)n);
    t->given_pos += n;
    return n;
}
static void doc_rewind(void *user) { ((term *)user)->given_pos = 0; }

static void got_begin(void *user, const t30_page *p)
{
    term *t = user;
    got_t *g = &t->got[t->ngot < 63 ? t->ngot : 63];
    CHECK(!t->got[63].d, "too many pages");
    memset(g, 0, sizeof *g);
    g->p = *p; g->good = -1;
}
static void got_write(void *user, const uint8_t *b, int n)
{
    term *t = user;
    got_t *g = &t->got[t->ngot];
    CHECK(g->good == -1 && n > 0, "write outside a page");
    if (g->n + n > g->room) { g->room = (g->n + n) * 2; g->d = realloc(g->d, (size_t)g->room); }
    memcpy(g->d + g->n, b, (size_t)n);
    g->n += n;
}
static void got_end(void *user, int good, long rows, long bad)
{
    term *t = user;
    got_t *g = &t->got[t->ngot];
    CHECK(g->good == -1, "page_end without a page");
    g->good = good; g->rows = rows; g->bad = bad;
    if (t->ngot < 63) t->ngot++;
}
static void on_ended(void *user, t30_end why) { (void)why; ((term *)user)->ended_calls++; }

static const unsigned ALL_MODES = T30_MODES;
/* what the session tells of itself, as words: > sent, < received. Every call
 * of this test is told, the ones with any bits at all among them */
static char told[4000]; static int told_n;
static void on_log(void *user, int what, int tx, int fcf, const uint8_t *fif, int len, int value)
{
    static const char *const name[] = { "tone", "", "bad", "tcf", "page", "again", "late", "nortc" };
    static volatile unsigned sum;       /* every octet given is read */
    char w[24];
    int i;
    (void)user;
    CHECK(what >= T30_LOG_TONE && what <= T30_LOG_NO_RTC && len >= 0 && len <= T30_V21_MAX && fcf >= 0 && fcf < 256,
          "what %d fcf %x len %d", what, fcf, len);
    for (i = 0; i < len; i++) sum += fif[i];
    if (what == T30_LOG_FRAME || what == T30_LOG_REPEAT) i = snprintf(w, sizeof w, "%c%s%02X", tx ? '>' : '<', name[what], fcf);
    else i = snprintf(w, sizeof w, "%c%s", tx ? '>' : '<', name[what]);
    if (what == T30_LOG_TONE || what == T30_LOG_TCF || what == T30_LOG_SIGNAL || value) i += snprintf(w + i, sizeof w - (size_t)i, ":%d", value);
    if (told_n + i + 2 > (int)sizeof told) return;
    if (told_n) told[told_n++] = ' ';
    memcpy(told + told_n, w, (size_t)i + 1);
    told_n += i;
}
/* what was told since the last time */
static const char *news(void) { static char t[sizeof told]; memcpy(t, told, sizeof t); told_n = 0; told[0] = 0; return t; }
#define TOLD(want, name) do { const char *t_ = news(); CHECK(!strcmp(t_, want), "%s: told %s", name, t_); } while (0)
static t30_cfg base_cfg(int sending)
{
    t30_cfg c;
    memset(&c, 0, sizeof c);
    c.calling = c.sending = sending;
    c.modes = ALL_MODES;
    c.codings = 7;
    c.ecm = 1;
    c.max_width = 2432;
    c.resolutions = 31;
    strcpy(c.id, sending ? "+40 21 555 1234" : "+40 722 000 111");
    if (sending) { c.next_page = doc_next; c.peek_page = doc_peek; c.read = doc_read; c.rewind = doc_rewind; }
    else { c.page_begin = got_begin; c.write = got_write; c.page_end = got_end; }
    c.ended = on_ended;
    c.log = on_log;
    return c;
}

/* one sample of what a terminal sends */
static sym_t pump_tx(term *t)
{
    sym_t y;
    if (t->what == T30_LINE_V34) return vp_tx(t);
    memset(&y, 0, sizeof y);
    if (t->what == T30_LINE_CNG) y.what = Y_CNG;
    if (t->what == T30_LINE_CED) y.what = Y_CED;
    if (t->what != T30_LINE_SEND) return y;
    y.mode = (uint8_t)t->mode; y.sh = (uint8_t)t->sh;
    if (t->over) {              /* turn-off, 10 ms */
        if (C.now - t->over >= 80) {
            t->last_end = C.now; t->last_kind = t->mode == FP_V21 ? 1 : 2;
            t30_sent(t->s);
            t->what = T30_LINE_SILENT;
        }
        return y;
    }
    if (t->mode != FP_V21 && C.now - t->t0 < far_ms(t->mode, t->sh) * 8) {
        y.what = Y_TRAIN;
        y.first = C.now - t->t0 < 160;
    } else {
        y.what = t->mode == FP_V21 ? Y_V21 : Y_DATA;
        t->acc += t->mode == FP_V21 ? 300 : t30_rate(t->mode);
        while (t->acc >= 8000) {
            int b = t30_getbit(t->s);
            t->acc -= 8000;
            if (b < 0) { t->over = (int)C.now; break; }
            if (b > 1) CHECK(0, "bit %d", b);
            if (t->mode == FP_V21 && t->cap && t->ncap < t->capmax) t->cap[t->ncap++] = (char)('0' + b);
            t->nbit++;
            if (t->garble && (t->nbit == 38 * 8 + 20 || (t->nbit > 38 * 8 && rn(20) == 0))) b ^= 1;
            if (y.what == Y_DATA && C.ber[t->mode] && !(C.only_pages && t->s->job == 4) && rnd() < C.ber[t->mode]) b ^= 1;
            y.bits |= (uint8_t)(b << y.nbits++);
        }
    }
    if (t->dropping) memset(&y, 0, sizeof y);
    return y;
}

/* and of what it hears */
static void pump_rx(term *t, sym_t y)
{
    int i;
    if (t->what == T30_LINE_V34) { vp_rx(t, y); return; }
    if (y.what == Y_CI && t->what == T30_LINE_LISTEN && ++t->hn == 2400) t30_rx_ci(t->s);
    if (y.what > Y_DATA) y.what = Y_NONE;
    if (y.what != Y_TRAIN && y.what != Y_DATA) t->deaf = 0;
    if (t->what != T30_LINE_LISTEN || t->deaf) return;
    if (t->rx == 1 && y.what != Y_V21) {
        /* the carrier has gone: a demodulator's ones */
        t->rx = 0;
        if (C.tell21) t30_rx_state(t->s, FP_V21, FP_RX_LOST);
        else for (i = 0; i < 8; i++) t30_putbit_v21(t->s, 1);
        return;
    }
    if (t->rx >= 2 && y.what != Y_TRAIN && y.what != Y_DATA) {
        int was = t->rx;
        t->rx = 0;
        t30_rx_state(t->s, (fp_mode)t->rx_mode, was == 3 ? FP_RX_LOST : FP_RX_FAILED);
        return;
    }
    if (y.what == Y_V21 && t->rx < 2) {
        if (!t->rx) { t->rx = 1; if (C.tell21) t30_rx_state(t->s, FP_V21, FP_RX_DATA); }
        for (i = 0; i < y.nbits; i++) t30_putbit_v21(t->s, y.bits >> i & 1);
    } else if (y.what == Y_TRAIN && y.first && !t->rx && y.mode == t->mode) {
        if (C.missed_at && t == &C.b && C.a.page_sends == C.missed_at) { C.missed_at = 0; t->drop_train = 1; }
        if (t->drop_train) { t->drop_train--; t->deaf = 1; if (C.tell_missed) t30_rx_missed(t->s); return; }
        t->rx = 2; t->rx_mode = y.mode;
        t->trained = y.sh == t->sh && (!y.sh || t->kept);
        if (y.sh != t->sh && is_v17_mode(y.mode)) t->sh_wrong++;
        t30_rx_state(t->s, (fp_mode)y.mode, FP_RX_TRAIN);
    } else if (y.what == Y_DATA && t->rx == 2) {
        if (!t->trained) { t->rx = 0; t30_rx_state(t->s, (fp_mode)t->rx_mode, FP_RX_FAILED); return; }
        t->rx = 3;
        if (!y.sh) t->kept = 1;
        t30_rx_state(t->s, (fp_mode)t->rx_mode, FP_RX_DATA);
    }
    if (y.what == Y_DATA && t->rx == 3) for (i = 0; i < y.nbits; i++) t30_putbit_page(t->s, y.bits >> i & 1);
}

/* ---- a V.34 pump in outline: what fp34.h promises, with its turns and
 * times, and a line between the two that loses what lines lose */
enum { VP_TONE, VP_V8, VP_TRAIN, VP_SYNC, VP_CC, VP_ONES, VP_PCSYNC, VP_PC, VP_OFF, VP_WAIT, VP_PCRX, VP_OVER };

static void vp_to(term *t, int st) { t->vp = st; t->vt = C.now; t->acc = 0; t->hn = 0; t->heard_t = C.now; }
static void vp_event(term *t, t30_v34_ev e, int arg)
{
    t->in_call = 1;
    t30_v34_event(t->s, e, arg);
    t->in_call = 0;
}
static void vp_start(term *t)
{
    vp_to(t, VP_TONE);
    t->vsub = t->asked = 0;
    if (!t->maxr) t->maxr = 33600;
}
static void vp_retrain(term *t)
{
    t->retrains++;
    if (C.now >= t->junk_at) t->junk_at = 0;
    vp_to(t, VP_SYNC);
    vp_event(t, T30_EV_RETRAIN, 0);
}
/* what the pump says of the line behind C.bad34 */
static int vp_fit(const term *t) { return C.slip34 ? 33600 : C.fit34 && t->lastr > C.bad34 ? C.fit34 : 0; }
static void vp_none(term *t, int v8)
{
    vp_to(t, VP_OVER);
    vp_event(t, T30_EV_NO_V34, v8);
}
static long mcf_at;                             /* when the receiver's first MCF began */
/* a new sending of control frames: is it one to lose? */
static void vp_job(term *t)
{
    t30_t *s = t->s;
    const uint8_t *l = s->tbuf;
    int i = 0, last = 0;
    if (s->st != 4) { t->jobdrop = 0; return; }
    if (s->job == 5 || s->tbuf_p || s->tnbits || s->tflags != 2) return;
    while (i < s->tbuf_n) { last = i; i += l[i] + 1; }
    t->cur_fcf = t30_rev8(l[last + 3]) & 0x7F;
    t->sent[t->cur_fcf]++;
    if (t == &C.b && t->cur_fcf == F_MCF && !mcf_at) mcf_at = C.now;
    t->jobdrop = 0;
    if (t->cur_fcf == t->drop_fcf && t->drop_n) { t->drop_n--; t->jobdrop = t->drop_how ? 2 : 1; t->nbit = 0; }
}
static sym_t vp_tx(term *t)
{
    sym_t y;
    long ms;
    int caller = t == &C.a, b, rate;
    memset(&y, 0, sizeof y);
    if (t->asked & 1 << T30_V34_RETRAIN) { t->asked = 0; vp_retrain(t); return y; }
    if (t->retrain_at && C.now >= t->retrain_at && (t->vp == VP_CC || t->vp == VP_PC || t->vp == VP_PCRX)) { t->retrain_at = 0; vp_retrain(t); return y; }
    if ((t->asked & 1 << T30_V34_PRIMARY)) { CHECK(t->vp == VP_CC && caller, "primary in state %d", t->vp); vp_to(t, VP_ONES); t->rate = t->lastr; }
    if ((t->asked & 1 << T30_V34_CONTROL) && t->vp == VP_PCRX) { vp_to(t, VP_SYNC); vp_event(t, T30_EV_PC_DOWN, caller ? 0 : vp_fit(t)); }
    t->asked = 0;
    ms = (C.now - t->vt) / 8;
    y.mode = (uint8_t)t->fax34;
    switch (t->vp) {
    case VP_TONE:
        if (caller) {
            y.what = t->sh ? Y_CI : ms % 3500 < 500 ? Y_CNG : Y_NONE;
            if (ms >= (t->sh ? 6000 : 60000)) vp_none(t, 0);
        } else {
            y.what = ms >= 200 && ms < 3500 ? Y_ANSAM : Y_NONE;
            if (ms >= 3575) vp_none(t, 0);
        }
        return y;
    case VP_V8:
        y.what = caller ? Y_CM : Y_JM;
        if (ms >= 1500 && !(t->vsub & t->fax34)) { y.what = Y_NONE; if (ms >= 1575) vp_none(t, 1); }
        else if (ms >= 1500) vp_to(t, VP_TRAIN);
        return y;
    case VP_TRAIN:
        if (ms >= 2000) vp_to(t, VP_SYNC);
        return y;
    case VP_SYNC:
        y.what = Y_CCSYNC;
        if (ms >= 100 && t->hn > 80) {
            t->lastr = C.a.maxr < C.b.maxr ? C.a.maxr : C.b.maxr;
            t->cc_up_n++;
            vp_to(t, VP_CC);
            vp_event(t, T30_EV_CC_UP, t->lastr);
        } else if (ms >= 10000) { vp_to(t, VP_OVER); vp_event(t, T30_EV_FAILED, 0); }
        return y;
    case VP_CC:
    case VP_PC:
        rate = t->vp == VP_CC ? 1200 : t->rate;
        y.what = t->vp == VP_CC ? Y_CC : Y_PC;
        for (t->acc += rate; t->acc >= 8000; t->acc -= 8000) {
            if (t->vp == VP_CC) {
                vp_job(t);
                b = t30_cc_get(t->s);
                if (t->jobdrop == 1) b = 0x7E >> (t->nbit++ & 7) & 1;
                if (t->jobdrop == 2 && (++t->nbit == 30 || rn(20) == 0)) b ^= 1;
                if (C.bercc && rnd() < C.bercc) b ^= 1;
            } else {
                b = t30_getbit(t->s);
                if (b < 0) { vp_to(t, VP_OFF); return y; }
                if (C.ber34 && rnd() < C.ber34) b ^= 1;
                if (C.ok34 && rate > C.ok34 && rn(8000) == 0) b ^= 1;
                if (((C.bad34 && rate > C.bad34) || (C.slip34 && t->blocks == C.slip34)) && rn(100) == 0) b ^= 1;
            }
            y.bits |= (uint8_t)(b << y.nbits++);
        }
        return y;
    case VP_ONES:
        y.what = Y_ONES;
        if (ms >= 34 && C.now - t->heard_t > 80) vp_to(t, VP_PCSYNC);
        else if (ms >= 1500) vp_retrain(t);
        return y;
    case VP_PCSYNC:
        if (ms < 70) return y;
        if (ms == 70) t->vsub = t->blocks + 1 == t->drop_block;
        y.what = Y_PCSYNC;
        if (ms >= 320) { t->blocks++; vp_to(t, VP_PC); vp_event(t, T30_EV_PC_UP, 0); }
        return y;
    case VP_OFF:
        if (ms >= 35) { vp_to(t, VP_SYNC); vp_event(t, T30_EV_PC_DOWN, caller ? 0 : vp_fit(t)); }
        return y;
    default: return y;
    }
}
static void vp_rx(term *t, sym_t y)
{
    int caller = t == &C.a, i;
    if (y.what != t->hwhat) { t->hwhat = y.what; t->hn = 0; }
    t->hn++;
    switch (t->vp) {
    case VP_TONE:
        if (caller && y.what == Y_ANSAM && t->hn == 4000 && !(t->deaf34 == 1 || (t->deaf34 == 2 && !t->sh))) { t->vsub = 0; vp_to(t, VP_V8); }
        /* flags without a tone before them, or after one without V.8 */
        if (caller && y.what == Y_V21 && t->hn == 800) vp_none(t, 0);
        if (!caller && y.what == Y_CM && t->hn == 800) { t->vsub = y.mode; vp_to(t, VP_V8); }
        break;
    case VP_V8: if (y.what == Y_CM || y.what == Y_JM) t->vsub = y.mode; break;
    case VP_SYNC: if (y.what != Y_CCSYNC && y.what != Y_CC) t->hn = 0; break;
    case VP_CC:
        if (y.what == Y_CC) {
            t->heard_t = C.now;
            if (t->junk_at && C.now >= t->junk_at) y.bits = (uint8_t)rnd();
            for (i = 0; i < y.nbits; i++) t30_cc_put(t->s, y.bits >> i & 1);
        } else if (y.what == Y_ONES && !caller) { if (t->hn >= 270) vp_to(t, VP_WAIT); }
        else if (y.what == Y_CCSYNC && t->hn > 80 && C.now - t->vt > 16000) vp_retrain(t);
        else if (C.now - t->heard_t > 4000) vp_retrain(t);
        break;
    case VP_ONES: if (y.what == Y_CC) t->heard_t = C.now; break;
    case VP_PC: if (y.what == Y_CCSYNC && t->hn > 800) vp_retrain(t); break;
    case VP_WAIT:
        if (y.what == Y_PC && t->hn > 1 && C.a.blocks != t->drop_block) {
            vp_to(t, VP_PCRX);
            vp_event(t, T30_EV_PC_UP, 0);
            t->hwhat = Y_PC;
        } else if (y.what == Y_CCSYNC && t->hn > 80) vp_to(t, VP_SYNC);
        else if (y.what != Y_PC && C.now - t->vt > 24000) vp_retrain(t);
        if (t->vp != VP_PCRX) break;
        /* fall through */
    case VP_PCRX:
        if (y.what == Y_PC) {
            t->heard_t = C.now;
            for (i = 0; i < y.nbits; i++) t30_putbit_page(t->s, y.bits >> i & 1);
        } else if (C.now - t->heard_t > 80) { vp_to(t, VP_SYNC); vp_event(t, T30_EV_PC_DOWN, caller ? 0 : vp_fit(t)); }
        break;
    default: break;
    }
}

static void call_free(void)
{
    int i;
    free(C.a.given);
    for (i = 0; i < 64; i++) free(C.b.got[i].d);
}

static t30_cfg CA, CB;
static term *stop_who; static long stop_at;     /* the program stops this side then */
/* a fresh call; the documents and faults are set after it */
static void call_new(void)
{
    t30_t *sa = C.a.s, *sb = C.b.s;
    call_free();
    memset(&C, 0, sizeof C);
    C.a.s = sa ? sa : malloc(sizeof *sa);
    C.b.s = sb ? sb : malloc(sizeof *sb);
    C.a.at = -1;
    C.now = 1000;
    C.delay[0] = C.delay[1] = 60;
    C.tell21 = 1;
    CA = base_cfg(1); CB = base_cfg(0);
}
static void add_page(int width, int xres, int yres, t4_coding c, int rows, int dense)
{
    page_t *g = &C.a.doc[C.a.ndoc++];
    g->p.width = width; g->p.xres = xres; g->p.yres = yres; g->p.coding = c;
    g->p.length_mm = 297;
    g->rows = rows; g->seed = rnd(); g->dense = dense;
}
static void std_page(void) { add_page(1728, 8031, 3850, T4_MH, 60, 20); }

/* t30_rx_missed when nobody asked for it */
static void poke(t30_t *s)
{
    /* it counts while a page is listened for, without ECM (with it: a timer) */
    int page = s->st == 5 && s->wait == 3 && s->have_dcs && s->carrier < 2 && s->pst == FP_RX_WAIT && !s->ecm;
    if (C.poke == 1 ? page : rn(20000) != 0) return;
    C.poked |= 1u << (s->st == 5 ? 8 + s->wait : s->st);
    t30_rx_missed(s);
}

/* until both have ended; the seconds it took, -1: it did not end */
static double call_run(double limit)
{
    t30_pump pa = { &C.a, pump_line, pump_v34 }, pb = { &C.b, pump_line, pump_v34 };
    long end = C.now + (long)(limit * 8000), start = C.now;
    CA.user = &C.a; CB.user = &C.b;
    CHECK(t30_init(C.a.s, &CA, &pa) == 0 && t30_init(C.b.s, &CB, &pb) == 0, "init");
    if (C.poke) { poke(C.a.s); poke(C.b.s); }
    while (C.now < end) {
        int k = (int)(C.now & 16383);
        if (stop_who && C.now == stop_at) t30_stop(stop_who->s);
        t30_tick(C.a.s);
        t30_tick(C.b.s);
        C.ring[0][k] = pump_tx(&C.a);
        C.ring[1][k] = pump_tx(&C.b);
        {
            sym_t y = C.ring[1][(k - C.delay[1] * 8) & 16383], z = C.ring[0][(k - C.delay[0] * 8) & 16383];
            if (C.cut && C.now >= C.cut) { memset(&y, 0, sizeof y); z = y; }
            if (C.fades) {
                int w;
                for (w = 0; w < 2; w++) if (rn((uint32_t)C.fades * 8000u) == 0) C.fade_end[w] = C.now + 80 + (long)rn(rn(4) ? 1600 : 12000);
                if (C.now < C.fade_end[0]) memset(&y, 0, sizeof y);
                if (C.now < C.fade_end[1]) memset(&z, 0, sizeof z);
            }
            if (y.what == Y_V21) C.a.far_v21 = C.now;
            if (z.what == Y_V21) C.b.far_v21 = C.now;
            if (C.echo) {
                sym_t e = C.ring[0][(k - C.echo * 8) & 16383], f = C.ring[1][(k - C.echo * 8) & 16383];
                if (!y.what && e.what == Y_V21) y = e;
                if (!z.what && f.what == Y_V21) z = f;
            }
            pump_rx(&C.a, y);
            pump_rx(&C.b, z);
        }
        if (C.poke) { poke(C.a.s); poke(C.b.s); }
        C.now++;
        if (t30_ended(C.a.s) != T30_RUNNING && t30_ended(C.b.s) != T30_RUNNING) {
            CHECK(C.a.ended_calls == 1 && C.b.ended_calls == 1, "ended %d %d", C.a.ended_calls, C.b.ended_calls);
            return (double)(C.now - start) / 8000;
        }
    }
    CHECK(0, "the call did not end in %.0f s: st %d/%d wait %d/%d", limit, C.a.s->st, C.b.s->st, C.a.s->wait, C.b.s->wait);
    return -1;
}

/* every page there, in order, whole. dup: a page may have come twice */
static int good_pages(int dup, int exact, const char *name)
{
    int i, k = 0, ok = 1;
    for (i = 0; i < C.b.ngot; i++) {
        got_t *g = &C.b.got[i];
        uint8_t *d;
        int n, same;
        if (g->good != 1) continue;
        if (k < C.a.ndoc) {
            n = coded(&C.a.doc[k], &g->p, &d);
            same = !exact ? g->rows >= C.a.doc[k].rows - 3 : g->n >= n && !memcmp(d, g->d, (size_t)n) && (g->n == n || !C.b.s->ecm);
            free(d);
            if (same) { k++; continue; }
        }
        if (dup && k) {
            n = coded(&C.a.doc[k-1], &g->p, &d);
            same = !exact || (g->n >= n && !memcmp(d, g->d, (size_t)n));
            free(d);
            if (same) continue;
        }
        ok = 0;
        CHECK(0, "%s: page %d is not document page %d (%d octets, %ld rows)", name, i, k, g->n, g->rows);
    }
    /* nor may the receiver believe the document whole */
    CHECK(t30_ended(C.b.s) != T30_OK || k == C.a.ndoc, "%s: received well, %d pages of %d", name, k, C.a.ndoc);
    /* what the sender believes is confirmed must be there */
    CHECK(k >= t30_pages(C.a.s), "%s: %d pages there, the sender counts %d", name, k, t30_pages(C.a.s));
    return ok ? k : -1;
}
static void all_well(const char *name, int dup)
{
    int k = good_pages(dup, 1, name);
    CHECK(k == C.a.ndoc, "%s: %d of %d pages", name, k, C.a.ndoc);
    CHECK(t30_ended(C.a.s) == T30_OK && t30_ended(C.b.s) == (C.b.sent[F_RTN] && t30_ended(C.b.s) != T30_OK ? T30_PAGE_LOST : T30_OK), "%s: ended %d %d", name, t30_ended(C.a.s), t30_ended(C.b.s));
    CHECK(t30_pages(C.a.s) == C.a.ndoc, "%s: sender counts %d", name, t30_pages(C.a.s));
    CHECK(C.b.sh_wrong == 0, "%s: %d trainings of the wrong length", name, C.b.sh_wrong);
    CHECK(C.a.gap_bad == 0 && C.b.gap_bad == 0, "%s: gaps %ld %ld", name, C.a.gap_bad, C.b.gap_bad);
}

/* ------------------------------------------------------------ the bits */

/* The line's bits of a frame, from the words of the standard: printed octets
 * go from left to right. FCS by 5.3.7's own division */
static void put_stuffed(char *out, const char *bits)
{
    int n = (int)strlen(out), ones = 0;
    for (; *bits; bits++) {
        if (*bits == ' ') continue;
        out[n++] = *bits;
        ones = *bits == '1' ? ones + 1 : 0;
        if (ones == 5) { out[n++] = '0'; ones = 0; }
    }
    out[n] = 0;
}
static void put_frame(char *out, const char *bits)
{
    char all[4096];
    int reg = 0xFFFF, i, n = 0;
    for (; *bits; bits++) if (*bits != ' ') all[n++] = *bits;
    for (i = 0; i < n; i++) {
        int x = (reg >> 15 & 1) ^ (all[i] - '0');
        reg = (reg << 1 & 0xFFFF) ^ (x ? 0x1021 : 0);
    }
    for (i = 15; i >= 0; i--) all[n++] = (char)('0' + (~reg >> i & 1));
    all[n] = 0;
    put_stuffed(out, all);
    strcat(out, "01111110");
}
static int cap_has(const term *t, const char *frame)
{
    char want[8192];
    int i;
    strcpy(want, "01111110");
    put_frame(want, frame);
    for (i = 0; i + (int)strlen(want) <= t->ncap; i++) if (!memcmp(t->cap + i, want, strlen(want))) return 1;
    return 0;
}
#define HAS(t, f, name) CHECK(cap_has(t, f), "%s", name)

static char capa[400000], capb[400000];
static void capture(void)
{
    C.a.cap = capa; C.b.cap = capb; C.a.capmax = C.b.capmax = sizeof capa;
}

static void test_bits(void)
{
    int i;
    /* defaults: everything there is */
    call_new(); capture();
    CB.id[0] = 0; strcpy(CB.id, "+1 23"); strcpy(CA.id, "9"); CB.min_scan_ms = 10;
    CB.nsf_len = 3; CB.nsf[0] = 0xB5; CB.nsf[1] = 0x01; CB.nsf[2] = 0x80;
    std_page(); std_page();
    C.a.doc[1].p.yres = 7700;
    call_run(200);
    all_well("bits", 0);
    for (i = 0; i < 38; i++) if (memcmp(capb + 8 * i, "01111110", 8)) break;
    CHECK(i * 8 >= 255 && i * 8 <= 345, "preamble %d flags", i);     /* 1 s +- 15 % */
    HAS(&C.b, "11111111 11000000 00000100 10110101 00000001 10000000", "NSF");
    /* 5.3.6.2.4: the last digit first, each with its least significant bit first; "+1 23", filled with spaces */
    HAS(&C.b, "11111111 11000000 00000010 11001100 01001100 00000100 10001100 11010100"
              " 00000100 00000100 00000100 00000100 00000100 00000100 00000100 00000100"
              " 00000100 00000100 00000100 00000100 00000100 00000100 00000100", "CSI");
    /* Table 2:            1-8      9: 0, 10: 1, 11-14: 1101, 15, 16
     *                                   17 18: 01, 19 20: 01, 21-23: 010, 24: 1
     *                                            25-32: 27 ECM, 31 T.6, 32
     *                                                     33-40: 40      41 42 43, 45 */
    HAS(&C.b, "11111111 11001000 00000001 00000000 01110111 01010101 00100011 00000001 11101000", "DIS");
    HAS(&C.a, "11111111 11000000 11000010 10011100 00000100 00000100 00000100 00000100"
              " 00000100 00000100 00000100 00000100 00000100 00000100 00000100 00000100"
              " 00000100 00000100 00000100 00000100 00000100 00000100 00000100", "TSI");
    /* 14400 V.17, A4, MH, ECM: scan time 111 (note 8) */
    HAS(&C.a, "11111111 11001000 11000001 00000000 01000100 00001111 00100000", "DCS");
    HAS(&C.a, "11111111 11001000 11000001 00000000 01000110 00001111 00100000", "DCS, fine");
    HAS(&C.b, "11111111 11001000 00100001", "CFR");
    HAS(&C.b, "11111111 11001000 00110001", "MCF");
    HAS(&C.a, "11111111 11001000 11011111", "DCN");
    {   /* PPS: FCF2, then the counters low bit first (Figure A.1) */
        char f[128];
        int n = (C.a.given_n + 255) / 256 - 1;
        snprintf(f, sizeof f, "11111111 11001000 11111101 11110100 10000000 00000000 %d%d%d%d%d%d%d%d",
                 n & 1, n >> 1 & 1, n >> 2 & 1, n >> 3 & 1, n >> 4 & 1, n >> 5 & 1, n >> 6 & 1, n >> 7 & 1);
        HAS(&C.a, f, "PPS-EOP");
    }
    CHECK(!strcmp(t30_far_id(C.a.s), "+1 23") && !strcmp(t30_far_id(C.b.s), "9"), "ids %s, %s", t30_far_id(C.a.s), t30_far_id(C.b.s));

    /* without ECM, V.27ter only; 10 ms rows */
    call_new(); capture();
    CB.ecm = 0; CB.modes = (1u << FP_V27_2400) | (1u << FP_V27_4800); CB.codings = 1; CB.max_width = 1728;
    CB.resolutions = T30_RES_STD; CB.min_scan_ms = 10; CB.id[0] = CA.id[0] = 0;
    std_page(); std_page();
    call_run(200);
    all_well("bits, plain", 0);
    HAS(&C.b, "11111111 11001000 00000001 00000000 01010000 00010100", "DIS, the least");
    HAS(&C.a, "11111111 11001000 11000001 00000000 01010000 00000100", "DCS, the least");
    HAS(&C.a, "11111111 11001000 11110010", "MPS");
    HAS(&C.a, "11111111 11001000 11110100", "EOP");

    /* the rest by itself: rates and widths as Table 2 has them */
    {
        static const struct { int mode; const char *b; } r[] = {
            { FP_V27_2400, "0000" }, { FP_V27_4800, "0100" }, { FP_V29_9600, "1000" }, { FP_V29_7200, "1100" },
            { FP_V17_14400, "0001" }, { FP_V17_12000, "0101" }, { FP_V17_9600, "1001" }, { FP_V17_7200, "1101" } };
        static const struct { int code; const char *b; } f[] = {
            { F_EOM, "1110001" }, { F_MPS, "1110010" }, { F_EOP, "1110100" }, { F_PEOM, "1111001" }, { F_PMPS, "1111010" },
            { F_PEOP, "1111100" }, { F_EOS, "1111000" }, { F_PPS, "1111101" }, { F_EOR, "1110011" }, { F_RR, "1110110" },
            { F_RTP, "0110011" }, { F_RTN, "0110010" }, { F_PIP, "0110101" }, { F_PIN, "0110100" }, { F_PPR, "0111101" },
            { F_RNR, "0110111" }, { F_ERR, "0111000" }, { F_CTC, "1001000" }, { F_CTR, "0100011" }, { F_FTT, "0100010" },
            { F_CRP, "1011000" }, { F_TSI, "1000010" }, { F_CFR, "0100001" }, { F_MCF, "0110001" }, { F_DCN, "1011111" } };
        uint8_t dis[3] = { 0, 0, 0 }, d[T30_FIF_MAX];
        t30_page p = { 1728, 8031, 3850, T4_MH, 297, 0, 0, 0 }, q;
        t30_cfg c = base_cfg(0);
        unsigned k;
        int m, e, x, n, w;
        for (k = 0; k < sizeof r / sizeof *r; k++) {
            n = t30_put_dcs(d, &p, r[k].mode, 0, 0, dis, 3);
            for (i = 0; i < 4; i++) CHECK(t30_bit(d, n, 11 + i) == r[k].b[i] - '0', "rate %d bit %d", r[k].mode, 11 + i);
            CHECK(t30_get_dcs(d, n, &c, &q, &m, &e, &x) && m == r[k].mode && !e, "rate %d back", r[k].mode);
        }
        for (k = 0; k < sizeof f / sizeof *f; k++) CHECK((int)strtol(f[k].b, NULL, 2) == f[k].code, "FCF %s", f[k].b);
        /* widths, resolutions: bits 17, 18; 15, 41, 42, 43 */
        for (w = 0; w < 3; w++) {
            static const int ww[] = { 1728, 2048, 2432 }, b17[] = { 0, 1, 0 }, b18[] = { 0, 0, 1 };
            p.width = ww[w];
            n = t30_put_dcs(d, &p, FP_V29_9600, 1, 1, dis, 3);
            CHECK(t30_bit(d, n, 17) == b17[w] && t30_bit(d, n, 18) == b18[w] && t30_bit(d, n, 28), "width %d", ww[w]);
            CHECK(t30_get_dcs(d, n, &c, &q, &m, &e, &x) && q.width == ww[w] && e && x, "width %d back", ww[w]);
        }
        /* minimum scan times, bits 21 to 23: at 3.85, 7.7, 15.4 lines/mm with bit 46 */
        {
            static const struct { const char *b; int t[3]; } sc[] = {
                { "000", { 20, 20, 10 } }, { "001", { 40, 40, 20 } }, { "010", { 10, 10, 5 } }, { "100", { 5, 5, 5 } },
                { "011", { 10, 5, 5 } }, { "110", { 20, 10, 5 } }, { "101", { 40, 20, 10 } }, { "111", { 0, 0, 0 } } };
            static const int yy[] = { 3850, 7700, 15400 };
            for (k = 0; k < 8; k++) for (w = 0; w < 3; w++) {
                uint8_t s6[6] = { 0, 0, 0x80, 0x80, 0x80, 0x20 };
                for (i = 0; i < 3; i++) if (sc[k].b[i] == '1') s6[2] |= (uint8_t)(1 << (4 + i));
                p.width = 1728; p.yres = yy[w];
                n = t30_put_dcs(d, &p, FP_V29_9600, 0, 0, s6, 6);
                CHECK(t30_dcs_scan(d, n) == sc[k].t[w], "scan %s at %d: %d", sc[k].b, yy[w], t30_dcs_scan(d, n));
            }
        }
        /* DIS bits 11-14 */
        {
            uint8_t s[3] = { 0, 0, 0 };
            s[1] = 0x00; CHECK(t30_dis_modes(s) == 1u << FP_V27_2400, "0000");
            s[1] = 0x08; CHECK(t30_dis_modes(s) == ((1u << FP_V27_2400) | (1u << FP_V27_4800)), "0100");
            s[1] = 0x04; CHECK(t30_dis_modes(s) == ((1u << FP_V29_7200) | (1u << FP_V29_9600)), "1000");
            s[1] = 0x2C; CHECK(t30_dis_modes(s) == T30_MODES, "1101");
            /* no extend bit: what follows does not count (note 5) */
            { uint8_t y[4] = { 0, 2, 0, 4 }; CHECK(!t30_bit(y, 4, 27), "bit 27"); y[2] = 0x80; CHECK(t30_bit(y, 4, 27), "bit 27"); }
        }
    }
}

/* ------------------------------------------------------------ calls that go well */

static void test_modes(void)
{
    static const int delays[] = { 30, 300, 700 };
    char name[80];
    int m, c, ecm, d, k = 0;
    for (m = FP_V27_2400; m < FP_NMODES; m++) for (ecm = 0; ecm < 2; ecm++) for (c = T4_MH; c <= (ecm ? T4_MMR : T4_MR); c++) {
        d = delays[k++ % 3];
        if (k % SHORT_STEP(4)) continue;
        call_new();
        C.delay[0] = d; C.delay[1] = delays[k % 3];
        C.tell21 = k & 1;
        /* a mode we have and may offer; both have the slower ones too */
        CA.modes = 1u << m;
        CB.min_scan_ms = k % 5 == 0 ? 0 : k % 5 == 1 ? 5 : k % 5 == 2 ? 10 : k % 5 == 3 ? 20 : 40;
        CB.ecm = ecm;
        if (!ecm) CA.codings = 1u << c;         /* or MR would go as MH */
        add_page(1728, 8031, 3850, (t4_coding)c, 40, 20);
        if (k & 1) add_page(1728, 8031, 3850, (t4_coding)c, 30, 40);
        call_run(300);
        snprintf(name, sizeof name, "mode %d coding %d ecm %d delay %d", m, c, ecm, d);
        all_well(name, 0);
        CHECK(C.a.modes_used == 1 << m && t30_bitrate(C.a.s) == t30_rate(m) && t30_ecm(C.b.s) == ecm, "%s: used %x", name, C.a.modes_used);
        /* TCF long, pages short */
        if (m >= FP_V17_7200) CHECK(C.a.long_used == 1 && C.a.short_used == C.a.ndoc, "%s: long %d short %d", name, C.a.long_used, C.a.short_used);
        else CHECK(C.a.short_used == 0, "%s: short", name);
        CHECK(C.b.got[0].p.coding == (t4_coding)c, "%s: coding %d", name, C.b.got[0].p.coding);
        if (!ecm) CHECK(C.b.got[0].rows == 40 && C.b.got[0].bad == 0, "%s: rows %ld bad %ld", name, C.b.got[0].rows, C.b.got[0].bad);
    }
}

/* fill: rows as long as the receiver asked, the data unchanged between it */
static long min_row;
static void test_scan(void)
{
    static const int ms[] = { 0, 5, 10, 20, 40 };
    int i, c;
    for (i = 0; i < 5; i++) for (c = 0; c < 2; c++) {
        const got_t *g;
        long k, zeros = 0, bits = 0, first = 1;
        int ones = 0, tag = 0;
        call_new();
        CB.ecm = 0; CB.min_scan_ms = ms[i];
        CA.modes = 1u << FP_V29_9600; CA.codings = 1u << c;
        add_page(1728, 8031, 3850, (t4_coding)c, 50, 1);       /* short rows */
        call_run(200);
        g = &C.b.got[0];
        CHECK(g->good == 1 && g->rows == 50 && g->bad == 0, "scan %d: good %d rows %ld bad %ld", ms[i], g->good, g->rows, g->bad);
        min_row = 1 << 30;
        for (k = 0; k < g->n * 8L; k++) {
            int b = g->d[k >> 3] >> (k & 7) & 1;
            bits++;
            if (tag) { tag = 0; continue; }
            if (b && zeros >= 11) {
                if (!first && ones && bits + c < min_row) min_row = bits + c;
                first = 0; ones = 0; bits = c ? -1 : 0; zeros = 0; tag = c;
            } else if (b) { ones = 1; zeros = 0; } else zeros++;
        }
        CHECK(min_row >= 9600L * ms[i] / 1000, "scan %d coding %d: shortest row %ld bits", ms[i], c, min_row);
        CHECK(min_row <= 9600L * ms[i] / 1000 + 200, "scan %d coding %d: shortest row %ld bits, too much", ms[i], c, min_row);
    }
}

static void test_pages(void)
{
    int ecm, f64;
    for (ecm = 0; ecm < 2; ecm++) {
        call_new();
        CB.ecm = ecm;
        /* MPS between equal pages, EOM where something changes */
        add_page(1728, 8031, 3850, T4_MH, 60, 20);
        add_page(1728, 8031, 3850, T4_MH, 40, 30);
        add_page(1728, 8031, 7700, T4_MH, 50, 20);
        add_page(2048, 8031, 7700, T4_MH, 50, 20);
        add_page(3456, 16063, 15400, T4_MR, 50, 10);
        add_page(2592, 11811, 11811, T4_MR, 50, 10);
        add_page(2432, 8031, 15400, T4_MR, 50, 10);
        call_run(600);
        all_well(ecm ? "seven pages, ECM" : "seven pages", 0);
        CHECK(C.b.got[4].p.width == 3456 && C.b.got[4].p.xres == 16063 && C.b.got[4].p.yres == 15400, "page 5's size");
        if (!ecm) CHECK(C.a.sent[F_MPS] == 1 && C.a.sent[F_EOM] == 5 && C.a.sent[F_EOP] == 1, "MPS %d EOM %d EOP %d",
                        C.a.sent[F_MPS], C.a.sent[F_EOM], C.a.sent[F_EOP]);
    }
    /* what the far end does not have: another coding, resolution, width */
    call_new();
    CB.codings = 1 << T4_MR; CB.ecm = 0; CB.resolutions = T30_RES_STD | T30_RES_FINE; CB.max_width = 1728;
    add_page(4096, 16063, 15400, T4_MMR, 50, 10);
    call_run(200);
    all_well("fitted", 0);
    CHECK(C.b.got[0].p.coding == T4_MH && C.b.got[0].p.width == 1728 && C.b.got[0].p.yres == 7700, "fitted to %d %d %d",
          C.b.got[0].p.coding, C.b.got[0].p.width, C.b.got[0].p.yres);
    /* MR without ECM goes as MH if the program can, else as it is */
    for (ecm = 0; ecm < 2; ecm++) {
        call_new();
        CB.ecm = 0; C.a.as_is = ecm;
        add_page(1728, 8031, 3850, T4_MR, 50, 20); add_page(1728, 8031, 3850, T4_MR, 50, 20);
        call_run(200);
        all_well("MR or MH", 0);
        CHECK(C.b.got[0].p.coding == (ecm ? T4_MR : T4_MH) && C.b.got[1].p.coding == C.b.got[0].p.coding && C.a.sent[F_MPS] == 1,
              "coding %d, as it is %d, %d MPS", C.b.got[0].p.coding, ecm, C.a.sent[F_MPS]);
    }
    /* more than one block, 256 and 64 octet frames; exactly a block */
    for (f64 = 0; f64 < 2; f64++) {
        call_new();
        capture();
        add_page(1728, 8031, 3850, T4_MH, f64 ? 200 : 420, 255);
        std_page();
        if (f64) CB.ecm = 2;
        call_run(900);
        all_well("blocks", 0);
        CHECK(C.a.sent[F_PPS] >= 3, "PPS %d", C.a.sent[F_PPS]);
    }
}

/* the document's data by the octet, for lengths that rows do not hit */
static uint8_t raw_doc[70000]; static int raw_n, raw_pos, raw_pages;
static int raw_next(void *u, t30_page *p, const t30_page *w)
{
    static const t30_page q = { 1728, 8031, 3850, T4_MH, 297, 0, 0, 0 };
    (void)u;
    if (!w && raw_pages-- <= 0) return 0;
    *p = w ? *w : q; raw_pos = 0;
    return 1;
}
static int raw_read(void *u, uint8_t *b, int max)
{
    int n = raw_n - raw_pos;
    (void)u;
    if (n > max) n = max;
    memcpy(b, raw_doc + raw_pos, (size_t)n);
    raw_pos += n;
    return n;
}
static void test_sizes(void)
{
    static const int len[] = { 1, 255, 256, 257, 512, 65535, 65536, 65537 };
    int i, k, is64;
    for (is64 = 0; is64 < 2; is64++) for (i = 0; i < 8; i++) {
        const got_t *g;
        call_new();
        raw_n = is64 ? (len[i] + 3) / 4 : len[i]; raw_pages = 1;
        CA.next_page = raw_next; CA.read = raw_read; CA.peek_page = NULL;
        if (is64) CB.ecm = 2;
        C.ber[FP_V17_14400] = i & 1 ? 100000 : 0;       /* 1 in 43000 */
        C.only_pages = 1;
        call_run(900);
        g = &C.b.got[0];
        CHECK(C.b.ngot == 1 && g->good == 1 && g->n == raw_n && !memcmp(g->d, raw_doc, (size_t)raw_n),
              "%d octets, frames of %d: %d came, good %d", raw_n, is64 ? 64 : 256, g->n, g->good);
        k = is64 ? 16384 : 65536;
        CHECK(C.a.sent[F_PPS] >= (raw_n + k - 1) / k, "PPS %d", C.a.sent[F_PPS]);
        CHECK(t30_ended(C.a.s) == T30_OK && t30_ended(C.b.s) == T30_OK, "ended");
        CHECK(C.a.s->is64 == is64 && C.b.s->is64 == is64, "frame size");
    }
}

/* ------------------------------------------------------------ losses */

static void one_loss(int from_a, int fcf, int times, int how, int ecm, int trouble)
{
    char name[100];
    double t;
    term *x;
    call_new();
    x = from_a ? &C.a : &C.b;
    C.delay[0] = C.delay[1] = 30 + (int)rn(671);
    C.tell21 = (int)rn(2);
    CB.ecm = ecm;
    /* everything happens: MPS, EOM, EOP, a page of two blocks is in test_pages */
    std_page(); std_page(); std_page();
    C.a.doc[2].p.yres = 7700;
    x->drop_fcf = fcf; x->drop_n = times; x->drop_how = how;
    if (trouble) { C.ber[FP_V17_14400] = C.ber[FP_V17_12000] = 600000; C.only_pages = 1; }    /* 1 in 7000 */
    t = call_run(700);
    snprintf(name, sizeof name, "%s %02x lost %d how %d ecm %d delays %d", from_a ? "sender's" : "receiver's", fcf, times, how, ecm, C.delay[0]);
    CHECK(t > 0, "%s", name);
    if (times <= 2) {
        int k = good_pages(!ecm, 1, name);
        /* RTP or RTN are not possible here without trouble */
        CHECK(k == 3, "%s: %d pages, ended %d %d", name, k, t30_ended(C.a.s), t30_ended(C.b.s));
        CHECK(t30_ended(C.a.s) == T30_OK && t30_ended(C.b.s) == T30_OK, "%s: ended %d %d", name, t30_ended(C.a.s), t30_ended(C.b.s));
    } else {
        good_pages(!ecm, 1, name);
        if (fcf != F_DCN && x->sent[fcf]) CHECK(t30_ended(C.a.s) != T30_OK, "%s: it went well", name);
    }
}

static void test_loss(void)
{
    static const int a[] = { F_DCS, F_PPS, F_DCN }, b[] = { F_DIS, F_CFR, F_MCF };
    static const int pa[] = { F_DCS, F_MPS, F_EOM, F_EOP, F_DCN };
    static const int times[] = { 1, 2, 1000 };
    unsigned i, k;
    int how;
    for (k = 0; k < 3; k += SHORT_STEP(2)) for (how = 0; how < 2; how++) {
        if (SHORT_STEP(2) > 1 && how != (int)(k >> 1)) continue;
        for (i = 0; i < 3; i++) one_loss(1, a[i], times[k], how, 1, 0);
        for (i = 0; i < 3; i++) one_loss(0, b[i], times[k], how, 1, 0);
        for (i = 0; i < 5; i++) one_loss(1, pa[i], times[k], how, 0, 0);
        for (i = 0; i < 3; i++) one_loss(0, b[i], times[k], how, 0, 0);
        one_loss(0, F_PPR, times[k], how, 1, 1);
    }
    /* TCF and pages as signals; pages that the receiver does not notice */
    for (k = 1; k <= 3; k++) for (how = 0; how < 2; how++) {
        char name[80];
        snprintf(name, sizeof name, "%u page signals lost, ecm %d", k, how);
        call_new(); CB.ecm = how; std_page(); std_page();
        C.a.drop_fcf = -1; C.a.drop_n = (int)k;
        call_run(700);
        all_well(name, 0);
        snprintf(name, sizeof name, "%u trainings missed, ecm %d", k, how);
        call_new(); CB.ecm = how; std_page(); std_page(); std_page();
        C.b.drop_train = (int)k;
        call_run(700);
        all_well(name, 0);
    }
}

/* A page's signal vanishes whole, and the MPS after it is not to be taken
 * for the one before the page */
static void test_ghost(void)
{
    int k, ecm;
    for (ecm = 0; ecm < 2; ecm++) for (k = 1; k < 4; k++) {
        char name[60];
        call_new(); CB.ecm = ecm;
        add_page(1728, 8031, 3850, T4_MH, 60, 60); add_page(1728, 8031, 3850, T4_MH, 60, 60); add_page(1728, 8031, 3850, T4_MH, 60, 60);
        C.a.drop_page = k;
        call_run(700);
        snprintf(name, sizeof name, "page signal %d vanished, ecm %d", k, ecm);
        all_well(name, 0);
    }
    /* so short a page that the MPS after it could be the last one again: the
     * pump heard it, and says so */
    for (ecm = 0; ecm < 2; ecm++) for (k = 0; k < 2; k++) {
        call_new(); CB.ecm = ecm; C.tell_missed = 1;
        add_page(1728, 8031, 3850, T4_MH, 60, 60);
        add_page(1728, 8031, 3850, T4_MH, 6, 10);
        add_page(1728, 8031, 3850, T4_MH, 60, 60);
        C.missed_at = 2;
        if (k) CA.modes = CB.modes = 1u << FP_V29_9600;
        call_run(700);
        all_well("a short page not trained on", 0);
        CHECK(C.missed_at == 0, "no page was missed");
        CHECK(ecm || C.b.sent[F_RTN] == 1, "%d RTN", C.b.sent[F_RTN]);
    }
}

static void test_missed(void)
{
    int i, ecm, times;
    /* a lost MCF is not a lost page: the page comes once */
    for (i = 0; i < 6; i += SHORT_STEP(3)) {
        call_new(); CB.ecm = 0; C.tell_missed = 1;
        C.delay[0] = C.delay[1] = 30 + 120 * i;
        add_page(1728, 8031, 3850, T4_MH, 6, 10); add_page(1728, 8031, 3850, T4_MH, 6, 10); add_page(1728, 8031, 3850, T4_MH, 6, 10);
        C.b.drop_fcf = F_MCF; C.b.drop_n = 1;
        call_run(300);
        all_well("a lost MCF", 0);
        CHECK(C.b.ngot == 3 && C.a.page_sends == 3 && C.b.sent[F_RTN] == 0 && C.a.sent[F_MPS] == 3, "a lost MCF: %d pages came, %d sent, %d MPS",
              C.b.ngot, C.a.page_sends, C.a.sent[F_MPS]);
    }
    /* a page longer than T2's three turns: its command is waited for */
    for (ecm = 0; ecm < 2; ecm++) {
        call_new(); CB.ecm = ecm; C.tell_missed = 1;
        std_page(); add_page(1728, 8031, 3850, T4_MH, 160, 60);
        C.missed_at = 2;
        call_run(700);
        all_well("a long page not trained on", 0);
        CHECK(C.missed_at == 0 && C.a.page_sends == 3 + ecm && C.a.sent[F_PPS] == (ecm ? 4 : 0), "a long page, ecm %d: %d signals, %d PPS", ecm, C.a.page_sends, C.a.sent[F_PPS]);
    }
    /* where it means nothing it changes nothing: the same call to the sample */
    for (ecm = 0; ecm < 2; ecm++) for (i = 0; i < 4; i += SHORT_STEP(3)) {
        long now[2];
        int sent[2][NFCF];
        uint32_t seed = rnd_state;
        unsigned poked = 0;
        for (times = 0; times < 2; times++) {
            rnd_state = seed;
            call_new(); CB.ecm = ecm; C.poke = times;
            std_page(); std_page(); std_page();
            C.a.doc[2].p.yres = 7700;
            if (i == 1) { C.a.drop_fcf = F_DCS; C.a.drop_n = 1; }
            if (i == 2) { C.b.drop_fcf = F_MCF; C.b.drop_n = 1; }
            if (i == 3) C.ber[FP_V17_14400] = 40000000;
            call_run(300);
            all_well("missed at any time", 0);
            now[times] = C.now;
            memcpy(sent[times], C.b.sent, sizeof C.b.sent);
            poked = C.poked;
        }
        CHECK(now[0] == now[1] && !memcmp(sent[0], sent[1], sizeof sent[0]), "missed at any time, ecm %d, %d: %ld and %ld", ecm, i, now[0], now[1]);
        /* all there are */
        CHECK(poked == 0x1FDF, "states %x", poked);
    }
    /* anywhere, at random: a page may come twice, none is lost */
    for (i = 0; i < SOME(60); i++) {
        call_new(); CB.ecm = i & 1; C.poke = 2;
        std_page(); std_page(); std_page();
        if (i & 2) { C.b.drop_fcf = F_MCF; C.b.drop_n = 1; }
        call_run(700);
        all_well("missed at random", 1);
    }
}

/* ------------------------------------------------------------ TCF, fallback, errors */

static void test_fallback(void)
{
    static const int order[] = { FP_V17_14400, FP_V17_12000, FP_V17_9600, FP_V17_7200, FP_V27_4800, FP_V27_2400 };
    static const int order29[] = { FP_V29_9600, FP_V29_7200, FP_V27_4800, FP_V27_2400 };
    int n, i, v29;
    for (v29 = 0; v29 < 2; v29++) for (n = 1; n <= (v29 ? 4 : 6); n++) {
        const int *o = v29 ? order29 : order;
        call_new();
        if (v29) CB.modes &= ~((1u << FP_V17_7200) | (1u << FP_V17_9600) | (1u << FP_V17_12000) | (1u << FP_V17_14400));
        CB.ecm = n & 1;
        for (i = 0; i < n; i++) C.ber[o[i]] = 40000000;         /* 1 in 100 */
        std_page();
        call_run(300);
        if (n < (v29 ? 4 : 6)) {
            all_well("fallback", 0);
            CHECK(C.a.ntcf == n + 1 && t30_bitrate(C.b.s) == t30_rate(o[n]), "fallback %d: %d trainings, %d bit/s", n, C.a.ntcf, t30_bitrate(C.b.s));
        } else CHECK(t30_ended(C.a.s) == T30_TRAIN_FAILED && C.a.ntcf == n + 2, "all fail: %d, %d trainings", t30_ended(C.a.s), C.a.ntcf);
        for (i = 0; i < C.a.ntcf && i < n; i++) CHECK(C.a.modes_tcf[i] == o[i], "fallback %d: %d", i, C.a.modes_tcf[i]);
        CHECK(C.b.sent[F_FTT] == (n < (v29 ? 4 : 6) ? n : n + 2), "FTT %d", C.b.sent[F_FTT]);
    }
}

static void test_errors(void)
{
    int i, ok = 0, ctc = 0, ppr = 0, rtn = 0, rtp = 0, sent_ok = 0;
    /* ECM: exact, whatever the rate of errors, or not good */
    for (i = 0; i < SOME(60); i++) {
        call_new();
        C.only_pages = i % 3 != 0;
        C.delay[0] = 30 + (int)rn(600); C.delay[1] = 30 + (int)rn(600);
        C.ber[FP_V17_14400] = rn(3000000); C.ber[FP_V17_12000] = rn(2500000);
        C.ber[FP_V17_9600] = rn(1500000); C.ber[FP_V17_7200] = rn(400000); C.ber[FP_V27_4800] = rn(100000);
        if (i % 5 == 4) CB.ecm = 2;
        add_page(1728, 8031, 3850, (t4_coding)(i % 3), 100, 40 + (int)rn(200));
        add_page(1728, 8031, 3850, (t4_coding)(i % 3), 100, 40);
        call_run(3000);
        good_pages(0, 1, "ECM with errors");
        if (t30_ended(C.a.s) == T30_OK) { all_well("ECM with errors", 0); ok++; }
        ctc += C.a.sent[F_CTC]; ppr += C.b.sent[F_PPR];
        if (C.a.sent[F_CTC]) CHECK(C.a.long_used >= 1 + C.a.sent[F_CTC] - 2, "long training after CTC");
    }
    CHECK(ok >= SOME(55) && ppr > SOME(50) && ctc > SOME(3), "ECM: %d calls whole, %d PPR, %d CTC", ok, ppr, ctc);
    /* nothing gets through at any rate: EOR, and nobody calls it good */
    call_new();
    C.only_pages = 1;
    for (i = 0; i < FP_NMODES; i++) C.ber[i] = 40000000;
    std_page(); std_page();
    call_run(3000);
    CHECK(t30_ended(C.a.s) == T30_PAGE_REJECTED && t30_ended(C.b.s) == T30_PAGE_REJECTED && C.a.sent[F_EOR] == 1,
          "EOR %d, ended %d %d", C.a.sent[F_EOR], t30_ended(C.a.s), t30_ended(C.b.s));
    CHECK(t30_pages(C.a.s) == 0 && t30_pages(C.b.s) == 0 && C.b.ngot == 1 && C.b.got[0].good == 0, "EOR: page good");
    /* without ECM: good pages have few bad rows, bad ones come again */
    for (i = 0; i < SOME(60); i++) {
        int k;
        call_new();
        CB.ecm = 0; C.only_pages = 1; CA.codings = 1u << (i & 1);
        C.ber[FP_V17_14400] = rn(300000); C.ber[FP_V17_12000] = rn(200000); C.ber[FP_V17_9600] = rn(100000);
        add_page(1728, 8031, 3850, (t4_coding)(i & 1), 200, 20); add_page(1728, 8031, 3850, (t4_coding)(i & 1), 200, 20);
        call_run(900);
        good_pages(1, 0, "errors");
        for (k = 0; k < C.b.ngot; k++) if (C.b.got[k].good == 1)
            CHECK(C.b.got[k].bad * 20 <= C.b.got[k].rows && C.b.got[k].rows >= 190, "good with %ld of %ld rows bad", C.b.got[k].bad, C.b.got[k].rows);
        rtn += C.b.sent[F_RTN]; rtp += C.b.sent[F_RTP];
        sent_ok += t30_ended(C.a.s) == T30_OK;
    }
    CHECK(rtn > SOME(5) && rtp > SOME(3) && sent_ok > SOME(40) - SHORT_STEP(2) + 1, "without ECM: %d RTN, %d RTP, %d calls whole", rtn, rtp, sent_ok);
}

/* ------------------------------------------------------------ untidy lines */

static void test_untidy(void)
{
    double worst_cut = 0;
    int i;
    /* our own V.21 heard back */
    for (i = 0; i < 24; i += SHORT_STEP(5)) {
        call_new();
        C.echo = 40 + 60 * i;
        C.delay[0] = C.delay[1] = 30 + 20 * i;
        CB.ecm = i & 1; C.tell21 = i >> 1 & 1;
        std_page(); std_page(); std_page();
        C.a.doc[2].p.yres = 7700;
        call_run(400);
        all_well("echo", CB.ecm ? 0 : 1);
    }
    /* the line goes dead, anywhere: both notice */
    for (i = 0; i < SOME(150); i++) {
        double t;
        call_new();
        CB.ecm = i & 1;
        std_page(); std_page(); std_page();
        C.a.doc[1].dense = 150;
        C.a.doc[2].p.yres = 7700;
        C.cut = C.now + 1 + (long)rn(8000 * 55);
        t = call_run(400);
        good_pages(1, 1, "cut");
        t -= (double)(C.cut - 1000) / 8000;
        if (t > worst_cut) worst_cut = t;
        CHECK(t < 110, "a dead line was noticed after %.0f s", t);
    }
    printf("  a dead line is noticed after %.0f s at most\n", worst_cut);
    /* our side ends the call, anywhere */
    for (i = 0; i < SOME(60); i++) {
        t30_pump pa = { &C.a, pump_line, NULL }, pb = { &C.b, pump_line, NULL };
        long stop_at, k, start;
        call_new();
        CB.ecm = i & 1;
        std_page(); std_page();
        CA.user = &C.a; CB.user = &C.b;
        t30_init(C.a.s, &CA, &pa); t30_init(C.b.s, &CB, &pb);
        stop_at = C.now + (long)rn(8000 * 30);
        for (start = -1, k = 0; k < 8000 * 200; k++) {
            int r = (int)(C.now & 16383);
            if (C.now == stop_at) { t30_stop(i & 2 ? C.a.s : C.b.s); start = C.now; }
            t30_tick(C.a.s); t30_tick(C.b.s);
            C.ring[0][r] = pump_tx(&C.a); C.ring[1][r] = pump_tx(&C.b);
            pump_rx(&C.a, C.ring[1][(r - 480) & 16383]); pump_rx(&C.b, C.ring[0][(r - 480) & 16383]);
            C.now++;
            if (start >= 0 && t30_ended(i & 2 ? C.a.s : C.b.s) != T30_RUNNING) break;
        }
        CHECK(t30_ended(i & 2 ? C.a.s : C.b.s) == T30_OUR_STOP && C.now - start < 8000 * 5, "stop: %d after %ld ms",
              t30_ended(i & 2 ? C.a.s : C.b.s), (C.now - start) / 8);
    }
}

/* ------------------------------------------------------------ a far end by hand */

/* one session alone; what it hears is made here */
static struct {
    t30_t *s;
    t30_line what; int mode, sh;
    long now, t0, acc; long over;
    int  fcf;                   /* the last command or response it sent, 0 when read */
    int  sends, idle;
    uint8_t bits[40000]; int nbits, pos; long bacc;
    int  page;                  /* bits go as a page */
    int  got_good, got_any, begun, again[16];
    long rows, bad;             /* of the last page */
    uint8_t last[64];           /* its last V.21 frame, and what it wrote */
    uint8_t data[70000]; int ndata;
    int  said;                  /* training was told */
} H;
static void h_line(void *u, t30_line what, fp_mode mode, int sh)
{
    (void)u;
    H.what = what; H.mode = mode; H.sh = sh; H.t0 = H.now; H.over = 0; H.acc = 0;
    if (what == T30_LINE_SEND && mode == FP_V21) {
        const uint8_t *l = H.s->tbuf;
        int i = 0, last = 0;
        while (i < H.s->tbuf_n) { last = i; i += l[i] + 1; }
        H.fcf = t30_rev8(l[last + 3]) & 0x7F;
        H.sends++;
        memcpy(H.last, l + last + 1, l[last] < 64 ? l[last] : 64);
    } else if (what == T30_LINE_SEND) H.fcf = -1;
}
static void h_end(void *u, int good, long rows, long bad) { (void)u; H.rows = rows; H.bad = bad; H.got_any++; H.got_good += good; }
static void h_end_stop(void *u, int good, long rows, long bad) { h_end(u, good, rows, bad); if (good) t30_stop(H.s); }
static void h_write_stop(void *u, const uint8_t *b, int n) { (void)u; (void)b; (void)n; t30_stop(H.s); }
static void h_begin(void *u, const t30_page *p) { (void)u; if (H.begun < 16) H.again[H.begun] = p->again; H.begun++; }
static void h_write(void *u, const uint8_t *b, int n)
{
    (void)u;
    if (H.ndata + n > (int)sizeof H.data) n = (int)sizeof H.data - H.ndata;
    memcpy(H.data + H.ndata, b, (size_t)n);
    H.ndata += n;
}
static void h_init(const t30_cfg *c)
{
    t30_pump p = { NULL, h_line, NULL };
    t30_t *s = H.s ? H.s : malloc(sizeof *s);
    memset(&H, 0, sizeof H);
    H.s = s;
    CHECK(t30_init(s, c, &p) == 0, "init");
}
static void h_bits(const uint8_t *o, int n, int stuff)
{
    int i, ones = 0;
    for (i = 0; i < n * 8 && H.nbits < 39990; i++) {
        int b = o[i >> 3] >> (i & 7) & 1;
        H.bits[H.nbits++] = (uint8_t)b;
        ones = b ? ones + 1 : 0;
        if (stuff && ones == 5) { H.bits[H.nbits++] = 0; ones = 0; }
    }
}
static void h_flags(int n) { static const uint8_t f = 0x7E; while (n-- > 0) h_bits(&f, 1, 0); }
static void h_frame(int fcf, const uint8_t *fif, int n)
{
    uint8_t l[300];
    int k = t30_put_frame(l, 0, sizeof l, 1, fcf, fif, n);
    if (k) { h_bits(l + 1, k - 1, 1); h_flags(1); }
}
static void h_say(int fcf, const uint8_t *fif, int n) { H.nbits = H.pos = 0; h_flags(38); h_frame(fcf, fif, n); h_flags(1); }

static void h_tick(void)
{
    t30_tick(H.s);
    H.now++;
    if (H.what == T30_LINE_SEND) {
        if (H.over) { if (H.now - H.over > 80) { H.what = T30_LINE_SILENT; t30_sent(H.s); } return; }
        if (H.mode != FP_V21 && H.now - H.t0 < far_ms(H.mode, H.sh) * 8) return;
        H.acc += H.mode == FP_V21 ? 300 : t30_rate(H.mode);
        while (H.acc >= 8000) { H.acc -= 8000; if (t30_getbit(H.s) < 0) { H.over = H.now; break; } }
    }
    if (H.pos < H.nbits) {
        H.bacc += H.page ? 9600 : 300;
        while (H.bacc >= 8000 && H.pos < H.nbits) {
            H.bacc -= 8000;
            if (H.what == T30_LINE_LISTEN) {
                if (H.page) t30_putbit_page(H.s, H.bits[H.pos]); else t30_putbit_v21(H.s, H.bits[H.pos]);
            }
            H.pos++;
        }
        if (H.pos == H.nbits) {
            if (H.page) { if (H.what == T30_LINE_LISTEN) t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_LOST); }
            else t30_rx_state(H.s, FP_V21, FP_RX_LOST);
            H.page = 0;
            H.nbits = H.pos = 0;
        }
    }
}
/* runs until the session has sent fcf and listens, or ended; 0: it did not */
static int h_until(int fcf, int secs)
{
    long end = H.now + secs * 8000L;
    while (H.now < end) {
        h_tick();
        if (t30_ended(H.s) != T30_RUNNING) return 0;
        if (H.what == T30_LINE_LISTEN && H.fcf == fcf && H.pos == H.nbits) { H.fcf = 0; return 1; }
    }
    return 0;
}
static void h_finish(int secs, int why, const char *name)
{
    long end = H.now + secs * 8000L;
    while (H.now < end && t30_ended(H.s) == T30_RUNNING) h_tick();
    CHECK(t30_ended(H.s) == (t30_end)why, "%s: ended %d, not %d, at %ld s", name, t30_ended(H.s), why, H.now / 8000);
}

static int h_next(void *u, t30_page *p, const t30_page *w)
{
    static const t30_page q = { 1728, 8031, 3850, T4_MH, 297, 0, 0, 0 };
    int *left = u;
    if (!w && (*left)-- <= 0) return 0;
    *p = w ? *w : q; raw_pos = 0;
    return 1;
}
static int h_peek(void *u, t30_page *p)
{
    static const t30_page q = { 1728, 8031, 3850, T4_MH, 297, 0, 0, 0 };
    if (*(int *)u <= 0) return 0;
    *p = q;
    return 1;
}
static int h_peek_more(void *u, t30_page *p) { (void)u; { int one = 1; return h_peek(&one, p); } }
static void h_rewind(void *u) { (void)u; raw_pos = 0; }
static int h_left;
static t30_cfg h_sender(int pages)
{
    t30_cfg c = base_cfg(1);
    c.next_page = h_next; c.peek_page = h_peek; c.read = raw_read; c.rewind = h_rewind; c.ended = NULL;
    h_left = pages; c.user = &h_left;
    raw_n = 600;
    return c;
}

static const uint8_t dis_ecm[4] = { 0x00, 0x2E, 0xF0, 0x04 }, dis_plain[3] = { 0x00, 0x2E, 0x70 };
static int h_upto_page(const uint8_t *dis, int n)
{
    int ok;
    while (H.now < 8000 * 5) h_tick();
    h_say(F_DIS, dis, n);
    ok = h_until(-1, 20);               /* TCF is out */
    h_say(F_CFR, NULL, 0);
    return ok;
}

static void test_by_hand(void)
{
    t30_cfg c;
    uint8_t f[40];
    int i;

    /* nobody there; a voice */
    c = h_sender(1); h_init(&c); h_finish(70, T30_NO_ANSWER, "silence");
    CHECK(H.now > 55 * 8000 && H.now < 70 * 8000, "T0 %ld s", H.now / 8000);
    c = base_cfg(0); c.page_begin = NULL; c.write = NULL; c.page_end = h_end; c.ended = NULL;
    h_init(&c); h_finish(50, T30_NOT_FAX, "no DCS");
    CHECK(H.now > 30 * 8000 && H.sends >= 5, "T1 %ld s, %d DIS", H.now / 8000, H.sends);

    /* a receiver that cannot receive; DCN instead of answers */
    c = h_sender(1); h_init(&c);
    while (H.now < 8000 * 5) h_tick();
    memset(f, 0, 3); h_say(F_DIS, f, 3); h_finish(20, T30_INCOMPATIBLE, "bit 10 is 0");
    c = h_sender(1); h_init(&c);
    while (H.now < 8000 * 5) h_tick();
    h_say(F_DIS, dis_plain, 3); h_until(-1, 20); h_say(F_DCN, NULL, 0); h_finish(3, T30_FAR_DISCONNECT, "DCN for CFR");
    c = h_sender(1); h_init(&c); h_upto_page(dis_plain, 3); CHECK(h_until(F_EOP, 60), "EOP");
    h_say(F_DCN, NULL, 0); h_finish(3, T30_FAR_DISCONNECT, "DCN for MCF");
    CHECK(t30_pages(H.s) == 0, "pages");

    /* DIS for our DCS, three times; FTT for ever; the wrong answer for ever */
    c = h_sender(1); h_init(&c);
    while (H.now < 8000 * 5) h_tick();
    for (h_say(F_DIS, dis_plain, 3), i = 0; h_until(-1, 20); i++) h_say(F_DIS, dis_plain, 3);
    h_finish(10, T30_NO_REPLY, "DIS for DCS"); CHECK(i == 3, "%d tries", i);
    c = h_sender(1); h_init(&c);
    while (H.now < 8000 * 5) h_tick();
    for (h_say(F_DIS, dis_plain, 3), i = 0; h_until(-1, 20); i++) h_say(F_FTT, NULL, 0);
    h_finish(10, T30_TRAIN_FAILED, "FTT for ever"); CHECK(i == 8, "%d trainings", i);
    c = h_sender(1); h_init(&c); h_upto_page(dis_plain, 3);
    for (i = 0; h_until(F_EOP, 60); i++) h_say(F_CFR, NULL, 0);
    h_finish(10, T30_PROTOCOL, "CFR for EOP"); CHECK(i == 3, "%d tries", i);

    /* CRP: the command again at once, three times in all */
    c = h_sender(1); h_init(&c); h_upto_page(dis_plain, 3);
    CHECK(h_until(F_EOP, 60), "EOP");
    { long t = H.now; h_say(F_CRP, NULL, 0); CHECK(h_until(F_EOP, 10) && H.now - t < 8000 * 3, "CRP: %ld ms", (H.now - t) / 8); }
    h_say(F_MCF, NULL, 0); h_finish(10, T30_OK, "CRP, MCF"); CHECK(t30_pages(H.s) == 1, "pages");

    /* RTN: the page again, slower, three times; PIP and PIN are a yes and a no */
    c = h_sender(1); h_init(&c); h_upto_page(dis_plain, 3);
    for (i = 0; h_until(F_EOP, 60); i++) {
        h_say(F_RTN, NULL, 0);
        if (i < 2) { CHECK(h_until(-1, 20), "TCF after RTN"); CHECK(t30_bitrate(H.s) == (i ? 9600 : 12000), "rate"); h_say(F_CFR, NULL, 0); }
    }
    h_finish(10, T30_PAGE_REJECTED, "RTN for ever"); CHECK(i == 3 && t30_pages(H.s) == 0, "%d pages sent", i);
    c = h_sender(2); h_init(&c); h_upto_page(dis_plain, 3);
    CHECK(h_until(F_MPS, 60), "MPS"); h_say(F_PIP, NULL, 0);
    CHECK(h_until(-1, 30), "TCF after PIP"); h_say(F_CFR, NULL, 0);
    CHECK(h_until(F_EOP, 60), "EOP"); h_say(F_PIN, NULL, 0);
    CHECK(h_until(-1, 30), "TCF after PIN"); h_say(F_CFR, NULL, 0);
    CHECK(h_until(F_EOP, 60), "EOP"); h_say(F_RTP, NULL, 0);
    h_finish(10, T30_OK, "PIP, PIN, RTP"); CHECK(t30_pages(H.s) == 2, "pages %d", t30_pages(H.s));

    /* RNR: RR until T5; and one that gets ready */
    c = h_sender(1); h_init(&c); h_upto_page(dis_ecm, 4);
    CHECK(h_until(F_PPS, 60), "PPS");
    { long t = H.now; h_say(F_RNR, NULL, 0); for (i = 0; h_until(F_RR, 10); i++) h_say(F_RNR, NULL, 0);
      h_finish(10, T30_NO_REPLY, "RNR for ever"); CHECK(i > 5 && H.now - t > 55 * 8000 && H.now - t < 72 * 8000, "T5: %ld s", (H.now - t) / 8000); }
    c = h_sender(1); h_init(&c); h_upto_page(dis_ecm, 4);
    CHECK(h_until(F_PPS, 60), "PPS"); h_say(F_RNR, NULL, 0);
    CHECK(h_until(F_RR, 10), "RR"); CHECK(h_until(F_RR, 10), "RR once more"); h_say(F_RNR, NULL, 0);
    CHECK(h_until(F_RR, 10), "RR"); h_say(F_MCF, NULL, 0); h_finish(10, T30_OK, "RNR, MCF");

    /* PPR that asks for all, for ever: CTC down to 2400, EOR, the end */
    c = h_sender(1); h_init(&c); h_upto_page(dis_ecm, 4);
    memset(f, 0xFF, 32);
    {
        int ctc = 0, eor = 0, n = 0;
        long end = H.now + 8000L * 1200;
        while (H.now < end && t30_ended(H.s) == T30_RUNNING) {
            h_tick();
            if (H.what != T30_LINE_LISTEN || H.pos < H.nbits || !H.fcf) continue;
            if (H.fcf == F_PPS) { n++; h_say(F_PPR, f, 32); }
            if (H.fcf == F_CTC) { ctc++; h_say(F_CTR, NULL, 0); }
            if (H.fcf == F_EOR) { eor++; h_say(F_ERR, NULL, 0); }
            H.fcf = 0;
        }
        CHECK(t30_ended(H.s) == T30_PAGE_REJECTED && ctc == 5 && eor == 1 && n == 24, "PPR for ever: ended %d, %d CTC, %d EOR, %d PPS",
              t30_ended(H.s), ctc, eor, n);
        CHECK(t30_bitrate(H.s) == 2400, "at %d", t30_bitrate(H.s));
    }

    /* a sender: EOM is answered, then DIS comes again; EOP lost its MCF; no DCN */
    c = base_cfg(0); c.page_begin = NULL; c.write = NULL; c.page_end = h_end; c.ended = NULL; c.ecm = 0;
    h_init(&c);
    CHECK(h_until(F_DIS, 10), "DIS");
    {
        static const uint8_t dcs[3] = { 0x00, 0x06, 0x70 };     /* V.29 9600 */
        static t4_enc_t e;
        static uint8_t row[T4_ROW_OCTETS], o[T4_ENC_MAX];
        int k, r;
        for (r = 0; r < 2; r++) {
            h_say(F_TSI | 0x80, dis_plain, 3);
            H.nbits = 0; h_flags(38); h_frame(F_DCS | 0x80, dcs, 3); h_flags(1);
            while (H.pos < H.nbits) h_tick();
            for (k = 0; k < 600; k++) h_tick();
            t30_rx_state(H.s, FP_V29_9600, FP_RX_TRAIN); for (k = 0; k < 2000; k++) h_tick();
            t30_rx_state(H.s, FP_V29_9600, FP_RX_DATA);
            for (k = 0; k < 14400; k++) H.bits[k] = 0;
            H.nbits = 14400; H.page = 1;
            CHECK(h_until(F_CFR, 10), "CFR");
            for (k = 0; k < 600; k++) h_tick();
            t30_rx_state(H.s, FP_V29_9600, FP_RX_TRAIN); for (k = 0; k < 2000; k++) h_tick();
            t30_rx_state(H.s, FP_V29_9600, FP_RX_DATA);
            t4_enc_init(&e, T4_MH, 1728, 2, 0);
            for (k = 0; k < 30; k++) h_bits(o, t4_enc_row(&e, row, o, sizeof o), 0);
            h_bits(o, t4_enc_end(&e, o, sizeof o), 0);
            H.page = 1;
            while (H.pos < H.nbits) h_tick();
            for (k = 0; k < 600; k++) h_tick();
            h_say((r ? F_EOP : F_PEOM) | 0x80, NULL, 0);
            CHECK(h_until(F_MCF, 10), "MCF");
            if (!r) { CHECK(h_until(F_DIS, 10), "DIS after EOM"); continue; }
            h_say(F_EOP | 0x80, NULL, 0); CHECK(h_until(F_MCF, 10), "MCF again");
        }
        h_finish(10, T30_OK, "no DCN");
        CHECK(H.got_good == 2 && H.got_any == 2 && t30_pages(H.s) == 2, "%d good of %d", H.got_good, H.got_any);
    }

    /* V.21 comes and goes without a frame (our echo, cut off in one), then the
     * answer, all in one LISTEN: no new command between them, and the end of
     * the first signal does not end the wait */
    for (i = 0; i < 3; i++) {
        int n, sends;
        c = h_sender(1); h_init(&c); h_upto_page(dis_plain, 3); CHECK(h_until(F_EOP, 60), "EOP");
        sends = H.sends;
        for (n = 0; n < 1 + i; n++) {
            H.nbits = H.pos = 0; h_flags(6); h_frame(F_EOP | 0x80, NULL, 0); H.nbits -= 20 + n;
            while (H.pos < H.nbits) h_tick();
            { long e = H.now + 800; while (H.now < e) h_tick(); }
        }
        H.nbits = H.pos = 0; h_flags(3); h_frame(F_MCF, NULL, 0);
        while (H.pos < H.nbits) h_tick();
        CHECK(H.sends == sends, "a command between: %d", H.sends - sends);
        h_finish(5, T30_OK, "echo, then MCF");
        CHECK(H.sends == sends + 1 && t30_pages(H.s) == 1, "echo, then MCF: %d sent", H.sends - sends);
    }
    /* and the receiver's wait: T2 begins again when a signal goes */
    c = base_cfg(0); c.page_begin = NULL; c.write = NULL; c.page_end = h_end; c.ended = NULL;
    h_init(&c); CHECK(h_until(F_DIS, 10), "DIS");
    h_flags(6); while (H.pos < H.nbits) h_tick();
    { long e = H.now + 8 * 2500; while (H.now < e) h_tick(); }
    CHECK(H.sends == 1, "DIS too early: %d", H.sends);
    h_say(F_DCS | 0x80, dis_ecm, 4); while (H.pos < H.nbits) h_tick();
    h_tick();
    CHECK(H.s->have_dcs, "DCS after a signal without a frame");

    /* peek_page spoke of a page, the far end was told of it (MPS), and
     * next_page has none: the document did not go out whole */
    c = h_sender(1); c.peek_page = h_peek_more; h_init(&c); h_upto_page(dis_plain, 3);
    CHECK(h_until(F_MPS, 60), "MPS"); h_say(F_MCF, NULL, 0);
    h_finish(10, T30_PAGE_LOST, "a page less than was said"); CHECK(t30_pages(H.s) == 1, "pages");

    /* what t30_init refuses */
    {
        t30_pump p = { NULL, h_line, NULL };
        c = h_sender(1); c.modes = 0; CHECK(t30_init(H.s, &c, &p) < 0, "no modes");
        c = h_sender(1); c.calling = 0; CHECK(t30_init(H.s, &c, &p) < 0, "polling");
        c = h_sender(1); c.next_page = NULL; CHECK(t30_init(H.s, &c, &p) < 0, "no document");
    }
}

/* ---- a sender by hand */

static void h_run(int ms) { long e = H.now + ms * 8L; while (H.now < e) h_tick(); }
static void h_cmd(int fcf, const uint8_t *fif, int n) { h_say(fcf | 0x80, fif, n); while (H.pos < H.nbits) h_tick(); }
/* the bits collected go as a page signal */
static void h_signal(void)
{
    int n = H.nbits;
    H.nbits = 0;
    h_run(75);
    t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_TRAIN);
    h_run(250);
    t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_DATA);
    H.nbits = n; H.page = 1;
    while (H.pos < H.nbits) h_tick();
    h_run(75);
}
static void h_fcd(int no, int len)
{
    uint8_t o[300];
    int i, f;
    o[0] = 0xFF; o[1] = W_CTL; o[2] = W_FCD; o[3] = (uint8_t)no;
    for (i = 0; i < len; i++) o[4+i] = (uint8_t)(no * 7 + i);
    f = ~v42_fcs16(V42_FCS16_INIT, o, (size_t)len + 4) & 0xFFFF;
    o[4+len] = (uint8_t)f; o[5+len] = (uint8_t)(f >> 8);
    h_bits(o, len + 6, 1); h_flags(1);
}
static void h_rcp(void)
{
    uint8_t o[5] = { 0xFF, W_CTL, W_RCP };
    int i, f = ~v42_fcs16(V42_FCS16_INIT, o, 3) & 0xFFFF;
    o[3] = (uint8_t)f; o[4] = (uint8_t)(f >> 8);
    for (i = 0; i < 3; i++) { h_bits(o, 5, 1); h_flags(1); }
}
/* through phase B; V.29 9600 */
static void h_receiver(int ecm, const uint8_t *dcs, int n)
{
    t30_cfg c = base_cfg(0);
    c.page_begin = h_begin; c.write = h_write; c.page_end = h_end; c.ended = NULL; c.ecm = ecm;
    h_init(&c);
    CHECK(h_until(F_DIS, 10), "DIS");
    h_cmd(F_DCS, dcs, n);
    memset(H.bits, 0, 14400); H.nbits = 14400;
    h_signal();
    CHECK(h_until(F_CFR, 5), "CFR");
}
/* PPS or EOR; what the answer is */
static int h_post(int fcf, int q, int page, int block, int frames)
{
    uint8_t f[4];
    f[0] = q ? t30_rev8((uint8_t)(q | 0x80)) : 0;
    f[1] = (uint8_t)page; f[2] = (uint8_t)block; f[3] = (uint8_t)(frames - 1);
    H.fcf = 0;
    if (fcf == F_PPS) h_cmd(fcf, f, 4); else h_cmd(fcf, f, fcf == F_EOR);
    h_run(2500);
    return H.what == T30_LINE_LISTEN ? H.fcf : 0;
}
static int h_wants(int n)               /* PPR: bit n */
{
    return H.last[3 + n / 8] >> (n & 7) & 1;
}
static int h_exact(int frames, int size, int last)
{
    int i, k, at = 0;
    for (k = 0; k < frames; k++) for (i = 0; i < (k == frames - 1 ? last : size); i++, at++)
        if (H.data[at] != (uint8_t)(k * 7 + i)) return 0;
    return at == H.ndata;
}
static void h_rows(int rows, int rtc)
{
    static t4_enc_t e;
    static uint8_t row[T4_ROW_OCTETS], o[T4_ENC_MAX];
    t4_enc_init(&e, T4_MH, 1728, 2, 0);
    while (rows-- > 0) h_bits(o, t4_enc_row(&e, row, o, sizeof o), 0);
    if (rtc) h_bits(o, t4_enc_end(&e, o, sizeof o), 0);
}

/* Without ECM: a page of white rows whose signal ends cut bits before the end
 * of its RTC. The rows from bad on, nbad of them, do not decode. Returns the
 * answer to q */
static int h_cut_page(int mr, int rows, int bad, int nbad, int cut, int q)
{
    static const uint8_t row[T4_ROW_OCTETS];
    static t4_enc_t e;
    static uint8_t o[T4_ENC_MAX];
    const uint8_t fif[3] = { 0, mr ? 0x86 : 0x06, 0x70 };
    int i, k, n = 0, eol = 0, zeros = 0;
    h_receiver(0, fif, 3);
    t4_enc_init(&e, mr ? T4_MR : T4_MH, 1728, 2, 0);
    for (i = 0; i < rows; i++) h_bits(o, t4_enc_row(&e, row, o, sizeof o), 0);
    h_bits(o, t4_enc_end(&e, o, sizeof o), 0);
    for (i = 0; i < H.nbits; i++) {
        if (!H.bits[i]) { zeros++; continue; }
        if (zeros >= 11 && eol++ >= bad && eol <= bad + nbad) for (k = 2; k < 12; k++) H.bits[i + k] = 1;
        zeros = 0;
        n = i + 1;
    }
    H.nbits = n - cut;
    (void)news();
    h_signal();
    return h_post(q, 0, 0, 0, 1);
}
static void test_page_end(void)
{
    int mr, cut, r;
    for (mr = 0; mr < 2; mr++) {
        int rtc = mr ? 78 : 72;
        for (cut = 0; cut <= rtc + 10; cut++) {
            r = h_cut_page(mr, 200, 0, 0, cut, F_EOP);
            CHECK(r == F_MCF && H.got_any == 1 && H.got_good == 1 && t30_pages(H.s) == 1, "%s, %d bits short: %02x", mr ? "MR" : "MH", cut, r);
            /* MR's last row is one bit, and with it the row is gone */
            CHECK(H.rows == 200 - (mr && cut > rtc) && H.bad == (!mr && cut > rtc), "%s, %d bits short: %ld rows, %ld bad", mr ? "MR" : "MH", cut, H.rows, H.bad);
            /* the tag bit after MR's sixth EOL is not waited for */
            CHECK(!strstr(news(), "<nortc") == (cut <= mr), "%s, %d bits short: told", mr ? "MR" : "MH", cut);
            h_cmd(F_DCN, NULL, 0); h_finish(3, T30_OK, "DCN after a page cut short");
        }
    }
    /* judged by its rows as any other */
    r = h_cut_page(0, 200, 50, 3, 40, F_MPS); CHECK(r == F_RTP && H.got_good == 1 && H.bad == 3, "3 bad rows: %02x, %ld", r, H.bad);
    r = h_cut_page(0, 200, 50, 11, 40, F_MPS); CHECK(r == F_RTN && !H.got_good && H.bad == 11, "11 bad rows: %02x, %ld", r, H.bad);
    r = h_cut_page(0, 0, 0, 0, 40, F_EOP); CHECK(r == F_RTN && !H.got_good, "no rows: %02x", r);
    /* the signal went in the middle of the page, and the command came when the page was over */
    for (cut = 0; cut < 2; cut++) {
        const uint8_t fif[3] = { 0, 0x06, 0x70 };
        h_receiver(0, fif, 3);
        h_rows(200, cut); h_signal(); h_run(6000); r = h_post(F_EOP, 0, 0, 0, 1);
        CHECK(r == (cut ? F_MCF : F_RTN) && H.got_good == cut, "a command 6 s late, end mark %d: %02x", cut, r);
    }
    /* a whole page after one that was cut */
    r = h_cut_page(0, 200, 0, 0, 40, F_MPS); CHECK(r == F_MCF && strstr(news(), "<nortc"), "cut, then MPS: %02x", r);
    h_rows(30, 1); h_signal(); r = h_post(F_EOP, 0, 0, 0, 1);
    CHECK(r == F_MCF && H.got_good == 2 && t30_pages(H.s) == 2 && !strstr(news(), "<nortc"), "the page after it: %02x, %d good", r, H.got_good);
    h_cmd(F_DCN, NULL, 0); h_finish(3, T30_OK, "DCN after both");
}

static void test_receiver(void)
{
    static const uint8_t ecm[4] = { 0, 0x06, 0xF0, 0x04 }, ecm64[4] = { 0, 0x06, 0xF0, 0x0C }, mmr[4] = { 0, 0x06, 0xF0, 0x44 };
    static const uint8_t plain[3] = { 0, 0x06, 0x70 };
    int i, n;

    /* out of order, twice, the last one short */
    h_receiver(1, ecm, 4);
    h_flags(20); h_fcd(2, 256); h_fcd(0, 256); h_fcd(3, 10); h_fcd(2, 256); h_fcd(1, 256); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 4) == F_MCF && h_exact(4, 256, 10) && H.got_good == 1, "out of order: %d octets", H.ndata);
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 4) == F_MCF && h_exact(4, 256, 10) && H.got_any == 1, "PPS again: %d octets", H.ndata);
    CHECK(h_post(F_RR, 0, 0, 0, 1) == F_MCF && H.got_any == 1, "RR: %02x", H.fcf);
    h_cmd(F_DCN, NULL, 0); h_finish(3, T30_OK, "DCN");

    /* a short frame in the middle is wrong; after a PPR a count of only the
     * frames sent again is no smaller block */
    h_receiver(1, ecm, 4);
    h_flags(20); h_fcd(0, 256); h_fcd(1, 50); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 4) == F_PPR, "PPR: %02x", H.fcf);
    CHECK(!h_wants(0) && h_wants(1) && h_wants(2) && h_wants(3) && h_wants(4) && h_wants(255), "PPR bits");     /* A.4.4 note 1 */
    h_flags(20); h_fcd(1, 256); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 1) == F_PPR && !h_wants(1) && h_wants(2) && h_wants(3) && !H.ndata, "PPR after a small count: %02x", H.fcf);
    h_flags(20); h_fcd(3, 256); h_fcd(2, 256); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 2) == F_MCF && h_exact(4, 256, 256), "whole: %d octets", H.ndata);

    /* frames of 64 octets: longer ones are none */
    h_receiver(1, ecm64, 4);
    h_flags(20); h_fcd(0, 64); h_fcd(1, 100); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 2) == F_PPR && !h_wants(0) && h_wants(1), "100 octets in 64: %02x", H.fcf);
    h_flags(20); h_fcd(1, 64); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 2) == F_MCF && h_exact(2, 64, 64), "64: %d octets", H.ndata);

    /* given up: never good, whatever comes after it. MMR stops at the hole */
    for (i = 0; i < 2; i++) {
        h_receiver(1, i ? mmr : ecm, 4);
        h_flags(20); h_fcd(0, 256); h_fcd(2, 256); h_rcp(); h_signal();
        CHECK(h_post(F_PPS, 0, 0, 0, 3) == F_PPR, "PPR: %02x", H.fcf);
        CHECK(h_post(F_EOR, 0, 0, 0, 1) == F_ERR && H.ndata == (i ? 256 : 512), "ERR: %02x, %d octets", H.fcf, H.ndata);
        CHECK(h_post(F_EOR, 0, 0, 0, 1) == F_ERR && H.ndata == (i ? 256 : 512), "ERR again: %02x, %d octets", H.fcf, H.ndata);
        h_flags(20); h_fcd(0, 256); h_rcp(); h_signal();
        CHECK(h_post(F_PPS, F_EOP, 0, 1, 1) == F_MCF && H.got_any == 1 && H.got_good == 0 && t30_pages(H.s) == 0,
              "after EOR: %02x, %d good", H.fcf, H.got_good);
        h_cmd(F_DCN, NULL, 0); h_finish(3, T30_PAGE_REJECTED, "DCN after EOR");
    }

    /* without ECM: two pieces, a page that never came */
    h_receiver(0, plain, 3);
    h_rows(30, 0); h_signal(); h_rows(30, 1); h_signal();
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN && H.got_any == 1 && !H.got_good, "two pieces: %02x", H.fcf);
    h_receiver(0, plain, 3);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN && !H.got_good, "no page: %02x", H.fcf);

    /* MPS again at once is answered as before; a DCS makes all new */
    h_receiver(0, plain, 3);
    h_rows(30, 1); h_signal();
    CHECK(h_post(F_MPS, 0, 0, 0, 1) == F_MCF && H.got_good == 1, "MPS: %02x", H.fcf);
    CHECK(h_post(F_MPS, 0, 0, 0, 1) == F_MCF && H.got_any == 1, "MPS again: %02x", H.fcf);
    h_run(5000);
    CHECK(h_post(F_MPS, 0, 0, 0, 1) == F_RTN, "MPS much later: %02x", H.fcf);
    h_receiver(0, plain, 3);
    h_rows(30, 1); h_signal();
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_MCF && H.got_good == 1, "EOP: %02x", H.fcf);
    h_cmd(F_DCS, plain, 3); memset(H.bits, 0, 14400); H.nbits = 14400; h_signal(); CHECK(h_until(F_CFR, 5), "CFR");
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN && H.got_good == 1, "EOP after a DCS: %02x", H.fcf);

    /* a post-message command that is damaged: CRP, twice, and only for one */
    h_receiver(0, plain, 3);
    h_rows(30, 1); h_signal();
    for (i = 0; i < 3; i++) {
        h_say(F_EOP | 0x80, NULL, 0); H.bits[38 * 8 + 20] ^= 1; H.fcf = 0;
        while (H.pos < H.nbits) h_tick();
        h_run(2500);
        CHECK(H.fcf == (i < 2 ? F_CRP : 0), "damaged EOP %d: %02x", i, H.fcf);
    }
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_MCF && H.got_good == 1, "EOP after CRP: %02x", H.fcf);
    h_say(F_DCS | 0x80, plain, 3); H.bits[38 * 8 + 20] ^= 1; H.fcf = 0;
    while (H.pos < H.nbits) h_tick();
    h_run(2500);
    CHECK(H.fcf == 0, "damaged DCS: %02x", H.fcf);

    /* CRP when nothing was answered to this DCS yet: no frame of FCF 0, and
     * not the answer to the page before */
    h_receiver(1, ecm, 4);
    h_flags(20); h_fcd(0, 256); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOM, 0, 0, 1) == F_MCF, "MCF: %02x", H.fcf);
    h_cmd(F_DCS, ecm, 4); H.fcf = 0; H.sends = 0; h_cmd(F_CRP, NULL, 0); h_run(2000);
    CHECK(H.sends == 0, "CRP after a DCS: %02x", H.fcf);

    /* a signal that is cut off in a frame, then one of flags alone: no
     * command was damaged, and nothing is kept from one to the other */
    h_receiver(0, plain, 3);
    h_rows(30, 1); h_signal();
    H.fcf = 0;
    H.nbits = H.pos = 0; h_flags(6); h_frame(F_EOP, plain, 3); H.nbits -= 20;
    while (H.pos < H.nbits) h_tick();
    h_run(100);
    H.nbits = H.pos = 0; h_flags(6);
    while (H.pos < H.nbits) h_tick();
    h_run(2000);
    CHECK(H.fcf == 0, "two signals without a frame: %02x", H.fcf);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_MCF && H.got_good == 1, "EOP after them: %02x", H.fcf);

    /* V.17: short training after CFR, long after CTC and CTR, then short
     * again (5, note 5) */
    {
        static const uint8_t v17[4] = { 0, 0x22, 0xF0, 0x04 }, ctc[2] = { 0, 0x2A };
        h_receiver(1, v17, 4);
        CHECK(H.mode == FP_V17_14400 && H.sh == 1, "after CFR: mode %d short %d", H.mode, H.sh);
        CHECK(h_post(F_PPS, F_EOP, 0, 0, 2) == F_PPR && H.sh == 1, "after PPR: %02x short %d", H.fcf, H.sh);
        h_cmd(F_CTC, ctc, 2); h_run(2500);
        CHECK(H.fcf == F_CTR && H.mode == FP_V17_12000 && H.sh == 0, "after CTC: %02x mode %d short %d", H.fcf, H.mode, H.sh);
        h_flags(20); h_fcd(0, 256); h_rcp(); h_signal();
        CHECK(h_post(F_PPS, F_EOP, 0, 0, 2) == F_PPR, "PPR");
        CHECK(H.mode == FP_V17_12000 && H.sh == 1, "after the page: mode %d short %d", H.mode, H.sh);
    }

    /* The program was told that a page is good, and stops the call a little
     * later: MCF goes out before DCN. Not so when it stops in page_end, where
     * it says that it cannot keep the page, nor when the page's end is still
     * to be judged */
    for (i = 0; i < 6; i++) {
        t30_end e;
        h_receiver(i & 1, i & 1 ? ecm : plain, i & 1 ? 4 : 3);
        if (i < 2) H.s->cfg.page_end = h_end_stop;
        if (i & 1) { h_flags(20); h_fcd(0, 256); h_rcp(); } else { if (i >= 4) { h_rows(30, 0); h_signal(); } h_rows(30, 1); }     /* the last in two pieces */
        h_signal();
        H.sends = 0; H.fcf = 0;
        if (i & 1) { static const uint8_t f[4] = { 0x4F, 0, 0, 0 }; h_cmd(F_PPS, f, 4); } else h_cmd(F_MPS, NULL, 0);
        if (i >= 2) { h_run(i < 4 ? 500 : 60); t30_stop(H.s); }
        n = 0;
        { long end = H.now + 8 * 4000; while (H.now < end && t30_ended(H.s) == T30_RUNNING) { h_tick(); if (H.fcf == F_MCF && H.over && H.over - H.t0 > 1150 * 8) n = 1; } }
        e = t30_ended(H.s);
        CHECK(e == T30_OUR_STOP && H.fcf == F_DCN && n == (i >= 2 && H.got_good == 1) && t30_pages(H.s) == n,
              "stop %d: ended %d, %d good, MCF %d, counted %d", i, e, H.got_good, n, t30_pages(H.s));
    }

    /* a stop in write: the program may have kept nothing after it, and the
     * page is not good (docs/fax.md) */
    h_receiver(1, ecm, 4);
    H.s->cfg.write = h_write_stop;
    h_flags(20); h_fcd(0, 256); h_rcp(); h_signal();
    h_post(F_PPS, F_EOP, 0, 0, 1);
    CHECK(H.fcf == F_DCN && H.got_any == 1 && !H.got_good && !t30_pages(H.s), "stop in write: %02x, %d good", H.fcf, H.got_good);

    /* DCS for ever: 30 minutes */
    h_receiver(0, plain, 3);
    for (n = 0; n < 4000 && t30_ended(H.s) == T30_RUNNING; n++) h_cmd(F_DCS, plain, 3);
    CHECK(t30_ended(H.s) == T30_LOST && H.now / 8000 > 1700 && H.now / 8000 < 1900, "DCS for ever: %d after %ld s", t30_ended(H.s), H.now / 8000);

    /* DCS for what we do not have */
    {
        static const uint8_t bad[][4] = { { 0, 0x06, 0xF1, 0x04 }, { 0, 0x06, 0xF0, 0x40 }, { 0, 0x06, 0xF3, 0x04 } };
        t30_cfg c = base_cfg(0);
        c.page_begin = NULL; c.write = h_write; c.page_end = h_end; c.ended = NULL; c.max_width = 1728;
        for (i = 0; i < 3; i++) {
            h_init(&c); CHECK(h_until(F_DIS, 10), "DIS");
            h_cmd(F_DCS, bad[i], 4); h_finish(10, T30_INCOMPATIBLE, "a DCS we cannot do");
        }
    }
}

/* ---- the program answers (t30_cfg.hold), and a call that V.8 began */
static const uint8_t hold_dcs[3] = { 0, 0x06, 0x70 };
static void h_tcf(int good)
{
    int i;
    memset(H.bits, 0, 14400); H.nbits = 14400;
    if (!good) for (i = 0; i < 14400; i += 4800) H.bits[i] = 1;
    h_signal();
}
/* what it has sent since the last time, with nothing else on the line; 0 nothing */
static int h_sent(int ms) { int f; h_run(ms); f = H.fcf; H.fcf = 0; return f; }
static void h_hold(void)
{
    t30_cfg c = base_cfg(0);
    c.page_begin = h_begin; c.write = h_write; c.page_end = h_end; c.ended = NULL; c.ecm = 0; c.hold = 1;
    h_init(&c);
    CHECK(h_until(F_DIS, 10), "hold: DIS");
}
/* through phase B, the CFR let go in advance; then a page of 100 rows, nbad of
 * them bad, and q */
static void h_hold_page(int nbad, int q)
{
    int i, k, eol = 0, zeros = 0;
    h_rows(100, 1);
    for (i = 0; i < H.nbits; i++) {
        if (!H.bits[i]) { zeros++; continue; }
        if (zeros >= 11 && eol++ >= 40 && eol <= 40 + nbad) for (k = 2; k < 12; k++) H.bits[i + k] = 1;
        zeros = 0;
    }
    h_signal();
    h_cmd(q, NULL, 0);
}
static void h_held_page(int nbad, int q)
{
    h_hold();
    CHECK(t30_answer(H.s, T30_OWN) == 0, "CFR in advance");
    h_cmd(F_DCS, hold_dcs, 3); h_tcf(1);
    CHECK(h_sent(2500) == F_CFR, "CFR in advance: sent");
    h_hold_page(nbad, q);
    CHECK(H.got_any == 1 && H.bad == nbad && t30_bad_run(H.s) == nbad, "page_end %d, %ld bad, run %ld", H.got_any, H.bad, t30_bad_run(H.s));
    CHECK(h_sent(2000) == 0, "the page waits");
}
static void test_hold(void)
{
    static const struct { int bad, q, verdict, sent, good, pages, why; } r[] = {
        { 0, F_EOP, T30_OWN, F_MCF, 1, 1, T30_OK }, { 0, F_EOP, T30_MCF, F_MCF, 1, 1, T30_OK },
        { 0, F_EOP, T30_RTN, F_RTN, 1, 0, T30_PAGE_REJECTED }, { 20, F_EOP, T30_OWN, F_RTN, 0, 0, T30_PAGE_REJECTED },
        { 20, F_EOP, T30_MCF, F_MCF, 0, 1, T30_OK }, { 0, F_MPS, T30_RTP, F_RTP, 1, 1, T30_FAR_DISCONNECT },
        { 3, F_MPS, T30_OWN, F_RTP, 1, 1, T30_FAR_DISCONNECT }, { 3, F_MPS, T30_MCF, F_MCF, 1, 1, T30_FAR_DISCONNECT },
        { 20, F_MPS, T30_RTP, F_RTP, 0, 1, T30_FAR_DISCONNECT } };
    unsigned i;
    int k;
    t30_cfg c;

    /* the first CFR: repeated DCS and TCF are heard and not answered */
    h_hold();
    for (k = 0; k < 3; k++) {
        h_cmd(F_DCS, hold_dcs, 3); h_tcf(1);
        CHECK(h_sent(k == 2 ? 30000 : 1000) == 0 && t30_ended(H.s) == T30_RUNNING, "CFR waits, %d", k);
    }
    CHECK(t30_answer(H.s, T30_MCF) < 0, "no page waits");
    CHECK(t30_answer(H.s, T30_OWN) == 0 && h_sent(2500) == F_CFR, "CFR let go");
    CHECK(t30_answer(H.s, T30_OWN) < 0, "let go already");
    /* let go while the DCS is on the line again: after the TCF that follows it */
    for (k = 0; k < 2; k++) {
        h_hold();
        h_cmd(F_DCS, hold_dcs, 3); h_tcf(1); h_run(1000);
        h_say(F_DCS | 0x80, hold_dcs, 3); while (H.pos < H.nbits / 2) h_tick();
        CHECK(t30_answer(H.s, T30_OWN) == 0, "CFR during DCS"); (void)news();
        while (H.pos < H.nbits) h_tick();
        h_tcf(k);
        TOLD(k ? "<C1 <again41 <tcf:1500" : "<C1 <again41 <tcf:499", "during DCS and TCF");
        CHECK(h_sent(2500) == (k ? F_CFR : F_FTT), "after TCF, good %d", k);
    }
    /* a bad training is not held, and does not use the release up */
    h_hold();
    h_cmd(F_DCS, hold_dcs, 3); h_tcf(0); CHECK(h_sent(2500) == F_FTT, "FTT");
    h_cmd(F_DCS, hold_dcs, 3); h_tcf(1); CHECK(h_sent(2500) == 0, "CFR waits after FTT");
    CHECK(t30_answer(H.s, T30_OWN) == 0 && h_sent(2500) == F_CFR, "CFR after FTT");
    h_cmd(F_DCS, hold_dcs, 3); h_tcf(1); CHECK(h_sent(2500) == F_CFR, "a later CFR is not held");

    /* each verdict on pages good and bad; the page's command comes twice more */
    for (i = 0; i < sizeof r / sizeof r[0]; i++) {
        h_held_page(r[i].bad, r[i].q);
        h_cmd(r[i].q, NULL, 0); CHECK(h_sent(1500) == 0, "%u: again, not answered", i);
        h_cmd(r[i].q, NULL, 0); CHECK(h_sent(100) == 0, "%u: and again", i);
        CHECK(H.got_any == 1 && H.got_good == r[i].good && t30_pages(H.s) == 0, "%u: page_end %d, good %d, pages %d", i, H.got_any, H.got_good, t30_pages(H.s));
        CHECK(t30_answer(H.s, T30_RTP + 1) < 0 && t30_answer(H.s, -1) < 0, "%u: no verdict", i);
        CHECK(t30_answer(H.s, r[i].verdict) == 0, "%u: let go", i);
        CHECK(t30_answer(H.s, r[i].verdict) < 0, "%u: only once", i);
        CHECK(h_sent(2500) == r[i].sent, "%u: answered", i);
        /* the answer was lost: said again, not asked for again */
        h_cmd(r[i].q, NULL, 0);
        CHECK(h_sent(2500) == r[i].sent && H.got_any == 1, "%u: answered again", i);
        CHECK(t30_pages(H.s) == r[i].pages, "%u: pages %d", i, t30_pages(H.s));
        h_cmd(F_DCN, NULL, 0); h_finish(3, r[i].why, "hold: DCN");
    }

    /* let go while the command is on the line again: once it is over; that
     * answer lost too, the command after it is still the same one */
    h_held_page(0, F_MPS);
    h_say(F_MPS | 0x80, NULL, 0); while (H.pos < H.nbits / 2) h_tick();
    CHECK(t30_answer(H.s, T30_OWN) == 0, "during MPS");
    while (H.pos < H.nbits) { h_tick(); CHECK(H.what != T30_LINE_SEND, "over the MPS"); }
    CHECK(h_sent(2500) == F_MCF, "after MPS");
    h_run(1000); h_cmd(F_MPS, NULL, 0);
    CHECK(h_sent(2500) == F_MCF && H.got_any == 1, "MPS after a lost MCF");

    /* refused at the end, sent once more: the training is answered, the page
     * is the same one, and waits like the first */
    h_held_page(0, F_EOP);
    CHECK(t30_answer(H.s, T30_RTN) == 0 && h_sent(2500) == F_RTN, "RTN");
    h_cmd(F_DCS, hold_dcs, 3); h_tcf(1); CHECK(h_sent(2500) == F_CFR, "CFR after RTN");
    h_hold_page(0, F_EOP);
    CHECK(H.begun == 2 && H.again[1] == T30_AGAIN && h_sent(1500) == 0, "the page again: %d", H.again[1]);
    CHECK(t30_answer(H.s, T30_OWN) == 0 && h_sent(2500) == F_MCF && t30_pages(H.s) == 1, "the page again, taken");
    h_cmd(F_DCN, NULL, 0); h_finish(3, T30_OK, "hold: DCN after the page came again");

    /* nothing more is heard for a while */
    h_held_page(0, F_EOP);
    CHECK(h_sent(60000) == 0 && t30_ended(H.s) == T30_RUNNING, "a minute");
    CHECK(t30_answer(H.s, T30_OWN) == 0 && h_sent(2500) == F_MCF, "after a minute");
    /* the far end hangs up, or goes on with a DCS */
    h_held_page(0, F_EOP);
    h_cmd(F_DCN, NULL, 0); h_finish(3, T30_FAR_DISCONNECT, "DCN while held");
    CHECK(t30_answer(H.s, T30_OWN) < 0 && t30_pages(H.s) == 0, "after the end");
    h_held_page(0, F_MPS);
    h_cmd(F_DCS, hold_dcs, 3); CHECK(t30_answer(H.s, T30_OWN) < 0, "a DCS while held");
    h_tcf(1); CHECK(h_sent(2500) == F_CFR, "CFR to it");
    /* we end the call */
    h_held_page(0, F_EOP);
    t30_stop(H.s); CHECK(t30_answer(H.s, T30_OWN) < 0, "stopped");
    h_finish(10, T30_OUR_STOP, "stop while held"); CHECK(H.fcf == F_DCN && t30_pages(H.s) == 0, "DCN of ours");
    /* EOP without a page: nobody was told of one, and nobody is asked */
    h_hold(); t30_answer(H.s, T30_OWN); h_cmd(F_DCS, hold_dcs, 3); h_tcf(1); h_run(2500); H.fcf = 0;
    h_cmd(F_EOP, NULL, 0); CHECK(h_sent(2500) == F_RTN && !H.got_any, "no page");

    /* not asked for; and what cannot be had */
    h_receiver(0, hold_dcs, 3); CHECK(t30_answer(H.s, T30_OWN) < 0, "without hold");
    c = base_cfg(0); c.hold = 1; { t30_pump p = { NULL, h_line, NULL }; CHECK(t30_init(H.s, &c, &p) < 0, "hold with ECM"); }
    c = h_sender(1); c.hold = 1; { t30_pump p = { NULL, h_line, NULL }; CHECK(t30_init(H.s, &c, &p) < 0, "hold with ECM, sending"); }
    c = h_sender(1); c.after_v8 = 1; { t30_pump p = { NULL, h_line, NULL }; CHECK(t30_init(H.s, &c, &p) < 0, "after V.8, sending"); }

    /* after V.8: DIS at the sample asked for, no tone, and T1 as ever */
    for (k = 1; k <= 8000; k = k * 20 + 1) {
        c = base_cfg(0); c.ended = NULL; c.after_v8 = k;
        h_init(&c); (void)news();
        while (H.what != T30_LINE_SEND && H.now < 16000) h_tick();
        CHECK(H.now == k + 1, "DIS after %ld samples, not %d", H.now - 1, k);
        CHECK(h_until(F_DIS, 10), "after V.8: DIS"); TOLD(">02 >01", "after V.8");
    }
    h_finish(60, T30_NOT_FAX, "after V.8: nobody there");
    CHECK(H.now > 8000L * 30 && H.now < 8000L * 45, "T1: %ld s", H.now / 8000);
}

/* ---- the sender waits for the program: hold when calling */
static struct { t30_page page, want; int asked, wanted, left, more; } hs;
static int hs_next(void *u, t30_page *p, const t30_page *w)
{
    (void)u; raw_pos = 0;
    if (w) { hs.wanted++; hs.want = *p = *w; return 1; }
    if (!hs.left) return 0;
    hs.left--; hs.asked++; *p = hs.page;
    return 1;
}
static int hs_peek(void *u, t30_page *p) { (void)u; *p = hs.page; if (hs.more == F_EOM) p->width = -1; return hs.more != F_EOP; }
static void h_send_held(const uint8_t *dis, int coding, int max_rate)
{
    t30_cfg c = h_sender(1);
    memset(&hs, 0, sizeof hs);
    hs.page.width = 1728; hs.page.xres = 8031; hs.page.yres = 7700; hs.page.coding = coding; hs.page.max_rate = max_rate;
    hs.left = 9; hs.more = F_MPS;
    c.next_page = hs_next; c.peek_page = hs_peek; c.rewind = NULL; c.ecm = 0; c.hold = 1;
    h_init(&c);
    while (H.now < 8000 * 5) h_tick();
    H.fcf = 0;
    h_cmd(F_DIS, dis, 3);
}
static int h_dcs(void) { long e = H.now + 3000 * 8L; while (H.now < e && H.fcf != F_DCS) h_tick(); return H.fcf == F_DCS; }
#define GO(name) CHECK(t30_answer(H.s, T30_OWN) == 0, "%s: let go", name)
/* the training answered, the page out, its command and the answer to it */
static void h_page_out(int trained, int q, int answer)
{
    if (trained) { CHECK(h_until(-1, 20), "TCF"); h_cmd(F_CFR, NULL, 0); }
    CHECK(h_until(q, 60), "a page and %02x", q);
    h_cmd(answer, NULL, 0);
}
static void test_hold_sending(void)
{
    static const uint8_t mr[3] = { 0x00, 0xEE, 0x70 }, std[3] = { 0x00, 0x2E, 0x70 }, none[3] = { 0, 0, 0 };
    int i;

    /* the first DCS waits, for the newest DIS; the pages after it */
    h_send_held(mr, T4_MR, 0);
    CHECK(h_sent(8000) == 0 && !hs.asked, "the DCS waits");
    h_cmd(F_DIS, std, 3); CHECK(h_sent(60000) == 0 && t30_ended(H.s) == T30_RUNNING, "and after a second DIS, a minute");
    h_cmd(F_DIS, mr, 3); CHECK(h_sent(1000) == 0, "and a third");
    CHECK(t30_answer(H.s, T30_MCF) < 0, "nothing of ours to judge");
    GO("DCS"); CHECK(t30_answer(H.s, T30_OWN) < 0, "only once");
    CHECK(h_dcs() && hs.asked == 1, "DCS, asked %d", hs.asked);
    CHECK((H.last[4] & 0xC0) == 0xC0 && !hs.wanted && t30_bitrate(H.s) == 14400, "MR and fine stay: %02x", H.last[4]);
    CHECK(t30_answer(H.s, T30_OWN) < 0, "nothing waits in the training");
    h_page_out(1, F_MPS, F_MCF);
    CHECK(h_sent(5000) == 0 && hs.asked == 1 && t30_pages(H.s) == 1, "the page after MCF waits: %d, %d", hs.asked, t30_pages(H.s));
    GO("after MCF"); CHECK(h_sent(400) == -1 && hs.asked == 2, "the page, and no DCS");
    h_page_out(0, F_MPS, F_RTP);
    CHECK(h_sent(5000) == 0 && t30_pages(H.s) == 2, "RTP waits");
    GO("after RTP"); CHECK(h_dcs(), "DCS after RTP");
    hs.more = F_EOP;
    h_page_out(1, F_EOP, F_MCF); h_finish(10, T30_OK, "after the last MCF nothing waits"); CHECK(t30_pages(H.s) == 3, "pages %d", t30_pages(H.s));
    CHECK(t30_answer(H.s, T30_OWN) < 0, "after the end");

    /* refused pages: what comes next is the program's matter, as often as it likes */
    h_send_held(mr, T4_MH, 0); GO("RTN"); hs.more = F_EOP;
    for (i = 0; i < 5; i++) {
        h_page_out(1, F_EOP, i & 1 ? F_PIN : F_RTN);
        CHECK(h_sent(5000) == 0 && t30_ended(H.s) == T30_RUNNING && t30_pages(H.s) == 0, "RTN waits, %d", i);
        GO("after RTN");
    }
    h_page_out(1, F_EOP, F_RTN);
    CHECK(t30_bitrate(H.s) == 2400 && hs.asked == 6, "slower each time: %d, asked %d", t30_bitrate(H.s), hs.asked);
    t30_stop(H.s); h_finish(10, T30_OUR_STOP, "a stop while the page waits"); CHECK(H.fcf == F_DCN, "DCN");

    /* another document: DIS first or the program first */
    for (i = 0; i < 3; i++) {
        h_send_held(mr, T4_MR, 0); GO("EOM"); hs.more = F_EOM;
        h_page_out(1, F_EOM, F_MCF);
        if (i == 0) h_run(1500);
        hs.page.yres = 3850;
        if (i == 0) { GO("before DIS"); CHECK(h_sent(1500) == 0, "DIS is waited for"); }
        if (i == 2) {
            h_say(F_DIS, mr, 3); while (H.pos < H.nbits / 2) h_tick();
            GO("in DIS"); while (H.pos < H.nbits) { h_tick(); CHECK(H.what != T30_LINE_SEND, "over the DIS"); }
        } else h_cmd(F_DIS, mr, 3);
        if (i == 1) { CHECK(h_sent(4000) == 0, "the DCS waits after EOM"); GO("after DIS"); }
        CHECK(h_dcs() && (H.last[4] & 0xC0) == 0x80 && hs.asked == 2, "%d: the new page's DCS: %02x", i, H.last[4]);
    }
    /* no DIS comes: on after T3 all the same */
    h_send_held(mr, T4_MR, 0); GO("EOM"); hs.more = F_EOM; h_page_out(1, F_EOM, F_MCF); GO("no DIS"); CHECK(h_sent(12000) == F_DCS, "DCS without DIS");

    /* the far end goes, or cannot receive any more */
    h_send_held(mr, T4_MR, 0); h_cmd(F_DCN, NULL, 0); h_finish(3, T30_FAR_DISCONNECT, "DCN before the DCS");
    CHECK(t30_answer(H.s, T30_OWN) < 0, "after DCN");
    h_send_held(mr, T4_MR, 0); GO("DCN"); h_page_out(1, F_MPS, F_MCF); h_cmd(F_DCN, NULL, 0); h_finish(3, T30_FAR_DISCONNECT, "DCN between pages"); CHECK(t30_pages(H.s) == 1, "the page stays confirmed");
    h_send_held(none, T4_MR, 0); h_finish(10, T30_INCOMPATIBLE, "cannot receive");
    /* the program has no page after all */
    h_send_held(mr, T4_MR, 0); hs.left = 0; GO("no page"); h_finish(10, T30_OK, "no page"); CHECK(H.fcf == F_DCN, "DCN");

    /* what the far end cannot take is asked for in another form */
    h_send_held(std, T4_MR, 0); GO("less"); CHECK(h_dcs() && hs.wanted == 1 && hs.want.coding == T4_MH && hs.want.yres == 3850 && !(H.last[4] & 0xC0), "MH, standard: %02x", H.last[4]);

    /* a page's highest rate; a later one does not raise it again */
    h_send_held(mr, T4_MR, 9600); GO("9600"); CHECK(h_dcs() && t30_bitrate(H.s) == 9600, "%d bit/s", t30_bitrate(H.s));
    h_page_out(1, F_MPS, F_MCF); hs.page.max_rate = 4800; GO("4800");
    CHECK(h_dcs() && t30_bitrate(H.s) == 4800, "a new training for %d bit/s", t30_bitrate(H.s));
    h_page_out(1, F_MPS, F_MCF); hs.page.max_rate = 14400; GO("14400"); CHECK(h_sent(400) == -1 && t30_bitrate(H.s) == 4800, "still %d bit/s", t30_bitrate(H.s));
    h_send_held(mr, T4_MR, 1000); GO("1000"); CHECK(h_dcs() && t30_bitrate(H.s) == 2400, "the slowest: %d bit/s", t30_bitrate(H.s));
}

/* ---- what the receiver tells of a call */
static void test_told(void)
{
    static const uint8_t plain[3] = { 0, 0x06, 0x70 }, ecm[4] = { 0, 0x06, 0xF0, 0x04 }, slow[3] = { 0, 0x0E, 0x70 };
    static const uint8_t ctc[2] = { 0, 0x0E }, nss[3] = { 0xAD, 0x00, 0xFF };
    long bad;
    int i;

    /* a page without ECM and a page after it, each command heard twice */
    news();
    h_receiver(0, plain, 3);
    TOLD(">tone:2100 >02 >01 <C1 <tcf:1500 >21", "the start");
    h_rows(30, 1); h_signal();
    h_post(F_MPS, 0, 0, 0, 1);
    TOLD("<page:1 <page:0 <F2 >31", "a page");
    CHECK(h_post(F_MPS, 0, 0, 0, 1) == F_MCF, "MPS again"); TOLD("<F2 <again72 >31", "MPS again");
    h_run(6500); TOLD("<late", "nothing after MCF");
    h_rows(30, 0); h_signal(); h_post(F_EOP, 0, 0, 0, 1); TOLD("<page:1 <page:0 <F4 <nortc >31", "a page without RTC");
    h_cmd(F_DCS, plain, 3); h_cmd(F_DCS, plain, 3); TOLD("<C1 <C1 <again41", "DCS again");
    h_cmd(F_DCN, NULL, 0); h_finish(3, T30_FAR_DISCONNECT, "DCN"); TOLD("<DF", "DCN");

    /* a training that is damaged, one that never comes, a slower one */
    h_receiver(0, plain, 3); news();
    h_cmd(F_DCS, plain, 3); memset(H.bits, 0, 14400);
    for (i = 0; i < 14400; i += 4800) H.bits[i] = 1;
    H.nbits = 14400; h_signal(); h_until(F_FTT, 5); TOLD("<C1 <again41 <tcf:499 >22", "a damaged TCF");
    h_cmd(F_DCS, plain, 3); h_until(F_FTT, 8); TOLD("<C1 <tcf:0 >22", "no TCF");
    h_cmd(F_DCS, slow, 3); memset(H.bits, 0, 14400); H.nbits = 10800; h_signal(); h_until(F_CFR, 5);
    TOLD("<C1 <tcf:1500 >21", "slower"); CHECK(t30_bitrate(H.s) == 7200, "%d bit/s", t30_bitrate(H.s));

    /* a page's rows while it comes; a signal that is not trained on */
    h_rows(30, 0); H.nbits -= 40; i = H.nbits; H.nbits = 0;
    t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_TRAIN); h_run(250); t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_DATA);
    CHECK(t30_rows(H.s, &bad) == 0 && !bad, "no rows yet");
    H.nbits = i; H.page = 1; while (H.pos < i - 80) h_tick();
    CHECK(t30_rows(H.s, &bad) > 10 && !bad, "rows %ld, %ld bad", t30_rows(H.s, &bad), bad);
    while (H.pos < H.nbits) h_tick();
    h_run(75);
    t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_TRAIN); h_run(100); t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_FAILED); h_run(100);
    TOLD("<page:1 <page:0 <page:-1", "a second piece, not trained on");

    /* with ECM: frames missing, asked for, the rate changed, given up */
    h_receiver(1, ecm, 4); news();
    h_flags(20); h_fcd(0, 256); h_fcd(3, 256); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 4) == F_PPR, "PPR"); TOLD("<page:1 <page:0 <FD >3D:2", "two frames missing");
    CHECK(t30_rows(H.s, &bad) == 0, "rows with ECM");
    h_cmd(F_CTC, ctc, 2); h_run(2500); TOLD("<C8 >23", "CTC");
    h_flags(20); h_fcd(1, 256); h_rcp(); h_signal();
    CHECK(h_post(F_PPS, F_EOP, 0, 0, 4) == F_PPR, "PPR"); TOLD("<page:1 <page:0 <FD >3D:1", "one missing");
    h_post(F_EOR, F_EOP, 0, 0, 1); TOLD("<F3 >38", "EOR");
    h_post(F_EOR, F_EOP, 0, 0, 1); TOLD("<F3 <again73 >38", "EOR again");

    /* a damaged frame; one of a maker's own, whatever it holds */
    h_receiver(0, plain, 3); h_rows(30, 1); h_signal(); news();
    h_say(F_EOP | 0x80, NULL, 0); H.bits[38 * 8 + 20] ^= 1;
    while (H.pos < H.nbits) h_tick();
    h_run(2500); TOLD("<bad >58", "a damaged EOP");
    h_cmd(0x44, nss, 3); TOLD("<C4", "NSS");
}

/* Table 2, read for a display */
static void test_caps(void)
{
    t30_caps d;
    uint8_t f[T30_FIF_MAX];
    t30_cfg c = base_cfg(0);
    t30_page p;
    int i, n;
    c.max_width = 1728; c.resolutions = T30_RES_STD | T30_RES_FINE | T30_RES_SFINE; c.min_scan_ms = 10;
    n = t30_put_dis(f, &c); t30_get_caps(&d, f, n, 0);
    CHECK(d.modes == T30_MODES && d.ecm == 1 && d.frame == 256 && d.codings == 7 && d.resolutions == 7, "our DIS: modes %x ecm %d %d codings %x res %x",
          d.modes, d.ecm, d.frame, d.codings, d.resolutions);
    CHECK(d.width == 1728 && d.length_mm == 0 && d.scan_ms == 10, "our DIS: %d %d %d", d.width, d.length_mm, d.scan_ms);
    c.ecm = 0; c.codings = 1; c.modes = 1u << FP_V27_2400 | 1u << FP_V27_4800; c.resolutions = T30_RES_STD; c.max_width = 2432;
    n = t30_put_dis(f, &c); t30_get_caps(&d, f, n, 0);
    CHECK(d.modes == c.modes && !d.ecm && !d.frame && d.codings == 1 && d.resolutions == 1 && d.width == 2432, "a plain DIS: %x %d %x %x %d",
          d.modes, d.ecm, d.codings, d.resolutions, d.width);
    /* each DCS that we can write reads back as its page */
    c = base_cfg(0); n = t30_put_dis(f, &c);
    for (i = 0; i < 6; i++) {
        static const int y[] = { 3850, 7700, 15400, 11811, 15400, 7700 }, x[] = { 8031, 8031, 8031, 11811, 16063, 8031 };
        static const int w[] = { 1728, 2048, 2432, 2592, 3456, 1728 }, m[] = { FP_V27_2400, FP_V27_4800, FP_V29_7200, FP_V29_9600, FP_V17_12000, FP_V17_14400 };
        uint8_t g[T30_FIF_MAX];
        int k, ec = i > 2;
        memset(&p, 0, sizeof p);
        p.width = w[i]; p.xres = x[i]; p.yres = y[i]; p.coding = (t4_coding)(i % 3 > 1 && !ec ? 0 : i % 3); p.length_mm = i & 1 ? 364 : 297;
        k = t30_put_dcs(g, &p, m[i], ec, i == 4, f, n);
        t30_get_caps(&d, g, k, 1);
        CHECK(d.modes == 1u << m[i] && d.ecm == ec && d.frame == (ec ? i == 4 ? 64 : 256 : 0) && d.codings == 1u << p.coding, "DCS %d: %x %d %d %x", i, d.modes, d.ecm, d.frame, d.codings);
        CHECK(d.width == w[i] && d.resolutions == 1u << (i == 5 ? 1 : i) && d.length_mm == (i & 1 ? 0 : 297), "DCS %d: %d %x %d", i, d.width, d.resolutions, d.length_mm);
        CHECK(d.scan_ms == t30_dcs_scan(g, k), "DCS %d: scan %d", i, d.scan_ms);
    }
    /* any octets, any length */
    for (i = 0; i < 20000; i++) {
        for (n = 0; n < T30_FIF_MAX; n++) f[n] = (uint8_t)(rnd() | (rn(2) ? 0x80 : 0));
        t30_get_caps(&d, f, 3 + (int)rn(T30_FIF_MAX - 2), i & 1);
        if (d.width >= 864 && d.width <= 4864 && d.codings && d.resolutions && (!(i & 1) || !(d.codings & (d.codings - 1u)))) continue;
        CHECK(0, "any octets: %d %x %x", d.width, d.codings, d.resolutions);
    }
}

/* ------------------------------------------------------------ anything at all */

static void test_fuzz(int calls)
{
    double worst = 0;
    static const int fcfs[] = { F_DIS, F_CSI, F_NSF, F_DCS, F_TSI, F_CTC, F_CFR, F_FTT, F_CTR, F_EOM, F_MPS, F_EOP, F_EOS,
        F_PEOM, F_PMPS, F_PEOP, F_PPS, F_EOR, F_RR, F_MCF, F_RTN, F_RTP, F_PIN, F_PIP, F_RNR, F_ERR, F_PPR, F_DCN, F_CRP };
    int n, i, ends[16] = { 0 };
    for (n = 0; n < calls; n++) {
        t30_cfg c;
        int sending = n & 1, style = (int)rn(6);
        long limit = 8000L * 3600;
        if (sending) { c = h_sender(1 + (int)rn(4)); raw_n = 1 + (int)rn(3000); }
        else { c = base_cfg(0); c.page_begin = NULL; c.write = NULL; c.page_end = h_end; c.ended = NULL; }
        c.ecm = (int)rn(2);
        if (rn(3) == 0) c.modes = 1u << (2 + rn(8));
        h_init(&c);
        while (H.now < limit && t30_ended(H.s) == T30_RUNNING) {
            h_tick();
            if (!(H.now & 1023) && rn(100) == 0) t30_rx_missed(H.s);
            if (H.what != T30_LINE_LISTEN || H.pos < H.nbits) continue;
            if (H.idle > 0) { H.idle--; continue; }
            H.idle = (int)rn(rn(4) ? 4000 : 40000);
            H.nbits = H.pos = 0; H.page = 0;
            if (style && !sending && H.mode != FP_NONE && rn(3)) {
                /* a page signal, perhaps with good frames in it */
                t30_rx_state(H.s, (fp_mode)H.mode, FP_RX_TRAIN);
                if (rn(5)) t30_rx_state(H.s, (fp_mode)H.mode, rn(9) ? FP_RX_DATA : FP_RX_FAILED);
                h_flags(3);
                if (style == 1) while (H.nbits < 16000) H.bits[H.nbits++] = 0;
                else for (i = (int)rn(12); i >= 0; i--) {
                    uint8_t o[300];
                    int k, len = 1 + (int)rn(262);
                    o[0] = 0xFF; o[1] = W_CTL; o[2] = rn(5) ? W_FCD : W_RCP; o[3] = (uint8_t)rn(12);
                    for (k = 4; k < 262; k++) o[k] = (uint8_t)rnd();
                    if (rn(3)) len = 260;
                    k = ~v42_fcs16(V42_FCS16_INIT, o, (size_t)len) & 0xFFFF;
                    o[len] = (uint8_t)k; o[len+1] = (uint8_t)(k >> 8);
                    h_bits(o, len + 2, 1); h_flags(1);
                }
                if (rn(3) == 0) for (i = 0; i < 3000; i++) H.bits[H.nbits++] = rnd() >> 9 & 1;
                H.page = 1;
                continue;
            }
            if (rn(6) == 0) t30_rx_missed(H.s);
            if (style == 5 || rn(12) == 0) {            /* noise, flags without end */
                if (rn(2)) h_flags((int)rn(400));
                else for (i = (int)rn(3000); i > 0; i--) H.bits[H.nbits++] = rnd() >> 9 & 1;
                continue;
            }
            h_flags(3 + (int)rn(38));
            for (i = rn(4) ? 1 : (int)rn(5); i > 0; i--) {
                uint8_t f[270];
                int k, len, fcf = fcfs[rn(sizeof fcfs / sizeof *fcfs)];
                for (k = 0; k < 270; k++) f[k] = rn(3) ? (uint8_t)rnd() : 0;
                len = rn(3) ? 32 : (int)rn(260);
                /* mostly what fits, so that it gets far */
                if (rn(4)) {
                    if (sending) {
                        if (H.s->wait == 0 || H.s->wait == 1) fcf = F_DIS;
                        else if (H.fcf == -1) fcf = rn(5) ? F_CFR : F_FTT;
                        else if (H.s->cmd == F_PPS) fcf = rn(3) ? F_PPR : rn(3) ? F_MCF : F_RNR;
                        else if (H.s->cmd == F_CTC) fcf = F_CTR;
                        else if (H.s->cmd == F_EOR) fcf = F_ERR;
                        else fcf = rn(3) ? F_MCF : rn(2) ? F_RTN : F_RTP;
                    } else fcf = !H.s->have_dcs ? F_DCS : H.s->ecm ? (rn(4) ? F_PPS : rn(2) ? F_EOR : F_CTC) : rn(3) ? F_MPS : F_EOM;
                }
                if (fcf == F_DIS) { f[1] |= 0x02; if (rn(4)) f[1] = 0x2E; }
                if (fcf == F_DCS && rn(4)) { memset(f, 0, 16); f[1] = (uint8_t)(0x02 | rn(12) << 2); f[2] = 0x70; if (c.ecm && rn(2)) { f[2] = 0xF0; f[3] = 4; } }
                if (fcf == F_PPS && rn(4)) { f[0] = rn(2) ? 0 : t30_rev8(0xF2); f[1] = (uint8_t)rn(3); f[2] = (uint8_t)rn(3); f[3] = (uint8_t)rn(12); }
                h_frame(fcf | (rn(2) ? 0x80 : 0), f, len);
            }
        }
        CHECK(t30_ended(H.s) != T30_RUNNING, "call %d (style %d, sending %d) did not end: st %d wait %d", n, style, sending, H.s->st, H.s->wait);
        if ((double)H.now / 8000 > worst) worst = (double)H.now / 8000;
        if (!sending) CHECK(H.got_good <= t30_pages(H.s), "%d good pages, %d counted", H.got_good, t30_pages(H.s));
        ends[t30_ended(H.s)]++;
    }
    printf("  %d calls with anything: the longest %.0f s; ends", calls, worst);
    for (i = 0; i < 13; i++) printf(" %d", ends[i]);
    printf("\n");
}

/* ------------------------------------------------------------ Annex F */

static void v34_new(void)
{
    call_new();
    CA.v34 = CB.v34 = 1;
    C.a.fax34 = C.b.fax34 = 1;
}
/* what holds for every call over V.34 */
static void v34_well(const char *name)
{
    all_well(name, 0);
    CHECK(C.a.cc_up_n && C.b.cc_up_n, "%s: no control channel", name);
    CHECK(!C.a.modes_used && !C.a.ntcf, "%s: page modulations %x", name, C.a.modes_used);
    CHECK(!C.a.sent[F_CTC] && !C.b.sent[F_CTR] && !C.b.sent[F_FTT], "%s: CTC, CTR or FTT", name);
    CHECK(t30_ecm(C.a.s) && t30_ecm(C.b.s), "%s: no ECM", name);
}

static void test_v34(void)
{
    static const int delays[] = { 5, 60, 300, 700 };
    char name[80];
    double t;
    int c, d, i;
    /* the plain call: what is sent, and the DCS's bits (Table 2 note 33) */
    v34_new(); std_page();
    t = call_run(60);
    v34_well("V.34, one page");
    CHECK(t30_bitrate(C.a.s) == 33600 && t30_bitrate(C.b.s) == 33600, "rate %d", t30_bitrate(C.a.s));
    CHECK(C.b.sent[F_DIS] == 1 && C.a.sent[F_DCS] == 1 && C.b.sent[F_CFR] == 1 && C.a.sent[F_PPS] == 1 &&
          C.b.sent[F_MCF] == 1 && C.a.sent[F_DCN] == 1 && C.a.blocks == 1, "one page takes DIS, DCS, CFR, PPS, MCF, DCN once");
    CHECK(!strcmp(t30_far_id(C.a.s), CB.id) && !strcmp(t30_far_id(C.b.s), CA.id), "ids");
    CHECK(t30_bit(C.a.s->fdis, C.a.s->fdis_n, 6) == 1, "DIS bit 6");
    CHECK((C.a.s->dcs[1] & 0x3C) == 0 && !t30_bit(C.a.s->dcs, C.a.s->dcs_n, 6) && t30_bit(C.a.s->dcs, C.a.s->dcs_n, 27), "DCS bits 6, 11-14, 27");
    CHECK(t < 20, "%.1f s", t);
    /* codings, delays, frames of 64 octets, pages of several blocks, EOM */
    for (c = T4_MH; c <= T4_MMR; c++) for (d = 0; d < 4; d++) for (i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "V.34 coding %d delay %d small %d", c, delays[d], i);
        v34_new();
        C.delay[0] = delays[d]; C.delay[1] = delays[3 - d];
        if (i) CB.ecm = 2;
        add_page(1728, 8031, 3850, (t4_coding)c, 300, 60);
        add_page(1728, 8031, 3850, (t4_coding)c, 10, 20);
        add_page(1728, 8031, 7700, (t4_coding)c, 20, 20);       /* EOM: another DCS */
        call_run(300);
        v34_well(name);
        CHECK(C.a.sent[F_DCS] == 2 && C.b.sent[F_CFR] == 2 && C.b.sent[F_DIS] >= 2, "%s: DCS %d", name, C.a.sent[F_DCS]);
        if (c == T4_MH) CHECK(C.a.blocks > 3, "%s: %d blocks", name, C.a.blocks);
    }
    /* a page of nothing, one of exactly a block, one octet more */
    for (i = 0; i < 3; i++) {
        v34_new();
        add_page(1728, 7874, 7874, T30_JBIG, i == 0 ? 0 : i == 1 ? 1638 : 1639, 0);
        CA.codings |= 1u << T30_JBIG; CB.codings |= 1u << T30_JBIG;
        call_run(200);
        v34_well("V.34, block bounds");
    }
}

/* one side with V.34, one without; V.8 only; V.8 that comes after DIS */
static void test_v34_mixed(void)
{
    char name[80];
    int k, ecm;
    /* bit 0, 1: the side's session tries V.8; 2, 3: its pump has V.34 fax */
    for (k = 0; k < 16; k++) for (ecm = 0; ecm < 2; ecm++) {
        int both = k == 15;
        if (!ecm && both) continue;
        snprintf(name, sizeof name, "V.34 of the sides %x, ecm %d", k, ecm);
        call_new();
        CA.v34 = k & 1; CB.v34 = k >> 1 & 1;
        C.a.fax34 = k >> 2 & 1; C.b.fax34 = k >> 3 & 1;
        if (!ecm) { if (!CB.v34) CB.ecm = 0; else if (!CA.v34) CA.ecm = 0; else continue; }
        std_page(); std_page();
        call_run(200);
        all_well(name, 0);
        CHECK((C.a.cc_up_n > 0) == both, "%s: V.34 %d", name, C.a.cc_up_n);
        if (!both) CHECK(C.a.ntcf == 1 && t30_bitrate(C.a.s) == 14400, "%s: %d TCF, %d bit/s", name, C.a.ntcf, t30_bitrate(C.a.s));
        CHECK(t30_bit(C.a.s->fdis, C.a.s->fdis_n, 6) == CB.v34, "%s: bit 6", name);
        /* no CI: its V.8 was heard, or its DIS has none */
        CHECK(C.a.s->v8n == CA.v34, "%s: %d times V.8", name, C.a.s->v8n);
    }
    /* 6.1.4: the first ANSam was not known; DIS says V.8, and CI brings it back */
    for (k = 0; k < 3; k++) {
        v34_new(); std_page();
        C.a.deaf34 = 1;
        if (k == 1) C.b.fax34 = 0;
        CA.id[0] = 0;
        {
            /* deaf until the first V.8 is over */
            if (k < 2) C.a.deaf34 = 2;
        }
        call_run(200);
        all_well("V.8 after DIS", 0);
        CHECK((C.a.cc_up_n > 0) == (k == 0), "V.8 after DIS %d: %d", k, C.a.cc_up_n);
        CHECK(C.a.s->v8n == 2, "V.8 after DIS %d: tried %d times", k, C.a.s->v8n);
    }
    /* no V.34 pump, or no ECM: refused at the start */
    {
        t30_pump p = { NULL, pump_line, NULL };
        t30_cfg c = base_cfg(0);
        c.v34 = 1;
        CHECK(t30_init(C.b.s, &c, &p) == -1, "V.34 without its pump");
        p.v34 = pump_v34; c.ecm = 0;
        CHECK(t30_init(C.b.s, &c, &p) == -1, "V.34 without ECM");
    }
}

/* each frame lost or damaged, once, twice, always, from both sides */
static void test_v34_loss(void)
{
    static const int a[] = { F_DCS, F_PPS, F_DCN }, b[] = { F_DIS, F_CFR, F_MCF, F_PPR };
    static const int times[] = { 1, 2, 1000 };
    int i, k, how, doc;
    char name[80];
    for (i = 0; i < 7; i++) for (k = 0; k < 3; k++) for (how = 0; how < 2; how++) for (doc = 0; doc < 2; doc++) {
        term *t = i < 3 ? &C.a : &C.b;
        int fcf = i < 3 ? a[i] : b[i-3], n;
        snprintf(name, sizeof name, "V.34, frame %02x %s %d times, %s", fcf, how ? "damaged" : "lost", times[k], doc ? "EOM" : "MPS");
        v34_new();
        std_page(); std_page();
        if (doc) add_page(1728, 8031, 7700, T4_MH, 20, 20);
        if (fcf == F_PPR) C.b.drop_block = 1;
        t->drop_fcf = fcf; t->drop_n = times[k]; t->drop_how = how;
        call_run(400);
        n = good_pages(0, 1, name);
        if (k < 2 || fcf == F_DCN) all_well(name, 0);
        else {
            CHECK(t30_ended(C.a.s) != T30_OK || n == C.a.ndoc, "%s: said to be good, %d pages", name, n);
            CHECK(t30_ended(C.a.s) != T30_OK, "%s: ended %d %d", name, t30_ended(C.a.s), t30_ended(C.b.s));
        }
    }
    /* the primary signal: the first, second or third not heard at all */
    for (i = 1; i <= 3; i++) {
        v34_new(); std_page(); std_page(); std_page();
        C.b.drop_block = i;
        call_run(300);
        v34_well("V.34, a block not heard");
        CHECK(C.b.sent[F_PPR] == 1 && C.a.blocks == 4, "block %d: %d PPR, %d blocks", i, C.b.sent[F_PPR], C.a.blocks);
    }
}

/* starts anew at any time, line drops, errors, rates */
static void test_v34_line(void)
{
    char name[80];
    int k, n, well = 0, calls;
    for (k = 0; k < SOME(200); k++) {
        term *t;
        snprintf(name, sizeof name, "V.34, retrain %d", k);
        v34_new();
        add_page(1728, 8031, 3850, T4_MMR, 200, 60); std_page();
        t = rn(2) ? &C.a : &C.b;
        t->retrain_at = C.now + 40000 + (long)rn(200000);
        if (rn(3) == 0) (t == &C.a ? &C.b : &C.a)->retrain_at = t->retrain_at + (long)rn(4000);
        C.delay[0] = 5 + (int)rn(300); C.delay[1] = 5 + (int)rn(300);
        call_run(400);
        v34_well(name);
    }
    /* the receiver's pump starts anew while its answer to a block goes out,
     * and a little after: at any delay each block is there, or asked for */
    for (k = 5; k <= 80; k += 5) for (n = 40; n < 70; n += 3 * SHORT_STEP(3)) {
        long begun = 0;
        int pass;
        snprintf(name, sizeof name, "V.34, retrain %d ms into MCF, delay %d", n, k);
        for (pass = 0; pass < 2; pass++) {
            const uint32_t seed = rnd_state;
            v34_new(); CB.ecm = 2;                          /* blocks of 16 kB */
            C.delay[0] = C.delay[1] = k;
            add_page(1728, 8031, 3850, T4_MMR, 160, 60); std_page();
            mcf_at = 0;
            if (pass) C.b.retrain_at = begun + n * 8;
            call_run(400);
            begun = mcf_at;
            if (!pass) rnd_state = seed;
        }
        v34_well(name);
    }
    /* the control channel brings only nonsense and its pump sees nothing
     * wrong: the session has it started again (F.3.1.5) */
    n = 0;
    for (k = 0; k < SOME(60); k++) {
        snprintf(name, sizeof name, "V.34, nonsense %d", k);
        v34_new(); std_page(); std_page();
        (k & 1 ? &C.a : &C.b)->junk_at = C.now + 40000 + (long)rn(80000);
        call_run(400);
        v34_well(name);
        n += C.a.retrains + C.b.retrains > 0;
    }
    CHECK(n > SOME(60) / 2, "only %d started again", n);
    calls = SOME(300);
    for (k = 0; k < calls; k++) {
        snprintf(name, sizeof name, "V.34, fades %d", k);
        v34_new();
        add_page(1728, 8031, 3850, T4_MR, 200, 60); std_page(); add_page(1728, 8031, 7700, T4_MH, 30, 20);
        C.fades = 2 + (int)rn(20);
        if (rn(2)) C.bercc = 1u << (18 + rn(5));
        call_run(4000);
        n = good_pages(0, 1, name);
        CHECK(t30_ended(C.a.s) != T30_OK || n == 3, "%s: said to be good, %d pages", name, n);
        CHECK(C.a.gap_bad == 0, "%s", name);
        well += t30_ended(C.a.s) == T30_OK;
    }
    CHECK(well >= calls / 2, "%d of %d calls over a line with fades went well", well, calls);
    printf("  V.34 over a line that drops out: %d of %d calls went well\n", well, calls);
    /* errors in the primary channel: the rate comes down, and stays */
    for (k = 2400; k <= 31200; k += 2400 * SHORT_STEP(3)) {
        snprintf(name, sizeof name, "V.34, good to %d", k);
        v34_new();
        add_page(1728, 8031, 7700, T4_MMR, 1200, 60); std_page(); add_page(1728, 8031, 7700, T4_MMR, 200, 60);
        C.ok34 = k;
        call_run(3000);
        v34_well(name);
        CHECK(t30_bitrate(C.a.s) <= k + 7200, "%s: %d at the end", name, t30_bitrate(C.a.s));
        CHECK(t30_bitrate(C.a.s) >= k - 4800, "%s: only %d at the end", name, t30_bitrate(C.a.s));
    }
    /* bad at every rate: the page is refused, not called good */
    v34_new(); std_page(); add_page(1728, 8031, 3850, T4_MMR, 400, 60);
    C.ber34 = 1u << 26;
    call_run(4000);
    n = good_pages(0, 1, "V.34, bad at every rate");
    CHECK(t30_ended(C.a.s) == T30_PAGE_REJECTED && n == t30_pages(C.a.s) && n < 2, "bad at every rate: ended %d, %d pages", t30_ended(C.a.s), n);
    CHECK(C.a.sent[F_EOR] >= 1 && C.b.sent[F_ERR] >= 1, "EOR %d ERR %d", C.a.sent[F_EOR], C.b.sent[F_ERR]);
    /* and rows, few of them */
    v34_new(); add_page(1728, 8031, 7700, T4_MMR, 800, 60); std_page();
    C.ber34 = 1u << 17;
    call_run(1000);
    v34_well("V.34, some errors");
}

/* the line dies, or the program stops, at any time */
static void test_v34_end(void)
{
    double worst = 0, t;
    int k, n;
    for (k = 0; k < SOME(300); k++) {
        long at;
        v34_new();
        add_page(1728, 8031, 3850, T4_MMR, 200, 60); std_page(); add_page(1728, 8031, 7700, T4_MH, 30, 20);
        at = C.now + 1 + (long)rn(260000);
        C.cut = at;
        t = call_run(600) - (double)(at - 1000) / 8000;
        if (t > worst) worst = t;
        n = good_pages(0, 1, "V.34, cut");
        CHECK(t30_ended(C.a.s) != T30_OK || n == 3, "cut: said to be good, %d pages", n);
    }
    CHECK(worst < 130, "a dead line took %.0f s", worst);
    for (k = 0; k < SOME(300); k++) {
        int who = (int)rn(2);
        v34_new();
        add_page(1728, 8031, 3850, T4_MMR, 200, 60); std_page(); add_page(1728, 8031, 7700, T4_MH, 30, 20);
        stop_who = who ? &C.a : &C.b; stop_at = C.now + 1 + (long)rn(200000);
        call_run(300);
        stop_who = NULL;
        n = good_pages(0, 1, "V.34, stopped");
        CHECK(t30_ended((who ? &C.a : &C.b)->s) == T30_OUR_STOP || n == 3 || t30_ended(C.b.s) == T30_OK, "stopped %d: %d %d", who, t30_ended(C.a.s), t30_ended(C.b.s));
        CHECK(t30_ended(C.a.s) != T30_OK || n == 3, "stop: said to be good, %d pages", n);
    }
}

/* ------------------------------------------------------------ colour, JBIG */

#define K_ALL (T30_K_COLOUR | T30_K_12BIT | T30_K_FULL | T30_K_ILLUM | T30_K_GAMUT | T30_K_L0)

static void test_kinds(void)
{
    static const struct { unsigned kind; int bit; } kb[] = {
        { T30_K_COLOUR, 69 }, { T30_K_12BIT, 71 }, { T30_K_FULL, 73 }, { T30_K_ILLUM, 74 }, { T30_K_GAMUT, 75 }, { T30_K_L0, 79 } };
    static const struct { int res, w; unsigned cap; int bits[3]; } rs[] = {
        { 3937, 864, T30_RES_100, { 98, 0, 0 } }, { 7874, 1728, T30_RES_FINE, { 15, 44, 0 } },
        { 11811, 2592, T30_RES_300, { 42, 97, 0 } }, { 15748, 3456, T30_RES_400, { 43, 44, 97 } } };
    uint8_t dis[T30_FIF_MAX], d[T30_FIF_MAX], x[T30_FIF_MAX];
    t30_cfg c = base_cfg(0), s = base_cfg(1);
    t30_page p, q, w;
    unsigned k, i, j;
    int n, nd, m, e, sm, b;
    memset(&p, 0, sizeof p);
    /* today's DIS has none of these bits, whatever the kinds say */
    c.kinds = K_ALL;
    nd = t30_put_dis(dis, &c);
    CHECK(nd == 6, "DIS of %d octets", nd);
    for (b = 57; b <= 127; b++) CHECK(!t30_bit(dis, nd, b), "bit %d", b);
    CHECK(!t30_bit(dis, nd, 6), "bit 6 without V.34");
    c.codings |= 1u << T30_JPEG | 1u << T30_JBIG;
    /* the DIS, kind by kind; without ECM nothing (notes 17, 25) */
    for (k = 0; k < 128; k++) {
        c.kinds = k; c.ecm = 1; c.resolutions = 63;
        nd = t30_put_dis(dis, &c);
        CHECK(t30_bit(dis, nd, 68) && t30_bit(dis, nd, 78) && t30_bit(dis, nd, 97) && t30_bit(dis, nd, 98) && t30_bit(dis, nd, 15) && t30_bit(dis, nd, 27), "DIS %x", k);
        for (i = 0; i < 6; i++) CHECK(t30_bit(dis, nd, kb[i].bit) == !!(k & kb[i].kind), "DIS %x bit %d", k, kb[i].bit);
        CHECK(!t30_bit(dis, nd, 70), "bit 70 is 0 in a DIS");
        c.ecm = 0;
        nd = t30_put_dis(dis, &c);
        for (b = 68; b <= 98; b++) CHECK(!t30_bit(dis, nd, b), "without ECM: bit %d", b);
    }
    c.ecm = 1; c.kinds = K_ALL;
    c.resolutions = T30_RES_STD | T30_RES_SFINE;
    nd = t30_put_dis(dis, &c);
    CHECK(!t30_bit(dis, nd, 68) && t30_bit(dis, nd, 78), "JPEG needs 200 dots an inch");
    c.resolutions = T30_RES_FINE;
    nd = t30_put_dis(dis, &c);
    CHECK(t30_bit(dis, nd, 68) && !t30_bit(dis, nd, 97) && !t30_bit(dis, nd, 98), "resolutions not offered");
    /* a DCS and back, every kind and resolution, 200 dots in metric too */
    c.resolutions = 63;
    nd = t30_put_dis(dis, &c);
    for (k = 0; k < 64; k++) for (i = 0; i < 4; i++) for (j = 0; j < 3; j++) {
        unsigned want = k & ((k & T30_K_COLOUR) ? ~0u : ~T30_K_FULL);
        p.width = rs[i].w * (j == 0 ? 27 : j == 1 ? 32 : 38) / 27; p.xres = p.yres = rs[i].res;
        p.coding = T30_JPEG; p.kind = k; p.length_mm = 0;
        if (k & T30_K_12BIT) want &= ~T30_K_TABLES;
        n = t30_put_dcs(d, &p, FP_V17_14400, 1, 0, dis, nd);
        CHECK(t30_bit(d, n, 68) && t30_bit(d, n, 27) && !t30_bit(d, n, 16) && !t30_bit(d, n, 31) && !t30_bit(d, n, 78) && !t30_bit(d, n, 79), "JPEG DCS");
        for (b = 0; b < 3; b++) if (rs[i].bits[b]) CHECK(t30_bit(d, n, rs[i].bits[b]), "JPEG at %d: bit %d", rs[i].res, rs[i].bits[b]);
        CHECK(t30_bit(d, n, 97) == (i >= 2) && t30_bit(d, n, 98) == (i == 0) && t30_bit(d, n, 70) == !!(want & T30_K_TABLES), "bits 97, 98, 70");
        CHECK(t30_get_dcs(d, n, &c, &q, &m, &e, &sm) && q.coding == T30_JPEG && q.kind == want && q.width == p.width && q.xres == p.xres && q.yres == p.yres && e, "JPEG %x at %d back: %x", k, p.xres, q.kind);
        /* what we did not offer is refused, one condition after the other */
        for (b = 0; b < 5; b++) {
            t30_cfg o = c;
            o.kinds = K_ALL & ~kb[b].kind;
            CHECK(t30_get_dcs(d, n, &o, &q, &m, &e, &sm) == !(want & kb[b].kind), "JPEG %x with %x", k, o.kinds);
        }
        { t30_cfg o = c; o.resolutions &= ~rs[i].cap; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "a resolution not offered"); }
        { t30_cfg o = c; o.codings = 7; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "JPEG not offered"); }
        { t30_cfg o = c; o.resolutions &= ~T30_RES_FINE; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "JPEG without 200 dots an inch"); }
        for (b = 105; b <= 106; b++) {
            memcpy(x, d, sizeof x); x[13] |= (uint8_t)(1 << (b - 105)); for (m = 2; m < 13; m++) x[m] |= 0x80;
            CHECK(!t30_get_dcs(x, 14, &c, &q, &m, &e, &sm), "JPEG at 600 dots and more");
        }
        { t30_cfg o = c; o.ecm = 0; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "no ECM"); }
        memcpy(x, d, sizeof x); x[3] &= (uint8_t)~4;            /* bit 27 */
        CHECK(!t30_get_dcs(x, n, &c, &q, &m, &e, &sm), "JPEG without ECM");
        memcpy(x, d, sizeof x); x[9] |= 0x20; for (b = 2; b < 9; b++) x[b] |= 0x80;     /* 78 */
        CHECK(!t30_get_dcs(x, n > 10 ? n : 10, &c, &q, &m, &e, &sm), "JPEG and JBIG");
        memcpy(x, d, sizeof x); x[3] |= 0x40;                   /* 31 */
        CHECK(!t30_get_dcs(x, n, &c, &q, &m, &e, &sm), "JPEG and MMR");
        if (i == 1) { memcpy(x, d, sizeof x); x[1] &= (uint8_t)~0x40; CHECK(!t30_get_dcs(x, n, &c, &q, &m, &e, &sm), "JPEG at 204 by 98"); }
    }
    p.kind = 0; p.coding = T30_JBIG; p.width = 1728; p.xres = 8031;
    for (i = 0; i < 6; i++) {
        p.kind = i & 1 ? T30_K_L0 : 0; p.yres = i < 2 ? 3850 : i < 4 ? 7700 : 15400;
        n = t30_put_dcs(d, &p, FP_V17_14400, 1, 1, dis, nd);
        CHECK(t30_bit(d, n, 78) == !(i & 1) && t30_bit(d, n, 79) == (int)(i & 1) && !t30_bit(d, n, 68), "JBIG DCS");
        CHECK(t30_get_dcs(d, n, &c, &q, &m, &e, &sm) && t30_same(&p, &q) && q.kind == p.kind && sm, "JBIG back");
        { t30_cfg o = c; o.kinds = 0; CHECK(t30_get_dcs(d, n, &o, &q, &m, &e, &sm) == !(i & 1), "L0 not offered"); }
        { t30_cfg o = c; o.codings = 7; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "JBIG not offered"); }
        x[0] = 0; memcpy(x, d, sizeof x); x[3] &= (uint8_t)~4;
        CHECK(!t30_get_dcs(x, n, &c, &q, &m, &e, &sm), "JBIG without ECM");
    }
    /* whatever a DIS says: what we would send lies within it, and what we
     * were sent within ours */
    s.codings = 31;
    for (k = 0; k < (unsigned)SOME(200000); k++) {
        static const int xx[] = { 3937, 8031, 7874, 11811, 15748, 16063, 8031 }, yy[] = { 3937, 7700, 7874, 11811, 15748, 15400, 3850 };
        static const int ww[] = { 864, 1728, 1728, 2592, 3456, 3456, 1728 };
        int r = (int)rn(7), ecm, f;
        unsigned no = rn(3) ? 0 : rn(32) & 30;
        for (i = 0; i < T30_FIF_MAX; i++) dis[i] = (uint8_t)(rnd() | (rn(8) ? 0x80 : 0));
        nd = 3 + (int)rn(14);
        ecm = t30_bit(dis, nd, 27);
        p.xres = xx[r]; p.yres = yy[r]; p.width = ww[r] * (int)(rn(2) ? 27 : rn(2) ? 32 : 38) / 27;
        p.coding = (t4_coding)rn(5); p.kind = rn(128);
        f = t30_fit(&s, &p, dis, nd, ecm, no, &w);
        if (p.coding == T30_JPEG && r == 6) { CHECK(!f, "JPEG at 204 by 98"); continue; }
        if (p.coding != T30_JPEG && r == 0) { CHECK(!f, "100 dots an inch without JPEG"); continue; }
        CHECK(f, "coding %d at %d has a way", p.coding, p.xres);
        if (!f) continue;
        n = t30_put_dcs(d, &w, FP_V27_2400, ecm, 0, dis, nd);
        if (t30_bit(d, n, 68)) CHECK(ecm && t30_bit(dis, nd, 68) && t30_bit(dis, nd, 15) && t30_bit(d, n, 27), "JPEG not offered");
        for (b = 0; b < 5; b++) if (t30_bit(d, n, kb[b].bit)) CHECK(t30_bit(dis, nd, kb[b].bit) && t30_bit(d, n, 68), "bit %d not offered", kb[b].bit);
        if (t30_bit(d, n, 78)) CHECK(ecm && t30_bit(dis, nd, 78), "JBIG not offered");
        if (t30_bit(d, n, 79)) CHECK(ecm && t30_bit(dis, nd, 78) && t30_bit(dis, nd, 79), "L0 not offered");
        for (b = 41; b <= 43; b++) if (t30_bit(d, n, b)) CHECK(t30_bit(dis, nd, b), "bit %d not offered", b);
        if (t30_bit(d, n, 97)) CHECK(t30_bit(dis, nd, 97), "bit 97");
        if (t30_bit(d, n, 98)) CHECK(t30_bit(dis, nd, 98), "bit 98");
        if (t30_bit(d, n, 68) && (t30_bit(d, n, 42) || t30_bit(d, n, 43))) CHECK(t30_bit(d, n, 97), "colour at 300 without bit 97");
        /* what fits is left alone, and asking twice changes nothing */
        CHECK(t30_fit(&s, &w, dis, nd, ecm, no, &q) && t30_same(&w, &q), "fit twice");
        /* a DCS of anything: it is ours, or refused */
        c.codings = 1u | rn(32); c.kinds = rn(128); c.resolutions = 1u | rn(64); c.ecm = (int)rn(2);
        if (t30_get_dcs(dis, nd, &c, &q, &m, &e, &sm)) {
            CHECK(c.codings >> q.coding & 1u, "coding %d taken", q.coding);
            if (q.coding >= T4_MMR) CHECK(e && c.ecm, "coding %d without ECM", q.coding);
            CHECK(!(q.kind & ~(c.kinds | T30_K_TABLES)), "kind %x taken with %x", q.kind, c.kinds);
            if (q.coding == T30_JPEG) CHECK(q.xres == 3937 || q.yres == 7700 || q.xres == q.yres || q.xres == 16063, "JPEG at %d by %d", q.xres, q.yres);
        }
    }
}

/* calls: colour offered and not, taken as it is, as less, or in black and white */
static void test_colour(void)
{
    static const struct { unsigned cod, kinds; int as_is; unsigned doc, got_c, got_k; int well; } r[] = {
        /* the receiver's codings and kinds, how the program is, the page's kind; what arrives */
        { 7,  0,                                  0, T30_K_COLOUR,                T4_MMR,   0, 1 },
        { 15, 0,                                  0, T30_K_COLOUR,                T30_JBIG, 0, 1 },
        { 31, 0,                                  0, T30_K_COLOUR,                T30_JPEG, 0, 1 },
        { 31, T30_K_COLOUR,                       0, T30_K_COLOUR,                T30_JPEG, T30_K_COLOUR, 1 },
        { 31, T30_K_COLOUR,                       0, T30_K_COLOUR | T30_K_FULL | T30_K_12BIT, T30_JPEG, T30_K_COLOUR, 1 },
        { 31, T30_K_COLOUR | T30_K_FULL,          0, T30_K_COLOUR | T30_K_FULL | T30_K_TABLES, T30_JPEG, T30_K_COLOUR | T30_K_FULL | T30_K_TABLES, 1 },
        { 31, 0,                                  0, 0,                           T30_JPEG, 0, 1 },
        { 7,  0,                                  1, T30_K_COLOUR,                0, 0, 0 },    /* it has no other */
        { 31, 0,                                  2, T30_K_COLOUR,                0, 0, 0 },
        { 23, T30_K_COLOUR | T30_K_L0,            2, T30_K_COLOUR,                T30_JPEG, T30_K_COLOUR, 1 },
    };
    unsigned i;
    int v, how;
    char name[80];
    for (i = 0; i < sizeof r / sizeof *r; i++) for (v = 0; v < 2; v++) for (how = 0; how < 3; how++) {
        snprintf(name, sizeof name, "colour %u V.34 %d %d", i, v, how);
        if (v) v34_new(); else call_new();
        CA.codings = 31; CA.kinds = K_ALL;
        CB.codings = r[i].cod; CB.kinds = r[i].kinds; CB.resolutions = 63;
        C.a.as_is = r[i].as_is;
        add_page(1728, 7874, 7874, T30_JPEG, 300, 20);
        C.a.doc[0].p.kind = r[i].doc;
        if (how == 1) { add_page(1728, 7874, 7874, T30_JPEG, 50, 20); C.a.doc[1].p.kind = r[i].doc; }   /* the same: MPS */
        if (how == 2) add_page(1728, 7874, 7874, T4_MMR, 50, 20);       /* another coding: EOM */
        call_run(400);
        if (!r[i].well) {
            CHECK(t30_ended(C.a.s) == T30_INCOMPATIBLE && C.b.ngot == 0, "%s: ended %d, %d pages", name, t30_ended(C.a.s), C.b.ngot);
            continue;
        }
        all_well(name, 0);
        CHECK(C.b.got[0].p.coding == (t4_coding)r[i].got_c && C.b.got[0].p.kind == r[i].got_k, "%s: arrived as %d %x", name, C.b.got[0].p.coding, C.b.got[0].p.kind);
        CHECK(C.b.got[0].rows == -1, "%s: rows are not counted", name);
        if (how == 1) CHECK(C.a.sent[F_DCS] == 1, "%s: %d DCS", name, C.a.sent[F_DCS]);
    }
    /* the receiver has no ECM, or the sender: black and white; errors in the
     * page are mended as in any other */
    for (i = 0; i < 4; i++) {
        call_new();
        CA.codings = CB.codings = 31; CA.kinds = CB.kinds = K_ALL;
        if (i == 0) CB.ecm = 0;
        if (i == 1) CA.ecm = 0;
        add_page(1728, 7874, 7874, i == 3 ? T30_JBIG : T30_JPEG, 300, 20);
        C.a.doc[0].p.kind = i == 3 ? T30_K_L0 : T30_K_COLOUR;
        if (i >= 2) { C.ber[FP_V17_14400] = 1u << 17; C.only_pages = 1; }
        call_run(400);
        all_well("colour and ECM", 0);
        CHECK(i < 2 ? C.b.got[0].p.coding <= T4_MR : C.b.got[0].p.kind == C.a.doc[0].p.kind, "colour and ECM %u: coding %d", i, C.b.got[0].p.coding);
        if (i >= 2) CHECK(C.b.sent[F_PPR] > 0, "errors were made");
    }
    /* JBIG with an L0 that the far end lacks */
    for (i = 0; i < 3; i++) {
        call_new();
        CA.codings = 31; CB.codings = 15; CB.kinds = i == 0 ? T30_K_L0 : 0;
        C.a.as_is = i == 2 ? 3 : 0;
        add_page(1728, 7874, 7874, T30_JBIG, 100, 20);
        C.a.doc[0].p.kind = T30_K_L0;
        call_run(300);
        all_well("JBIG, L0", 0);
        CHECK(C.b.got[0].p.coding == (i == 2 ? T4_MMR : T30_JBIG) && C.b.got[0].p.kind == (i ? 0 : T30_K_L0), "JBIG, L0: %u", i);
    }
}

/* ------------------------------------------------------------ T.43 and T.44 */

/* Table 2 once more, by hand: the bits of a page's DCS (what it is made of),
 * and whether a DIS allows it (notes 25, 34 to 40, 46, 48 to 51, 83) */
static const struct { unsigned kind; int bit, t43, t44; } mixed_bits[] = {
    { T30_K_12BIT, 71, 1, 1 }, { T30_K_FULL, 73, 0, 1 }, { T30_K_ILLUM, 74, 1, 1 }, { T30_K_GAMUT, 75, 1, 1 },
    { T30_K_LONG, 95, 0, 1 }, { T30_K_T43, 36, 0, 1 }, { T30_K_MR, 16, 0, 1 }, { T30_K_MMR, 31, 0, 1 } };
#define NMIXED (int)(sizeof mixed_bits / sizeof *mixed_bits)

static int mixed_allowed(const t30_page *p, const uint8_t *d, int n, int ecm)
{
    int i, t44 = p->coding == T30_T44, mode = t30_bit(d, n, 92) + 2 * t30_bit(d, n, 93) + 4 * t30_bit(d, n, 94);
    unsigned k = p->kind;
    if (!ecm || !t30_bit(d, n, 27) || !t30_bit(d, n, 68) || !t30_bit(d, n, 15)) return 0;
    if (t44 ? !t30_bit(d, n, 69) || !mode || (mode == 1 && t30_bit(d, n, 119)) : !t30_bit(d, n, 36)) return 0;
    if ((k & T30_K_COLOUR) && !t30_bit(d, n, 69)) return 0;
    for (i = 0; i < NMIXED; i++)
        if ((t44 ? mixed_bits[i].t44 : mixed_bits[i].t43) && (k & mixed_bits[i].kind) && !t30_bit(d, n, mixed_bits[i].bit)) return 0;
    if ((k & T30_K_PLANES) && (!t44 || (k & T30_K_T43)) && !t30_bit(d, n, 37)) return 0;
    if (t44 && (k & T30_K_JBIG) && (!t30_bit(d, n, 78) || ((k & T30_K_L0) && !t30_bit(d, n, 79)))) return 0;
    if (t44 && (k & T30_K_LOW100) && p->xres > 3937 && !t30_bit(d, n, 98)) return 0;
    return 1;
}

static void test_mixed(void)
{
    static const int res[][3] = { { 3937, 864, 98 }, { 7874, 1728, 15 }, { 11811, 2592, 42 }, { 15748, 3456, 43 } };
    static const struct { unsigned cod, kinds; int as_is; t4_coding doc; unsigned kind, got_c, got_k; int well; } g[] = {
        /* the receiver; how the program is; its page; what arrives */
        { 63,  0,            0, T30_T43, 0,                              T30_T43, 0, 1 },
        { 63,  T30_K_COLOUR, 0, T30_T43, T30_K_COLOUR | T30_K_ONEBIT,    T30_T43, T30_K_COLOUR, 1 },
        { 63,  T30_K_COLOUR, 0, T30_T43, T30_K_COLOUR | T30_K_PLANES | T30_K_12BIT, T30_T43, T30_K_COLOUR, 1 },
        { 63,  0,            0, T30_T43, T30_K_COLOUR | T30_K_ONEBIT,    T30_T43, 0, 1 },
        { 31,  T30_K_COLOUR, 0, T30_T43, T30_K_COLOUR,                   T30_JPEG, T30_K_COLOUR, 1 },
        { 31,  0,            0, T30_T44, T30_K_COLOUR | T30_K_MMR,       T30_JPEG, 0, 1 },
        { 47,  T30_K_COLOUR, 0, T30_T43, T30_K_COLOUR,                   T30_JBIG, 0, 1 },     /* T.43 is nothing without JPEG */
        { 7,   T30_K_COLOUR, 0, T30_T43, T30_K_COLOUR,                   T4_MMR, 0, 1 },
        { 1,   0,            0, T30_T44, T30_K_COLOUR,                   T4_MH, 0, 1 },
        { 127, T30_K_COLOUR, 0, T30_T44, T30_K_COLOUR | T30_K_MMR | T30_K_T43, T30_T44, T30_K_COLOUR | T30_K_MMR | T30_K_T43, 1 },
        { 81,  T30_K_COLOUR, 0, T30_T44, T30_K_COLOUR | T30_K_MMR | T30_K_T43 | T30_K_FULL, T30_T44, T30_K_COLOUR, 1 },
        { 127, T30_K_COLOUR, 0, T30_T44, T30_K_COLOUR | T30_K_LONG | T30_K_JBIG, T30_T44, T30_K_COLOUR | T30_K_JBIG, 1 },
        { 127, T30_K_COLOUR | T30_K_LONG, 2, T30_T44, T30_K_COLOUR | T30_K_LONG, T30_T44, T30_K_COLOUR | T30_K_LONG, 1 },
        { 127, 0,            0, T30_T44, T30_K_COLOUR,                   T30_JPEG, 0, 1 },     /* it takes grey only */
        { 127, T30_K_COLOUR, 2, T30_T44, T30_K_COLOUR | T30_K_LONG,      0, 0, 0 },
        { 31,  T30_K_COLOUR, 1, T30_T43, T30_K_COLOUR,                   0, 0, 0 } };
    uint8_t dis[T30_FIF_MAX], d[T30_FIF_MAX], x[T30_FIF_MAX];
    t30_cfg c = base_cfg(0), s = base_cfg(1);
    t30_page p, q, w;
    unsigned k;
    int n, nd, m, e, sm, b, i, j;
    memset(&p, 0, sizeof p);
    /* the DIS: what is asked for, and only with what it needs */
    for (k = 0; k < (unsigned)SOME(40000); k++) {
        int jpeg, t43, t44;
        c.codings = 1u | rn(128); c.kinds = rn(1u << 16); c.resolutions = 1u | rn(64); c.ecm = (int)rn(4) != 0; c.v34 = 0;
        jpeg = c.ecm && (c.codings & 16) && (c.resolutions & T30_RES_FINE);
        t43 = jpeg && (c.codings & 32);
        t44 = jpeg && (c.codings & 64) && (c.kinds & T30_K_COLOUR);
        nd = t30_put_dis(dis, &c);
        CHECK(t30_bit(dis, nd, 68) == jpeg && t30_bit(dis, nd, 36) == t43 && t30_bit(dis, nd, 92) == t44, "DIS %x %x %x: %d %d %d",
              c.codings, c.kinds, c.resolutions, t30_bit(dis, nd, 68), t30_bit(dis, nd, 36), t30_bit(dis, nd, 92));
        CHECK(t30_bit(dis, nd, 37) == (t43 && (c.kinds & T30_K_PLANES)) && t30_bit(dis, nd, 95) == (t44 && (c.kinds & T30_K_LONG)), "bits 37, 95");
        CHECK(!t30_bit(dis, nd, 93) && !t30_bit(dis, nd, 94) && !t30_bit(dis, nd, 115) && !t30_bit(dis, nd, 116) && !t30_bit(dis, nd, 119) && !t30_bit(dis, nd, 127), "mode 1, CIELAB");
        CHECK(nd <= 13, "a DIS of %d octets", nd);
    }
    /* a DCS and back, and each thing it has refused by who did not offer it */
    c.ecm = 1; c.codings = 127; c.kinds = 0xFFFF; c.resolutions = 63;
    nd = t30_put_dis(dis, &c);
    for (k = 0; k < (unsigned)SOME(40000); k++) {
        int t44 = (int)rn(2);
        i = (int)rn(4); j = (int)rn(3);
        p.width = res[i][1] * (j == 0 ? 27 : j == 1 ? 32 : 38) / 27; p.xres = p.yres = res[i][0];
        p.coding = t44 ? T30_T44 : T30_T43; p.kind = rn(1u << 16); p.length_mm = 0;
        n = t30_put_dcs(d, &p, FP_V17_14400, 1, 0, dis, nd);
        CHECK(t30_bit(d, n, 27) && t30_bit(d, n, 68) == t44 && t30_bit(d, n, 92) == t44 && !t30_bit(d, n, 93) && !t30_bit(d, n, 94) && !t30_bit(d, n, 119) && !t30_bit(d, n, 70), "DCS");
        CHECK(t30_bit(d, n, 36) == (!t44 || (p.kind & T30_K_T43)) && t30_bit(d, n, res[i][2]) && t30_bit(d, n, 97) == (i >= 2), "DCS: bits 36, 97, %d", res[i][2]);
        for (b = 0; b < NMIXED; b++) if (mixed_bits[b].bit != 36)
            CHECK(t30_bit(d, n, mixed_bits[b].bit) == ((t44 ? mixed_bits[b].t44 : mixed_bits[b].t43) && (p.kind & mixed_bits[b].kind)), "DCS %x: bit %d", p.kind, mixed_bits[b].bit);
        CHECK(t30_bit(d, n, 37) == ((p.kind & T30_K_PLANES) && (!t44 || (p.kind & T30_K_T43))), "bit 37");
        if (i != 0) CHECK(t30_bit(d, n, 98) == (t44 && (p.kind & T30_K_LOW100)), "bit 98");
        if (i > 1) CHECK(t30_bit(d, n, 15) == (t44 && i == 3 && (p.kind & T30_K_LOW200)), "bit 15");
        CHECK(t30_get_dcs(d, n, &c, &q, &m, &e, &sm) && t30_same(&p, &q) && e, "%s %x at %d and back: %d %x", t44 ? "T.44" : "T.43", p.kind, p.xres, q.coding, q.kind);
        CHECK(mixed_allowed(&p, dis, nd, 1), "our own DIS allows all");
        { t30_cfg o = c; o.codings &= t44 ? ~64u : ~32u; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "a coding not offered"); }
        { t30_cfg o = c; o.codings &= ~16u; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "offered without JPEG"); }
        { t30_cfg o = c; o.ecm = 0; CHECK(!t30_get_dcs(d, n, &o, &q, &m, &e, &sm), "no ECM"); }
        for (b = 0; b < 3; b++) {
            /* somebody who takes less, and so says less in the DIS: the same page goes or not */
            t30_cfg o = c;
            uint8_t od[T30_FIF_MAX];
            int no;
            o.kinds = rn(1u << 16) | (rn(4) ? T30_K_COLOUR : 0); o.codings = 1u | rn(128) | (rn(4) ? 16u | (t44 ? 64u : 32u) : 0);
            o.resolutions = 63u ^ (rn(3) ? 0 : 1u << rn(6));
            no = t30_put_dis(od, &o);
            m = t30_get_dcs(d, n, &o, &q, &m, &e, &sm);
            CHECK(m == (mixed_allowed(&p, od, no, 1) && t30_bit(od, no, res[i][2]) && (i < 2 || t30_bit(od, no, 97))), "%s %x at %d: with %x %x %x taken: %d",
                  t44 ? "T.44" : "T.43", p.kind, p.xres, o.codings, o.kinds, o.resolutions, m);
        }
        /* another mode, sYCC, two codings, no ECM */
        memcpy(x, d, sizeof x); for (b = 2; b < 15; b++) x[b] |= 0x80;
        CHECK(t30_get_dcs(x, 16, &c, &q, &m, &e, &sm), "longer");
        x[11] = (uint8_t)((x[11] & ~0x38) | (2 + rn(6)) << 3);
        CHECK(!t30_get_dcs(x, 16, &c, &q, &m, &e, &sm), "mode 2 and on");
        memcpy(x, d, sizeof x); for (b = 2; b < 15; b++) x[b] |= 0x80;
        x[14] |= 0x40;
        CHECK(t30_get_dcs(x, 16, &c, &q, &m, &e, &sm) == !t44, "sYCC: bit 119 says something with a mode only");
        memcpy(x, d, sizeof x); x[3] &= (uint8_t)~4;
        CHECK(!t30_get_dcs(x, n, &c, &q, &m, &e, &sm), "without ECM");
        if (!t44) {
            memcpy(x, d, sizeof x); x[8] |= 8; for (b = 2; b < 8; b++) x[b] |= 0x80;
            CHECK(!t30_get_dcs(x, n > 9 ? n : 9, &c, &q, &m, &e, &sm), "T.43 and JPEG");
        }
    }
    /* any DIS, any page: what goes is allowed, and is the page itself if that is */
    s.codings = 127;
    for (k = 0; k < (unsigned)SOME(200000); k++) {
        int ecm, f, most;
        unsigned no;
        for (i = 0; i < T30_FIF_MAX; i++) dis[i] = (uint8_t)(rnd() | (rn(8) ? 0x80 : 0));
        if (rn(2)) { dis[1] |= 0x40; dis[3] |= 0x84; dis[4] |= 0x88; dis[8] |= 0x18; }     /* 15, 27, 36, 68, 69 */
        nd = 3 + (int)rn(14);
        ecm = t30_bit(dis, nd, 27);
        most = t30_bit(dis, nd, 18) ? 2 : t30_bit(dis, nd, 17);
        no = rn(3) ? 0 : rn(128) & 126;
        s.codings = rn(2) ? 127 : 1u | rn(128);
        i = (int)rn(4); j = (int)rn(3);
        p.width = res[i][1] * (j == 0 ? 27 : j == 1 ? 32 : 38) / 27; p.xres = p.yres = res[i][0];
        p.coding = rn(2) ? T30_T44 : T30_T43; p.kind = rn(1u << 16) & (rn(2) ? 0xFFFF : rnd());
        f = t30_fit(&s, &p, dis, nd, ecm, no, &w);
        CHECK(f || !(~no & s.codings & (i ? 15 : 7)), "coding %d has a way", p.coding);
        if (!f) continue;
        if (mixed_allowed(&p, dis, nd, ecm) && j <= most && t30_bit(dis, nd, res[i][2]) && (i < 2 || t30_bit(dis, nd, 97)))
            CHECK(t30_same(&p, &w) && !(w.kind & ~(p.kind | (p.coding == T30_T44 ? T30_K_COLOUR : 0u))), "%d %x fits, but %d %x", p.coding, p.kind, w.coding, w.kind);
        if (w.coding >= T30_T43) CHECK(w.coding == p.coding && mixed_allowed(&w, dis, nd, ecm), "%d %x is not allowed", w.coding, w.kind);
        else if (w.coding == T30_JPEG) CHECK(ecm && t30_bit(dis, nd, 68) && t30_bit(dis, nd, 15) && (s.codings & 16) && !(no & 16)
            && !(w.kind & ~(T30_K_COLOUR | T30_K_12BIT)) && (!(w.kind & T30_K_COLOUR) || t30_bit(dis, nd, 69)), "JPEG %x is not allowed", w.kind);
        else CHECK((s.codings & ~no) >> w.coding & 1u && w.xres != 3937 && !w.kind, "as %d", w.coding);
        CHECK((w.kind & T30_K_ONEBIT) == (w.coding == T30_T43 && (w.kind & T30_K_COLOUR) ? p.kind & T30_K_ONEBIT : 0), "one bit a colour");
        n = t30_put_dcs(d, &w, FP_V27_2400, ecm, 0, dis, nd);
        for (b = 0; b < NMIXED; b++) if (t30_bit(d, n, mixed_bits[b].bit)) CHECK(t30_bit(dis, nd, mixed_bits[b].bit), "bit %d not offered", mixed_bits[b].bit);
        if (t30_bit(d, n, 97)) CHECK(t30_bit(dis, nd, 97), "bit 97");
        if (t30_bit(d, n, 98)) CHECK(t30_bit(dis, nd, 98), "bit 98");
        if (t30_bit(d, n, 37)) CHECK(t30_bit(dis, nd, 37), "bit 37");
        CHECK(t30_fit(&s, &w, dis, nd, ecm, no, &q) && t30_same(&w, &q), "fit twice");
        c.codings = 1u | rn(128); c.kinds = rn(1u << 16); c.resolutions = 1u | rn(64); c.ecm = (int)rn(2);
        if (t30_get_dcs(dis, nd, &c, &q, &m, &e, &sm)) {
            CHECK(c.codings >> q.coding & 1u, "coding %d taken", q.coding);
            if (q.coding >= T30_JPEG) CHECK(e && c.ecm && (c.codings & 16) && (q.xres == q.yres || q.yres == 7700 || q.xres == 16063), "colour taken with %x", c.codings);
        }
    }
    /* calls. how: once more the same page (MPS), V.34 */
    for (i = 0; i < (int)(sizeof g / sizeof *g); i++) for (j = 0; j < 4; j++) {
        char name[80];
        snprintf(name, sizeof name, "T.43 and T.44 %d, %d", i, j);
        if (j & 1) v34_new(); else call_new();
        CA.codings = 127; CA.kinds = 0xFFFF;
        CB.codings = g[i].cod; CB.kinds = g[i].kinds; CB.resolutions = 63;
        C.a.as_is = g[i].as_is;
        for (m = 0; m <= j >> 1; m++) { add_page(1728, 7874, 7874, g[i].doc, 200, 20); C.a.doc[m].p.kind = g[i].kind; }
        call_run(400);
        if (!g[i].well) {
            CHECK(t30_ended(C.a.s) == T30_INCOMPATIBLE && !C.b.ngot, "%s: ended %d, %d pages", name, t30_ended(C.a.s), C.b.ngot);
            continue;
        }
        all_well(name, 0);
        CHECK(C.b.got[0].p.coding == (t4_coding)g[i].got_c && C.b.got[0].p.kind == g[i].got_k, "%s: arrived as %d %x", name, C.b.got[0].p.coding, C.b.got[0].p.kind);
        CHECK(C.a.sent[F_DCS] == 1, "%s: %d DCS", name, C.a.sent[F_DCS]);
    }
}

/* ------------------------------------------------------------ anything at all, over V.34 */

/* The session alone: control frames that mostly fit, events in any order,
 * bits of anything. It must end, and call its pump only from the tick */
static struct {
    t30_t *s; int primary, retrain, tick, sending; long good;
    int nprimary, ncontrol, nretrain, nrates, rate, v34s, line; /* requests; T30_LINE_V34; the last line */
    long now, silent_at, written;
    struct t30_hrx rx; uint8_t buf[T30_V21_MAX], fif[T30_V21_MAX]; int n, seen[NFCF]; long at[NFCF];     /* what it says */
} G;
static void g_line(void *u, t30_line what, fp_mode m, int sh)
{
    (void)u; (void)m; (void)sh;
    CHECK(G.tick, "line outside the tick");
    if (what == T30_LINE_V34) G.v34s++;
    if (what == T30_LINE_SILENT) G.silent_at = G.now;
    G.line = what;
}
static void g_v34(void *u, t30_v34 what, int arg)
{
    (void)u;
    CHECK(G.tick || what == T30_V34_RATES, "a request outside the tick");
    if (what == T30_V34_PRIMARY) G.nprimary++;
    if (what == T30_V34_CONTROL) G.ncontrol++;
    if (what == T30_V34_RETRAIN) G.nretrain++;
    if (what == T30_V34_RATES) { G.nrates++; G.rate = arg; }
    if (what == T30_V34_PRIMARY) { CHECK(G.sending && G.s->ccup, "primary"); G.primary = 1; }
    if (what == T30_V34_RETRAIN) G.retrain = 1;
}
static void g_end(void *u, int good, long rows, long bad) { (void)u; (void)rows; (void)bad; G.good += good; }
static void g_frame(int fcf, const uint8_t *fif, int n)
{
    uint8_t l[300];
    int i, k, ones = 0, len = t30_put_frame(l, 0, sizeof l, 1, fcf, fif, n);
    for (k = 0; k < 16; k++) t30_cc_put(G.s, 0x7E >> (k & 7) & 1);
    for (i = 1; i < len; i++) for (k = 0; k < 8; k++) {
        int b = l[i] >> k & 1;
        t30_cc_put(G.s, b);
        ones = b ? ones + 1 : 0;
        if (ones == 5) { t30_cc_put(G.s, 0); ones = 0; }
    }
    for (k = 0; k < 8; k++) t30_cc_put(G.s, 0x7E >> k & 1);
}
/* one step after the other, by hand */
static void g_write(void *u, const uint8_t *b, int n) { (void)u; (void)b; G.written += n; }
static void g_new(int sending, int pages)
{
    t30_pump p = { NULL, g_line, g_v34 };
    t30_cfg c = sending ? h_sender(pages) : base_cfg(0);
    t30_t *s = G.s ? G.s : malloc(sizeof *s);
    memset(&G, 0, sizeof G);
    G.s = s; G.sending = sending;
    c.v34 = 1; c.codings = 31; c.kinds = K_ALL; c.resolutions = 63; c.ended = NULL;
    if (!sending) { c.page_begin = NULL; c.write = g_write; c.page_end = g_end; }
    CHECK(t30_init(G.s, &c, &p) == 0, "init");
}
/* time goes on; the control channel at 1200 bit/s, what it says is read */
static void g_run(double ms)
{
    long end = G.now + (long)(ms * 8);
    while (G.now < end && t30_ended(G.s) == T30_RUNNING) {
        G.tick = 1; t30_tick(G.s); G.tick = 0;
        G.now++;
        if (G.s->ccup && G.now % 20 < 3) {
            int r = t30_hrx_bit(&G.rx, G.buf, T30_V21_MAX, t30_cc_get(G.s));
            if (r > 0) {
                int f = t30_rev8(G.buf[2]) & 0x7F;
                G.seen[f]++; G.at[f] = G.now; G.n = r - 3;
                memcpy(G.fif, G.buf + 3, (size_t)(r - 3));
            }
        }
    }
}
static void g_ev(t30_v34_ev e, int arg) { t30_v34_event(G.s, e, arg); }
static void g_up(void) { g_run(10); g_ev(T30_EV_CC_UP, 14400); g_run(1000); }
/* a block of 64-octet frames 0 .. n - 1 but `not`, with the RCPs or without */
static void g_block(int n, int not, int bad, int rcp)
{
    int f, i, k, len;
    g_ev(T30_EV_PC_UP, 0);
    for (f = 0; f < n + (rcp ? 3 : 0); f++) {
        uint8_t l[300], d[65];
        int ones = 0;
        if (f == not) continue;
        memset(d, f, sizeof d); d[0] = (uint8_t)f;
        len = t30_put_frame(l, 0, sizeof l, 0, f < n ? 0x60 : 0x61, d, f < n ? 65 : 0);
        if (f < bad) l[4] ^= 1;
        for (k = 0; k < 8; k++) t30_putbit_page(G.s, 0x7E >> k & 1);
        for (i = 1; i < len; i++) for (k = 0; k < 8; k++) {
            int b = l[i] >> k & 1;
            t30_putbit_page(G.s, b);
            ones = b ? ones + 1 : 0;
            if (ones == 5) { t30_putbit_page(G.s, 0); ones = 0; }
        }
        for (k = 0; k < 8; k++) t30_putbit_page(G.s, 0x7E >> k & 1);
        g_run(1);
    }
    g_ev(T30_EV_PC_DOWN, 0); g_run(5);
}
static const uint8_t g_dcs[4] = { 0, 0x02, 0xF0, 0x0C };        /* ECM, frames of 64 octets */
static void g_receiver(void)
{
    g_new(0, 0); g_up();
    CHECK(G.seen[F_DIS] == 1, "DIS at once");
    g_frame(F_DCS | 0x80, g_dcs, 4); g_run(200);
    CHECK(G.seen[F_CFR] == 1 && !G.seen[F_FTT], "CFR without TCF");
}
static void g_pps(int q, int page, int block, int frames)
{
    uint8_t f[4];
    f[0] = q ? t30_rev8((uint8_t)(q | 0x80)) : 0; f[1] = (uint8_t)page; f[2] = (uint8_t)block; f[3] = (uint8_t)(frames - 1);
    g_frame(F_PPS | 0x80, f, 4); g_run(400);
}
static void g_sender(int pages)
{
    static const uint8_t dis[4] = { 0x20, 0x02, 0xF0, 0x04 };
    g_new(1, pages); g_up();
    CHECK(!G.seen[F_DCS], "a DCS before the DIS");
    g_frame(F_DIS, dis, 4); g_run(300);
    CHECK(G.seen[F_DCS] == 1 && G.seen[F_TSI] == 1, "DCS");
}
/* the primary channel until the session ends the block, or for so many bits */
static void g_page(long bits)
{
    long i;
    g_ev(T30_EV_PC_UP, 0); g_run(1);
    for (i = 0; i < bits && t30_getbit(G.s) >= 0; i++) { }
}
static void g_ppr(int k)
{
    uint8_t f[32];
    memset(f, 0, sizeof f); f[k >> 3] = (uint8_t)(1 << (k & 7));
    g_frame(F_PPR, f, 32); g_run(300);
}

static void test_v34_by_hand(void)
{
    int i;
    long t;
    /* CTC means nothing here (F.3.4 note 1) */
    g_receiver();
    g_frame(F_CTC | 0x80, g_dcs, 2); g_run(500);
    CHECK(!G.seen[F_CTR], "CTR over V.34");
    /* a page, a frame missing; the CONTROL request once; PPR, the rest, MCF once more on demand */
    g_block(20, 7, 0, 1);
    CHECK(G.ncontrol == 1 && !G.nrates, "CONTROL %d times, rates %d", G.ncontrol, G.nrates);
    g_ev(T30_EV_CC_UP, 14400); g_run(5);
    g_pps(F_EOP, 0, 0, 20);
    CHECK(G.seen[F_PPR] == 1 && G.fif[0] == 0x80 && G.fif[1] == 0 && G.written == 0, "PPR for frame 7");
    g_block(8, 3, 0, 1); g_ev(T30_EV_CC_UP, 14400); g_run(5);
    g_pps(F_EOP, 0, 0, 20);
    CHECK(G.seen[F_MCF] == 1 && G.good == 1 && G.written == 1280, "MCF, %ld octets", G.written);
    g_pps(F_EOP, 0, 0, 20);
    CHECK(G.seen[F_MCF] == 2 && G.good == 1 && G.written == 1280, "MCF again, the page once");
    /* the far end is gone after its last page: its control channel is noise, and that is no failure */
    for (i = 0; i < 6000; i++) t30_cc_put(G.s, 1);
    g_run(5);
    CHECK(t30_ended(G.s) == T30_OK && !G.nretrain, "gone after the last page: %d", t30_ended(G.s));

    /* an eighth of the frames bad: a lower rate is asked for, before the control channel's start */
    g_receiver(); g_block(30, -1, 3, 1); CHECK(!G.nrates, "3 of 30 bad");
    g_receiver(); g_block(30, -1, 5, 1); CHECK(G.nrates == 1 && G.rate == 12000, "5 of 30 bad: %d", G.rate);
    g_receiver(); g_block(30, -1, 20, 0); CHECK(G.nrates == 1 && G.rate == 9600, "20 of 30 bad: %d", G.rate);

    /* the primary channel comes up while our answer is still going out */
    g_new(0, 0); g_up();
    g_frame(F_DCS | 0x80, g_dcs, 4); g_run(10);
    CHECK(!G.seen[F_CFR], "CFR is under way");
    g_block(5, -1, 0, 1); g_ev(T30_EV_CC_UP, 14400); g_run(5);
    g_pps(F_EOP, 0, 0, 5);
    CHECK(G.seen[F_MCF] == 1 && G.good == 1 && G.written == 320, "a block during CFR");

    /* a DCS while the first DIS goes out */
    g_new(0, 0); g_run(10); g_ev(T30_EV_CC_UP, 14400); g_run(100);
    CHECK(!G.seen[F_DIS], "DIS is under way");
    g_frame(F_DCS | 0x80, g_dcs, 4); g_run(300);
    CHECK(G.seen[F_CFR] == 1, "CFR to a DCS that came during DIS");

    /* JPEG after a hole is of no use: nothing behind it is handed on */
    g_new(0, 0); g_up();
    {
        static const uint8_t jpeg[9] = { 0, 0x42, 0xF0, 0x8C, 0x80, 0x80, 0x80, 0x80, 0x08 };
        static const uint8_t eop[1] = { 0x2F };
        g_frame(F_DCS | 0x80, jpeg, 9); g_run(200);
        CHECK(G.seen[F_CFR] == 1 && G.s->page.coding == T30_JPEG, "CFR to JPEG");
        g_block(20, 7, 0, 1); g_ev(T30_EV_CC_UP, 14400); g_run(5);
        g_pps(F_EOP, 0, 0, 20);
        g_frame(F_EOR | 0x80, eop, 1); g_run(300);
        CHECK(G.seen[F_ERR] == 1 && G.good == 0 && G.written == 7 * 64, "JPEG with a hole: %ld octets", G.written);
    }

    /* the control channel goes for 25 s: nobody gives up, and the answer half
     * out is given again; for 31 s: the end */
    g_new(0, 0); g_up();
    g_frame(F_DCS | 0x80, g_dcs, 4); g_run(10);
    g_ev(T30_EV_RETRAIN, 0); g_run(25000);
    CHECK(t30_ended(G.s) == T30_RUNNING && !G.seen[F_CFR], "25 s without a control channel: %d", t30_ended(G.s));
    g_ev(T30_EV_CC_UP, 9600); g_run(200);
    CHECK(G.seen[F_CFR] == 1 && t30_bitrate(G.s) == 9600, "CFR after the retrain");
    g_run(1000); g_ev(T30_EV_RETRAIN, 0); g_run(25000);
    CHECK(t30_ended(G.s) == T30_RUNNING, "25 s, listening");
    g_run(6000);
    CHECK(t30_ended(G.s) == T30_LOST, "31 s: %d", t30_ended(G.s));
    /* a pump that starts anew for ever */
    g_receiver();
    for (i = 0; i < 40 && t30_ended(G.s) == T30_RUNNING; i++) { g_ev(T30_EV_RETRAIN, 0); g_run(500); g_ev(T30_EV_CC_UP, 14400); g_run(500); }
    CHECK(i > 15 && i < 40 && t30_ended(G.s) == T30_LOST, "retrains for ever: %d, ended %d", i, t30_ended(G.s));

    /* the control channel goes just as MCF is out: the far end may have it, and
     * have sent the next block by the time the channel is back. Said once more
     * then, MCF would be taken for that block's. Who did not hear it asks */
    g_receiver();
    g_block(3, -1, 0, 1); g_ev(T30_EV_CC_UP, 14400); g_run(5);
    { static const uint8_t pps[4] = { 0, 0, 0, 2 }; g_frame(F_PPS | 0x80, pps, 4); }
    g_run(58); g_ev(T30_EV_RETRAIN, 0);
    CHECK(G.s->conf && G.written == 192, "a block confirmed");
    g_run(500); i = G.seen[F_MCF]; g_ev(T30_EV_CC_UP, 14400); g_run(1000);
    CHECK(G.seen[F_MCF] == i, "MCF without a command before it");
    g_pps(0, 0, 0, 3);
    CHECK(G.seen[F_MCF] == i + 1 && G.written == 192, "MCF on demand");

    /* an MCF that comes before our PPS is out is not to it */
    g_sender(1); g_frame(F_CFR, g_dcs, 0); g_run(20);
    g_page(10000000); g_ev(T30_EV_PC_DOWN, 0); g_run(5); g_ev(T30_EV_CC_UP, 14400); g_run(10);
    CHECK(!G.seen[F_PPS], "PPS is under way");
    g_frame(F_MCF, g_dcs, 0); g_run(200);
    CHECK(G.seen[F_PPS] == 1 && t30_pages(G.s) == 0 && t30_ended(G.s) == T30_RUNNING, "an MCF from before: %d pages", t30_pages(G.s));
    g_frame(F_MCF, g_dcs, 0); g_run(1000);
    CHECK(t30_pages(G.s) == 1 && t30_ended(G.s) == T30_OK, "its own MCF: %d", t30_ended(G.s));

    /* sending. A block that breaks off: PPS counts all of it, and the page
     * goes on with the next block, not in the middle of this one */
    g_sender(1); raw_n = 70000; g_frame(F_CFR, g_dcs, 0); g_run(20);
    CHECK(G.nprimary == 1, "PRIMARY after CFR");
    g_page(5000); g_ev(T30_EV_RETRAIN, 0); g_run(500); g_ev(T30_EV_CC_UP, 14400); g_run(300);
    CHECK(G.seen[F_PPS] == 1 && G.fif[0] == 0 && G.fif[3] == 255, "PPS-NULL for 256 frames: %d %d", G.fif[0], G.fif[3]);
    /* two PPR: a lower rate, and the control channel anew for it; no CTC */
    g_ppr(3); CHECK(G.nprimary == 2 && !G.nrates, "first PPR");
    g_page(10000000); g_ev(T30_EV_PC_DOWN, 0); g_run(5); g_ev(T30_EV_CC_UP, 14400); g_run(300);
    g_ppr(3);
    CHECK(G.nrates == 1 && G.rate == 12000 && G.nretrain == 1 && G.nprimary == 2 && !G.seen[F_CTC], "second PPR: %d, %d retrains", G.rate, G.nretrain);
    g_ev(T30_EV_RETRAIN, 0); g_run(500); g_ev(T30_EV_CC_UP, 12000); g_run(20);
    CHECK(G.nprimary == 3, "the frames again after it");
    /* the answer begins just before T4 is over: it is waited for */
    g_sender(1);
    t = G.at[F_DCS];
    while (G.now < t + 3300 * 8) g_run(1);
    for (i = 0; i < 16; i++) t30_cc_put(G.s, 0x7E >> (i & 7) & 1);
    for (i = 0; i < 24; i++) t30_cc_put(G.s, 0);        /* a frame of some kind has begun */
    g_run(900);
    CHECK(G.seen[F_DCS] == 1, "DCS again while an answer comes");
    g_run(700);
    CHECK(G.seen[F_DCS] == 2, "DCS again when none came");
    /* DCN: 200 ms for the pump, then silence */
    g_sender(1); g_frame(F_CFR, g_dcs, 0); g_run(20);
    t30_stop(G.s); g_page(100); g_ev(T30_EV_PC_DOWN, 0); g_run(5); g_ev(T30_EV_CC_UP, 14400); g_run(1000);
    CHECK(t30_ended(G.s) == T30_OUR_STOP && G.seen[F_DCN] == 1, "stopped: %d", t30_ended(G.s));
    CHECK(G.silent_at - G.at[F_DCN] >= 190 * 8 && G.silent_at - G.at[F_DCN] < 300 * 8, "DCN, then %ld ms", (G.silent_at - G.at[F_DCN]) / 8);

    /* CI again and again: ANSam a few times only */
    g_new(0, 0); g_run(10); g_ev(T30_EV_NO_V34, 0);
    for (i = 0; i < 3000 && t30_ended(G.s) == T30_RUNNING; i++) {
        g_run(20);
        if (G.line == T30_LINE_SEND) { while (t30_getbit(G.s) >= 0) { } t30_sent(G.s); }
        if (G.line == T30_LINE_LISTEN) t30_rx_ci(G.s);
        if (G.line == T30_LINE_V34) g_ev(T30_EV_NO_V34, 0);
    }
    CHECK(G.v34s == 3 && t30_ended(G.s) == T30_NOT_FAX, "CI for ever: V.8 %d times, ended %d", G.v34s, t30_ended(G.s));
    /* the pump gives up: while it trains, and later */
    g_new(1, 1); g_run(10); g_ev(T30_EV_FAILED, 0); g_run(1);
    CHECK(t30_ended(G.s) == T30_TRAIN_FAILED, "training failed: %d", t30_ended(G.s));
    g_sender(1); g_ev(T30_EV_FAILED, 0); g_run(1);
    CHECK(t30_ended(G.s) == T30_LOST, "failed later: %d", t30_ended(G.s));
    /* a pump that never says anything */
    for (i = 0; i < 2; i++) {
        g_new(i, 1); g_run(200000);
        CHECK(t30_ended(G.s) == (i ? T30_NO_ANSWER : T30_LOST), "a dumb pump: %d", t30_ended(G.s));
    }
    free(G.s); G.s = NULL;
}

static void test_v34_fuzz(int calls)
{
    static const int fcfs[] = { F_DIS, F_CSI, F_NSF, F_DCS, F_TSI, F_CTC, F_CFR, F_FTT, F_CTR, F_EOM, F_MPS, F_EOP, F_PPS,
        F_EOR, F_RR, F_MCF, F_RTN, F_RTP, F_PIN, F_PIP, F_RNR, F_ERR, F_PPR, F_DCN, F_CRP };
    int n, ends[13] = { 0 };
    double worst = 0;
    G.s = malloc(sizeof *G.s);
    for (n = 0; n < calls; n++) {
        t30_pump p = { NULL, g_line, g_v34 };
        int sending = n & 1, style = n >> 1 & 3, i;
        t30_cfg c = sending ? h_sender(1 + (int)rn(5)) : base_cfg(0);
        long now = 0, next = 0;
        c.v34 = 1; c.codings = 127; c.kinds = rn(1u << 16); c.resolutions = 63; c.ended = NULL;
        c.page_begin = NULL; c.write = NULL; c.page_end = g_end;
        G.primary = G.retrain = 0; G.sending = sending; G.good = 0; G.tick = 0;
        CHECK(t30_init(G.s, &c, &p) == 0, "init");
        while (t30_ended(G.s) == T30_RUNNING && now < 2000L * 8000) {
            G.tick = 1; t30_tick(G.s); G.tick = 0;
            now++;
            if (G.s->ccup && now % 5 == 0) (void)t30_cc_get(G.s);
            if (now < next) continue;
            next = now + 80 + (long)rn(rn(4) ? 4000 : style == 3 ? 100000 : 16000);
            if (style == 0 || rn(style == 1 ? 40 : 400) == 0) {
                if (rn(style ? 1 : 6) == 0) { t30_v34_ev e = (t30_v34_ev)(rn(20) ? 1 + rn(4) : rn(6)); t30_v34_event(G.s, e, 2400 * (int)(1 + rn(14))); continue; }
            }
            if (G.s->sg == 1) { t30_v34_event(G.s, T30_EV_CC_UP, 2400 * (int)(1 + rn(14))); continue; }
            if (G.retrain) { G.retrain = 0; if (rn(9)) t30_v34_event(G.s, T30_EV_CC_UP, 2400 * (int)(1 + rn(14))); continue; }
            if (G.primary) {
                G.primary = 0;
                t30_v34_event(G.s, T30_EV_PC_UP, 0);
                for (i = 0; i < 600000 && t30_getbit(G.s) >= 0; i++) { }
                t30_v34_event(G.s, T30_EV_PC_DOWN, 0);
                t30_v34_event(G.s, T30_EV_CC_UP, 2400 * (int)(1 + rn(14)));
                continue;
            }
            if (!sending && G.s->have_dcs && rn(3) == 0) {
                /* a block of a few frames, some of them wrong */
                int f, k, b;
                t30_v34_event(G.s, T30_EV_PC_UP, 0);
                for (f = (int)rn(12); f >= 0; f--) {
                    uint8_t l[300], d[257];
                    int len, ones = 0;
                    d[0] = rn(20) ? (uint8_t)rn(10) : (uint8_t)rnd();
                    for (k = 1; k < 257; k++) d[k] = (uint8_t)rnd();
                    /* t30_put_frame's length is one octet: frames of 64 */
                    len = t30_put_frame(l, 0, sizeof l, 0, f ? 0x60 : 0x61, d, f ? 1 + (int)rn(65) : 0);
                    if (rn(6) == 0) l[1 + rn(5)] ^= 4;
                    for (k = 0; k < 8; k++) t30_putbit_page(G.s, 0x7E >> k & 1);
                    for (i = 1; i < len; i++) for (k = 0; k < 8; k++) {
                        b = l[i] >> k & 1;
                        t30_putbit_page(G.s, b);
                        ones = b ? ones + 1 : 0;
                        if (ones == 5) { t30_putbit_page(G.s, 0); ones = 0; }
                    }
                }
                for (k = 0; k < 8; k++) t30_putbit_page(G.s, 0x7E >> k & 1);
                t30_v34_event(G.s, T30_EV_PC_DOWN, 0);
                t30_v34_event(G.s, T30_EV_CC_UP, 2400 * (int)(1 + rn(14)));
                continue;
            }
            if (rn(10) == 0) { for (i = (int)rn(4000); i > 0; i--) t30_cc_put(G.s, rnd() >> 9 & 1); continue; }
            for (i = rn(4) ? 1 : 2; i > 0; i--) {
                uint8_t f[128];
                int k, len, fcf = fcfs[rn(sizeof fcfs / sizeof *fcfs)];
                for (k = 0; k < 128; k++) f[k] = rn(3) ? (uint8_t)rnd() : 0;
                len = rn(3) ? 32 : (int)rn(126);
                if (rn(6)) {
                    if (sending) fcf = G.s->wait < 2 ? F_DIS : G.s->cmd == F_DCS ? F_CFR : G.s->cmd == F_EOR ? F_ERR : rn(4) ? F_MCF : rn(3) ? F_PPR : F_RNR;
                    else fcf = !G.s->have_dcs ? F_DCS : rn(8) ? F_PPS : F_EOR;
                }
                if (fcf == F_DIS && rn(6)) f[1] |= 0x02;
                if (fcf == F_DCS && rn(4)) { memset(f, 0, 16); f[1] = 0x42; f[2] = 0xF0; f[3] = 4; len = 4; }
                if (fcf == F_PPS && rn(4)) { f[0] = rn(2) ? 0 : t30_rev8(0xF2); f[1] = (uint8_t)rn(3); f[2] = (uint8_t)rn(3); f[3] = (uint8_t)rn(12); }
                g_frame(fcf | (rn(2) ? 0x80 : 0), f, len);
            }
        }
        CHECK(t30_ended(G.s) != T30_RUNNING, "call %d (sending %d, style %d) did not end: st %d wait %d", n, sending, style, G.s->st, G.s->wait);
        if ((double)now / 8000 > worst) worst = (double)now / 8000;
        if (!sending) CHECK(G.good <= t30_pages(G.s), "%ld good pages, %d counted", G.good, t30_pages(G.s));
        ends[t30_ended(G.s)]++;
    }
    printf("  %d calls with anything over V.34: the longest %.0f s; ends", calls, worst);
    for (n = 0; n < 13; n++) printf(" %d", ends[n]);
    printf("\n");
    free(G.s); G.s = NULL;
}

/* A page that the far end cannot take as it is: every coding and shape of a
 * page against every shape and coding of a DIS, with programs that take
 * nothing else, MH only, or all. It goes as the DIS allows, or the call ends
 * for want of a way, and the program is asked for each coding once at most */
enum { ASK_NONE, ASK_MH, ASK_ALL, NASK };
static struct { t30_page doc; int takes, asked; } A;
static int a_next(void *u, t30_page *p, const t30_page *w)
{
    (void)u;
    if (!w) { *p = A.doc; return 1; }
    /* the limit: a session that asks for ever fails, it does not hang */
    if (++A.asked <= 50 && (A.takes == ASK_NONE || (A.takes == ASK_MH && w->coding != T4_MH))) return 0;
    *p = *w;
    return 1;
}
static const struct { int x, y, w[3], bit; } a_shape[] = {
    {  8031,  3850, { 1728, 2048, 2432 },  0 }, {  8031,  7700, { 1728, 2048, 2432 }, 15 },
    {  8031, 15400, { 1728, 2048, 2432 }, 41 }, { 11811, 11811, { 2592, 3072, 3648 }, 42 },
    { 16063, 15400, { 3456, 4096, 4864 }, 43 }, {  7874,  7874, { 1728, 2048, 2432 }, 15 },
    { 15748, 15748, { 3456, 4096, 4864 }, 43 }, {  3937,  3937, {  864, 1024, 1216 }, 98 } };
/* Table 2: may p go to who sent this DIS? */
static int a_allowed(const t30_page *p, const uint8_t *d, int n, int ecm)
{
    int i, k, jpeg = p->coding >= T30_JPEG, most = t30_bit(d, n, 18) ? 2 : t30_bit(d, n, 17) ? 1 : 0;
    for (i = 0; i < 8; i++) if (a_shape[i].x == p->xres && a_shape[i].y == p->yres) break;
    if (i == 8 || (a_shape[i].bit && !t30_bit(d, n, a_shape[i].bit))) return 0;
    for (k = 0; k < 3; k++) if (a_shape[i].w[k] == p->width) break;
    if (k > most) return 0;
    if (jpeg && (a_shape[i].bit == 42 || a_shape[i].bit == 43) && !t30_bit(d, n, 97)) return 0;
    if (jpeg != (i == 7) && (i == 7 || i == 0 || i == 2)) return 0;
    switch ((int)p->coding) {
    case T4_MH:    return 1;
    case T4_MR:    return t30_bit(d, n, 16);
    case T4_MMR:   return ecm && t30_bit(d, n, 31);
    case T30_JBIG: return ecm && t30_bit(d, n, 78) && (!(p->kind & T30_K_L0) || t30_bit(d, n, 79));
    case T30_T43: case T30_T44: return mixed_allowed(p, d, n, ecm);
    default:       return ecm && t30_bit(d, n, 68) && t30_bit(d, n, 15) && (!(p->kind & T30_K_COLOUR) || t30_bit(d, n, 69))
                       && (!(p->kind & T30_K_FULL) || t30_bit(d, n, 73));
    }
}
static void a_set(uint8_t *d, int b) { d[(b - 1) >> 3] |= (uint8_t)(1 << ((b - 1) & 7)); }
static void test_ask(void)
{
    static const struct { int coding; unsigned kind; } pg[] = {
        { T4_MH, 0 }, { T4_MR, 0 }, { T4_MMR, 0 }, { T30_JBIG, 0 }, { T30_JBIG, T30_K_L0 },
        { T30_JPEG, 0 }, { T30_JPEG, T30_K_COLOUR | T30_K_FULL },
        { T30_T43, 0 }, { T30_T43, T30_K_COLOUR | T30_K_PLANES }, { T30_T44, T30_K_COLOUR | T30_K_MMR | T30_K_T43 } };
    /* the codings of a DIS: without ECM, then with it */
    static const int cods[][9] = { { 0 }, { 16 }, { 27 }, { 27, 16, 31 }, { 27, 78 }, { 27, 78, 79 }, { 27, 16, 31, 78 },
        { 27, 16, 31, 78, 79 }, { 27, 16, 68, 69 }, { 27, 16, 31, 68, 78 }, { 27, 16, 31, 68, 69, 73, 78 },
        { 27, 16, 36, 68, 69 }, { 27, 16, 31, 36, 37, 68, 69, 78, 92 }, { 27, 31, 68, 69, 92 }, { 27, 16, 31, 36, 68, 69, 78, 92, 119 } };
    static const int rbit[] = { 15, 41, 42, 43 };
    t30_cfg c = base_cfg(1);
    t30_t *was = malloc(sizeof *was);
    long calls = 0, none = 0;
    int most = 0, cd, sz, rs, cl, i, n, ip, sh, wd, k;
    c.next_page = a_next; c.peek_page = NULL; c.read = raw_read; c.rewind = h_rewind; c.ended = NULL;
    c.codings = 127; c.ecm = 1;
    raw_n = 600;
    h_init(&c);
    while (H.now < 8000 * 5) h_tick();
    memcpy(was, H.s, sizeof *was);
    for (cd = 0; cd < (int)(sizeof cods / sizeof *cods); cd++) for (sz = 0; sz < 3; sz++) for (rs = 0; rs < 16; rs++) for (cl = 0; cl < 2; cl++) {
        uint8_t d[16];
        const int ecm = cods[cd][0] == 27;
        memset(d, 0, sizeof d);
        d[1] = 0x2E; d[2] = 0x70;
        for (i = 0; i < 9; i++) if (cods[cd][i]) a_set(d, cods[cd][i]);
        if (sz) a_set(d, 16 + sz);
        for (i = 0; i < 4; i++) if (rs >> i & 1) a_set(d, rbit[i]);
        if (cl) { a_set(d, 97); a_set(d, 98); }
        n = 15;
        for (i = 2; i < n - 1; i++) d[i] |= 0x80;       /* there is an octet more */
        h_say(F_DIS, d, n);
        for (ip = 0; ip < 10; ip++) for (sh = 0; sh < 8; sh++) for (wd = 0; wd < 3; wd++) for (k = 0; k < NASK; k++) {
            const int jpeg = pg[ip].coding >= (int)T30_JPEG;
            int fits, went;
            if (jpeg ? sh == 0 || sh == 2 : sh == 7 || cl) continue;    /* no such page; or the same again */
            memcpy(H.s, was, sizeof *was);
            /* what the program had not of the page before is no matter */
            if (calls & 1) H.s->no = (uint8_t)rn(128);
            A.doc.width = a_shape[sh].w[wd]; A.doc.xres = a_shape[sh].x; A.doc.yres = a_shape[sh].y;
            A.doc.coding = (t4_coding)pg[ip].coding; A.doc.kind = pg[ip].kind; A.doc.length_mm = 297;
            A.takes = k; A.asked = 0;
            for (i = 0; i < H.nbits; i++) t30_putbit_v21(H.s, H.bits[i]);
            for (i = 0; i < 8000 && !H.s->dcs_n && H.s->why != T30_INCOMPATIBLE; i++) t30_tick(H.s);
            fits = a_allowed(&A.doc, d, n, ecm);
            went = H.s->dcs_n != 0;
            calls++; none += !went;
            if (A.asked > most) most = A.asked;
            CHECK(A.asked <= 6, "coding %d kind %x %dx%d w %d, DIS %d %d %x %d, program %d: asked %d times",
                  pg[ip].coding, pg[ip].kind, a_shape[sh].x, a_shape[sh].y, A.doc.width, cd, sz, rs, cl, k, A.asked);
            CHECK(went == (fits || k != ASK_NONE) && (went || H.s->why == T30_INCOMPATIBLE),
                  "coding %d kind %x %dx%d w %d, DIS %d %d %x %d, program %d: went %d, fits %d, why %d",
                  pg[ip].coding, pg[ip].kind, a_shape[sh].x, a_shape[sh].y, A.doc.width, cd, sz, rs, cl, k, went, fits, H.s->why);
            /* (without ECM MH is wished for before MR) */
            if (fits && (ecm || pg[ip].coding != T4_MR))
                CHECK(!A.asked && t30_same(&H.s->page, &A.doc), "coding %d kind %x w %d, DIS %d %d %x %d: it fits, asked %d times",
                      pg[ip].coding, pg[ip].kind, A.doc.width, cd, sz, rs, cl, A.asked);
            if (went) CHECK(a_allowed(&H.s->page, d, n, ecm) && (k == ASK_ALL || t30_same(&H.s->page, &A.doc) || (k == ASK_MH && H.s->page.coding == T4_MH)),
                  "coding %d kind %x w %d, DIS %d %d %x %d, program %d: went as %d kind %x %dx%d w %d", pg[ip].coding, pg[ip].kind, A.doc.width,
                  cd, sz, rs, cl, k, H.s->page.coding, H.s->page.kind, H.s->page.xres, H.s->page.yres, H.s->page.width);
        }
    }
    free(was);
    printf("  %ld pages against a DIS: %ld had no way, asked %d times at most\n", calls, none, most);
    /* and one of them to its end: JBIG, B4, to who has JBIG and A4 only */
    for (k = 0; k < 2; k++) {
        static const t30_page q = { 2048, 8031, 7700, T30_JBIG, 297, 0, 0, 0 };
        uint8_t d[10] = { 0, 0x2E, 0xF0, 0x84, 0x80, 0x80, 0x80, 0x80, 0x80, 0x20 };
        h_init(&c);
        A.doc = q; A.takes = k ? ASK_MH : ASK_NONE; A.asked = 0;
        while (H.now < 8000 * 5) h_tick();
        h_say(F_DIS, d, 10);
        if (k) CHECK(h_until(-1, 20) && H.s->page.coding == T4_MH && H.s->page.width == 1728, "JBIG goes as MH");
        else h_finish(30, T30_INCOMPATIBLE, "JBIG refused");
    }
}

/* A far end that means harm: frames with a good FCS and any FCF and FIF, of
 * any length, in any state, again and out of order; blocks with any numbers,
 * lengths and counts; the pump's events at any moment. Then nothing more
 * comes. What the program is told is held against what was sent: the frames
 * of the block, or the bits of the page, as they went in */
/* The longest wait is for a V.34 pump that says nothing itself: HOLD_MS twice
 * and a block at 2400 bit/s. For a far end that starts V.34 anew each time
 * and never says a word it is PROGRESS_MS */
enum { Z_END_S = 345, Z_MUTE_S = 1802 };
enum { ZS_GAP = 3, ZS_LISTEN = 5, ZS_TAIL = 6, ZW_REDIS = 1, ZW_CMD = 3, ZW_TCF = 4, ZE_FRAME = 2 };     /* t30.c's */
static struct {
    t30_t *s;
    int v34, sending, tick, sent, want;         /* want: the V.34 pump's job */
    t30_line line; int mode;
    long now;
    int open, ended, good, over, confirms;
    /* with ECM: the last frame of each number that the session took */
    struct { uint32_t serial; int len; uint8_t d[256]; } f[256];
    uint32_t serial, since;     /* since: the last one before this block */
    int k, brief, gap;          /* given to the program: the next number, a short one was, one is missing */
    unsigned codings;
    int count, cmd, eor;        /* of the last PPS; the last command; it is an EOR of this moment */
    int id, was_id;             /* page and block of the last PPS, of the last block given */
    int plan, last, pc, bc, q;  /* the far end's own idea of its block */
    /* without: the page's bits, packed */
    uint8_t bits[40000]; long nbits, given; int pieces;
    uint8_t ring[8][300]; int rlen[8], rk;      /* frames said before */
    uint8_t *doc[2]; int ndoc[2];               /* a page in MH and in MR */
} Z;
static struct { int good, bad, blocks, pages, came[7], went[7]; } ZT;

static void z_line(void *u, t30_line what, fp_mode m, int sh)
{
    (void)u; (void)sh;
    CHECK(Z.tick && !Z.ended, "line %d in the tick %d, ended %d", what, Z.tick, Z.ended);
    Z.line = what; Z.mode = m; Z.sent = 0; Z.want = what == T30_LINE_V34 ? 9 : 0;
}
static void z_v34(void *u, t30_v34 what, int arg)
{
    (void)u; (void)arg;
    CHECK(Z.tick && !Z.ended, "a request in the tick %d, ended %d", Z.tick, Z.ended);
    if (what != T30_V34_RATES) Z.want = 1 + (int)what;
}
static void z_begin(void *u, const t30_page *p)
{
    (void)u;
    CHECK(p->coding == T4_MH || Z.codings >> p->coding & 1u, "a page in coding %d, of %x", p->coding, Z.codings);
    ZT.came[p->coding]++;
    CHECK(!Z.open && !Z.ended, "page_begin: open %d, ended %d", Z.open, Z.ended);
    Z.open = 1;
    Z.k = Z.brief = Z.gap = 0;
    Z.nbits = Z.given = 0; Z.pieces = 0;
}
static void z_write(void *u, const uint8_t *b, int n)
{
    int k = Z.k;
    (void)u;
    CHECK(Z.open && !Z.ended && n > 0, "write: open %d, ended %d, %d octets", Z.open, Z.ended, n);
    if (rn(5000) == 0) t30_stop(Z.s);
    if (!Z.s->ecm) {
        if (Z.pieces > 1) return;       /* never good */
        CHECK((Z.given + n) * 8 <= Z.nbits + 7 && !memcmp(b, Z.bits + Z.given, (size_t)n), "other bits than were sent");
        Z.given += n;
        return;
    }
    while (k < 256 && !(Z.f[k].serial > Z.since && Z.f[k].len == n && !memcmp(Z.f[k].d, b, (size_t)n))) k++;
    CHECK(k < 256, "%d octets after frame %d that no frame had", n, Z.k - 1);
    if (k != Z.k || Z.brief) Z.gap = 1;
    if (n < (Z.s->is64 ? 64 : 256)) Z.brief = 1;
    Z.k = k + 1;
}
static void z_block(void)               /* a block was given: all of it? */
{
    if (Z.k < Z.count || Z.cmd != F_PPS) Z.gap = 1;
}
static void z_end(void *u, int good, long rows, long bad)
{
    (void)u; (void)rows; (void)bad;
    CHECK(Z.open && !Z.ended, "page_end: open %d, ended %d", Z.open, Z.ended);
    if (good && Z.s->ecm) {
        z_block();
        CHECK(!Z.gap, "good, but a frame is missing: %d given of %d", Z.k, Z.count);
    } else if (good) CHECK(Z.pieces == 1 && Z.given > 0, "good in %d pieces, %ld octets", Z.pieces, Z.given);
    Z.open = 0;
    Z.good += good;
    if (good) ZT.good++; else ZT.bad++;
}
static void z_ended(void *u, t30_end why)
{
    (void)u; (void)why;
    CHECK(!Z.ended && !Z.open, "ended: %d before, open %d", Z.ended, Z.open);
    Z.ended++;
}
static int z_read(void *u, uint8_t *b, int max)
{
    CHECK(!Z.ended && max > 0, "read after the end");
    return raw_read(u, b, max);
}

/* one sample; what the session says goes out at once */
static void z_tick(void)
{
    int i, eor = Z.eor && Z.s->st != ZS_GAP && Z.s->st != ZS_TAIL;
    Z.tick = 1; t30_tick(Z.s); Z.tick = 0;
    Z.now++;
    Z.eor = 0;
    if (Z.k) {                          /* the next one is the far end's next block */
        z_block();
        if (Z.cmd == F_PPS) {           /* our MCF was lost: not twice to the program */
            CHECK(Z.id != Z.was_id, "page %d, block %d given twice", Z.id >> 8, Z.id & 255);
            Z.was_id = Z.id;
        }
        ZT.blocks++;
        Z.since = Z.serial;
        Z.k = Z.brief = 0;
        Z.plan = 0;
        if (Z.q) { Z.pc++; Z.bc = 0; } else Z.bc++;
    } else if (Z.was_id >= 0 && Z.s->conf && (Z.s->cpc << 8 | Z.s->cbc) != Z.was_id)
        Z.was_id = -1;                  /* behind a hole nothing is given of a block, but it is the last one now */
    if (eor && Z.s->resp == F_ERR && (Z.s->st == ZS_GAP || Z.s->st == ZS_TAIL) && Z.serial > Z.since) {   /* a block given up of which it did not know the size */
        Z.gap = 1;
        Z.since = Z.serial;
    }
    if (Z.line == T30_LINE_SEND && !Z.sent)
        for (i = 0; i < 4000; i++) if (t30_getbit(Z.s) < 0) { Z.sent = 1; t30_sent(Z.s); break; }
    if (Z.line == T30_LINE_V34) for (i = 0; i < 4; i++) (void)t30_cc_get(Z.s);
}
static void z_run(long n) { while (n-- > 0 && !Z.ended) z_tick(); }

/* the V.34 pump does what it was asked for */
static void z_pump(void)
{
    int i, want = Z.want;
    Z.want = 0;
    if (!want || Z.line != T30_LINE_V34) return;
    if (want == 9 && rn(5) == 0) { t30_v34_event(Z.s, T30_EV_NO_V34, (int)rn(2)); return; }
    if (want == 1 + T30_V34_PRIMARY) {
        t30_v34_event(Z.s, T30_EV_PC_UP, 0);
        for (i = 0; i < 700000 && t30_getbit(Z.s) >= 0; i++) { }
        t30_v34_event(Z.s, T30_EV_PC_DOWN, 0);
        if (rn(2)) z_tick();
    }
    t30_v34_event(Z.s, T30_EV_CC_UP, 2400 * (1 + (int)rn(14)));
}

/* the session takes page bits now */
static int z_page_on(void) { return Z.s->st == ZS_LISTEN && Z.s->pst == FP_RX_DATA && Z.s->wait == ZW_CMD; }

static void z_state(fp_mode m, fp_rxstate st)
{
    int was = Z.s->pst;
    t30_rx_state(Z.s, m, st);
    if (Z.s->pst != was && z_page_on()) Z.pieces++;
}

static void z_bit(int page, int b)
{
    if (page) {
        if (z_page_on() && !Z.s->ecm && Z.pieces == 1 && Z.nbits < (long)sizeof Z.bits * 8) {
            uint8_t *o = Z.bits + (Z.nbits >> 3);
            if (!(Z.nbits & 7)) *o = 0;
            *o = (uint8_t)(*o | b << (Z.nbits & 7));
            Z.nbits++;
        }
        t30_putbit_page(Z.s, b);
    } else if (Z.line == T30_LINE_V34) t30_cc_put(Z.s, b);
    else t30_putbit_v21(Z.s, b);
}
static void z_octets(int page, const uint8_t *o, int n, int stuff)
{
    int i, k, ones = 0;
    for (i = 0; i < n; i++) for (k = 0; k < 8; k++) {
        int b = o[i] >> k & 1;
        z_bit(page, b);
        ones = b && stuff ? ones + 1 : 0;
        if (ones == 5) { z_bit(page, 0); ones = 0; }
    }
}
/* o has room for the FCS */
static void z_frame(int page, uint8_t *o, int n)
{
    static const uint8_t flags[3] = { 0x7E, 0x7E, 0x7E };
    int f = ~v42_fcs16(V42_FCS16_INIT, o, (size_t)n) & 0xFFFF;
    o[n] = (uint8_t)f; o[n+1] = (uint8_t)(f >> 8);
    z_octets(page, flags, page ? 1 : 3, 0);
    z_octets(page, o, n + 2, 1);
    z_octets(page, flags, 1, 0);
}

/* a frame of the page: the session takes the last good one of a number */
static void z_fcd(int no, int len)
{
    uint8_t o[300];
    int i, fs = Z.s->is64 ? 64 : 256, takes = z_page_on() && Z.s->ecm;
    o[0] = 0xFF; o[1] = rn(200) ? W_CTL : (uint8_t)rnd(); o[2] = W_FCD; o[3] = (uint8_t)no;
    for (i = 0; i < len; i++) o[4 + i] = (uint8_t)rnd();
    if (takes && len >= 1 && len <= fs && (o[1] & 0xEF) == W_CTL) {
        Z.f[o[3]].serial = ++Z.serial;
        Z.f[o[3]].len = len;
        memcpy(Z.f[o[3]].d, o + 4, (size_t)len);
    }
    z_frame(1, o, 4 + len);
}

/* a page's signal begins and ends */
static void z_signal(int on)
{
    if (Z.line == T30_LINE_V34) {
        t30_v34_event(Z.s, on ? T30_EV_PC_UP : T30_EV_PC_DOWN, 0);
        if (on) return;
        if (rn(3)) z_tick();
        if (rn(20)) { t30_v34_event(Z.s, T30_EV_CC_UP, 2400 * (1 + (int)rn(14))); Z.want = 0; }
        return;
    }
    if (on) {
        if (rn(30)) z_state((fp_mode)Z.mode, FP_RX_TRAIN);
        if (rn(30) == 0) z_run(rn(3000));
        z_state((fp_mode)Z.mode, FP_RX_DATA);
    } else z_state((fp_mode)Z.mode, FP_RX_LOST);
}

static void z_block_out(void)
{
    int fs = Z.s->is64 ? 64 : 256, i, back = rn(8) == 0, rough = rn(3) == 0;
    if (!Z.plan) {
        Z.plan = rn(12) ? 1 + (int)rn(12) : 256;
        Z.last = rn(3) ? 1 + (int)rn((uint32_t)fs) : fs;
        if (Z.plan == 256 && rn(2)) Z.last = fs;
    }
    z_signal(1);
    for (i = 0; i < Z.plan; i++) {
        int no = back ? Z.plan - 1 - i : i;
        if ((Z.s->map[no >> 3] >> (no & 7) & 1) && rn(4)) continue;
        if (rough && rn(12) == 0) continue;
        if (rough && rn(12) == 0) { int any = (int)rn(256); z_fcd(any, (int)rn(280)); }
        z_fcd(no, no == Z.plan - 1 ? Z.last : fs);
        if (rough && rn(12) == 0) { int any = (int)rn((uint32_t)Z.plan); z_fcd(any, rn(2) ? fs : (int)rn(280)); }
    }
    for (i = (int)rn(5); i > 0; i--) { uint8_t o[8] = { 0xFF, W_CTL, W_RCP }; z_frame(1, o, 3); }
    if (rn(20) == 0) z_run(rn(4000));
    z_signal(0);
}

/* a page without ECM, some bits of it wrong */
static void z_rows_out(void)
{
    int mr = Z.s->page.coding == T4_MR, from = 0, i, n = Z.ndoc[mr], wrong = rn(3) == 0, k;
    if (rn(6) == 0) n = (int)rn((uint32_t)n);
    if (rn(20) == 0) from = (int)rn((uint32_t)n + 1);
    z_signal(1);
    for (i = from; i < n; i++) for (k = 0; k < 8; k++) {
        int b = Z.doc[mr][i] >> k & 1;
        if (wrong && rn(3000) == 0) b ^= 1;
        z_bit(1, b);
    }
    if (rn(20)) z_signal(0);
}

static void z_tcf(void)
{
    int i, n = t30_rate(Z.s->mode) * 3 / 2;
    z_signal(1);
    for (i = 0; i < n; i++) z_bit(1, rn(100000) == 0);
    z_signal(0);
}

/* the bits of grey and colour, most of them as they belong together; the length */
static int z_colour(uint8_t *f, int dis)
{
    static const int bits[] = { 16, 31, 36, 37, 42, 43, 69, 71, 73, 74, 75, 78, 79, 95, 97, 98, 119 };
    const uint32_t what = rn(4);        /* a DCS: JPEG, T.43, T.44, JBIG */
    int i;
    a_set(f, 15);
    if (dis || what == 0 || what == 2) a_set(f, 68);
    if (dis ? rn(2) : what == 1) a_set(f, 36);
    if (dis ? rn(2) : what == 2) { a_set(f, 92); a_set(f, 69); }
    if (!dis && what == 3) a_set(f, 78);
    for (i = 0; i < (int)(sizeof bits / sizeof *bits); i++) if (rn(dis ? 2 : 8) == 0) a_set(f, bits[i]);
    if (rn(20) == 0) a_set(f, 93 + (int)rn(2));
    for (i = 2; i < 14; i++) f[i] |= 0x80;
    return 15;
}

/* what would be right just now, FIF in f; its length */
static int z_right(uint8_t *f, int *fcf)
{
    static const int post[] = { F_MCF, F_MCF, F_MCF, F_RTP, F_RTN, F_PIP, F_PIN };
    const t30_t *s = Z.s;
    int i;
    memset(f, 0, 32);
    if (Z.sending) {
        if (s->wait <= ZW_REDIS) {
            *fcf = F_DIS;
            f[1] = 0x2E; f[2] = 0xF0; f[3] = rn(3) ? 4 : 0; f[0] = rn(2) ? 0x20 : 0;
            return rn(2) ? 4 : z_colour(f, 1);
        }
        *fcf = s->cmd == F_DCS ? (rn(5) ? F_CFR : F_FTT) : s->cmd == F_CTC ? F_CTR : s->cmd == F_EOR ? F_ERR : post[rn(7)];
        if (s->cmd == F_PPS && rn(3) == 0) {
            *fcf = rn(6) ? F_PPR : F_RNR;
            for (i = 0; i < 32; i++) f[i] = (uint8_t)(rn(3) ? 0 : rnd() & rnd());
            return *fcf == F_PPR ? 32 : 0;
        }
        return 0;
    }
    if (!s->have_dcs || rn(40) == 0) {
        *fcf = F_DCS;
        do f[1] = (uint8_t)(0x02 | rn(16) << 2); while (t30_get_rate(f) == FP_NONE);
        if (rn(3) == 0) f[1] |= 0x80;
        if (s->sg) f[1] = 0x02;
        f[2] = 0x70;
        if (s->sg || rn(2)) { f[2] = 0xF0; f[3] = rn(2) ? 0x04 : 0x0C; }
        return !(f[3] & 4) || rn(2) ? 4 : z_colour(f, 0);
    }
    if (s->ecm) {
        static const int q[] = { F_EOP, F_MPS, F_EOM };
        *fcf = rn(12) ? F_PPS : F_EOR;
        Z.q = rn(3) ? 0 : q[rn(3)];
        f[0] = Z.q ? t30_rev8((uint8_t)(Z.q | 0x80)) : 0;
        if (*fcf == F_EOR) return 1;
        f[1] = (uint8_t)Z.pc; f[2] = (uint8_t)Z.bc; f[3] = (uint8_t)(Z.plan ? Z.plan - 1 : 0);
        return 4;
    }
    *fcf = rn(2) ? F_MPS : rn(2) ? F_EOM : F_EOP;
    return 0;
}

/* a frame on V.21 or the control channel */
static void z_say(void)
{
    static const int fcfs[] = { F_DIS, F_CSI, F_NSF, F_DCS, F_TSI, F_CTC, F_CFR, F_FTT, F_CTR, F_EOM, F_MPS, F_EOP, F_EOS,
        F_PEOM, F_PMPS, F_PEOP, F_PPS, F_EOR, F_RR, F_MCF, F_RTN, F_RTP, F_PIN, F_PIP, F_RNR, F_ERR, F_PPR, F_DCN, F_CRP };
    uint8_t o[300];
    int i, n, fcf, how = (int)rn(20), heard;
    if (how == 0 && Z.rlen[i = (int)rn(8)]) { n = Z.rlen[i]; memcpy(o, Z.ring[i], (size_t)n); }
    else {
        n = 3 + z_right(o + 3, &fcf);
        if (how == 1) {                 /* anything at all; DCN ends it, so seldom */
            do fcf = rn(3) ? fcfs[rn(sizeof fcfs / sizeof *fcfs)] : (int)rn(128); while (fcf == F_DCN && rn(20));
            n = 3 + (int)rn(rn(3) ? 40 : 290);
            for (i = 3; i < n; i++) o[i] = (uint8_t)(rn(3) ? rnd() : 0);
        }
        o[0] = 0xFF; o[1] = rn(2) ? W_CTL : W_CTL | 0x10; o[2] = t30_rev8((uint8_t)(fcf | (rn(2) ? 0x80 : 0)));
        if (how == 2) n = 3 + (int)rn((uint32_t)n - 2);
        if (how == 3) { int m = n + (int)rn(290 - (uint32_t)n); while (n < m) o[n++] = (uint8_t)rnd(); }
        if (how == 4 && n > 3) for (i = 1 + (int)rn(4); i > 0; i--) { uint8_t *at = o + 3 + rn((uint32_t)n - 3); *at = (uint8_t)rnd(); }
        if (how == 5 && n > 3) { uint8_t *at = o + 3 + rn((uint32_t)n - 3); *at ^= (uint8_t)(1 << rn(8)); }
        if (how == 6 && rn(4) == 0) { uint8_t *at = o + rn(3); *at ^= (uint8_t)(1 << rn(8)); }
        Z.rk = (Z.rk + 1) & 7;
        Z.rlen[Z.rk] = n; memcpy(Z.ring[Z.rk], o, (size_t)n);
    }
    fcf = n >= 3 ? t30_rev8(o[2]) & 0x7F : 0;
    /* the session has one place for a frame until its tick */
    heard = (!(Z.s->ev & ZE_FRAME) || Z.line == T30_LINE_V34) && n <= T30_V21_MAX - 2 && o[0] == 0xFF && (o[1] & 0xEF) == W_CTL;
    if (heard && fcf == F_PPS && n >= 7 && t30_q(o[3]) >= 0) { Z.count = o[6] + 1; Z.id = o[4] << 8 | o[5]; Z.cmd = fcf; }
    if (fcf == F_DCS || fcf == F_EOR) Z.was_id = -1;        /* the counters may begin again */
    if (heard && fcf == F_EOR && n >= 4 && t30_q(o[3]) >= 0) { Z.cmd = fcf; Z.eor = 1; }
    if (fcf == F_MCF || fcf == F_RTP || fcf == F_PIP) Z.confirms++;
    z_frame(0, o, n);
    if (rn(8)) z_tick();
    if (Z.line != T30_LINE_V34 && rn(3)) z_state(FP_V21, FP_RX_LOST);
}

/* the pump says anything */
static void z_event(void)
{
    const uint32_t what = rn(6);
    int i, a = (int)rn(12), b = (int)rn(14);    /* one draw after the other: the compilers differ inside a call */
    switch (what) {
    case 0: t30_rx_missed(Z.s); break;
    case 1: t30_rx_ci(Z.s); break;
    case 2: t30_sent(Z.s); break;
    case 3: z_state(a < 9 ? (fp_mode)Z.mode : (fp_mode)rn(10), (fp_rxstate)(b % 5)); break;
    case 4: t30_v34_event(Z.s, a ? (t30_v34_ev)(T30_EV_CC_UP + rn(4)) : (t30_v34_ev)rn(6), 2400 * (1 + b)); break;
    default: for (i = (int)rn(3000); i > 0; i--) z_bit(a & 1, rnd() >> 9 & 1);
    }
    if (rn(2)) z_tick();
}

static void z_act(void)
{
    uint32_t r = rn(100);
    const t30_t *s = Z.s;
    if (r < 5) z_event();
    else if (Z.want && r < 90) z_pump();
    else if (!Z.sending && s->st == ZS_LISTEN && s->wait == ZW_TCF && r < 92) z_tcf();
    else if (!Z.sending && s->st == ZS_LISTEN && s->wait == ZW_CMD && s->have_dcs && s->carrier <= 1 && r < (s->carrier ? 30 : 90)) {
        if (s->ecm) z_block_out(); else z_rows_out();
    } else z_say();
}

/* our pages: MH, or grey and colour of every kind */
static t30_page z_page;
static int z_next(void *u, t30_page *p, const t30_page *w)
{
    static const t30_page mh = { 1728, 8031, 3850, T4_MH, 297, 0, 0, 0 };
    int *left = u;
    if (w && rn(8) == 0) return 0;
    if (!w && (*left)-- <= 0) return 0;
    if (!w) {
        z_page = mh;
        if (rn(2)) {
            z_page.xres = z_page.yres = 7874;
            z_page.coding = (t4_coding)(T30_JPEG + rn(3)); z_page.kind = rn(1u << 16);
        }
    }
    *p = w ? *w : z_page; raw_pos = 0;
    ZT.went[p->coding]++;
    return 1;
}

static void test_hostile(int calls)
{
    static const page_t pages[2] = { { { 1728, 8031, 3850, T4_MH, 297, 0, 0, 0 }, 30, 5, 20 }, { { 1728, 8031, 3850, T4_MR, 297, 0, 0, 0 }, 30, 6, 20 } };
    t30_t *s = malloc(sizeof *s);
    int n, i, ends[13] = { 0 };
    long worst = 0;
    uint8_t *doc[2];
    int ndoc[2];
    for (i = 0; i < 2; i++) ndoc[i] = coded(&pages[i], &pages[i].p, &doc[i]);
    memset(&ZT, 0, sizeof ZT);
    for (n = 0; n < calls; n++) {
        t30_pump p = { NULL, z_line, z_v34 };
        int sending = n & 1, steps = 1 + (int)rn(rn(3) ? 60 : 400), how, mute;
        t30_cfg c = sending ? h_sender(1 + (int)rn(6)) : base_cfg(0);
        long quiet;
        memset(&Z, 0, sizeof Z);
        memset(s, 0xA5, sizeof *s);
        Z.s = s; Z.was_id = -1;
        for (i = 0; i < 2; i++) { Z.doc[i] = doc[i]; Z.ndoc[i] = ndoc[i]; }
        Z.sending = sending;
        c.v34 = n >> 1 & 1;
        c.ecm = c.v34 || rn(3) ? 1 + (int)rn(2) : 0;
        c.codings = rn(4) ? 127 : 1u | rn(128); c.kinds = rn(1u << 16); c.resolutions = 63; c.ended = z_ended;
        Z.codings = c.codings;
        if (sending) { c.next_page = z_next; c.read = z_read; raw_n = 1 + (int)rn(rn(5) ? 3000 : sizeof raw_doc); }
        else { c.page_begin = z_begin; c.write = z_write; c.page_end = z_end; }
        CHECK(t30_init(s, &c, &p) == 0, "init");
        for (i = 0; i < steps && !Z.ended; i++) {
            z_run(rn(4) ? rn(1200) : rn(30) ? rn(20) : rn(60000));
            if (rn(1000) == 0) t30_stop(s);
            z_act();
        }
        /* Nothing more comes. The pumps know that no signal is there: V.34's
         * gives up, or goes on trying, or says nothing itself */
        how = (int)rn(3);
        mute = how == 1 && Z.line == T30_LINE_V34;
        if (Z.line != T30_LINE_V34) { z_state((fp_mode)Z.mode, FP_RX_LOST); z_state(FP_V21, FP_RX_LOST); }
        else if (how == 0) t30_v34_event(s, T30_EV_FAILED, 0);
        else if (how == 1) t30_v34_event(s, T30_EV_RETRAIN, 0);
        for (quiet = Z.now; !Z.ended && Z.now - quiet < 8000L * 3600; ) {
            z_tick();
            if (Z.line == T30_LINE_V34 && how == 1) { if (Z.want && !(Z.now & 1023)) z_pump(); z_bit(0, 1); }
        }
        quiet = Z.now - quiet;
        CHECK(Z.ended && quiet < 8000L * (mute ? Z_MUTE_S : Z_END_S), "call %d (sending %d, V.34 %d, %d) goes on %ld s after the far end: st %d wait %d job %d",
              n, sending, c.v34, how, quiet / 8000, s->st, s->wait, s->job);
        if (!mute && quiet > worst) worst = quiet;
        CHECK(!Z.open, "call %d: a page without its end", n);
        if (sending) CHECK(t30_pages(s) <= Z.confirms, "call %d: %d pages, %d confirmed", n, t30_pages(s), Z.confirms);
        else CHECK(t30_pages(s) == Z.good, "call %d: %d pages, %d good", n, t30_pages(s), Z.good);
        ZT.pages += sending ? t30_pages(s) : 0;
        ends[t30_ended(s)]++;
        /* and whatever comes now changes nothing */
        for (i = 0; i < 6; i++) { z_say(); z_event(); z_tick(); }
        CHECK(Z.ended == 1, "call %d ended %d times", n, Z.ended);
    }
    CHECK(ZT.good > calls / 20 && ZT.pages > calls / 20 && ZT.blocks > calls / 20, "they got nowhere: %d and %d pages, %d blocks", ZT.good, ZT.pages, ZT.blocks);
    printf("  %d hostile calls: %d pages good, %d not, %d blocks, %d pages sent; over %ld s after the last word at most; ends",
           calls, ZT.good, ZT.bad, ZT.blocks, ZT.pages, worst / 8000);
    for (i = 0; i < 13; i++) printf(" %d", ends[i]);
    printf("\n  pages begun, by coding:");
    for (i = 0; i < 7; i++) { printf(" %d", ZT.came[i]); CHECK(calls < 1000 || (ZT.came[i] && ZT.went[i]), "no page in coding %d", i); }
    printf("; given to send:");
    for (i = 0; i < 7; i++) printf(" %d", ZT.went[i]);
    printf("\n");
    Z.s = NULL;
    free(s); free(doc[0]); free(doc[1]);
}

/* each case from its own seed, so that it is the same alone */
/* ------------------------------------------------------------ pages given up */

static const uint8_t gu_ecm[4] = { 0, 0x06, 0xF0, 0x04 }, gu_plain[3] = { 0, 0x06, 0x70 };
static void gu_dcs(int ecm)
{
    if (ecm) h_cmd(F_DCS, gu_ecm, 4); else h_cmd(F_DCS, gu_plain, 3);
    memset(H.bits, 0, 14400); H.nbits = 14400; h_signal();
    CHECK(h_until(F_CFR, 5), "CFR");
}
/* a page or block of three frames, whole or with the middle one gone */
static int gu_block(int whole, int q, int page, int block)
{
    h_flags(20); h_fcd(0, 256); if (whole) h_fcd(1, 256); h_fcd(2, 256); h_rcp(); h_signal();
    return h_post(F_PPS, q, page, block, 3) == (whole ? F_MCF : F_PPR);
}
static int gu_rows(int whole, int q)
{
    if (!whole) { h_rows(30, 0); h_signal(); }
    h_rows(30, 1); h_signal();
    return h_post(q, 0, 0, 0, 1) == (whole ? F_MCF : F_RTN);
}
/* what page_begin was told, a digit each; how many were good; the call's end */
static void gu_is(const char *again, int good, int why, const char *name)
{
    char got[17];
    int i;
    for (i = 0; i < H.begun && i < 16; i++) got[i] = (char)('0' + H.again[i]);
    got[i] = 0;
    CHECK(!strcmp(got, again), "%s: pages %s, not %s", name, got, again);
    CHECK(H.got_good == good && H.got_any == H.begun && t30_pages(H.s) == good, "%s: %d good of %d", name, H.got_good, H.got_any);
    h_cmd(F_DCN, NULL, 0); h_finish(3, why, name);
}
static void test_given_up(void)
{
    static const struct { int bad, fit, slip, ppr, rate; } sp[] = {
        /* (the sender takes a step of its own at the second PPR) */
        { 14400, 0, 0, 2, 12000 }, { 14400, 12000, 0, 1, 12000 }, { 0, 0, 1, 1, 28800 } };
    int i;
    /* EOR-MPS: the next page is another one, and the call is not whole */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(0, F_MPS, 0, 0) && h_post(F_EOR, F_MPS, 0, 0, 1) == F_ERR, "EOR-MPS");
    CHECK(h_post(F_EOR, F_MPS, 0, 0, 1) == F_ERR, "EOR-MPS again");
    CHECK(gu_block(1, F_MPS, 1, 0) && gu_block(1, F_EOP, 2, 0), "pages 2 and 3");
    gu_is("000", 2, T30_PAGE_LOST, "EOR-MPS");
    /* a training in between changes nothing */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(0, F_MPS, 0, 0) && h_post(F_EOR, F_MPS, 0, 0, 1) == F_ERR, "EOR-MPS");
    gu_dcs(1);
    CHECK(gu_block(1, F_EOP, 1, 0), "page 2");
    gu_is("00", 1, T30_PAGE_LOST, "EOR-MPS, DCS");
    /* EOR-NULL: a block is given up, the page's rest is there */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(0, 0, 0, 0) && h_post(F_EOR, 0, 0, 0, 1) == F_ERR, "EOR-NULL");
    CHECK(gu_block(1, F_MPS, 0, 1) && gu_block(1, F_EOP, 1, 0), "the rest, and page 2");
    gu_is("00", 1, T30_PAGE_LOST, "EOR-NULL");
    /* a page with a block confirmed, then given up */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, 0, 0, 0) && gu_block(0, F_MPS, 0, 1) && h_post(F_EOR, F_MPS, 0, 0, 1) == F_ERR, "PPS-NULL, EOR-MPS");
    CHECK(gu_block(1, F_EOP, 1, 0), "page 2");
    gu_is("00", 1, T30_PAGE_LOST, "PPS-NULL, EOR-MPS");
    /* the document's last page: the call's end says it, as before */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, F_MPS, 0, 0) && gu_block(0, F_EOP, 1, 0) && h_post(F_EOR, F_EOP, 0, 0, 1) == F_ERR, "EOR-EOP");
    gu_is("00", 1, T30_PAGE_REJECTED, "EOR-EOP");
    /* left half way with a DCS: the page counter tells what comes */
    for (i = 0; i < 2; i++) {
        h_receiver(1, gu_ecm, 4);
        CHECK(gu_block(1, F_MPS, 0, 0) && gu_block(1, 0, 1, 0), "page 1, and a block of page 2");
        gu_dcs(1);
        CHECK(gu_block(1, F_EOP, 1 + i, 0), "page %d", 2 + i);
        gu_is(i ? "000" : "001", 2, i ? T30_PAGE_LOST : T30_OK, i ? "left for the next" : "left and begun again");
    }
    /* and when no counter does, nobody knows */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, 0, 0, 0), "a block");
    gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "a page without ECM");
    gu_is("02", 1, T30_PAGE_LOST, "left, then without ECM");
    /* a number left out is a page we never heard of; one that begins again is not */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, F_MPS, 0, 0) && gu_block(1, F_EOP, 2, 0), "pages 1 and 3");
    gu_is("00", 2, T30_PAGE_LOST, "page 2 never came");
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, F_MPS, 0, 0) && gu_block(1, F_MPS, 1, 0) && gu_block(1, F_EOP, 0, 0), "0, 1, 0");
    gu_is("000", 3, T30_OK, "counting from 0 again");
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, F_MPS, 255, 0) && gu_block(1, F_EOP, 0, 0), "255, 0");
    gu_is("00", 2, T30_OK, "page 256");

    /* a block's number left out, or a page's in the middle of one: a sender
     * that took an answer for another block's. What is there is not whole */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, 0, 0, 0) && gu_block(1, F_MPS, 0, 2) && gu_block(1, F_EOP, 1, 0), "blocks 0 and 2, page 2");
    gu_is("00", 1, T30_PAGE_LOST, "block 1 never came");
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, F_MPS, 0, 0) && gu_block(1, F_EOP, 1, 1), "page 2 from its second block");
    gu_is("00", 1, T30_PAGE_REJECTED, "block 0 never came");
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, 0, 0, 0) && gu_block(1, 0, 1, 0) && gu_block(1, F_EOP, 1, 1), "a block of page 1, then page 2");
    gu_is("00", 1, T30_PAGE_LOST, "the rest of page 1 never came");
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, 0, 0, 255) && gu_block(1, F_EOP, 0, 0), "block 255, 0");
    gu_is("0", 1, T30_OK, "block 256");
    /* the last block once more is no other */
    h_receiver(1, gu_ecm, 4);
    CHECK(gu_block(1, F_EOP, 0, 0) && gu_block(1, F_EOP, 0, 0) && H.ndata == 3 * 256, "a page twice");
    gu_is("0", 1, T30_OK, "a page twice");

    /* without ECM: refused with more to come, it may be that page or the next */
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(0, F_MPS), "RTN"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "the next");
    gu_is("02", 1, T30_PAGE_LOST, "RTN to MPS");
    /* refused when it was the last: only that page can come, twice even */
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(1, F_MPS) && gu_rows(0, F_EOP), "MCF, RTN"); gu_dcs(0);
    CHECK(gu_rows(0, F_EOP), "RTN again"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "MCF");
    gu_is("0011", 2, T30_OK, "RTN to EOP");
    /* a page of which nothing was heard is refused as well, begun or not */
    h_receiver(0, gu_plain, 3);
    CHECK(h_post(F_MPS, 0, 0, 0, 1) == F_RTN, "nothing heard"); gu_dcs(0);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN, "nothing again"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "MCF");
    gu_is("0", 1, T30_PAGE_LOST, "two pages unheard");
    /* such a page was never begun: when it comes it is a new one, and never
     * takes the place of the one before it */
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(1, F_MPS), "MCF"); gu_dcs(0);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN, "the last one unheard"); gu_dcs(0);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN, "and again"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "MCF");
    gu_is("00", 2, T30_OK, "good, then the last one unheard");
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(1, F_MPS), "MCF"); gu_dcs(0);
    CHECK(h_post(F_MPS, 0, 0, 0, 1) == F_RTN, "one unheard"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "MCF");
    gu_is("00", 2, T30_PAGE_LOST, "good, then one unheard");
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(0, F_MPS), "RTN"); gu_dcs(0);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN, "the last one unheard"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "MCF");
    gu_is("00", 1, T30_PAGE_LOST, "refused, then the last one unheard");
    /* begun once, then not heard at all, then there: nothing is missing */
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(1, F_MPS) && gu_rows(0, F_EOP), "MCF, RTN"); gu_dcs(0);
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN, "unheard"); gu_dcs(0);
    CHECK(gu_rows(1, F_EOP), "MCF");
    gu_is("001", 2, T30_OK, "the last one refused, unheard, good");
    h_receiver(0, gu_plain, 3);
    CHECK(gu_rows(0, F_EOP), "RTN");
    gu_is("0", 0, T30_PAGE_REJECTED, "RTN, and gone");

    /* the rate, when next to no frame is good: three blocks reach a rate that
     * works; the pump knows a better one; a slip is one step only */
    for (i = 0; i < 3; i++) {
        v34_new(); add_page(1728, 8031, 7700, T4_MMR, 1200, 60); std_page();
        C.bad34 = sp[i].bad; C.fit34 = sp[i].fit; C.slip34 = sp[i].slip;
        call_run(3000);
        v34_well("all frames bad");
        CHECK(C.b.sent[F_PPR] == sp[i].ppr && t30_bitrate(C.a.s) == sp[i].rate, "way %d: %d PPR, %d bit/s", i, C.b.sent[F_PPR], t30_bitrate(C.a.s));
    }
}

enum { NFUZZ = 5, NOLD = 4 + NFUZZ, NHOSTILE = 4, NCASES = NOLD + 10 + NHOSTILE };
static void run_case(int k)
{
    int i;
    rnd_state = 0x9E3779B9u * (unsigned)k;
    for (i = 0; i < 70000; i++) raw_doc[i] = (uint8_t)rnd();
    switch (k) {
    case 1:
        test_bits();
        test_by_hand();
        test_receiver();
        test_page_end();
        test_modes();
        test_scan();
        test_pages();
        test_sizes();
        test_ghost();
        test_missed();
        test_fallback();
        test_told();
        test_hold();
        test_hold_sending();
        test_caps();
        break;
    case 2: test_loss(); break;
    case 3: test_errors(); break;
    case 4: test_untidy(); break;
    case NOLD + 1: test_v34(); test_v34_mixed(); test_v34_by_hand(); break;
    case NOLD + 2: test_v34_loss(); break;
    case NOLD + 3: test_v34_line(); break;
    case NOLD + 4: test_v34_end(); break;
    case NOLD + 5: test_kinds(); break;
    case NOLD + 6: test_colour(); break;
    case NOLD + 7: test_v34_fuzz(FUZZ_CALLS / 2); break;
    case NOLD + 8: test_ask(); break;
    case NCASES - 1: test_mixed(); break;
    case NCASES: test_given_up(); break;
    default: if (k > NOLD) test_hostile(HOSTILE_CALLS / NHOSTILE); else test_fuzz(FUZZ_CALLS / NFUZZ); break;
    }
}

int main(int argc, char **argv)
{
    const int only = t_case_arg(argc, argv, NCASES);
    int k;
    for (k = 1; k <= NCASES; k++) if (T_CASE(only, k)) run_case(k);
    call_free();
    free(C.a.s); free(C.b.s); free(H.s);
    T_REPORT("test_t30");
}
