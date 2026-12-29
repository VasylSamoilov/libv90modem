/* libv90mfax: a fax machine in software, both ways: Group 3 (T.30) with
 * V.27ter, V.29 and V.17, 2400 to 14400 bit/s, MH, MR and MMR pages (T.4,
 * T.6) and error correction (T.30 Annex A); on request Super G3 (V.34, to
 * 33600 bit/s, T.30 Annex F), JBIG pages (T.85) and grey and colour ones
 * (JPEG, T.4 Annex E; T.43, Annex G; T.44, Annex H). It comes with
 * libv90modem and needs nothing of it; a program can link both.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The API is NOT stable before version 1.0: any 0.x release may change it.
 *
 * Rules the library keeps: C99, fixed-point arithmetic in the signal path, no
 * memory allocation after a create, no global state (any number of calls in
 * one process, one thread per object at a time).
 *
 * The line: 8000 samples per second, 16-bit linear. The call is set up and
 * taken down by the program: v90mfax_run from the moment it is answered,
 * hang up when v90mfax_ended says so.
 *
 * Pages cross the API as coded octets (the first bit on the line in an
 * octet's lowest bit; JBIG and those after it as in a file) with their
 * parameters. The coders below turn rows of pixels into MH, MR and MMR
 * (v90mfax_enc_*, v90mfax_dec_*) or the others (v90mfax_pic_*) and back.
 *
 * Callbacks are only made from inside v90mfax_run, on its thread. They may
 * call v90mfax_stop and v90mfax_get_status, nothing else on that object. */
#ifndef V90MFAX_H
#define V90MFAX_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define V90MFAX_OK      0
#define V90MFAX_EINVAL -1       /* a NULL argument or a value out of range */
#define V90MFAX_ENOMEM -2       /* too little memory */
#define V90MFAX_EDATA  -3       /* v90mfax_pic_dec_*: not such a page, broken, cut short or too long */

typedef enum {
    V90MFAX_MH = 0, V90MFAX_MR = 1, V90MFAX_MMR = 2,
    /* offered and given to the program only when v90mfax_cfg.codings has
     * them; with ecm only */
    V90MFAX_JBIG = 3,           /* T.82 as T.85 has it: one plane, sequential */
    V90MFAX_JPEG = 4,           /* T.81 as T.4 Annex E has it: L*a*b* or L* alone, with its G3FAX markers. An
                                   ordinary JPEG file (JFIF, YCbCr) is not one */
    /* NO OTHER MAKER'S MACHINE HAS EVER READ THESE TWO FROM US, or sent them
     * to us: only the texts and our own two ends say that they are right.
     * Choose JPEG where a page has to arrive */
    V90MFAX_T43 = 5,            /* T.43 as T.4 Annex G has it: grey and colour without loss */
    V90MFAX_T44 = 6             /* T.44 (MRC) mode 1 as T.4 Annex H has it: a colour page in layers, letters
                                   apart from what is behind them. L*a*b* only */
} v90mfax_coding;

/* a page's parameters */
typedef struct {
    int width;                  /* pixels a row: 1728 (A4), 2048 (B4), 2432 (A3) at 204 dots an inch */
    int xres, yres;             /* pixels a metre: 8031 by 3850 (standard), 7700 (fine), 15400 (superfine);
                                   11811 by 11811 (300 dots an inch); 16063 by 15400 (400) */
    int coding;                 /* v90mfax_coding */
    int length_mm;              /* the paper: 297 (A4), 364 (B4), 0: no limit */
    int reserved[4];            /* [V90MFAX_PAGE_KIND]: V90MFAX_K_*, from JBIG on; [V90MFAX_PAGE_AGAIN]:
                                   receiving, which page this is; [V90MFAX_PAGE_MAX_RATE]; the others 0 */
} v90mfax_page;
/* A JPEG, T.43 or T.44 page has a square resolution: 8031 by 7700 or 7874 by 7874 (200 dots
 * an inch), 11811 by 11811, 16063 by 15400 or 15748 by 15748, or 3937 by 3937
 * (100 dots, 864, 1024 or 1216 wide) */
