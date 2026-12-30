/* T.30: the session of a Group 3 fax call, both roles, with the error
 * correction of Annex A, in V.21 and the page modulations or over V.34's
 * control and primary channels (Annex F). See t30.h for what it asks of its owner; the frames
 * and their bits are in t30_frame.c.
 *
 * All that the pump tells (bits, states, "sent") is only noted where it is
 * told; what follows from it happens in t30_tick. So the pump's owner is
 * never asked for another line state from within its own bit callback. */
#include <string.h>
#include "t30.h"
#include "t30_frame.h"

#define MS(x) ((uint32_t)(x) * 8u)

/* ---- times. Those of T.30 are 5.4.3.1's */
#define T0_MS       60000       /* the caller waits for an answer */
#define T1_MS       35000       /* both identify each other */
#define T2_MS       6500        /* the receiver waits for a command: 6 +- 1 s */
#define T3_MS       10000       /* no operator here: how long one is waited for */
#define T4_MS       3400        /* the sender waits for a response: 3 s +- 15 % */
#define T5_MS       60000       /* the receiver is busy (RNR) */
#define FRAME_MS    3450        /* 5.4.2: the longest frame, 3 s + 15 % */
#define GONE_MS     200         /* Figures 5-2s, t: after the signal has gone */
#define TURN_MS     80          /* 75 +- 20 ms between two modulations, 75 at least after V.21 (5.3.2.3) */
#define DEAF_MS     50          /* after our own signal; the far end may begin 55 ms after it */
#define TAIL_MS     300         /* for the far end's last flags, when nobody says that its signal went */
#define ANSWER_MS   500         /* silence before CED: 0.2 s at least (4.1.1) */
#define CED_MS      3000        /* 2.6 to 4 s */
#define CNG_ON_MS   500
#define CNG_OFF_MS  3000
/* ---- limits of our own, so that every call ends */
#define SIGNAL_MS   60000u      /* V.21 signals without a frame of use are listened to so much longer */
#define PAGE_WAIT_MS 60000u     /* a page broke off, or its training failed: it may still be on the line */
#define TRAIN_MS    4000        /* longer than any training */
#define PROGRESS_MS 1800000u    /* 30 minutes without a page or a block confirmed */
#define CALL_MS     43200000u   /* 12 hours */
/* T.30 repeats after 3.45 s at most, preamble and frame 1.75 s: an MPS that
 * comes later than that is no repeated one. (After a page of less than 2.4 s
 * that the pump did not train on it takes t30_rx_missed to know) */
#define REPEAT_MS   5400
/* The command after a page is over 1.5 s after the page's signal as a rule.
 * Later than this and without RTC, the sender may have been in the page still */
#define NO_RTC_MS   5000

/* ---- Annex F */
#define V8_MS       60000       /* V.8, V.34's training and the control channel's start */
#define HOLD_MS     30000       /* the control channel comes back: the pump gives up before that */
#define NEWS_MS     1200        /* F.3.2 note: a new frame resets T2; the longest takes 1.04 s at 1200 bit/s */
#define MUTE_BITS   2400        /* flags or frames all the time (F.3.1.2), the longest frame half of this */
#define V8_TRIES    2
#define LOSSES      20          /* retrains without a block confirmed */

#define TRIES       3
#define PAGE_TRIES  3
#define CTC_MAX     12

enum { ST_NEW, ST_CED, ST_CNG, ST_GAP, ST_TX, ST_LISTEN, ST_TAIL, ST_END, ST_V8 };
enum { W_DIS, W_REDIS, W_RESP, W_CMD, W_TCF };
enum { J_CED, J_LISTEN, J_DIS, J_DCS, J_TCF, J_PAGE, J_CMD, J_RESP, J_CRP, J_DCN, J_V8, J_END };
enum { SG_NO, SG_START, SG_UP };
/* a page that was not taken: nothing; the sender left it with a DCS; refused
 * with RTN; the same, and it was the document's last */
enum { OWED_NONE, OWED_LEFT, OWED_REFUSED, OWED_LAST, OWED_UNHEARD };  /* the last: refused, and never begun */
/* carrier: what was heard since our last response, and so what may come */
enum {
    CAR_NONE,                   /* nothing: a page, or a command */
    CAR_BROKEN,                 /* a page that broke off: its rest, or a command */
    CAR_CMD,                    /* only a command may come, DCS among them */
    CAR_DONE                    /* a whole page: its post-message command */
};
enum { HELD_NO, HELD_CFR, HELD_PAGE, HELD_NEXT };      /* the last: sending, what comes next */
/* sending, after an answer to a page: the next page, a DCS before it, the far end's DIS before that */
enum { NEXT_PAGE, NEXT_TRAIN, NEXT_PHASE_B };
#define EV_SENT  1
#define EV_FRAME 2
#define EV_LOST  4              /* the page's signal ended */
#define EV_FAIL  8              /* its training failed */
#define EV_GONE  16             /* V.21's signal ended */
#define EV_CI    32
#define EV_MUTE  64             /* the control channel brings no flags */
#define VE(e) (1u << (e))

static void listen(t30_t *s, int wait);
static void send_cmd(t30_t *s);
static void go_on(t30_t *s, int next);

/* a before b, the clock's wrap (149 hours) aside */
static int reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

static void tell(const t30_t *s, int what, int tx, int fcf, const uint8_t *fif, int len, int value)
{
    if (s->cfg.log) s->cfg.log(s->cfg.user, what, tx, fcf, fif, len, value);
}

static void line(t30_t *s, t30_line what, int mode, int short_train)
{
    if (what == T30_LINE_CNG || what == T30_LINE_CED)
        tell(s, T30_LOG_TONE, 1, 0, NULL, 0, what == T30_LINE_CNG ? 1100 : 2100);
    s->pump.line(s->pump.user, what, (fp_mode)mode, short_train);
}

static int is_v17(int m) { return m >= FP_V17_7200 && m <= FP_V17_14400; }

/* ------------------------------------------------------------ the end */

static void close_page(t30_t *s, int good, long rows, long bad)
{
    if (!s->open) return;
    s->open = 0;
    if (s->stop) good = 0;              /* in write: it may have kept no more of it */
    if (good) s->pages++;
    if (s->cfg.page_end) s->cfg.page_end(s->cfg.user, good, rows, bad);
    /* a stop in there: the program cannot keep the page, and the far end is
     * not to believe that it did */
    if (good && s->stop) s->pages--;
    s->told = good && !s->stop;
}

static void finish(t30_t *s, int why)
{
    if (s->st == ST_END) return;
    close_page(s, 0, s->ecm ? -1 : 0, 0);
    s->st = ST_END;
    s->end = (uint8_t)why;
    line(s, T30_LINE_SILENT, FP_NONE, 0);
    if (s->cfg.ended) s->cfg.ended(s->cfg.user, (t30_end)why);
}

/* silence, then the job */
static void go(t30_t *s, int job, unsigned ms)
{
    if (s->sg) {
        /* the control channel goes both ways at once: no gaps, only flags.
         * While it is down the job waits for it */
        if (job != J_END) ms = s->ccup || job == J_LISTEN ? 0 : job == J_DCN ? 5000 : HOLD_MS;
    } else line(s, T30_LINE_SILENT, FP_NONE, 0);
    s->st = ST_GAP;
    s->job = (uint8_t)job;
    s->at = s->now + MS(ms);
}

/* The answer to a V.21 signal: its last flags may still be coming, and our
 * 75 ms begin when it has gone */
static void go_after(t30_t *s, int job)
{
    if (s->st == ST_LISTEN && s->sig) {
        s->st = ST_TAIL;
        s->job = (uint8_t)job;
        s->at = s->now + MS(TAIL_MS);
    } else go(s, job, TURN_MS);
}

/* DCN (5.3.6.1.8), then the end */
static void hang(t30_t *s, int why)
{
    s->why = (uint8_t)why;
    go_after(s, J_DCN);
}

/* ------------------------------------------------------------ bits out */

/* the next octets of the document; 0 once it said that there are no more */
static int read_page(t30_t *s, uint8_t *p, int max)
{
    int n = 0;
    if (s->carry >= 0 && max > 0) { p[n++] = (uint8_t)s->carry; s->carry = -1; }
    while (n < max && !s->eof) {
        int k = s->cfg.read ? s->cfg.read(s->cfg.user, p + n, max - n) : 0;
        if (k <= 0) { s->eof = 1; break; }
        n += k > max - n ? max - n : k;
    }
    return n;
}

static void frame_out(t30_t *s, int n, const uint8_t *data, int len, int after)
{
    uint16_t f = v42_fcs16(V42_FCS16_INIT, s->th, (size_t)n);
    if (len) f = v42_fcs16(f, data, (size_t)len);
    f ^= 0xFFFF;
    s->tfcs[0] = (uint8_t)f;
    s->tfcs[1] = (uint8_t)(f >> 8);
    s->thn = (uint16_t)n;
    s->td = data;
    s->tpos = 0;
    s->tlen = (uint16_t)(n + len + 2);
    s->tafter = (uint8_t)after;
}

/* the next frame of a partial page (T.4 A.3): 0 when all are sent */
static int next_fcd(t30_t *s)
{
    int fs = s->is64 ? 64 : 256, n = 0;
    while (s->tfn < 256) {
        int k = s->tfn;
        uint8_t *d = s->u.block + (long)k * fs;
        if (s->retx) {
            if (k >= s->nframes) { s->tfn = 256; break; }
            s->tfn++;
            if (!(s->map[k >> 3] >> (k & 7) & 1)) continue;
            n = k == s->nframes - 1 ? s->short_len : fs;
        } else {
            if (s->over) { s->tfn = 256; break; }
            n = read_page(s, d, fs);
            /* A.4.3 cannot count no frames: a page of nothing is one zero */
            if (n == 0 && k == 0) { d[0] = 0; n = 1; }
            if (n == 0) { s->over = 1; s->tfn = 256; break; }
            s->tfn++;
            s->nframes = (int16_t)(k + 1);
            s->short_len = (uint16_t)n;
            if (n < fs) s->over = 1;
            else if (k == 255) {
                /* PPS-NULL or the page's end: one octet tells */
                uint8_t c;
                if (read_page(s, &c, 1)) s->carry = c; else s->over = 1;
            }
        }
        s->th[0] = 0xFF;
        s->th[1] = W_CTL;
        s->th[2] = W_FCD;
        s->th[3] = (uint8_t)k;          /* A.3.6.1: its low bit first */
        frame_out(s, 4, d, n, 1);
        return 1;
    }
    if (s->rcp < 3) {
        /* A.3.8: three, and less than 50 ms of flags after them */
        s->rcp++;
        s->th[0] = 0xFF;
        s->th[1] = W_CTL;
        s->th[2] = W_RCP;
        frame_out(s, 3, NULL, 0, s->rcp == 3 ? 4 : 1);
        return 1;
    }
    return 0;
}

