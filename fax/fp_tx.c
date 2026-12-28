/* The fax transmitters. V.21 is the modem's own modulator. The page
 * modulations: symbols, a root raised cosine at baseband from a polyphase
 * table, then the carrier. */
#include <stddef.h>
#include "fpump.h"
#include "fp_tabs.h"
#include "../modem/sintab.h"

/* V.17 5.3, V.27 ter Table 3: 185 to 200 ms of carrier, 20 to 25 ms of
 * nothing. V.29 has its own 20 ms of nothing, its segment 1 */
#define TEP_N   (190 * 8)
#define QUIET_N (21 * 8)
#define V29_S1  160                             /* 48 symbols */
/* the turn-off's scrambled ones: V.17 Table 7, 32 symbols; V.27 ter Table 5,
 * 5 to 10 ms, here 7.5; V.29 names none */
static int tail_syms(const fp_mod *m)
{
    return m->fam == FP_FAM_V17 ? 32 : m->fam == FP_FAM_V29 ? 0 : m->bits == 3 ? 12 : 9;
}

void fp_tx_init(fp_tx_t *t, fp_mode mode, int short_train, int tep, int level, fp_getbit_fn get, void *user)
{
    const fp_shape *s;
    int i;
    if (level < 0) level = 0; else if (level > 23170) level = 23170;
    t->mode = mode; t->get = get; t->user = user;
    t->done = 0; t->off = 0;
    t->tone = (int32_t)(((int64_t)level * 46341) >> 15);        /* a sine's peak, sqrt 2 */
    if (t->tone > 32767) t->tone = 32767;
    v21mod_init(&t->fsk, V21H_MARK, V21H_SPACE, 8000, 300, (int16_t)t->tone);
    t->bit = -1;
    t->m = fp_mod_of(mode);
    t->brief = short_train != 0;
    t->tep = t->quiet = t->sym = t->nsym = t->tail = t->flush = t->acc = 0;
    for (i = 0; i < FP_TXL; i++) t->br[i] = t->bi[i] = 0;
    t->cph = t->dph = 0; t->gain = 0;
    t->c.reg = 0; t->c.run = 0; t->c.ph = 0; t->c.start = 0; t->c.enc.y = 0; t->c.enc.st = 0;
    if (!t->m) {
        if (mode != FP_V21) t->done = 1;
        return;
    }
    s = &fp_shapes[t->m->shape];
    t->dph = fp_carrier(t->m);
    if (tep) t->tep = TEP_N;
    if (t->m->fam == FP_FAM_V29) t->quiet = V29_S1; else if (tep) t->quiet = QUIET_N;
    t->nsym = fp_train_syms(t->m, t->brief);
    t->tail = tail_syms(t->m); t->flush = s->len;
    t->acc = s->sym;
    /* level over the RMS at gain 1 (Q4, root of the mean power Q12): Q15 */
    t->gain = (int32_t)(((int64_t)level << 31) / ((int64_t)fp_tx_rms_q4[t->m->shape] * t->m->pw_q12));
}

int fp_tx_done(const fp_tx_t *t) { return t->done; }

static int next_bit(fp_tx_t *t)
{
    int b = t->off ? -1 : t->get(t->user);
    if (b < 0) t->off = 1;
    return b;
}

static void next_symbol(fp_tx_t *t)
{
    int x = 0, y = 0, i, q, b;
    for (i = FP_TXL - 1; i > 0; i--) { t->br[i] = t->br[i - 1]; t->bi[i] = t->bi[i - 1]; }
    if (t->sym < t->nsym) fp_train_point(t->m, &t->c, t->brief, t->sym++, &x, &y);
    else {
        /* no more bits: ones in their place, the turn-off's in whole symbols */
        int more = 0;
        for (q = 0, i = 0; i < t->m->bits; i++) {
            b = next_bit(t);
            if (b >= 0) more = 1;
            q = q << 1 | (b < 0 ? 1 : b & 1);
        }
        if (more || t->tail > 0) {
            int s = 0;
            if (!more) t->tail--;
            for (i = t->m->bits - 1; i >= 0; i--) s = s << 1 | fp_scramble(t->m, &t->c, q >> i & 1);
            fp_encode(t->m, &t->c, s, &x, &y);
        } else if (--t->flush < 0) t->done = 1;         /* the last pulse is out */
    }
    t->br[0] = (int16_t)x; t->bi[0] = (int16_t)y;
}

int16_t fp_tx_tick(fp_tx_t *t)
{
    const fp_shape *s;
    const int16_t *h;
    int32_t re = 0, im = 0, v;
    int64_t o;
    int j, bit_done;
    if (t->done) return 0;
    if (t->mode == FP_V21) {
        int16_t out;
        if (t->bit < 0 && (t->bit = next_bit(t)) < 0) { t->done = 1; return 0; }
        out = v21mod_tick(&t->fsk, t->bit & 1, &bit_done);
        if (bit_done) t->bit = -1;
        return out;
    }
    t->cph += t->dph;
    if (t->tep > 0) { t->tep--; return (int16_t)((t->tone * tab_cos(t->cph)) >> 15); }
    if (t->quiet > 0) { t->quiet--; return 0; }
    s = &fp_shapes[t->m->shape];
    if (t->acc >= s->sym) {
        t->acc -= s->sym;
        next_symbol(t);
        if (t->done) return 0;
    }
    h = s->tx + t->acc * s->len;
    for (j = 0; j < s->len; j++) { re += t->br[j] * h[j]; im += t->bi[j] * h[j]; }
    t->acc += s->up;
    /* (|symbol| < 4900, the sums under 2^29) */
    re >>= 12; im >>= 12;
    v = (int32_t)(((int64_t)re * tab_cos(t->cph) - (int64_t)im * tab_sin(t->cph)) >> 15);
    o = ((int64_t)v * t->gain + (1 << 17)) >> 18;
    return (int16_t)(o > 32767 ? 32767 : o < -32768 ? -32768 : o);
}
