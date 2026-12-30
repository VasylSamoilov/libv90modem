/* T.30: the fax session, both roles, over an abstract pump, so that it can
 * be tested without audio. Time comes from t30_tick, 8000 a second. */
#ifndef V90M_FAX_T30_H
#define V90M_FAX_T30_H
#include <stddef.h>
#include <stdint.h>
#include "fpump.h"
#include "t4.h"

/* what the session asks of the line. One thing is sent or heard at a time */
typedef enum {
    T30_LINE_SILENT, T30_LINE_CNG, T30_LINE_CED, T30_LINE_SEND, T30_LINE_LISTEN,
    T30_LINE_V34            /* V.8, then V.34 (fp34.h), until the next call. short_train: the caller says CI first */
} t30_line;
/* requests to the V.34 pump, as fp34.h has them */
typedef enum {
    T30_V34_PRIMARY,        /* the source: the control channel off, the primary channel on */
    T30_V34_CONTROL,        /* the recipient: the block is over */
    T30_V34_RATES,          /* arg: the primary channel's new ceiling, bit/s */
    T30_V34_RETRAIN         /* the control channel is started anew */
} t30_v34;
typedef struct {
    void *user;
    /* SEND: mode, short_train; bits are taken from t30_getbit until it says
     * -1, then the owner calls t30_sent. LISTEN: mode is the page's (FP_NONE:
     * none); V.21 is always listened for with it, whichever comes first wins;
     * after a page's signal ended or failed the session asks to LISTEN anew.
     * CNG and CED: the bare tone until the next call, the session makes their
     * cadence. Called from t30_tick only, never from within the bits */
    void (*line)(void *user, t30_line what, fp_mode mode, int short_train);
    /* NULL: there is no V.34 pump. From t30_tick only, too */
    void (*v34)(void *user, t30_v34 what, int arg);
} t30_pump;

/* codings beyond t4.h's, as T.30 negotiates them; the session only carries
 * their octets. All need error correction, and who takes one of the last two
 * takes JPEG (notes 25, 50) */
#define T30_JBIG ((t4_coding)3)     /* T.85 */
#define T30_JPEG ((t4_coding)4)     /* T.4 Annex E: grey or colour */
#define T30_T43  ((t4_coding)5)     /* T.4 Annex G: the same without loss */
#define T30_T44  ((t4_coding)6)     /* T.4 Annex H, T.44 mode 1: layers; always colour, CIELAB only */
/* what a page of these is like, and what a receiver can take of them. None
 * of the JPEG ones: grey (L* only), 8 bits */
#define T30_K_COLOUR 0x01u      /* JPEG: L*a*b* */
#define T30_K_12BIT  0x02u      /* JPEG: 12 bits a component */
#define T30_K_FULL   0x04u      /* JPEG in colour: a* and b* in every pixel, else one for 2 by 2 (T.30's 4:1:1) */
#define T30_K_ILLUM  0x08u      /* JPEG: another illuminant than D50 */
#define T30_K_GAMUT  0x10u      /* JPEG: another gamut range than T.42's */
#define T30_K_TABLES 0x20u      /* JPEG, 8 bits: the Huffman tables are the preferred ones; only said, never refused */
#define T30_K_L0     0x40u      /* JBIG: another L0 than 128 */
/* COLOUR, 12BIT, ILLUM and GAMUT are T.43's as well; T.44's layers have all of the above */
#define T30_K_PLANES 0x80u      /* T.43: plane after plane, not stripes of 128 rows */
#define T30_K_ONEBIT 0x100u     /* T.43: one bit a colour. Never on the line (T.4 G.2.3: all colour machines
                                 * take it): it stays with the page for the program */
#define T30_K_LONG   0x200u     /* T.44: stripes of more than 256 rows */
/* T.44: what else than JPEG, MH and the page's own resolution is in it. To
 * receive, these follow from codings and resolutions */
#define T30_K_T43    0x400u     /* layers in T.43 */
#define T30_K_MR     0x800u     /* masks in MR, MMR, JBIG */
#define T30_K_MMR    0x1000u
#define T30_K_JBIG   0x2000u
#define T30_K_LOW100 0x4000u    /* layers of 100 dots an inch */
#define T30_K_LOW200 0x8000u    /* of 200, when the page has 400 */

