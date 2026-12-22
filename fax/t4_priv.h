/* t4.h's structs and tables. No pointers into themselves: both can be
 * copied. Rows are kept as their changes of colour: the pixel each one is
 * at, in rising order, the first one to black (0 for a row that starts
 * black), then the width three times, so that a search needs no other end. */
#ifndef V90M_FAX_T4_PRIV_H
#define V90M_FAX_T4_PRIV_H
#include "t4.h"

#define T4_CHANGES (T4_MAX_WIDTH + 4)

struct t4_enc {
    uint32_t acc;                       /* bits not yet out, the last one lowest */
    int      n;                         /* how many, 7 at most between calls */
    t4_coding coding;
    int      width, k, min_bits;
    int      left;                      /* MR: two-dimensional rows until the next other one */
    int      ref;                       /* which of chg is the row above */
    uint16_t chg[2][T4_CHANGES];
};

struct t4_dec {
    uint32_t acc;                       /* bits not yet used, the next one lowest */
    int      n;
    t4_coding coding;
    int      width, state;
    int      a0, colour;                /* where in the row, and in which colour */
    int      b;                         /* b1's index in the row above */
    int      runs;                      /* horizontal mode: runs still to come; 0: a one-dimensional row */
    int      have;                      /* what is there of this row, HAVE_ in t4.c */
    int      need_1d;                   /* MR: the row above is not known */
    int      zeros;                     /* before an EOL, since the last code word */
    unsigned last;                      /* the last code word, its end in bit 15 */
    int      eols;                      /* with nothing between them */
    int      ended;                     /* RTC or EOFB was read */
    int      ref, nchg;                 /* the row above; the changes of this one */
    long     rows, bad;
    int      run, bad_run;
    t4_row_fn row;
    void    *user;
    uint16_t chg[2][T4_CHANGES];
    uint8_t  line[T4_ROW_OCTETS];       /* the last good row */
};

#define T4_ENC_TAB 104
#define T4_DEC_TAB 504
extern const uint16_t t4_enc_tab[2][T4_ENC_TAB];
extern const uint16_t t4_dec_base[2][8];
extern const uint8_t  t4_dec_mask[2][8];
extern const uint16_t t4_dec_tab[T4_DEC_TAB];
#endif