/* the next of the V.21 frames */
static int next_v21(t30_t *s)
{
    int n;
    if (s->tbuf_p >= s->tbuf_n) return 0;
    n = s->tbuf[s->tbuf_p++];
    s->thn = 0;
    s->td = s->tbuf + s->tbuf_p;
    s->tpos = 0;
    s->tlen = (uint16_t)n;              /* the FCS is among them */
    s->tbuf_p = (uint8_t)(s->tbuf_p + n);
    s->tafter = s->tbuf_p >= s->tbuf_n ? 2 : 1;
    return 1;
}

/* HDLC (5.3.2 to 5.3.7), the low bit of each octet first */
static int hdlc_bit(t30_t *s)
{
    int bit;
    if (s->tones == 5) { s->tones = 0; return 0; }
    if (!s->tnbits) {
        s->traw = 0;
        if (!s->tflags && s->tpos == s->tlen &&
            !(s->job == J_PAGE ? next_fcd(s) : next_v21(s))) return -1;
        if (s->tflags) {
            s->tflags--;
            s->tcur = 0x7E;
            s->traw = 1;
        } else {
            int p = s->tpos++;
            if (p < s->thn) s->tcur = s->th[p];
            else if (s->thn && p >= s->tlen - 2) s->tcur = s->tfcs[p - (s->tlen - 2)];
            else s->tcur = s->td[p - s->thn];
            if (s->tpos == s->tlen) s->tflags = s->tafter;
        }
        s->tnbits = 8;
    }
    bit = s->tcur & 1;
    s->tcur >>= 1;
    s->tnbits--;
    s->tones = bit && !s->traw ? (uint8_t)(s->tones + 1) : 0;
    return bit;
}

/* the coded page's next bit, not taken yet; -1: no more. A page that does not
 * end with RTC (T.4 4.1.4, 4.2.4) is given one */
static int page_peek(t30_t *s)
{
    if (s->rpos == s->rlen && !s->rtc) {
        s->rlen = (uint8_t)read_page(s, s->rbuf, sizeof s->rbuf);
        s->rpos = s->rbit = 0;
        if (!s->rlen) {
            int have = s->rowones ? 0 : s->eols;
            if (have >= 6) return -1;
            s->rtc = (uint8_t)(6 - have);
            s->rtc_pos = 0;
        }
    }
    if (s->rpos < s->rlen) return s->rbuf[s->rpos] >> s->rbit & 1;
    return s->rtc_pos >= 11;            /* eleven zeros, 1, and MR's tag 1 */
}

static void page_take(t30_t *s)
{
    if (s->rpos < s->rlen) {
        if (++s->rbit == 8) { s->rbit = 0; s->rpos++; }
    } else if (++s->rtc_pos == (s->page.coding == T4_MR ? 13 : 12)) {
        s->rtc_pos = 0;
        s->rtc--;
        if (!s->rtc) s->eols = 6;       /* read_page says 0 again, and that is the end */
    }
}

/* A page without ECM. Rows shorter than the receiver's minimum scan time get
 * fill before their EOL (T.4 4.1.3): the document need not know that time */
static int page_bit(t30_t *s)
{
    int bit;
    if (s->fill) { s->fill--; return 0; }
    bit = page_peek(s);
    if (bit < 0) return -1;
    if (s->tag) {                       /* MR: the bit after EOL is no data */
        s->tag = 0;
        page_take(s);
        return bit;
    }
    if (bit && s->zeros >= 11) {
        uint32_t n = s->rowbits + 1u + (s->page.coding == T4_MR);
        if (s->rowones && n < s->minbits) {
            s->fill = s->minbits - n - 1;
            s->rowbits += s->fill + 1;
            return 0;
        }
        s->eols = s->rowones ? 1 : s->eols < 200 ? (uint8_t)(s->eols + 1) : s->eols;
        s->rowbits = 0;
        s->zeros = 0;
        s->rowones = 0;
        s->tag = s->page.coding == T4_MR;
    } else {
        s->rowbits++;
        if (bit) { s->rowones = 1; s->zeros = 0; }
        else if (s->zeros < 60000) s->zeros++;
    }
    page_take(s);
    return bit;
}

/* The answer that the program was told of (page_end: good) goes out even when
 * the program stops after that: the far end would send the page again. A
 * block's MCF in the middle of a page is cut: after it our DCN would go out
 * under the next block, unheard */
static int confirming(const t30_t *s)
{
    return s->told && s->job == J_RESP && (s->resp == F_MCF || s->resp == F_RTP) && (!s->sg || s->ccup) &&
           (s->st == ST_GAP || s->st == ST_TAIL || s->st == ST_TX);
}
/* a stop ends what is being sent */
static int cut_off(const t30_t *s) { return s->stop && s->job != J_DCN && !confirming(s); }

int t30_getbit(void *user)
{
    t30_t *s = user;
    int bit;
    if (s->st != ST_TX || s->tend || cut_off(s)) return -1;
    if (s->job == J_TCF) {
        bit = s->tzeros ? 0 : -1;       /* 5.3.6.1.3: 1.5 s of zeros */
        if (s->tzeros) s->tzeros--;
    } else if (s->job == J_PAGE && !s->ecm) bit = page_bit(s);
    else bit = hdlc_bit(s);
    if (bit < 0) s->tend = 1;
    return bit;
}

/* Before all was taken nothing can have been sent, and over V.34 the bits
 * themselves say it: a PPS must never count a block of no frames */
void t30_sent(t30_t *s) { if (s->st == ST_TX && !s->sg && (s->tend || s->stop)) s->ev |= EV_SENT; }

/* the last frame's closing flag has begun: from now on the far end may have it */
static int said(const t30_t *s)
{
    return s->tbuf_p >= s->tbuf_n && s->tpos == s->tlen && s->tflags < s->tafter;
}

/* Annex F: flags whenever there is no frame (F.3.1.4) */
int t30_cc_get(void *user)
{
    t30_t *s = user;
    if (s->ccup && s->st == ST_TX && s->job != J_PAGE && !s->tend) {
        int bit = cut_off(s) ? -1 : hdlc_bit(s);
        if (bit >= 0) return bit;
        s->tend = 1;
        s->ev |= EV_SENT;
        s->idle = 0;
    }
    return 0x7E >> (s->idle++ & 7) & 1;
}

static void tx_reset(t30_t *s, unsigned flags)
{
    s->tnbits = s->tones = s->tend = s->tbuf_p = 0;
    s->tpos = s->tlen = 0;
    s->tflags = (uint16_t)flags;
}

/* ------------------------------------------------------------ to send */

/* the transmitter's X bit: 1 for who received the DIS (5.3.6.1) */
static int xbit(const t30_t *s) { return s->cfg.calling ? 0x80 : 0; }

static int have(const t30_t *s, int k) { return s->map[k >> 3] >> (k & 7) & 1; }

static void frames(t30_t *s) { s->tbuf_n = 0; }
static void frame(t30_t *s, int last, int fcf, const uint8_t *fif, int n)
{
    int k, missing = 0;
    if ((fcf & 0x7F) == F_PPR) for (k = 0; k < s->nframes; k++) missing += !have(s, k);
    tell(s, T30_LOG_FRAME, 1, fcf, fif, n, missing);
    s->tbuf_n = (uint8_t)t30_put_frame(s->tbuf, s->tbuf_n, (int)sizeof s->tbuf, last, fcf, fif, n);
}

/* the gap is over */
static void start_v34(t30_t *s, int ci)
{
    s->sg = SG_START;
    s->ccup = s->vev = 0;
    s->v8n++;
    s->st = ST_V8;
    /* the first time the caller waits for the answer as well */
    s->at = s->now + MS(s->cfg.calling && !s->heard ? T0_MS + V8_MS : V8_MS);
    line(s, T30_LINE_V34, FP_NONE, ci);
}

/* the call is over and nobody said so */
/* the last page is confirmed, but are all there? */
static int well(const t30_t *s) { return s->missing ? T30_PAGE_LOST : T30_OK; }
static int gone(const t30_t *s)
{
    return s->done ? well(s) : s->rejected ? T30_PAGE_REJECTED : T30_LOST;
}

/* a block's longest time, its headers and stuffed zeros, ms */
static uint32_t block_ms(const t30_t *s)
{
    return 80u * 262u * 256u / ((unsigned)(s->sg ? s->rate34 ? s->rate34 : 2400 : t30_rate(s->mode)) / 125u);
}

