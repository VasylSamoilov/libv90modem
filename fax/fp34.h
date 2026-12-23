/* The V.34 fax pump (Super G3): V.8 for fax, then V.34 (02/98) clause 12,
 * half duplex. One object for both directions, 8000 samples a second, 16-bit
 * linear. Fixed point, no allocation, no global state.
 *
 *   V.8 -> probing -> equaliser training -> control channel (CC, both ways at
 *   once, 1200 or 2400 bit/s) <-> primary channel (PC, source to recipient,
 *   2400 to 33600 bit/s)
 *
 * The source sends the pages, the recipient takes them; either may have
 * called. The pump knows no HDLC: the session (t30.h) sends and finds the
 * flags and frames in both channels. */
#ifndef V90M_FAX_FP34_H
#define V90M_FAX_FP34_H
#include <stdint.h>

typedef enum {
    FP34_EV_NONE = 0,
    FP34_EV_V8_NONE,    /* the far end has no V.8, or no V.34 fax: go on with V.21 and
                           today's session. The pump is over (silence); at the answerer the
                           75 ms of silence before DIS have gone by */
    FP34_EV_CC_UP,      /* control channel: cc_get and cc_put run from now on. After each
                           start, resynchronisation and retrain; send two flags at least
                           before a frame (T.30 F.3.1.4). The rates are known */
    FP34_EV_PC_UP,      /* primary channel: pc_get (source) or pc_put (recipient) runs */
    FP34_EV_PC_DOWN,    /* it ended. CC_UP follows. A recipient that never heard the
                           primary channel's start gets CC_UP without PC_UP and PC_DOWN:
                           the block is lost whole */
    FP34_EV_RETRAIN,    /* the channel in use was interrupted, by either side; what was
                           under way in it is lost. CC_UP follows, or FAILED */
    FP34_EV_FAILED      /* no way on: hang up. The pump is over (silence) */
} fp34_event;

typedef struct {
    int  (*cc_get)(void *user);             /* next control channel bit to send, 0 or 1:
                                               there must always be one (flags) */
    void (*cc_put)(void *user, int bit);    /* control channel bit received */
    int  (*pc_get)(void *user);             /* source: next primary channel bit; -1: the
                                               block is over, turn off */
    void (*pc_put)(void *user, int bit);    /* recipient: primary channel bit received. After
                                               the last one of the block come ones, and then
                                               perhaps some false bits */
    void (*event)(void *user, fp34_event what);
} fp34_cb;
/* The callbacks run inside fp34_tick; the requests below may be made from
 * inside them, and take effect at the next sample. */

/* symbol rates, bits of sr_mask */
#define FP34_SR_2400 0x01
#define FP34_SR_2743 0x02
#define FP34_SR_2800 0x04
#define FP34_SR_3000 0x08
#define FP34_SR_3200 0x10
#define FP34_SR_3429 0x20

typedef struct {        /* all zero but level is the plain choice */
    int      level;     /* nominal transmit power: RMS of the line signal, 16-bit units */
    int      law;       /* codec between us and the line: 0 none, 1 mu-law, 2 A-law */
    unsigned modes;     /* 1u << fp_mode: what V.8 names beside V.34, V.17 and the rest */
    int      max_rate;  /* primary channel ceiling, bit/s; 0: 33600 */
    unsigned sr_mask;   /* symbol rates allowed; 0: all */
    int      cc_1200;   /* 1: the far end is asked for a 1200 bit/s control channel; both
                           ways run at the lower of the two asked for. 0: 2400 */
    int      cng;       /* caller: CNG until the answer tone (T.30) */
    int      ci;        /* caller: V.8's CI until the answer tone, instead of CNG */
    int      tone_ms;   /* caller: V8_NONE after this long without an answer tone; 0: never.
                           V.21 flags from the far end (DIS without a tone before it) are
                           V8_NONE at once, in time for the frame behind them */
} fp34_cfg;

typedef struct fp34 fp34_t;

/* calling: we dialled. source: we send the pages. The answerer sends ANSam
 * (instead of CED) from the first sample on, after 200 ms of silence. The
 * roles go into V.8's call function, so a caller that polls is calling = 1,
 * source = 0; when the far end's role does not fit ours: V8_NONE. cfg and
 * cb are copied. */
void    fp34_init(fp34_t *p, int calling, int source, const fp34_cfg *cfg, const fp34_cb *cb, void *user);
int16_t fp34_tick(fp34_t *p, int16_t x);

/* Requests: 0, or -1 when they mean nothing now. */
/* Source, control channel up: send the primary channel. The pump does all of
 * T.30 F.3.2.3: cc_get is not asked any more, ones go out (40 at least, and
 * until the recipient is silent), then the resynchronisation, then PC_UP.
 * The recipient's pump sees the ones, falls silent and waits by itself. */
int  fp34_primary(fp34_t *p);
/* Back to the control channel. Source: as pc_get's -1, for a block cut short.
 * Recipient: the RCPs are here, what follows is not data (F.3.4.2); not
 * needed, the pump also sees the signal end, but it saves false bits */
int  fp34_control(fp34_t *p);
/* A new ceiling for the primary channel, bit/s, either side. It goes out in
 * a new MPh when the control channel next starts, after a primary block;
 * the rate in use then is fp34_rate() at CC_UP */
int  fp34_rates(fp34_t *p, int max);
/* The control channel brings nothing sensible (F.3.1.5): retrain it. RETRAIN,
 * then CC_UP. The ceiling of fp34_rates() goes out with it at once */
int  fp34_retrain(fp34_t *p);
/* Silence from the next sample on, no more callbacks. Call it once DCN is sent
 * or heard: a control channel silent for 3 s is retrained (RETRAIN), and a far
 * end that has hung up then ends in FAILED about half a minute later */
void fp34_stop(fp34_t *p);

/* At V8_NONE: 1 when the far end did V.8 with us (a CM or JM came) but has no
 * V.34 fax or not the role that fits, so V.8 again brings nothing; 0 when no
 * menu came: no V.8 there, or the exchange was spoilt */
int  fp34_v8(const fp34_t *p);

/* 0 until known */
int  fp34_rate(const fp34_t *p);        /* primary channel, bit/s */
int  fp34_sym_rate(const fp34_t *p);    /* its symbol rate: 2400 .. 3429 */
int  fp34_cc_rate(const fp34_t *p);     /* control channel, bit/s */
int  fp34_snr_db10(const fp34_t *p);    /* recipient, primary channel: 0.1 dB; -1 none */
int  fp34_fit(const fp34_t *p);         /* recipient, at PC_DOWN: the bit/s that the error seen at the block's
                                           beginning is right for; 0 not known */
int  fp34_level(const fp34_t *p);       /* the received level, RMS */

/* CI for the answerer that waits for the reply to its DIS (T.30 6.1.4), beside
 * the V.21 receiver and without a pump: init, then every received sample. 1 at
 * the second of two CI sequences in a row that name a fax call function,
 * once for each burst of them (V.8 7.1 sends three or more, then a pause).
 * After it fp34_init as the answerer sends ANSam */
typedef struct fp34_ci fp34_ci_t;
void fp34_ci_init(fp34_ci_t *c);
int  fp34_ci_tick(fp34_ci_t *c, int16_t x);

#include "fp34_priv.h"          /* the struct, for who allocates it */
#endif
