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
} kase;

#define N -200                  /* no noise */
#define F 7700
static const kase K[] = {
    /* name                      dir ecm  rates           coding      pg yres  width rows noise near far ppm foff dly mu a lp rate end */
    { "14400 ECM MMR",             1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 1000, N, 200,200, 0, 0,  80, 1,0,0, 14400, 0, 0, 0, 0 },
    { "14400 ECM, network calls",   0, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 1000, -55, 20, 20, 50, 1, 400, 1,0,1, 14400, 0, 0, 0, 0 },
    { "14400 no ECM MH",           1, 1, 0, V90MFAX_RATES_ALL, V90MFAX_MH, 2, F, 1728, 800, -60, 16, 16,-50, 0, 400, 1,0,1, 14400, 0, 0, 0, 0 },
    { "14400 no ECM MR",           0, 0, 1, V90MFAX_RATES_ALL, V90MFAX_MR, 1, 3850, 1728, 500, -60, 16, 16, 0, 0, 2400, 0,1,1, 14400, 0, 0, 0, 0 },
    { "9600 V.29 ECM MR",          1, 1, 1, V90MFAX_V27TER|V90MFAX_V29, V90MFAX_MR, 1, F, 1728, 700, -55, 16, 16, 100, 2, 800, 1,0,1, 9600, 0, 0, 0, 0 },
    { "9600 V.29 no ECM",          0, 0, 0, V90MFAX_V27TER|V90MFAX_V29, V90MFAX_MH, 2, 3850, 1728, 400, -60, 16, 16, -100, 0, 80, 1,0,1, 9600, 0, 0, 0, 0 },
    { "4800 V.27ter ECM",          1, 1, 1, V90MFAX_V27TER, V90MFAX_MMR, 1, 3850, 1728, 500, -45, 12, 12, 50, 3, 400, 1,0,1, 4800, 0, 0, 0, 0 },
    { "4800 V.27ter no ECM",       0, 0, 0, V90MFAX_V27TER, V90MFAX_MH, 1, 3850, 1728, 300, -55, 12, 12, 0, 0, 400, 1,0,1, 4800, 0, 0, 0, 0 },
    { "a noisy line falls back",   1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 1, 3850, 1728, 500, -33, 16, 16, 20, 0, 400, 1,0,0, 2400, 0, 0, 0, 0 },
    { "clicks, ECM mends them",    1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 900, -60, 16, 16, 20, 0, 400, 1,0,1, 2400, 0, 0, 7, 0 },
    { "slips, ECM mends them",     0, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 1, F, 1728, 900, -60, 16, 16, 20, 0, 800, 1,0,1, 2400, 0, 9, 0, 0 },
    { "300 ms each way",           1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 2, F, 1728, 500, -60, 16, 16, 20, 0, 2400, 1,0,1, 14400, 0, 0, 0, 0 },
    { "MMR has to become MH",      1, 0, 1, V90MFAX_RATES_ALL, V90MFAX_MMR, 1, F, 1728, 500, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0 },
    { "large page, three blocks",  1, 1, 1, V90MFAX_RATES_ALL, V90MFAX_MH, 1, 15400, 1728, 2600, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0 },
    /* its receiver never knows page 2, and the MPS after it must not pass for page 1's again */
    { "a short page unheard",      1, 0, 0, V90MFAX_RATES_ALL, V90MFAX_MH, 3, 3850, 1728, 100, -60, 16, 16, 0, 0, 400, 1,0,1, 2400, 0, 0, 0, 1 },
};
#define NCASE (int)(sizeof K / sizeof K[0])
#define NONE_HOME (NCASE + 1)
#define STOPPED   (NCASE + 2)
#define ARGS      (NCASE + 3)
#define COLOUR    (NCASE + 4)
#ifdef V90M_FAX_FP34            /* the library has its V.34 pump */
#define V34 (V90MFAX_RATES_ALL | V90MFAX_V34)
static const kase K34[] = {
    /* name                      dir ecm  rates  coding      pg yres  width rows noise near far ppm foff dly mu a lp rate end; one side only */
    { "V.34",                      1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 1000, N, 200,200, 0, 0,  80, 1,0,0, 31200, 0, 0, 0, 0 },
    { "V.34, network calls",       0, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 1000, -60, 20, 20, 50, 1, 400, 1,0,1, 24000, 0, 0, 0, 0 },
    { "V.34, 300 ms each way",     1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 20, 20, 20, 0, 2400, 0,1,1, 24000, 0, 0, 0, 0 },
    { "V.34, three blocks",        1, 1, 1, V34, V90MFAX_MH, 1, 15400, 1728, 2600, -60, 20, 20, 20, 0, 400, 1,0,1, 24000, 0, 0, 0, 0 },
    { "V.34, a noisy line",        1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -38, 20, 20, 20, 0, 400, 1,0,0, 2400, 0, 0, 0, 0 },
    { "V.34, clicks",              1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 900, -60, 20, 20, 20, 0, 400, 1,0,1, 2400, 0, 0, 7, 0 },
    { "V.34 at the caller only",   1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0 },
    { "V.34 at the called only",   1, 1, 1, V34, V90MFAX_MMR, 2, F, 1728, 600, -60, 16, 16, 20, 0, 400, 1,0,1, 14400, 0, 0, 0, 0 },
};
#define N34 (int)(sizeof K34 / sizeof K34[0])
#else
#define N34 0
#endif
#define LAST      (COLOUR + N34)

