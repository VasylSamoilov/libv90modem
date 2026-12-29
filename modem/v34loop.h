/* Retrains of V.34 that follow each other: from the third within 30 s on,
 * each one takes both directions one rate (2400 bit/s) under the rates it
 * began at; at the lowest rates the call ends. Each minute of data without a
 * break allows one rate more, which v34dx's up-steps take when the line
 * carries it. V.34 sets no limit on repeated retrains. One per modem, in
 * answer_t and orig_t, since a retrain after a V.90 Phase 2 starts the engine
 * anew. */
#ifndef V34LOOP_H
#define V34LOOP_H
#include <stdint.h>
#include "v34dx.h"

#define V34LOOP_MS    30000
#define V34LOOP_UP_MS 60000

typedef struct {
    uint32_t at[2];         /* callev_t.now at the last two retrains, the older first */
    uint32_t since;         /* data has moved without a break since here; kept with a ceiling set */
    uint8_t  n;             /* how many of at[] are set */
    uint8_t  tx, rx;        /* our ceilings, in 2400 bit/s; 0 none */
} v34loop_t;

/* a retrain begins at the clock now, from the rates in dx: 1 when the call
 * is to end, else 0 */
static inline int v34loop_retrain(v34loop_t *l, uint32_t now, const v34dx_t *dx)
{
    int third = l->n == 2 && now - l->at[0] <= 8u * V34LOOP_MS;
    int low = dx->cfg.sym_rate == 2400 ? 1 : 2, tx = dx->tx_rate / 2400, rx = dx->rx_rate / 2400;
    l->at[0] = l->at[1]; l->at[1] = now;
    if (l->n < 2) l->n++;
    if (!third || !tx || !rx) return 0;     /* (no rates: the training had not agreed any) */
    if (tx <= low && rx <= low) return 1;
    l->tx = (uint8_t)(tx > low ? tx - 1 : low);
    l->rx = (uint8_t)(rx > low ? rx - 1 : low);
    return 0;
}

/* each sample with a ceiling set, data: data moves now. 1 when the ceilings
 * have gone up */
static inline int v34loop_up(v34loop_t *l, uint32_t now, int data)
{
    if (!data) { l->since = now; return 0; }
    if (now - l->since < 8u * V34LOOP_UP_MS) return 0;
    l->since = now;
    l->tx = (uint8_t)(l->tx < 14 ? l->tx + 1 : 0);
    l->rx = (uint8_t)(l->rx < 14 ? l->rx + 1 : 0);
    return 1;
}

/* a ceiling in bit/s (0 none) with the one kept here */
static inline int v34loop_cap(int bps, uint8_t cap)
{
    return cap && (bps <= 0 || bps > cap * 2400) ? cap * 2400 : bps;
}
#endif