static void start_job(t30_t *s)
{
    uint8_t f[T30_FIF_MAX > 32 ? T30_FIF_MAX : 32];
    int n, i, mode = FP_V21, sh = 0;

    if (s->job == J_LISTEN) { listen(s, s->wait); return; }
    if (s->job == J_CED) {
        s->st = ST_CED;
        s->at = s->now + MS(CED_MS);
        line(s, T30_LINE_CED, FP_NONE, 0);
        return;
    }
    if (s->job == J_V8) { start_v34(s, s->cfg.calling); return; }
    if (s->job == J_END) { finish(s, s->why); return; }
    if (s->sg && !s->ccup) { finish(s, s->job == J_DCN ? s->why : gone(s)); return; }
    frames(s);
    tx_reset(s, s->sg ? 2 : 38);        /* 5.3.1: 1 s of flags at 300 bit/s; F.3.1.4: two */
    s->at = s->now + MS(20000);         /* a pump that never says "sent" */
    switch (s->job) {
    case J_DIS:
        if (s->cfg.nsf_len > 0) {
            /* 5.3.6.2.7: from the high bit to the low one */
            for (n = 0; n < s->cfg.nsf_len; n++) f[n] = t30_rev8(s->cfg.nsf[n]);
            frame(s, 0, F_NSF, f, n);
        }
        if (s->cfg.id[0]) frame(s, 0, F_CSI, f, t30_put_id(f, s->cfg.id));
        frame(s, 1, F_DIS, f, t30_put_dis(f, &s->cfg));
        break;
    case J_DCS:
        if (s->cfg.id[0]) frame(s, 0, F_TSI | xbit(s), f, t30_put_id(f, s->cfg.id));
        frame(s, 1, F_DCS | xbit(s), s->dcs, s->dcs_n);
        break;
    case J_TCF:
        mode = s->mode;
        s->tzeros = (uint32_t)t30_rate(mode) * 3u / 2u;
        tell(s, T30_LOG_TCF, 1, 0, NULL, 0, 1500);
        break;
    case J_PAGE:
        mode = s->mode;
        sh = is_v17(mode) && !s->longnext;      /* 5, note 5 */
        s->longnext = 0;
        s->tfn = 0;
        s->rcp = 0;
        tx_reset(s, (unsigned)t30_rate(mode) / 40u);    /* T.4 A.3.1: 200 ms of flags */
        s->rlen = s->rpos = s->rbit = s->rtc = s->rowones = s->eols = s->tag = 0;
        s->zeros = 0;
        s->rowbits = s->fill = 0;
        s->minbits = (uint16_t)((uint32_t)t30_rate(mode) * (unsigned)t30_dcs_scan(s->dcs, s->dcs_n) / 1000u);
        s->at = s->now + MS(PROGRESS_MS);
        tell(s, T30_LOG_SIGNAL, 1, 0, NULL, 0, 1);
        if (s->sg) {
            tx_reset(s, s->rate34 / 40u);
            s->at = s->now + MS(2 * HOLD_MS + block_ms(s));
            s->st = ST_TX;
            s->pump.v34(s->pump.user, T30_V34_PRIMARY, 0);
            return;
        }
        break;
    case J_CMD:
        n = 0;
        if (s->rr) { frame(s, 1, F_RR | xbit(s), f, 0); break; }
        if (s->cmd == F_PPS || s->cmd == F_EOR) {
            /* A.4.3: the second FCF, whose first bit is 1; the counters */
            f[n++] = s->q ? t30_rev8((uint8_t)(s->q | 0x80)) : 0;
            if (s->cmd == F_PPS) {
                f[n++] = s->pc;
                f[n++] = s->bc;
                /* the block's frames also after a PPR, when fewer were
                 * sent: A.4.3 can be read both ways, and a receiver that
                 * takes this for the block's size loses nothing */
                f[n++] = (uint8_t)(s->nframes - 1);
            }
        } else if (s->cmd == F_CTC) {
            f[n++] = s->dcs[0];
            f[n++] = s->dcs[1];
        }
        frame(s, 1, s->cmd | xbit(s), f, n);
        break;
    case J_RESP:
        n = 0;
        /* the answer may have waited: REPEAT_MS counts from its end */
        if (s->cfg.hold) s->cmd_t = s->now;
        if (s->resp == F_PPR)           /* A.4.4: 1 for a frame that is not there */
            for (; n < 32; n++) f[n] = (uint8_t)~s->map[n];
        if (s->resp == F_PPR && s->nframes < 256) {
            /* a frame is asked for only if it is there to be sent; the bits
             * that belong to none are 1 (note 1) */
            for (i = s->nframes; i < 256; i++) f[i >> 3] |= (uint8_t)(1u << (i & 7));
        }
        frame(s, 1, s->resp | xbit(s), f, n);
        break;
    case J_CRP:
        frame(s, 1, F_CRP | xbit(s), f, 0);
        break;
    default:                            /* J_DCN */
        frame(s, 1, F_DCN | xbit(s), f, 0);
        break;
    }
    s->st = ST_TX;
    /* over V.34 the answer may come while this still goes out */
    if (s->sg) s->wait = s->job == J_DCS || s->job == J_CMD ? W_RESP : W_CMD;
    else line(s, T30_LINE_SEND, mode, sh);
}

/* ------------------------------------------------------------ listening */

static uint32_t wait_ms(const t30_t *s, int wait)
{
    switch (wait) {
    case W_DIS:   return s->heard ? FRAME_MS : CNG_OFF_MS;
    case W_REDIS: return T3_MS;
    case W_RESP:  return T4_MS;
    case W_TCF:   return 4750;     /* the gap, a long training, TCF, and 1.3 s for a slow sender */
    default:      return s->have_dcs || s->eom ? T2_MS : T4_MS;
    }
}

static void listen(t30_t *s, int wait)
{
    int mode = FP_NONE, sh = 0;
    uint32_t ms = wait_ms(s, wait);

    s->st = ST_LISTEN;
    s->wait = (uint8_t)wait;
    s->sig = s->bad = 0;
    s->ev = 0;
    s->pst = FP_RX_WAIT;
    s->vlen = 0;
    if (!s->sg) memset(&s->vrx, 0, sizeof s->vrx);      /* the control channel goes on */
    if (wait == W_TCF) {
        mode = s->mode;
        s->zrun = s->zmax = 0;
    } else if (wait == W_CMD && s->have_dcs && s->carrier <= CAR_BROKEN) {
        mode = s->mode;
        sh = is_v17(mode) && !s->longnext;
        s->rcp_seen = 0;
        if (s->carrier) ms = PAGE_WAIT_MS;
    }
    if (s->sg && !s->ccup) ms = HOLD_MS;
    s->at = s->base_at = s->now + MS(ms);
    s->max_at = s->at + MS(SIGNAL_MS);
    if (wait == W_DIS || (wait == W_CMD && !s->have_dcs)) {
        /* T0, T1 */
        if (reached(s->at, s->phase_end)) s->at = s->base_at = s->phase_end;
        if (reached(s->now, s->at)) s->at = s->base_at = s->now + 1;
    }
    if (!s->sg) line(s, T30_LINE_LISTEN, mode, sh);
}

/* flags: who sends them has something to say */
static void signal_on(t30_t *s)
{
    uint32_t t = s->now + MS(FRAME_MS);
    s->sig = 1;
    if (!s->heard) {
        s->heard = 1;
        if (s->wait == W_DIS) s->phase_end = s->now + MS(T1_MS);    /* 3.1: T1 begins with V.21 */
    }
    if (s->st == ST_CNG) { s->at = s->now; return; }
    if (s->st != ST_LISTEN || s->pst != FP_RX_WAIT) return;
    if (!reached(s->at, t)) s->at = t;
    if (reached(s->at, s->max_at)) s->at = s->max_at;
}

/* A post-message command came with a wrong FCS: CRP asks for it at once
 * (5.4.2), twice at most. Not in phase B, where TCF follows the command */
static int crp_due(const t30_t *s) { return s->bad && s->carrier == CAR_DONE && s->crps < 2; }

static void signal_off(t30_t *s)
{
    uint32_t t;
    if (!s->sig) return;
    s->sig = 0;
    if (s->st == ST_TAIL) { go(s, s->job, TURN_MS); return; }
    if (s->st != ST_LISTEN || s->pst != FP_RX_WAIT) return;
    t = s->now + MS(GONE_MS);
    /* Figure 5-2t: flags reset T2 */
    if (s->wait == W_CMD && !crp_due(s)) {
        t = s->now + MS(wait_ms(s, W_CMD));
        s->bad = 0;
    }
    s->at = s->wait == W_CMD || reached(t, s->base_at) ? t : s->base_at;
    if (reached(s->at, s->max_at)) s->at = s->max_at;
}

void t30_putbit_v21(void *user, int bit)
{
    t30_t *s = user;
    int r;
    if ((s->st != ST_LISTEN && s->st != ST_CNG && s->st != ST_TAIL) || (s->ev & EV_FRAME)) return;
    r = t30_hrx_bit(&s->vrx, s->vbuf, T30_V21_MAX, bit);
    if (r == T30_HRX_ABORT) { if (s->sig) s->ev |= EV_GONE; return; }
    if (r == T30_HRX_NONE) return;
    /* three in a row: noise has one flag in 256 places */
    if (s->sig || s->vrx.flags >= 3 || r > 0) signal_on(s);
    if (r == T30_HRX_BAD) {
        s->bad = 1;
        if (s->sig) tell(s, T30_LOG_BAD_FRAME, 0, 0, NULL, 0, 0);
    }
    else if (r > 0 && s->st != ST_TAIL) {
        s->vlen = (uint8_t)r;
        s->ev |= EV_FRAME;
    }
}

void t30_rx_ci(t30_t *s) { if (s->st == ST_LISTEN) s->ev |= EV_CI; }

/* The control channel. Its bits come on in bursts, so none may be dropped
 * while a frame waits for the tick: that is copied */
void t30_cc_put(void *user, int bit)
{
    t30_t *s = user;
    int r;
    if (s->sg != SG_UP || !s->ccup || s->st == ST_END) return;
    r = t30_hrx_bit(&s->vrx, s->fbuf, T30_V21_MAX, bit);
    /* three flags in a row, as in V.21: random bits have one in 256 */
    if (r > 0 || (r == T30_HRX_FLAG && s->vrx.flags >= 3)) s->mute = 0;
    else if (++s->mute >= MUTE_BITS) { s->mute = 0; s->ev |= EV_MUTE; }
    if (s->vrx.in && s->vrx.len == 2 && !s->vrx.nbits && s->st == ST_LISTEN) {
        uint32_t t = s->now + MS(NEWS_MS);
        if (!reached(s->at, t)) s->at = t;
        if (reached(s->at, s->max_at)) s->at = s->max_at;
    }
    if (r <= 0) return;
    memcpy(s->vbuf, s->fbuf, (size_t)r);
    s->vlen = (uint8_t)r;
    s->ev |= EV_FRAME;
}

/* ------------------------------------------------------------ receiving: pages */

static void no_row(void *user, const uint8_t *row, int bad) { (void)user; (void)row; (void)bad; }

/* Is it the page that was not taken, once more, or the one after it? With ECM
 * the page counter says so (Figure A.1 note 1), without it nothing does */
static int which_page(t30_t *s)
{
    int owed = s->owed, step = s->ppc >= 0 && s->opc >= 0 ? (s->ppc - s->opc) & 255 : -1;
    s->owed = OWED_NONE;
    s->opc = s->ppc;
    if (owed == OWED_LAST) return T30_AGAIN;
    if (owed == OWED_UNHEARD) return T30_NEXT;  /* what the program has is the page before it */
    if (owed == OWED_NONE) {
        /* numbers left out are pages we never heard of; a step back is a
         * sender that counts from 0 again */
        if (step > 1 && step < 128) s->missing = 1;
        return T30_NEXT;
    }
    if (owed == OWED_LEFT && step == 0) return T30_AGAIN;
    s->missing = 1;
    return owed == OWED_LEFT && step > 0 ? T30_NEXT : T30_PERHAPS;
}

