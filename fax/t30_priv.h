/* struct t30: for who allocates one, nobody else looks inside. */
#ifndef V90M_FAX_T30_PRIV_H
#define V90M_FAX_T30_PRIV_H
#include "t30.h"

#define T30_BLOCK   65536       /* A.3.3: 256 frames of 256 octets */
#define T30_V21_MAX 130         /* 5.4.2: no frame is longer than 3 s + 15 % at 300 bit/s */
#define T30_FCD_MAX 262         /* address, control, FCF, number, 256 octets, FCS */
#define T30_FIF_MAX 16          /* Table 2 ends at bit 127 */

/* HDLC receiver (5.3); the octets go to a buffer of its owner */
struct t30_hrx {
    uint8_t  cur, nbits, ones, in;
    uint8_t  flags;             /* flags in a row, up to 200 */
    uint16_t len;               /* octets, the limit + 1 when too many */
};

struct t30 {
    t30_cfg  cfg;
    t30_pump pump;

    /* time, 8000 a second */
    uint32_t now, at;           /* `at`: the state's timer */
    uint32_t base_at, max_at;   /* listening: `at` without a signal; the latest `at` */
    uint32_t phase_end;         /* T0 or T1 */
    uint32_t t5_end;
    uint32_t progress;          /* the last page or block confirmed */
    uint32_t cmd_t;             /* receiving: the last post-message command */
    uint32_t page_t;            /* receiving without ECM: the end of the last page signal */

    uint8_t  st, wait, job, why;    /* t30.c's ST_, W_, J_, and the end after DCN */
    uint8_t  end;
    uint8_t  ev;                /* EV_: what the pump told, for the next tick */
    uint8_t  stop;
    uint8_t  sig;               /* V.21 flags are being heard */
    uint8_t  heard;             /* they were, ever */
    uint8_t  bad;               /* a frame with a wrong FCS since listening began */
    uint8_t  crps;
    uint8_t  pst;               /* the page receiver's fp_rxstate */

    /* what was agreed */
    uint8_t  mode, ecm, is64, have_dis, have_dcs;
    uint8_t  fdis[T30_FIF_MAX], fdis_n;     /* the far end's DIS */
    uint8_t  dcs[T30_FIF_MAX], dcs_n;       /* the DCS in force */
    t30_page page;
    char     far_id[21];
    int      pages;

    /* V.21 frames: received; to send (each: its length, its octets with FCS) */
    struct t30_hrx vrx;
    uint8_t  vbuf[T30_V21_MAX], vlen;
    uint8_t  tbuf[128], tbuf_n, tbuf_p;

    /* Annex F */
    uint8_t  sg;                /* SG_: V.21, V.8 and training, V.34 */
    uint8_t  ccup;              /* the control channel runs */
    uint8_t  v8n, v8_done;      /* times V.8 was tried; it is known that the far end has no V.34 */
    uint8_t  idle;              /* where in a flag, between frames */
    uint8_t  losses;            /* retrains since something was confirmed */
    uint8_t  vev;               /* 1u << T30_EV_, for the next tick */
    uint16_t rate34;            /* the primary channel's, bit/s */
    uint16_t mute;              /* control channel bits without sense */
    uint16_t pgood, pbad;       /* a block's frames by their FCS */

    /* the bits being sent: HDLC */
    uint8_t  tcur, tnbits, tones, traw, tend;
    uint8_t  tafter;            /* flags after this frame */
    uint16_t tflags;            /* flags owed */
    uint16_t tpos, tlen, thn;   /* the frame: head (in th), data (at td), FCS */
    uint8_t  th[4], tfcs[2];
    const uint8_t *td;
    uint32_t tzeros;            /* TCF */

    /* sending */
    uint8_t  cmd, q;            /* the command waited on, the post-message command of the page */
    uint8_t  tries, rr, rr_tries, odd;
    uint8_t  page_tries, low_tries;
    uint8_t  no;                /* 1u << t4_coding: what the program could not make of its pages */
    uint8_t  retx, longnext, rcp, ppr, ctcs;
    uint8_t  eof, over;         /* read() said 0; no more in the page than the block holds */
    int16_t  carry;             /* an octet read ahead, -1 none */
    int16_t  tfn;               /* the next frame to send */
    int16_t  ctc_left;          /* frames missing at the last CTC */
    /* a page without ECM, bit by bit: fill for the minimum scan time */
    uint8_t  rbuf[64], rlen, rpos, rbit;
    uint8_t  rtc;               /* EOLs of our own still to send */
    uint8_t  rtc_pos, rowones, eols, tag;
    uint16_t zeros, minbits;
    uint32_t rowbits, fill;

    /* receiving */
    uint8_t  resp, next, lastq, lastq_ok, eom, done, rejected, t2s;
    uint8_t  carrier;           /* CAR_: what of a page was heard since the last response */
    uint8_t  open, broken, ended_ok, rcp_seen, hole;
    uint8_t  owed;              /* OWED_: the last page was not taken; what of it */
    uint8_t  told;              /* the last page is over, and page_end said good and was not stopped */
    uint8_t  missing;           /* a page is, or may be, for the rest of the call */
    /* cfg.hold: HELD_: what waits for t30_answer; the first CFR may go; the
     * verdict on a page that was given + 1, and when; the page's command and
     * our own answer to it. Sending: hq is t30.c's NEXT_ */
    uint8_t  held, cfr_free, let, hq, hresp;
    uint32_t let_t;
    int16_t  ppc, opc;          /* PPS's page counter: of the page under way, of the last one begun; -1 none */
    int16_t  bc0;               /* the number that the call's first page began its blocks with, -1 none */
    uint32_t zrun, zmax;        /* TCF */
    uint8_t  oct, noct;
    uint8_t  fbuf[T30_FCD_MAX];
    struct t30_hrx prx;

    /* ECM, one way at a time: the block; receiving, the frames there;
     * sending, those asked for again */
    uint8_t  pc, bc, cpc, cbc, conf;    /* counters; those of the last confirmed block */
    uint8_t  any;
    uint32_t frames, bad_frames;        /* received in the call, by their FCS */
    int16_t  nframes;           /* in the block, 0 not known */
    int16_t  short_fn;          /* the frame that is not full, -1 none */
    uint16_t short_len;
    uint8_t  map[32];
    /* the rows are counted without ECM only */
    union { uint8_t block[T30_BLOCK]; t4_dec_t dec; } u;
};
#endif