#define V90MFAX_PAGE_KIND 0     /* index in v90mfax_page.reserved */
#define V90MFAX_PAGE_AGAIN 1    /* the same, page_begin: */
#define V90MFAX_NEXT_PAGE   0   /* the next one, whether the last was good or was given up */
#define V90MFAX_SAME_PAGE   1   /* the last one once more, from its beginning: it takes the other's place */
#define V90MFAX_MAYBE_SAME  2   /* the last one was refused, and this is that page again or the one after it:
                                   without ecm the far end does not say. Keep both */
#define V90MFAX_PAGE_MAX_RATE 2 /* the same, next_page with V90MFAX_CFG_HOLD: this page and those after it go
                                   at so many bit/s at most, or at 2400; 0: no limit */
#define V90MFAX_K_COLOUR 0x01   /* JPEG: L*a*b*; without it grey, L* alone. T.43 too; T.44 always has it */
#define V90MFAX_K_12BIT  0x02   /* JPEG: 12 bits a component, not 8 */
#define V90MFAX_K_FULL   0x04   /* JPEG in colour: a* and b* for every pixel, not one for 2 by 2 */
#define V90MFAX_K_ILLUM  0x08   /* JPEG: another illuminant than D50 */
#define V90MFAX_K_GAMUT  0x10   /* JPEG: another gamut range than T.42's */
#define V90MFAX_K_TABLES 0x20   /* JPEG: its Huffman tables are T.81's K.3 to K.6; the far end is told, no more */
#define V90MFAX_K_L0     0x40   /* JBIG: stripes of another height than 128 */
/* _12BIT, _ILLUM and _GAMUT hold for T.43 as well, and all of the above but
 * _TABLES for T.44: its layers are pages of these codings */
#define V90MFAX_K_PLANES 0x80   /* T.43: plane after plane, not stripes of 128 rows */
#define V90MFAX_K_ONEBIT 0x100  /* T.43 in colour, sending: red, green and blue on or off. Every colour machine
                                   takes it, so the far end is not told, nor the program there */
#define V90MFAX_K_LONG   0x200  /* T.44: stripes of more than 256 rows */
/* T.44: what else than MH, JPEG and the page's own resolution is in it. Not
 * for V90MFAX_TAKES: to receive, they follow from codings and resolutions */
#define V90MFAX_K_T43    0x400  /* layers in T.43 */
#define V90MFAX_K_MR     0x800  /* masks in MR, MMR, JBIG */
#define V90MFAX_K_MMR    0x1000
#define V90MFAX_K_JBIG   0x2000
#define V90MFAX_K_LOW100 0x4000 /* layers of 100 dots an inch, in a page of 200 or more */
#define V90MFAX_K_LOW200 0x8000 /* of 200, in a page of 400 */

/* rates offered, v90mfax_cfg.rates */
#define V90MFAX_V27TER  0x01u   /* 2400, 4800: every machine has them */
#define V90MFAX_V29     0x02u   /* 7200, 9600 */
#define V90MFAX_V17     0x04u   /* 7200 to 14400 */
#define V90MFAX_RATES_ALL 0x07u /* these three */
#define V90MFAX_V34     0x08u   /* 2400 to 33600, Super G3: tried first, the others when the far end has none.
                                   Off unless asked for; with ecm only, else V90MFAX_EINVAL */
/* resolutions we can take, v90mfax_cfg.resolutions; standard always is */
#define V90MFAX_RES_STD   0x01u /* only told, in v90mfax_caps */
#define V90MFAX_RES_FINE  0x02u
#define V90MFAX_RES_SFINE 0x04u
#define V90MFAX_RES_300   0x08u
#define V90MFAX_RES_400   0x10u
#define V90MFAX_RES_100   0x20u /* JPEG, T.43, T.44 only */

