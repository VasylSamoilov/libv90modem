/* A colour page made into T.44's layers (t44.h) without help: rows of R G B
 * in, octets out. No allocation: the caller owns the struct and the memory.
 *
 * The page goes in stripes of 256 rows, T.4 H.5.3's most without consent.
 * What is darker than T44P_DARK in red, green and blue is the mask, in one
 * colour a stripe, their mean: letters and lines, sharp at the page's full
 * resolution. The rest is the background, of a lower resolution if wished;
 * under the mask it has the colour beside it, so that the letters leave no
 * edges there. A stripe whose rest is all one colour has no background, just
 * that base colour: a page of text costs what it does in black and white. */
#ifndef V90M_FAX_T44_PAGE_H
#define V90M_FAX_T44_PAGE_H
#include "t44.h"

#define T44P_DARK 48
#define T44P_ROWS 256

typedef struct {
    int width;                          /* 1 to T4_MAX_WIDTH */
    int res;                            /* pixels per 25.4 mm */
    int factor;                         /* pixels of the page for one of the background, each way; divides res */
    int mask;                           /* T44_MH and on */
    int t43;                            /* the background without loss; else JPEG with these: */
    int bits, subsample, quality;       /* bits: 8 or 12, T.43's too */
} t44p_cfg;

typedef struct {
    t44_enc_t t44;
    t44p_cfg  cfg;
    uint8_t  *rows, *line;              /* the stripe; a row of a layer */
    int       n, any, err;              /* rows waiting; stripes went */
} t44p_t;

size_t t44p_work(const t44p_cfg *c);    /* octets; 0: c is not possible */
/* 0 or t44.h's errors, which stay. work: aligned as malloc's */
int t44p_init(t44p_t *e, const t44p_cfg *c, void *work, size_t size, t44_put_fn put, void *user);
int t44p_row(t44p_t *e, const uint8_t *rgb);
int t44p_end(t44p_t *e);                /* T44_EARG: there was no row */
#endif
