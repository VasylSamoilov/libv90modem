/* T.45, run-length colour coding (t45.h). */
#include <string.h>
#include "t45.h"

static int possible(const t45_cfg *c)
{
    return c->ncomp >= 1 && c->ncomp <= 255 && (c->complen == 1 || c->complen == 2 || c->complen == 4);
}

/* ---- to send ---- */

int t45_enc_init(t45_enc_t *e, const t45_cfg *c, t45_put_fn put, void *user)
{
    uint8_t h[6];
    if (!e || !c || !put || !possible(c)) return T45_EARG;
    memset(e, 0, sizeof *e);
    e->cfg = *c;
    e->put = put;
    e->user = user;
    e->left = c->nvals;
    h[0] = (uint8_t)c->ncomp;
    h[1] = (uint8_t)c->complen;
    h[2] = (uint8_t)(c->nvals >> 24);
    h[3] = (uint8_t)(c->nvals >> 16);
    h[4] = (uint8_t)(c->nvals >> 8);
    h[5] = (uint8_t)c->nvals;
    put(user, h, sizeof h);
    return 0;
}

/* a run of the value that waits: one octet for RUNLEN, or a 0 and two */
static void run_out(t45_enc_t *e, unsigned run)
{
    size_t n = (size_t)(e->cfg.ncomp * e->cfg.complen);
    e->out[0] = 0;
    e->out[1] = (uint8_t)(run >> 8);
    e->out[2] = (uint8_t)run;
    if (run > 255) e->put(e->user, e->out, n + 3);
    else e->put(e->user, e->out + 2, n + 1);
}

int t45_enc_value(t45_enc_t *e, const uint8_t *value, uint32_t run)
{
    size_t n = (size_t)(e->cfg.ncomp * e->cfg.complen);
    if (!value || e->done || run > e->left) return T45_EARG;
    if (!run) return 0;
    e->left -= run;
    if (e->run && memcmp(e->out + 3, value, n) != 0) {
        run_out(e, (unsigned)e->run);
        e->run = 0;
    }
    if (!e->run) memcpy(e->out + 3, value, n);
    /* what waits is never more than 65535 */
    while (run > 65535 - e->run) {
        run -= 65535 - e->run;
        run_out(e, 65535);
        e->run = 0;
    }
    e->run += run;
    return 0;
}

int t45_enc_end(t45_enc_t *e)
{
    if (e->done || e->left) return T45_EARG;
    if (e->run) run_out(e, (unsigned)e->run);
    e->done = 1;
    return 0;
}

/* ---- to receive ---- */

enum { ST_HEAD, ST_RUN, ST_RUN2, ST_RUN3, ST_VALUE, ST_DONE, ST_ERR };

int t45_dec_init(t45_dec_t *d, uint32_t max_values, t45_run_fn run, void *user)
{
    if (!d) return T45_EARG;
    memset(d, 0, sizeof *d);
    d->max = max_values ? max_values : 0xffffffffu;
    d->put = run;
    d->user = user;
    return 0;
}

static int header(t45_dec_t *d)
{
    const uint8_t *h = d->buf;
    t45_cfg c;
    c.ncomp = h[0];
    c.complen = h[1];
    c.nvals = (uint32_t)h[2] << 24 | (uint32_t)h[3] << 16 | (uint32_t)h[4] << 8 | h[5];
    if (!possible(&c) || c.nvals > d->max) return T45_EDATA;
    d->cfg = c;
    d->state = c.nvals ? ST_RUN : ST_DONE;
    return 0;
}

/* RUNLEN is here: the sum is looked at before the value is read */
static int run_in(t45_dec_t *d, unsigned run)
{
    if (run > d->cfg.nvals - d->values) return T45_EDATA;
    d->run = run;
    d->pos = 0;
    d->state = ST_VALUE;
    return 0;
}

int t45_dec_data(t45_dec_t *d, const uint8_t *data, size_t octets)
{
    int r = 0;
    while (octets && d->state < ST_DONE) {
        int v;
        if (d->state == ST_VALUE) {
            size_t want = (size_t)(d->cfg.ncomp * d->cfg.complen - d->pos), n = octets < want ? octets : want;
            memcpy(d->buf + d->pos, data, n);
            data += n;
            octets -= n;
            d->pos += (int)n;
            if (n < want) break;
            d->state = ST_RUN;
            if (d->run) {
                d->values += d->run;
                if (d->values == d->cfg.nvals) d->state = ST_DONE;
                if (d->put) d->put(d->user, d->buf, d->run);
            }
            continue;
        }
        v = *data++;
        octets--;
        switch (d->state) {
        case ST_HEAD:
            d->buf[d->pos] = (uint8_t)v;
            if (++d->pos == 6) r = header(d);
            break;
        case ST_RUN:
            if (v) r = run_in(d, (unsigned)v);
            else d->state = ST_RUN2;
            break;
        case ST_RUN2:
            d->run = (unsigned)v << 8;
            d->state = ST_RUN3;
            break;
        default:
            r = run_in(d, d->run | (unsigned)v);
        }
        if (r) { d->state = ST_ERR; return d->err = r; }
    }
    return d->state == ST_ERR ? d->err : d->state == ST_DONE;
}

int t45_dec_end(const t45_dec_t *d)
{
    return d->state == ST_DONE ? 0 : d->state == ST_ERR ? d->err : T45_ETRUNC;
}

const t45_cfg *t45_dec_info(const t45_dec_t *d) { return &d->cfg; }
uint32_t t45_dec_values(const t45_dec_t *d) { return d->values; }
