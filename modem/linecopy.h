/* A piece of the received signal that came twice, and the bits read from it.
 *
 * A packet network can play a packet again: for a doubled one, or in the
 * place of a lost one. Where the copy falls on the modulation's own frames
 * (V.90's of 6 symbols: 30 ms), the receiver reads the same bits again, and a
 * frame of the host's that lies in them comes a second time with a good check
 * sequence.
 *
 * Two proofs, both needed. In the samples: the signal of a scrambled
 * modulation does not repeat by itself, so a run that equals the run D samples
 * before it, D whole milliseconds, is a copy. It is looked for by blocks of 8
 * samples: a table holds where a block of the same hash last was. In the bits: the last LC_BITS
 * equal those of D samples before; from there on they are old, up to the
 * first that differs. The shortest LAPM frame between two flags has 56 bits. */
#ifndef LINECOPY_H
#define LINECOPY_H
#include <stdint.h>
#include <string.h>
#include "compiler.h"

#define LC_HIST 1024    /* samples kept, a power of two */
#define LC_BHIST 4096   /* bits kept, a power of two: LC_DMAX at 64000 bit/s and LC_BITS */
#define LC_BLOCK 8      /* packets are whole milliseconds */
#define LC_TABLE 256    /* entries of the table, a power of two */
#define LC_DMIN 40      /* 5 ms */
#define LC_DMAX 480     /* 60 ms */
#define LC_BITS 40
#define LC_TAIL 160     /* a receiver's delay: a copy's bits come up to this many samples after it */

typedef struct {
    uint32_t n, bn;         /* samples of data mode and bits taken */
    uint32_t stop;          /* the bit count at which linecopy__bits is due: a word full, or with lag every bit */
    uint32_t until;         /* with lag: the sample the bits are compared up to */
    int      lag;           /* the copy's distance in bits, 0 none */
    int      run;           /* bits in a row equal to those lag bits before, LC_BITS at most */
    uint8_t  at[LC_TABLE];  /* by hash: the block, its number modulo LC_HIST / LC_BLOCK */
    uint8_t  h[LC_HIST];
    uint32_t now;           /* the last bits, the newest lowest */
    uint32_t b[LC_BHIST / 32];      /* whole words of them */
} linecopy_t;

/* bit number at, one of the last LC_BHIST - 32 */
static inline int linecopy__bit(const linecopy_t *c, uint32_t at)
{
    uint32_t back = c->bn - 1 - at;
    if (back < 32) return (int)(c->now >> back & 1);
    return (int)(c->b[at / 32 & (LC_BHIST / 32 - 1)] >> (31 - (at & 31)) & 1);
}

/* one received sample, as an octet (its codeword, or a linear sample's low
 * bits); 1 when a block is full: linecopy_search is due */
V90M_HOT static inline int linecopy_step(linecopy_t *c, uint8_t x)
{
    c->h[c->n & (LC_HIST - 1)] = x;
    return (++c->n & (LC_BLOCK - 1)) == 0;
}

/* bps: the receive rate in data mode, 0 for no search */
static inline void linecopy_search(linecopy_t *c, int bps)
{
    uint32_t end = c->n, a, b;      /* the samples taken; the block is the last LC_BLOCK of them */
    uint8_t *p = &c->h[(end - LC_BLOCK) & (LC_HIST - 1)], *e;
    int k, d, need, lag;
    if (c->lag && (int32_t)(end - c->until) > 0) c->lag = 0;
    if (bps <= 0) return;
    memcpy(&a, p, 4); memcpy(&b, p + 4, 4);
    e = &c->at[((a ^ (b << 13 | b >> 19)) * 0x9E3779B1u) >> 24];
    k = (int)((end / LC_BLOCK - 1) & (LC_HIST / LC_BLOCK - 1));
    d = ((k - *e) & (LC_HIST / LC_BLOCK - 1)) * LC_BLOCK;
    *e = (uint8_t)k;
    if (d < LC_DMIN || d > LC_DMAX) return;
    need = (LC_BITS * 8000 + bps - 1) / bps;
    if (need < LC_BLOCK) need = LC_BLOCK;
    if (need > LC_HIST - LC_DMAX || end < (uint32_t)(need + d)) return;
    for (k = 1; k <= need; k++) if (c->h[(end - (uint32_t)k) & (LC_HIST - 1)] != c->h[(end - (uint32_t)(k + d)) & (LC_HIST - 1)]) return;
    lag = (int)(((int32_t)d * bps + 4000) / 8000);
    c->until = end + LC_TAIL;
    if (lag == c->lag) return;
    c->lag = lag; c->run = 0; c->stop = c->bn;
    while (c->run < LC_BITS && linecopy__bit(c, c->bn - 1 - (uint32_t)c->run) == linecopy__bit(c, c->bn - 1 - (uint32_t)(c->run + lag))) c->run++;
}

static int linecopy__bits(linecopy_t *c, int bit)
{
    uint32_t at = c->bn - 1;
    if ((c->bn & 31) == 0) c->b[at / 32 & (LC_BHIST / 32 - 1)] = c->now;
    c->stop = c->lag ? c->bn + 1 : (c->bn | 31) + 1;
    if (!c->lag) return bit;
    if (linecopy__bit(c, at - (uint32_t)c->lag) != bit) c->run = 0;
    else if (c->run < LC_BITS) c->run++;
    return c->run >= LC_BITS ? 1 : bit;
}

/* one data bit for the host: itself, or a one where it is old */
V90M_HOT static inline int linecopy_bit(linecopy_t *c, int bit)
{
    bit &= 1;
    c->now = c->now << 1 | (uint32_t)bit;
    return ++c->bn < c->stop ? bit : linecopy__bits(c, bit);
}

/* linecopy_bit for n bits at once (1 .. 32; w: the newest lowest) while no
 * copy is known (c->lag 0): every one of them is itself */
static inline void linecopy_word(linecopy_t *c, uint32_t w, int n)
{
    int r = 32 - (int)(c->bn & 31);         /* bits to the end of the word under way */
    if (n >= r) c->b[c->bn / 32 & (LC_BHIST / 32 - 1)] = (r < 32 ? c->now << r : 0) | w >> (n - r);
    c->now = (n < 32 ? c->now << n : 0) | w;
    c->bn += (uint32_t)n;
    c->stop = (c->bn | 31) + 1;
}
#endif