static void open_page(t30_t *s)
{
    if (s->open) return;
    s->open = 1;
    s->broken = s->ended_ok = s->hole = s->told = 0;
    s->page.again = which_page(s);
    s->noct = s->oct = 0;
    s->rlen = 0;
    if (!s->ecm) t4_dec_init(&s->u.dec, s->page.coding, s->page.width, no_row, NULL);
    if (s->cfg.page_begin) s->cfg.page_begin(s->cfg.user, &s->page);
}

/* a page without ECM: its octets so far */
static void flush_page(t30_t *s)
{
    if (s->rlen && !s->ended_ok) {
        if (t4_dec_bits(&s->u.dec, s->rbuf, s->rlen) == 1) s->ended_ok = 1;
        if (s->cfg.write) s->cfg.write(s->cfg.user, s->rbuf, s->rlen);
    }
    s->rlen = 0;
}

/* a frame of a partial page, its FCS good, in fbuf (T.4 A.3.3 to A.3.6) */
static void fcd(t30_t *s, int n)
{
    int fs = s->is64 ? 64 : 256, k, len = n - 4;
    if (s->fbuf[0] != 0xFF || (s->fbuf[1] & 0xEF) != W_CTL) return;
    if (s->fbuf[2] == W_RCP) {
        if (s->rcp_seen) return;
        s->at = s->now + MS(300);       /* the signal ends within 50 ms */
        s->rcp_seen = 1;
        return;
    }
    if (s->fbuf[2] != W_FCD || len < 1 || len > fs) return;
    k = s->fbuf[3];
    if (len < fs) {
        /* only the last frame may be short: with two of them one is wrong,
         * and is asked for again */
        if (s->short_fn >= 0 && s->short_fn != k)
            s->map[s->short_fn >> 3] &= (uint8_t)~(1u << (s->short_fn & 7));
        s->short_fn = (int16_t)k;
        s->short_len = (uint16_t)len;
    } else if (s->short_fn == k) s->short_fn = -1;
    memcpy(s->u.block + (long)k * fs, s->fbuf + 4, (size_t)len);
    s->map[k >> 3] |= (uint8_t)(1u << (k & 7));
    s->any = 1;
}

void t30_putbit_page(void *user, int bit)
{
    t30_t *s = user;
    if (s->st != ST_LISTEN || s->pst != FP_RX_DATA) return;
    if (s->wait == W_TCF) {
        s->zrun = bit ? 0 : s->zrun + 1;
        if (s->zrun > s->zmax) s->zmax = s->zrun;
    } else if (s->ecm) {
        int r = t30_hrx_bit(&s->prx, s->fbuf, T30_FCD_MAX, bit);
        if (r > 0) { fcd(s, r); s->pgood++; s->frames++; }
        else if (r == T30_HRX_BAD && !s->rcp_seen) { s->pbad++; s->bad_frames++; }
    } else {
        s->oct = (uint8_t)(s->oct | (bit & 1) << s->noct);
        if (++s->noct < 8) return;
        s->rbuf[s->rlen++] = s->oct;
        s->oct = s->noct = 0;
        if (s->rlen == sizeof s->rbuf) {
            int was = s->ended_ok;
            flush_page(s);
            if (s->ended_ok && !was) s->at = s->now + MS(1000);     /* after RTC nothing comes */
        }
    }
}

void t30_rx_state(t30_t *s, fp_mode mode, fp_rxstate st)
{
    if (s->sg) return;
    if (mode == FP_V21) {
        if (st == FP_RX_LOST) {
            /* The receiver goes on listening, and the next signal may be the
             * far end's after our own echo: it starts with nothing kept */
            if (s->sig) s->ev |= EV_GONE;
            memset(&s->vrx, 0, sizeof s->vrx);
        }
        return;
    }
    if (s->st != ST_LISTEN || mode == FP_NONE || mode != (fp_mode)s->mode || st == (fp_rxstate)s->pst) return;
    if (s->wait != W_TCF && s->wait != W_CMD) return;
    if (st == FP_RX_TRAIN) {
        s->at = s->now + MS(TRAIN_MS);
        if (s->wait == W_CMD) s->carrier = CAR_BROKEN;
    } else if (st == FP_RX_DATA) {
        if (s->wait == W_TCF) s->at = s->now + MS(3000);
        else {
            s->carrier = CAR_BROKEN;     /* until its end is seen */
            tell(s, T30_LOG_SIGNAL, 0, 0, NULL, 0, 1);
            s->at = s->now + MS(PROGRESS_MS);
            if (s->ecm) {
                s->at = s->now + MS(5000u + block_ms(s));
                memset(&s->prx, 0, sizeof s->prx);
            }
            else if (s->open) s->broken = 1;    /* a second piece: there is a hole before it */
            else open_page(s);
        }
    } else if (st == FP_RX_LOST) s->ev |= EV_LOST;
    else if (st == FP_RX_FAILED) s->ev |= EV_FAIL;
    else return;
    s->pst = (uint8_t)st;
}

/* Without ECM the command after this is no repeat of the last one, however
 * soon it comes: the page is judged, and asked for again. (With ECM the PPS
 * says which block it was.) The page may go on for longer than T2's three
 * turns, and its command is still to come: the wait is a page's */
void t30_rx_missed(t30_t *s)
{
    if (s->sg || s->st != ST_LISTEN || s->wait != W_CMD || !s->have_dcs || s->carrier > CAR_BROKEN) return;
    if (s->sig || s->pst != FP_RX_WAIT) return;
    if (!s->ecm) {
        s->carrier = CAR_BROKEN;
        if (s->open) s->broken = 1;     /* a hole in it */
    }
    s->at = s->base_at = s->now + MS(PAGE_WAIT_MS);
    s->max_at = s->at + MS(SIGNAL_MS);
}

/* The receiver answers. next: what may come after it, a CAR_ */
static void respond(t30_t *s, int resp, int next)
{
    s->resp = (uint8_t)resp;
    s->t2s = 0;
    s->crps = 0;
    s->next = s->carrier = (uint8_t)next;
    go_after(s, J_RESP);
}

/* A page without ECM, at its post-message command. It ends with RTC or with
 * its signal (T.30 Figure 5-2b); without RTC the program is told. Never good:
 * in pieces, without rows, or without RTC and with its command late. Else by
 * its bad rows: more than 1 in 20, or 2.5 mm of them in a run, is RTN; more
 * than 1 in 100 is RTP, for a new training before the next page; the rest is
 * MCF */
static int judge_page(t30_t *s)
{
    long rows = 0, bad = 0;
    int resp = F_RTN;
    if (s->open) {
        flush_page(s);
        rows = t4_dec_end(&s->u.dec);
        bad = t4_dec_bad(&s->u.dec);
        if (!s->ended_ok) {
            tell(s, T30_LOG_NO_RTC, 0, 0, NULL, 0, 0);
            if (s->now - s->page_t > MS(NO_RTC_MS)) s->broken = 1;
        }
        if (!s->broken && rows > 0 && bad * 20 <= rows &&
            t4_dec_bad_run(&s->u.dec) <= s->page.yres / 400)
            resp = bad * 100 <= rows ? F_MCF : F_RTP;
    }
    close_page(s, resp != F_RTN, rows, bad);
    if (resp != F_RTN) {
        s->progress = s->now;
        s->losses = 0;
    }
    return resp;
}

/* A page is judged, and resp is the answer to its command q. heard: something
 * of the page came */
static void answer_page(t30_t *s, int q, int resp, int heard)
{
    if (resp == F_RTP && q == F_EOP) resp = F_MCF;      /* there is no next page */
    s->lastq = (uint8_t)q;
    s->lastq_ok = 1;
    s->eom = q == F_EOM;
    s->done = q == F_EOP && resp == F_MCF;
    s->rejected = resp == F_RTN;
    /* after EOP there is no other page that could come */
    if (s->rejected && heard) s->owed = q == F_EOP ? OWED_LAST : OWED_REFUSED;
    else if (s->rejected && !(q == F_EOP && (s->owed == OWED_LAST || s->owed == OWED_UNHEARD))) {
        /* a page of which nothing came: with more to follow, or after another
         * that was owed, one may be gone for good */
        if (q != F_EOP || s->owed) s->missing = 1;
        if (q == F_EOP || s->owed != OWED_REFUSED) s->owed = OWED_UNHEARD;
    }
    respond(s, resp, resp == F_MCF && q == F_MPS ? CAR_NONE : CAR_CMD);
}

/* The page's answer waits for t30_answer. The page does not count as
 * confirmed yet, and only a command may come: the same again, a DCS or DCN */
static void hold_page(t30_t *s, int q, int resp)
{
    int quiet = s->carrier == CAR_DONE;     /* the page's receiver is off already */
    if (s->told) s->pages--;
    s->told = 0;
    s->held = HELD_PAGE;
    s->let = 0;
    s->hq = (uint8_t)q;
    s->hresp = (uint8_t)resp;
    s->lastq_ok = s->eom = s->done = s->rejected = 0;
    s->carrier = CAR_CMD;
    if (!quiet) listen(s, W_CMD);
}

/* t30_answer has spoken, and the line is free for the answer: a command that
 * comes again ends first. FRAME_MS: nobody said that its signal went */
static void let_go(t30_t *s)
{
    static const uint8_t say[4] = { 0, F_MCF, F_RTN, F_RTP };
    int resp;
    if (s->st != ST_LISTEN || s->stop || (s->sig && s->now - s->let_t < MS(FRAME_MS))) return;
    if (s->held == HELD_NEXT) {
        s->held = HELD_NO;
        s->let = 0;
        go_on(s, s->hq);
        return;
    }
    if (s->held == HELD_CFR) {
        s->held = HELD_NO;
        respond(s, F_CFR, CAR_NONE);
        return;
    }
    resp = s->let > 1 ? say[s->let - 1] : s->hresp;
    s->held = HELD_NO;
    if (resp != F_RTN) {
        s->pages++;
        s->told = 1;
        s->progress = s->now;
        s->losses = 0;
    }
    answer_page(s, s->hq, resp, 1);
}

