/* A whole call of the modem through the public API, marked at
 * every block of 10 ms: what tools/qprof -peak needs to say how much of a
 * block each function takes at its worst (make check-hot).
 *
 *   bench_hot [-9|-x|-o] [-e|-E] [-g] RECORDING
 *   bench_hot -4 COMP
 *
 * The recording is tools/rec_orig's with "rt" (per 10 ms 80 codewords heard,
 * 80 sent): start-up, data mode, a retrain and a renegotiation of ours, asked
 * for at the same blocks. What we send must be what the recording holds,
 * because our echo is in it: the samples that are not are counted.
 * -9  the answerer offers V.92 ("rec_orig v92")
 * -x  it offers x2 ("rec_orig x2")
 * -o  the modem calls: V.34 and what is below it ("rec_orig v34o")
 * -e  V.42 from the connection on. For a recording made with "ec" sample by
 *     sample, as the recorder does it; -E in blocks, for a V.90 or V.92
 *     recording, whose line has no echo of ours (what we send then differs)
 * -g  V.34's data by groups of bits (v90m_set_bit_groups)
 *
 * The first second, before the answer, is skipped.
 *
 * -4: V.42 alone with its data flowing, which the recordings have little of:
 * two endpoints, 560 line bits each way every 10 ms (56000 bit/s) in groups
 * as V.34 gives them, 6 s, text and incompressible data by turns. Each mark
 * is one endpoint's 10 ms. COMP: 0 no compression, 1 V.42bis, 2 V.44. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "v90modem.h"

static v90m_ec_t *ec;
static int ec_on;
static int bench_get(void *u) { (void)u; return ec_on ? v90m_ec_tx_bit(ec) : 1; }
static void bench_put(void *u, int b) { (void)u; if (ec_on) v90m_ec_rx_bit(ec, b); }
static uint32_t bench_gets(void *u, int n)
{
    (void)u;
    return ec_on ? v90m_ec_tx_bits(ec, n) : 0xFFFFFFFFu >> (32 - n);
}
static void bench_puts(void *u, uint32_t bits, int n) { (void)u; if (ec_on) v90m_ec_rx_bits(ec, bits, n); }

/* the parts of the call, for tools/hot-check.sh: "phase MARK NAME", the
 * count of marks before the part's first block */
static long marks;
static void phase(const char *name)
{
    static const char *now = "";
    if (strcmp(now, name)) { printf("phase %ld %s\n", marks, name); now = name; }
}

/* not inlined (called through a volatile pointer): its address marks the trace */
volatile long bench_hot_marked;
void bench_hot_mark(long k);
void bench_hot_mark(long k) { bench_hot_marked = k; marks++; }
static void (*volatile mark)(long) = bench_hot_mark;

static int v42_alone(int comp)
{
    static uint8_t data[2][4096], buf[4096];
    static uint32_t line[2][35];            /* what each end sent last: 35 groups of 16 */
    v90m_ec_t *e[2];
    v90m_ec_cfg c;
    size_t at[2] = { 0, 0 };
    unsigned long got = 0;
    uint32_t s = 1, h = 2166136261u;
    int i, k, n, err;

    for (i = 0; i < 4096; i++) {
        s = s * 1103515245u + 12345u;
        data[0][i] = (uint8_t)("etaoin shrdlu cmfwyp "[(s >> 16) % 21]);
        data[1][i] = (uint8_t)(s >> 16);
    }
    for (i = 0; i < 2; i++) {
        v90m_ec_cfg_default(&c, i);
        if (comp < 2) c.lapm.v44_tx = c.lapm.v44_rx = 0;
        if (comp < 1) c.lapm.v42bis_tx = c.lapm.v42bis_rx = 0;
        if (!(e[i] = v90m_ec_create(&c, &err))) { fprintf(stderr, "v90m_ec_create: %d\n", err); return 1; }
        memset(line[i], 0xFF, sizeof line[i]);
    }
    for (n = 0; n < 1200; n++) {
        const uint8_t *d = data[(n / 200) & 1];
        i = n & 1;
        phase(n < 200 ? "link set-up" : "data");
        mark(n);
        for (k = 0; k < 35; k++) {
            v90m_ec_rx_bits(e[i], line[!i][k], 16);
            line[i][k] = v90m_ec_tx_bits(e[i], 16);
        }
        v90m_ec_tick(e[i], 10);
        while (v90m_ec_write_space(e[i]) > 0) {
            size_t w = v90m_ec_write(e[i], d + at[i], 4096 - at[i]);
            if (!w) break;
            at[i] = (at[i] + w) % 4096;
        }
        while ((k = (int)v90m_ec_read(e[i], buf, sizeof buf)) > 0) {
            int j;
            got += (unsigned long)k;
            for (j = 0; j < k; j++) h = (h ^ buf[j]) * 16777619u;
        }
    }
    mark(n);
    printf("V.42 alone, compression %d: states %d and %d, %lu octets received, hash %08x\n", comp, v90m_ec_state(e[0]), v90m_ec_state(e[1]), got, (unsigned)h);
    i = v90m_ec_state(e[0]) == V90M_EC_CONNECTED && v90m_ec_state(e[1]) == V90M_EC_CONNECTED && got > 30000;
    v90m_ec_destroy(e[0]); v90m_ec_destroy(e[1]);
    return !i;
}

