/* Mixed pages: T.44 (MRC), mode 1, as T.4 Annex H uses it. A page is a pile
 * of stripes, each of up to three layers: a black and white mask that says,
 * pixel by pixel, whether the foreground or the background shows. Rows in,
 * octets out; octets in, rows of R G B out. No session, no allocation: the
 * caller owns the structs and the memory.
 *
 * In: mode 1 with one, two or three layers a stripe, or none at all; masks
 * in MH, MR, MMR (t4.h) and JBIG (jbig.h); image layers in JPEG (jpeg.h), as
 * CIELAB or sYCC, and in T.43 (t43.h) as t43.h has it; layers of a lower
 * resolution, with offsets; the gamut and illuminant of the base colours.
 * Not in: modes 2 to 4 (Annexes A and B: layer headers, more layers, JBIG2,
 * shared data, colour tags), and so not T.45 either, which the text allows
 * only there; T.43 with sYCC. All of these end with T44_EUNSUP.
 *
 * Memory: the structs are about 20 kB each, and `work`, from the caller and
 * aligned as malloc's is. To receive, a stripe of two layers takes its mask,
 * and one of three the background too, 3 octets for each of its own pixels;
 * then there is what the layer's coder wants. For stripes of 256 rows, T.4's
 * most without consent, all layers at the mask's resolution and in JPEG: 1.4
 * MB at 1728 pixels a row, 4 MB at T4_MAX_WIDTH (4864). A background of half
 * the resolution takes a quarter. One layer alone takes only its coder's
 * share, however high it is. A page that needs more ends with T44_ENOMEM.
 *
 * No other maker's T.44 was at hand: this is checked against the text and our
 * own coders only. Where the text leaves room:
 *   - mode 1 does not say how long an image layer is: it ends with its own
 *     end marker (JPEG's EOI, T.43's X'FFA9'), and its first two octets say
 *     which coder made it;
 *   - bits go into octets from the top (T.44 9.1, T.4 H.5), so an MH, MR or
 *     MMR mask has its octets the other way round than t4.h;
 *   - an MH, MR or MMR mask is written with its RTC or EOFB; to receive,
 *     that may be missing if all rows are there. A bad row is an error;
 *   - JPEG with sYCC has no place for a resolution, so the layer has the
 *     mask's; so has one in CIELAB without its G3FAX0;
 *   - a layer may stand out of the stripe by less than one of its own pixels
 *     (a mask 1729 wide over a layer of half its resolution): that is cut;
 *   - 9.3 prints X'FF 80 80' for sYCC's black, Annex A X'00 80 80'. Base
 *     colours are always sent, so only what is written is concerned: the
 *     latter;
 *   - a stripe with no layer at all has the background's base colour;
 *   - the four octets of an Optional length count all that the two would. */
#ifndef V90M_FAX_T44_H
#define V90M_FAX_T44_H
#include <stddef.h>
#include <stdint.h>
#include "t4.h"
#include "jpeg.h"
#include "t43.h"

/* Table 1, the mask's coder: one of them */
enum { T44_NOMASK = 0, T44_MH = 1, T44_MR = 2, T44_MMR = 4, T44_JBIG = 8 };
/* Table 2, the image layers' coders: any of the first two, or the third */
enum { T44_JPEG_LAB = 1, T44_T43_LAB = 2, T44_JPEG_YCC = 8 };
/* Table 3, the layers of a stripe */
enum { T44_BACK = 1, T44_MASK = 2, T44_FORE = 4 };

enum {
    T44_EARG   = -1,                    /* a call not as this file says */
    T44_ENOMEM = -2,                    /* work is too small for this page */
    T44_EDATA  = -3,                    /* not a T.44 stream, or a broken one */
    T44_EUNSUP = -4,                    /* legal by one of the texts, but not taken here */
    T44_ETRUNC = -5,                    /* the data ended before the page did */
    T44_EABORT = -6                     /* a layer's sender gave it up (JBIG's ABORT) */
};