static void post_message(t30_t *s, int q)
{
    int resp, heard = s->open;
    uint32_t since = s->now - s->cmd_t;
    if (!s->have_dcs || s->ecm) return;     /* 5.3.6.1.6 note 1 */
    if (s->held) { tell(s, T30_LOG_REPEAT, 0, q, NULL, 0, 0); return; }
    s->cmd_t = s->now;
    /* Our response was lost and the command comes again. A page that never
     * reached us looks the same after an MPS, but takes longer */
    if (!s->open && s->carrier != CAR_BROKEN && s->lastq_ok && s->lastq == q &&
        (q != F_MPS || since < MS(REPEAT_MS))) {
        tell(s, T30_LOG_REPEAT, 0, q, NULL, 0, 0);
        respond(s, s->resp, s->next);
        return;
    }
    resp = judge_page(s);
    if (s->cfg.hold && heard && !s->stop) hold_page(s, q, resp);
    else answer_page(s, q, resp, heard);
}

static void new_block(t30_t *s)
{
    memset(s->map, 0, sizeof s->map);
    s->nframes = 0;
    s->short_fn = -1;
    s->any = 0;
}

/* what there is of a block goes to the owner; 1: all of it. After a hole the
 * rest still helps MH and MR, which find the next EOL, but no other */
static int give_block(t30_t *s)
{
    int fs = s->is64 ? 64 : 256, k, whole = 1;
    open_page(s);
    for (k = 0; k < s->nframes; k++) {
        if (!have(s, k)) { whole = 0; s->hole = 1; continue; }
        if (s->hole && s->page.coding != T4_MH && s->page.coding != T4_MR) continue;
        if (s->cfg.write) s->cfg.write(s->cfg.user, s->u.block + (long)k * fs, k == s->short_fn ? s->short_len : fs);
    }
    return whole;
}

/* after a block or a page: what the command said comes next */
static void after_block(t30_t *s, int q, int resp)
{
    s->lastq = (uint8_t)q;
    s->lastq_ok = 1;
    s->eom = q == F_EOM;
    s->done = q == F_EOP && !s->rejected;
    new_block(s);
    respond(s, resp, q == F_EOM || q == F_EOP ? CAR_CMD : CAR_NONE);
}

/* The numbers of a block that is there: do they go on from the last one's? If
 * not, the sender took an answer of ours for another block's, and what is
 * between them is lost */
static void count_block(t30_t *s, int page, int block)
{
    int first;
    if (s->open && s->opc >= 0 && page != s->opc) {
        close_page(s, 0, -1, 0);
        s->missing = 1;
    }
    first = !s->open;
    open_page(s);
    if (first ? s->bc0 >= 0 && block != s->bc0 : s->conf && block != (uint8_t)(s->cbc + 1)) s->hole = 1;
    if (first && s->bc0 < 0) s->bc0 = (int16_t)block;
}

/* PPS (A.4.3): fif is FCF2, page, block, frames - 1 */
static void pps(t30_t *s, const uint8_t *fif, int n)
{
    int q, k, missing = 0;
    if (!s->have_dcs || !s->ecm || n < 4) return;
    q = t30_q(fif[0]);
    if (q < 0) return;
    if (s->conf && fif[1] == s->cpc && fif[2] == s->cbc) {
        /* confirmed before: our MCF was lost. Not once more to the owner */
        tell(s, T30_LOG_REPEAT, 0, F_PPS, NULL, 0, 0);
        new_block(s);
        respond(s, F_MCF, s->lastq == F_EOM || s->lastq == F_EOP ? CAR_CMD : CAR_NONE);
        return;
    }
    /* After a PPR some count only the frames sent again: the largest count
     * is the block's */
    s->ppc = fif[1];
    if (fif[3] + 1 > s->nframes) s->nframes = (int16_t)(fif[3] + 1);
    for (k = s->nframes; k < 256; k++) if (have(s, k)) s->nframes = (int16_t)(k + 1);
    if (s->short_fn >= 0 && s->short_fn != s->nframes - 1) {
        s->map[s->short_fn >> 3] &= (uint8_t)~(1u << (s->short_fn & 7));
        s->short_fn = -1;
    }
    for (k = 0; k < s->nframes; k++) missing += !have(s, k);
    if (missing) {
        respond(s, F_PPR, CAR_NONE);
        return;
    }
    count_block(s, fif[1], fif[2]);
    give_block(s);
    s->conf = 1;
    s->cpc = fif[1];
    s->cbc = fif[2];
    s->progress = s->now;
    s->losses = 0;
    if (q) {
        s->rejected = s->hole;
        if (s->hole) s->missing = 1;            /* a block was given up, and the sender goes on */
        close_page(s, !s->hole, -1, 0);
        s->ppc = -1;
    }
    after_block(s, q, F_MCF);
}

/* EOR (A.4.3): the sender gives the missing frames up */
static void eor(t30_t *s, const uint8_t *fif, int n)
{
    int q;
    if (!s->have_dcs || !s->ecm || n < 1) return;
    q = t30_q(fif[0]);
    if (q < 0) return;
    if (s->nframes || s->any) {
        give_block(s);
        s->hole = 1;
    } else if (s->resp != F_ERR) return;        /* nothing is asked for: no response to it */
    else tell(s, T30_LOG_REPEAT, 0, F_EOR, NULL, 0, 0);
    if (q) {
        s->rejected = s->rejected || s->hole;
        s->missing = 1;                 /* A.4.3: it is the next page that comes */
        close_page(s, 0, -1, 0);
        s->ppc = -1;
    }
    s->conf = 0;
    after_block(s, q, F_ERR);
}

static void got_dcs(t30_t *s, const uint8_t *fif, int n)
{
    t30_page p;
    int mode, ecm, is64;
    if (n < 3) return;                  /* Table 2 note 5: 24 bits at least */
    /* before anything of a page came: our answer was not heard */
    if (s->have_dcs && (!s->resp || (s->resp == F_CFR && s->carrier == CAR_NONE)))
        tell(s, T30_LOG_REPEAT, 0, F_DCS, NULL, 0, 0);
    /* a page whose answer still waits was never confirmed either */
    if (s->open || s->held == HELD_PAGE) s->owed = OWED_LEFT;
    s->held = HELD_NO;
    close_page(s, 0, s->ecm ? -1 : 0, 0);       /* a page that the sender left */
    if (!t30_get_dcs(fif, n, &s->cfg, &p, &mode, &ecm, &is64)) {
        hang(s, T30_INCOMPATIBLE);
        return;
    }
    s->page = p;
    s->mode = (uint8_t)mode;
    s->ecm = (uint8_t)ecm;
    s->is64 = (uint8_t)is64;
    s->have_dcs = 1;
    s->eom = s->done = s->lastq_ok = s->conf = s->longnext = s->rejected = 0;
    s->crps = s->t2s = s->resp = 0;         /* nothing is answered to this one yet */
    s->ppc = -1;
    new_block(s);
    if (s->sg) {
        /* F.3.2.1: ECM always, no TCF, never FTT. Note 33: the rate's bits say nothing */
        s->ecm = 1;
        s->mode = FP_V27_2400;
        respond(s, F_CFR, CAR_NONE);
        return;
    }
    listen(s, W_TCF);
}

/* TCF is over: was it good? Its 1.5 s must hold 1 s of zeros without one
 * error. At 14400 bit/s and an error rate of 1 in 10000, too much for a page
 * without ECM, one in three passes; at 1 in 100000 nearly all do */
static void judge_tcf(t30_t *s)
{
    int ok = (s->cfg.modes >> s->mode & 1u) && s->zmax >= (uint32_t)t30_rate(s->mode);
    int rate = t30_rate(s->mode);
    tell(s, T30_LOG_TCF, 0, 0, NULL, 0, rate ? (int)(s->zmax * 10u / ((unsigned)rate / 100u)) : 0);
    if (ok && s->cfg.hold && !s->cfr_free && !s->stop) {
        s->held = HELD_CFR;
        s->let = 0;
        s->carrier = CAR_CMD;
        listen(s, W_CMD);
        return;
    }
    respond(s, ok ? F_CFR : F_FTT, ok ? CAR_NONE : CAR_CMD);
}

static void command(t30_t *s, int fcf, const uint8_t *fif, int n)
{
    int m;
    switch (fcf) {
    case F_TSI: t30_get_id(s->far_id, fif, n); return;
    case F_DCS: got_dcs(s, fif, n); return;
    case F_MPS: case F_EOM: case F_EOP: post_message(s, fcf); return;
    case F_PMPS: case F_PEOM: case F_PEOP: post_message(s, fcf & ~8); return;   /* no operator here */
    case F_PPS:
        s->longnext = 0;                /* the page after CTC has been: short again */
        pps(s, fif, n);
        return;
    case F_EOR: eor(s, fif, n); return;
    case F_CTC:
        if (!s->have_dcs || !s->ecm || n < 2 || s->sg) return;      /* F.3.4 note 1: not over V.34 */
        m = t30_get_rate(fif);
        if (m == FP_NONE || !(s->cfg.modes >> m & 1u)) return;
        s->mode = (uint8_t)m;
        s->longnext = 1;                /* 5, note 5 */
        respond(s, F_CTR, CAR_NONE);
        return;
    case F_RR:                          /* we are always ready: what was said, again */
        if (s->ecm && s->lastq_ok) respond(s, s->resp, s->next);
        return;
    case F_CRP:
        if (s->held) return;            /* there is no answer yet to say again */
        if (!s->have_dcs) {
            if (!reached(s->now, s->phase_end)) go_after(s, J_DIS);
            return;
        }
        if (s->resp && s->crps < TRIES) { s->crps++; go_after(s, J_RESP); }
        return;
    default: return;    /* our own DIS heard again, options we do not have */
    }
}

/* ------------------------------------------------------------ sending */

static int lower(t30_t *s, int by)
{
    int r = s->rate34 - by;
    if (s->rate34 <= 2400) return 0;
    s->rate34 = (uint16_t)(r < 2400 ? 2400 : r);
    s->pump.v34(s->pump.user, T30_V34_RATES, s->rate34);
    return 1;
}

static int fall_back(t30_t *s)
{
    int m;
    if (s->sg) return lower(s, s->rate34 > 14400 ? 4800 : 2400);
    m = t30_slower(t30_dis_modes(s->fdis) & s->cfg.modes, s->mode);
    if (m == FP_NONE) return 0;
    s->mode = (uint8_t)m;
    s->low_tries = 0;
    return 1;
}

