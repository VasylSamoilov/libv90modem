/* T.30's frames and their bits: HDLC (5.3.1 to 5.3.7), the identification
 * strings, DIS and DCS (Table 2). No state but what the caller holds. */
#include <string.h>
#include "t30_frame.h"

uint8_t t30_rev8(uint8_t x)
{
    x = (uint8_t)((x & 0x55) << 1 | (x >> 1 & 0x55));
    x = (uint8_t)((x & 0x33) << 2 | (x >> 2 & 0x33));
    return (uint8_t)(x << 4 | x >> 4);
}

/* ------------------------------------------------------------ frames */

int t30_put_frame(uint8_t *list, int n, int room, int last, int fcf, const uint8_t *fif, int len)
{
    uint8_t *p = list + n + 1;
    uint16_t f;
    if (n + 1 + 3 + len + 2 > room) return n;
    p[0] = 0xFF;                                        /* 5.3.4 */
    p[1] = last ? W_CTL | 0x10 : W_CTL;                 /* 5.3.5: X is 1 in the final frame */
    p[2] = t30_rev8((uint8_t)fcf);
    if (len) memcpy(p + 3, fif, (size_t)len);
    f = (uint16_t)~v42_fcs16(V42_FCS16_INIT, p, (size_t)len + 3);
    p[len+3] = (uint8_t)f;
    p[len+4] = (uint8_t)(f >> 8);
    list[n] = (uint8_t)(len + 5);
    return n + 1 + len + 5;
}

static void hrx_push(struct t30_hrx *h, uint8_t *buf, int max, int bit)
{
    h->cur = (uint8_t)(h->cur | bit << h->nbits);
    if (++h->nbits < 8) return;
    if (h->len < max) buf[h->len] = h->cur;
    if (h->len <= max) h->len++;                        /* max + 1: too long */
    h->cur = h->nbits = 0;
}

int t30_hrx_bit(struct t30_hrx *h, uint8_t *buf, int max, int bit)
{
    int ones = h->ones, r = T30_HRX_FLAG;
    if (bit) {
        if (ones < 8) h->ones++;
        if (ones < 5) { if (h->in) hrx_push(h, buf, max, 1); }
        else if (ones == 6) {                           /* the seventh: no flag, no frame */
            h->in = h->flags = 0;
            return T30_HRX_ABORT;
        }
        return T30_HRX_NONE;
    }
    h->ones = 0;
    if (ones == 5) return T30_HRX_NONE;                 /* put in by the sender */
    if (ones != 6) {
        if (h->in) hrx_push(h, buf, max, 0);
        return T30_HRX_NONE;
    }
    /* a flag: five of its ones are in cur, and its zero unless that was the
     * flag's before it */
    if (h->in && !h->len && h->nbits != 6 && h->nbits != 5) h->flags = 0;
    if (h->in && h->len) {
        h->flags = 0;
        r = T30_HRX_BAD;
        if (h->nbits == 6 && h->len > 4 && h->len <= max &&
            v42_fcs16(V42_FCS16_INIT, buf, h->len) == V42_FCS16_GOOD) r = h->len - 2;
    }
    if (h->flags < 200) h->flags++;
    h->in = 1;
    h->cur = h->nbits = 0;
    h->len = 0;
    return r;
}

int t30_q(uint8_t fcf2)
{
    int f = t30_rev8(fcf2);
    if (!f) return 0;
    switch (f & 0x7F) {
    case F_MPS: case F_PMPS: return F_MPS;
    case F_EOM: case F_PEOM: case F_EOS: return F_EOM;
    case F_EOP: case F_PEOP: return F_EOP;
    default: return -1;
    }
}

/* ------------------------------------------------------------ identification */

/* The last digit goes first, each with its low bit first; the places left
 * are spaces (5.3.6.2.4, Table 3) */
