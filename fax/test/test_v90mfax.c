/* Whole faxes through the public API: two of our machines over a simulated
 * telephone line (sim/v32line.h: G.711, loop filters, both hybrids' echoes,
 * noise, delay, clock and carrier offset). With error correction every octet
 * that was sent must arrive, and every page once; without it every row.
 *
 *   ./test_v90mfax            all cases
 *   ./test_v90mfax --cases    how many
 *   ./test_v90mfax N          one */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "v32line.h"
#include "../../include/v90mfax.h"
/* the example, called as a program would be; what it tells goes to our output */
#undef stderr
#define stderr stdout
#define main fax_pipe_main
#include "../../examples/fax_pipe.c"
#undef main

#define MAXPAGES 4
#define MAXOCT   600000
#define ROWOCT   (V90MFAX_MAX_WIDTH / 8)

typedef struct { int width, rows, xres, yres, coding; } doc_page;

/* what a row of page n looks like: lines of "text", rules, a grey patch */
static void draw(uint8_t *row, int width, int n, int y, int yres)
{
    int x, mm = (int)((long)y * 1000 / yres);
    memset(row, 0, (size_t)(width + 7) / 8);
#define DOT(p) (row[(p) >> 3] |= (uint8_t)(0x80 >> ((p) & 7)))
    if (mm < 10) return;
    if (mm % 50 == 0) { for (x = 100; x < width - 100; x++) DOT(x); return; }
    if (mm > 30 && mm < 45) { for (x = 300; x < 700; x++) if (((x >> 1) + y) & 1) DOT(x); return; }
    if (mm % 6 < 3)
        for (x = 120; x < width - 120; x++) {
            unsigned h = (unsigned)(x / 5 * 2654435761u) ^ (unsigned)((y / 4 + n * 977) * 40503u);
            if ((h >> 13 & 7) < 3 && (x / 40) % 7) DOT(x);
        }
#undef DOT
}

typedef struct {
    /* the sender's document */
    const doc_page *pg; int npages, at, y, asked, rewound;
    v90mfax_enc_t *enc; int coding, done;
    uint8_t buf[V90MFAX_ROW_MAX]; int blen, bpos;
    uint8_t *sent; long nsent;                  /* the page as it goes out */
    uint8_t *keep[MAXPAGES]; long nkeep[MAXPAGES]; int kcod[MAXPAGES];
    /* the receiver's */
    uint8_t *got[MAXPAGES]; long ngot[MAXPAGES]; v90mfax_page gp[MAXPAGES];
    int good[MAXPAGES], begun, ngood; long rows[MAXPAGES], bad[MAXPAGES];
    int open, wrong;
    int ended; v90mfax_end why;
} side;

static void params(const side *s, int i, v90mfax_page *p)
{
    memset(p, 0, sizeof *p);
    p->width = s->pg[i].width; p->xres = s->pg[i].xres; p->yres = s->pg[i].yres;
    p->coding = s->pg[i].coding; p->length_mm = 0;
}
static void start_page(side *s, int coding)
{
    v90mfax_enc_destroy(s->enc);
    s->enc = v90mfax_enc_create(coding, s->pg[s->at].width, s->pg[s->at].yres);
    s->coding = coding; s->y = 0; s->done = 0; s->blen = s->bpos = 0; s->nsent = 0;
}
static int next_page(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    side *s = u;
    if (want) {
        /* another coding is had; another resolution or width is not */
        if (want->width != s->pg[s->at].width || want->yres != s->pg[s->at].yres) return 0;
        s->asked++;
        start_page(s, want->coding);
        params(s, s->at, p); p->coding = want->coding;
        return 1;
    }
    if (s->at + 1 >= s->npages) return 0;
    s->at++;
    start_page(s, s->pg[s->at].coding);
    params(s, s->at, p);
    return 1;
}
static int peek_page(void *u, v90mfax_page *p)
{
    side *s = u;
    if (s->at + 1 >= s->npages) return 0;
    params(s, s->at + 1, p);
    return 1;
}
static int read_page(void *u, uint8_t *buf, int max)
{
    side *s = u;
    int n = 0;
    while (n < max) {
        if (s->bpos == s->blen) {
            uint8_t row[ROWOCT];
            if (s->done) break;
            s->bpos = 0;
            if (s->y < s->pg[s->at].rows) {
                draw(row, s->pg[s->at].width, s->at, s->y++, s->pg[s->at].yres);
                s->blen = v90mfax_enc_row(s->enc, row, s->buf, sizeof s->buf);
            } else { s->blen = v90mfax_enc_end(s->enc, s->buf, sizeof s->buf); s->done = 1; }
            continue;
        }
        buf[n++] = s->buf[s->bpos++];
    }
    if (s->nsent + n <= MAXOCT) memcpy(s->sent + s->nsent, buf, (size_t)n);
    s->nsent += n;
    s->nkeep[s->at] = s->nsent; s->kcod[s->at] = s->coding;
    memcpy(s->keep[s->at], s->sent, (size_t)s->nsent);
    return n;
}
static void rewind_page(void *u) { side *s = u; s->rewound++; start_page(s, s->coding); }

static void page_begin(void *u, const v90mfax_page *p)
{
    side *s = u;
    if (s->open) s->wrong++;
    s->open = 1; s->begun++;
    if (s->ngood < MAXPAGES) { s->gp[s->ngood] = *p; s->ngot[s->ngood] = 0; }
}
static void write_page(void *u, const uint8_t *b, int n)
{
    side *s = u;
    if (!s->open || s->ngood >= MAXPAGES || s->ngot[s->ngood] + n > MAXOCT) { s->wrong++; return; }
    memcpy(s->got[s->ngood] + s->ngot[s->ngood], b, (size_t)n);
    s->ngot[s->ngood] += n;
}
static void page_end(void *u, int good, long rows, long bad)
{
    side *s = u;
    if (!s->open) s->wrong++;
    s->open = 0;
    if (s->ngood >= MAXPAGES) { s->wrong++; return; }
    s->rows[s->ngood] = rows; s->bad[s->ngood] = bad;
    if (good) s->ngood++;
}
static void ended(void *u, v90mfax_end why) { side *s = u; s->ended++; s->why = why; }

static side *side_new(const doc_page *pg, int n)
{
    side *s = calloc(1, sizeof *s);
    int i;
    s->pg = pg; s->npages = n; s->at = -1;
    s->sent = malloc(MAXOCT);
    for (i = 0; i < MAXPAGES; i++) { s->keep[i] = malloc(MAXOCT); s->got[i] = malloc(MAXOCT); }
    return s;
}
static void side_free(side *s)
{
    int i;
    for (i = 0; i < MAXPAGES; i++) { free(s->keep[i]); free(s->got[i]); }
    v90mfax_enc_destroy(s->enc);
    free(s->sent); free(s);
}

typedef struct {
    const char *name;
    int caller_sends, ecm_a, ecm_c;       /* 1: the subscriber's end of the line calls, 0: the network's */
    unsigned rates;
    int coding, pages, yres, width, rows;
    double noise, near, far, ppm, foff; int delay, mulaw, alaw, loop;
    int rate, end;              /* wanted: at least this rate; v90mfax_end */
    int slip, burst;            /* a sample lost every so many s; a click of 30 ms every so many */
    int hide;                   /* the second page's first 0.7 s are noise, its training among them */
    int level;                  /* tx_level of both, 0: the default */
} kase;

