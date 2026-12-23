/* Colour and grey pages: T.81 (JPEG) as T.4 Annex E and Annex I use it. Rows
 * of pixels in, octets out, and back. No session, no allocation: the caller
 * owns the structs and the rows' memory. Fixed point throughout.
 *
 * A row is, by what the coder was told:
 *   JPEG_LAB, JPEG_YCC  sRGB: 3 octets a pixel, R G B; 1 for grey (R = G = B)
 *   JPEG_RAW            the coded components as they are: 3 octets a pixel, or
 *                       1; with 12 bits 2 octets each, the high one first
 * L*, a* and b* are T.42's; sRGB is under D65, so the white point is moved
 * (Bradford) to the page's own, and white stays white. To send, a colour that
 * the gamut does not hold gets paler and keeps its hue: with T.42's, strong
 * blues, violets and magentas.
 *
 * Memory: about 4 kB for jpeg_enc_t and 9 kB for jpeg_dec_t, and `work`,
 * from the caller, aligned as malloc's is. For colour at T4_MAX_WIDTH (4864)
 * and 8 bits: 126 kB to code with chrominance subsampled, 117 kB without; to
 * decode either, 131 kB. Twice that, near enough, for 12 bits. An A4 page at
 * 200 dots an inch (1728) takes 0.36 of it. */
#ifndef V90M_FAX_JPEG_H
#define V90M_FAX_JPEG_H
#include <stddef.h>
#include <stdint.h>

typedef enum {
    JPEG_LAB,                           /* T.4 Annex E, T.42's CIELAB */
    JPEG_YCC,                           /* T.4 Annex I, sYCC: 8 bits, no G3FAX markers */
    JPEG_RAW
} jpeg_space;

enum {
    JPEG_EARG    = -1,                  /* a call not as this file says */
    JPEG_ENOMEM  = -2,                  /* work is too small for this page */
    JPEG_EDATA   = -3,                  /* not a JPEG stream, or a broken one */
    JPEG_EUNSUP  = -4,                  /* legal, but no fax: progressive, arithmetic, several scans ... */
    JPEG_ETRUNC  = -5                   /* the data ended before the page did */
};

/* octets, in pieces of any size */
typedef void (*jpeg_put_fn)(void *user, const uint8_t *data, size_t octets);
/* the next row, from the top */
typedef void (*jpeg_row_fn)(void *user, const uint8_t *row);

/* ---- to send ---- */
typedef struct {
    jpeg_space space;                   /* JPEG_RAW: written as JPEG_LAB's, G3FAX markers and all */
    int     width;                      /* pixels, to 65535 */
    int     height;                     /* 0: not known yet, DNL says it at the end */
    int     colour;                     /* 0: grey, one component */
    int     bits;                       /* a component: 8 (0 too), or 12, which needs the far end's consent */
    int     subsample;                  /* 1: 4:1:1, a* and b* at half the resolution both ways; 0: 1:1:1 (consent) */
    int     quality;                    /* 1 to 100; 50: T.81's tables K.1 and K.2, 75: half their steps */
    int     restart;                    /* MCUs between restart markers, to 65535; 0: none */
    int     res;                        /* pixels per 25.4 mm, for the G3FAX marker; 0: 200 */
    int16_t gamut[6];                   /* offset and range of L*, a*, b* (T.4 E.6.6; consent); all 0: T.42's */
} jpeg_cfg;

typedef struct jpeg_enc jpeg_enc_t;
size_t jpeg_enc_work(const jpeg_cfg *c);                /* octets of work; 0: c is not possible */
/* 0 or an error; the headers go out */
int  jpeg_enc_init(jpeg_enc_t *e, const jpeg_cfg *c, void *work, size_t size, jpeg_put_fn put, void *user);
/* 0; JPEG_EARG for a row too many */
int  jpeg_enc_row(jpeg_enc_t *e, const uint8_t *row);
/* the rows are over: fewer than cfg.height is all right (DNL again), none
 * at all is not */
int  jpeg_enc_end(jpeg_enc_t *e);

/* ---- to receive ---- */
typedef struct {
    int     width;                      /* 0 until the frame header was read */
    int     height;                     /* 0 until known: with DNL, at the page's end */
    int     colour, bits;
    int     subsample;                  /* 1: 4:1:1, 0: 1:1:1, -1: another ratio (decoded all the same) */
    int     restart;
    int     g3fax;                      /* the G3FAX marker was there: a fax page as T.4 Annex E has it */
    int     res;                        /* from that marker, or 0 */
    int16_t gamut[6];                   /* in use, T.42's or the page's own */
    uint8_t illum[4];                   /* E.6.7's code, D50 unless the page said another */
} jpeg_info;

typedef struct jpeg_dec jpeg_dec_t;
/* octets of work for a page that wide, 4:1:1 or 1:1:1, 8 or 12 bits */
size_t jpeg_dec_work(int width, int bits);
int  jpeg_dec_init(jpeg_dec_t *d, jpeg_space space, void *work, size_t size, jpeg_row_fn row, void *user);
/* 0: more is wanted; 1: the page is whole, the rest is ignored; or an error,
 * which stays. Rows come as soon as they are certain: the last ones with the
 * end of the page */
int  jpeg_dec_data(jpeg_dec_t *d, const uint8_t *data, size_t octets);
/* the data ended: 0 if the page is whole */
int  jpeg_dec_end(const jpeg_dec_t *d);
const jpeg_info *jpeg_dec_info(const jpeg_dec_t *d);
long jpeg_dec_rows(const jpeg_dec_t *d);                /* rows handed on */

#include "jpeg_priv.h"
#endif
