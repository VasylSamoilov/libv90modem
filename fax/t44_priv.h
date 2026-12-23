/* t44.h's structs. */
#ifndef V90M_FAX_T44_PRIV_H
#define V90M_FAX_T44_PRIV_H
#include "t44.h"
#include "jbig.h"
#include "jpeg_priv.h"

struct t44_enc {
    t44_cfg   cfg;
    t44_put_fn put;
    void     *user;
    uint8_t  *work;
    size_t    size, coded;              /* coded: octets of the mask in work */
    int       err, stripes;
    int       layers, now;              /* of this stripe: still to come, the one whose rows come */
    long      left;                     /* rows of that one */
    uint8_t   head[31];                 /* the stripe's parameters, until its mask's length is known */
    t44_layer image[2];
    jpeg_cfg  jpeg[2];
    t43_cfg   t43[2];
    union {
        t4_enc_t   t4;
        jbig_enc_t jbig;
        jpeg_enc_t jpeg;
        t43_enc_t  t43;
    } u;
};

/* an image layer of the stripe at hand */
typedef struct {
    uint32_t  x, y;                     /* its first pixel, in the mask's */
    uint32_t  w, rows;                  /* its own pixels a row; rows so far */
    uint32_t  f;                        /* pixels of the mask for one of its own, each way; 0: not known yet */
    int       octets;                   /* a pixel: 1 (grey) or 3 */
} t44_part;

struct t44_dec {
    t44_info  info;
    t44_row_fn row;
    void     *user;
    uint8_t  *work;                     /* a row to hand on; the mask; the background; a layer's coder */
    size_t    size, used;               /* used: by what stays while the next layer comes */
    long      max_rows, rows;
    int       state, err, fault;        /* fault: found in a row of a layer's coder */
    int       head;                     /* how much of the page's header is over */
    int       id, pos, large;           /* the segment at hand; large: with an Optional length */
    uint32_t  left;                     /* its octets that are not here yet, or the mask's */
    uint8_t   seg[64];
    int16_t   gamut_lab[6], gamut_ycc[6];
    uint8_t   illum[4];
    jpeg_col_t col;
    int       col_ok;
    /* the stripe */
    int       layers, now;              /* all of them; the one that comes */
    int       t43;                      /* its coder is T.43's */
    uint32_t  height, y, mask_rows;     /* y: rows handed on */
    uint8_t   base[2][3];               /* R G B */
    t44_part  part[2];
    uint8_t  *mask, *back;
    size_t    coder;                    /* where the layer's coder has its work */
    union {
        t4_dec_t   t4;
        jbig_dec_t jbig;
        jpeg_dec_t jpeg;
        t43_dec_t  t43;
    } u;
};
#endif
