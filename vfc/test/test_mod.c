/* v90d/vfc: the 3429-baud modulator against the spec's reference waveform
 * of vfc_p9 (vfc_ref_ans2p9.s16: the answerer's sequence 2 through E, then
 * 14000 data symbols, the waveform the Courier accepted; vfc_impl_spec.md
 * 5.1, 7.6, 11), built from the vectors' quadrants (part C2) and points
 * (vfc_data14400_p9.txt). Integer output: its checksum is golden. */
#include "test.h"
#include "tv.h"
#include "vfc_priv.h"

/* the reference's error, dB below its power; and the samples' checksum */
static double compare(const int16_t *got, const int16_t *ref, int n, uint32_t *sum)
{
    double e = 0, p = 0;
    int i;
    *sum = 2166136261u;
    for (i = 0; i < n; i++) {
        double d = (double)got[i] - ref[i];
        e += d * d; p += (double)ref[i] * ref[i];
        *sum = (*sum ^ (uint16_t)got[i]) * 16777619u;
    }
    return 10 * log10(e / p + 1e-30);
}

static void test_ans2p9(void)
{
    static uint8_t q[3000];
    static vfc_pt_t pts[7000];
    int16_t *ref, *got;
    int nref = tv_raw("vfc_ref_ans2p9.s16", &ref), nq = tv_quads("C2", q, 3000);
    int np = tv_points("vfc_data14400_p9.txt", pts, 7000), n, k = 0, peak = 0;
    vfc_mod_t m;
    uint32_t sum;
    double db;
    printf("modulator: vfc_p9's sequence 2, E and 14000 data symbols\n");
    CHECK_EQ_I(nq, 2267); CHECK_EQ_I(np, 6840); CHECK_EQ_I(nref, 37998);
    CHECK_EQ_I(q[2266], 1);     /* the last E symbol: qE = 1, so data at rot 3 (spec 7.6) */
    got = malloc((size_t)nref * sizeof *got);
    vfc_mod_init(&m, 4096);
    for (n = 0; n < nref; n++) {
        while (vfc_mod_want(&m) && k < nq + 14000) {
            if (k < nq) vfc_mod_push_q(&m, q[k]);
            else vfc_mod_push_pt(&m, VFC_R14400, pts[(k - nq) % np], 3);
            k++;
        }
        got[n] = vfc_mod_out(&m);
        if (abs(got[n]) > peak) peak = abs(got[n]);
    }
    db = compare(got, ref, nref, &sum);
    printf("  error %.1f dB under the reference, peak %d, checksum %08lx\n", db, peak, (unsigned long)sum);
    CHECK(db < -60);
    CHECK_EQ_I(k, nq + 14000);
    /* the training part alone, and the data part alone */
    db = compare(got, ref, 20 + 7 * 1500 / 3, &sum);
    CHECK(db < -60);
    db = compare(got + 6000, ref + 6000, nref - 6000, &sum);
    CHECK(db < -60);
    free(ref); free(got);
}

/* the gain: half of 4096 halves every sample (within the rounding) */
static void test_gain(void)
{
    vfc_mod_t a, b;
    int n, bad = 0;
    printf("modulator: gain\n");
    vfc_mod_init(&a, 4096); vfc_mod_init(&b, 2048);
    for (n = 0; n < 2000; n++) {
        int16_t ya, yb;
        if (vfc_mod_want(&a)) { vfc_mod_push_q(&a, (unsigned)n); vfc_mod_push_q(&b, (unsigned)n); }
        ya = vfc_mod_out(&a); yb = vfc_mod_out(&b);
        bad += abs(ya - 2 * yb) > 2;
    }
    CHECK_EQ_I(bad, 0);
}

#define PI_D 3.14159265358979323846
/* (0.9.0) a Rockwell modem's clock (vfc_mod_rockwell): the symbols go at
 * 77 / 180 a sample; S repeated (the first 4 of vfc_p9's sequence 2) puts
 * its lines at 1955.56 -+ 1711.11 Hz (244.44, 3666.67), ours at 1959.18
 * -+ 1714.29 (244.90, 3673.47); data at the same level as ours (its pulse,
 * a shaped root raised cosine, scaled to ours: tools/gen_tabs.py), within 0.3 dB */
static double line_hz(const int16_t *x, int n, double lo, double hi)
{
    double best = 0, at = lo, f;
    for (f = lo; f <= hi; f += 0.02) {
        double w = 2 * PI_D * f / 8000, c = 2 * cos(w), s0, s1 = 0, s2 = 0, pw;
        int i;
        for (i = 0; i < n; i++) { s0 = x[i] + c * s1 - s2; s2 = s1; s1 = s0; }
        pw = s1 * s1 + s2 * s2 - c * s1 * s2;
        if (pw > best) { best = pw; at = f; }
    }
    return at;
}