#define N -200                  /* no noise */
#define F 7700
#define DEAF_MS 5000            /* longer than ANSam, and gone before the DIS */
static const kase K[] = {
    /* name                      dir ecm  rates           coding      pg yres  width rows noise near far ppm foff dly mu a lp rate end */
    { "14400 ECM MMR",             1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 1000, N, 200,200, 0, 0,  80, 1,0,0, 14400, 0, 0, 0, 0, 0 },
    { "14400 ECM, network calls",   0, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 1000, -55, 20, 20, 50, 1, 400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    { "14400 no ECM MH",           1, 1, 0, V90MFAX_RATES_ALL, V90MFAX_MH, 2, F, 1728, 800, -60, 16, 16,-50, 0, 400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    { "14400 no ECM MR",           0, 0, 1, V90MFAX_RATES_ALL, V90MFAX_MR, 1, 3850, 1728, 500, -60, 16, 16, 0, 0, 2400, 0,1,1, 14400, 0, 0, 0, 0, 0 },
    { "9600 V.29 ECM MR",          1, 1, 1, V90MFAX_V27TER|V90MFAX_V29, V90MFAX_MR, 1, F, 1728, 700, -55, 16, 16, 100, 2, 800, 1,0,1, 9600, 0, 0, 0, 0, 0 },
    { "9600 V.29 no ECM",          0, 0, 0, V90MFAX_V27TER|V90MFAX_V29, V90MFAX_MH, 2, 3850, 1728, 400, -60, 16, 16, -100, 0, 80, 1,0,1, 9600, 0, 0, 0, 0, 0 },
    { "4800 V.27ter ECM",          1, 1, 1, V90MFAX_V27TER, V90MFAX_MMR, 1, 3850, 1728, 500, -45, 12, 12, 50, 3, 400, 1,0,1, 4800, 0, 0, 0, 0, 0 },
    { "4800 V.27ter no ECM",       0, 0, 0, V90MFAX_V27TER, V90MFAX_MH, 1, 3850, 1728, 300, -55, 12, 12, 0, 0, 400, 1,0,1, 4800, 0, 0, 0, 0, 0 },
    { "a noisy line falls back",   1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 1, 3850, 1728, 500, -33, 16, 16, 20, 0, 400, 1,0,0, 2400, 0, 0, 0, 0, 0 },
    { "clicks, ECM mends them",    1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 900, -60, 16, 16, 20, 0, 400, 1,0,1, 2400, 0, 0, 7, 0, 0 },
    { "slips, ECM mends them",     0, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 1, F, 1728, 900, -60, 16, 16, 20, 0, 800, 1,0,1, 2400, 0, 9, 0, 0, 0 },
    { "300 ms each way",           1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 500, -60, 16, 16, 20, 0, 2400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    { "MMR has to become MH",      1, 0, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 1, F, 1728, 500, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    { "large page, three blocks",  1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MH, 1, 15400, 1728, 2600, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    /* its receiver never knows page 2, and the MPS after it must not pass for page 1's again */
    { "a short page unheard",      1, 0, 0, V90MFAX_RATES_ALL, V90MFAX_MH, 3, 3850, 1728, 100, -60, 16, 16, 0, 0, 400, 1,0,1, 2400, 0, 0, 0, 1, 0 },
};
#define NCASE (int)(sizeof K / sizeof K[0])
#define NONE_HOME (NCASE + 1)
#define STOPPED   (NCASE + 2)
#define ARGS      (NCASE + 3)
#define COLOUR    (NCASE + 4)
#define CODER     (NCASE + 5)
#define PIPES     (NCASE + 6)
#define V34 (V90MFAX_RATES_ALL | V90MFAX_V34)
static const kase K34[] = {
    /* name                      dir ecm  rates  coding      pg yres  width rows noise near far ppm foff dly mu a lp rate end; one side only */
    { "V.34",                      1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 1000, N, 200,200, 0, 0,  80, 1,0,0, 31200, 0, 0, 0, 0, 0 },
    { "V.34, network calls",       0, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 1000, -60, 20, 20, 50, 1, 400, 1,0,1, 24000, 0, 0, 0, 0, 0 },
    { "V.34, 300 ms each way",     1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 20, 20, 20, 0, 2400, 0,1,1, 24000, 0, 0, 0, 0, 0 },
    { "V.34, three blocks",        1, 1, 1, V34, V90MFAX_MH, 1, 15400, 1728, 2600, -60, 20, 20, 20, 0, 400, 1,0,1, 24000, 0, 0, 0, 0, 0 },
    { "V.34, a noisy line",        1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -38, 20, 20, 20, 0, 400, 1,0,0, 2400, 0, 0, 0, 0, 0 },
    { "V.34, clicks",              1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 900, -60, 20, 20, 20, 0, 400, 1,0,1, 2400, 0, 0, 7, 0, 0 },
    { "V.34 at the caller only",   1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    { "V.34 at the called only",   1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0, 0 },
    /* V.8 fails at first, and the DIS says that it is there: CI, and V.34 after all (T.30 6.1.4) */
    { "V.34, ANSam unheard",       1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 20, 20, 20, 0, 400, 1,0,1, 24000, 0, 0, 0, 0, 0 },
    { "V.34, ANSam unheard, network calls", 0, 1, 1, V34, V90MFAX_MMR, 1, F, 1728, 600, -60, 20, 20, 20, 0, 400, 1,0,1, 24000, 0, 0, 0, 0, 0 },
    { "V.34, CM unheard",          1, 1, 1, V34, V90MFAX_MMR, 1, F, 1728, 600, -60, 20, 20, 20, 0, 400, 1,0,1, 24000, 0, 0, 0, 0, 0 },
    { "V.34, the highest tx_level", 1, 1, 1, V34, V90MFAX_MMR, 1, F, 1728, 600, -60, 20, 20, 20, 0, 400, 1,0,1, 24000, 0, 0, 0, 0, 11000 },
};
#ifdef V90MFAX_NO_V34
#define N34 0                   /* a build without Super G3: args() has it refused */
#else
#define N34 (int)(sizeof K34 / sizeof K34[0])
#endif
enum { ONLY_CALLER = 6, ONLY_CALLED, DEAF_CALLER, DEAF_CALLED = DEAF_CALLER + 2 };
#define LAST      (PIPES + N34)

typedef struct { v90mfax_t *f; int deaf; long full; } caller;
static double peer(void *u, double rx)
{
    caller *c = u;
    int16_t x = (int16_t)(rx > 32767 ? 32767 : rx < -32768 ? -32768 : rx), y;
    if (c->deaf) x = 0;
    v90mfax_run(c->f, &x, &y, 1);
    c->full += y >= 32767 || y <= -32767;
    return y;
}

/* the rows of a coded page are the document's */
typedef struct { const doc_page *pg; int n, y, wrong; } rowcheck;
static void row_fn(void *u, const uint8_t *row, int bad)
{
    rowcheck *r = u;
    uint8_t want[ROWOCT];
    draw(want, r->pg->width, r->n, r->y++, r->pg->yres);
    if (bad || memcmp(want, row, (size_t)(r->pg->width + 7) / 8)) r->wrong++;
}

static void fax_case(const kase *k)
{
    doc_page pg[MAXPAGES];
    v32line_cfg lc; v32line_t *l = malloc(sizeof *l);
    v90mfax_cfg ca, cc;
    v90mfax_status sa, sc;
    side *tx, *rx;
    v90mfax_t *a; caller c;
    static const double taps[5] = { -0.04, 0.12, 0.86, 0.12, -0.04 };
    int i, err, ecm = k->ecm_a && k->ecm_c, fell;
    int16_t ax = 0, ay = 0, last = 0;
    long t, over = 0, hidden = 0;
    int deaf = 0;               /* until the first DIS: 1 the caller, 2 the called side */
    for (i = 0; i < k->pages; i++) {
        pg[i].width = k->width; pg[i].rows = k->rows; pg[i].coding = k->coding;
        pg[i].yres = k->yres; pg[i].xres = 8031;
    }
    memset(&lc, 0, sizeof lc);
    lc.mulaw = k->mulaw; lc.alaw = k->alaw; lc.loss_db = 6; lc.delay = k->delay;
    if (k->loop) { lc.taps = taps; lc.ntaps = 5; }
    lc.near_db = lc.c_near_db = k->near; lc.far_db = lc.c_far_db = k->far;
    lc.noise_a_dbm0 = lc.noise_c_dbm0 = k->noise; lc.freq_offset = k->foff; lc.ppm = k->ppm; lc.seed = 77;
    v32line_init(l, &lc);
    tx = side_new(pg, k->pages); rx = side_new(pg, 0);
    v90mfax_cfg_default(&ca); v90mfax_cfg_default(&cc);
    ca.ecm = k->ecm_a; cc.ecm = k->ecm_c; ca.rates = cc.rates = k->rates;
    cc.calling = k->caller_sends; ca.calling = !k->caller_sends;
    strcpy(ca.id, "+1 555 0100"); strcpy(cc.id, "+1 555 0199");
    cc.user = k->caller_sends ? tx : rx; ca.user = k->caller_sends ? rx : tx;
    ca.next_page = cc.next_page = next_page; ca.peek_page = cc.peek_page = peek_page;
    ca.read = cc.read = read_page; ca.rewind = cc.rewind = rewind_page;
    ca.page_begin = cc.page_begin = page_begin; ca.write = cc.write = write_page;
    ca.page_end = cc.page_end = page_end; ca.ended = cc.ended = ended;
    if (k == K34 + ONLY_CALLER) ca.rates = V90MFAX_RATES_ALL;
    if (k == K34 + ONLY_CALLED) cc.rates = V90MFAX_RATES_ALL;
    if (k >= K34 + DEAF_CALLER && k <= K34 + DEAF_CALLED) deaf = k == K34 + DEAF_CALLED ? 2 : 1;
    if (k->level) ca.tx_level = cc.tx_level = k->level;
    a = v90mfax_create(&ca, &err); CHECK(a && err == V90MFAX_OK);
    c.f = v90mfax_create(&cc, &err); CHECK(c.f && err == V90MFAX_OK);
    c.deaf = 0; c.full = 0;
    sa.size = sizeof sa; sc.size = sizeof sc;
    sa.bitrate = 0;
    /* on until both are done, and a second more: nothing may follow */
    for (t = 0; t < 8000L * 1200 && over < 8000; t++) {
        int16_t in = ax;
        if (k->burst && t % (8000L * k->burst) > 8000L * k->burst - 240) in = (int16_t)(ax / 2 + ((t * 7919) % 6000 - 3000));
        if (k->slip && t % (8000L * k->slip) == 0) in = last;
        else last = in;
        if (k->hide && tx->at == 1 && hidden < 5600) { in = (int16_t)((t * 7919) % 6000 - 3000); hidden++; }
        if (deaf) {
            const int on = t < DEAF_MS * 8;
            /* `in` is what the subscriber hears, c what the network's end does */
            if (on && (deaf == 1) == !k->caller_sends) in = 0;
            c.deaf = on && (deaf == 1) == k->caller_sends;
        }
        v90mfax_run(a, &in, &ay, 1);
        c.full += ay >= 32767 || ay <= -32767;
        ax = v32line_tick(l, ay, peer, &c);
        if (k->slip && t % (8000L * k->slip) == 4000) { v90mfax_run(a, &ax, &ay, 1); }
        if (v90mfax_ended(a) != V90MFAX_RUNNING && v90mfax_ended(c.f) != V90MFAX_RUNNING) over++;
    }
    CHECK(v90mfax_get_status(a, &sa) == V90MFAX_OK && v90mfax_get_status(c.f, &sc) == V90MFAX_OK);
    CHECK_EQ_I(c.full, 0);      /* no sample at full scale: no peak clipped */
    fell = sa.bitrate;
    printf("  %-26s %3ld s, %5d bit/s, ecm %d, pages %d/%d of %d, end %d/%d, snr %.1f, rewound %d\n", k->name, t / 8000, fell,
           sa.ecm, sc.pages, sa.pages, k->pages, sc.ended, sa.ended, (k->caller_sends ? sa : sc).snr_db10 / 10.0, tx->rewound);
    /* a page refused without ECM came again, but that it was the same one the
     * receiver cannot know */
    if (k->hide && !ecm) { v90mfax_status *r = k->caller_sends ? &sa : &sc; CHECK_EQ_I(r->ended, V90MFAX_PAGE_LOST); r->ended = V90MFAX_DONE; }
    CHECK_EQ_I(sa.ended, k->end); CHECK_EQ_I(sc.ended, k->end);
    CHECK_EQ_I(tx->ended, 1); CHECK_EQ_I(rx->ended, 1);
    CHECK_EQ_I(sa.bitrate, sc.bitrate);
    CHECK(sa.bitrate >= k->rate);
    CHECK_EQ_I(sa.ecm, ecm); CHECK_EQ_I(sc.ecm, ecm);
    CHECK_EQ_I(sa.pages, k->pages); CHECK_EQ_I(sc.pages, k->pages);
    CHECK_EQ_I(rx->ngood, k->pages); CHECK_EQ_I(rx->wrong, 0); CHECK_EQ_I(rx->open, 0);
    CHECK(!strcmp(sa.far_id, "+1 555 0199")); CHECK(!strcmp(sc.far_id, "+1 555 0100"));
    for (i = 0; i < rx->ngood && i < k->pages; i++) {
        rowcheck r;
        v90mfax_dec_t *d = v90mfax_dec_create(rx->gp[i].coding, rx->gp[i].width, row_fn, &r);
        long bad = -1, rows;
        r.pg = &pg[i]; r.n = i; r.y = 0; r.wrong = 0;
        CHECK_EQ_I(rx->gp[i].width, k->width); CHECK_EQ_I(rx->gp[i].yres, k->yres);
        CHECK_EQ_I(rx->gp[i].coding, tx->kcod[i]);
        v90mfax_dec_write(d, rx->got[i], (size_t)rx->ngot[i]);
        rows = v90mfax_dec_end(d, &bad);
        CHECK_EQ_I(rows, k->rows); CHECK_EQ_I(bad, 0); CHECK_EQ_I(r.wrong, 0);
        if (ecm) {
            CHECK(rx->ngot[i] >= tx->nkeep[i] && !memcmp(rx->got[i], tx->keep[i], (size_t)tx->nkeep[i]));
            /* what follows is the last frame's fill */
            CHECK(rx->ngot[i] - tx->nkeep[i] < 256);
        } else { CHECK_EQ_I(rx->rows[i], k->rows); CHECK_EQ_I(rx->bad[i], 0); }
        v90mfax_dec_destroy(d);
    }
    v90mfax_destroy(a); v90mfax_destroy(c.f); side_free(tx); side_free(rx); free(l);
}

/* one machine alone, over silence: it gives up */
static void none_home(void)
{
    int k;
    for (k = 0; k < (N34 ? 4 : 2); k++) {
        const int calling = k & 1;
        v90mfax_cfg c;
        static const doc_page one = { 1728, 10, 8031, 7700, V90MFAX_MH };
        side *s = side_new(&one, 1);
        v90mfax_t *f;
        int16_t x[160], y[160];
        long t;
        v90mfax_cfg_default(&c); c.calling = calling; c.user = s; c.ended = ended;
        if (k > 1) c.rates |= V90MFAX_V34;
        c.next_page = next_page; c.read = read_page;
        memset(x, 0, sizeof x);
        f = v90mfax_create(&c, NULL);
        for (t = 0; t < 50 * 180 && f && v90mfax_ended(f) == V90MFAX_RUNNING; t++) v90mfax_run(f, x, y, 160);
        printf(k > 1 ? "  alone with V.34, calling %d: end %d after %ld s\n" : "  alone, calling %d: end %d after %ld s\n", calling, v90mfax_ended(f), t / 50);
        CHECK(v90mfax_ended(f) == V90MFAX_NO_ANSWER || v90mfax_ended(f) == V90MFAX_NOT_FAX || v90mfax_ended(f) == V90MFAX_LOST
              || v90mfax_ended(f) == V90MFAX_NO_REPLY);
        CHECK_EQ_I(s->ended, 1);
        v90mfax_destroy(f); side_free(s);
    }
}

static void stopped(void)
{
    v90mfax_cfg c;
    v90mfax_t *f;
    int16_t x[160], y[160];
    int t;
    v90mfax_cfg_default(&c);
    memset(x, 0, sizeof x);
    f = v90mfax_create(&c, NULL);
    for (t = 0; t < 50 * 5; t++) v90mfax_run(f, x, y, 160);
    v90mfax_stop(f);
    for (t = 0; t < 50 * 15 && v90mfax_ended(f) == V90MFAX_RUNNING; t++) v90mfax_run(f, x, y, 160);
    CHECK_EQ_I(v90mfax_ended(f), V90MFAX_STOPPED);
    v90mfax_destroy(f);
}

/* A page that is none, from next_page or already from peek_page, is no end of
 * the document: the call does not say V90MFAX_DONE */
static int odd_at;
static int odd_next(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    if (!next_page(u, p, want)) return 0;
    if (((side *)u)->at == odd_at) p->coding = 9;
    return 1;
}
static int odd_peek(void *u, v90mfax_page *p)
{
    if (!peek_page(u, p)) return 0;
    if (((side *)u)->at + 1 == odd_at) p->coding = 9;
    return 1;
}
static void odd_page(void)
{
    static const doc_page two[2] = { { 1728, 40, 8031, 3850, V90MFAX_MH }, { 1728, 40, 8031, 3850, V90MFAX_MH } };
    for (odd_at = 0; odd_at < 2; odd_at++) {
        side *a = side_new(two, 2), *b = side_new(two, 2);
        v90mfax_cfg c;
        v90mfax_t *f, *g;
        v90mfax_status st;
        int16_t x[80], y[80];
        int t;
        v90mfax_cfg_default(&c); c.calling = 1; c.user = a;
        c.next_page = odd_next; c.peek_page = odd_peek; c.read = read_page; c.rewind = rewind_page;
        f = v90mfax_create(&c, NULL);
        v90mfax_cfg_default(&c); c.user = b; c.page_begin = page_begin; c.write = write_page; c.page_end = page_end;
        g = v90mfax_create(&c, NULL);
        memset(y, 0, sizeof y);
        for (t = 0; t < 100 * 90 && v90mfax_ended(f) == V90MFAX_RUNNING; t++) { v90mfax_run(f, y, x, 80); v90mfax_run(g, x, y, 80); }
        st.size = sizeof st; v90mfax_get_status(f, &st);
        CHECK_EQ_I(v90mfax_ended(f), V90MFAX_INCOMPATIBLE); CHECK_EQ_I(st.pages, odd_at);
        v90mfax_destroy(f); v90mfax_destroy(g); side_free(a); side_free(b);
    }
}

/* V90MFAX_CFG_MAX_RATE at the called side: the caller offers everything */
static void max_rate(void)
{
    static const struct { int max, want; } r[] = { { 0, 14400 }, { 33600, 14400 }, { 14400, 14400 }, { 12000, 9600 }, { 9600, 9600 },
                                                   { 7200, 4800 }, { 4800, 4800 }, { 2400, 2400 } };
    static const doc_page pg[1] = { { 1728, 120, 8031, 3850, V90MFAX_MR } };
    unsigned i;
    int ecm, err = 0;
    v90mfax_cfg c;
    for (ecm = 0; ecm < 2; ecm++) for (i = 0; i < sizeof r / sizeof r[0]; i++) {
        side *a = side_new(pg, 1), *b = side_new(pg, 0);
        v90mfax_t *f, *g;
        v90mfax_status st;
        int16_t x[80], y[80];
        int t;
        v90mfax_cfg_default(&c); c.calling = 1; c.user = a;
        c.next_page = next_page; c.peek_page = peek_page; c.read = read_page; c.rewind = rewind_page;
        f = v90mfax_create(&c, NULL);
        v90mfax_cfg_default(&c); c.user = b; c.ecm = ecm; c.reserved[V90MFAX_CFG_MAX_RATE] = r[i].max;
        c.page_begin = page_begin; c.write = write_page; c.page_end = page_end;
        g = v90mfax_create(&c, &err);
        CHECK(g && err == V90MFAX_OK);
        memset(y, 0, sizeof y);
        for (t = 0; g && t < 100 * 90 && v90mfax_ended(f) == V90MFAX_RUNNING; t++) { v90mfax_run(f, y, x, 80); v90mfax_run(g, x, y, 80); }
        st.size = sizeof st; v90mfax_get_status(f, &st);
        CHECK_EQ_I(st.ended, V90MFAX_DONE); CHECK_EQ_I(st.pages, 1); CHECK_EQ_I(st.ecm, ecm);
        CHECK_EQ_I(st.bitrate, r[i].want); CHECK_EQ_I(b->ngood, 1);
        v90mfax_destroy(f); v90mfax_destroy(g); side_free(a); side_free(b);
    }
    v90mfax_cfg_default(&c); c.reserved[V90MFAX_CFG_MAX_RATE] = 2399; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
    c.reserved[V90MFAX_CFG_MAX_RATE] = -1; CHECK(!v90mfax_create(&c, NULL));
    /* Super G3 has no limit of its own yet */
    c.reserved[V90MFAX_CFG_MAX_RATE] = 14400; c.rates |= V90MFAX_V34; CHECK(!v90mfax_create(&c, NULL));
}

/* A page while its blocks are collected: what v90mfax_get_block shows is the
 * page's octets, from where v90mfax_cfg.write has got to, growing. A click makes a
 * frame wrong: it stops there until that frame comes again */
static void live_block(void)
{
    static const doc_page pg[1] = { { 1728, 1400, 8031, 7700, V90MFAX_MH } };
    int ecm;
    for (ecm = 0; ecm < 2; ecm++) {
        side *a = side_new(pg, 1), *b = side_new(pg, 0);
        v90mfax_cfg c;
        v90mfax_t *f, *g;
        v90mfax_status st;
        v90mfax_page p;
        const uint8_t *d;
        size_t n, was = 0;
        int16_t x[80], y[80];
        int t, i, got, steps = 0, wrong = 0, ahead = 0, seen = 0, still = 0, longest = 0, page_ms = 0;
        v90mfax_cfg_default(&c); c.calling = 1; c.user = a;
        c.next_page = next_page; c.peek_page = peek_page; c.read = read_page; c.rewind = rewind_page;
        f = v90mfax_create(&c, NULL);
        v90mfax_cfg_default(&c); c.user = b; c.ecm = ecm;
        c.page_begin = page_begin; c.write = write_page; c.page_end = page_end;
        g = v90mfax_create(&c, NULL);
        memset(y, 0, sizeof y); st.size = sizeof st;
        for (t = 0; t < 100 * 200 && v90mfax_ended(f) == V90MFAX_RUNNING; t++) {
            v90mfax_run(f, y, x, 80);
            if (ecm && page_ms >= 5000 && page_ms < 5030) for (i = 0; i < 80; i++) x[i] = (int16_t)((i * 7919) % 6000 - 3000);
            v90mfax_run(g, x, y, 80);
            CHECK_EQ_I(v90mfax_get_status(g, &st), V90MFAX_OK);
            if (st.reserved[V90MFAX_ST_PHASE] == V90MFAX_PH_PAGE) page_ms += 10;
            if (st.reserved[V90MFAX_ST_PHASE] >= 1 && st.reserved[V90MFAX_ST_PHASE] <= 4) seen |= 1 << st.reserved[V90MFAX_ST_PHASE];
            else wrong++;
            d = NULL; n = 0;
            got = v90mfax_get_block(g, &p, &d, &n);
            if (!got) { was = 0; still = 0; continue; }
            if (p.width != 1728 || p.yres != 7700 || p.coding != V90MFAX_MH || !n) wrong++;
            if (a->nkeep[0] < b->ngot[0] || memcmp(d, a->keep[0] + b->ngot[0], n < (size_t)(a->nkeep[0] - b->ngot[0]) ? n : (size_t)(a->nkeep[0] - b->ngot[0]))) wrong++;
            if (n < was) wrong++;
            if (n > was) { steps++; still = 0; } else if (++still > longest) longest = still;
            if (n > 1000 && !b->begun) ahead = 1;
            was = n;
        }
        CHECK_EQ_I(v90mfax_ended(f), V90MFAX_DONE); CHECK_EQ_I(b->ngood, 1); CHECK_EQ_I(wrong, 0);
        printf("  the block collected, ecm %d: %d steps, frames %d good, %d bad\n", ecm, steps, st.reserved[V90MFAX_ST_FRAMES], st.reserved[V90MFAX_ST_BAD_FRAMES]);
        CHECK_EQ_I(seen, 1 << V90MFAX_PH_SETUP | 1 << V90MFAX_PH_TRAIN | 1 << V90MFAX_PH_PAGE | 1 << V90MFAX_PH_BETWEEN);
        if (ecm) {
            CHECK(steps > 50); CHECK(ahead); CHECK(longest > 200);
            CHECK(st.reserved[V90MFAX_ST_FRAMES] >= a->nkeep[0] / 256); CHECK(st.reserved[V90MFAX_ST_BAD_FRAMES] > 0);
        } else { CHECK_EQ_I(steps, 0); CHECK_EQ_I(st.reserved[V90MFAX_ST_FRAMES], 0); CHECK_EQ_I(st.reserved[V90MFAX_ST_BAD_FRAMES], 0); }
        CHECK(!v90mfax_get_block(g, &p, &d, &n));
        v90mfax_get_status(f, &st); CHECK_EQ_I(st.reserved[V90MFAX_ST_PHASE], 0);      /* the sending side */
        v90mfax_destroy(f); v90mfax_destroy(g); side_free(a); side_free(b);
    }
    { v90mfax_page p; const uint8_t *d; size_t n; CHECK(!v90mfax_get_block(NULL, &p, &d, &n)); }
}

/* What the receiver tells of a call over a line: the same as the frames were,
 * times in order, the page's level and SNR; and the rows while a page comes */
static struct { int n, tx[256], type[256], fcf[256], value[256], rate[256], mod[256], snr[256], level[256]; unsigned long ms[256]; v90mfax_caps dcs, dis; char wrong; } ev;
static void on_event(void *u, const v90mfax_event *e)
{
    int i = ev.n;
    (void)u;
    if (e->size != sizeof *e || (e->fif == NULL) != (e->fif_len == 0) || i >= 256 || (i && e->ms < ev.ms[i-1])) { ev.wrong = 1; return; }
    ev.tx[i] = e->tx; ev.type[i] = e->type; ev.fcf[i] = e->fcf; ev.value[i] = e->value; ev.ms[i] = e->ms;
    ev.rate[i] = e->bitrate; ev.mod[i] = e->modulation; ev.snr[i] = e->snr_db10; ev.level[i] = e->rx_level;
    if (e->type == V90MFAX_EV_FRAME && e->fcf == 0xC1) { ev.dcs.size = sizeof ev.dcs; CHECK_EQ_I(v90mfax_read_caps(&ev.dcs, e->fif, e->fif_len, 1), V90MFAX_OK); }
    if (e->type == V90MFAX_EV_FRAME && e->fcf == 0x01 && e->tx) { ev.dis.size = sizeof ev.dis; CHECK_EQ_I(v90mfax_read_caps(&ev.dis, e->fif, e->fif_len, 0), V90MFAX_OK); }
    ev.n++;
}
static int ev_count(int type, int tx, int fcf)
{
    int i, n = 0;
    for (i = 0; i < ev.n; i++) n += ev.type[i] == type && ev.tx[i] == tx && ev.fcf[i] == fcf;
    return n;
}
static void events(void)
{
    static const doc_page pg[2] = { { 1728, 300, 8031, 3850, V90MFAX_MR }, { 1728, 200, 8031, 3850, V90MFAX_MR } };
    int ecm;
    for (ecm = 0; ecm < 2; ecm++) {
        side *a = side_new(pg, 2), *b = side_new(pg, 0);
        v90mfax_cfg c;
        v90mfax_t *f, *g;
        v90mfax_status st;
        int16_t x[80], y[80];
        int t, i, was = 0, grew = 0;
        memset(&ev, 0, sizeof ev);
        v90mfax_cfg_default(&c); c.calling = 1; c.user = a; strcpy(c.id, "123");
        c.next_page = next_page; c.peek_page = peek_page; c.read = read_page; c.rewind = rewind_page;
        f = v90mfax_create(&c, NULL);
        v90mfax_cfg_default(&c); c.user = b; c.ecm = ecm; c.reserved[V90MFAX_CFG_MAX_RATE] = 9600;
        c.page_begin = page_begin; c.write = write_page; c.page_end = page_end;
        g = v90mfax_create(&c, NULL);
        CHECK_EQ_I(v90mfax_on_event(g, on_event), V90MFAX_OK);
        memset(y, 0, sizeof y); st.size = sizeof st;
        for (t = 0; t < 100 * 120 && v90mfax_ended(f) == V90MFAX_RUNNING; t++) {
            v90mfax_run(f, y, x, 80); v90mfax_run(g, x, y, 80);
            v90mfax_get_status(g, &st);
            if (st.reserved[V90MFAX_ST_ROWS] > was) grew++;
            was = st.reserved[V90MFAX_ST_ROWS];
            CHECK_EQ_I(st.reserved[V90MFAX_ST_BAD_ROWS], 0);
        }
        CHECK_EQ_I(v90mfax_ended(f), V90MFAX_DONE); CHECK_EQ_I(ev.wrong, 0);
        printf("  events, ecm %d: %d\n", ecm, ev.n);
        CHECK_EQ_I(ev.type[0], V90MFAX_EV_TONE); CHECK_EQ_I(ev.value[0], 2100);
        CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 1, 0x01), 1); CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 0, 0xC2), 1);
        CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 0, 0xC1), 1); CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 1, 0x21), 1);
        CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 0, ecm ? 0xFD : 0xF2), ecm ? 2 : 1); CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 1, 0x31), 2);
        CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 0, 0xDF), 1); CHECK_EQ_I(ev.fcf[ev.n-1], 0xDF);
        CHECK_EQ_I(ev_count(V90MFAX_EV_BAD_FRAME, 0, 0) + ev_count(V90MFAX_EV_TIMEOUT, 0, 0), 0);
        CHECK_EQ_I(ev.dis.rates, V90MFAX_V27TER | V90MFAX_V29); CHECK_EQ_I(ev.dis.bitrate, 9600); CHECK_EQ_I(ev.dis.ecm, ecm);
        CHECK_EQ_I(ev.dcs.rates, V90MFAX_V29); CHECK_EQ_I(ev.dcs.bitrate, 9600); CHECK_EQ_I(ev.dcs.ecm_frame, ecm ? 256 : 0);
        CHECK_EQ_I(ev.dcs.resolutions, V90MFAX_RES_STD); CHECK_EQ_I(ev.dcs.width, 1728);
        if (ecm) CHECK_EQ_I(grew, 0); else CHECK(grew > 100);
        for (i = 0, t = 0; i < ev.n; i++) {
            if (ev.type[i] == V90MFAX_EV_TCF) CHECK(ev.value[i] > 1400 && ev.value[i] < 1600);
            if (ev.type[i] == V90MFAX_EV_SIGNAL) { t++; CHECK_EQ_I(ev.value[i], t & 1); CHECK_EQ_I(ev.rate[i], 9600); CHECK_EQ_I(ev.mod[i], V90MFAX_V29); }
            if (ev.type[i] == V90MFAX_EV_TCF || (ev.type[i] == V90MFAX_EV_SIGNAL && !ev.value[i])) CHECK(ev.snr[i] > 250 && ev.level[i] > 1500 && ev.level[i] < 6000);
            else CHECK(ev.snr[i] == -1 && ev.level[i] == -1);
        }
        CHECK_EQ_I(t, 4);
        v90mfax_destroy(f); v90mfax_destroy(g); side_free(a); side_free(b);
    }
    {
        static const unsigned char d[3] = { 0, 0x06, 0 };
        v90mfax_caps k;
        CHECK_EQ_I(v90mfax_on_event(NULL, on_event), V90MFAX_EINVAL);
        k.size = sizeof k; CHECK_EQ_I(v90mfax_read_caps(&k, d, 2, 1), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_read_caps(&k, NULL, 3, 1), V90MFAX_EINVAL);
        k.size = 4; CHECK_EQ_I(v90mfax_read_caps(&k, d, 3, 1), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_read_caps(NULL, d, 3, 1), V90MFAX_EINVAL);
    }
}