int t30_put_id(uint8_t *fif, const char *id)
{
    int n = 0, i;
    while (n < 20 && id[n]) n++;
    for (i = 0; i < 20; i++) {
        char c = i < n ? id[n-1-i] : ' ';
        fif[i] = (uint8_t)((c >= '0' && c <= '9') || c == '+' ? c : ' ');
    }
    return 20;
}

/* What machines write there is not always digits: anything printable is kept */
void t30_get_id(char id[21], const uint8_t *fif, int n)
{
    int i, k = 0;
    if (n > 20) n = 20;
    for (i = n - 1; i >= 0; i--) {
        int c = fif[i] >= 0x20 && fif[i] < 0x7F ? fif[i] : ' ';
        if (c == ' ' && !k) continue;
        id[k++] = (char)c;
    }
    while (k && id[k-1] == ' ') k--;
    id[k] = 0;
}

/* ------------------------------------------------------------ Table 2 */

int t30_bit(const uint8_t *fif, int n, int b)
{
    int e;
    if (b < 1 || b > n * 8) return 0;
    for (e = 24; e < b; e += 8)                         /* note 5 */
        if (!(fif[(e - 1) >> 3] >> 7)) return 0;
    return fif[(b - 1) >> 3] >> ((b - 1) & 7) & 1;
}

static void put(uint8_t *fif, int b) { fif[(b - 1) >> 3] |= (uint8_t)(1u << ((b - 1) & 7)); }

/* the field's length: 24 bits at least, and the extend bits for more */
static int extend(uint8_t *fif)
{
    int n = T30_FIF_MAX, i;
    while (n > 3 && !fif[n-1]) n--;
    for (i = 2; i < n - 1; i++) fif[i] |= 0x80;
    return n;
}

/* bits 11 to 14 as a number, bit 11 lowest */
static int bits4(const uint8_t *fif) { return fif[1] >> 2 & 15; }

static const struct { int16_t rate; uint8_t code; } mode_tab[FP_NMODES] = {
    [FP_V27_2400]  = { 2400, 0 },  [FP_V27_4800]  = { 4800, 2 },
    [FP_V29_9600]  = { 9600, 1 },  [FP_V29_7200]  = { 7200, 3 },
    [FP_V17_14400] = { 14400, 8 }, [FP_V17_12000] = { 12000, 10 },
    [FP_V17_9600]  = { 9600, 9 },  [FP_V17_7200]  = { 7200, 11 },
};

int t30_rate(int mode) { return mode > FP_V21 && mode < FP_NMODES ? mode_tab[mode].rate : 0; }

int t30_get_rate(const uint8_t *fif)
{
    int m;
    for (m = FP_V27_2400; m < FP_NMODES; m++) if (mode_tab[m].code == bits4(fif)) return m;
    return FP_NONE;
}

#define M_V27 ((1u << FP_V27_2400) | (1u << FP_V27_4800))
#define M_V29 ((1u << FP_V29_7200) | (1u << FP_V29_9600))
#define M_V17 ((1u << FP_V17_7200) | (1u << FP_V17_9600) | (1u << FP_V17_12000) | (1u << FP_V17_14400))

unsigned t30_dis_modes(const uint8_t *fif)
{
    switch (bits4(fif)) {
    case 2:  return M_V27;
    case 1:  return M_V29;
    case 3:
    case 7:  return M_V27 | M_V29;                      /* 7: and V.33, note 32 */
    case 11: return M_V27 | M_V29 | M_V17;
    default: return 1u << FP_V27_2400;                  /* 0: "fall-back mode" */
    }
}

/* By rate, V.17 before V.29, whose turn at a rate does not come when V.17
 * failed at it: V.29 needs the better line */
int t30_slower(unsigned modes, int mode)
{
    static const uint8_t order[] = { FP_V17_14400, FP_V17_12000, FP_V17_9600, FP_V29_9600,
                                     FP_V17_7200, FP_V29_7200, FP_V27_4800, FP_V27_2400 };
    unsigned i;
    for (i = 0; i < sizeof order; i++)
        if ((modes >> order[i] & 1u) && (mode == FP_NONE || t30_rate(order[i]) < t30_rate(mode))) return order[i];
    return FP_NONE;
}

