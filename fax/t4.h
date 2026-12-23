/* T.4 and T.6 coding: MH (one-dimensional), MR (two-dimensional, K), MMR.
 * Pure: no session, no allocation. A row is packed pixels, 1 = black, the
 * leftmost in the top bit, `width` of them (T4_MAX_WIDTH at most). */
#ifndef V90M_FAX_T4_H
#define V90M_FAX_T4_H
#include <stddef.h>
#include <stdint.h>
#define T4_MAX_WIDTH 4864       /* A3 at 400 dots an inch */
#define T4_ROW_OCTETS ((T4_MAX_WIDTH + 7) / 8)
typedef enum { T4_MH, T4_MR, T4_MMR } t4_coding;

/* coded bits go out least significant bit of each octet first (the line's
 * order): the first bit on the line is bit 0 */
typedef struct t4_enc t4_enc_t;
/* k: MR's K (2 or 4); min_bits: the shortest coded row, fill included
 * (T.30's minimum scan line time); 0 with ECM and for MMR */
int t4_enc_init(t4_enc_t *e, t4_coding coding, int width, int k, int min_bits);
/* The coded octets of a row into out (room for T4_ENC_MAX); returns how
 * many. Bits short of an octet are kept for the next call */
#define T4_ENC_MAX (T4_MAX_WIDTH + 1024)
int t4_enc_row(t4_enc_t *e, const uint8_t *row, uint8_t *out, size_t room);
/* RTC (MH, MR) or EOFB (MMR), the last octet filled with zeros */
int t4_enc_end(t4_enc_t *e, uint8_t *out, size_t room);

typedef struct t4_dec t4_dec_t;
/* row: called for every row; bad != 0: it did not decode, and is the last
 * good row again (T.4 leaves this to the terminal) */
typedef void (*t4_row_fn)(void *user, const uint8_t *row, int bad);
int  t4_dec_init(t4_dec_t *d, t4_coding coding, int width, t4_row_fn row, void *user);
/* 1: the page's end was read (RTC, EOFB), the rest is ignored. MH and MR go
 * on at the next EOL after an error; MMR cannot, and reports t4_dec_bad */
int  t4_dec_bits(t4_dec_t *d, const uint8_t *data, size_t octets);
/* the data ended: what is left; returns the rows in all */
long t4_dec_end(t4_dec_t *d);
long t4_dec_rows(const t4_dec_t *d);
long t4_dec_bad(const t4_dec_t *d);          /* bad rows */
int  t4_dec_bad_run(const t4_dec_t *d);      /* the longest run of them */

#include "t4_priv.h"
#endif
