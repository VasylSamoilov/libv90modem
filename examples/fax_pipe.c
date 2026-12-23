/* A fax machine on standard input and output: 160 samples in (8000 Hz, 16-bit
 * little-endian, what is heard), 160 out (what is said), and so on until the
 * call is over. Whatever carries a call can be put around it.
 *
 *   fax_pipe [options] send PAGE ...   we placed the call
 *   fax_pipe [options] receive DIR     we were called: DIR/page-1.pbm ...
 *
 *   -s        PBM pages are in standard resolution (fine unless given)
 *   -n        no error correction: nothing but black and white then
 *   -r N      rates: 1 V.27ter, 2 V.29, 4 V.17, 8 V.34 (Super G3), added up (7)
 *   -c N      coding: 0 MH, 1 MR, 2 MMR, what is offered up to it (2)
 *   -b        sending: PBM pages go as JBIG; receiving: JBIG is taken
 *   -j        receiving: JPEG is taken, grey and colour
 *   -m        receiving: T.43 and T.44 are taken as well as JPEG; sending: PGM
 *             and PPM pages go as T.43, without loss
 *   -k        sending: PPM pages go as T.44, black letters apart from the rest.
 *             No other maker's machine has ever read T.43 or T.44 from us
 *   -q N      sending: JPEG's quality, 1 to 100 (75)
 *   -l P,K,M  receiving: no more than P pages, K kB a page and M minutes
 *             (200,16384,60)
 *   -t        talker echo protection
 *   -i TEXT   our number
 *
 * Pages to send:
 *   P4 PBM    black and white, 1728, 2048 or 2432 pixels wide
 *   P5 PGM, P6 PPM   grey and colour, sent as JPEG unless -m or -k; their width says the
 *             resolution: 864, 1024, 1216 (100 dots an inch), 1728, 2048, 2432
 *             (200), 2592, 3072, 3648 (300) or 3456, 4096, 4864 (400)
 *   JBIG (T.85's profile, PBM's widths) and JPEG files, sent as they are and
 *             only if the far end takes them so. The JPEG ones are fax's own
 *             (T.4 Annex E: L*a*b*, with a G3FAX marker), not a camera's
 * What the far end cannot take of the first three is made into what it can:
 * grey for colour, smaller, or dots in black and white.
 *
 * Received JBIG, JPEG, T.43 and T.44 pages are kept as they came (page-1.jbg,
 * .jpg, .t43, .t44) beside the picture made of them (page-1.pbm, .pgm or
 * .ppm). A page that the far end gave up keeps its number and what there is of
 * it; the RESULT line then says "page lost". The exit code is 0 only for "ok". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v90mfax.h"

#define MAX_ROWS 30000                  /* a page's, either way: 1.9 m at 400 dots an inch */

typedef struct { FILE *f; int type, width, height; long at; } picture;  /* type: PNM's 4, 5 or 6 */

typedef struct {
    v90mfax_t *fax;
    char **file; int files, at;         /* sending: `at` is the page we are at, -1 before the first */
    int yres, coding, quality;          /* yres, coding: of the PBM files */
    int grey, colour;                   /* the PGM and PPM files' coding */
    v90mfax_page form;                  /* the page as it goes out now */
    int as_is; FILE *raw;               /* it is a JBIG or JPEG file */
    picture in;
    int y, rows, done;                  /* rows: of the page as it goes out */
    int have_row;                       /* the picture's row that is in src */
    uint8_t src[3 * V90MFAX_MAX_WIDTH], row[3 * V90MFAX_MAX_WIDTH];
    v90mfax_enc_t *enc; v90mfax_pic_enc_t *pic;
    uint8_t *buf; size_t have, pos, room; int short_of;     /* coded, not read yet */

    const char *stem;                   /* receiving: the files' names up to the page's number */
    int max_pages; long max_octets, max_ms;
    v90mfax_dec_t *dec; v90mfax_pic_dec_t *pdec;
    FILE *out; char type; long rows_in, octets; int out_octets, out_width, good, stopping;
    int number, taken; long asks;           /* the page under way; it was good; pages begun */
    char name[1024];
} job;

/* ---- pictures to send ---- */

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

