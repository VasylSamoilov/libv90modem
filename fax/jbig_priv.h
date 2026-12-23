/* jbig.h's structs, and T.82's arithmetic coder for the tests. */
#ifndef V90M_FAX_JBIG_PRIV_H
#define V90M_FAX_JBIG_PRIV_H
#include "jbig.h"

/* An adapter for each context: the state of Table 24, and in the top bit the
 * more probable symbol */
#define JBIG_CONTEXTS 1024

typedef struct {
    jbig_put_fn put;
    void     *user;
    uint32_t  a, c;                     /* T.82 Table 23 */
    int       ct;
    int       buffer;                   /* the last octet, which a carry may still change */
    int       first;                    /* it is the one that FLUSH removes */
    uint32_t  sc;                       /* octets of X'ff' after it */
    uint32_t  zeros;                    /* octets of 0 not written yet: none are at a stripe's end */
    int       nout;
    uint8_t   out[128];
} jbig_ac_enc;
void jbig_ac_start(jbig_ac_enc *e);
void jbig_ac_bit(jbig_ac_enc *e, uint8_t *cx, int bit);
void jbig_ac_flush(jbig_ac_enc *e);     /* the stripe's PSCD is out, but for what is in out[] */

typedef struct {
    uint32_t  a, c;                     /* Table 25: CHIGH and CLOW in one */
    int       ct;
    int       n, at;                    /* octets waiting, the first of them */
    uint8_t   in[8];
} jbig_ac_dec;
void jbig_ac_open(jbig_ac_dec *d);      /* takes 3 octets */
int  jbig_ac_read(jbig_ac_dec *d, uint8_t *cx);         /* 2 at the most */

/* For a caller with several planes (t43.c), which knows that no NEWLEN comes
 * for the rows so far: those that wait for one are handed on. 0 or an error */
int  jbig_dec_sure(jbig_dec_t *d);

/* rows with room for the pixels around them: 128 at the left */
#define JBIG_LEFT 16
typedef uint8_t jbig_line[JBIG_LEFT + T4_ROW_OCTETS + 2];

struct jbig_enc {
    jbig_cfg  cfg;
    jbig_ac_enc ac;
    long      rows, in_stripe;
    int       done;
    int       lntp;                     /* of the row above */
    int       at, want;                 /* the adaptive pixel's place, and where the next stripe has it */
    int       checked;                  /* this stripe's rows were looked at (T.82 Annex C) */
    int32_t   all, same[128];
    int       cur;                      /* line[cur], the row above is line[(cur + 2) % 3] */
    uint8_t   cx[JBIG_CONTEXTS];
    jbig_line line[3];
};

struct jbig_dec {
    jbig_info info;
    jbig_row_fn row;
    void     *user;
    int       state, err, marker, pos;
    uint32_t  skip;                     /* of a comment */
    uint8_t   buf[20];                  /* the header, or a marker segment */
    uint32_t  yd, l0, max_rows, rows;
    uint32_t  stripe_end;               /* the row after the stripe's last */
    uint32_t  in_stripe;
    int       newlen_seen;
    /* the stripe data entity */
    int       open;                     /* one has begun */
    int       ended;                    /* its data are all here */
    int       waiting;                  /* it is over, and its rows wait for a NEWLEN */
    int       reset;                    /* it ended with SDRST */
    int       primed;
    jbig_ac_dec ac;
    int       nmove, nnext;             /* AT moves of this stripe, of the next */
    struct { uint32_t y; int tx; } move[4], next[4];
    /* the row at hand */
    int       x, tp_read, lntp, at;
    unsigned  w0;                       /* its last pixels */
    int       cur;
    uint8_t   cx[JBIG_CONTEXTS];
    jbig_line line[3];
};
#endif