typedef struct { v90mfax_t *f; const kase *k; long t; } caller;
static double peer(void *u, double rx)
{
    caller *c = u;
    int16_t x = (int16_t)(rx > 32767 ? 32767 : rx < -32768 ? -32768 : rx), y;
    v90mfax_run(c->f, &x, &y, 1);
    c->t++;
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
#ifdef V90M_FAX_FP34
    if (k >= K34 + N34 - 2 && k < K34 + N34) (k == K34 + N34 - 1 ? &cc : &ca)->rates = V90MFAX_RATES_ALL;
#endif
    a = v90mfax_create(&ca, &err); CHECK(a && err == V90MFAX_OK);
    c.f = v90mfax_create(&cc, &err); CHECK(c.f && err == V90MFAX_OK);
    c.k = k; c.t = 0;
    sa.size = sizeof sa; sc.size = sizeof sc;
    sa.bitrate = 0;
    /* on until both are done, and a second more: nothing may follow */
    for (t = 0; t < 8000L * 1200 && over < 8000; t++) {
        int16_t in = ax;
        if (k->burst && t % (8000L * k->burst) > 8000L * k->burst - 240) in = (int16_t)(ax / 2 + ((t * 7919) % 6000 - 3000));
        if (k->slip && t % (8000L * k->slip) == 0) in = last;
        else last = in;
        if (k->hide && tx->at == 1 && hidden < 5600) { in = (int16_t)((t * 7919) % 6000 - 3000); hidden++; }
        v90mfax_run(a, &in, &ay, 1);
        ax = v32line_tick(l, ay, peer, &c);
        if (k->slip && t % (8000L * k->slip) == 4000) { v90mfax_run(a, &ax, &ay, 1); }
        if (v90mfax_ended(a) != V90MFAX_RUNNING && v90mfax_ended(c.f) != V90MFAX_RUNNING) over++;
    }
    CHECK(v90mfax_get_status(a, &sa) == V90MFAX_OK && v90mfax_get_status(c.f, &sc) == V90MFAX_OK);
    fell = sa.bitrate;
    printf("  %-26s %3ld s, %5d bit/s, ecm %d, pages %d/%d of %d, end %d/%d, snr %.1f, rewound %d\n", k->name, t / 8000, fell,
           sa.ecm, sc.pages, sa.pages, k->pages, sc.ended, sa.ended, (k->caller_sends ? sa : sc).snr_db10 / 10.0, tx->rewound);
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

static void args(void)
{
    v90mfax_cfg c;
    v90mfax_status st;
    int err = 0;
    v90mfax_cfg_default(&c); CHECK_EQ_I(c.size, sizeof c);
    c.size--; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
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
    c.codings = 7 | V90MFAX_TAKES(0x80); CHECK(!v90mfax_create(&c, NULL));
    v90mfax_cfg_default(&c); c.rates = 7 | V90MFAX_V34; c.ecm = 0; CHECK(!v90mfax_create(&c, &err)); CHECK_EQ_I(err, V90MFAX_EINVAL);
    v90mfax_cfg_default(&c); c.rates = 7 | 0x10; CHECK(!v90mfax_create(&c, NULL));
    CHECK(!v90mfax_create(NULL, NULL));
    CHECK_EQ_I(v90mfax_run(NULL, NULL, NULL, 0), V90MFAX_EINVAL);
    CHECK_EQ_I(v90mfax_get_status(NULL, &st), V90MFAX_EINVAL);
    v90mfax_stop(NULL); v90mfax_destroy(NULL);
    CHECK(!v90mfax_enc_create(3, 1728, F)); CHECK(!v90mfax_enc_create(V90MFAX_MH, V90MFAX_MAX_WIDTH + 1, F));
    CHECK(!v90mfax_dec_create(-1, 1728, NULL, NULL));
}

/* A page that is only octets, JPEG or JBIG, over a line without faults. The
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
    if (!one || one == ARGS) args();
    if (!one || one == COLOUR) colour();
#ifdef V90M_FAX_FP34
    for (i = 0; i < N34; i++) if (!one || one == COLOUR + 1 + i) fax_case(&K34[i]);
#endif
    printf("test_v90mfax: %d checks, %d failures\n", t_checks, t_fails);
    return t_fails != 0;
}