/* octets, in pieces of any size */
typedef void (*t44_put_fn)(void *user, const uint8_t *data, size_t octets);
/* the next row, from the top: R G B, 3 octets a pixel */
typedef void (*t44_row_fn)(void *user, const uint8_t *row);

/* ---- to send ---- */
typedef struct {
    int     mask;                       /* the coder of all masks */
    int     image;                      /* the coders image layers may have, added up; 0: none */
    int     res;                        /* the mask's, pixels per 25.4 mm; 0: 200. With no mask, the layers' */
    int     width;                      /* the page's, in pixels of the mask: 1 to T4_MAX_WIDTH */
} t44_cfg;

/* An image layer: one of the two is set. Its resolution goes into the mask's
 * a whole number of times; its height must be given */
typedef struct {
    const jpeg_cfg *jpeg;               /* space: as t44_cfg.image says, or JPEG_RAW for CIELAB */
    const t43_cfg  *t43;
    long    x, y;                       /* of its first pixel in the stripe, in pixels of the mask */
} t44_layer;

typedef struct {
    int     layers;                     /* T44_BACK, T44_MASK, T44_FORE, added up; both images need the mask */
    long    height;                     /* rows of the mask. 256 at the most, unless there is but one
                                         * layer or the far end agreed to more (T.4 H.5.3) */
    uint8_t back[3], fore[3];           /* the base colours, R G B: where a layer is not */
    t44_layer image[2];                 /* the background, the foreground */
} t44_stripe;

typedef struct t44_enc t44_enc_t;
/* octets of work with which this stripe is sure to go; the mask, which waits
 * there coded, mostly takes far less. 0: not possible */
size_t t44_enc_work(const t44_cfg *c, const t44_stripe *s);
/* 0 or an error; the header goes out */
int  t44_enc_init(t44_enc_t *e, const t44_cfg *c, void *work, size_t size, t44_put_fn put, void *user);
/* The next stripe, when the one before has all its rows. Nothing of s is
 * needed after it but a palette, until that layer's first row */
int  t44_enc_stripe(t44_enc_t *e, const t44_stripe *s);
/* The stripe's rows: all of the mask's (packed, 1 = foreground), then all of
 * the background's, then the foreground's, each as its coder takes them.
 * T44_ENOMEM: the mask has no room; that stays */
int  t44_enc_row(t44_enc_t *e, const uint8_t *row);
/* the page is over: T44_EARG in the middle of a stripe, or without any */
int  t44_enc_end(t44_enc_t *e);

/* ---- to receive ---- */
typedef struct {
    int     version, mode;              /* as sent; mode 0 until the header was read */
    int     mask, image;                /* the coders, as sent */
    int     res;                        /* the mask's */
    int     width;                      /* 0 until known */
    int     stripes;                    /* so far */
} t44_info;

typedef struct t44_dec t44_dec_t;
/* octets of work for stripes of three layers, all at the mask's resolution,
 * whose coders need `coder`: the largest of jpeg_dec_work and t43_dec_work
 * for what may come. 0: not possible */
size_t t44_dec_work(int width, long stripe, size_t coder);
/* max_rows: a page of more is an error, T44_EDATA; 0: 65535 */
int  t44_dec_init(t44_dec_t *d, long max_rows, void *work, size_t size, t44_row_fn row, void *user);
/* 0: more is wanted; 1: the page is whole, the rest is ignored; or an error,
 * which stays */
int  t44_dec_data(t44_dec_t *d, const uint8_t *data, size_t octets);
/* the data ended: 0 if the page is whole */
int  t44_dec_end(const t44_dec_t *d);
const t44_info *t44_dec_info(const t44_dec_t *d);
long t44_dec_rows(const t44_dec_t *d);                  /* rows handed on */

#include "t44_priv.h"
#endif
