/* Lists of colours: T.45, run-length colour coding. T.44 has it for the
 * colours of a foreground, one for each symbol of a T.88 (JBIG2) mask; what
 * a value means is said there, not here. Pure: no session, no allocation.
 *
 * A value is ncomp components of complen octets each, the high one first, as
 * it is in the stream: at most T45_MAX_VALUE octets.
 *
 * Memory: about 1 kB each for t45_enc_t and t45_dec_t.
 *
 * No other maker's T.45 was at hand: this is checked against the text and
 * its Appendix I only. Where the text leaves room:
 *   - NVALS counts the values of the stream, for palette indices too (2.1.1
 *     says there "the number of indexes in the palette", which would leave
 *     the end of the data, 2.1.2, unknown);
 *   - a run of 0 is legal (2.1.2): it is read and stands for nothing, and
 *     never written;
 *   - runs that together pass NVALS are an error. */
#ifndef V90M_FAX_T45_H
#define V90M_FAX_T45_H
#include <stddef.h>
#include <stdint.h>

#define T45_MAX_VALUE 1020              /* 255 components of 4 octets */

enum {
    T45_EARG   = -1,                    /* a call not as this file says */
    T45_EDATA  = -2,                    /* not a T.45 stream, a broken one, or more values than allowed */
    T45_ETRUNC = -3                     /* the data ended before the values did */
};

/* octets, in pieces of any size */
typedef void (*t45_put_fn)(void *user, const uint8_t *data, size_t octets);
/* the same value `run` times over, 1 to 65535 */
typedef void (*t45_run_fn)(void *user, const uint8_t *value, unsigned run);

typedef struct {
    int      ncomp;                     /* 1 to 255 */
    int      complen;                   /* 1, 2 or 4 octets */
    uint32_t nvals;                     /* values in all; 0 is legal */
} t45_cfg;

/* ---- to send ---- */
typedef struct t45_enc t45_enc_t;
/* 0 or an error; the header goes out */
int  t45_enc_init(t45_enc_t *e, const t45_cfg *c, t45_put_fn put, void *user);
/* the next value, `run` times over. 0; T45_EARG if that is more than
 * cfg.nvals, and nothing is taken. Equal values in calls that follow each
 * other become one run */
int  t45_enc_value(t45_enc_t *e, const uint8_t *value, uint32_t run);
/* the values are over: T45_EARG if they are fewer than cfg.nvals */
int  t45_enc_end(t45_enc_t *e);

/* ---- to receive ---- */
typedef struct t45_dec t45_dec_t;
/* max_values: a list of more is T45_EDATA (4 octets can stand for 65535
 * values); 0: any number */
int  t45_dec_init(t45_dec_t *d, uint32_t max_values, t45_run_fn run, void *user);
/* 0: more is wanted; 1: the list is whole, the rest is ignored; or an error,
 * which stays */
int  t45_dec_data(t45_dec_t *d, const uint8_t *data, size_t octets);
/* the data ended: 0 if the list is whole */
int  t45_dec_end(const t45_dec_t *d);
const t45_cfg *t45_dec_info(const t45_dec_t *d);        /* ncomp 0: the header is not here yet */
uint32_t t45_dec_values(const t45_dec_t *d);            /* values handed on */

struct t45_enc {
    t45_cfg   cfg;
    t45_put_fn put;
    void     *user;
    uint32_t  left;                     /* values not given yet */
    uint32_t  run;                      /* of the value that waits; 0: none does */
    int       done;
    uint8_t   out[3 + T45_MAX_VALUE];   /* room for RUNLEN, then that value */
};
struct t45_dec {
    t45_cfg   cfg;
    t45_run_fn put;
    void     *user;
    uint32_t  max, values;
    int       state, err, pos;
    unsigned  run;
    uint8_t   buf[T45_MAX_VALUE];       /* the header, or a value */
};
#endif
