/* Both libraries in one call, as a program uses them: the modem answers, the
 * caller's V.8 says that it sends a fax, and the fax engine takes the call
 * over (v90m_set_fax_answer, V90MFAX_CFG_AFTER_V8). The caller is the
 * library's own Super G3 machine, which finds no V.34 in the JM and goes on
 * with T.30. The line is G.711 in blocks of 10 ms, and the call begins at
 * different places within a block. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "v90modem.h"
#include "v90mfax.h"
#include "test.h"

#define BLOCK 80
#define WIDTH 1728
#define ROWS  60
#define PAGES 2
#define DIS_AFTER 600           /* T.30 Figure F.5-10: 75 ms from the JM to DIS */

/* a row of page n */
static void draw(uint8_t *row, int n, int y)
{
    int x;
    memset(row, 0, WIDTH / 8);
    for (x = 60; x < WIDTH - 60; x++)
        if ((((x / 7) * 13 + (y / 3) * 29 + n * 5) & 15) < 4) row[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
}

/* ---- the caller's document */
static struct { int at, y, done, pos, len; v90mfax_enc_t *e; uint8_t buf[V90MFAX_ROW_MAX]; } doc;
static void doc_start(int coding)
{
    v90mfax_enc_destroy(doc.e);
    doc.e = v90mfax_enc_create(coding, WIDTH, 3850);
    doc.y = doc.done = doc.pos = doc.len = 0;
}
static int doc_page(v90mfax_page *p, int coding)
{
    memset(p, 0, sizeof *p);
    p->width = WIDTH; p->xres = 8031; p->yres = 3850; p->coding = coding;
    return 1;
}
static int doc_next(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    (void)u;
    if (!want && doc.at + 1 >= PAGES) return 0;
    if (!want) doc.at++;
    doc_start(want ? want->coding : V90MFAX_MH);
    return doc_page(p, want ? want->coding : V90MFAX_MH);
}
static int doc_peek(void *u, v90mfax_page *p) { (void)u; return doc.at + 1 < PAGES ? doc_page(p, V90MFAX_MH) : 0; }
static int doc_read(void *u, uint8_t *b, int max)
{
    int n = 0;
    (void)u;
    while (n < max) {
        uint8_t row[WIDTH / 8];
        if (doc.pos < doc.len) { b[n++] = doc.buf[doc.pos++]; continue; }
        if (doc.done) break;
        doc.pos = 0;
        if (doc.y < ROWS) { draw(row, doc.at, doc.y++); doc.len = v90mfax_enc_row(doc.e, row, doc.buf, sizeof doc.buf); }
        else { doc.len = v90mfax_enc_end(doc.e, doc.buf, sizeof doc.buf); doc.done = 1; }
    }
    return n;
}
static void doc_rewind(void *u) { (void)u; doc_start(V90MFAX_MH); }

/* ---- the called side: every row against the caller's */
static struct { v90mfax_dec_t *d; int page, y, wrong, ends, good; int again[8]; long rows; int run; v90mfax_t *f; } in;
static void in_row(void *u, const uint8_t *row, int bad)
{
    uint8_t want[WIDTH / 8];
    (void)u;
    draw(want, in.page, in.y++);
    if (bad || memcmp(row, want, sizeof want)) in.wrong++;
}
static void in_begin(void *u, const v90mfax_page *p)
{
    (void)u;
    if (in.ends < 8) in.again[in.ends] = p->reserved[V90MFAX_PAGE_AGAIN];
    if (in.ends && in.again[in.ends] == V90MFAX_NEXT_PAGE) in.page++;
    in.d = v90mfax_dec_create(p->coding, p->width, in_row, NULL);
    in.y = 0;
}
static void in_write(void *u, const uint8_t *b, int n) { (void)u; v90mfax_dec_write(in.d, b, (size_t)n); }
static void in_end(void *u, int good, long rows, long bad)
{
    v90mfax_status st;
    long b2;
    (void)u; (void)rows; (void)bad;
    in.rows = v90mfax_dec_end(in.d, &b2);
    v90mfax_dec_destroy(in.d);
    st.size = sizeof st; v90mfax_get_status(in.f, &st);
    in.run = st.reserved[V90MFAX_ST_BAD_RUN];
    in.ends++; in.good += good;
}

/* The call. hold: the program answers, each time late_ms after it was asked;
 * page 1 is refused once when again is 1. since: v90m_fax_since at the
 * hand-over; gap: the samples from the JM's last to the DIS's first */
typedef struct { int taken, since, gap, dis_is_v21; v90mfax_end caller, called; v90mfax_status sent, got; int asked; } outcome;

static outcome call(int shift, int ecm, int hold, int late_ms, int again)
{
    static const double hz[3] = { 1650, 1850, 2100 };
    static uint8_t rx[BLOCK], tx[BLOCK];
    static int16_t line_in[BLOCK], line_out[BLOCK];
    double re[3] = { 0, 0, 0 }, im[3] = { 0, 0, 0 };
    v90m_cfg g;
    v90m_t *m;
    v90mfax_cfg c;
    v90mfax_t *caller, *f = NULL;
    v90m_state st;
    outcome o;
    long t, jm = -1, dis = -1, asked_at = -1;
    int i, k, ends = 0, cfr = 0, over = 0;

    memset(&o, 0, sizeof o); o.since = o.gap = -1;
    memset(&in, 0, sizeof in);
    v90mfax_enc_destroy(doc.e); memset(&doc, 0, sizeof doc); doc.at = -1;
    v90m_cfg_default(&g);
    g.role = V90M_ROLE_ANSWER; g.modulations = V90M_MOD_V34 | V90M_MOD_V32BIS | V90M_MOD_V22;
    m = v90m_create(&g, NULL);
    CHECK(m && v90m_set_fax_answer(m, V90M_FAX_V27TER | V90M_FAX_V29 | V90M_FAX_V17) == V90M_OK);
    v90mfax_cfg_default(&c);
    c.calling = 1; c.rates |= V90MFAX_V34;
    c.next_page = doc_next; c.peek_page = doc_peek; c.read = doc_read; c.rewind = doc_rewind;
    caller = v90mfax_create(&c, NULL);
    CHECK(caller != NULL);
    memset(rx, 0xFF, sizeof rx); memset(tx, 0xFF, sizeof tx);
    for (t = 0; t < 8000L * 150 && over < 100; t += BLOCK) {
        if (!f) {
            v90m_process_g711(m, rx, tx, BLOCK);
            v90m_get_state(m, &st);
        } else {
            for (i = 0; i < BLOCK; i++) line_in[i] = v90m_g711_decode(0, rx[i]);
            v90mfax_run(f, line_in, line_out, BLOCK);
            for (i = 0; i < BLOCK; i++) tx[i] = v90m_g711_encode(0, line_out[i]);
            if (hold && asked_at < 0 && (!cfr || in.ends > ends)) asked_at = t;
            if (hold && asked_at >= 0 && t - asked_at >= late_ms * 8L) {
                int page = in.ends > ends;
                if (v90mfax_answer(f, page && again && in.ends == 1 ? V90MFAX_RTN : V90MFAX_OWN) == V90MFAX_OK) {
                    o.asked++;
                    if (page) ends = in.ends; else cfr = 1;
                }
                asked_at = -1;
            }
        }
        for (i = 0; i < BLOCK; i++) {
            int16_t x = v90m_g711_decode(0, tx[i]), y = 0;
            if (x && !f) jm = t + i;
            if (x && f && dis < 0) dis = t + i;
            if (dis >= 0 && t + i < dis + 1600)
                for (k = 0; k < 3; k++) {
                    double a = 6.283185307179586 * hz[k] * (double)(t + i) / 8000;
                    re[k] += x * cos(a); im[k] += x * sin(a);
                }
            if (t + i >= shift) v90mfax_run(caller, &x, &y, 1);
            rx[i] = v90m_g711_encode(0, y);
        }
        if (!f && st.end != V90M_END_NONE) {
            o.taken = st.end == V90M_END_FAX;
            if (!o.taken) break;
            o.since = v90m_fax_since(m);
            v90mfax_cfg_default(&c);
            c.page_begin = in_begin; c.write = in_write; c.page_end = in_end;
            c.ecm = ecm;
            c.reserved[V90MFAX_CFG_AFTER_V8] = DIS_AFTER - o.since;
            c.reserved[V90MFAX_CFG_HOLD] = hold;
            in.f = f = v90mfax_create(&c, NULL);
            CHECK(f != NULL);
            if (!f) break;
        }
        if (f && v90mfax_ended(f) != V90MFAX_RUNNING && v90mfax_ended(caller) != V90MFAX_RUNNING) over++;
    }
    if (dis >= 0) o.gap = (int)(dis - jm);
    for (k = 0; k < 3; k++) re[k] = re[k] * re[k] + im[k] * im[k];
    o.dis_is_v21 = re[0] + re[1] > 100 * re[2];
    o.sent.size = o.got.size = sizeof o.sent;
    v90mfax_get_status(caller, &o.sent); v90mfax_get_status(f, &o.got);
    o.caller = v90mfax_ended(caller); o.called = v90mfax_ended(f);
    v90mfax_destroy(caller); v90mfax_destroy(f); v90m_destroy(m);
    return o;
}

static void delivered(const char *what, const outcome *o, int ends, int good)
{
    printf("  %s: %d samples since the JM, DIS after %d, ended %d/%d, %d/%d pages\n", what, o->since, o->gap,
           o->caller, o->called, o->sent.pages, o->got.pages);
    CHECK_EQ_I(o->taken, 1); CHECK(o->since >= 0 && o->since < BLOCK);
    /* 75 ms +- 5 ms; the first sample of V.21 may itself be silence */
    CHECK(o->gap >= DIS_AFTER - 2 && o->gap <= DIS_AFTER + 4);
    CHECK_EQ_I(o->dis_is_v21, 1);
    CHECK_EQ_I(o->caller, V90MFAX_DONE); CHECK_EQ_I(o->called, V90MFAX_DONE);
    CHECK_EQ_I(o->sent.pages, PAGES); CHECK_EQ_I(o->got.pages, PAGES);
    CHECK(o->sent.bitrate <= 14400);
    CHECK_EQ_I(in.ends, ends); CHECK_EQ_I(in.good, good); CHECK_EQ_I(in.wrong, 0); CHECK_EQ_I(in.y, ROWS); CHECK_EQ_I(in.rows, ROWS);
    CHECK_EQ_I(in.run, 0);
}

/* The sender waits for the program (V90MFAX_CFG_HOLD, calling), late_ms each
 * time; the pages go at 9600 bit/s at most although both have more */
static int limited(void *u, v90mfax_page *p, const v90mfax_page *want)
{
    int more = doc_next(u, p, want);
    p->reserved[V90MFAX_PAGE_MAX_RATE] = 9600;
    return more;
}
static void held_sender(int late_ms)
{
    v90mfax_cfg c;
    v90mfax_t *caller;
    v90mfax_status st;
    int16_t a[BLOCK] = { 0 }, b[BLOCK] = { 0 };
    int asked = 0, waits = 0;
    long t;
    v90mfax_enc_destroy(doc.e); memset(&doc, 0, sizeof doc); doc.at = -1; memset(&in, 0, sizeof in);
    v90mfax_cfg_default(&c);
    c.page_begin = in_begin; c.write = in_write; c.page_end = in_end;
    in.f = v90mfax_create(&c, NULL);
    v90mfax_cfg_default(&c);
    c.calling = 1; c.ecm = 0; c.reserved[V90MFAX_CFG_HOLD] = 1;
    c.next_page = limited; c.peek_page = doc_peek; c.read = doc_read;
    caller = v90mfax_create(&c, NULL);
    CHECK(in.f && caller);
    for (t = 0; t < 8000L * 200 && v90mfax_ended(caller) == V90MFAX_RUNNING; t += BLOCK) {
        v90mfax_run(in.f, a, b, BLOCK);
        v90mfax_run(caller, b, a, BLOCK);
        if ((waits += BLOCK / 8) >= late_ms && v90mfax_answer(caller, V90MFAX_OWN) == V90MFAX_OK) { asked++; waits = 0; }
    }
    v90mfax_run(in.f, a, b, BLOCK);
    st.size = sizeof st; v90mfax_get_status(caller, &st);
    printf("  sending, %d ms late: ended %d/%d, %d pages at %d bit/s\n", late_ms, v90mfax_ended(caller), v90mfax_ended(in.f), st.pages, st.bitrate);
    CHECK_EQ_I(v90mfax_ended(caller), V90MFAX_DONE); CHECK_EQ_I(st.pages, PAGES); CHECK_EQ_I(st.bitrate, 9600); CHECK_EQ_I(asked, PAGES);
    CHECK_EQ_I(in.good, PAGES); CHECK_EQ_I(in.wrong, 0); CHECK_EQ_I(in.y, ROWS);
    v90mfax_destroy(caller); v90mfax_destroy(in.f);
}

int main(void)
{
    static const int shifts[4] = { 0, 17, 38, 71 };
    v90mfax_cfg c;
    outcome o;
    int i;

    printf("fax_call: from the modem's V.8 to the last page\n");
    for (i = 0; i < 4; i++) { o = call(shifts[i], i != 1, 0, 0, 0); delivered(i != 1 ? "a Super G3 caller" : "without error correction", &o, PAGES, PAGES); }

    printf("fax_call: the program answers\n");
    o = call(5, 0, 1, 0, 0); delivered("at once", &o, PAGES, PAGES); CHECK_EQ_I(o.asked, 1 + PAGES);
    o = call(5, 0, 1, 5000, 0); delivered("5 s late", &o, PAGES, PAGES); CHECK_EQ_I(o.asked, 1 + PAGES);
    CHECK_EQ_I(v90mfax_answer(NULL, V90MFAX_OWN), V90MFAX_EINVAL);
    /* the first page is refused; it may come again or be given up, and the
     * called side cannot know which */
    o = call(5, 0, 1, 1000, 1);
    printf("  refused: ended %d/%d, %d/%d pages\n", o.caller, o.called, o.sent.pages, o.got.pages);
    CHECK_EQ_I(o.taken, 1); CHECK(in.ends >= 2); CHECK_EQ_I(in.again[1], V90MFAX_MAYBE_SAME); CHECK_EQ_I(in.good, in.ends);
    CHECK_EQ_I(o.caller, V90MFAX_DONE); CHECK_EQ_I(o.called, V90MFAX_PAGE_LOST);
    held_sender(0); held_sender(4000);

    printf("fax_call: what is taken\n");
#define TAKEN(yes) do { v90mfax_t *f = v90mfax_create(&c, NULL); CHECK_EQ_I(f != NULL, yes); v90mfax_destroy(f); } while (0)
    v90mfax_cfg_default(&c);
    c.reserved[V90MFAX_CFG_AFTER_V8] = 1; TAKEN(1); c.reserved[V90MFAX_CFG_AFTER_V8] = 8000; TAKEN(1);
    c.reserved[V90MFAX_CFG_AFTER_V8] = 8001; TAKEN(0); c.reserved[V90MFAX_CFG_AFTER_V8] = -1; TAKEN(0);
    c.reserved[V90MFAX_CFG_AFTER_V8] = 1; c.rates |= V90MFAX_V34; TAKEN(0); c.rates = V90MFAX_RATES_ALL;
    c.calling = 1; c.next_page = doc_next; c.read = doc_read; TAKEN(0); c.reserved[V90MFAX_CFG_AFTER_V8] = 0; TAKEN(1);
    c.reserved[V90MFAX_CFG_HOLD] = 1; TAKEN(0); c.ecm = 0; TAKEN(1); c.calling = 0; TAKEN(1);
    c.reserved[V90MFAX_CFG_HOLD] = 2; TAKEN(0); c.reserved[V90MFAX_CFG_HOLD] = -1; TAKEN(0);
    c.reserved[V90MFAX_CFG_HOLD] = 1; c.ecm = 1; TAKEN(0);
    c.reserved[V90MFAX_CFG_HOLD] = 0; c.reserved[3] = 1; TAKEN(0);
    v90mfax_enc_destroy(doc.e);
    T_REPORT("test_fax_call");
}