/* Normalised pulse autocorrelation at one and two symbol spacings.
 * The carrier rotation cancels within each phase. The former pulse had
 * 0.020 at one symbol, despite passing the level and clock checks. */
static double rw_corr(unsigned lag)
{
    double energy = 0, cross = 0;
    unsigned p, j, k;
    for (p = 0; p < VFC_PB_RW_PH; p++)
        for (j = 0; j < vfc_pb_rw_n[p]; j++)
            for (k = 0; k < 2; k++) {
                double x = vfc_pb_rw[p][j][k];
                energy += x * x;
                if (j + lag < vfc_pb_rw_n[p]) cross += x * vfc_pb_rw[p][j + lag][k];
            }
    return cross / energy;
}

static void test_rockwell(void)
{
    enum { N = 16000 };
    static uint8_t q[3000];
    static vfc_pt_t pts[7000];
    static int16_t ours[N], rw[N];
    int nq = tv_quads("C2", q, 3000), np = tv_points("vfc_data14400_p9.txt", pts, 7000), n, k, i;
    vfc_mod_t a, b;
    double e = 0, p = 0, lo_o, hi_o, lo_r, hi_r;
    printf("modulator: a Rockwell's clock\n");
    CHECK_EQ_I(nq, 2267); CHECK_EQ_I(np, 6840);
    CHECK(fabs(rw_corr(1) - 0.166) < 0.005);
    CHECK(fabs(rw_corr(2) - 0.016) < 0.005);
    /* S on and on: the lines */
    vfc_mod_init(&a, 4096); vfc_mod_init(&b, 4096); vfc_mod_rockwell(&b);
    for (n = 0, k = 0, i = 0; n < N; n++) {
        while (vfc_mod_want(&a)) vfc_mod_push_q(&a, q[k++ & 3]);
        while (vfc_mod_want(&b)) vfc_mod_push_q(&b, q[i++ & 3]);
        ours[n] = vfc_mod_out(&a); rw[n] = vfc_mod_out(&b);
    }
    CHECK_EQ_I((int)b.khi, (int)(77LL * N / 180));
    lo_o = line_hz(ours + 2000, N - 2000, 243, 247); hi_o = line_hz(ours + 2000, N - 2000, 3662, 3678);
    lo_r = line_hz(rw + 2000, N - 2000, 243, 247); hi_r = line_hz(rw + 2000, N - 2000, 3662, 3678);
    printf("  S's lines: ours %.2f and %.2f Hz, at a Rockwell's clock %.2f and %.2f\n", lo_o, hi_o, lo_r, hi_r);
    CHECK(fabs(lo_o - 244.90) < 0.1); CHECK(fabs(hi_o - 3673.47) < 0.1);
    CHECK(fabs(lo_r - 244.44) < 0.1); CHECK(fabs(hi_r - 3666.67) < 0.1);
    /* data: the level */
    vfc_mod_init(&a, 4096); vfc_mod_init(&b, 4096); vfc_mod_rockwell(&b);
    for (n = 0, k = 0, i = 0; n < N; n++) {
        while (vfc_mod_want(&a)) { vfc_mod_push_pt(&a, VFC_R14400, pts[k % np], 0); k++; }
        while (vfc_mod_want(&b)) { vfc_mod_push_pt(&b, VFC_R14400, pts[i % np], 0); i++; }
        ours[n] = vfc_mod_out(&a); rw[n] = vfc_mod_out(&b);
        if (n >= 400) { p += (double)ours[n] * ours[n]; e += (double)rw[n] * rw[n]; }
    }
    printf("  data: %.2f dB against ours\n", 10 * log10(e / p));
    CHECK(fabs(10 * log10(e / p)) < 0.3);
}

/* a message with coefficients, and their values: h[k] on the symbol 3 - k back */
static const uint32_t coef_rec[6] = { 0x5010b7, 0x907c5f, 0x104108, 0x4025c0, 0x803c29, 0x002dc0 };
static const int16_t coef_h[3][2] = { { 0x03b4, 0x1082 }, { -0x6bc4, -0x05c2 }, { 0x03a4, -0x12f8 } };

/* The precoder against the far end's receiver: the symbols sent through
 * 1 + h1 D + h2 D^2 + h3 D^3 are the points again, but for multiples of the
 * grid and the rounding, and no symbol is further than half a grid step
 * from its point. */
