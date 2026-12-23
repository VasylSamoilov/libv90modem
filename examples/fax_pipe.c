/* A fax machine on standard input and output: 160 samples in (8000 Hz, 16-bit
 * little-endian, what is heard), 160 out (what is said), and so on until the
 * call is over. Whatever carries a call can be put around it.
 *
 *   fax_pipe [options] send PAGE ...   we placed the call
 *   fax_pipe [options] receive DIR     we were called: DIR/page-1.pbm ...
 *
 *   -s        the pages are in standard resolution (fine unless given)
 *   -n        no error correction
 *   -r N      rates: 1 V.27ter, 2 V.29, 4 V.17, 8 V.34 (Super G3), added up (7)
 *   -c N      coding: 0 MH, 1 MR, 2 MMR, what is offered up to it (2)
 *   -b        receiving: JBIG is taken, as DIR/page-1.jbg ...
 *   -j        receiving: JPEG, grey and colour, as DIR/page-1.jpg ...
 *   -t        talker echo protection
 *   -i TEXT   our number
 *
 * Pages are P4 PBM files 1728, 2048 or 2432 pixels wide. JBIG files (T.85's
 * profile, those widths) and JPEG files are sent as they are, and only if the
 * far end takes them so. The JPEG ones are fax's own (T.4 Annex E: L*a*b*,
 * with a G3FAX marker), not a camera's; so are those received. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v90mfax.h"

typedef struct {
    char **file; int files, at;         /* sending: `at` is the page we are at, -1 before the first */
    int yres, coding;                   /* of the PBM files */
    int as_is;                          /* this page is a JBIG or JPEG file */
    FILE *in; int width, height, y, done;
    v90mfax_enc_t *enc;
    uint8_t buf[V90MFAX_ROW_MAX]; int have, pos;
    const char *dir;                    /* receiving */
    v90mfax_dec_t *dec; FILE *out; long rows; int out_width, good;
    char name[1024];
} job;

static int number(FILE *f)
{
    int c = getc(f), n = 0;
    while (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '#') {
        if (c == '#') while (c != '\n' && c != EOF) c = getc(f);
        c = getc(f);
    }
    if (c < '0' || c > '9') return -1;
    for (; c >= '0' && c <= '9'; c = getc(f)) if (n < 1000000) n = n * 10 + c - '0';
    return n;                           /* one white space after it is read too */
}

static FILE *open_pbm(const char *name, int *w, int *h)
{
    FILE *f = fopen(name, "rb");
    if (!f) return NULL;
    if (getc(f) == 'P' && getc(f) == '4') {
        *w = number(f); *h = number(f);
        if ((*w == 1728 || *w == 2048 || *w == 2432) && *h > 0) return f;
    }
    fclose(f);
    return NULL;
}

static int get2(FILE *f) { int a = getc(f), b = getc(f); return a == EOF || b == EOF ? -1 : a << 8 | b; }

/* A fax JPEG's parameters, from its G3FAX and frame markers */
static int jpeg_params(FILE *f, v90mfax_page *p)
{
    int dpi = 0, kind = 0;
    if (get2(f) != 0xFFD8) return 0;
    for (;;) {
        int m = get2(f), len = get2(f), i;
        long next = ftell(f) + len - 2;
        if (m < 0xFF01 || len < 2) return 0;
        if (m == 0xFFE1 && len >= 8) {
            char id[6];
            if (fread(id, 1, 6, f) == 6 && !memcmp(id, "G3FAX", 5)) {
                if (id[5] == 0) { get2(f); dpi = get2(f); }
                if (id[5] == 1) kind |= V90MFAX_K_GAMUT;
                if (id[5] == 2) kind |= V90MFAX_K_ILLUM;
            }
        } else if (m == 0xFFC0 || m == 0xFFC1) {
            int bits = getc(f), n;
            get2(f);                    /* the height: 0 when a DNL marker has it */
            p->width = get2(f);
            n = getc(f);
            if (n != 1 && n != 3) return 0;
            if (n == 3) {
                kind |= V90MFAX_K_COLOUR;
                getc(f);
                i = getc(f);            /* L*'s sampling: 2 by 2, or as a* and b* */
                if (i == 0x11) kind |= V90MFAX_K_FULL; else if (i != 0x22) return 0;
            }
            if (bits == 12) kind |= V90MFAX_K_12BIT; else if (bits != 8) return 0;
            if (dpi != 100 && dpi != 200 && dpi != 300 && dpi != 400) return 0;
            p->xres = p->yres = dpi == 100 ? 3937 : dpi == 200 ? 7874 : dpi == 300 ? 11811 : 15748;
            p->coding = V90MFAX_JPEG;
            p->reserved[V90MFAX_PAGE_KIND] = kind;
            return 1;
        } else if (m == 0xFFDA || m == 0xFFD9) return 0;
        if (fseek(f, next, SEEK_SET)) return 0;
    }
}

