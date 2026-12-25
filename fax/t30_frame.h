/* T.30's frames and their bits: pure functions, for t30.c and its test.
 *
 * T.30 prints an octet as it goes on the line, its first bit leftmost
 * (5.3). Here an octet's first bit on the line is bit 0, as for all of this
 * library's HDLC; the F_ names below are the printed values without the
 * first bit, X, so that they read as in the standard. */
#ifndef V90M_FAX_T30_FRAME_H
#define V90M_FAX_T30_FRAME_H
#include "t30.h"
#include "../v42/v42_hdlc.h"

/* 5.3.6.1, A.4: facsimile control fields, X (0x80) left out */
enum {
    F_DIS = 0x01, F_CSI = 0x02, F_NSF = 0x04,
    F_DCS = 0x41, F_TSI = 0x42, F_CTC = 0x48,
    F_CFR = 0x21, F_FTT = 0x22, F_CTR = 0x23,
    F_EOM = 0x71, F_MPS = 0x72, F_EOP = 0x74, F_EOS = 0x78,
    F_PEOM = 0x79, F_PMPS = 0x7A, F_PEOP = 0x7C,        /* PRI-Q */
    F_PPS = 0x7D, F_EOR = 0x73, F_RR = 0x76,
    F_MCF = 0x31, F_RTN = 0x32, F_RTP = 0x33, F_PIN = 0x34, F_PIP = 0x35,
    F_RNR = 0x37, F_ERR = 0x38, F_PPR = 0x3D,
    F_DCN = 0x5F, F_CRP = 0x58
};
/* on the line's order: the control field C0, FCD and RCP of T.4 A.3.5 */
#define W_CTL 0x03
#define W_FCD 0x06
#define W_RCP 0x86

#define T30_MODES ((1u << FP_V27_2400) | (1u << FP_V27_4800) | (1u << FP_V29_7200) | (1u << FP_V29_9600) | \
                   (1u << FP_V17_7200) | (1u << FP_V17_9600) | (1u << FP_V17_12000) | (1u << FP_V17_14400))

uint8_t t30_rev8(uint8_t x);
int  t30_rate(int mode);                /* bit/s of a page's mode, 0 for others */

/* one more frame, FCS and all, in a list of (length, octets) that holds n;
 * returns the new n, or n when there is no room. fcf with X */
int  t30_put_frame(uint8_t *list, int n, int room, int last, int fcf, const uint8_t *fif, int len);

/* an HDLC receiver: the length of a frame (FCS good and taken off), or what
 * else happened. Frames of more than max octets, FCS included, are bad */
enum { T30_HRX_NONE = 0, T30_HRX_FLAG = -1, T30_HRX_BAD = -2, T30_HRX_ABORT = -3 };
int  t30_hrx_bit(struct t30_hrx *h, uint8_t *buf, int max, int bit);

/* Table 2: bit b (1...) of a field, 0 beyond its end or its extend bits */
int  t30_bit(const uint8_t *fif, int n, int b);
int  t30_put_id(uint8_t *fif, const char *id);          /* 5.3.6.2.4: 20 octets */
void t30_get_id(char id[21], const uint8_t *fif, int n);
int  t30_q(uint8_t fcf2);       /* A.4.3: 0 for NULL, F_MPS, F_EOM, F_EOP; -1 */

int  t30_put_dis(uint8_t *fif, const t30_cfg *c);
unsigned t30_dis_modes(const uint8_t *fif);             /* bits 11 to 14, 1u << fp_mode */
int  t30_get_rate(const uint8_t *fif);                  /* DCS and CTC, bits 11 to 14: a mode, FP_NONE */
/* the next slower mode of those in modes, the fastest for FP_NONE, FP_NONE:
 * there is none */
int  t30_slower(unsigned modes, int mode);

/* The page as the far end's DIS allows it, as near to p as can be: p itself
 * if it can go as it is. A page that has to change in any way gets no coding
 * among `no`, 1u << t4_coding: with its own among them, a lesser one */
int  t30_fit(const t30_cfg *c, const t30_page *p, const uint8_t *dis, int n, int ecm, unsigned no, t30_page *w);
int  t30_same(const t30_page *a, const t30_page *b);
int  t30_put_dcs(uint8_t *fif, const t30_page *p, int mode, int ecm, int is64, const uint8_t *dis, int n);
/* 0: it asks for what c does not have. mode is FP_NONE when it is not ours */
int  t30_get_dcs(const uint8_t *fif, int n, const t30_cfg *c, t30_page *p, int *mode, int *ecm, int *is64);
int  t30_dcs_scan(const uint8_t *fif, int n);           /* bits 21 to 23, ms */

/* What a DIS, DTC (dcs 0) or DCS says, for a display, whether we have it or
 * not; for a DCS one mode, one coding, one resolution. n is 3 or more */
typedef struct {
    unsigned modes;             /* 1u << fp_mode; 0: the rate is none we know */
    int      ecm, frame;        /* octets of an ECM frame: asked for in a DIS; 0 without */
    unsigned codings;           /* 1u << t4_coding, T30_JBIG and on */
    unsigned resolutions;       /* T30_RES_* */
    int      width;             /* pixels; in a DIS the widest, at 204 dots an inch */
    int      length_mm;         /* as in t30_page */
    int      scan_ms;           /* for rows of standard resolution in a DIS */
} t30_caps;
void t30_get_caps(t30_caps *c, const uint8_t *fif, int n, int dcs);
#endif