int main(int argc, char **argv)
{
    uint8_t blk[160], out[80];
    int v92 = 0, x2 = 0, calls = 0, wec = 0, groups = 0, err, i, asked = 0, run = 0, on = 0;
    long nb = 0, ns = 0, conn = -1, diff = 0;
    v90m_cfg c; v90m_t *m; v90m_state st;
    FILE *f;

    if (argc == 3 && !strcmp(argv[1], "-4")) return v42_alone(atoi(argv[2]));
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-9")) v92 = 1;
        else if (!strcmp(argv[i], "-x")) x2 = 1;
        else if (!strcmp(argv[i], "-o")) calls = 1;
        else if (!strcmp(argv[i], "-e")) wec = 1;
        else if (!strcmp(argv[i], "-E")) wec = 2;
        else if (!strcmp(argv[i], "-g")) groups = 1;
        else break;
    }
    if (i != argc - 1 || !(f = fopen(argv[i], "rb"))) { fprintf(stderr, "usage: bench_hot [-9|-x|-o] [-e|-E] [-g] RECORDING | -4 COMP\n"); return 2; }
    /* tools/rec_orig.c's make_answerer and make_caller */
    v90m_cfg_default(&c);
    c.modulations = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V32BIS | V90M_MOD_V34 | V90M_MOD_V90 | (v92 ? V90M_MOD_V92 : 0) | (x2 ? V90M_MOD_X2 : 0);
    if (calls) { c.role = V90M_ROLE_ORIGINATE; c.modulations &= ~(uint32_t)V90M_MOD_V90; }
    c.tx_level = 3963;
    c.max_down_bps = 56000;
    c.max_up_bps = v92 ? 48000 : 33600;
    c.alaw = 0;
    c.codec_linear_rx = 0;
    c.echo_delay = -1;
    c.max_tx_code = 0;
    c.getbit = bench_get; c.putbit = bench_put;
    if (!(m = v90m_create(&c, &err))) { fprintf(stderr, "v90m_create: %d\n", err); return 1; }
    if (groups && v90m_set_bit_groups(m, bench_gets, bench_puts) != V90M_OK) { fprintf(stderr, "v90m_set_bit_groups failed\n"); return 1; }
    if (wec) {
        v90m_ec_cfg e;
        v90m_ec_cfg_default(&e, 0);
        if (!(ec = v90m_ec_create(&e, &err))) { fprintf(stderr, "v90m_ec_create: %d\n", err); return 1; }
    }
    while (fread(blk, 1, sizeof blk, f) == sizeof blk) {
        if (nb++ < 100) continue;           /* the second before the answer */
        phase(conn < 0 ? "start-up" : on ? "data" : asked == 1 ? "retrain" : "renegotiation");
        mark(nb);
        if (wec == 1) for (i = 0; i < 80; i++) {
            v90m_process_g711(m, blk + i, out + i, 1);
            if (!ec_on) { v90m_get_state(m, &st); ec_on = st.connected; }
            if (ec_on && ns % 8 == 0) v90m_ec_tick(ec, 1);
            ns++;
        } else {
            v90m_process_g711(m, blk, out, 80);
            if (ec_on) v90m_ec_tick(ec, 10);
        }
        for (i = 0; i < 80; i++) if (out[i] != blk[80 + i]) diff++;
        v90m_get_state(m, &st);
        if (conn < 0 && st.connected) { conn = nb; if (wec) ec_on = 1; }
        /* tools/rec_orig.c, rt_step */
        on = st.connected && st.moving;
        if (!on) { run = 0; continue; }
        if (++run < 100 || asked == 2) continue;
        if (asked++) (void)v90m_renegotiate(m); else (void)v90m_retrain(m);
        run = 0;
    }
    mark(nb);
    fclose(f);
    v90m_get_state(m, &st);
    printf("libv90modem %s, %s: %ld blocks, connected at block %ld, %d bit/s sent, %d bit/s received, %d retrain and renegotiation, in data mode at the end: %d, sent differs from the recording in %ld\n",
           v90m_version(), calls ? "calling" : "answering", nb, conn, st.tx_bps, st.rx_bps, asked, st.moving, diff);
    v90m_destroy(m);
    v90m_ec_destroy(ec);
    return conn < 0 || asked != 2 || !st.moving || (wec != 2 && diff);
}