/* Two pages at V.27ter 2400 without error correction, from a sender whose
 * carrier goes off 15 ms before the last bit. Its samples wait 100 ms in late[],
 * so that the end of a page's signal is known before it is on the line */
static void carrier_off_early(void)
{
    static const doc_page pg[2] = { { 1728, 400, 8031, 3850, V90MFAX_MH }, { 1728, 400, 8031, 3850, V90MFAX_MH } };
    enum { LATE = 800, ONES = 80, EARLY = 120, PAGE = 4 * 8000 };   /* ONES: V.27ter's 10 ms of ones after the data */
    static int16_t late[LATE + 80];
    side *a = side_new(pg, 2), *b = side_new(pg, 0);
    v90mfax_cfg c;
    v90mfax_t *f, *g;
    int16_t y[80];
    int t, i, quiet = 0, cut = 0;
    long sound = 0;
    memset(&ev, 0, sizeof ev); memset(y, 0, sizeof y); memset(late, 0, sizeof late);
    v90mfax_cfg_default(&c); c.calling = 1; c.user = a; strcpy(c.id, "123");
    c.next_page = next_page; c.peek_page = peek_page; c.read = read_page; c.rewind = rewind_page;
    f = v90mfax_create(&c, NULL);
    v90mfax_cfg_default(&c); c.user = b; c.ecm = 0; c.reserved[V90MFAX_CFG_MAX_RATE] = 2400;
    c.page_begin = page_begin; c.write = write_page; c.page_end = page_end;
    g = v90mfax_create(&c, NULL);
    CHECK_EQ_I(v90mfax_on_event(g, on_event), V90MFAX_OK);
    for (t = 0; t < 100 * 240 && v90mfax_ended(f) == V90MFAX_RUNNING; t++) {
        memmove(late, late + 80, LATE * sizeof *late);
        v90mfax_run(f, y, late + LATE, 80);
        for (i = 0; i < 80; i++) {
            quiet = late[LATE + i] ? 0 : quiet + 1;
            sound++;
            if (quiet != 20) continue;      /* 2.5 ms of zeros: the signal is over */
            if (sound > PAGE) { memset(late + LATE + i - 20 - ONES - EARLY, 0, (ONES + EARLY) * sizeof *late); cut++; }
            sound = 0;
        }
        v90mfax_run(g, late, y, 80);
    }
    CHECK_EQ_I(v90mfax_ended(f), V90MFAX_DONE); CHECK_EQ_I(cut, 2); CHECK_EQ_I(b->ngood, 2); CHECK_EQ_I(b->begun, 2);
    printf("  carrier off early: rows %ld and %ld, bad %ld and %ld\n", b->rows[0], b->rows[1], b->bad[0], b->bad[1]);
    for (i = 0; i < 2; i++) CHECK(b->rows[i] == 400 && !b->bad[i]);
    CHECK_EQ_I(ev_count(V90MFAX_EV_NO_RTC, 0, 0), 2); CHECK_EQ_I(ev_count(V90MFAX_EV_FRAME, 1, 0x31), 2);
    v90mfax_destroy(f); v90mfax_destroy(g); side_free(a); side_free(b);
}