static int picture_open(picture *p, const char *name)
{
    memset(p, 0, sizeof *p);
    if (!(p->f = fopen(name, "rb"))) return 0;
    if (getc(p->f) == 'P') {
        p->type = getc(p->f) - '0';
        if (p->type >= 4 && p->type <= 6) {
            p->width = number(p->f); p->height = number(p->f);
            if (p->width > 0 && p->width <= V90MFAX_MAX_WIDTH && p->height > 0 && p->height <= MAX_ROWS
                && (p->type == 4 || number(p->f) == 255) && (p->at = ftell(p->f)) > 0) return 1;
        }
    }
    fclose(p->f);
    p->f = NULL;
    return 0;
}

static int picture_params(const job *j, const picture *in, v90mfax_page *p)
{
    static const struct { int width, res; } w[] = { { 864, 3937 }, { 1024, 3937 }, { 1216, 3937 },
        { 1728, 7874 }, { 2048, 7874 }, { 2432, 7874 }, { 2592, 11811 }, { 3072, 11811 }, { 3648, 11811 },
        { 3456, 15748 }, { 4096, 15748 }, { 4864, 15748 } };
    unsigned i;
    p->width = in->width;
    if (in->type == 4) {
        p->xres = 8031; p->yres = j->yres; p->coding = j->coding;
        return in->width == 1728 || in->width == 2048 || in->width == 2432;
    }
    p->coding = in->type == 6 ? j->colour : j->grey;
    p->reserved[V90MFAX_PAGE_KIND] = (p->coding == V90MFAX_JPEG ? V90MFAX_K_TABLES : p->coding == V90MFAX_T44 ? V90MFAX_K_MMR : 0)
                                     | (in->type == 6 ? V90MFAX_K_COLOUR : 0);
    for (i = 0; i < sizeof w / sizeof *w; i++) if (w[i].width == in->width) p->xres = p->yres = w[i].res;
    return p->xres != 0;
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

/* page i as its file has it; as_is: it is a JBIG or JPEG file */
static int page_params(const job *j, int i, v90mfax_page *p, int *as_is)
{
    picture in;
    int c, ok;
    FILE *f;
    if (i >= j->files) return 0;
    memset(p, 0, sizeof *p);
    if (picture_open(&in, j->file[i])) {
        fclose(in.f);
        *as_is = 0;
        return picture_params(j, &in, p);
    }
    if (!(f = fopen(j->file[i], "rb"))) return 0;
    c = getc(f);
    rewind(f);
    ok = c == 0xFF ? jpeg_params(f, p) : jbig_params(f, j->yres, p);
    fclose(f);
    *as_is = 1;
    return ok;
}

/* The page's row y, in its form. Of the picture the nearest row and pixels
 * are taken: a page made smaller loses thin lines, as in any plain fax. Grey
 * becomes black dots of many sizes, two in 8 by 8 pixels, as in a newspaper:
 * finely scattered pixels look better, but MH and MMR make more octets of
 * them than there were pixels */
static void make_row(job *j, int y)
{
    static const uint8_t screen[8][8] = {
        { 4, 16, 54, 62, 60, 48, 22, 6 }, { 18, 28, 38, 52, 50, 36, 30, 20 }, { 44, 34, 24, 10, 12, 26, 32, 42 }, { 58, 46, 8, 0, 2, 14, 40, 56 },
        { 61, 49, 23, 7, 5, 17, 55, 63 }, { 51, 37, 31, 21, 19, 29, 39, 53 }, { 13, 27, 33, 43, 45, 35, 25, 11 }, { 3, 15, 41, 57, 59, 47, 9, 1 } };
    const int soft = j->form.coding >= V90MFAX_JPEG, colour = j->form.reserved[V90MFAX_PAGE_KIND] & V90MFAX_K_COLOUR;
    const int type = j->in.type, w = j->form.width, w0 = j->in.width, y0 = (int)((long long)y * j->in.height / j->rows);
    const size_t octets = type == 4 ? (size_t)(w0 + 7) / 8 : (size_t)w0 * (type == 6 ? 3 : 1);
    int x;
    if (y0 != j->have_row) {
        if (fseek(j->in.f, j->in.at + (long)octets * y0, SEEK_SET) || fread(j->src, 1, octets, j->in.f) != octets)
            memset(j->src, type == 4 ? 0 : 255, octets);        /* the file is too short: white */
        j->have_row = y0;
    }
    memset(j->row, 0, sizeof j->row);
    for (x = 0; x < w; x++) {
        const int x0 = (int)((long)x * w0 / w);
        const uint8_t *s = j->src + (type == 6 ? 3 * x0 : x0);
        int grey;
        if (type == 4) {
            if (j->src[x0 >> 3] >> (7 - (x0 & 7)) & 1) j->row[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
            continue;
        }
        if (soft && colour) { memcpy(j->row + 3 * x, s, 3); continue; }     /* only a P6 goes as colour */
        grey = type == 6 ? (77 * s[0] + 150 * s[1] + 29 * s[2]) >> 8 : s[0];
        if (soft) j->row[x] = (uint8_t)grey;
        else if (grey < 4 * screen[y & 7][x & 7] + 2) j->row[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
    }
}

/* ---- the sender's callbacks ---- */

static void coded(void *u, const uint8_t *data, size_t n)
{
    job *j = u;
    if (n > j->room - j->have) {
        size_t room = 2 * j->room + n;
        uint8_t *b = realloc(j->buf, room);
        if (!b) { j->short_of = 1; return; }
        j->buf = b; j->room = room;
    }
    memcpy(j->buf + j->have, data, n);
    j->have += n;
}

static void doc_close(job *j)
{
    if (j->raw) fclose(j->raw);
    if (j->in.f) fclose(j->in.f);
    v90mfax_enc_destroy(j->enc);
    v90mfax_pic_enc_destroy(j->pic);
    j->raw = j->in.f = NULL;
    j->enc = NULL; j->pic = NULL;
}

/* the page `at` from its first row, in the form j->form */
static int begin(job *j)
{
    const v90mfax_page *p = &j->form;
    doc_close(j);
    j->y = j->done = j->short_of = 0;
    j->have = j->pos = 0;
    if (j->as_is) return (j->raw = fopen(j->file[j->at], "rb")) != NULL;
    if (!picture_open(&j->in, j->file[j->at])) return 0;
    j->have_row = -1;
    if (p->coding >= V90MFAX_JPEG && j->in.type == 4) return 0;
    {
        /* as high on paper as it is wide */
        v90mfax_page o;
        memset(&o, 0, sizeof o);
        if (!picture_params(j, &j->in, &o)) return 0;
        j->rows = (int)((double)j->in.height * p->yres / o.yres * p->width / o.width * o.xres / p->xres + 0.5);
        if (j->rows < 1) j->rows = 1;
    }
    if (p->coding > V90MFAX_MMR) return (j->pic = v90mfax_pic_enc_create(p, j->rows, j->quality, coded, j)) != NULL;
    return (j->enc = v90mfax_enc_create(p->coding, p->width, p->yres)) != NULL;
}

static int doc_next(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    job *j = u;
    v90mfax_page own;
    int as_is;
    if (!page_params(j, want ? j->at : j->at + 1, &own, &as_is)) return 0;
    if (want) {
        /* a file that is coded already is not taken apart */
        if (as_is) return 0;
        j->form = *want;
    } else {
        j->at++;
        j->form = own;
        j->as_is = as_is;
    }
    *p = j->form;
    return begin(j);
}

static int doc_peek(void *u, v90mfax_page *p) { job *j = u; int as_is; return page_params(j, j->at + 1, p, &as_is); }
static void doc_rewind(void *u) { begin(u); }

static int doc_read(void *u, uint8_t *out, int max)
{
    job *j = u;
    int n = 0;
    if (j->as_is) return j->raw ? (int)fread(out, 1, (size_t)max, j->raw) : 0;
    while (n < max) {
        if (j->pos < j->have) { out[n++] = j->buf[j->pos++]; continue; }
        if (j->done || j->short_of || (!j->enc && !j->pic)) break;
        j->have = j->pos = 0;
        if (j->y < j->rows) make_row(j, j->y); else j->done = 1;
        if (j->pic) {
            if (j->done) v90mfax_pic_enc_end(j->pic); else v90mfax_pic_enc_row(j->pic, j->row);
        } else {
            uint8_t b[V90MFAX_ROW_MAX];
            int k = j->done ? v90mfax_enc_end(j->enc, b, sizeof b) : v90mfax_enc_row(j->enc, j->row, b, sizeof b);
            if (k > 0) coded(j, b, (size_t)k);
        }
        j->y++;
    }
    return n;
}

/* ---- the receiver's ---- */

/* The far end decides what it sends and for how long: with error correction a
 * page that never ends is good, block by block, and the library would go on
 * for 12 hours. The limits are ours to set */
static void enough(job *j, const char *what)
{
    if (j->stopping) return;
    fprintf(stderr, "too much: %s\n", what);
    j->stopping = 1;
    v90mfax_stop(j->fax);
}

/* a page that cannot be written: the far end must not hear that it is here */
static void unkept(job *j)
{
    if (!j->stopping) fprintf(stderr, "cannot write %s\n", j->name);
    j->stopping = 1;
    v90mfax_stop(j->fax);
}

static void passed(job *j, long ms) { if (ms >= j->max_ms) enough(j, "time"); }

static void row_in(void *u, const uint8_t *row, int bad)
{
    job *j = u;
    (void)bad;                          /* what could be made of it */
    /* in MMR one bit can be a row: octets alone are no limit */
    if (j->rows_in >= MAX_ROWS) { enough(j, "rows in a page"); return; }
    if (j->out && fwrite(row, 1, (size_t)j->out_octets, j->out) != (size_t)j->out_octets) unkept(j);
    j->rows_in++;
}

static void header(job *j)
{
    fprintf(j->out, "P%c\n%d %10ld\n", j->type, j->out_width, j->rows_in);
    if (j->type != '4') fprintf(j->out, "255\n");
}

static FILE *create(job *j, const char *ext)
{
    snprintf(j->name, sizeof j->name, "%s%d.%s", j->stem, j->number, ext);
    return fopen(j->name, "wb");
}

static void got_begin(void *u, const v90mfax_page *p)
{
    job *j = u;
    const int kind = p->reserved[V90MFAX_PAGE_KIND], again = p->reserved[V90MFAX_PAGE_AGAIN];
    j->rows_in = j->octets = 0;
    if (j->good >= j->max_pages || ++j->asks > 4 * (long)j->max_pages) enough(j, "pages");
    if (j->stopping) return;
    /* a page that was given up keeps its number and its file. Only the same
     * one once more may take its place */
    if (j->number && !j->taken) {
        if (again == V90MFAX_SAME_PAGE) fprintf(stderr, "page %d comes once more\n", j->number);
        else if (again == V90MFAX_MAYBE_SAME) fprintf(stderr, "page %d was refused: the next is that one again, or it is lost\n", j->number);
        else fprintf(stderr, "page %d was given up by the far end: what there is of it is kept\n", j->number);
    }
    if (again != V90MFAX_SAME_PAGE || !j->number || j->taken) j->number++;
    j->taken = 0;
    fprintf(stderr, "page %d begins: %d wide, %d rows a metre, coding %d", j->number, p->width, p->yres, p->coding);
    if (p->coding > V90MFAX_MMR) fprintf(stderr, " kind 0x%02x", (unsigned)kind);
    fprintf(stderr, "\n");
    if (p->coding > V90MFAX_MMR) {
        j->raw = create(j, p->coding == V90MFAX_JBIG ? "jbg" : p->coding == V90MFAX_JPEG ? "jpg" : p->coding == V90MFAX_T43 ? "t43" : "t44");
        j->pdec = v90mfax_pic_dec_create(p, MAX_ROWS, row_in, j);
    } else j->dec = v90mfax_dec_create(p->coding, p->width, row_in, j);
    j->type = p->coding < V90MFAX_JPEG ? '4' : kind & V90MFAX_K_COLOUR ? '6' : '5';
    j->out_width = p->width;
    j->out_octets = j->type == '4' ? (p->width + 7) / 8 : j->type == '5' ? p->width : 3 * p->width;
    j->out = create(j, j->type == '4' ? "pbm" : j->type == '5' ? "pgm" : "ppm");
    if (!j->out || (!j->dec && !j->pdec) || (p->coding > V90MFAX_MMR && !j->raw)) { unkept(j); return; }
    header(j);                          /* the height is put right at the end */
}

static void got_write(void *u, const uint8_t *b, int n)
{
    job *j = u;
    if ((j->octets += n) > j->max_octets) enough(j, "octets in a page");
    if (j->stopping) return;
    if (j->dec) v90mfax_dec_write(j->dec, b, (size_t)n);
    if (j->raw && fwrite(b, 1, (size_t)n, j->raw) != (size_t)n) unkept(j);
    if (j->pdec) v90mfax_pic_dec_write(j->pdec, b, (size_t)n);
}

static void got_end(void *u, int good, long rows, long bad)
{
    job *j = u;
    long wrong = 0;
    int broken = 0;
    (void)rows; (void)bad;
    if (!j->dec && !j->pdec) return;
    if (j->dec) v90mfax_dec_end(j->dec, &wrong);
    else broken = v90mfax_pic_dec_end(j->pdec, NULL) != V90MFAX_OK;
    v90mfax_dec_destroy(j->dec);
    v90mfax_pic_dec_destroy(j->pdec);
    j->dec = NULL; j->pdec = NULL;
    if (j->raw) { if (fclose(j->raw)) unkept(j); j->raw = NULL; }
    if (j->out) { rewind(j->out); header(j); if (fclose(j->out)) unkept(j); j->out = NULL; }
    if (j->stopping) good = 0;
    fprintf(stderr, "page %d ends: %s, %ld rows, %ld of them bad%s\n", j->number, good ? "good" : "not good", j->rows_in, wrong,
            broken ? "; its octets are no whole picture" : "");
    j->taken = good;
    if (good) j->good++;
}

/* ---- */

static void job_init(job *j)
{
    memset(j, 0, sizeof *j);
    j->at = -1; j->yres = 7700; j->coding = V90MFAX_MMR; j->quality = 75;
    j->grey = j->colour = V90MFAX_JPEG;
    j->max_pages = 200; j->max_octets = 16384 * 1024L; j->max_ms = 60 * 60000L;
}

static void set_sender(job *j, v90mfax_cfg *c)
{
    c->calling = 1;
    c->user = j;
    c->next_page = doc_next; c->peek_page = doc_peek; c->read = doc_read; c->rewind = doc_rewind;
    /* what doc_next can make of a page */
    if (c->ecm) c->codings |= 1u << V90MFAX_JBIG | 1u << V90MFAX_JPEG | 1u << V90MFAX_T43 | 1u << V90MFAX_T44;
}

static void set_receiver(job *j, v90mfax_cfg *c, int jbig, int jpeg, int more)
{
    c->user = j;
    c->page_begin = got_begin; c->write = got_write; c->page_end = got_end;
    if (jbig) c->codings |= 1u << V90MFAX_JBIG | V90MFAX_TAKES(V90MFAX_K_L0);
    if (more) c->codings |= 1u << V90MFAX_T43 | 1u << V90MFAX_T44;
    if (jpeg || more) {
        /* not V90MFAX_K_PLANES and _LONG: their memory is a page's of MAX_ROWS */
        c->codings |= 1u << V90MFAX_JPEG | V90MFAX_TAKES(V90MFAX_K_COLOUR | V90MFAX_K_12BIT | V90MFAX_K_FULL
                                                         | V90MFAX_K_ILLUM | V90MFAX_K_GAMUT);
        c->resolutions |= V90MFAX_RES_100 | V90MFAX_RES_300 | V90MFAX_RES_400;
    }
}

static const char *const END[] = { "ok", "running", "no answer", "not a fax", "incompatible", "training failed", "no reply",
                                   "page rejected", "far end disconnected", "lost", "stopped", "protocol",
                                   "page lost" };

int main(int argc, char **argv)
{
    static job j;
    v90mfax_cfg c;
    v90mfax_status st;
    v90mfax_t *f;
    int i, k, err, after = 0, jbig = 0, jpeg = 0, more = 0, layers = 0, sending, as_is;
    long ms = 0;
    uint8_t oct[320];
    int16_t x[160];
    char stem[900];
    job_init(&j);
    v90mfax_cfg_default(&c);
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        const char o = argv[i][1];
        if (o == 's') j.yres = 3850;
        else if (o == 'n') c.ecm = 0;
        else if (o == 't') c.tep = 1;
        else if (o == 'b') jbig = 1;
        else if (o == 'j') jpeg = 1;
        else if (o == 'm') more = 1;
        else if (o == 'k') layers = 1;
        else if (o == 'r' && i + 1 < argc) c.rates = (unsigned)atoi(argv[++i]);
        else if (o == 'c' && i + 1 < argc) j.coding = atoi(argv[++i]);
        else if (o == 'q' && i + 1 < argc) j.quality = atoi(argv[++i]);
        else if (o == 'l' && i + 1 < argc) {
            long kb, min;
            if (sscanf(argv[++i], "%d,%ld,%ld", &j.max_pages, &kb, &min) != 3 || kb < 1 || kb > 1000000 || min < 1 || min > 720) {
                fprintf(stderr, "fax_pipe: -l PAGES,KB,MINUTES\n");
                return 2;
            }
            j.max_octets = kb * 1024; j.max_ms = min * 60000;
        }
        else if (o == 'i' && i + 1 < argc) { strncpy(c.id, argv[++i], sizeof c.id - 1); c.id[sizeof c.id - 1] = 0; }
        else { fprintf(stderr, "fax_pipe: option %s?\n", argv[i]); return 2; }
    }
    if (argc - i < 2 || j.coding < 0 || j.coding > 2 || j.quality < 1 || j.quality > 100) {
        fprintf(stderr, "fax_pipe [options] send PAGE ... | receive DIR\n");
        return 2;
    }
    if (!c.ecm && j.coding == V90MFAX_MMR) j.coding = V90MFAX_MR;
    if (!c.ecm) jbig = jpeg = more = 0;
    c.codings = (2u << j.coding) - 1;
    sending = !strcmp(argv[i], "send");
    if (sending) {
        v90mfax_page p;
        if (jbig) j.coding = V90MFAX_JBIG;
        if (more) j.grey = j.colour = V90MFAX_T43;
        if (layers) j.colour = V90MFAX_T44;
        j.file = argv + i + 1; j.files = argc - i - 1;
        for (k = 0; k < j.files; k++)
            if (!page_params(&j, k, &p, &as_is)) {
                fprintf(stderr, "fax_pipe: %s is no PBM, PGM, PPM, JBIG or fax JPEG of a fax's width\n", j.file[k]);
                return 2;
            }
        set_sender(&j, &c);
    } else {
        snprintf(stem, sizeof stem, "%s/page-", argv[i + 1]);
        j.stem = stem;
        set_receiver(&j, &c, jbig, jpeg, more);
    }
    f = j.fax = v90mfax_create(&c, &err);
    if (!f) { fprintf(stderr, "fax_pipe: v90mfax_create gives %d\n", err); return 2; }
    /* half a second after the end the call is hung up */
    while (after < 25 && fread(oct, 1, sizeof oct, stdin) == sizeof oct) {
        for (k = 0; k < 160; k++) x[k] = (int16_t)(oct[2 * k] | oct[2 * k + 1] << 8);
        v90mfax_run(f, x, x, 160);
        for (k = 0; k < 160; k++) { oct[2 * k] = (uint8_t)(x[k] & 255); oct[2 * k + 1] = (uint8_t)(x[k] >> 8 & 255); }
        if (fwrite(oct, 1, sizeof oct, stdout) != sizeof oct || fflush(stdout)) break;
        if (v90mfax_ended(f) != V90MFAX_RUNNING) after++;
        if (!sending) passed(&j, ms += 20);
    }
    st.size = sizeof st;
    v90mfax_get_status(f, &st);
    fprintf(stderr, "RESULT %s pages=%d rate=%d ecm=%d far=\"%s\"", END[st.ended], st.pages, st.bitrate, st.ecm, st.far_id);
    if (st.snr_db10 >= 0) fprintf(stderr, " snr=%.1f", st.snr_db10 / 10.0);
    fprintf(stderr, "\n");
    v90mfax_destroy(f);
    doc_close(&j);
    free(j.buf);
    return st.ended != V90MFAX_DONE;
}
