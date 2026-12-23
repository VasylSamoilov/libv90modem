/* Black and white pages: T.82 (JBIG) in T.85's profile, single-progression
 * sequential coding of one plane. Pure: no session, no allocation. A row is
 * t4.h's: packed pixels, 1 = black, the leftmost in the top bit. The coded
 * octets are T.82's; on the line each goes least significant bit first
 * (T.85 clause 3), as all of T.30's data does.
 *
 * Memory: jbig_enc_t and jbig_dec_t are under 4 kB each, for any page of up to
 * T4_MAX_WIDTH pixels a row; nothing else is needed. */
#ifndef V90M_FAX_JBIG_H
#define V90M_FAX_JBIG_H
#include <stddef.h>
#include <stdint.h>
#include "t4.h"

enum {
    JBIG_EARG    = -1,                  /* a call not as this file says */
    JBIG_EDATA   = -2,                  /* not a JBIG stream, or a broken one */
    JBIG_EUNSUP  = -3,                  /* legal T.82, but outside T.85's profile, or wider than T4_MAX_WIDTH */
    JBIG_ETRUNC  = -4,                  /* the data ended before the page did */
    JBIG_EABORT  = -5                   /* the sender gave the page up (ABORT) */
};

/* octets, in pieces of any size */
typedef void (*jbig_put_fn)(void *user, const uint8_t *data, size_t octets);
/* the next row, from the top */
typedef void (*jbig_row_fn)(void *user, const uint8_t *row);

/* ---- to send ---- */
typedef struct {
    int     width;                      /* 1 to T4_MAX_WIDTH */
    long    height;                     /* rows; 0: not known, NEWLEN says it at the end */
    int     newlen;                     /* 1: height is only the most there may be, NEWLEN corrects it */
    long    stripe;                     /* L0, rows a stripe; 0: 128, T.85's basic one. Others need consent */
    int     two_line;                   /* LRLTWO: the two-line template: quicker, some 5 % longer */
    int     tp;                         /* TPBON: rows like the one above cost next to nothing */
    int     mx;                         /* 0 to 127: how far the adaptive pixel may go, for halftones; 0: stays */
    int     reset;                      /* 1: every stripe begins afresh (SDRST) */
} jbig_cfg;

typedef struct jbig_enc jbig_enc_t;
/* 0 or an error; the header goes out */
int  jbig_enc_init(jbig_enc_t *e, const jbig_cfg *c, jbig_put_fn put, void *user);
/* 0; JBIG_EARG for a row too many. Bits past the width do not matter */
int  jbig_enc_row(jbig_enc_t *e, const uint8_t *row);
/* the rows are over. Fewer than cfg.height: JBIG_EARG unless cfg.newlen;
 * none at all: JBIG_EARG */
int  jbig_enc_end(jbig_enc_t *e);

/* ---- to receive ---- */
typedef struct {
    int     width;                      /* 0 until the header was read */
    long    height;                     /* 0 until known: with NEWLEN, at the page's end */
    long    stripe;                     /* L0 */
    int     two_line, tp, mx;
    int     newlen;                     /* VLENGTH: the height may yet change */
} jbig_info;

typedef struct jbig_dec jbig_dec_t;
/* max_rows: a page of more is an error, JBIG_EDATA (a few octets can stand
 * for any number of white rows); 0: 65535 */
int  jbig_dec_init(jbig_dec_t *d, long max_rows, jbig_row_fn row, void *user);
/* 0: more is wanted; 1: the page is whole, the rest is ignored; or an error,
 * which stays */
int  jbig_dec_data(jbig_dec_t *d, const uint8_t *data, size_t octets);
/* The data ended: 0 if the page is whole. When the height could still have
 * changed (info.newlen) the last rows come only now. JBIG_ETRUNC then: the
 * stripe that came last is all there, but may have rows that no one sent */
int  jbig_dec_end(jbig_dec_t *d);
const jbig_info *jbig_dec_info(const jbig_dec_t *d);
long jbig_dec_rows(const jbig_dec_t *d);                /* rows handed on */

#include "jbig_priv.h"
#endif