/* the decoder in the program's own memory, twice in the same */
static void own_decoder(void)
{
    static const doc_page pg = { 1728, 60, 8031, 3850, V90MFAX_MMR };
    uint8_t row[ROWOCT], out[V90MFAX_ROW_MAX];
    v90mfax_enc_t *e = v90mfax_enc_create(V90MFAX_MMR, 1728, 3850);
    v90mfax_dec_t *d = malloc(v90mfax_dec_size());
    int turn, y;
    for (turn = 0; turn < 2; turn++) {
        rowcheck r;
        long bad = -1;
        r.pg = &pg; r.n = 0; r.y = 0; r.wrong = 0;
        CHECK_EQ_I(v90mfax_dec_init(d, V90MFAX_MMR, 1728, row_fn, &r), V90MFAX_OK);
        for (y = 0; y < pg.rows; y++) {
            draw(row, 1728, 0, y, 3850);
            v90mfax_dec_write(d, out, (size_t)v90mfax_enc_row(e, row, out, sizeof out));
        }
        CHECK_EQ_I(v90mfax_dec_write(d, out, (size_t)v90mfax_enc_end(e, out, sizeof out)), 1);
        CHECK_EQ_I(v90mfax_dec_end(d, &bad), pg.rows); CHECK_EQ_I(bad, 0); CHECK_EQ_I(r.wrong, 0);
    }
    CHECK_EQ_I(v90mfax_dec_init(NULL, V90MFAX_MH, 1728, row_fn, NULL), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_dec_init(d, V90MFAX_JBIG, 1728, row_fn, NULL), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_dec_init(d, V90MFAX_MH, V90MFAX_MAX_WIDTH + 1, row_fn, NULL), V90MFAX_EINVAL);
    free(d); v90mfax_enc_destroy(e);
}

/* the coder in the program's own memory, twice in the same: what _create's
 * gives, also after a page that was left in the middle */
static void own_coder(void)
{
    static const int cod[3] = { V90MFAX_MH, V90MFAX_MR, V90MFAX_MMR };
    uint8_t row[ROWOCT], a[V90MFAX_ROW_MAX], b[V90MFAX_ROW_MAX];
    v90mfax_enc_t *o = malloc(v90mfax_enc_size());
    int c, y, yres, n;
    for (c = 0; c < 6; c++) {
        v90mfax_enc_t *e = v90mfax_enc_create(cod[c % 3], 1728, yres = c < 3 ? 3850 : 7700);
        int differ = 0;
        CHECK_EQ_I(v90mfax_enc_init(o, cod[c % 3], 1728, yres), V90MFAX_OK);
        for (y = 0; y < 60; y++) {
            draw(row, 1728, 0, y, yres);
            n = v90mfax_enc_row(e, row, a, sizeof a);
            if (v90mfax_enc_row(o, row, b, sizeof b) != n || n < 0 || memcmp(a, b, (size_t)n)) differ++;
        }
        if (c % 2) {
            n = v90mfax_enc_end(e, a, sizeof a);
            if (v90mfax_enc_end(o, b, sizeof b) != n || n <= 0 || memcmp(a, b, (size_t)n)) differ++;
        }
        CHECK_EQ_I(differ, 0);
        v90mfax_enc_destroy(e);
    }
    CHECK_EQ_I(v90mfax_enc_init(NULL, V90MFAX_MH, 1728, 3850), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_enc_init(o, V90MFAX_JBIG, 1728, 3850), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_enc_init(o, V90MFAX_MH, V90MFAX_MAX_WIDTH + 1, 3850), V90MFAX_EINVAL);
    free(o);
}

/* a page with damaged rows, coded again from what the decoder hands on: as
 * many rows, and none of them bad */
typedef struct { v90mfax_enc_t *e; uint8_t *out; size_t n, room; int bad; } again_t;
static void again_row(void *user, const uint8_t *row, int bad)
{
    again_t *g = (again_t *)user;
    int n = v90mfax_enc_row(g->e, row, g->out + g->n, g->room - g->n);
    if (n > 0) g->n += (size_t)n;
    g->bad += bad != 0;
}
static void drop_row(void *user, const uint8_t *row, int bad) { (void)user; (void)row; (void)bad; }
static void coded_again(void)
{
    static uint8_t page[60 * V90MFAX_ROW_MAX], out[60 * V90MFAX_ROW_MAX];
    uint8_t row[ROWOCT];
    size_t at[61], n = 0;
    v90mfax_enc_t *e = malloc(v90mfax_enc_size());
    v90mfax_dec_t *d = malloc(v90mfax_dec_size());
    again_t g;
    long rows, bad = -1, bad2 = -1;
    int y;
    CHECK_EQ_I(v90mfax_enc_init(e, V90MFAX_MH, 1728, 3850), V90MFAX_OK);
    for (y = 0; y < 60; y++) {
        at[y] = n; draw(row, 1728, 0, y, 3850);
        n += (size_t)v90mfax_enc_row(e, row, page + n, sizeof page - n);
    }
    at[60] = n; n += (size_t)v90mfax_enc_end(e, page + n, sizeof page - n);
    for (y = 10; y < 60; y += 20) page[(at[y] + at[y + 1]) / 2] ^= 0x3C;
    g.e = e; g.out = out; g.n = 0; g.room = sizeof out; g.bad = 0;
    CHECK_EQ_I(v90mfax_enc_init(e, V90MFAX_MH, 1728, 3850), V90MFAX_OK);
    CHECK_EQ_I(v90mfax_dec_init(d, V90MFAX_MH, 1728, again_row, &g), V90MFAX_OK);
    CHECK_EQ_I(v90mfax_dec_write(d, page, n), 1);
    rows = v90mfax_dec_end(d, &bad); g.n += (size_t)v90mfax_enc_end(e, out + g.n, sizeof out - g.n);
    CHECK(bad > 0); CHECK_EQ_I(g.bad, bad);
    CHECK_EQ_I(v90mfax_dec_init(d, V90MFAX_MH, 1728, drop_row, NULL), V90MFAX_OK);
    CHECK_EQ_I(v90mfax_dec_write(d, out, g.n), 1);
    CHECK_EQ_I(v90mfax_dec_end(d, &bad2), rows); CHECK_EQ_I(bad2, 0);
    printf("  coded again: %ld rows, %ld bad before and %ld after\n", rows, bad, bad2);
    free(d); free(e);
}