typedef enum {                  /* how the call ended */
    V90MFAX_DONE = 0,           /* every page sent was confirmed, or received; no page is missing */
    V90MFAX_RUNNING,
    V90MFAX_NO_ANSWER,          /* calling: nobody there, or who is there calls as well */
    V90MFAX_NOT_FAX,            /* somebody, but no fax; or both were called */
    V90MFAX_INCOMPATIBLE,       /* no way of sending in common, or next_page gave none */
    V90MFAX_TRAIN_FAILED,       /* the line is too bad for every rate */
    V90MFAX_NO_REPLY,           /* the far end stopped answering */
    V90MFAX_PAGE_REJECTED,      /* the far end did not take a page */
    V90MFAX_FAR_DISCONNECT,     /* it hung up in the middle */
    V90MFAX_LOST,               /* nothing more came */
    V90MFAX_STOPPED,            /* v90mfax_stop */
    V90MFAX_PROTOCOL,           /* it did what T.30 does not allow */
    V90MFAX_PAGE_LOST           /* receiving: the far end finished in order, but gave a page up, or may
                                   have (V90MFAX_MAYBE_SAME): the document is not known to be whole.
                                   Sending: next_page did not give the page that peek_page spoke of */
} v90mfax_end;

typedef struct {
    size_t   size;              /* sizeof(v90mfax_cfg): v90mfax_cfg_default sets it */
    int      calling;           /* 1: we placed the call and send our pages; 0: we were called and
                                   receive (T.30's polling, the other way round, is not there yet) */
    unsigned rates;             /* V90MFAX_V*, V27TER among them */
    unsigned codings;           /* 1u << V90MFAX_MH, always, _MR, _MMR (with ecm only), _JBIG and on (these are
                                   refused without ecm). Sending: what the program can make of a page when the
                                   far end cannot take it as it is. Receiving: what is taken, and with
                                   V90MFAX_TAKES(V90MFAX_K_* added up) which kinds of JBIG and on; JPEG
                                   needs V90MFAX_RES_FINE, and without V90MFAX_K_COLOUR only grey is taken;
                                   _T43 and _T44 need _JPEG, _T44 V90MFAX_K_COLOUR */
    int      ecm;               /* error correction, when the far end has it too */
    int      max_width;         /* 1728, 2048 or 2432 */
    unsigned resolutions;       /* V90MFAX_RES_* */
    int      tep;               /* talker echo protection ahead of V.17's and V.29's training */
    int      tx_level;          /* RMS on the line, 16-bit units: 1 .. 11000; 3000 is about -14 dBm0;
                                   V.34 goes at 7903 (-6 dBm0) at most: more would clip its peaks */
    char     id[21];            /* our number for the far end's display: digits, +, spaces; "" none */
    void    *user;              /* the callbacks' first argument */
    /* Sending. next_page, want NULL: go on to the next page and give its
     * parameters: 1, or 0: there are no more. want: the page we are at once
     * more from its beginning, but as *want is, because the far end cannot
     * take it as it was: 1 and what it is now, or 0: not possible */
    int    (*next_page)(void *user, v90mfax_page *p, const v90mfax_page *want);
    /* 1 and the page a next_page would go on to, 0: none. Moves nothing.
     * NULL: there is one page only */
    int    (*peek_page)(void *user, v90mfax_page *p);
    /* the page's coded octets, in order: how many, at most max; 0: its end */
    int    (*read)(void *user, uint8_t *buf, int max);
    /* the page has to be sent again from its beginning. NULL: it cannot be, and
     * next_page has to say 1 to a want that is the page as it was, too */
    void   (*rewind)(void *user);
    /* Receiving: a page begins; its coded octets; its end. good: we confirm it
     * to the far end when page_end returns, unless v90mfax_stop was called in
     * it (the page could not be stored); a later stop lets the answer out
     * first. With ecm its octets are then exactly the ones sent, and rows is
     * -1, not counted. Without, T.4 has no check: bad_rows are the ones that
     * did not decode, and others may be wrong. What comes after a page that
     * was not good, page_begin tells: V90MFAX_PAGE_AGAIN */
    void   (*page_begin)(void *user, const v90mfax_page *p);
    void   (*write)(void *user, const uint8_t *buf, int n);
    void   (*page_end)(void *user, int good, long rows, long bad_rows);
    /* the call is over: hang up */
    void   (*ended)(void *user, v90mfax_end why);
    /* what later versions add goes here, by index, so that the size stays:
     * v90mfax_cfg_default writes it whole. All 0 but the ones named below, or
     * V90MFAX_EINVAL */
    int      reserved[8];
    void    *reserved_ptr[4];
} v90mfax_cfg;
/* Index in v90mfax_cfg.reserved: the fastest rate offered, bit/s, 2400 or more;
 * 0: no limit. T.30 names whole recommendations and not rates, so V.17 is
 * offered from 14400 up, V.29 from 9600 and V.27ter's 4800 from 4800.
 * V90MFAX_EINVAL with V90MFAX_V34 */