/* a page's parameters */
typedef struct {
    int width;                  /* pixels: 1728, 2048, 2432 at 204 dots an inch, and their multiples */
    int xres, yres;             /* pixels a metre: 8031 by 3850, 7700, 15400; 16063 by 15400; 11811 by 11811;
                                 * in inches 7874 by 7874, 15748 by 15748; JPEG has square ones only, and
                                 * 3937 by 3937, 864, 1024 or 1216 wide; T.43, T.44 likewise */
    t4_coding coding;
    int length_mm;              /* 297 (A4), 364 (B4), 0 unlimited */
    unsigned kind;              /* T30_K_* */
    int again;                  /* page_begin only: T30_NEXT and on */
    int max_rate;               /* next_page only: sent at so many bit/s at most, or at the slowest rate; 0: any */
} t30_page;
/* which page it is that begins */
#define T30_NEXT    0           /* the next one */
#define T30_AGAIN   1           /* the last one once more, from its beginning */
#define T30_PERHAPS 2           /* the last one was not taken, and T.30 does not say if this is it: after
                                   RTN a sender may repeat the page or go on */

typedef enum {                  /* how it ended */
    T30_OK = 0, T30_RUNNING, T30_NO_ANSWER, T30_NOT_FAX, T30_INCOMPATIBLE, T30_TRAIN_FAILED,
    T30_NO_REPLY, T30_PAGE_REJECTED, T30_FAR_DISCONNECT, T30_LOST, T30_OUR_STOP, T30_PROTOCOL,
    T30_PAGE_LOST               /* receiving: as T30_OK, but a page is missing or may be. Sending:
                                 * next_page did not give the page that peek_page had */
} t30_end;

typedef struct {
    int      calling, sending;          /* who we are; polling is stage 4 */
    unsigned modes;                     /* 1u << fp_mode */
    unsigned codings;                   /* 1u << t4_coding, T30_JBIG and on */
    unsigned kinds;                     /* receiving: T30_K_*, what we take of T30_JBIG and on */
    int      ecm;                       /* 1: error correction; 2: and, receiving, frames of 64 octets preferred */
    int      max_width;                 /* pixels at 204 dots an inch */
    unsigned resolutions;               /* T30_RES_* */
    int      min_scan_ms;               /* receiving without ECM: 0, 5, 10, 20, 40 */
    int      v34;                       /* 1: V.8 and V.34 are tried (Annex F); with ecm only */
    int      after_v8;                  /* receiving: not 0: no CED, and DIS begins after so many samples */
    int      hold;                      /* without ECM, 1: t30_answer lets go, receiving the call's first CFR and
                                         * the answer to each page; sending the first DCS and what follows the
                                         * answer to a page. next_page is asked only then */
    char     id[21];                    /* TSI / CSI: digits, +, space; "" none */
    uint8_t  nsf[32]; int nsf_len;      /* 0: none is sent. T.35's country code first */
    void    *user;
    /* sending. next_page, want NULL: goes on to the next page: 1 and *p as
     * the document has it, or 0: no more. want: the same page once more, from
     * its beginning, as *want is (coding, resolution, width), since the far
     * end cannot take the other: 1 and *p, or 0: it cannot be had like that.
     * peek_page: 1 and the page that a next_page would go on to, 0: none;
     * nothing moves. It is asked while the page before may still have to be
     * sent again. NULL: there is one page only */
    int  (*next_page)(void *user, t30_page *p, const t30_page *want);
    int  (*peek_page)(void *user, t30_page *p);
    /* read: coded octets, RTC or EOFB among them, 0 at the end. Without ECM
     * the session puts in the fill for the far end's minimum scan time */
    int  (*read)(void *user, uint8_t *buf, int max);
    /* the page asked for again from its beginning. NULL: it cannot be */
    void (*rewind)(void *user);
    /* receiving: the page begins, its coded octets in order, its end (good:
     * confirmed to the far end; bad_rows without ECM). After one that was
     * not good, page_begin's `again` says what comes. rows is -1 with ECM: not counted.
     * Without ECM bad_rows is what was noticed, there may be more: T.4 has no
     * check, and only a page with ECM is proven whole */
    void (*page_begin)(void *user, const t30_page *p);
    void (*write)(void *user, const uint8_t *buf, int n);
    void (*page_end)(void *user, int good, long rows, long bad_rows);
    void (*ended)(void *user, t30_end why);
    /* what goes on in the call, T30_LOG_; tx: from our side. fcf as T.30
     * prints it, X (0x80) included. fif holds within the call only. NULL: not
     * wanted */
    void (*log)(void *user, int what, int tx, int fcf, const uint8_t *fif, int len, int value);
} t30_cfg;
enum {
    T30_LOG_TONE,               /* value: Hz */
    T30_LOG_FRAME,              /* fcf, fif. value, a PPR of ours: frames missing in the block */
    T30_LOG_BAD_FRAME,          /* received: its FCS was wrong */
    T30_LOG_TCF,                /* value, received: ms of the longest run of zeros, 0 never trained */
    T30_LOG_SIGNAL,             /* a page's signal. value: 1 begins, 0 ended, -1 not trained on */
    T30_LOG_REPEAT,             /* the command fcf, whose frame was the last one told, came once more */
    T30_LOG_TIMEOUT,            /* nothing came in time */
    T30_LOG_NO_RTC              /* the page about to end, without ECM, had no whole RTC */
};
#define T30_RES_STD   0x01u     /* 204 x 98: always */
#define T30_RES_FINE  0x02u     /* 204 x 196 */
#define T30_RES_SFINE 0x04u     /* 204 x 391 */
#define T30_RES_300   0x08u     /* 300 x 300 */
#define T30_RES_400   0x10u     /* 408 x 391 */
#define T30_RES_100   0x20u     /* 100 x 100: JPEG, T.43 and T.44 only */

