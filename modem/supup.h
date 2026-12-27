/* Renegotiating back up after an up-step that did not hold: the part of the
 * rule that V.34 (sup34.c) and V.90's V.34 upstream (sup90d.c) share. On a
 * line whose noise comes and goes, 5 s of good error are only its better
 * half: after the first such up-step the line has to be good for the higher
 * rate through the whole wait before the next one, and the wait grows. */
#ifndef V90D_MODEM_SUPUP_H
#define V90D_MODEM_SUPUP_H
#include <stdint.h>
/* seconds: the wait after one of s seconds. 20, 40, 80, 160, 240 */
#define SUP_NEXT_GRACE(s) ((uint8_t)((s) < 10 ? 20 : (s) < 120 ? 2 * (s) : 240))
#define SUP_UP_WINS  40         /* windows of 1024 samples: 5 s */
#define SUP_UP_HELD  600        /* units of 8192 samples: ten minutes. An up-step that a drop follows
                                   sooner has not held */
static inline int sup_up_slow(uint8_t grace) { return grace >= SUP_NEXT_GRACE(0); }

/* Once a window, now the sample's number: has there been room for a higher
 * rate long enough? *since is the window it began in, 0 none. 5 s without a
 * break; after an up-step that did not hold, the whole grace, where a window
 * without room takes four off: the error a slip leaves passes, noise that
 * comes and goes does not */
static inline int sup_up_room(int16_t *since, uint8_t grace, uint32_t now, int room)
{
    int slow = sup_up_slow(grace), need = slow ? grace * 125 / 16 : SUP_UP_WINS;
    int w = (int)((now >> 10) & 0x7FFF), had = *since ? (w - *since) & 0x7FFF : 0;
    if (had > 0x4000) had = 0;                  /* begun in this window */
    if (!room) {
        had -= 5;                               /* this one, and four */
        *since = (int16_t)(!slow || had <= 0 ? 0 : ((w - had) & 0x7FFF) | 1);
        return 0;
    }
    if (*since == 0) *since = (int16_t)(w | 1);
    return had >= need;
}
#endif