#define V90MFAX_CFG_MAX_RATE 0
/* ... called: the program has answered the caller's V.8 already (libv90modem:
 * v90m_set_fax_answer). There is no CED, and DIS begins after so many samples
 * of silence, 1 .. 8000; 0: the call begins with CED. T.30 wants 75 ms, 600
 * samples, from the JM's end. V90MFAX_EINVAL when calling and with
 * V90MFAX_V34 */
#define V90MFAX_CFG_AFTER_V8 1
/* ... without ecm: 1: the far end waits for v90mfax_answer, 0: it does not.
 * V90MFAX_EINVAL with ecm */
#define V90MFAX_CFG_HOLD 2

#define V90MFAX_TAKES(kinds) ((unsigned)(kinds) << 8)   /* in v90mfax_cfg.codings */

typedef struct v90mfax v90mfax_t;

/* everything in black and white and up to V.17 offered, with error correction,
 * tx_level 3000; called, receiving */
void v90mfax_cfg_default(v90mfax_cfg *cfg);
v90mfax_t *v90mfax_create(const v90mfax_cfg *cfg, int *err);    /* NULL, and *err (when given) says why */
void v90mfax_destroy(v90mfax_t *f);
/* the same in the program's own memory: v90mfax_size() octets, aligned as
 * malloc's */
size_t v90mfax_size(void);
int  v90mfax_init(v90mfax_t *f, const v90mfax_cfg *cfg);

/* n samples each way; rx and tx may be the same buffer */
int  v90mfax_run(v90mfax_t *f, const int16_t *rx, int16_t *tx, int n);
/* end the call politely: the far end is told, then `ended` */
void v90mfax_stop(v90mfax_t *f);
v90mfax_end v90mfax_ended(const v90mfax_t *f);
/* With V90MFAX_CFG_HOLD, not from inside a callback. The program is asked for
 * two kinds of answers, and the far end repeats its command meanwhile, three
 * times 3 s apart as a rule:
 *   the confirmation of the call's first good training (CFR): V90MFAX_OWN
 *     lets it go out, also in advance. Later trainings are answered at once,
 *     and a bad one always is
 *   each page, once page_end has told what the library makes of it:
 *     V90MFAX_OWN is the answer that belongs to that, the others go out
 *     whatever it was. V90MFAX_MCF: good; _RTN: not good, page_begin tells
 *     what comes next; _RTP: good, and a new training before the next page
 * Calling, V90MFAX_OWN goes on: to the first page once the far end's DIS has
 * come, and after the far end's answer to each page but a last one that it
 * took. Only then next_page is asked. rewind is not used: after a page that was
 * refused next_page gives it again or another one. The far end waits some 6 s.
 * Returns V90MFAX_OK; V90MFAX_EINVAL without V90MFAX_CFG_HOLD, for another verdict,
 * and when nothing waits for one (the far end may have gone on or hung up) */
#define V90MFAX_HAS_ANSWER 1
#define V90MFAX_OWN 0
#define V90MFAX_MCF 1
#define V90MFAX_RTN 2
#define V90MFAX_RTP 3
int  v90mfax_answer(v90mfax_t *f, int verdict);

