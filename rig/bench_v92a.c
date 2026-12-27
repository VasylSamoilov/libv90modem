/* The answering modem in V.92 (PCM upstream) through the public API: the
 * recording of tools/rec_orig v92 (the library's caller, test/v90link.h)
 * replayed into an answerer set up as rec_orig's own, in blocks of 80
 * samples, from the answer on (the recording's first second, before it, is
 * skipped). Our transmit must be what the recording holds: the samples
 * where it is not are counted. NBLK stops after that many blocks of the
 * recording (0: all of it); cost-v92a counts the ARM instructions between
 * two such stops in data mode. -n drops the received bits where they are
 * otherwise hashed ("rx hash"): cost-v92a counts with it, so that the count
 * is the modem's and not the hash's (some 1 % of it).
 *
 * -l: the recording is tools/rec_v92l's, linear receive.
 *
 *   bench_v92a [-n] [-l] RECORDING [NBLK] */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "v90modem.h"

static int ones(void *u) { (void)u; return 1; }
/* the data bits the answerer received, hashed (FNV-1a) for tools/bench-hashes.sh */
static uint32_t rxhash = 2166136261u;
static void rxbit(void *u, int b) { (void)u; rxhash = (rxhash ^ (uint32_t)b) * 16777619u; }
static void drop(void *u, int b) { (void)u; (void)b; }

int main(int argc, char **argv)
{
    uint8_t blk[240], out[80], *sent;
    uint32_t hash = 2166136261u;
    long nb = 0, lim, diff = 0, conn = -1;
    v90m_cfg c; v90m_t *m; v90m_state st;
    FILE *f;
    int i, err, nohash = argc > 1 && strcmp(argv[1], "-n") == 0, lin;
    size_t len;

    argc -= nohash; argv += nohash;
    lin = argc > 1 && strcmp(argv[1], "-l") == 0;
    argc -= lin; argv += lin;
    len = lin ? 240 : 160; sent = blk + (lin ? 160 : 80);
    lim = argc > 2 ? atol(argv[2]) : 0;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) { fprintf(stderr, "usage: bench_v92a [-n] [-l] RECORDING [NBLK]\n"); return 2; }
    /* tools/rec_orig.c's make_answerer(1), or tools/rec_v92l.c's */
    v90m_cfg_default(&c);
    c.modulations = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V90 | V90M_MOD_V92 | (lin ? 0 : V90M_MOD_V32BIS | V90M_MOD_V34);
    c.tx_level = 3963;
    c.max_down_bps = 56000;
    c.max_up_bps = 48000;
    c.alaw = 0;
    c.codec_linear_rx = lin;
    c.echo_delay = -1;
    c.max_tx_code = 0;
    c.getbit = ones; c.putbit = nohash ? drop : rxbit;
    if (!(m = v90m_create(&c, &err))) { fprintf(stderr, "v90m_create: %d\n", err); return 1; }
    while ((!lim || nb < lim) && fread(blk, 1, len, f) == len) {
        if (nb++ < 100 && !lin) continue;   /* the second before the answer */
        if (lin) {
            int16_t rx[80];
            memcpy(rx, blk, sizeof rx);
            v90m_process_lin_rx(m, rx, out, 80);
        } else v90m_process_g711(m, blk, out, 80);
        for (i = 0; i < 80; i++) {
            hash = (hash ^ out[i]) * 16777619u;
            if (out[i] != sent[i]) diff++;
        }
        if (conn < 0) { v90m_get_state(m, &st); if (st.connected) conn = nb; }
    }
    fclose(f);
    v90m_get_state(m, &st);
    printf("libv90modem %s, V.92 answering: %ld blocks, connected at block %ld, %d bit/s down, %d bit/s up;"
           " transmit hash %08x, differs from the recording in %ld\n",
           v90m_version(), nb, conn, st.tx_bps, st.rx_bps, (unsigned)hash, diff);
    printf("tx hash %08x\n", (unsigned)hash);
    if (!nohash) printf("rx hash %08x\n", (unsigned)rxhash);
    v90m_destroy(m);
    return 0;
}