/* resolutions, the coarser one before the finer; bit: Table 2's, inch: 44 */
enum { R_STD, R_FINE, R_SFINE, R_300, R_400, R_200I, R_400I, R_100, R_N };
static const struct { uint16_t x, y; uint8_t bit, inch, cap, size; } res_tab[R_N] = {
    [R_STD]   = {  8031,  3850,  0, 0, T30_RES_STD,   0 },
    [R_FINE]  = {  8031,  7700, 15, 0, T30_RES_FINE,  0 },
    [R_SFINE] = {  8031, 15400, 41, 0, T30_RES_SFINE, 0 },
    [R_300]   = { 11811, 11811, 42, 0, T30_RES_300,   1 },
    [R_400]   = { 16063, 15400, 43, 0, T30_RES_400,   2 },
    [R_200I]  = {  7874,  7874, 15, 1, T30_RES_FINE,  0 },
    [R_400I]  = { 15748, 15748, 43, 1, T30_RES_400,   2 },
    [R_100]   = {  3937,  3937, 98, 0, T30_RES_100,   3 },
};
/* A4, B4, A3 (note 10; 300 dots an inch: T.4 clause 2) */
static const uint16_t width_tab[4][3] = { { 1728, 2048, 2432 }, { 2592, 3072, 3648 }, { 3456, 4096, 4864 },
                                          { 864, 1024, 1216 } };

static int res_of(const t30_page *p)
{
    int i;
    for (i = 0; i < R_N; i++) if (res_tab[i].x == p->xres && res_tab[i].y == p->yres) return i;
    return -1;
}

static int size_of(const t30_page *p, int r)
{
    int i;
    for (i = 0; i < 3; i++) if (width_tab[res_tab[r].size][i] == p->width) return i;
    return -1;
}

/* bits 17 and 18, DIS: how many of A4, B4, A3; (1,1) is taken as (0,1), note 6 */
static int dis_size(const uint8_t *d, int n) { return t30_bit(d, n, 18) ? 2 : t30_bit(d, n, 17) ? 1 : 0; }

/* T30_K_ and the bits of Table 2 that say so, in a DIS and in a DCS */
static const struct { uint8_t kind, bit; } kind_tab[] = {
    { T30_K_COLOUR, 69 }, { T30_K_12BIT, 71 }, { T30_K_FULL, 73 }, { T30_K_ILLUM, 74 }, { T30_K_GAMUT, 75 }
};
#define NKIND (sizeof kind_tab / sizeof *kind_tab)
#define K_JPEG (T30_K_COLOUR | T30_K_12BIT | T30_K_FULL | T30_K_ILLUM | T30_K_GAMUT)
/* and what a T.44 page may be made of (T.30 J.6: several coders and
 * resolutions may be named). JBIG and L0: see below */
static const struct { uint16_t kind; uint8_t bit; } mix_tab[] = {
    { T30_K_T43, 36 }, { T30_K_PLANES, 37 }, { T30_K_MR, 16 }, { T30_K_MMR, 31 },
    { T30_K_LONG, 95 }, { T30_K_LOW100, 98 }, { T30_K_LOW200, 15 }
};
#define NMIX (sizeof mix_tab / sizeof *mix_tab)
#define K_MASKS (T30_K_MR | T30_K_MMR | T30_K_JBIG)

