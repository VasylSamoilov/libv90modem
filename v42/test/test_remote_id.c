/* The far end's manufacturer ID from its XID (V.42 12.2.1.3, Table 11c: PI
 * 0xFF in the user data subfield), as the link keeps it. Commands to an
 * answerer:
 *
 *   none        a Conexant CX93001's command as recorded: V.42 bis and V.44
 *               sets, no ID
 *   hst, other  "HST" with its parameters, "ACME" after a V.44 set
 *   octets      00 0A FF 3C as they are
 *   longest     an ID that fills the frame, 231 octets
 *   cut         one longer than the frame's rest, and a PI without its length:
 *               none
 *   empty       length 0: none, and a second ID counts
 *   two         the first
 *   again       a later command without an ID leaves the last one kept
 * and a response to a caller. Our own response is the same with and without
 * the far end's ID. */
#include <string.h>
#include "test.h"
#include "v42_lapm.h"

static const uint8_t head[] = {
    0x03, 0xAF, 0x82,
    0x80, 0x00, 0x13, 0x03, 0x03, 0x8A, 0x89, 0x00, 0x05, 0x02, 0x04, 0x00, 0x06, 0x02, 0x04, 0x00,
    0x07, 0x01, 0x0F, 0x08, 0x01, 0x0F };
static const uint8_t v42bis[] = {
    0xF0, 0x00, 0x0F, 0x00, 0x03, 0x56, 0x34, 0x32, 0x01, 0x01, 0x03, 0x02, 0x02, 0x02, 0x00, 0x03, 0x01, 0x20 };
static const uint8_t v44[] = {
    0xFF, 0x40, 0x03, 0x56, 0x34, 0x34, 0x41, 0x01, 0x00, 0x42, 0x01, 0x03, 0x43, 0x02, 0x02, 0x00, 0x44, 0x02,
    0x02, 0x00, 0x45, 0x01, 0x20, 0x46, 0x01, 0x20, 0x47, 0x02, 0x04, 0x00, 0x48, 0x02, 0x04, 0x00 };

static v42lapm_t L;
static uint8_t f[600];
static int fn;

static void add(const void *p, int n) { memcpy(f + fn, p, (size_t)n); fn += n; }

/* a fresh link, and the command's part before the user data subfield */
static void begin(int originator)
{
    v42lapm_cfg_t c;
    int fcs32;
    uint8_t out[300];
    v42lapm_cfg_default(&c);
    v42lapm_init(&L, originator, &c);
    if (originator) { v42lapm_start(&L); CHECK(v42lapm_tx_frame(&L, out, &fcs32) > 0); }
    fn = 0;
    add(head, sizeof head);
}

/* the frame in; the ID kept */
static int kept(const void *want, int n)
{
    v42lapm_rx_frame(&L, f, fn, 0);
    return L.peer_id_len == n && (n == 0 || memcmp(L.peer_id, want, (size_t)n) == 0);
}

int main(void)
{
    static const uint8_t hst[] = { 0xFF, 0xFF, 3, 'H', 'S', 'T', 0xC0, 2, 7, 0xFC, 0xF1, 1, 6 };
    static const uint8_t acme[] = { 0xFF, 4, 'A', 'C', 'M', 'E' };
    static const uint8_t odd[] = { 0xFF, 0xFF, 4, 0x00, 0x0A, 0xFF, 0x3C };
    static const uint8_t empty[] = { 0xFF, 0xFF, 0 };
    uint8_t big[256], a[300], b[300];
    int i, an, bn, fcs32;

    begin(0); add(v42bis, sizeof v42bis); add(v44, sizeof v44);
    CHECK(kept(NULL, 0));
    printf("none: the recorded command, %d octets, no ID\n", fn);

    begin(0); add(hst, sizeof hst);
    CHECK(kept("HST", 3));
    begin(0); add(v44, sizeof v44); add(acme, sizeof acme);
    CHECK(kept("ACME", 4));
    CHECK(L.v44_tx || L.v44_rx || !L.cfg.v44_tx);
    begin(0); add(odd, sizeof odd);
    CHECK(kept(odd + 3, 4));
    printf("hst, other, octets: as sent\n");

    for (i = 0; i < 256; i++) big[i] = (uint8_t)(i * 7 + 1);
    begin(0);
    i = 3 + V42_MAX_N401 - fn - 3;      /* the frame's room less GI, PI and PL */
    f[fn++] = 0xFF; f[fn++] = 0xFF; f[fn++] = (uint8_t)i;
    add(big, i);
    CHECK_EQ_I(fn, V42HDLC_MAX_PAYLOAD);
    CHECK(kept(big, i));
    printf("longest: %d octets\n", i);

    f[sizeof head + 2] = (uint8_t)(i + 1);
    { int n = fn; begin(0); fn = n; }
    CHECK(kept(NULL, 0));
    begin(0); add(hst, 2);
    CHECK(kept(NULL, 0));
    printf("cut: none\n");

    begin(0); add(empty, sizeof empty); add(acme, sizeof acme);
    CHECK(kept("ACME", 4));
    begin(0); add(hst, sizeof hst); add(acme, sizeof acme);
    CHECK(kept("HST", 3));
    fn = sizeof head;
    CHECK(kept("HST", 3));
    printf("empty, two, again: the first with a value, kept\n");

    begin(0); an = 0; v42lapm_rx_frame(&L, f, fn, 0); an = v42lapm_tx_frame(&L, a, &fcs32);
    begin(0); add(hst, sizeof hst); v42lapm_rx_frame(&L, f, fn, 0); bn = v42lapm_tx_frame(&L, b, &fcs32);
    CHECK(an > 0 && an == bn && memcmp(a, b, (size_t)an) == 0);
    printf("our response: %d octets, no ID, the same for both\n", an);

    begin(1); f[0] = 0x03; add(v44, sizeof v44); add(acme, sizeof acme);
    CHECK(kept("ACME", 4));
    printf("a response to a caller: kept\n");
    T_REPORT("test_remote_id");
}