/* T.82's header: 20 octets */
static int jbig_params(FILE *f, int yres, v90mfax_page *p)
{
    uint8_t h[20];
    if (fread(h, 1, sizeof h, f) != sizeof h || h[0] || h[1] || h[2] != 1 || h[4] || h[5]) return 0;
    p->width = h[6] << 8 | h[7];
    p->xres = 8031; p->yres = yres;
    p->coding = V90MFAX_JBIG;
    if (h[12] || h[13] || h[14] || h[15] != 128) p->reserved[V90MFAX_PAGE_KIND] = V90MFAX_K_L0;
    return p->width == 1728 || p->width == 2048 || p->width == 2432;
}

static int page_params(const job *j, int i, v90mfax_page *p)
{
    int w, h, ok;
    FILE *f;
    if (i >= j->files) return 0;
    memset(p, 0, sizeof *p);
    f = open_pbm(j->file[i], &w, &h);
    if (f) {
        fclose(f);
        p->width = w; p->xres = 8031; p->yres = j->yres; p->coding = j->coding;
        return 1;
    }
    if (!(f = fopen(j->file[i], "rb"))) return 0;
    w = getc(f);
    rewind(f);
    ok = w == 0xFF ? jpeg_params(f, p) : jbig_params(f, j->yres, p);
    fclose(f);
    return ok;
}

/* the page `at` from its first row, in this coding */
static int begin(job *j, int coding)
{
    if (j->in) fclose(j->in);
    v90mfax_enc_destroy(j->enc);
    j->enc = NULL;
    j->done = j->have = j->pos = 0;
    j->as_is = coding > V90MFAX_MMR;
    if (j->as_is) return (j->in = fopen(j->file[j->at], "rb")) != NULL;
    j->coding = coding;
    j->in = open_pbm(j->file[j->at], &j->width, &j->height);
    if (!j->in) return 0;
    j->enc = v90mfax_enc_create(coding, j->width, j->yres);
    j->y = 0;
    return j->enc != NULL;
}

static int next_page(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    job *j = u;
    if (want) {
        /* any coding, but the picture is not scaled, and JBIG and JPEG are
         * not taken apart */
        if (!page_params(j, j->at, p) || p->coding > V90MFAX_MMR || want->width != p->width || want->yres != p->yres) return 0;
        p->coding = want->coding;
        return begin(j, want->coding);
    }
    if (!page_params(j, j->at + 1, p)) return 0;
    j->at++;
    return begin(j, p->coding);
}

static int peek_page(void *u, v90mfax_page *p) { job *j = u; return page_params(j, j->at + 1, p); }
static void rewind_page(void *u) { job *j = u; begin(j, j->as_is ? V90MFAX_JBIG : j->coding); }

static int read_page(void *u, uint8_t *out, int max)
{
    job *j = u;
    int n = 0;
    if (j->as_is) return j->in ? (int)fread(out, 1, (size_t)max, j->in) : 0;
    while (n < max) {
        if (j->pos < j->have) { out[n++] = j->buf[j->pos++]; continue; }
        if (j->done || !j->enc) break;
        j->pos = 0;
        if (j->y < j->height) {
            uint8_t row[V90MFAX_MAX_WIDTH / 8] = { 0 };
            if (fread(row, 1, (size_t)(j->width + 7) / 8, j->in) == 0) memset(row, 0, sizeof row);
            j->y++;
            j->have = v90mfax_enc_row(j->enc, row, j->buf, sizeof j->buf);
        } else {
            j->have = v90mfax_enc_end(j->enc, j->buf, sizeof j->buf);
            j->done = 1;
        }
    }
    return n;
}

static void row_in(void *u, const uint8_t *row, int bad)
{
    job *j = u;
    (void)bad;                          /* what could be made of it */
    if (j->out) fwrite(row, 1, (size_t)(j->out_width + 7) / 8, j->out);
    j->rows++;
}

static void header(job *j) { fprintf(j->out, "P4\n%d %10ld\n", j->out_width, j->rows); }

static void page_begin(void *u, const v90mfax_page *p)
{
    job *j = u;
    snprintf(j->name, sizeof j->name, "%s/page-%d.%s", j->dir, j->good + 1,
             p->coding == V90MFAX_JPEG ? "jpg" : p->coding == V90MFAX_JBIG ? "jbg" : "pbm");
    j->out = fopen(j->name, "wb");
    j->rows = 0; j->out_width = p->width;
    fprintf(stderr, "page %d begins: %d wide, %d rows a metre, coding %d", j->good + 1, p->width, p->yres, p->coding);
    if (p->coding > V90MFAX_MMR) fprintf(stderr, " kind 0x%02x", (unsigned)p->reserved[V90MFAX_PAGE_KIND]);
    fprintf(stderr, "\n");
    if (p->coding > V90MFAX_MMR) return;
    if (j->out) header(j);              /* the height is put right at the end */
    j->dec = v90mfax_dec_create(p->coding, p->width, row_in, j);
}

static void write_page(void *u, const uint8_t *b, int n)
{
    job *j = u;
    if (j->dec) v90mfax_dec_write(j->dec, b, (size_t)n);
    else if (j->out) fwrite(b, 1, (size_t)n, j->out);
}