/* what counts of a page's kind */
static unsigned kind_of(const t30_page *p)
{
    unsigned k = p->kind;
    if (p->coding == T30_JBIG) return k & T30_K_L0;
    if (p->coding == T30_T43) return k & ((K_JPEG & ~T30_K_FULL) | T30_K_PLANES);
    if (p->coding == T30_T44) {
        k |= T30_K_COLOUR;
        if (!(k & T30_K_T43)) k &= ~T30_K_PLANES;
        if (!(k & T30_K_JBIG)) k &= ~T30_K_L0;
        if (p->xres < 15748) k &= ~T30_K_LOW200;        /* layers are whole parts of the mask's resolution */
        if (p->xres < 7874) k &= ~T30_K_LOW100;
        return k & ~(T30_K_TABLES | T30_K_ONEBIT);
    }
    if (p->coding != T30_JPEG) return 0;
    if (!(k & T30_K_COLOUR)) k &= ~T30_K_FULL;          /* grey has nothing to subsample */
    return k & K_JPEG;
}

/* T.4 2.1, notes 34 and 62: grey and colour at square resolutions only */
static int is_square(int r) { return r != R_STD && r != R_SFINE; }

/* Note 25: who takes JPEG has 200 dots an inch and ECM, and who takes T.43
 * takes JPEG. Note 50: so does who takes T.44, as an option of colour (J.4.1) */
static int takes(const t30_cfg *c, t4_coding coding)
{
    return c->ecm && (c->codings >> T30_JPEG & 1u) && (c->codings >> coding & 1u) && (c->resolutions & T30_RES_FINE)
        && (coding != T30_T44 || (c->kinds & T30_K_COLOUR));
}

/* T.44's mode, bit 92 lowest (note 50) */
static int mrc_mode(const uint8_t *d, int n) { return t30_bit(d, n, 92) | t30_bit(d, n, 93) << 1 | t30_bit(d, n, 94) << 2; }

/* of a DIS: does the far end take pages of this coding? In mode 1 bit 119
 * says sYCC and not CIELAB, from mode 2 on both (note 83) */
static int dis_takes(const uint8_t *d, int n, t4_coding coding)
{
    int mode = mrc_mode(d, n);
    if (!t30_bit(d, n, 68) || !t30_bit(d, n, 15)) return 0;     /* notes 25, 49: the others count with these only */
    if (coding == T30_T43) return t30_bit(d, n, 36);
    if (coding == T30_T44) return t30_bit(d, n, 69) && mode && !(mode == 1 && t30_bit(d, n, 119));
    return 1;
}

/* every kind that the bits of a DIS or DCS say; kind_of() takes what counts */
static unsigned bit_kinds(const uint8_t *d, int n)
{
    unsigned i, k = 0;
    for (i = 0; i < NKIND; i++) if (t30_bit(d, n, kind_tab[i].bit)) k |= kind_tab[i].kind;
    for (i = 0; i < NMIX; i++) if (t30_bit(d, n, mix_tab[i].bit)) k |= mix_tab[i].kind;
    if (t30_bit(d, n, 78)) k |= T30_K_JBIG;
    if (t30_bit(d, n, 79)) k |= T30_K_L0;               /* a DCS has it without 78 */
    return k;
}