/* the DCS for the page and mode in force */
static void make_dcs(t30_t *s)
{
    while (!s->sg && s->page.max_rate && t30_rate(s->mode) > s->page.max_rate && fall_back(s)) ;
    s->dcs_n = (uint8_t)t30_put_dcs(s->dcs, &s->page, s->mode, s->ecm, s->is64, s->fdis, s->fdis_n);
}

/* How a page is best sent. Without ECM MH goes before MR when the program has
 * it: an error in MR runs on into the next rows and is noticed less often. With
 * cfg.hold the choice is the program's */
static int best_form(const t30_t *s, const t30_page *p, t30_page *w)
{
    if (!t30_fit(&s->cfg, p, s->fdis, s->fdis_n, s->ecm, s->no, w)) return 0;
    if (!s->ecm && !s->cfg.hold && w->coding == T4_MR && (s->cfg.codings & ~(unsigned)s->no) >> T4_MH & 1u) w->coding = T4_MH;
    return 1;
}

static int ask_page(t30_t *s, const t30_page *w)
{
    t30_page p;
    memset(&p, 0, sizeof p);
    if (!s->cfg.next_page(s->cfg.user, &p, w) || !t30_same(w, &p)) return 0;
    s->page = p;
    return 1;
}

/* The page as the far end can take it: asked for again if that is not how it
 * is, each coding once at most, so that this ends whatever the far end says
 * and the program answers. 0: there is no such way */
static int fit_page(t30_t *s)
{
    uint8_t old = s->no;        /* refused for the pages before: tried last */
    int asked = 0;
    t30_page w;
    for (;;) {
        int way = best_form(s, &s->page, &w), same = way && t30_same(&w, &s->page);
        if (same && !asked) return 1;
        if (way && !(s->no >> w.coding & 1u)) {
            if (ask_page(s, &w)) return 1;
            /* its own form after all (MH was only our wish), from its
             * beginning: asking may have moved the program */
            if (same && s->cfg.rewind) { s->cfg.rewind(s->cfg.user); return 1; }
            asked = 1;
            s->no |= (uint8_t)(1u << w.coding);
        } else if (old) {
            s->no &= (uint8_t)~old;
            old = 0;
        } else return 0;
    }
}

static void fresh_page(t30_t *s)
{
    s->eof = s->over = s->retx = 0;
    s->carry = -1;
    s->bc = 0;
    s->ppr = s->ctcs = 0;
    s->nframes = 0;
}

/* the document's next page; 0: none */
static int take_page(t30_t *s)
{
    memset(&s->page, 0, sizeof s->page);
    if (!s->cfg.next_page(s->cfg.user, &s->page, NULL)) return 0;
    fresh_page(s);
    s->page_tries = 0;
    return 1;
}

static void send_cmd(t30_t *s)
{
    s->tries++;
    go_after(s, s->cmd == F_DCS ? J_DCS : J_CMD);
}

static void new_cmd(t30_t *s, int cmd)
{
    s->cmd = (uint8_t)cmd;
    s->tries = s->rr = s->odd = 0;
}

/* D of Figure 5-2a */
static void start_dcs(t30_t *s)
{
    if (!fit_page(s)) { hang(s, T30_INCOMPATIBLE); return; }
    make_dcs(s);
    new_cmd(s, F_DCS);
    send_cmd(s);
}

/* cfg.hold: what comes next waits for t30_answer, and the far end is listened to */
static void hold_next(t30_t *s, int next)
{
    s->held = HELD_NEXT;
    s->hq = (uint8_t)next;
    s->wait = W_REDIS;
}

static void got_dis(t30_t *s, const uint8_t *fif, int n)
{
    unsigned modes;
    if (n < 3) return;
    if (n > T30_FIF_MAX) n = T30_FIF_MAX;
    memcpy(s->fdis, fif, (size_t)n);
    s->fdis_n = (uint8_t)n;
    s->have_dis = 1;
    modes = t30_dis_modes(fif) & s->cfg.modes;
    if (!s->sg && s->cfg.v34 && s->wait == W_DIS && !s->v8_done && s->v8n < V8_TRIES && t30_bit(fif, n, 6)) {
        /* 6.1.4: it has V.8, and we heard nothing of it: CI, for its ANSam */
        go_after(s, J_V8);
        return;
    }
    if (!t30_bit(fif, n, 10) || (!modes && !s->sg)) { hang(s, T30_INCOMPATIBLE); return; }
    /* it may say something else after an EOM; the rate never goes up again */
    s->ecm = s->sg || (s->cfg.ecm && t30_bit(fif, n, 27));      /* clause 6: V.34 has it always */
    s->is64 = s->ecm && t30_bit(fif, n, 7);
    if (s->sg) s->mode = FP_V27_2400;   /* note 33: bits 11 to 14 of the DCS are 0 */
    else if (!(modes >> s->mode & 1u)) s->mode = (uint8_t)t30_slower(modes, FP_NONE);
    if (s->held || (s->cfg.hold && !s->page.width)) { hold_next(s, NEXT_TRAIN); return; }
    if (!s->page.width && !take_page(s)) { hang(s, T30_OK); return; }
    start_dcs(s);
}

/* MPS, EOM or EOP: is there a page after this one, and is the DCS its own? */
static int what_next(t30_t *s)
{
    t30_page p, w;
    uint8_t f[T30_FIF_MAX];
    int n;
    memset(&p, 0, sizeof p);
    if (!s->cfg.peek_page || !s->cfg.peek_page(s->cfg.user, &p)) return F_EOP;
    if (!best_form(s, &p, &w)) return F_EOM;
    n = t30_put_dcs(f, &w, s->mode, s->ecm, s->is64, s->fdis, s->fdis_n);
    return n == s->dcs_n && !memcmp(f, s->dcs, (size_t)n) ? F_MPS : F_EOM;
}

static void page_sent(t30_t *s)
{
    if (!s->ecm) {
        s->q = (uint8_t)what_next(s);
        new_cmd(s, s->q);
    } else {
        if (!s->retx) s->q = s->over ? (uint8_t)what_next(s) : 0;
        new_cmd(s, F_PPS);
    }
    send_cmd(s);
}

/* phase B again: the far end sends its DIS (T of Figure 5-2a), or we go on
 * with what it said before */
static void phase_b(t30_t *s)
{
    s->wait = W_REDIS;
    if (s->st == ST_LISTEN && s->sig) { s->st = ST_TAIL; s->job = J_LISTEN; s->at = s->now + MS(TAIL_MS); }
    else go(s, J_LISTEN, DEAF_MS);
}

static void go_on(t30_t *s, int next)
{
    uint8_t f[T30_FIF_MAX], n = s->dcs_n;
    /* after another page: peek_page had one, and the far end was told */
    if (!take_page(s)) { hang(s, n ? T30_PAGE_LOST : T30_OK); return; }
    if (next == NEXT_PHASE_B) { phase_b(s); return; }
    if (next == NEXT_TRAIN) { start_dcs(s); return; }
    memcpy(f, s->dcs, sizeof f);
    if (!fit_page(s)) { hang(s, T30_INCOMPATIBLE); return; }
    make_dcs(s);
    if (n != s->dcs_n || memcmp(f, s->dcs, n)) start_dcs(s);    /* not the page we were told of */
    else go_after(s, J_PAGE);
}

/* the page is confirmed */
static void page_good(t30_t *s, int next)
{
    s->pages++;
    s->pc++;
    s->progress = s->now;
    s->losses = 0;
    if (s->q == F_EOP) { hang(s, T30_OK); return; }
    if (s->q == F_EOM) next = NEXT_PHASE_B;
    if (s->cfg.hold) hold_next(s, next); else go_on(s, next);
}

/* the page was refused: once more from its beginning, slower. With cfg.hold
 * the program says what comes, and how often */
static void page_bad(t30_t *s, int next)
{
    if (s->cfg.hold) {
        fall_back(s);
        hold_next(s, s->q == F_EOM ? NEXT_PHASE_B : next);
        return;
    }
    if (++s->page_tries >= PAGE_TRIES || !s->cfg.rewind) { hang(s, T30_PAGE_REJECTED); return; }
    s->cfg.rewind(s->cfg.user);
    fresh_page(s);
    fall_back(s);
    if (s->q == F_EOM || next == NEXT_PHASE_B) phase_b(s);
    else start_dcs(s);
}

/* PPR (A.4.4): the frames asked for go again. After four, slower with CTC;
 * at the slowest rate only as long as it helps, then EOR. Over V.34 no CTC
 * is needed (F.3.4 note 1): after two, a new start of the control channel */
static void ppr(t30_t *s, const uint8_t *fif, int n)
{
    int k, left = 0, slower = 0;
    if (n < 32 || !s->nframes) return;  /* no PPS goes without a frame before it */
    memcpy(s->map, fif, 32);
    for (k = 0; k < s->nframes; k++) left += have(s, k);
    if (!left) {                        /* none that we have: the last one, then PPS again */
        k = s->nframes - 1;
        s->map[k >> 3] |= (uint8_t)(1u << (k & 7));
        left = 1;
    }
    s->retx = 1;
    if (++s->ppr < (s->sg ? 2 : 4)) { go_after(s, J_PAGE); return; }
    s->ppr = 0;
    s->ctcs++;
    if (s->ctcs > CTC_MAX || (!(slower = fall_back(s)) && s->ctc_left <= left && s->ctcs > 1)) {
        /* the page is lost, and with it the document: the far end is told
         * that nothing follows */
        s->q = F_EOP;
        new_cmd(s, F_EOR);
    } else {
        s->ctc_left = (int16_t)left;
        if (s->sg) {
            if (slower) {
                s->ccup = 0;
                s->pump.v34(s->pump.user, T30_V34_RETRAIN, 0);
            }
            go(s, J_PAGE, 0);
            return;
        }
        make_dcs(s);
        new_cmd(s, F_CTC);
    }
    send_cmd(s);
}

static void block_good(t30_t *s)
{
    s->progress = s->now;
    s->losses = 0;
    s->bc++;
    s->ppr = s->ctcs = s->retx = 0;
    s->nframes = 0;
    go_after(s, J_PAGE);
}

static void again(t30_t *s)
{
    if (s->rr) {
        if (reached(s->now, s->t5_end) || s->rr_tries >= TRIES) { hang(s, T30_NO_REPLY); return; }
        s->rr_tries++;
        go_after(s, J_CMD);
    } else if (s->tries >= TRIES) hang(s, s->odd ? T30_PROTOCOL : T30_NO_REPLY);
    else send_cmd(s);
}