static void page_end(void *u, int good, long rows, long bad)
{
    job *j = u;
    long decoded, wrong = 0;
    (void)rows; (void)bad;
    if (!j->dec) {
        if (j->out) { fclose(j->out); j->out = NULL; }
        fprintf(stderr, "page %d ends: %s\n", j->good + 1, good ? "good" : "not good");
        if (good) j->good++;
        return;
    }
    decoded = v90mfax_dec_end(j->dec, &wrong);
    v90mfax_dec_destroy(j->dec);
    j->dec = NULL;
    if (j->out) { rewind(j->out); header(j); fclose(j->out); j->out = NULL; }
    fprintf(stderr, "page %d ends: %s, %ld rows, %ld of them bad\n", j->good + 1, good ? "good" : "not good", decoded, wrong);
    if (good) j->good++;                /* one that was not may come again */
}

static const char *const END[] = { "ok", "running", "no answer", "not a fax", "incompatible", "training failed", "no reply",
                                   "page rejected", "far end disconnected", "lost", "stopped", "protocol" };

int main(int argc, char **argv)
{
    v90mfax_cfg c;
    v90mfax_status st;
    v90mfax_t *f;
    job j;
    int i, k, err, after = 0;
    unsigned more = 0;
    uint8_t oct[320];
    int16_t x[160];
    memset(&j, 0, sizeof j);
    j.at = -1; j.yres = 7700; j.coding = V90MFAX_MMR;
    v90mfax_cfg_default(&c);
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        const char o = argv[i][1];
        if (o == 's') j.yres = 3850;
        else if (o == 'n') c.ecm = 0;
        else if (o == 't') c.tep = 1;
        else if (o == 'b') more |= 1u << V90MFAX_JBIG | V90MFAX_TAKES(V90MFAX_K_L0);
        else if (o == 'j') more |= 1u << V90MFAX_JPEG | V90MFAX_TAKES(V90MFAX_K_COLOUR | V90MFAX_K_12BIT | V90MFAX_K_FULL
                                                                     | V90MFAX_K_ILLUM | V90MFAX_K_GAMUT);
        else if (o == 'r' && i + 1 < argc) c.rates = (unsigned)atoi(argv[++i]);
        else if (o == 'c' && i + 1 < argc) j.coding = atoi(argv[++i]);
        else if (o == 'i' && i + 1 < argc) { strncpy(c.id, argv[++i], sizeof c.id - 1); c.id[sizeof c.id - 1] = 0; }
        else { fprintf(stderr, "fax_pipe: option %s?\n", argv[i]); return 2; }
    }
    if (argc - i < 2 || j.coding < 0 || j.coding > 2) { fprintf(stderr, "fax_pipe [options] send PAGE ... | receive DIR\n"); return 2; }
    if (!c.ecm && j.coding == V90MFAX_MMR) j.coding = V90MFAX_MR;
    c.codings = (2u << j.coding) - 1;
    c.user = &j;
    if (!strcmp(argv[i], "send")) {
        v90mfax_page p;
        c.calling = 1;
        j.file = argv + i + 1; j.files = argc - i - 1;
        for (k = 0; k < j.files; k++)
            if (!page_params(&j, k, &p)) { fprintf(stderr, "fax_pipe: %s is no P4 PBM, JBIG or fax JPEG of a fax's width\n", j.file[k]); return 2; }
        c.next_page = next_page; c.peek_page = peek_page; c.read = read_page; c.rewind = rewind_page;
    } else {
        j.dir = argv[i + 1];
        c.codings |= more;
        if (more >> V90MFAX_JPEG & 1u) c.resolutions |= V90MFAX_RES_100 | V90MFAX_RES_300 | V90MFAX_RES_400;
        c.page_begin = page_begin; c.write = write_page; c.page_end = page_end;
    }
    f = v90mfax_create(&c, &err);
    if (!f) { fprintf(stderr, "fax_pipe: v90mfax_create gives %d\n", err); return 2; }
    /* half a second after the end the call is hung up */
    while (after < 25 && fread(oct, 1, sizeof oct, stdin) == sizeof oct) {
        for (k = 0; k < 160; k++) x[k] = (int16_t)(oct[2 * k] | oct[2 * k + 1] << 8);
        v90mfax_run(f, x, x, 160);
        for (k = 0; k < 160; k++) { oct[2 * k] = (uint8_t)(x[k] & 255); oct[2 * k + 1] = (uint8_t)(x[k] >> 8 & 255); }
        if (fwrite(oct, 1, sizeof oct, stdout) != sizeof oct || fflush(stdout)) break;
        if (v90mfax_ended(f) != V90MFAX_RUNNING) after++;
    }
    st.size = sizeof st;
    v90mfax_get_status(f, &st);
    fprintf(stderr, "RESULT %s pages=%d rate=%d ecm=%d far=\"%s\"", END[st.ended], st.pages, st.bitrate, st.ecm, st.far_id);
    if (st.snr_db10 >= 0) fprintf(stderr, " snr=%.1f", st.snr_db10 / 10.0);
    fprintf(stderr, "\n");
    v90mfax_destroy(f);
    v90mfax_enc_destroy(j.enc);
    if (j.in) fclose(j.in);
    return st.ended != V90MFAX_DONE;
}