int t30_put_dis(uint8_t *fif, const t30_cfg *c)
{
    unsigned m = c->modes, r = c->resolutions;
    memset(fif, 0, T30_FIF_MAX);
    put(fif, 10);
    if (c->v34) put(fif, 6);                            /* 6.1.3: V.8 */
    /* What Table 2 can say: all of a recommendation, V.17 only with the
     * other two. A rate that we lack is refused with FTT when it is tried */
    if (m & M_V29) put(fif, 11);
    if ((m & (1u << FP_V27_4800)) || ((m & M_V29) && (m & M_V27))) put(fif, 12);
    if ((m & M_V17) && (m & M_V29) && (m & M_V27)) { put(fif, 12); put(fif, 14); }
    if (r & T30_RES_FINE) put(fif, 15);
    if (c->codings >> T4_MR & 1u) put(fif, 16);
    if (c->max_width >= 2432) put(fif, 18);
    else if (c->max_width >= 2048) put(fif, 17);
    put(fif, 20);                                       /* any length: nothing is printed here */
    switch (c->min_scan_ms) {
    case 0:  put(fif, 21); put(fif, 22); put(fif, 23); break;
    case 5:  put(fif, 21); break;
    case 10: put(fif, 22); break;
    case 40: put(fif, 23); break;
    default: break;                                     /* 20 ms */
    }
    if (c->ecm) {
        put(fif, 27);
        if (c->codings >> T4_MMR & 1u) put(fif, 31);    /* note 9 */
        if (c->ecm == 2) put(fif, 7);
        if (c->codings >> T30_JBIG & 1u) {
            put(fif, 78);
            if (c->kinds & T30_K_L0) put(fif, 79);      /* note 30: with 78 only */
        }
    }
    if (takes(c, T30_JPEG)) {
        unsigned i;
        put(fif, 68);
        if (takes(c, T30_T43)) {
            put(fif, 36);
            if (c->kinds & T30_K_PLANES) put(fif, 37);          /* note 46 */
        }
        if (takes(c, T30_T44)) {
            put(fif, 92);                                       /* mode 1; 119 not set: CIELAB (note 83) */
            if (c->kinds & T30_K_LONG) put(fif, 95);            /* note 51 */
        }
        for (i = 0; i < NKIND; i++) if (c->kinds & kind_tab[i].kind) put(fif, kind_tab[i].bit);
        if (r & (T30_RES_300 | T30_RES_400)) put(fif, 97);      /* note 49 */
        if (r & T30_RES_100) put(fif, 98);                      /* note 48 */
    }
    if (r & T30_RES_SFINE) put(fif, 41);
    if (r & T30_RES_300) put(fif, 42);
    if (r & T30_RES_400) put(fif, 43);
    if (r & (T30_RES_SFINE | T30_RES_300 | T30_RES_400)) put(fif, 45);  /* notes 11, 12: metric */
    return extend(fif);
}

int t30_same(const t30_page *a, const t30_page *b)
{
    return a->width == b->width && a->xres == b->xres && a->yres == b->yres && a->coding == b->coding
        && kind_of(a) == kind_of(b);
}

/* A grey or colour page as the far end allows it in this coding, its own or
 * JPEG. 0: not at all; 1: with changes; 2: as it is */
static int fit_colour(const t30_page *p, t4_coding coding, const uint8_t *dis, int n, int ecm, int r, int size, t30_page *w)
{
    unsigned can = bit_kinds(dis, n), k = kind_of(p) & can;
    if (!ecm || !dis_takes(dis, n, coding)) return 0;
    if (r == R_100 && !t30_bit(dis, n, 98)) r = R_200I;
    if (res_tab[r].bit == 43 && !(t30_bit(dis, n, 43) && t30_bit(dis, n, 97))) r = R_300;
    if (r == R_300 && !(t30_bit(dis, n, 42) && t30_bit(dis, n, 97))) r = R_200I;
    if (size > dis_size(dis, n)) size = dis_size(dis, n);
    *w = *p;
    w->coding = coding;
    w->xres = res_tab[r].x;
    w->yres = res_tab[r].y;
    w->width = width_tab[res_tab[r].size][size];
    if (coding != p->coding) k &= T30_K_COLOUR | T30_K_12BIT;   /* made anew: nothing special */
    else k |= p->kind & (coding == T30_JPEG ? T30_K_TABLES : coding == T30_T43 && (k & T30_K_COLOUR) ? T30_K_ONEBIT : 0);
    w->kind = k;
    w->kind = kind_of(w) | (k & (T30_K_TABLES | T30_K_ONEBIT));
    return t30_same(p, w) ? 2 : 1;
}