static void response(t30_t *s, int fcf, const uint8_t *fif, int n)
{
    int post = s->cmd == F_MPS || s->cmd == F_EOM || s->cmd == F_EOP || (s->cmd == F_PPS && s->q);

    /* over V.34 it hears us while it speaks, but no answer comes before the
     * command: this one is to an earlier one, or was sent again unasked */
    if (s->sg && s->st == ST_TX && !said(s)) return;
    if (fcf == F_CSI) { t30_get_id(s->far_id, fif, n); return; }
    if (fcf == F_CRP) { again(s); return; }
    if (fcf == F_RNR && (post || s->cmd == F_PPS || s->cmd == F_EOR)) {
        /* A.5.4: RR until it is ready, T5 at most */
        if (!s->rr) s->t5_end = s->now + MS(T5_MS);
        s->rr = 1;
        s->rr_tries = 0;
        again(s);
        return;
    }
    switch (s->cmd) {
    case F_DCS:
        if (fcf == F_CFR) { s->low_tries = 0; go_after(s, J_PAGE); return; }
        if (fcf == F_FTT) {
            if (!fall_back(s) && ++s->low_tries >= TRIES) hang(s, T30_TRAIN_FAILED);
            else start_dcs(s);
            return;
        }
        if (fcf == F_DIS) {
            /* it did not hear our DCS: Figure 5-2a's third try, then A */
            if (s->tries >= TRIES) { hang(s, T30_NO_REPLY); return; }
            send_cmd(s);
            return;
        }
        break;
    case F_CTC:
        if (fcf == F_CTR) { s->longnext = 1; go_after(s, J_PAGE); return; }
        break;
    case F_EOR:
        if (fcf == F_ERR || fcf == F_PIN || fcf == F_MCF) { hang(s, T30_PAGE_REJECTED); return; }
        break;
    case F_PPS:
        if (fcf == F_PPR) { ppr(s, fif, n); return; }
        if (fcf == F_MCF && !s->q) { block_good(s); return; }
        /* fall through */
    default:
        if (!post) break;
        if (fcf == F_MCF) { page_good(s, NEXT_PAGE); return; }
        if (fcf == F_RTP) { page_good(s, NEXT_TRAIN); return; }
        if (fcf == F_PIP) { page_good(s, NEXT_PHASE_B); return; }
        if (fcf == F_RTN) { page_bad(s, NEXT_TRAIN); return; }
        if (fcf == F_PIN) { page_bad(s, NEXT_PHASE_B); return; }
        break;
    }
    /* our own command heard again is not odd; the rest waits for its timer */
    if (fcf != s->cmd && fcf != F_TSI && fcf != F_DCS) s->odd = 1;
}

/* ------------------------------------------------------------ events */

static void got_frame(t30_t *s)
{
    const uint8_t *f = s->vbuf, *fif = f + 3;
    int n = s->vlen - 3, fcf;
    if (n < 0 || f[0] != 0xFF || (f[1] & 0xEF) != W_CTL) return;        /* 5.3.4, 5.3.5 */
    fcf = t30_rev8(f[2]) & 0x7F;        /* X says only who sent it */
    tell(s, T30_LOG_FRAME, 0, t30_rev8(f[2]), fif, n, 0);
    s->bad = 0;
    if (fcf == F_DCN) {
        /* no page is good because of a DCN; one that was confirmed stays so */
        finish(s, s->cfg.sending ? T30_FAR_DISCONNECT : s->done ? well(s) :
                  s->rejected ? T30_PAGE_REJECTED : T30_FAR_DISCONNECT);
        return;
    }
    switch (s->wait) {
    case W_DIS:
    case W_REDIS:
        if (fcf == F_CSI) t30_get_id(s->far_id, fif, n);
        else if (fcf == F_DIS) got_dis(s, fif, n);
        break;
    case W_RESP: response(s, fcf, fif, n); break;
    default:     command(s, fcf, fif, n); break;
    }
}

/* what was sent is out */
static void sent(t30_t *s)
{
    int job = s->job;
    if (job == J_DCN) {
        /* over V.34 it is only in the pump by now */
        if (s->sg) go(s, J_END, 200); else finish(s, s->why);
        return;
    }
    if (job == J_DCS && !s->sg) { go(s, J_TCF, TURN_MS); return; }
    if (job == J_PAGE) { page_sent(s); return; }
    s->wait = job == J_TCF || job == J_CMD || job == J_DCS ? W_RESP : W_CMD;
    go(s, J_LISTEN, DEAF_MS);
}

/* the page's signal ended, or could not be trained on */
/* The recipient, too, may ask for less when the control channel starts again
 * (F.3.4.2): when an eighth of the frames was bad. When next to none was good
 * small steps would use up the sender's patience, so a third is taken off;
 * but not when the line's error was right for the rate: then it was a slip,
 * which spoils a block at any. fit: what that error is right for, 0 not known */
static void too_fast(t30_t *s, int fit)
{
    int good = s->pgood, bad = s->pbad, to = s->rate34;
    s->pgood = s->pbad = 0;
    if (bad < 4 || bad * 8 < good + bad) return;
    if (good * 8 <= bad && fit < s->rate34) to = to * 2 / 3 / 2400 * 2400;
    else to -= bad > good ? 4800 : 2400;
    if (fit && fit < to) to = fit;
    lower(s, s->rate34 - to);
}

static void page_over(t30_t *s, int failed)
{
    if (s->wait == W_TCF) {
        /* after a failure the signal is still there: FTT when it must be over */
        if (failed) { s->zmax = 0; s->pst = FP_RX_WAIT; s->at = s->base_at; }
        else judge_tcf(s);
        return;
    }
    tell(s, T30_LOG_SIGNAL, 0, 0, NULL, 0, failed ? -1 : 0);
    if (s->ecm) s->carrier = s->rcp_seen ? CAR_DONE : CAR_BROKEN;
    else {
        if (s->open) {
            /* RTC's last one may be in an octet that was not filled */
            if (s->noct) s->rbuf[s->rlen++] = s->oct;
            s->oct = s->noct = 0;
            flush_page(s);
            if (failed) s->broken = 1;
        }
        s->carrier = s->open && s->ended_ok && !s->broken ? CAR_DONE : CAR_BROKEN;
        s->page_t = s->now;
    }
    listen(s, W_CMD);
}

/* ---- Annex F: what the pump told */

/* The control channel is down: all wait for it, and what was half sent goes
 * again. Not MCF: the far end may have it, or one before it, and have sent the
 * next block by the time the channel is back; MCF would then be that block's.
 * Who has none asks once more */
static void cc_lost(t30_t *s)
{
    if (s->st == ST_LISTEN) {
        if (s->pst == FP_RX_WAIT) s->at = s->base_at = s->now + MS(HOLD_MS);
    } else if ((s->st == ST_TX || s->st == ST_GAP) && s->job == J_RESP && s->resp == F_MCF && !s->stop) {
        s->wait = W_CMD;
        go(s, J_LISTEN, 0);
    } else if (s->st == ST_TX && s->job != J_PAGE) go(s, s->stop ? J_DCN : s->job, 0);
}

static void cc_up(t30_t *s)
{
    if (s->sg == SG_START) {
        s->sg = SG_UP;
        s->heard = 1;
        s->phase_end = s->now + MS(T1_MS);      /* F.3.2 note: T1 anew when V.8 is through */
        if (s->cfg.sending) listen(s, W_DIS); else go(s, J_DIS, 0);
        return;
    }
    if (s->st == ST_LISTEN) listen(s, s->wait);
    else if (s->st == ST_GAP && s->job != J_END) s->at = s->now;
    else if (s->st == ST_TX && s->job == J_PAGE) {
        if (s->stop) { go(s, J_DCN, 0); return; }
        /* The block broke off: PPS counts all of it, and the far end asks for
         * what it has not */
        if (!s->tend) while (next_fcd(s)) { }
        page_sent(s);
    }
}

static void no_v34(t30_t *s)
{
    s->sg = SG_NO;
    if (s->cfg.calling) { listen(s, W_DIS); return; }
    s->phase_end = s->now + MS(T1_MS);
    go(s, J_DIS, 0);                    /* the pump has made the silence before it */
}

static void v34_events(t30_t *s)
{
    unsigned ev = s->vev;
    s->vev = 0;
    if (ev & VE(T30_EV_NO_V34)) {
        if (s->sg == SG_START) no_v34(s); else finish(s, gone(s));
        return;
    }
    if (ev & VE(T30_EV_FAILED)) {
        finish(s, s->sg == SG_START ? T30_TRAIN_FAILED : s->stop || s->job == J_DCN || s->job == J_END ? s->why : gone(s));
        return;
    }
    if (ev & (VE(T30_EV_PC_DOWN) | VE(T30_EV_RETRAIN))) {
        if (s->st == ST_LISTEN && s->pst == FP_RX_DATA) page_over(s, 0);
        if ((ev & VE(T30_EV_RETRAIN)) && s->sg == SG_UP && ++s->losses > LOSSES) { finish(s, gone(s)); return; }
        if (!s->ccup) cc_lost(s);
    }
    if (ev & VE(T30_EV_CC_UP)) cc_up(s);
}

void t30_v34_event(t30_t *s, t30_v34_ev what, int arg)
{
    if (!s->sg || s->st == ST_END) return;
    /* at once: a tick later the control channel has begun without it */
    if ((what == T30_EV_PC_DOWN || what == T30_EV_RETRAIN) && !s->cfg.sending && s->st == ST_LISTEN && s->pst == FP_RX_DATA)
        too_fast(s, what == T30_EV_PC_DOWN ? arg : 0);
    s->ccup = what == T30_EV_CC_UP;
    if (what == T30_EV_NO_V34) s->v8_done = arg != 0;
    if (what == T30_EV_CC_UP) {
        s->rate34 = (uint16_t)arg;
        memset(&s->vrx, 0, sizeof s->vrx);
        s->mute = 0;
        s->idle = 0;
    }
    /* Its first bits come before the tick. A page may come as soon as our
     * answer is half out, when it is the second of its kind */
    if (what == T30_EV_PC_UP && !s->cfg.sending && s->have_dcs && s->carrier <= CAR_BROKEN && !s->stop &&
        (s->st == ST_LISTEN || (s->st == ST_TX && s->job == J_RESP))) {
        s->carrier = CAR_BROKEN;
        listen(s, W_CMD);
        s->pst = FP_RX_DATA;
        s->pgood = s->pbad = 0;
        memset(&s->prx, 0, sizeof s->prx);
        s->at = s->now + MS(5000u + block_ms(s));
        tell(s, T30_LOG_SIGNAL, 0, 0, NULL, 0, 1);
    }
    s->vev |= (uint8_t)VE(what);
}