static void args(void)
{
    v90mfax_cfg c;
    v90mfax_status st;
    int err = 0;
    v90mfax_cfg_default(&c); CHECK_EQ_I(c.size, sizeof c);
    c.size--; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
    v90mfax_cfg_default(&c); c.reserved[7] = 1; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
    v90mfax_cfg_default(&c); c.reserved_ptr[3] = &c; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.calling = 1; CHECK(!v90mfax_create(&c, NULL));       /* no pages to send */
    v90mfax_cfg_default(&c); c.rates = V90MFAX_V17; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.codings = 1u << V90MFAX_MMR; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.tx_level = 0; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.max_width = 1000; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); memset(c.id, '1', sizeof c.id); CHECK(!v90mfax_create(&c, NULL));
    /* JBIG and JPEG: with ecm, JPEG with 200 dots an inch, known kinds; V.34 with ecm */
    v90mfax_cfg_default(&c); CHECK_EQ_I(c.codings, 7); CHECK_EQ_I(c.rates, 7);
    v90mfax_cfg_default(&c); c.codings = 7 | 1u << V90MFAX_JBIG | 1u << V90MFAX_JPEG | V90MFAX_TAKES(0x7F);
    { v90mfax_t *f = v90mfax_create(&c, &err); CHECK(f && err == V90MFAX_OK); v90mfax_destroy(f); }
    c.ecm = 0; CHECK(!v90mfax_create(&c, NULL));
    c.ecm = 1; c.resolutions = V90MFAX_RES_300; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.codings = 7 | 1u << 5; CHECK(!v90mfax_create(&c, NULL));
    /* only what V90MFAX_TAKES is for; T.43 and T.44 with JPEG, T.44 with colour */
    c.codings = 7 | V90MFAX_TAKES(V90MFAX_K_ONEBIT); CHECK(!v90mfax_create(&c, NULL));
    c.codings = 7 | V90MFAX_TAKES(V90MFAX_K_MMR); CHECK(!v90mfax_create(&c, NULL));
    c.codings = 7 | 1u << 7; CHECK(!v90mfax_create(&c, NULL));
    c.codings = 7 | 1u << V90MFAX_T44 | V90MFAX_TAKES(V90MFAX_K_COLOUR); CHECK(!v90mfax_create(&c, NULL));
    c.codings |= 1u << V90MFAX_JPEG;
    { v90mfax_t *f = v90mfax_create(&c, &err); CHECK(f && err == V90MFAX_OK); v90mfax_destroy(f); }
    c.codings = 7 | 1u << V90MFAX_JPEG | 1u << V90MFAX_T44; CHECK(!v90mfax_create(&c, NULL));
    c.codings = 7 | 1u << V90MFAX_JPEG | 1u << V90MFAX_T43 | V90MFAX_TAKES(V90MFAX_K_PLANES | V90MFAX_K_LONG);
    { v90mfax_t *f = v90mfax_create(&c, &err); CHECK(f && err == V90MFAX_OK); v90mfax_destroy(f); }
    c.ecm = 0; CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.rates = 7 | V90MFAX_V34; c.ecm = 0; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
#ifdef V90MFAX_NO_V34
    c.ecm = 1; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
#endif
    v90mfax_cfg_default(&c); c.rates = 7 | 0x10; CHECK(!v90mfax_create(&c, NULL));
    CHECK(!v90mfax_create(NULL, NULL));
    CHECK_EQ_I(v90mfax_run(NULL, NULL, NULL, 0), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_get_status(NULL, &st), V90MFAX_EINVAL);
    v90mfax_stop(NULL); v90mfax_destroy(NULL);
    CHECK(!v90mfax_enc_create(3, 1728, F)); CHECK(!v90mfax_enc_create(V90MFAX_MH, V90MFAX_MAX_WIDTH + 1, F));
    CHECK(!v90mfax_dec_create(-1, 1728, NULL, NULL));
}

/* A page that is only octets, JBIG and on, over a line without faults. The
 * program has it as MMR too, when it is asked for that */
typedef struct {
    v90mfax_page page; int began, asked, at, as; long pos;
    int ngot, good, begun; v90mfax_page gp; uint8_t got[40000];
} raw_side;
static uint8_t raw_octet(long i, int coding) { uint32_t h = (uint32_t)(i + 1000003L * coding) * 2654435761u; return (uint8_t)(h >> 24); }
static int raw_next(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    raw_side *s = u;
    if (!want && s->began) return 0;
    s->began = 1; s->pos = 0;
    *p = s->page;
    if (want) { s->asked++; *p = *want; }
    s->as = p->coding;
    return 1;
}
static int raw_read(void *u, uint8_t *b, int max)
{
    raw_side *s = u;
    int n = 0;
    while (n < max && s->pos < 20000) b[n++] = raw_octet(s->pos++, s->as);
    return n;
}
static void raw_begin(void *u, const v90mfax_page *p) { raw_side *s = u; s->gp = *p; s->ngot = 0; s->begun++; }
static void raw_write(void *u, const uint8_t *b, int n)
{
    raw_side *s = u;
    if (s->ngot + n <= (int)sizeof s->got) memcpy(s->got + s->ngot, b, (size_t)n);
    s->ngot += n;
}
static void raw_end(void *u, int good, long rows, long bad) { raw_side *s = u; (void)bad; s->good += good; CHECK_EQ_I(rows, -1); }

static void colour(void)
{
    static const struct { int coding, kind; unsigned takes; int got, gkind; } r[] = {
        { V90MFAX_JPEG, V90MFAX_K_COLOUR | V90MFAX_K_TABLES, 1u << V90MFAX_JPEG | V90MFAX_TAKES(V90MFAX_K_COLOUR), V90MFAX_JPEG, V90MFAX_K_COLOUR | V90MFAX_K_TABLES },
        { V90MFAX_JPEG, V90MFAX_K_COLOUR, 1u << V90MFAX_JPEG, V90MFAX_JPEG, 0 },
        { V90MFAX_JBIG, 0, 1u << V90MFAX_JBIG, V90MFAX_JBIG, 0 },
        { V90MFAX_JPEG, V90MFAX_K_COLOUR, 0, V90MFAX_MMR, 0 },          /* a program that asks for nothing new */
        { V90MFAX_T43, V90MFAX_K_COLOUR, 1u << V90MFAX_JPEG | 1u << V90MFAX_T43 | V90MFAX_TAKES(V90MFAX_K_COLOUR), V90MFAX_T43, V90MFAX_K_COLOUR },
        { V90MFAX_T44, V90MFAX_K_COLOUR | V90MFAX_K_MMR | V90MFAX_K_T43 | V90MFAX_K_LOW100,
          1u << V90MFAX_JPEG | 1u << V90MFAX_T43 | 1u << V90MFAX_T44 | V90MFAX_TAKES(V90MFAX_K_COLOUR), V90MFAX_T44, V90MFAX_K_COLOUR | V90MFAX_K_MMR | V90MFAX_K_T43 },
        { V90MFAX_T44, V90MFAX_K_COLOUR | V90MFAX_K_MMR, 0, V90MFAX_MMR, 0 },
    };
    unsigned k;
    for (k = 0; k < sizeof r / sizeof *r; k++) {
        raw_side *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
        v90mfax_cfg ca, cb;
        v90mfax_t *fa, *fb;
        int16_t x[160] = { 0 }, y[160] = { 0 };
        long t, i, wrong = 0;
        v90mfax_cfg_default(&ca); v90mfax_cfg_default(&cb);
        ca.calling = 1; ca.user = a; cb.user = b;
        ca.next_page = raw_next; ca.read = raw_read;
        cb.page_begin = raw_begin; cb.write = raw_write; cb.page_end = raw_end;
        cb.codings |= r[k].takes;
        a->page.width = 1728; a->page.xres = a->page.yres = 7874; a->page.coding = r[k].coding;
        a->page.reserved[V90MFAX_PAGE_KIND] = r[k].kind;
        fa = v90mfax_create(&ca, NULL); fb = v90mfax_create(&cb, NULL);
        CHECK(fa && fb);
        for (t = 0; t < 50 * 120 && v90mfax_ended(fa) == V90MFAX_RUNNING; t++) {
            int16_t z[160];
            v90mfax_run(fa, y, z, 160); v90mfax_run(fb, x, y, 160);
            memcpy(x, z, sizeof x);
        }
        for (; t < 50 * 130 && v90mfax_ended(fb) == V90MFAX_RUNNING; t++) { memset(x, 0, sizeof x); v90mfax_run(fb, x, y, 160); }
        printf("  a page of coding %d kind 0x%02x arrives as %d kind 0x%02x, asked %d times\n", r[k].coding, (unsigned)r[k].kind, b->gp.coding, (unsigned)b->gp.reserved[0], a->asked);
        CHECK_EQ_I(v90mfax_ended(fa), V90MFAX_DONE); CHECK_EQ_I(v90mfax_ended(fb), V90MFAX_DONE);
        CHECK_EQ_I(b->good, 1); CHECK_EQ_I(b->begun, 1);
        CHECK_EQ_I(b->gp.coding, r[k].got); CHECK_EQ_I(b->gp.reserved[V90MFAX_PAGE_KIND], r[k].gkind);
        CHECK_EQ_I(a->asked, r[k].got != r[k].coding || r[k].gkind != r[k].kind);
        CHECK(b->ngot >= 20000 && b->ngot < 20256);
        for (i = 0; i < 20000 && i < b->ngot; i++) wrong += b->got[i] != raw_octet(i, r[k].got);
        CHECK_EQ_I(wrong, 0);
        v90mfax_destroy(fa); v90mfax_destroy(fb); free(a); free(b);
    }
}

/* ---- the coders of the other pages ---- */

typedef struct { uint8_t *b; size_t n, room; } octs;
static void put_octs(void *u, const uint8_t *d, size_t n)
{
    octs *o = u;
    if (o->n + n > o->room) { o->room = 2 * o->room + n; o->b = realloc(o->b, o->room); }
    memcpy(o->b + o->n, d, n);
    o->n += n;
}
/* a picture: soft slopes of all colours, and black letters on white */
static void paint(uint8_t *row, int width, int y, int rgb)
{
    int x;
    for (x = 0; x < width; x++) {
        int c[3];
        if (y % 64 < 16) c[0] = c[1] = c[2] = (x / 12 * 7 + y / 6) % 5 == 0 ? 0 : 255;
        else { c[0] = x * 255 / width; c[1] = 255 - (x + 2 * y) % 512 / 2; c[2] = 60 + y % 128; if (c[1] < 0) c[1] = 0; }
        if (rgb) { row[3*x] = (uint8_t)c[0]; row[3*x+1] = (uint8_t)c[1]; row[3*x+2] = (uint8_t)c[2]; }
        else row[x] = (uint8_t)((77 * c[0] + 150 * c[1] + 29 * c[2]) >> 8);
    }
}
typedef struct { int width, kind, jbig; long rows, off; unsigned sum; double diff; } pic_check;
static void pic_row_fn(void *u, const uint8_t *row, int bad)
{
    pic_check *c = u;
    static uint8_t want[3 * V90MFAX_MAX_WIDTH];
    int i, n = c->jbig ? (c->width + 7) / 8 : c->width * (c->kind & V90MFAX_K_COLOUR ? 3 : 1);
    if (c->jbig) draw(want, c->width, 1, (int)c->rows, F); else paint(want, c->width, (int)c->rows, c->kind & V90MFAX_K_COLOUR);
    c->off += bad;
    if (c->kind & V90MFAX_K_ONEBIT) for (i = 0; i < n; i++) want[i] = want[i] & 128 ? 255 : 0;
    for (i = 0; i < n; i++) { c->diff += abs(row[i] - want[i]); c->off += row[i] != want[i]; c->sum += row[i]; }
    c->rows++;
}
static v90mfax_page pic_page(int coding, int width, int res, int kind)
{
    v90mfax_page p;
    memset(&p, 0, sizeof p);
    p.coding = coding; p.width = width; p.xres = p.yres = res;
    p.reserved[V90MFAX_PAGE_KIND] = kind;
    return p;
}
static octs pic_code(const v90mfax_page *p, int rows, int told, int quality)
{
    static uint8_t row[3 * V90MFAX_MAX_WIDTH];
    octs o = { NULL, 0, 0 };
    v90mfax_pic_enc_t *e = v90mfax_pic_enc_create(p, told, quality, put_octs, &o);
    int y;
    CHECK(e != NULL);
    for (y = 0; e && y < rows; y++) {
        if (p->coding == V90MFAX_JBIG) draw(row, p->width, 1, y, F); else paint(row, p->width, y, p->reserved[0] & V90MFAX_K_COLOUR);
        CHECK_EQ_I(v90mfax_pic_enc_row(e, row), V90MFAX_OK);
    }
    CHECK_EQ_I(v90mfax_pic_enc_end(e), V90MFAX_OK);
    v90mfax_pic_enc_destroy(e);
    return o;
}
/* what the decoder says at the end; never anything but these three on the way */
static int pic_decode(const v90mfax_page *p, const uint8_t *b, size_t n, size_t piece, long max, pic_check *c)
{
    v90mfax_pic_dec_t *d = v90mfax_pic_dec_create(p, max, pic_row_fn, c);
    size_t at;
    long rows = -1;
    int r = 0, end;
    memset(c, 0, sizeof *c);
    c->width = p->width; c->kind = p->reserved[0]; c->jbig = p->coding == V90MFAX_JBIG;
    CHECK(d != NULL);
    for (at = 0; at < n; at += piece) {
        int was = r;
        r = v90mfax_pic_dec_write(d, b + at, n - at < piece ? n - at : piece);
        if ((r != 0 && r != 1 && r != V90MFAX_EDATA) || (was && r != was)) { CHECK(!"a decoder's answer"); break; }
    }
    end = v90mfax_pic_dec_end(d, &rows);
    if (rows != c->rows || c->rows > max || (r == 1) > (end == V90MFAX_OK) || (r < 0 && !end)) CHECK(!"a decoder's end");
    v90mfax_pic_dec_destroy(d);
    return end;
}