int t30_fit(const t30_cfg *c, const t30_page *p, const uint8_t *dis, int n, int ecm, unsigned no, t30_page *w)
{
    unsigned cod = 1u << T4_MH;
    int r = res_of(p), size;
    if (r < 0 || (size = size_of(p, r)) < 0) return 0;
    if (p->coding >= T30_JPEG) {
        int f;
        if (!is_square(r)) return 0;
        f = fit_colour(p, p->coding, dis, n, ecm, r, size, w);
        if (f == 2 || (f == 1 && !(no >> p->coding & 1u))) return 1;
        /* who has T.43 or T.44 has JPEG, and who has neither may have it */
        if (p->coding != T30_JPEG && (c->codings & ~no) >> T30_JPEG & 1u
            && fit_colour(p, T30_JPEG, dis, n, ecm, r, size, w)) return 1;
    } else if (r == R_100) return 0;
    *w = *p;
    if (r == R_100) r = R_200I;                         /* black and white starts there */

    if (t30_bit(dis, n, 16)) cod |= 1u << T4_MR;
    if (ecm && t30_bit(dis, n, 31)) cod |= 1u << T4_MMR;
    if (ecm && t30_bit(dis, n, 78)) cod |= 1u << T30_JBIG;
    w->kind = p->coding == T30_JBIG && t30_bit(dis, n, 79) ? kind_of(p) : 0;

    while (res_tab[r].bit && !t30_bit(dis, n, res_tab[r].bit))
        r = res_tab[r].bit == 43 ? R_300 : res_tab[r].bit == 42 || res_tab[r].bit == 41 ? R_FINE : R_STD;
    if (size > dis_size(dis, n)) size = dis_size(dis, n);
    w->xres = res_tab[r].x;
    w->yres = res_tab[r].y;
    w->width = width_tab[res_tab[r].size][size];

    /* the page's own coding: always as it is; with another size, resolution
     * or L0 only as long as it is not among `no`, then a lesser one */
    if (cod >> p->coding & 1u && (t30_same(p, w) || !(no >> p->coding & 1u))) return 1;
    if (no >> p->coding & 1u) cod &= (1u << p->coding) - 1u;
    cod &= c->codings & ~no;
    if (!cod) return 0;
    w->coding = cod >> T30_JBIG & 1u ? T30_JBIG : cod >> T4_MMR & 1u ? T4_MMR : cod >> T4_MR & 1u ? T4_MR : T4_MH;
    w->kind = 0;
    return 1;
}

/* The shortest row the receiver can take, bits 21 to 23 of its DIS (notes 4
 * and 15). As a number, bit 21 lowest, and the same in a DCS */
static const uint8_t scan_ms[8] = { 20, 5, 10, 20, 40, 40, 10, 0 };
static int scan_code(const uint8_t *fif) { return fif[2] >> 4 & 7; }

static int dis_scan(const uint8_t *dis, int n, int yres)
{
    int v = scan_code(dis), t = scan_ms[v];
    if (yres > 3850 && (v == 3 || v == 5 || v == 6)) t /= 2;
    if (yres > 11811 && t >= 10 && t30_bit(dis, n, 46)) t /= 2;
    return t;
}

int t30_dcs_scan(const uint8_t *fif, int n) { return n < 3 ? 0 : scan_ms[scan_code(fif)]; }

