/* tools/trace.c: the modem's side of a replayed call (live/replay in v90d,
 * tools/v90m_replay.c here). Built with -DP34D_TRACE. Not installed. */
#ifndef V90M_TOOLS_TRACE_H
#define V90M_TOOLS_TRACE_H
#include "../modem/answer.h"

extern int tr_on;               /* print and trace: 1 in the pass that reports */
extern long tr_t;               /* samples seen by the V.90 / V.92 engines' hooks */
extern int16_t rec_tx;          /* the recorded transmit sample (linear) ... */
extern int rec_tx_on;           /* ... used as the V.34 canceller's reference while this is set */
extern int16_t rec_tx_prev;     /* the recorded transmit sample before rec_tx ... */
extern int rec_tx_vfc;          /* ... used as V.FC's canceller reference while this is set */
extern int rec_tx92;            /* set by the V.92 engine reaching data mode: likewise for it (and in its Phase 4) */
extern int trace_no_offset;     /* the echo canceller does not learn the codec's offset */
extern int trace_suvd_early;    /* V.92: a start-up's SUVd does not wait for the caller's SUVu */
extern int trace_su_old;        /* V.92: Su's inverse heard as up to 0.10.3 (v92_p6_tick) */
extern int trace_long_z2;       /* the prefilter for a linear codec as long as for a G.711 one */
extern int trace_jd_noise;      /* V.92's upstream designed on the noise left in Jd, not at the end of TRN1d */
extern int trace_no_jd_learn;   /* V.92's echo canceller stops learning at the end of TRN1d */
extern const char *trace_bits_path;

void trace_reset(void);
void trace_a(answer_t *a, long src);    /* phase, V.8, Phase 2 */
void trace_b(answer_t *a, long src);    /* V.34, V.92, Phases 3 and 4 */
#endif