typedef struct t30 t30_t;
int  t30_init(t30_t *s, const t30_cfg *cfg, const t30_pump *pump);
void t30_tick(t30_t *s);
int  t30_getbit(void *s);                    /* fp_getbit_fn */
void t30_sent(t30_t *s);                     /* the pump is done */
void t30_putbit_v21(void *s, int bit);       /* fp_putbit_fn */
void t30_putbit_page(void *s, int bit);
void t30_rx_state(t30_t *s, fp_mode mode, fp_rxstate st);
/* a signal as strong as the far end's was on the line for 200 ms or more, and
 * neither receiver knew it: a page may have been lost. While a page is
 * listened for only, once per LISTEN; at any other time it does nothing */
void t30_rx_missed(t30_t *s);
/* ---- Annex F: V.34's pump, while T30_LINE_V34 is on. Its primary channel
 * takes its bits from t30_getbit and gives them to t30_putbit_page */
int  t30_cc_get(void *s);                    /* the control channel's next bit; always one */
void t30_cc_put(void *s, int bit);
typedef enum {
    T30_EV_NO_V34,          /* go on in V.21. arg: 1 the far end has V.8, without V.34 fax; 0 no V.8 heard */
    T30_EV_CC_UP,           /* the control channel runs, both ways. arg: the primary channel's bit/s */
    T30_EV_PC_UP,
    T30_EV_PC_DOWN,         /* arg, receiving: the bit/s that the line's error was right for, 0 not known.
                               T30_V34_RATES may come from inside the event, and holds for the block after it */
    T30_EV_RETRAIN,         /* the channel in use is lost: CC_UP comes, or FAILED */
    T30_EV_FAILED
} t30_v34_ev;
void t30_v34_event(t30_t *s, t30_v34_ev what, int arg);
/* V.8's CI was heard while V.21 was listened for (6.1.4) */
void t30_rx_ci(t30_t *s);

void t30_stop(t30_t *s);                     /* our side ends the call: DCN */
/* With hold, not from inside a callback. The first CFR, also in advance:
 * T30_OWN. A page that page_end has told of: T30_OWN, or T30_MCF, _RTN, _RTP
 * in the place of our own answer. Sending: T30_OWN. 0, or -1: nothing waits for it */
enum { T30_OWN, T30_MCF, T30_RTN, T30_RTP };
int  t30_answer(t30_t *s, int verdict);
t30_end t30_ended(const t30_t *s);
/* for a status: the rate in use, ECM, the far end's id, pages confirmed */
int  t30_bitrate(const t30_t *s);
int  t30_ecm(const t30_t *s);
const char *t30_far_id(const t30_t *s);
int  t30_pages(const t30_t *s);
/* receiving: where the call is; 0 when sending */
enum { T30_PH_SETUP = 1, T30_PH_TRAIN, T30_PH_PAGE, T30_PH_BETWEEN };
int t30_phase(const t30_t *s);
/* receiving with ECM: the block so far, up to the first frame missing; octets */
size_t t30_block(const t30_t *s, const uint8_t **data);
/* receiving without ECM: the rows of the page under way so far; 0 none is */
long t30_rows(const t30_t *s, long *bad);
/* and the most bad ones in a row, kept until the next page begins */
long t30_bad_run(const t30_t *s);

#include "t30_priv.h"
#endif
