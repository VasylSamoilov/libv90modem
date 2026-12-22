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

enum { Y_NONE, Y_CNG, Y_CED, Y_V21, Y_TRAIN, Y_DATA };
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
} call;
static call C;

static int far_ms(int mode, int sh)     /* trainings, about */
{
    if (mode >= FP_V17_7200) return sh ? 142 : 1393;
    if (mode >= FP_V29_7200) return 253;
    return mode == FP_V27_4800 ? 708 : 943;
}

static int is_v17_mode(int mode) { return mode >= FP_V17_7200; }
static void pump_line(void *user, t30_line what, fp_mode mode, int sh)
{
    term *t = user;
    t->what = what; t->mode = mode; t->sh = sh;
    t->t0 = C.now; t->acc = 0; t->over = 0; t->rx = 0; t->nbit = 0;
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
    if (want && t->as_is && want->coding != t->doc[t->at].p.coding) { t->given_pos = 7; return 0; }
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
    return c;
}

/* one sample of what a terminal sends */
static sym_t pump_tx(term *t)
{
    sym_t y;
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

static void call_free(void)
{
    int i;
    free(C.a.given);
    for (i = 0; i < 64; i++) free(C.b.got[i].d);
}

static t30_cfg CA, CB;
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
    t30_pump pa = { &C.a, pump_line }, pb = { &C.b, pump_line };
    long end = C.now + (long)(limit * 8000), start = C.now;
    CA.user = &C.a; CB.user = &C.b;
    CHECK(t30_init(C.a.s, &CA, &pa) == 0 && t30_init(C.b.s, &CB, &pb) == 0, "init");
    if (C.poke) { poke(C.a.s); poke(C.b.s); }
    while (C.now < end) {
        int k = (int)(C.now & 16383);
        t30_tick(C.a.s);
        t30_tick(C.b.s);
        C.ring[0][k] = pump_tx(&C.a);
        C.ring[1][k] = pump_tx(&C.b);
        {
            sym_t y = C.ring[1][(k - C.delay[1] * 8) & 16383], z = C.ring[0][(k - C.delay[0] * 8) & 16383];
            if (C.cut && C.now >= C.cut) { memset(&y, 0, sizeof y); z = y; }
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
    /* what the sender believes is confirmed must be there */
    CHECK(k >= t30_pages(C.a.s), "%s: %d pages there, the sender counts %d", name, k, t30_pages(C.a.s));
    return ok ? k : -1;
}
static void all_well(const char *name, int dup)
{
    int k = good_pages(dup, 1, name);
    CHECK(k == C.a.ndoc, "%s: %d of %d pages", name, k, C.a.ndoc);
    CHECK(t30_ended(C.a.s) == T30_OK && t30_ended(C.b.s) == T30_OK, "%s: ended %d %d", name, t30_ended(C.a.s), t30_ended(C.b.s));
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
        t30_page p = { 1728, 8031, 3850, T4_MH, 297 }, q;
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
    static const t30_page q = { 1728, 8031, 3850, T4_MH, 297 };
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
        t30_pump pa = { &C.a, pump_line }, pb = { &C.b, pump_line };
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
    int  got_good, got_any;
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
static void h_end(void *u, int good, long rows, long bad) { (void)u; (void)rows; (void)bad; H.got_any++; H.got_good += good; }
static void h_write(void *u, const uint8_t *b, int n)
{
    (void)u;
    if (H.ndata + n > (int)sizeof H.data) n = (int)sizeof H.data - H.ndata;
    memcpy(H.data + H.ndata, b, (size_t)n);
    H.ndata += n;
}
static void h_init(const t30_cfg *c)
{
    t30_pump p = { NULL, h_line };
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
    static const t30_page q = { 1728, 8031, 3850, T4_MH, 297 };
    int *left = u;
    if (!w && (*left)-- <= 0) return 0;
    *p = w ? *w : q; raw_pos = 0;
    return 1;
}
static int h_peek(void *u, t30_page *p)
{
    static const t30_page q = { 1728, 8031, 3850, T4_MH, 297 };
    if (*(int *)u <= 0) return 0;
    *p = q;
    return 1;
}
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

    /* what t30_init refuses */
    {
        t30_pump p = { NULL, h_line };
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
    c.page_begin = NULL; c.write = h_write; c.page_end = h_end; c.ended = NULL; c.ecm = ecm;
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

    /* without ECM: no RTC, two pieces, a page that never came */
    h_receiver(0, plain, 3);
    h_rows(30, 0); h_signal();
    CHECK(h_post(F_EOP, 0, 0, 0, 1) == F_RTN && H.got_any == 1 && !H.got_good, "no RTC: %02x", H.fcf);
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
    for (i = 0; i < 12; i++) printf(" %d", ends[i]);
    printf("\n");
}

/* each case from its own seed, so that it is the same alone */
enum { NFUZZ = 5, NCASES = 4 + NFUZZ };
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
        test_modes();
        test_scan();
        test_pages();
        test_sizes();
        test_ghost();
        test_missed();
        test_fallback();
        break;
    case 2: test_loss(); break;
    case 3: test_errors(); break;
    case 4: test_untidy(); break;
    default: test_fuzz(FUZZ_CALLS / NFUZZ); break;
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
