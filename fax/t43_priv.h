/* t43.h's structs. */
#ifndef V90M_FAX_T43_PRIV_H
#define V90M_FAX_T43_PRIV_H
#include "t43.h"
#include "jbig.h"
#include "jpeg_priv.h"

#define T43_MAX_PLANES 36

/* a component of n bits to and from jpeg_col.c's 12, both linear */
typedef struct { int32_t mul, add; } t43_depth;

/* what both sides know of a page's pixels */
typedef struct {
    t43_space space;
    int     type, ncomp;                /* ncomp: values a pixel, 1 or 3 */
    int     bits[3], planes;
    int     wide;                       /* two octets a value in a row of T43_RAW */
    int     col8;                       /* 8 bits everywhere: jpeg_col.c takes them as they are */
    t43_depth depth[3];
    jpeg_col_t col;
} t43_pix;

struct t43_enc {
    t43_cfg   cfg;
    t43_pix   pix;
    t43_put_fn put;
    void     *user;
    jbig_enc_t *plane;
    uint8_t  *buf;                      /* the planes of a stripe, one after the other */
    size_t    octets;                   /* of a row of a plane */
    long      cap, held, rows;          /* rows buf has room for, that wait in it, all told */
    int       done;
};

struct t43_dec {
    t43_info  info;
    t43_pix   pix;
    t43_row_fn row;
    void     *user;
    uint8_t  *work;                     /* the planes' coders, the palette, a row, the planes */
    size_t    size, coders;             /* coders: octets of the first of these */
    int       state, err;
    /* the entries before the planes */
    int       marker, id;
    uint32_t  left;                     /* octets of this one that are not here yet */
    int       pos;
    uint8_t   seg[20];                  /* its first octets, or JBIG's header, or a segment there */
    size_t    pal_octets, pal_at;
    /* the planes */
    jbig_dec_t *plane;
    int       p;                        /* whose stripe is next, or has begun; info.planes: none is */
    uint32_t  s;                        /* its number */
    int       open;                     /* some of it was here */
    int       newlen;
    uint32_t  yd, l0, max_rows;
    uint32_t  skip;                     /* of a comment */
    uint8_t  *buf, *rowbuf;
    size_t    octets;
    uint32_t  cap, rows;
    int       into, full;               /* the plane that decodes; a row had no room */
};
#endif
