/* jpeg.h's structs, and what jpeg_enc.c, jpeg_dec.c and jpeg_col.c share. */
#ifndef V90M_FAX_JPEG_PRIV_H
#define V90M_FAX_JPEG_PRIV_H
#include "jpeg.h"

/* jpeg_col.c: a pixel of a row to and from the components as coded */
typedef struct {
    jpeg_space space;
    int     colour, bits;
    int32_t off[3];                     /* gamut offsets, in steps of `bits` */
    int32_t mul[3];                     /* to code: steps for 1, Q16. To decode: see jpeg_col.c */
    int16_t from[9];                    /* X/Xn, Y/Yn, Z/Zn to linear sRGB, 4096 for 1 */
} jpeg_col_t;

int  jpeg_col_init(jpeg_col_t *c, jpeg_space space, int colour, int bits, const int16_t gamut[6],
                   const uint8_t illum[4], int decode);
void jpeg_col_in(const jpeg_col_t *c, const uint8_t *px, int n[3]);     /* one pixel to components */
void jpeg_col_out(const jpeg_col_t *c, const int n[3], uint8_t *px);
int  jpeg_col_octets(const jpeg_col_t *c);                              /* a pixel in a row */
int  jpeg_illum_known(const uint8_t illum[4]);

/* T.81 A.3.3 for samples of `bits`, level shift done by the caller. The
 * forward one gives eight times the coefficients */
void jpeg_fdct(int16_t s[64], int32_t f[64], int bits);
/* f holds coefficients within +-32767; only_dc: the others are 0 */
void jpeg_idct(const int16_t f[64], int16_t s[64], int bits, int only_dc);

typedef struct { uint16_t code[256]; uint8_t len[256]; } jpeg_ehuff;
struct jpeg_enc {
    jpeg_cfg  cfg;
    jpeg_col_t col;
    jpeg_put_fn put;
    void     *user;
    int       ncomp, h, mcus;           /* h: L*'s sampling, both ways; MCUs a row */
    int       rows, row_in;             /* all told; in this row of MCUs */
    int       done;
    int       pred[3];
    int       left, rst;                /* MCUs to the next restart marker, its number */
    uint32_t  acc;
    int       nbits, nout;
    uint8_t   out[256];
    uint16_t  quant[2][64];             /* zig-zag */
    jpeg_ehuff dc[2], ac[2];
    void     *plane[3];                 /* a row of MCUs of each component */
    int       stride[3];
    uint16_t *half;                     /* sums of a* and b* over the pixels of one of theirs */
};

typedef struct {
    int       ok;
    int32_t   maxcode[18];              /* T.81 F.2.2.3 */
    int       valptr[17], mincode[17];
    uint16_t  look[256];                /* by the next 8 bits: length and value; 0: a longer word */
    uint8_t   val[256];
} jpeg_dhuff;
typedef struct {
    int       id, h, v, tq, td, ta;
    int       pred, stride;             /* stride in samples */
    void     *plane;
} jpeg_comp;
struct jpeg_dec {
    jpeg_info info;
    jpeg_col_t col;
    jpeg_space space;
    jpeg_row_fn row;
    void     *user;
    uint8_t  *work;
    size_t    size;
    int       state, err;
    /* marker segments */
    int       marker, seglen, segpos;
    int       tab, tabpos, tabsum;      /* DQT and DHT: which table, how far */
    uint8_t   seg[32];                  /* the start of the others */
    uint8_t   bits[16];
    uint16_t  quant[4][64];             /* zig-zag */
    int       quant_ok[4];
    jpeg_dhuff huff[2][4];
    /* the frame */
    int       ncomp, hmax, vmax, mcus;
    jpeg_comp comp[3];
    int       scanned;
    uint8_t  *rowbuf;
    long      rows;                     /* handed on */
    int       held;                     /* a row of MCUs is decoded, not handed on */
    /* the scan */
    uint32_t  acc;
    int       nbits, ff, pending;       /* pending: a marker ended the entropy-coded data */
    int       left, rst;
    int       mcu_x, mcu_y, c, bh, bv;  /* the block at hand */
    int       k, more, run;             /* its next coefficient; bits to come of it, -1: a code word */
    int       only_dc;
    int16_t   f[64];
};

#define JPEG_HUFF_VALS 832
#define JPEG_TEMPS 11
extern const uint8_t  jpeg_zigzag[64];
extern const uint8_t  jpeg_quant[2][64];
extern const uint8_t  jpeg_huff_bits[8][16];
extern const uint8_t  jpeg_huff_vals[JPEG_HUFF_VALS];
extern const uint16_t jpeg_linear[256];
extern const uint8_t  jpeg_gamma[512];
extern const uint16_t jpeg_cbrt[225];
extern const int16_t  jpeg_to_d50[9];
extern const uint8_t  jpeg_illum[8][4];
extern const int16_t  jpeg_from_illum[8][9];
extern const uint16_t jpeg_temp[JPEG_TEMPS];
extern const int16_t  jpeg_from_temp[JPEG_TEMPS][9];
#endif