/* T.44's page of letters against draw()'s */
typedef struct { int y; long off; } text_page;
static void text_row(void *u, const uint8_t *row, int bad)
{
    static uint8_t bits[(V90MFAX_MAX_WIDTH + 7) / 8];
    text_page *t = u;
    int x;
    draw(bits, 1728, 1, t->y++, F);
    for (x = 0; x < 3 * 1728; x++) t->off += bad + (row[x] != (bits[x / 3 >> 3] >> (7 - (x / 3 & 7)) & 1 ? 0 : 255));
}

static void coder(void)
{
    static const struct { int coding, width, res, kind, rows; double off; } g[] = {
        { V90MFAX_JBIG, 1728, 7874, 0, 700, 0 }, { V90MFAX_JBIG, 4864, 7874, 0, 300, 0 }, { V90MFAX_JBIG, 1728, 7874, 0, 1, 0 },
        { V90MFAX_JPEG, 1728, 7874, 0, 300, 2.5 }, { V90MFAX_JPEG, 1728, 7874, V90MFAX_K_COLOUR, 300, 6 },
        { V90MFAX_JPEG, 1728, 7874, V90MFAX_K_COLOUR | V90MFAX_K_FULL | V90MFAX_K_TABLES, 301, 6 },
        { V90MFAX_JPEG, 864, 3937, V90MFAX_K_COLOUR | V90MFAX_K_12BIT, 97, 6 }, { V90MFAX_JPEG, 3648, 11811, V90MFAX_K_12BIT, 64, 2.5 },
        { V90MFAX_JPEG, 4864, 15748, V90MFAX_K_COLOUR | V90MFAX_K_FULL | V90MFAX_K_12BIT, 40, 6 }, { V90MFAX_JPEG, 1728, 7874, V90MFAX_K_COLOUR, 1, 6 },
        { V90MFAX_T43, 1728, 7874, 0, 300, 0.6 }, { V90MFAX_T43, 1728, 7874, V90MFAX_K_COLOUR, 300, 2 }, { V90MFAX_T43, 1728, 7874, V90MFAX_K_COLOUR, 1, 6 },
        { V90MFAX_T43, 1728, 7874, V90MFAX_K_COLOUR | V90MFAX_K_ONEBIT, 300, 0 }, { V90MFAX_T43, 4864, 15748, V90MFAX_K_COLOUR | V90MFAX_K_12BIT, 40, 1 },
        { V90MFAX_T43, 864, 3937, V90MFAX_K_PLANES | V90MFAX_K_12BIT, 300, 0.6 },
        { V90MFAX_T44, 1728, 7874, V90MFAX_K_COLOUR, 300, 6 }, { V90MFAX_T44, 1728, 7874, V90MFAX_K_COLOUR | V90MFAX_K_MMR, 1, 6 },
        { V90MFAX_T44, 1728, 7874, V90MFAX_K_COLOUR | V90MFAX_K_T43 | V90MFAX_K_JBIG, 513, 2 },
        { V90MFAX_T44, 1728, 7874, V90MFAX_K_COLOUR | V90MFAX_K_MMR | V90MFAX_K_LOW100, 511, 6 },
        { V90MFAX_T44, 2592, 11811, V90MFAX_K_COLOUR | V90MFAX_K_MR | V90MFAX_K_LOW100 | V90MFAX_K_12BIT, 100, 11 },     /* bands not of 3 rows: 4.8 is the least */
        { V90MFAX_T44, 4864, 15748, V90MFAX_K_COLOUR | V90MFAX_K_MMR | V90MFAX_K_LOW200 | V90MFAX_K_FULL, 41, 6 },
        { V90MFAX_T44, 864, 3937, V90MFAX_K_COLOUR | V90MFAX_K_MMR | V90MFAX_K_LONG, 300, 6 } };
    static uint8_t row[3 * V90MFAX_MAX_WIDTH];
    pic_check c;
    octs o = { NULL, 0, 0 };
    v90mfax_pic_enc_t *e;
    v90mfax_page p;
    unsigned k, i;
    long tries = 0, whole = 0;
    for (k = 0; k < sizeof g / sizeof *g; k++) for (i = 0; i < (g[k].kind & V90MFAX_K_PLANES ? 1u : 2u); i++) {
        const int n = g[k].width * (g[k].kind & V90MFAX_K_COLOUR ? 3 : 1);
        p = pic_page(g[k].coding, g[k].width, g[k].res, g[k].kind);
        o = pic_code(&p, g[k].rows, i ? 0 : g[k].rows, 75);     /* the height told, and not */
        CHECK_EQ_I(pic_decode(&p, o.b, o.n, i ? 1 : 1000, g[k].rows, &c), V90MFAX_OK);
        CHECK_EQ_I(c.rows, g[k].rows);
        if (c.jbig) CHECK_EQ_I(c.off, 0); else CHECK(c.diff / n / g[k].rows <= g[k].off);
        if (!i) printf("  coding %d kind 0x%02x, %d by %d: %lu octets, off by %.1f of 255\n", g[k].coding, (unsigned)g[k].kind, g[k].width, g[k].rows,
                       (unsigned long)o.n, c.jbig ? 0.0 : c.diff / n / g[k].rows);
        /* zeros after its end are nothing (T.4 E.6.1; the last frame's fill) */
        memset(row, 0, 300); put_octs(&o, row, 300);
        CHECK_EQ_I(pic_decode(&p, o.b, o.n, 77, 30000, &c), V90MFAX_OK); CHECK_EQ_I(c.rows, g[k].rows);
        /* a row more than is allowed; cut short; another page than was said */
        if (g[k].rows > 1) { CHECK_EQ_I(pic_decode(&p, o.b, o.n, 5000, g[k].rows - 1, &c), V90MFAX_EDATA); CHECK(c.rows < g[k].rows); }
        CHECK_EQ_I(pic_decode(&p, o.b, (o.n - 300) / 2, 5000, 30000, &c), V90MFAX_EDATA);
        CHECK_EQ_I(pic_decode(&p, o.b, 0, 1, 30000, &c), V90MFAX_EDATA);
        {
            v90mfax_page q = p;
            q.width = p.width == 1728 ? 1216 : 1728;
            CHECK_EQ_I(pic_decode(&q, o.b, o.n, 5000, 30000, &c), V90MFAX_EDATA); CHECK_EQ_I(c.rows, 0);
            q.width = V90MFAX_MAX_WIDTH - 1;
            CHECK_EQ_I(pic_decode(&q, o.b, o.n, 5000, 30000, &c), V90MFAX_EDATA); CHECK_EQ_I(c.rows, 0);
            if (p.coding == V90MFAX_JBIG) {     /* at the end of its 20 octets of header: two more can be 30000 rows to decode */
                v90mfax_pic_dec_t *d = v90mfax_pic_dec_create(&q, 30000, pic_row_fn, &c);
                CHECK_EQ_I(v90mfax_pic_dec_write(d, o.b, 20), V90MFAX_EDATA);
                v90mfax_pic_dec_destroy(d);
            }
            q = p; q.reserved[0] ^= V90MFAX_K_COLOUR;
            if (p.coding == V90MFAX_JPEG || p.coding == V90MFAX_T43) { CHECK_EQ_I(pic_decode(&q, o.b, o.n, 5000, 30000, &c), V90MFAX_EDATA); CHECK_EQ_I(c.rows, 0); }
            q = p; q.coding = p.coding == V90MFAX_T44 ? V90MFAX_JBIG : p.coding + 1;
            CHECK_EQ_I(pic_decode(&q, o.b, o.n, 5000, 30000, &c), V90MFAX_EDATA); CHECK_EQ_I(c.rows, 0);
        }
        free(o.b);
    }
    /* T.44: a page of letters takes about what it does in black and white, and nothing is lost */
    {
        static uint8_t bits[(V90MFAX_MAX_WIDTH + 7) / 8];
        size_t mmr = 0;
        int y, x;
        long off = 0;
        v90mfax_enc_t *t = v90mfax_enc_create(V90MFAX_MMR, 1728, F);
        v90mfax_pic_dec_t *d;
        text_page tp;
        memset(&o, 0, sizeof o);
        p = pic_page(V90MFAX_T44, 1728, 7874, V90MFAX_K_COLOUR | V90MFAX_K_MMR);
        e = v90mfax_pic_enc_create(&p, 0, 75, put_octs, &o);
        CHECK(t && e);
        for (y = 0; y < 800; y++) {
            static uint8_t out[V90MFAX_ROW_MAX];
            draw(bits, 1728, 1, y, F);
            mmr += (size_t)v90mfax_enc_row(t, bits, out, sizeof out);
            for (x = 0; x < 1728; x++) memset(row + 3 * x, bits[x >> 3] >> (7 - (x & 7)) & 1 ? 0 : 255, 3);
            CHECK_EQ_I(v90mfax_pic_enc_row(e, row), V90MFAX_OK);
        }
        CHECK_EQ_I(v90mfax_pic_enc_end(e), V90MFAX_OK);
        memset(&tp, 0, sizeof tp);
        d = v90mfax_pic_dec_create(&p, 800, text_row, &tp);
        CHECK_EQ_I(v90mfax_pic_dec_write(d, o.b, o.n), 1);
        CHECK_EQ_I(v90mfax_pic_dec_end(d, &off), V90MFAX_OK); CHECK_EQ_I(off, 800); CHECK_EQ_I(tp.off, 0);
        printf("  letters only, 800 rows: %lu octets in T.44, %lu in MMR\n", (unsigned long)o.n, (unsigned long)mmr);
        CHECK(o.n < mmr + 1500);
        v90mfax_pic_dec_destroy(d); v90mfax_pic_enc_destroy(e); v90mfax_enc_destroy(t); free(o.b);
    }
    /* damage: octets changed, cut out, put in; and nothing but noise */
    for (k = 0; k < 7; k++) {
        static const struct { int coding, kind; } dk[] = { { V90MFAX_JBIG, 0 }, { V90MFAX_JPEG, 0 }, { V90MFAX_JPEG, V90MFAX_K_COLOUR },
            { V90MFAX_JPEG, V90MFAX_K_COLOUR | V90MFAX_K_12BIT }, { V90MFAX_T43, V90MFAX_K_COLOUR }, { V90MFAX_T44, V90MFAX_K_COLOUR | V90MFAX_K_MMR },
            { V90MFAX_T44, V90MFAX_K_COLOUR | V90MFAX_K_JBIG | V90MFAX_K_T43 | V90MFAX_K_LOW100 } };
        const uint32_t seed = 12345 + k;
        uint32_t h = seed;
        octs d;
        int n;
        p = pic_page(dk[k].coding, 1728, 7874, dk[k].kind);
        o = pic_code(&p, 48, k & 1 ? 0 : 48, 50);
        d.room = o.n + 64; d.b = malloc(d.room);
#ifdef TEST_SHORT
        for (n = 0; n < 60; n++) {
#else
        for (n = 0; n < 1500; n++) {
#endif
            int m;
#define RND(x) (h = h * 1103515245u + 12345u, (h >> 8) % (uint32_t)(x))
            memcpy(d.b, o.b, d.n = o.n);
            for (m = (int)RND(4); m >= 0; m--) {
                size_t at = RND(2) ? RND(d.n) : RND(d.n < 700 ? d.n : 700);      /* the headers more often */
                switch (RND(4)) {
                case 0: d.b[at] = (uint8_t)RND(256); break;
                case 1: d.b[at] ^= (uint8_t)(1u << RND(8)); break;
                case 2: memmove(d.b + at, d.b + at + 1, d.n - at - 1); if (d.n > 2) d.n--; break;
                default: if (d.n < d.room) { memmove(d.b + at + 1, d.b + at, d.n - at); d.b[at] = (uint8_t)(RND(2) ? 255 : RND(256)); d.n++; }
                }
            }
            if (n % 10 == 0) for (m = 20; m < (int)d.n; m++) d.b[m] = (uint8_t)RND(256);
            whole += pic_decode(&p, d.b, d.n, 1 + RND(3000), 100, &c) == V90MFAX_OK;
            tries++;
            CHECK(c.rows <= 100);
        }
        free(o.b); free(d.b);
    }
    printf("  %ld damaged pages: %ld passed for whole ones, none for longer than allowed\n", tries, whole);
    /* a few octets that say four thousand million white rows, and one stripe */
    {
        static const uint8_t bomb[] = { 0, 0, 1, 0, 0, 0, 6, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 32, 0, 0, 8, 0, 0, 0xFF, 2 };
        uint8_t b[sizeof bomb];
        long most = 0;
        p = pic_page(V90MFAX_JBIG, 1728, 7874, V90MFAX_K_L0);
        for (k = 0; k < 64; k++) {
            memcpy(b, bomb, sizeof b);
            if (k & 1) b[8] = b[9] = b[10] = 0;         /* 255 rows, no more */
            if (k & 2) b[12] = b[13] = b[14] = 0;
            b[18] = (uint8_t)(k & 4 ? 32 : 0);          /* VLENGTH */
            b[19] = (uint8_t)(k & 8 ? 8 : 0x48);
            b[20] = (uint8_t)(k & 16 ? 0x80 : 0); b[21] = (uint8_t)(k & 32 ? 0 : 0x55);
            pic_decode(&p, b, sizeof b, sizeof b, 5000, &c);
            CHECK(c.rows <= 5000);
            if (c.rows > most) most = c.rows;
        }
        printf("  24 octets of JBIG for as many rows as there may be: %ld at most with a limit of 5000\n", most);
    }
    /* what cannot be had */
    p = pic_page(V90MFAX_JPEG, 1728, 7874, 0);
    memset(&o, 0, sizeof o);
#define NONE(q, rows, quality) CHECK(!v90mfax_pic_enc_create(q, rows, quality, put_octs, &o))
    NONE(NULL, 10, 75); NONE(&p, -1, 75); NONE(&p, 65536, 75); NONE(&p, 10, 0); NONE(&p, 10, 101);
    CHECK(!v90mfax_pic_enc_create(&p, 10, 75, NULL, NULL));
    CHECK(!v90mfax_pic_dec_create(&p, 0, NULL, NULL)); CHECK(!v90mfax_pic_dec_create(NULL, 10, NULL, NULL));
    p.reserved[0] = V90MFAX_K_ILLUM; NONE(&p, 10, 75); p.reserved[0] = V90MFAX_K_GAMUT; NONE(&p, 10, 75); p.reserved[0] = 0;
    p.yres = 3850; NONE(&p, 10, 75); p.yres = 7874;
    p.width = V90MFAX_MAX_WIDTH + 1; NONE(&p, 10, 75); CHECK(!v90mfax_pic_dec_create(&p, 10, NULL, NULL)); p.width = 0; NONE(&p, 10, 75); p.width = 1728;
    p.coding = V90MFAX_MMR; NONE(&p, 10, 75); CHECK(!v90mfax_pic_dec_create(&p, 10, NULL, NULL));
    p.coding = V90MFAX_JBIG; p.reserved[0] = V90MFAX_K_L0; NONE(&p, 10, 75);
    p.coding = V90MFAX_T43; p.reserved[0] = V90MFAX_K_PLANES; NONE(&p, 0, 75); p.reserved[0] = V90MFAX_K_ILLUM; NONE(&p, 10, 75);
    p.reserved[0] = V90MFAX_K_COLOUR; p.yres = 3850; NONE(&p, 10, 75); p.yres = 7874;
    p.coding = V90MFAX_T44; NONE(&p, 10, 0); p.reserved[0] = V90MFAX_K_COLOUR | V90MFAX_K_GAMUT; NONE(&p, 10, 75);
    p.coding = V90MFAX_T44 + 1; p.reserved[0] = 0; NONE(&p, 10, 75); CHECK(!v90mfax_pic_dec_create(&p, 10, NULL, NULL));
    CHECK_EQ_I(o.n, 0);
    /* rows too few, too many, none */
    for (k = 0; k < 4; k++) {
        p = pic_page(V90MFAX_JBIG + (int)k, 1728, 7874, k == 3 ? V90MFAX_K_COLOUR : 0);
        memset(row, 255, sizeof row);
        e = v90mfax_pic_enc_create(&p, 2, 75, put_octs, &o);
        CHECK_EQ_I(v90mfax_pic_enc_row(e, NULL), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_pic_enc_row(e, row), V90MFAX_OK);
        CHECK_EQ_I(v90mfax_pic_enc_end(e), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_pic_enc_row(e, row), V90MFAX_OK);
        CHECK_EQ_I(v90mfax_pic_enc_row(e, row), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_pic_enc_end(e), V90MFAX_OK);
        v90mfax_pic_enc_destroy(e);
        e = v90mfax_pic_enc_create(&p, 0, 75, put_octs, &o);
        CHECK_EQ_I(v90mfax_pic_enc_end(e), V90MFAX_EINVAL);
        v90mfax_pic_enc_destroy(e);
    }
    free(o.b);
    CHECK_EQ_I(v90mfax_pic_enc_row(NULL, row), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_pic_enc_end(NULL), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_pic_dec_write(NULL, row, 1), V90MFAX_EINVAL); CHECK_EQ_I(v90mfax_pic_dec_end(NULL, NULL), V90MFAX_EINVAL);
    v90mfax_pic_enc_destroy(NULL); v90mfax_pic_dec_destroy(NULL);
}

/* ---- whole calls of examples/fax_pipe.c with itself, without a line ---- */

static char here[700];                  /* this program's path: its files go beside it */
static void beside(char *name, size_t n, const char *what) { snprintf(name, n, "%s-%s", here, what); }

/* a P4, P5 or P6 file of paint()'s or draw()'s picture */
static void write_pnm(const char *name, int type, int width, int rows)
{
    static uint8_t row[3 * V90MFAX_MAX_WIDTH];
    FILE *f = fopen(name, "wb");
    int y;
    CHECK(f != NULL);
    if (!f) return;
    fprintf(f, type == 4 ? "P%d\n%d %d\n" : "P%d\n%d %d\n255\n", type, width, rows);
    for (y = 0; y < rows; y++) {
        if (type == 4) draw(row, width, 1, y, F); else paint(row, width, y, type == 6);
        fwrite(row, 1, (size_t)(type == 4 ? (width + 7) / 8 : type == 6 ? 3 * width : width), f);
    }
    fclose(f);
}
/* the two sides' samples straight to each other, until both are done; noise
 * towards the receiver from second spoil[0] to spoil[1] */
static int spoil[2];
static long pipe_call(v90mfax_t *a, v90mfax_t *b, job *r)
{
    int16_t x[160] = { 0 }, y[160] = { 0 }, z[160];
    long t, over = 0;
    for (t = 0; t < 50 * 900 && over < 25; t++) {
        v90mfax_run(a, y, z, 160); v90mfax_run(b, x, y, 160);
        memcpy(x, z, sizeof x);
        if (t >= spoil[0] * 50 && t < spoil[1] * 50) {
            int i;
            for (i = 0; i < 160; i++) x[i] = (int16_t)((int)((uint32_t)(t * 160 + i) * 2654435761u >> 19) - 4096);
        }
        passed(r, t * 20);
        over += v90mfax_ended(a) != V90MFAX_RUNNING && v90mfax_ended(b) != V90MFAX_RUNNING;
    }
    return t / 50;
}
/* lightness of 0 to 1 over squares of the picture: how far off, on average.
 * Black and white dots count as the grey they stand for */
static double likeness(const char *a, const char *b)
{
    static double s[2][64][64], n[2][64][64];
    const char *name[2];
    double d = 0;
    int k, x, y;
    name[0] = a; name[1] = b;
    memset(s, 0, sizeof s); memset(n, 0, sizeof n);
    for (k = 0; k < 2; k++) {
        static uint8_t row[3 * V90MFAX_MAX_WIDTH];
        picture p;
        if (!picture_open(&p, name[k])) return 9;
        for (y = 0; y < p.height; y++) {
            if (fread(row, 1, (size_t)(p.type == 4 ? (p.width + 7) / 8 : p.type == 6 ? 3 * p.width : p.width), p.f) == 0) { fclose(p.f); return 9; }
            for (x = 0; x < p.width; x++) {
                double v = p.type == 4 ? !(row[x >> 3] >> (7 - (x & 7)) & 1) : p.type == 5 ? row[x] / 255.0
                         : (77 * row[3*x] + 150 * row[3*x+1] + 29 * row[3*x+2]) / 65280.0;
                int i = (int)((long)y * 64 / p.height), m = (int)((long)x * 64 / p.width);
                s[k][i][m] += v; n[k][i][m]++;
            }
        }
        fclose(p.f);
    }
    for (y = 0; y < 64; y++) for (x = 0; x < 64; x++) {
        double e = s[0][y][x] / n[0][y][x] - s[1][y][x] / n[1][y][x];
        d += e < 0 ? -e : e;
    }
    return d / 4096;
}

/* a sender without end: a page of nothing but 1 bits, rows like the one above
 * in MMR, or pages one after the other, or a short page and then such a one */
static int npages, nshort;      /* how many pages there are; how many of them are short */
static int endless_next(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    int *n = u;
    if (want || *n == npages) return 0;
    ++*n;
    memset(p, 0, sizeof *p);
    p->width = 1728; p->xres = 8031; p->yres = 7700; p->coding = V90MFAX_MMR;
    return 1;
}
static int endless_peek(void *u, v90mfax_page *p) { int n = *(int *)u; return endless_next(&n, p, NULL); }
static int left_octets;         /* of a short page */
static int endless_read(void *u, uint8_t *b, int max)
{
    if (*(int *)u <= nshort) { if (left_octets <= 0) { left_octets = 300; return 0; } if (max > left_octets) max = left_octets; left_octets -= max; }
    memset(b, 255, (size_t)max);
    return max;
}

static long size_of(const char *name)
{
    FILE *f = fopen(name, "rb");
    long n = -1;
    if (f && !fseek(f, 0, SEEK_END)) n = ftell(f);
    if (f) fclose(f);
    return n;
}

/* pages that were not taken: numbered by what page_begin says of them, none
 * written over by another one, and the call is not called done */
static void given_up(const char *in, const char *stem)
{
    static const int again[] = { V90MFAX_NEXT_PAGE, V90MFAX_NEXT_PAGE, V90MFAX_SAME_PAGE, V90MFAX_MAYBE_SAME, V90MFAX_SAME_PAGE };
    static const int good[] = { 0, 0, 1, 0, 1 }, number[] = { 1, 2, 2, 3, 3 };
    char name[900], *files[2];
    job *a = malloc(sizeof *a), *b = malloc(sizeof *b);
    v90mfax_cfg ca, cb;
    v90mfax_page p;
    unsigned i;
    printf(" pages given up\n");
    CHECK_EQ_I(sizeof END / sizeof *END, V90MFAX_PAGE_LOST + 1);
    job_init(b); b->stem = stem;
    memset(&p, 0, sizeof p);
    p.width = 1728; p.xres = 8031; p.yres = F; p.coding = V90MFAX_MMR;
    for (i = 0; i < sizeof again / sizeof *again; i++) {
        p.reserved[V90MFAX_PAGE_AGAIN] = again[i];
        got_begin(b, &p); CHECK_EQ_I(b->number, number[i]); got_end(b, good[i], -1, 0);
        snprintf(name, sizeof name, "%s%d.pbm", stem, number[i]); CHECK(size_of(name) > 0);
    }
    CHECK_EQ_I(b->good, 2);
    /* a whole call without ECM, two pages, noise in the first: refused (RTN), and
     * our sender sends it again, which the receiver cannot know */
    files[0] = files[1] = (char *)(size_t)in;
    job_init(a); job_init(b);
    v90mfax_cfg_default(&ca); v90mfax_cfg_default(&cb);
    a->file = files; a->files = 2; b->stem = stem; cb.ecm = 0;
    set_sender(a, &ca); set_receiver(b, &cb, 0, 0, 0);
    a->fax = v90mfax_create(&ca, NULL); b->fax = v90mfax_create(&cb, NULL);
    CHECK(a->fax && b->fax);
    spoil[0] = 16; spoil[1] = 22;
    pipe_call(a->fax, b->fax, b);
    spoil[0] = spoil[1] = 0;
    CHECK_EQ_I(v90mfax_ended(a->fax), V90MFAX_DONE); CHECK_EQ_I(v90mfax_ended(b->fax), V90MFAX_PAGE_LOST);
    CHECK_EQ_I(b->good, 2); CHECK_EQ_I(b->number, 3);
    for (i = 1; i <= 3; i++) {
        snprintf(name, sizeof name, "%s%u.pbm", stem, i);
        CHECK(i == 1 ? size_of(name) > 0 : likeness(in, name) < 0.0001);
    }
    v90mfax_destroy(a->fax); v90mfax_destroy(b->fax);
    doc_close(a); free(a->buf); free(a); free(b);
}

static void pipes(void)
{
    enum { NO_ECM = 1, STD = 2, AS43 = 4, AS44 = 8, MORE = 16 };
    static const struct { const char *what; int type, width, rows, jbig, rjbig, rjpeg, grey, how, coding, gtype, gwidth, grows; double off; } g[] = {
        /*                                     file                -b, theirs, JPEG, only grey       arrives as                           */
        { "colour to colour",                  6, 1728, 300,       0, 0, 1, 0, 0,        V90MFAX_JPEG, 6, 1728, 300, 0.02 },
        { "colour to grey",                    6, 1728, 300,       0, 0, 1, 1, 0,        V90MFAX_JPEG, 5, 1728, 300, 0.02 },
        { "colour to black and white",         6, 1728, 300,       0, 0, 0, 0, 0,        V90MFAX_MMR,  4, 1728, 300, 0.05 },
        { "colour to JBIG",                    6, 1728, 300,       0, 1, 0, 0, 0,        V90MFAX_JBIG, 4, 1728, 300, 0.05 },
        { "colour, A3 at 300, to an old one",  6, 3648, 400,       0, 0, 0, 0, NO_ECM | STD, V90MFAX_MH, 4, 1728, 91, 0.10 },
        { "colour at 100 to black and white",  6, 864, 150,        0, 0, 0, 0, 0,        V90MFAX_MMR,  4, 1728, 300, 0.05 },
        { "grey to grey",                      5, 1728, 300,       0, 0, 1, 1, 0,        V90MFAX_JPEG, 5, 1728, 300, 0.02 },
        { "black and white, JBIG",             4, 1728, 500,       1, 1, 0, 0, 0,        V90MFAX_JBIG, 4, 1728, 500, 0 },
        { "black and white, no JBIG there",    4, 1728, 500,       1, 0, 0, 0, 0,        V90MFAX_MMR,  4, 1728, 500, 0 },
        { "colour as T.43",                    6, 1728, 300,       0, 0, 0, 0, AS43 | MORE, V90MFAX_T43, 6, 1728, 300, 0.01 },
        { "grey as T.43",                      5, 864, 200,        0, 0, 0, 0, AS43 | MORE, V90MFAX_T43, 5, 864, 200, 0.01 },
        { "T.43 to who has JPEG",              6, 1728, 300,       0, 0, 1, 0, AS43,     V90MFAX_JPEG, 6, 1728, 300, 0.02 },
        { "colour as T.44",                    6, 1728, 300,       0, 0, 0, 0, AS44 | MORE, V90MFAX_T44, 6, 1728, 300, 0.02 },
        { "T.44 to black and white",           6, 1728, 300,       0, 0, 0, 0, AS44,     V90MFAX_MMR,  4, 1728, 300, 0.05 },
        { "black and white, B4 to A4",         4, 2048, 500,       0, 0, 0, 0, 0,        V90MFAX_MMR,  4, 1728, 422, 0.08 },
    };
    static const char *const ext[] = { "pbm", "pgm", "ppm" }, *const raw[] = { "jbg", "jpg", "t43", "t44" };
    char in[800], stem[800], name[900], *files[2];
    unsigned k;
    beside(in, sizeof in, "in.pnm"); beside(stem, sizeof stem, "page-");
    files[0] = in; files[1] = in;
    for (k = 0; k < sizeof g / sizeof *g; k++) {
        job *a = malloc(sizeof *a), *b = malloc(sizeof *b);
        v90mfax_cfg ca, cb;
        long t;
        double off;
        picture p;
        printf(" %s\n", g[k].what);
        write_pnm(in, g[k].type, g[k].width, g[k].rows);
        job_init(a); job_init(b);
        v90mfax_cfg_default(&ca); v90mfax_cfg_default(&cb);
        a->file = files; a->files = k == 0 ? 2 : 1;             /* twice the same: MPS */
        if (g[k].jbig) a->coding = V90MFAX_JBIG;
        if (g[k].how & AS43) a->grey = a->colour = V90MFAX_T43;
        if (g[k].how & AS44) a->colour = V90MFAX_T44;
        b->stem = stem;
        if (g[k].how & NO_ECM) cb.ecm = 0;
        if (g[k].how & STD) cb.resolutions = 0;
        set_sender(a, &ca); set_receiver(b, &cb, g[k].rjbig, g[k].rjpeg, (g[k].how & MORE) != 0);
        if (g[k].grey) cb.codings &= ~V90MFAX_TAKES(V90MFAX_K_COLOUR);
        a->fax = v90mfax_create(&ca, NULL); b->fax = v90mfax_create(&cb, NULL);
        CHECK(a->fax && b->fax);
        t = pipe_call(a->fax, b->fax, b);
        CHECK_EQ_I(v90mfax_ended(a->fax), V90MFAX_DONE); CHECK_EQ_I(v90mfax_ended(b->fax), V90MFAX_DONE);
        CHECK_EQ_I(b->good, a->files); CHECK_EQ_I(a->form.coding, g[k].coding);
        snprintf(name, sizeof name, "%s%d.%s", stem, b->good, ext[g[k].gtype - 4]);
        CHECK(picture_open(&p, name));
        if (p.f) { fclose(p.f); CHECK_EQ_I(p.type, g[k].gtype); CHECK_EQ_I(p.width, g[k].gwidth); CHECK_EQ_I(p.height, g[k].grows); }
        off = likeness(in, name);
        CHECK(off <= g[k].off);
        printf("  %ld s, arrives as coding %d, P%d %d by %d, off by %.3f\n", t, a->form.coding, p.type, p.width, p.height, off);
        if (g[k].coding > V90MFAX_MMR) {        /* and what was kept is what was sent */
            FILE *f;
            int c, i = 0, wrong = 0, n = 0;
            uint8_t o;
            snprintf(name, sizeof name, "%s%d.%s", stem, b->good, raw[g[k].coding - V90MFAX_JBIG]);
            f = fopen(name, "rb");
            CHECK(f != NULL && begin(a));
            while (doc_read(a, &o, 1) == 1) { c = f ? getc(f) : EOF; wrong += c != o; n++; }
            while (f && getc(f) != EOF) i++;
            CHECK_EQ_I(wrong, 0); CHECK(n > 100 && i < 256);
            if (f) fclose(f);
        }
        v90mfax_destroy(a->fax); v90mfax_destroy(b->fax);
        doc_close(a); free(a->buf); free(a); free(b);
    }
    /* the limits of who receives: each ends the call soon */
    for (k = 0; k < 5; k++) {
        static const char *const what[] = { "octets", "rows", "pages", "time", "octets, on page 2" };
        job *b = malloc(sizeof *b);
        v90mfax_cfg ca, cb;
        v90mfax_t *a;
        int n = 0;
        long t;
        job_init(b);
        b->stem = stem;
        if (k == 0 || k == 4) b->max_octets = 3000;
        if (k == 2) b->max_pages = 3;
        if (k == 3) b->max_ms = 30000;
        npages = k < 2 ? 1 : k < 4 ? 1000 : 2; nshort = k < 2 ? 0 : k < 4 ? 1000 : 1; left_octets = 300;
        v90mfax_cfg_default(&ca); v90mfax_cfg_default(&cb);
        ca.calling = 1; ca.user = &n; ca.next_page = endless_next; ca.peek_page = endless_peek; ca.read = endless_read;
        set_receiver(b, &cb, 0, 0, 0);
        printf(" without end, a limit of %s\n", what[k]);
        a = v90mfax_create(&ca, NULL); b->fax = v90mfax_create(&cb, NULL);
        CHECK(a && b->fax);
        t = pipe_call(a, b->fax, b);
        printf("  over after %ld s, %d pages, ends %d and %d\n", t, b->good, v90mfax_ended(a), v90mfax_ended(b->fax));
        /* told at once, not left to ask three times for an answer */
        CHECK(t < 90); CHECK_EQ_I(v90mfax_ended(a), V90MFAX_FAR_DISCONNECT); CHECK_EQ_I(b->stopping, 1); CHECK_EQ_I(v90mfax_ended(b->fax), V90MFAX_STOPPED);
        CHECK(b->rows_in <= MAX_ROWS && b->good <= 3 + 300 * (k == 3));
        CHECK(!b->dec && !b->out);
        v90mfax_destroy(a); v90mfax_destroy(b->fax); free(b);
    }
    write_pnm(in, 4, 1728, 700);
    given_up(in, stem);
    remove(in);
    for (k = 1; k < 30; k++) {
        static const char *const all[] = { "pbm", "pgm", "ppm", "jpg", "jbg", "t43", "t44" };
        int i;
        for (i = 0; i < 7; i++) { snprintf(name, sizeof name, "%s%u.%s", stem, k, all[i]); remove(name); }
    }
}

int main(int argc, char **argv)
{
    int i, one = 0;
    if (argc > 1 && !strcmp(argv[1], "--cases")) { printf("%d\n", LAST); return 0; }
    if (argc > 1) one = atoi(argv[1]);
    if (one < 0 || one > LAST) return 2;
    for (i = 1; i <= NCASE; i++) {
#ifdef TEST_SHORT
        if (i != 1 && i != 4 && i != 6 && i != 8) continue;     /* V.17, V.29, V.27 ter; ECM and not */
#endif
        if (!one || one == i) fax_case(&K[i - 1]);
    }
    if (!one || one == NONE_HOME) none_home();
    if (!one || one == STOPPED) stopped();
    if (!one || one == ARGS) { args(); odd_page(); max_rate(); own_decoder(); own_coder(); coded_again(); live_block(); events(); carrier_off_early(); }
    if (!one || one == COLOUR) colour();
    snprintf(here, sizeof here, "%s", argc > 0 ? argv[0] : "test_v90mfax");
    if (!one || one == CODER) coder();
    if (!one || one == PIPES) pipes();
    for (i = 0; i < N34; i++) if (!one || one == PIPES + 1 + i) fax_case(&K34[i]);
    printf("test_v90mfax: %d checks, %d failures\n", t_checks, t_fails);
    return t_fails != 0;
}
