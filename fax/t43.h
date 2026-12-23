/* Lossless colour and grey pages: T.43, bit planes coded with T.82 (JBIG),
 * as T.4 Annex G uses it. Rows of pixels in, octets out, and back. No
 * session, no allocation: the caller owns the structs and the memory.
 *
 * In: one bit a colour (RGB, CMY, CMYK), palettes of up to 65536 colours,
 * grey and CIELAB of 1 to 12 bits a component; stripe and plane interleave;
 * any stripe; gamut, and to receive the illuminant too. Not in: T.44's
 * ITU-YCC for T.43 pages.
 *
 * A row is, by the page's type and what the coder was told:
 *   T43_RAW   the coded values. One bit a colour: an octet a pixel, the
 *             planes in its low bits, the first one (C or R) highest. A
 *             palette: the index. Grey, CIELAB: the components. Index and
 *             components are an octet each, or two with the high one first
 *             if there are more than 8 bits (in any component)
 *   T43_SRGB  grey: 1 octet a pixel; to receive, the others: R G B. To send,
 *             CIELAB only: R G B; one bit a colour and palettes stay as with
 *             T43_RAW, but the palette itself is of R G B
 * Only T43_RAW gives back exactly what went in.
 *
 * Memory: the structs are under 1 kB; `work`, from the caller and aligned as
 * malloc's is, has a JBIG coder for every plane and the planes of a stripe,
 * which come one after the other. For CIELAB of 8 bits (24 planes) in stripes
 * of 128 rows, either way: 0.75 MB at 1728 pixels a row, 2 MB at T4_MAX_WIDTH
 * (4864); a third of that for grey of 8 bits. With plane interleave the
 * stripe is the whole page.
 *
 * No other maker's T.43 was at hand: this is checked against the text (its
 * headers' examples) and T.82's coder only. Where the text leaves room:
 *   - G3FAX0 lists an "image size" and an "interleave" that it neither
 *     defines nor has in its example (X'0012' octets): they are not there;
 *     JBIG's header has both;
 *   - G3FAX0 is the first entry, the others may come in any order, and
 *     unknown ones are skipped. A palette may have fewer colours than
 *     2^(N-1), which "should" not be; an index past its end is an error;
 *   - components of less than 8 bits have T.42's offsets as its formulas
 *     give them, 2^(n-1) and 2^(n-2) + 2^(n-3), a page's own likewise;
 *   - T.82 allows one NEWLEN, for one plane or for several. It is written
 *     before the last stripe, never inside or after it. To receive, it may
 *     also stand where jbig.h takes it, and holds for all planes;
 *   - the page is whole with X'FFA9'; if only that is missing, that is no
 *     error. */
#ifndef V90M_FAX_T43_H
#define V90M_FAX_T43_H
#include <stddef.h>
#include <stdint.h>
#include "t4.h"

typedef enum { T43_SRGB, T43_RAW } t43_space;

/* the numbers of the G3FAX0 entry */
typedef enum {
    T43_RGB1 = 0, T43_CMY1 = 1, T43_CMYK1 = 2,          /* one bit a colour */
    T43_PAL8 = 16, T43_PAL12 = 17,                      /* a palette of 8 or 12 bits a component */
    T43_GREY = 32, T43_LAB = 48
} t43_type;

enum {
    T43_EARG   = -1,                    /* a call not as this file says */
    T43_ENOMEM = -2,                    /* work is too small for this page */
    T43_EDATA  = -3,                    /* not a T.43 stream, or a broken one */
    T43_EUNSUP = -4,                    /* legal by one of the texts, but not taken here */
    T43_ETRUNC = -5,                    /* the data ended before the page did */
    T43_EABORT = -6                     /* the sender gave the page up (JBIG's ABORT) */
};

/* octets, in pieces of any size */
typedef void (*t43_put_fn)(void *user, const uint8_t *data, size_t octets);
/* the next row, from the top */
typedef void (*t43_row_fn)(void *user, const uint8_t *row);

/* ---- to send ---- */
typedef struct {
    t43_space space;
    t43_type type;
    int     width;                      /* 1 to T4_MAX_WIDTH */
    long    height;                     /* rows; 0: not known, NEWLEN says it at the end */
    int     bits[3];                    /* of the index, or of L*, a*, b*; bits[0] 0: 8 of each */
    long    stripe;                     /* rows a stripe; 0: 128, the basic one. Others need consent */
    int     plane_interleave;           /* 1: plane after plane; needs consent, and height */
    int     two_line, tp, mx;           /* as jbig_cfg */
    int     res;                        /* pixels per 25.4 mm, 0: 200 */
    long    entries;                    /* of the palette */
    const uint8_t *palette;             /* T43_RAW: as in the stream, 3 octets each or 6; T43_SRGB: R G B */
    int16_t gamut[6];                   /* offset and range of L*, a*, b* (consent); all 0: T.42's */
} t43_cfg;

typedef struct t43_enc t43_enc_t;
size_t t43_enc_work(const t43_cfg *c);                  /* octets of work; 0: c is not possible */
/* 0 or an error; the headers go out. The palette is not needed after it */
int  t43_enc_init(t43_enc_t *e, const t43_cfg *c, void *work, size_t size, t43_put_fn put, void *user);
/* 0; T43_EARG for a row too many or an index past the palette, and the row
 * is not taken */
int  t43_enc_row(t43_enc_t *e, const uint8_t *row);
/* the rows are over: T43_EARG if there are fewer than cfg.height, or none */
int  t43_enc_end(t43_enc_t *e);

/* ---- to receive ---- */
typedef struct {
    int     type;                       /* t43_type; -1 until it was read */
    int     bits[3];                    /* of the index, or of each component; 1 for one bit a colour */
    int     planes;
    int     width;                      /* 0 until JBIG's header was read */
    long    height;                     /* 0 until known: with NEWLEN, at the page's end */
    long    stripe;
    int     plane_interleave;
    int     res;
    long    entries;                    /* of the palette */
    const uint8_t *palette;             /* T43_RAW: as in the stream; T43_SRGB: R G B. NULL until all of it is here */
    int16_t gamut[6];                   /* in use, T.42's or the page's own */
    uint8_t illum[4];                   /* as jpeg_info */
} t43_info;

typedef struct t43_dec t43_dec_t;
/* octets of work for pages of so many planes and rows a stripe (the page's
 * rows with plane interleave), and a palette of that many octets; 0: not
 * possible */
size_t t43_dec_work(int width, long stripe, int planes, long palette);
/* max_rows as jbig.h's. If the page has JBIG's NEWLEN, a stripe may be
 * announced larger than work: T43_ENOMEM comes only when it is */
int  t43_dec_init(t43_dec_t *d, t43_space space, long max_rows, void *work, size_t size, t43_row_fn row, void *user);
/* 0: more is wanted; 1: the page is whole, the rest is ignored; or an error,
 * which stays. Rows come a stripe at a time */
int  t43_dec_data(t43_dec_t *d, const uint8_t *data, size_t octets);
/* the data ended: 0 if the page is whole; as jbig_dec_end */
int  t43_dec_end(t43_dec_t *d);
const t43_info *t43_dec_info(const t43_dec_t *d);
long t43_dec_rows(const t43_dec_t *d);                  /* rows handed on */

#include "t43_priv.h"
#endif