typedef struct {
    size_t size;                /* set it to sizeof(v90mfax_status) first */
    int    ended;               /* v90mfax_end */
    int    bitrate;             /* of the pages, 0 not agreed yet */
    int    ecm;                 /* agreed on */
    int    pages;               /* confirmed so far */
    int    snr_db10;            /* the last page signal received, 0.1 dB, -1 none */
    int    rx_level;            /* its level, RMS */
    char   far_id[21];          /* the far end's number, "" none */
    int    reserved[6];         /* V90MFAX_ST_*; the others 0, for later versions */
} v90mfax_status;
int  v90mfax_get_status(const v90mfax_t *f, v90mfax_status *st);
/* Index in v90mfax_status.reserved. Of the receiving side; 0 when sending */
#define V90MFAX_ST_PHASE      0 /* V90MFAX_PH_* */
#define V90MFAX_ST_FRAMES     1 /* with ecm: the page signals' frames so far in the call whose check was right, */
#define V90MFAX_ST_BAD_FRAMES 2 /* and wrong. Those sent again count again */
#define V90MFAX_ST_ROWS       3 /* without ecm: rows of the page under way so far, */
#define V90MFAX_ST_BAD_ROWS   4 /* and those of them that did not decode */
#define V90MFAX_ST_BAD_RUN    5 /* without ecm: the most of those in a row, in the page under way or, until the
                                   next one begins, in the last one: page_end may ask for it */
#define V90MFAX_PH_SETUP      1 /* the tones and what each side can do */
#define V90MFAX_PH_TRAIN      2 /* the line is tried at a rate, and our answer to it */
#define V90MFAX_PH_PAGE       3 /* a page's signal is there */
#define V90MFAX_PH_BETWEEN    4 /* before, between and after them: commands and answers */
/* Receiving with ecm, write gets a page only in whole blocks of up to 64 KB.
 * This shows the block that is being collected, for a picture while it comes:
 * 1, the page's parameters (page_begin may not have come yet), and the octets
 * from the block's start up to the first frame that is missing; 0: there are
 * none. They are provisional: the block may be sent anew, or be the last one
 * once more. *data holds until the next v90mfax_run */
int  v90mfax_get_block(const v90mfax_t *f, v90mfax_page *page, const uint8_t **data, size_t *octets);

/* ---- what goes on in a call, for a log or statistics ---- */
typedef struct {
    size_t size;                /* sizeof(v90mfax_event) as the library has it */
    int    type;                /* V90MFAX_EV_* */
    int    tx;                  /* 1: we sent it, 0: the far end */
    unsigned long ms;           /* since the call's first sample */
    int    fcf;                 /* _FRAME, _REPEAT: T.30's facsimile control field, as it prints them (5.3.6.1): a
                                   DIS is 0x01, a DTC 0x81, a DCS 0x41 or 0xC1. Bit 0x80 is set by the side that
                                   received the other's DIS; with it clear a DIS that is received may be our own
                                   one, come back as an echo. In _REPEAT it is clear */
    const unsigned char *fif;   /* _FRAME: the information field, an octet's first bit on the line in its lowest
                                   bit; NULL when empty. The far end's may hold anything. Only until the return */
    int    fif_len;
    int    modulation;          /* of the pages, V90MFAX_V27TER and on, and */
    int    bitrate;             /* its bit/s: as agreed before a frame, 0 none yet */
    int    value;               /* see below */
    int    snr_db10, rx_level;  /* _TCF and _SIGNAL that ended, received: as in v90mfax_status, -1 not known */
    int    reserved[4];
} v90mfax_event;
#define V90MFAX_EV_TONE      1  /* our tone begins; value: 2100 (CED), 1100 (CNG) Hz */
#define V90MFAX_EV_FRAME     2  /* sent (its signal begins) or received; value, a PPR of ours: frames missing */
#define V90MFAX_EV_BAD_FRAME 3  /* a frame was received with errors */
#define V90MFAX_EV_TCF       4  /* the training check; value: how long it had no error, ms of 1500, 0: the
                                   receiver did not train. We ask for 1000 */
#define V90MFAX_EV_SIGNAL    5  /* a page's signal, with ecm one for each block or part of it sent again; value:
                                   1 it begins, 0 it ended, -1 the receiver did not train on it. Of ours only 1 */
#define V90MFAX_EV_REPEAT    6  /* the command just received, fcf, came before: our answer was not heard */
#define V90MFAX_EV_TIMEOUT   7  /* a command or an answer did not come in T.30's time */
#define V90MFAX_EV_NO_RTC    8  /* received without ecm: the signal of the page that page_end tells of next ended
                                   before T.4's mark for the end of a page was whole. Rows may be missing at its
                                   end, also when it is good */
