/* libv90mfax: a fax machine in software, both ways: Group 3 (T.30) with
 * V.27ter, V.29 and V.17, 2400 to 14400 bit/s, MH, MR and MMR pages (T.4,
 * T.6) and error correction (T.30 Annex A); on request Super G3 (V.34, to
 * 33600 bit/s, T.30 Annex F), JBIG pages (T.85) and grey and colour ones
 * (JPEG, T.4 Annex E). It comes with libv90modem and
 * needs nothing of it; a program can link both.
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
 * octet's lowest bit; JBIG and JPEG as in a file) with their parameters. The
 * coders below turn rows of pixels into MH, MR and MMR (v90mfax_enc_*,
 * v90mfax_dec_*) or JBIG and JPEG (v90mfax_pic_*) and back.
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
    V90MFAX_JPEG = 4            /* T.81 as T.4 Annex E has it: L*a*b* or L* alone, with its G3FAX markers. An
                                   ordinary JPEG file (JFIF, YCbCr) is not one */
} v90mfax_coding;

/* a page's parameters */
typedef struct {
    int width;                  /* pixels a row: 1728 (A4), 2048 (B4), 2432 (A3) at 204 dots an inch */
    int xres, yres;             /* pixels a metre: 8031 by 3850 (standard), 7700 (fine), 15400 (superfine);
                                   11811 by 11811 (300 dots an inch); 16063 by 15400 (400) */
    int coding;                 /* v90mfax_coding */
    int length_mm;              /* the paper: 297 (A4), 364 (B4), 0: no limit */
    int reserved[4];            /* [V90MFAX_PAGE_KIND]: V90MFAX_K_*, for JBIG and JPEG; the others 0 */
} v90mfax_page;
/* A JPEG page has a square resolution: 8031 by 7700 or 7874 by 7874 (200 dots
 * an inch), 11811 by 11811, 16063 by 15400 or 15748 by 15748, or 3937 by 3937
 * (100 dots, 864, 1024 or 1216 wide) */
#define V90MFAX_PAGE_KIND 0     /* index in v90mfax_page.reserved */
#define V90MFAX_K_COLOUR 0x01   /* JPEG: L*a*b*; without it grey, L* alone */
#define V90MFAX_K_12BIT  0x02   /* JPEG: 12 bits a component, not 8 */
#define V90MFAX_K_FULL   0x04   /* JPEG in colour: a* and b* for every pixel, not one for 2 by 2 */
#define V90MFAX_K_ILLUM  0x08   /* JPEG: another illuminant than D50 */
#define V90MFAX_K_GAMUT  0x10   /* JPEG: another gamut range than T.42's */
#define V90MFAX_K_TABLES 0x20   /* JPEG: its Huffman tables are T.81's K.3 to K.6; the far end is told, no more */
#define V90MFAX_K_L0     0x40   /* JBIG: stripes of another height than 128 */

/* rates offered, v90mfax_cfg.rates */
#define V90MFAX_V27TER  0x01u   /* 2400, 4800: every machine has them */
#define V90MFAX_V29     0x02u   /* 7200, 9600 */
#define V90MFAX_V17     0x04u   /* 7200 to 14400 */
#define V90MFAX_RATES_ALL 0x07u /* these three */
#define V90MFAX_V34     0x08u   /* 2400 to 33600, Super G3: tried first, the others when the far end has none.
                                   With ecm only. V90MFAX_EINVAL where the library was built without it */
/* resolutions we can take, v90mfax_cfg.resolutions; standard always is */
#define V90MFAX_RES_FINE  0x02u
#define V90MFAX_RES_SFINE 0x04u
#define V90MFAX_RES_300   0x08u
#define V90MFAX_RES_400   0x10u
#define V90MFAX_RES_100   0x20u /* JPEG only */

typedef enum {                  /* how the call ended */
    V90MFAX_DONE = 0,           /* every page sent was confirmed, or received; both sides said goodbye */
    V90MFAX_RUNNING,
    V90MFAX_NO_ANSWER,          /* calling: nobody there */
    V90MFAX_NOT_FAX,            /* somebody, but no fax */
    V90MFAX_INCOMPATIBLE,       /* no way of sending in common, or two callers, or two called */
    V90MFAX_TRAIN_FAILED,       /* the line is too bad for every rate */
    V90MFAX_NO_REPLY,           /* the far end stopped answering */
    V90MFAX_PAGE_REJECTED,      /* the far end did not take a page */
    V90MFAX_FAR_DISCONNECT,     /* it hung up in the middle */
    V90MFAX_LOST,               /* nothing more came */
    V90MFAX_STOPPED,            /* v90mfax_stop */
    V90MFAX_PROTOCOL            /* it did what T.30 does not allow */
} v90mfax_end;