int t30_put_dcs(uint8_t *fif, const t30_page *p, int mode, int ecm, int is64, const uint8_t *dis, int n)
{
    int r = res_of(p), size = r < 0 ? 0 : size_of(p, r), t;
    memset(fif, 0, T30_FIF_MAX);
    put(fif, 10);
    fif[1] |= (uint8_t)(mode_tab[mode].code << 2);
    if (r > 0) put(fif, res_tab[r].bit);
    if (p->coding == T4_MR) put(fif, 16);
    if (size == 1) put(fif, 17);
    if (size == 2) put(fif, 18);
    /* the page's length, or what the receiver has nearest to it */
    if (p->length_mm != 297) {
        if (t30_bit(dis, n, 19)) put(fif, 19);
        else if (t30_bit(dis, n, 20)) put(fif, 20);
    }
    t = ecm ? 0 : dis_scan(dis, n, p->yres);            /* note 8 */
    fif[2] |= (uint8_t)((t == 0 ? 7 : t <= 5 ? 1 : t <= 10 ? 2 : t <= 20 ? 0 : 4) << 4);
    if (ecm) {
        put(fif, 27);
        if (is64) put(fif, 28);
        if (p->coding == T4_MMR) put(fif, 31);
        if (p->coding == T30_JBIG) put(fif, kind_of(p) ? 79 : 78);
    }
    if (p->coding >= T30_JPEG) {
        unsigned i, k = kind_of(p);
        if (p->coding == T30_T43) {
            put(fif, 36);                               /* note 34: and not 68 */
            if (k & T30_K_PLANES) put(fif, 37);
        } else put(fif, 68);
        if (p->coding == T30_T44) {
            put(fif, 92);
            for (i = 0; i < NMIX; i++) if (k & mix_tab[i].kind) put(fif, mix_tab[i].bit);
            if (k & T30_K_JBIG) put(fif, k & T30_K_L0 ? 79 : 78);
        }
        for (i = 0; i < NKIND; i++) if (k & kind_tab[i].kind) put(fif, kind_tab[i].bit);
        if (p->coding == T30_JPEG && (p->kind & T30_K_TABLES) && !(k & T30_K_12BIT)) put(fif, 70);       /* for 8 bits only */
        if (r > 0 && (res_tab[r].bit == 42 || res_tab[r].bit == 43)) put(fif, 97);
    }
    if (r > 0 && res_tab[r].inch) put(fif, 44);         /* note 13 */
    return extend(fif);
}

int t30_get_dcs(const uint8_t *fif, int n, const t30_cfg *c, t30_page *p, int *mode, int *ecm, int *is64)
{
    /* what our DIS never offers: files, characters, T.45, sYCC */
    static const uint8_t other[] = { 53, 54, 55, 57, 60, 62, 65, 116, 127 };
    unsigned i;
    int r, size, jbig = t30_bit(fif, n, 78) || t30_bit(fif, n, 79), mrc = mrc_mode(fif, n);
    int t43 = t30_bit(fif, n, 36), jpeg = t30_bit(fif, n, 68), colour = t43 || jpeg || mrc;
    for (i = 0; i < sizeof other; i++) if (t30_bit(fif, n, other[i])) return 0;
    if (mrc > 1 || (mrc && t30_bit(fif, n, 119))) return 0;     /* note 83 */

    *mode = t30_get_rate(fif);
    if (*mode != FP_NONE && !(c->modes >> *mode & 1u)) *mode = FP_NONE;
    *ecm = t30_bit(fif, n, 27);
    *is64 = *ecm && t30_bit(fif, n, 28);
    if (*ecm && !c->ecm) return 0;

    p->coding = t30_bit(fif, n, 31) ? T4_MMR : t30_bit(fif, n, 16) ? T4_MR : T4_MH;
    p->kind = 0;
    if (colour || jbig) {
        /* notes 17, 34: ECM; and one coding, not two, but for T.44 */
        if (!*ecm || (!mrc && ((t43 && jpeg) || (colour && jbig) || t30_bit(fif, n, 31)))) return 0;
        p->coding = mrc ? T30_T44 : t43 ? T30_T43 : jpeg ? T30_JPEG : T30_JBIG;
        if (colour && !takes(c, p->coding)) return 0;
    }
    if (!(c->codings >> p->coding & 1u) || (p->coding == T4_MMR && !*ecm)) return 0;

    r = t30_bit(fif, n, 43) ? (t30_bit(fif, n, 44) ? R_400I : R_400) : t30_bit(fif, n, 42) ? R_300 :
        t30_bit(fif, n, 41) ? R_SFINE : t30_bit(fif, n, 15) ? (t30_bit(fif, n, 44) ? R_200I : R_FINE) : R_STD;
    if (colour) {
        /* note 48; 600 dots an inch and more, which we never offer */
        if (t30_bit(fif, n, 105) || t30_bit(fif, n, 106)) return 0;
        if (r == R_STD && t30_bit(fif, n, 98)) r = R_100;
        if (!is_square(r)) return 0;                    /* note 34 */
    }
    if (r != R_STD && !(c->resolutions & res_tab[r].cap)) return 0;
    p->xres = res_tab[r].x;
    p->yres = res_tab[r].y;

    if (colour || jbig) {
        /* only what we offered: for the parts of a T.44 page that is in the
         * other bits of our DIS */
        unsigned can = c->kinds & ~(T30_K_T43 | K_MASKS | T30_K_LOW100);
        p->kind = bit_kinds(fif, n) | (jbig ? T30_K_JBIG : 0);
        p->kind = kind_of(p);
        if (takes(c, T30_T43)) can |= T30_K_T43;
        if (c->codings >> T4_MR & 1u) can |= T30_K_MR;
        if (c->codings >> T4_MMR & 1u) can |= T30_K_MMR;
        if (c->codings >> T30_JBIG & 1u) can |= T30_K_JBIG;
        if (c->resolutions & T30_RES_100) can |= T30_K_LOW100;
        if (p->kind & ~(can | T30_K_LOW200)) return 0;
        if (p->coding == T30_JPEG && t30_bit(fif, n, 70) && !(p->kind & T30_K_12BIT)) p->kind |= T30_K_TABLES;
    }

    /* unlike in a DIS, (1,1) says nothing */
    if (t30_bit(fif, n, 17) && t30_bit(fif, n, 18)) return 0;
    size = dis_size(fif, n);
    if (width_tab[0][size] > (c->max_width > 1728 ? c->max_width : 1728)) return 0;
    p->width = width_tab[res_tab[r].size][size];
    p->length_mm = t30_bit(fif, n, 20) ? 0 : t30_bit(fif, n, 19) ? 364 : 297;
    return 1;
}