static void test_precoder(void)
{
    static const int8_t trn[4][2] = { { 3, 1 }, { -1, 3 }, { -3, -1 }, { 1, -3 } };
    static vfc_pt_t pts[7000];
    int np = tv_points("vfc_data14400_p9.txt", pts, 7000), n = 0, bad = 0, off = 0, moved = 0, i;
    double x[3][2] = { { 0, 0 } };
    vfc_mod_t m;
    printf("modulator: the precoder\n");
    vfc_mod_init(&m, 4096);
    vfc_mod_coef(&m, coef_rec);
    CHECK_EQ_I(m.coef, 1);
    for (i = 0; i < 3; i++) { CHECK_EQ_I(m.h[i][0], coef_h[i][0]); CHECK_EQ_I(m.h[i][1], coef_h[i][1]); }
    vfc_mod_precode(&m, 1);
    CHECK_EQ_I(m.pre, 1);
    while (n < 4000) {
        double u[2], y[2], k;
        (void)vfc_mod_out(&m);
        if (!vfc_mod_want(&m)) continue;
        if (n < 1000) {
            unsigned q = (unsigned)(n * n / 3) & 3u;
            u[0] = trn[q][0] * 2048; u[1] = trn[q][1] * 2048;
            vfc_mod_push_q(&m, q);
        } else {
            vfc_pt_t p = pts[(n - 1000) % np];
            if (n == 1000) { vfc_mod_precode(&m, 1); memset(x, 0, sizeof x); }
            u[0] = 256 * (p.x + p.y); u[1] = 256 * (p.y - p.x);
            vfc_mod_push_pt(&m, VFC_R14400, p, 3);
        }
        y[0] = m.x[2][0]; y[1] = m.x[2][1];
        for (i = 0; i < 2; i++) off += fabs(y[i] - u[i]) > 1024;
        moved += y[0] != u[0] || y[1] != u[1];
        for (i = 0; i < 3; i++) {
            y[0] += (x[i][0] * coef_h[i][0] - x[i][1] * coef_h[i][1]) / 32768;
            y[1] += (x[i][0] * coef_h[i][1] + x[i][1] * coef_h[i][0]) / 32768;
        }
        for (i = 0; i < 2; i++) { k = (y[i] - u[i]) / 2048; bad += fabs(k - floor(k + 0.5)) * 2048 > 0.51; }
        memmove(x[0], x[1], 2 * sizeof x[0]);
        x[2][0] = m.x[2][0]; x[2][1] = m.x[2][1];
        n++;
    }
    CHECK_EQ_I(bad, 0); CHECK_EQ_I(off, 0); CHECK(moved > 3900);
}

/* Coefficients too small to move a symbol: the same signal as without the
 * precoder. None at all, or ones that cannot be read: no precoder. */
static void test_precoder_level(void)
{
    static const uint32_t least[6] = { 0x500000, 0x900000, 0x100000, 0x400000, 0x800000, 0x008000 };
    static const uint32_t none[6] = { 0x500000, 0x900000, 0x100000, 0x400000, 0x800000, 0x000000 };
    uint32_t bad_rec[6];
    static vfc_pt_t pts[7000];
    int np = tv_points("vfc_data14400_p9.txt", pts, 7000), n, k = 0, bad = 0, r;
    int16_t h[VFC_NCOEF][2];
    vfc_mod_t a, b;
    printf("modulator: the precoder's level\n");
    vfc_mod_init(&a, 4096); vfc_mod_init(&b, 4096);
    vfc_mod_coef(&b, least); vfc_mod_precode(&b, 1);
    CHECK_EQ_I(b.pre, 1);
    for (n = 0; n < 20000; n++) {
        while (vfc_mod_want(&a)) {
            if (k < 1000) { vfc_mod_push_q(&a, (unsigned)(k * k / 3)); vfc_mod_push_q(&b, (unsigned)(k * k / 3)); }
            else {
                const vfc_rate_t *rt = &vfc_rates[(k / 1000) % 7];
                vfc_mod_push_pt(&a, rt, pts[k % np], (unsigned)k); vfc_mod_push_pt(&b, rt, pts[k % np], (unsigned)k);
            }
            k++;
        }
        bad += abs(vfc_mod_out(&a) - vfc_mod_out(&b)) > 2;
    }
    CHECK_EQ_I(bad, 0);
    vfc_mod_coef(&b, none); vfc_mod_precode(&b, 1);
    CHECK_EQ_I(b.pre, 0);
    CHECK_EQ_I(vfc_msg_coef(none, h), 1);
    for (r = 0; r < 3; r++) {
        memcpy(bad_rec, coef_rec, sizeof bad_rec);
        bad_rec[2] = r == 0 ? 0x504108 : r == 1 ? 0x144108 : 0x304108;     /* a tag twice, the zeros, no such tag */
        CHECK_EQ_I(vfc_msg_coef(bad_rec, h), 0);
        vfc_mod_coef(&b, bad_rec); vfc_mod_precode(&b, 1);
        CHECK_EQ_I(b.pre, 0);
    }
}

int main(void)
{
    test_ans2p9();
    test_gain();
    test_rockwell();
    test_precoder();
    test_precoder_level();
    T_REPORT("vfc test_mod");
}