/* Types may be added: pass over what you do not know. e->size grows at the end
 * only. The CNG of a caller whom we answer is not listened for, so not told */
typedef void (*v90mfax_event_fn)(void *user, const v90mfax_event *e);
/* fn, with v90mfax_cfg.user, from inside v90mfax_run; call this after
 * v90mfax_init or _create, before the first _run. NULL: none. fn must not call
 * v90mfax_run */
int  v90mfax_on_event(v90mfax_t *f, v90mfax_event_fn fn);

/* What a DIS or DTC says its sender can do, or a DCS chooses (then one bit
 * in each of rates, codings, resolutions), whether this library has it or not */
typedef struct {
    size_t   size;              /* set it to sizeof(v90mfax_caps) first */
    unsigned rates;             /* V90MFAX_V*; V.34 is agreed on elsewhere */
    int      bitrate;           /* the highest, or the one chosen; 0: not known */
    int      ecm;
    int      ecm_frame;         /* octets: 256, 64 (a DIS: preferred); 0 without ecm */
    unsigned codings;           /* 1u << V90MFAX_MH and on */
    unsigned resolutions;       /* V90MFAX_RES_* */
    int      width;             /* pixels; the widest at 204 dots an inch, or the page's */
    int      length_mm;         /* as in v90mfax_page */
    int      scan_ms;           /* the minimum time of a row, without ecm; of a row of standard resolution */
    int      reserved[4];
} v90mfax_caps;
/* fif, len: a _FRAME event's of 3 octets or more, else V90MFAX_EINVAL. dcs: 1 for a DCS */
int  v90mfax_read_caps(v90mfax_caps *c, const unsigned char *fif, int len, int dcs);

/* ---- the page coder: rows of pixels, 1 = black, the leftmost in an
 * octet's top bit ---- */
#define V90MFAX_MAX_WIDTH 4864
#define V90MFAX_ROW_MAX   6000  /* octets a coded row can have */
typedef struct v90mfax_enc v90mfax_enc_t;
v90mfax_enc_t *v90mfax_enc_create(int coding, int width, int yres);
void v90mfax_enc_destroy(v90mfax_enc_t *e);
/* the same in the program's own memory, v90mfax_enc_size() octets aligned as
 * malloc's: V90MFAX_OK or V90MFAX_EINVAL. No _destroy; another init begins anew */
size_t v90mfax_enc_size(void);
int  v90mfax_enc_init(v90mfax_enc_t *e, int coding, int width, int yres);
/* octets written, 0 among them; V90MFAX_ENOMEM: room is too little, nothing done */
int  v90mfax_enc_row(v90mfax_enc_t *e, const uint8_t *row, uint8_t *out, size_t room);
int  v90mfax_enc_end(v90mfax_enc_t *e, uint8_t *out, size_t room);     /* the page's end; a new one may follow */

typedef struct v90mfax_dec v90mfax_dec_t;
typedef void (*v90mfax_row_fn)(void *user, const uint8_t *row, int bad);
v90mfax_dec_t *v90mfax_dec_create(int coding, int width, v90mfax_row_fn row, void *user);
void v90mfax_dec_destroy(v90mfax_dec_t *d);
/* the same in the program's own memory, v90mfax_dec_size() octets aligned as
 * malloc's: V90MFAX_OK or V90MFAX_EINVAL. No _destroy; another init begins anew */
size_t v90mfax_dec_size(void);
int  v90mfax_dec_init(v90mfax_dec_t *d, int coding, int width, v90mfax_row_fn row, void *user);
/* 1: the page's end was read; 0: not yet */
int  v90mfax_dec_write(v90mfax_dec_t *d, const uint8_t *data, size_t octets);
/* no more octets: the last row is handed on. Returns how many rows there were;
 * *bad (when given): of them, the ones that did not decode */
long v90mfax_dec_end(v90mfax_dec_t *d, long *bad);