void t30_get_caps(t30_caps *c, const uint8_t *fif, int n, int dcs)
{
    int mode = t30_get_rate(fif), jbig = t30_bit(fif, n, 78) || t30_bit(fif, n, 79), i, r = R_STD;
    unsigned res = T30_RES_STD, cod = 1u << T4_MH;
    memset(c, 0, sizeof *c);
    c->modes = !dcs ? t30_dis_modes(fif) : mode == FP_NONE ? 0 : 1u << mode;
    c->ecm = t30_bit(fif, n, 27);
    if (c->ecm) c->frame = t30_bit(fif, n, dcs ? 28 : 7) ? 64 : 256;
    if (t30_bit(fif, n, 16)) cod |= 1u << T4_MR;
    if (c->ecm) {
        if (t30_bit(fif, n, 31)) cod |= 1u << T4_MMR;
        if (jbig) cod |= 1u << T30_JBIG;
        if (t30_bit(fif, n, 68)) cod |= 1u << T30_JPEG;
        if (t30_bit(fif, n, 36)) cod |= 1u << T30_T43;
        if (mrc_mode(fif, n)) cod |= 1u << T30_T44;
    }
    for (i = R_FINE; i < R_N; i++)
        if (t30_bit(fif, n, res_tab[i].bit)) {
            res |= res_tab[i].cap;
            if (r != R_400 && !res_tab[i].inch && i != R_100) r = i;
        }
    if (dcs) {
        /* the highest one named: a T.44 page names those of its layers too */
        for (i = T30_T44; !(cod >> i & 1u); i--) { }
        cod = 1u << i;
        if (r == R_STD && (res & T30_RES_100)) r = R_100;
        res = res_tab[r].cap;
    }
    c->codings = cod;
    c->resolutions = res;
    c->width = width_tab[dcs ? res_tab[r].size : 0][dis_size(fif, n)];
    c->length_mm = t30_bit(fif, n, 20) ? 0 : t30_bit(fif, n, 19) ? 364 : 297;
    c->scan_ms = scan_ms[scan_code(fif)];
}
