/* Fax pumps: one direction at a time, 8000 samples a second, 16-bit linear.
 * V.21 channel 2 (T.30's control, 300 bit/s), V.27ter, V.29, V.17. Fixed
 * point, no allocation, no global state. A transmitter sends its training,
 * then bits, then its turn-off sequence; a receiver waits for its
 * modulation's training, trains, and hands on bits until the signal goes. */
#ifndef V90M_FAX_FPUMP_H
#define V90M_FAX_FPUMP_H
#include <stdint.h>

typedef enum {
    FP_NONE = 0,
    FP_V21,                                     /* 300, mark 1650, space 1850 */
    FP_V27_2400, FP_V27_4800,                   /* 1200 and 1600 baud, 1800 Hz */
    FP_V29_7200, FP_V29_9600,                   /* 2400 baud, 1700 Hz */
    FP_V17_7200, FP_V17_9600, FP_V17_12000, FP_V17_14400,   /* 2400 baud, 1800 Hz, trellis */
    FP_NMODES
} fp_mode;

/* bit/s; 0 for FP_NONE and out of range */
int fp_bitrate(fp_mode mode);
/* ms from the first sample to the first data bit (training; FP_V21: 0) */
int fp_train_ms(fp_mode mode, int short_train);

/* the next bit to send, 0 or 1; -1: no more, turn off */
typedef int  (*fp_getbit_fn)(void *user);
typedef void (*fp_putbit_fn)(void *user, int bit);

/* ---- transmitter ---- */
typedef struct fp_tx fp_tx_t;
/* level: RMS of the line signal, 16-bit units. short_train: V.17's resync,
 * V.27ter's short sequence; no meaning for the others. tep != 0: V.17 and
 * V.29 with talker echo protection before it; V.27ter its segments 1, 2 */
void    fp_tx_init(fp_tx_t *t, fp_mode mode, int short_train, int tep, int level, fp_getbit_fn get, void *user);
int16_t fp_tx_tick(fp_tx_t *t);
/* the turn-off sequence is over: only silence comes now */
int     fp_tx_done(const fp_tx_t *t);

/* ---- receiver ---- */
typedef enum {
    FP_RX_WAIT,         /* no signal of ours */
    FP_RX_TRAIN,        /* our training heard */
    FP_RX_DATA,         /* bits are being handed on */
    FP_RX_LOST,         /* the signal ended after data */
    FP_RX_FAILED        /* training failed: fp_rx_init again */
} fp_rxstate;
typedef struct fp_rx fp_rx_t;
/* A V.17 short train needs the equaliser, gain and carrier of the last good
 * long one: `keep` != 0 keeps them from what *r holds (same modulation) */
void fp_rx_init(fp_rx_t *r, fp_mode mode, int short_train, int keep, fp_putbit_fn put, void *user);
fp_rxstate fp_rx_tick(fp_rx_t *r, int16_t x);
/* signal to error, 0.1 dB, -1 none; the received level, RMS */
int  fp_rx_snr_db10(const fp_rx_t *r);
int  fp_rx_level(const fp_rx_t *r);

#include "fpump_priv.h"         /* the structs, for who allocates them */
#endif