/* ---- the coder of the other pages. A row of a JBIG page is one of the
 * coder above; of the others sRGB, 3 octets a pixel, R G B, or with
 * V90MFAX_K_COLOUR not set 1, grey: 0 black, 255 white. The library changes
 * them to L*a*b* and back; also of a page of 12 bits a component a row has 8.
 *
 * Memory, all of it from create: JBIG under 4 kB each way. JPEG: to code 4 kB
 * and at most 26 octets for each pixel of a row, to decode 9 kB and 28; twice
 * that a pixel with V90MFAX_K_12BIT. So 50 and 57 kB for A4 at 200 dots an
 * inch, 130 and 140 kB for the widest page there is. T.43 and T.44
 * wait for a stripe: in colour, A4 at 200 dots an inch, T.43 has 0.8 MB each
 * way, T.44 1.7 to code and 1.5 to decode, at most 2.5 and 3 with
 * V90MFAX_K_T43 and _12BIT; the widest page 3 times that. To decode with
 * V90MFAX_K_PLANES or _LONG it is the page and not a stripe: 12 MB for A4,
 * and more as max_rows is more ---- */
typedef struct v90mfax_pic_enc v90mfax_pic_enc_t;
/* coded octets, in pieces of any size, from inside create, _row and _end */
typedef void (*v90mfax_put_fn)(void *user, const uint8_t *data, size_t octets);
/* p: coding, width, but for JBIG the resolution, and the kind: V90MFAX_K_COLOUR,
 * _FULL and _12BIT are done as asked, _TABLES is always so with 8 bits; not
 * had are _L0, _ILLUM and _GAMUT. next_page's `want` can be given as it is.
 * rows: how many there will be, 0 not known yet: some machines may not take
 * such a page. quality, JPEG: 1 to 100; 75 is a good one. NULL: a page that
 * cannot be had, or no memory.
 * T.43: _ONEBIT with _COLOUR takes each of R, G and B from 128 up as on;
 * _PLANES wants rows told.
 * T.44: rows of R G B, and the page is taken apart here. What is nearly black
 * (R, G and B under 48) is the mask, in one colour for 256 rows; the rest is
 * the background, left out where it is all one colour. The mask is made in
 * the best of _JBIG, _MMR, _MR and MH that the kind has; the background
 * in T.43 with _T43, else in JPEG; of 200 dots an inch with _LOW200, else of
 * 100 with _LOW100, else the page's. _LONG changes nothing */
v90mfax_pic_enc_t *v90mfax_pic_enc_create(const v90mfax_page *p, long rows, int quality, v90mfax_put_fn put, void *user);
void v90mfax_pic_enc_destroy(v90mfax_pic_enc_t *e);
/* V90MFAX_OK; V90MFAX_EINVAL for a row too many */
int  v90mfax_pic_enc_row(v90mfax_pic_enc_t *e, const uint8_t *row);
/* the page's end; V90MFAX_EINVAL: there were not as many rows as was said */
int  v90mfax_pic_enc_end(v90mfax_pic_enc_t *e);

typedef struct v90mfax_pic_dec v90mfax_pic_dec_t;
/* p: as page_begin has it. Rows are p->width pixels, in colour or grey as p
 * says: a page that turns out otherwise is V90MFAX_EDATA before its first row.
 * max_rows, 1 or more: so is a longer page, since a few octets can stand for
 * any number of rows; at most max_rows are handed on. With _PLANES or _LONG
 * the memory grows with it. row's `bad` is always 0.
 * Whoever sent the page made its octets: they may be anything */
v90mfax_pic_dec_t *v90mfax_pic_dec_create(const v90mfax_page *p, long max_rows, v90mfax_row_fn row, void *user);
void v90mfax_pic_dec_destroy(v90mfax_pic_dec_t *d);
/* 1: the page is whole, what follows is ignored; 0: not yet; V90MFAX_EDATA,
 * from then on always */
int  v90mfax_pic_dec_write(v90mfax_pic_dec_t *d, const uint8_t *data, size_t octets);
/* no more octets; the last rows may come only now. V90MFAX_OK: the page is
 * whole. *rows (when given): how many were handed on */
int  v90mfax_pic_dec_end(v90mfax_pic_dec_t *d, long *rows);

#ifdef __cplusplus
}
#endif
#endif