static void timeout(t30_t *s)
{
    switch (s->st) {
    case ST_NEW:
        if (s->cfg.v34) {
            s->phase_end = s->now + MS(T0_MS);
            start_v34(s, 0);
            return;
        }
        if (s->cfg.after_v8) {
            s->phase_end = s->now + MS(T1_MS);
            go(s, J_DIS, 0);
            s->at = s->now + (uint32_t)s->cfg.after_v8;
            return;
        }
        if (!s->cfg.calling) { go(s, J_CED, ANSWER_MS); return; }
        s->phase_end = s->now + MS(T0_MS);
        /* fall through */
    cng:
        s->st = ST_CNG;
        s->wait = W_DIS;
        s->at = s->now + MS(CNG_ON_MS);
        line(s, T30_LINE_CNG, FP_NONE, 0);
        return;
    case ST_CNG: listen(s, W_DIS); return;
    case ST_CED:
        s->phase_end = s->now + MS(T1_MS);
        go(s, J_DIS, TURN_MS);
        return;
    case ST_TAIL: go(s, s->job, TURN_MS); return;
    case ST_GAP:  start_job(s); return;
    case ST_TX:   finish(s, s->job == J_DCN || s->stop ? s->why : T30_LOST); return;
    case ST_V8:   finish(s, s->cfg.calling && !s->heard ? T30_NO_ANSWER : T30_LOST); return;
    case ST_LISTEN: break;
    default: return;
    }
    if (s->sg && !s->ccup && s->pst == FP_RX_WAIT) { finish(s, gone(s)); return; }
    if (s->held == HELD_NEXT) { listen(s, W_REDIS); return; }
    switch (s->wait) {
    case W_DIS:
        if (reached(s->now, s->phase_end)) { hang(s, s->heard ? T30_NOT_FAX : T30_NO_ANSWER); return; }
        if (!s->heard) goto cng;
        listen(s, W_DIS);
        return;
    case W_REDIS: start_dcs(s); return;
    case W_RESP:  tell(s, T30_LOG_TIMEOUT, 0, 0, NULL, 0, 0); again(s); return;
    case W_TCF:   judge_tcf(s); return;
    default: break;
    }
    if (s->pst == FP_RX_TRAIN || s->pst == FP_RX_DATA) { page_over(s, s->pst == FP_RX_TRAIN); return; }
    if (s->held) { listen(s, W_CMD); return; }  /* it is we who are late */
    if (crp_due(s)) { s->crps++; go(s, J_CRP, 0); return; }
    if (!s->have_dcs || s->eom) {
        /* R of Figure 5-2b: DIS until T1, and again after EOM */
        if (s->eom) {
            s->eom = s->have_dcs = 0;
            s->phase_end = s->now + MS(T1_MS);
        }
        if (reached(s->now, s->phase_end)) hang(s, T30_NOT_FAX);
        else go(s, J_DIS, 0);
        return;
    }
    if (s->done) { finish(s, well(s)); return; }        /* confirmed; only the DCN is missing */
    tell(s, T30_LOG_TIMEOUT, 0, 0, NULL, 0, 0);
    /* Figure 5-2b gives up here without ECM, and asks once more with it. A
     * command that was lost twice comes after 10 s, so T2 has three turns */
    if (s->carrier != CAR_BROKEN && ++s->t2s < TRIES) { listen(s, W_CMD); return; }
    finish(s, s->rejected ? T30_PAGE_REJECTED : T30_LOST);
}

static void events(t30_t *s)
{
    int ev = s->ev;
    s->ev = 0;
    if (s->sg) {
        /* a frame may come while one goes out, and both end at once */
        if ((ev & EV_FRAME) && (s->st == ST_LISTEN || (s->st == ST_TX && s->job != J_PAGE && s->job != J_DCN && !s->stop))) got_frame(s);
        if ((ev & EV_SENT) && s->st == ST_TX) sent(s);
        if ((ev & EV_MUTE) && s->ccup && (s->st == ST_LISTEN || (s->st == ST_TX && s->job != J_PAGE))) {
            /* F.3.1.5. After the last page it is the far end that has gone */
            if (s->done) { finish(s, well(s)); return; }
            s->ccup = 0;
            s->pump.v34(s->pump.user, T30_V34_RETRAIN, 0);
            cc_lost(s);
        }
        return;
    }
    if (ev & EV_SENT) { if (s->st == ST_TX) sent(s); return; }
    if (ev & EV_FRAME) {
        if (s->st == ST_LISTEN) got_frame(s);
    }
    if ((ev & EV_CI) && s->cfg.v34 && !s->cfg.calling && s->st == ST_LISTEN && s->wait == W_CMD && !s->have_dcs && s->v8n <= V8_TRIES) {
        go(s, J_V8, 0);                 /* 6.1.4: ANSam again */
        return;
    }
    if (ev & EV_GONE) signal_off(s);
    if (s->st == ST_LISTEN && (ev & (EV_LOST | EV_FAIL))) page_over(s, !(ev & EV_LOST));
}

void t30_tick(t30_t *s)
{
    if (s->st == ST_END) return;
    s->now++;
    if (s->stop == 1 && !confirming(s)) {
        /* what is being sent ends first: t30_getbit gives no more */
        s->stop = 2;
        s->why = T30_OUR_STOP;
        if (s->sg == SG_START || (s->sg && s->pst == FP_RX_DATA && s->st == ST_LISTEN)) {
            finish(s, T30_OUR_STOP);    /* there is no way to say it */
            return;
        }
        if (s->st == ST_TX) {
            if (s->job != J_DCN) s->at = s->now + MS(s->sg ? 5000 : 3000);
        } else if ((s->st != ST_GAP && s->st != ST_TAIL) || s->job != J_DCN) go(s, J_DCN, TURN_MS);
    }
    if (s->stop && s->st == ST_TX && s->job != J_DCN && (s->ev & EV_SENT)) {
        s->ev = 0;
        go(s, J_DCN, TURN_MS);
    }
    if (s->ev) events(s);
    if (s->vev) v34_events(s);
    if (s->let && s->held) let_go(s);
    if (s->sg && s->rcp_seen == 1 && s->pst == FP_RX_DATA && s->st == ST_LISTEN) {
        s->rcp_seen = 2;                /* what follows is no data */
        s->pump.v34(s->pump.user, T30_V34_CONTROL, 0);
    }
    if (reached(s->now, s->at)) timeout(s);
    if (!(s->now & 8191) && s->st != ST_END &&
        (s->now >= MS(CALL_MS) || s->now - s->progress >= MS(PROGRESS_MS))) finish(s, T30_LOST);
}

/* ------------------------------------------------------------ the API */

int t30_init(t30_t *s, const t30_cfg *cfg, const t30_pump *pump)
{
    memset(s, 0, sizeof *s);
    if (!pump->line || !(cfg->modes & T30_MODES)) return -1;
    if (!cfg->calling != !cfg->sending) return -1;      /* polling: stage 4 */
    if (cfg->sending && (!cfg->next_page || !cfg->read)) return -1;
    if (cfg->v34 && (!pump->v34 || !cfg->ecm)) return -1;
    if (cfg->after_v8 && (cfg->sending || cfg->v34 || cfg->after_v8 < 0)) return -1;
    if (cfg->hold && cfg->ecm) return -1;
    if (cfg->nsf_len < 0 || cfg->nsf_len > (int)sizeof cfg->nsf) return -1;
    s->cfg = *cfg;
    s->cfg.id[20] = 0;
    s->cfg.modes &= T30_MODES;
    s->cfg.codings |= cfg->sending ? 0u : 1u << T4_MH;  /* T.4: every receiver has it */
    s->pump = *pump;
    s->st = ST_NEW;
    s->end = T30_RUNNING;
    s->carry = -1;
    s->short_fn = -1;
    s->ppc = s->opc = s->bc0 = -1;
    return 0;
}

void t30_stop(t30_t *s) { if (s->st != ST_END && !s->stop) s->stop = 1; }
int t30_answer(t30_t *s, int verdict)
{
    if (!s->cfg.hold || s->st == ST_END || s->stop || verdict < T30_OWN || verdict > T30_RTP) return -1;
    if (s->held >= HELD_PAGE) {
        if (s->let || (s->cfg.sending && verdict != T30_OWN)) return -1;
    } else if (s->cfg.sending) return -1;
    else {
        if (verdict != T30_OWN || s->cfr_free) return -1;
        s->cfr_free = 1;
        if (!s->held) return 0;
    }
    s->let = (uint8_t)(verdict + 1);
    s->let_t = s->now;
    return 0;
}
t30_end t30_ended(const t30_t *s) { return (t30_end)s->end; }
int  t30_bitrate(const t30_t *s) { return s->sg ? s->rate34 : t30_rate(s->mode); }
int  t30_ecm(const t30_t *s) { return s->ecm; }
const char *t30_far_id(const t30_t *s) { return s->far_id; }
int  t30_pages(const t30_t *s) { return s->pages; }

int t30_phase(const t30_t *s)
{
    if (s->cfg.sending) return 0;
    if (!s->have_dcs) return T30_PH_SETUP;
    if (s->wait == W_TCF) return T30_PH_TRAIN;
    return s->st == ST_LISTEN && s->pst == FP_RX_DATA ? T30_PH_PAGE : T30_PH_BETWEEN;
}

long t30_rows(const t30_t *s, long *bad)
{
    int on = !s->cfg.sending && !s->ecm && s->open;
    *bad = on ? t4_dec_bad(&s->u.dec) : 0;
    return on ? t4_dec_rows(&s->u.dec) : 0;
}

long t30_bad_run(const t30_t *s) { return s->cfg.sending || s->ecm ? 0 : t4_dec_bad_run(&s->u.dec); }

size_t t30_block(const t30_t *s, const uint8_t **data)
{
    int fs = s->is64 ? 64 : 256, k;
    if (s->cfg.sending || !s->ecm || !s->any) return 0;
    for (k = 0; k < 256 && have(s, k); k++)
        if (k == s->short_fn) { k++; break; }
    if (!k) return 0;
    *data = s->u.block;
    return (size_t)(k - 1) * fs + (k - 1 == s->short_fn ? s->short_len : fs);
}