typedef struct {
    size_t   size;              /* sizeof(v90mfax_cfg): v90mfax_cfg_default sets it */
    int      calling;           /* 1: we placed the call and send our pages; 0: we were called and
                                   receive (T.30's polling, the other way round, is not there yet) */
    unsigned rates;             /* V90MFAX_V*, V27TER among them */
    unsigned codings;           /* 1u << V90MFAX_MH, always, _MR, _MMR (with ecm only), _JBIG, _JPEG (these are
                                   refused without ecm). Sending: what the program can make of a page when the
                                   far end cannot take it as it is. Receiving: what is taken, and with
                                   V90MFAX_TAKES(V90MFAX_K_* added up) which kinds of JBIG and JPEG; JPEG
                                   needs V90MFAX_RES_FINE, and without V90MFAX_K_COLOUR only grey is taken */
    int      ecm;               /* error correction, when the far end has it too */
    int      max_width;         /* 1728, 2048 or 2432 */
    unsigned resolutions;       /* V90MFAX_RES_* */
    int      tep;               /* talker echo protection ahead of V.17's and V.29's training */
    int      tx_level;          /* RMS on the line, 16-bit units: 1 .. 11000; 3000 is about -14 dBm0 */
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
    /* the page has to be sent again from its beginning. NULL: it cannot be */
    void   (*rewind)(void *user);
    /* Receiving: a page begins; its coded octets; its end. good: we confirmed
     * it to the far end. With ecm its octets are then exactly the ones sent,
     * and rows is -1, not counted. Without, T.4 has no check: bad_rows are
     * the ones that did not decode, and others may be wrong. A page that was
     * not good may come again, as a new one */
    void   (*page_begin)(void *user, const v90mfax_page *p);
    void   (*write)(void *user, const uint8_t *buf, int n);
    void   (*page_end)(void *user, int good, long rows, long bad_rows);
    /* the call is over: hang up */
    void   (*ended)(void *user, v90mfax_end why);
} v90mfax_cfg;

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

typedef struct {
    size_t size;                /* set it to sizeof(v90mfax_status) first */
    int    ended;               /* v90mfax_end */
    int    bitrate;             /* of the pages, 0 not agreed yet */
    int    ecm;                 /* agreed on */
    int    pages;               /* confirmed so far */
    int    snr_db10;            /* the last page signal received, 0.1 dB, -1 none */
    int    rx_level;            /* its level, RMS */
    char   far_id[21];          /* the far end's number, "" none */
} v90mfax_status;
int  v90mfax_get_status(const v90mfax_t *f, v90mfax_status *st);

/* ---- the page coder: rows of pixels, 1 = black, the leftmost in an
 * octet's top bit ---- */
#define V90MFAX_MAX_WIDTH 4864
#define V90MFAX_ROW_MAX   6000  /* octets a coded row can have */
typedef struct v90mfax_enc v90mfax_enc_t;
v90mfax_enc_t *v90mfax_enc_create(int coding, int width, int yres);
void v90mfax_enc_destroy(v90mfax_enc_t *e);
/* octets written, 0 among them; V90MFAX_ENOMEM: room is too little, nothing done */
int  v90mfax_enc_row(v90mfax_enc_t *e, const uint8_t *row, uint8_t *out, size_t room);
int  v90mfax_enc_end(v90mfax_enc_t *e, uint8_t *out, size_t room);     /* the page's end; a new one may follow */

typedef struct v90mfax_dec v90mfax_dec_t;
typedef void (*v90mfax_row_fn)(void *user, const uint8_t *row, int bad);
v90mfax_dec_t *v90mfax_dec_create(int coding, int width, v90mfax_row_fn row, void *user);
void v90mfax_dec_destroy(v90mfax_dec_t *d);
/* 1: the page's end was read; 0: not yet */
int  v90mfax_dec_write(v90mfax_dec_t *d, const uint8_t *data, size_t octets);
/* no more octets: the last row is handed on. Returns how many rows there were;
 * *bad (when given): of them, the ones that did not decode */
long v90mfax_dec_end(v90mfax_dec_t *d, long *bad);

/* ---- the coder of JBIG and JPEG pages. A row of a JBIG page is one of the
 * coder above; of a JPEG page sRGB, 3 octets a pixel, R G B, or with
 * V90MFAX_K_COLOUR not set 1, grey: 0 black, 255 white. The library changes
 * them to L*a*b* and back; also of a page of 12 bits a component a row has 8.
 *
 * Memory, all of it from create: JBIG under 4 kB each way. JPEG: to code 4 kB
 * and at most 26 octets for each pixel of a row, to decode 9 kB and 28; twice
 * that a pixel with V90MFAX_K_12BIT. So 50 and 57 kB for A4 at 200 dots an
 * inch, 130 and 140 kB for the widest page there is ---- */
typedef struct v90mfax_pic_enc v90mfax_pic_enc_t;
/* coded octets, in pieces of any size, from inside create, _row and _end */
typedef void (*v90mfax_put_fn)(void *user, const uint8_t *data, size_t octets);
/* p: coding, width, for JPEG the resolution, and the kind: V90MFAX_K_COLOUR,
 * _FULL and _12BIT are done as asked, _TABLES is always so with 8 bits; not
 * had are _L0, _ILLUM and _GAMUT. next_page's `want` can be given as it is.
 * rows: how many there will be, 0 not known yet: some machines may not take
 * such a page. quality, JPEG: 1 to 100; 75 is a good one. NULL: a page that
 * cannot be had, or no memory */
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
 * any number of rows; at most max_rows are handed on. row's `bad` is always 0.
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
