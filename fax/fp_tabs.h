/* The fax pumps' filter tables (fp_tabs.c, written by tools/gen_fax.py). */
#ifndef V90M_FAX_FP_TABS_H
#define V90M_FAX_FP_TABS_H
#include <stdint.h>

#define FP_RXN 33               /* receive filter: taps */
#define FP_RXQ 48               /* ... and delays a sample */
extern const int16_t fp_txp2400[10][12], fp_txp1600[5][8], fp_txp1200[20][8];
extern const int16_t fp_rxb2400[25][FP_RXN], fp_rxb1600[25][FP_RXN], fp_rxb1200[25][FP_RXN];
extern const int32_t fp_tx_rms_q4[3];
#endif
