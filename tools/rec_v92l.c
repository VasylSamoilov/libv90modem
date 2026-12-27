/* A V.92 call with PCM upstream into a codec with linear receive, for
 * cost-v92al: the library's answerer (v90m_process_lin_rx) and sim/v92call's
 * caller. The line has an echo, and from B1u on the caller's symbols come a
 * little late, so that all that follows the line in data mode runs.
 *
 *   rec_v92l OUT     blocks of 80 samples received (int16_t, the machine's
 *                    order), then the 80 octets sent */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "../sim/v92call.h"

static uint32_t rc = 77;
static int rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return (int)(*s >> 31); }
static int ones(void *u) { (void)u; return 1; }
static int cget(void *u) { (void)u; return rnd(&rc); }
static void drop(void *u, int b) { (void)u; (void)b; }

int main(int argc, char **argv)
{
    static v92call_t C;
    v92call_cfg cc; v90m_cfg c; v90m_t *m; v90m_state st;
    int16_t rx[80]; uint8_t tx[80], last = 0xFF;
    long n, at = -1; int err, k = 0; FILE *f;
    if (argc < 2 || !(f = fopen(argv[1], "wb"))) { fprintf(stderr, "usage: rec_v92l OUT\n"); return 2; }
    v90m_cfg_default(&c);
    c.modulations = V90M_MOD_V21 | V90M_MOD_V22 | V90M_MOD_V90 | V90M_MOD_V92;
    c.tx_level = 3963; c.max_down_bps = 56000; c.max_up_bps = 48000;
    c.codec_linear_rx = 1; c.echo_delay = -1;
    c.getbit = ones; c.putbit = drop;
    if (!(m = v90m_create(&c, &err))) { fprintf(stderr, "v90m_create: %d\n", err); return 1; }
    memset(&cc, 0, sizeof cc);
    cc.v92 = 1; cc.pcm_up = 1; cc.lapm = 1; cc.rx_linear = 1;
    cc.echo_gain = 0.08; cc.echo_gain_pcm = 0.158; cc.echo_delay = 21; cc.level = 3000;
    cc.up_level = 1400; cc.us_noise_dbfs = -70; cc.b1u_late = 0.003;
    cc.getbit = cget; cc.putbit = drop;
    v92call_init(&C, &cc);
    for (n = 0; n < 8000L * 60 && (at < 0 || n < at + 8000L * 3); n++) {
        rx[k] = v92call_tick_lin(&C, last);
        v90m_process_lin_rx(m, &rx[k], &tx[k], 1);
        last = tx[k];
        if (++k == 80) {
            fwrite(rx, 2, 80, f); fwrite(tx, 1, 80, f); k = 0;
            v90m_get_state(m, &st);
            if (at < 0 && st.connected && v92call_data(&C)) at = n;
        }
    }
    v90m_get_state(m, &st);
    printf("rec_v92l: %ld samples, data mode at %.3f s, %d / %d bit/s down / up\n", n, at / 8000.0, st.tx_bps, st.rx_bps);
    fclose(f); v90m_destroy(m);
    return at < 0;
}
