/* Tests for V.8 CM/JM coding and framing. */
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/v8msg.h"
#include "../modem/v21.h"
#include "../sim/g711.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int has_flag(const uint8_t *b, int n)
{
    static const uint8_t f[8] = {0,1,1,1,1,1,1,0};
    int i;
    for (i = 0; i + 8 <= n; i++) if (!memcmp(b + i, f, 8)) return 1;
    return 0;
}

/* ---- CM against V.FC's calling tone ---- */

/* A detector of V.FC's 800 Hz as an answerer may have it: a phase locked
 * loop at 7200 samples a second and its in-phase product summed over blocks
 * of 20 ms. A block counts when the sum is that of a tone some 31 dB under
 * the CM or stronger; five in a row are the tone. The total power is not
 * looked at, so CM's own power at 800 Hz can pass. Loop gains in turns a
 * sample, for a CM of 1 RMS. */
#define VT_FS    7200
#define VT_BLOCK 144
#define VT_KP    0.01337
#define VT_KI    3.626e-6
#define VT_MIN   0.0191
#define VT_NSIN  4096
static float vt_x[8000];
static float vt_sin[VT_NSIN];

/* the longest run of counting blocks, 5 at most, in x[0..n) */
static int vt_run(const float *x, int n)
{
    double ph = 0, f = 0;
    int i, k, run = 0, best = 0;
    for (i = 0; i + VT_BLOCK <= n; i += VT_BLOCK) {
        double s = 0;
        for (k = 0; k < VT_BLOCK; k++) {
            int a;
            ph += 800.0 / VT_FS; ph -= floor(ph);
            a = (int)(ph * VT_NSIN);
            s += x[i + k] * vt_sin[(a + VT_NSIN / 4) % VT_NSIN];
            {
                double e = -x[i + k] * vt_sin[a % VT_NSIN];
                ph += f + VT_KP * e;
                f += VT_KI * e;
            }
        }
        if (s < 0) f = 0;
        run = s > VT_MIN * VT_BLOCK ? run + 1 : 0;
        if (run > best) best = run;
        if (best >= 5) break;
    }
    return best;
}

/* one menu's CM, twice over, through G.711 and at 160 places of the block:
 * h[r] counts the places whose longest run is r */
static void vt_menu(const v8_menu_t *m, int cm, int alaw, int *h)
{
    static double in[8000], w[10][41];
    static int have;
    uint8_t oct[V8_MAX_OCTETS], bits[400];
    v21mod_t mod;
    int n, nb, pos = 0, i, k, ns, lead = 160, done;
    double p = 0;
    if (!have) {
        /* 8000 to 7200 samples a second: 41 taps for each of 9 places */
        for (i = 0; i < 9; i++) for (k = 0; k < 41; k++) {
            double t = k - 20 - i / 9.0, a = M_PI * 0.9 * t;
            w[i][k] = (fabs(t) < 1e-9 ? 0.9 : sin(a) / (M_PI * t)) * (0.5 + 0.5 * cos(M_PI * t / 21));
        }
        for (i = 0; i < VT_NSIN; i++) vt_sin[i] = (float)sin(2 * M_PI * i / VT_NSIN);
        have = 1;
    }
    n = cm ? v8_encode_cm(m, oct, V8_MAX_OCTETS) : v8_encode(m, oct, V8_MAX_OCTETS);
    nb = v8_frame(V8_SYNC_CM_JM, oct, n, bits, 400);
    v21mod_init(&mod, V21L_MARK, V21L_SPACE, 8000, 300, 5585);
    ns = lead + 2 * nb * 80 / 3;
    for (i = 0; i < ns + 40; i++) {
        int s = 0;
        if (i >= lead) { s = v21mod_tick(&mod, bits[pos], &done); if (done && ++pos == nb) pos = 0; }
        in[i] = alaw ? alaw_to_linear(linear_to_alaw(s)) : ulaw_to_linear(linear_to_ulaw(s));
        if (i >= lead && i < ns) p += in[i] * in[i];
    }
    p = 1 / sqrt(p / (ns - lead));
    for (i = 0; i * 10 / 9 + 21 < ns + 40; i++) {
        int at = i * 10 / 9, fr = i * 10 % 9;
        double y = 0;
        for (k = 0; k < 41; k++) if (at + k - 20 >= 0) y += in[at + k - 20] * w[fr][k];
        vt_x[i] = (float)(y * p);
    }
    n = i;
    for (i = 0; i < 144; i++) h[vt_run(vt_x + i, n - i)]++;
}

/* every menu of data modes: V.32, V.22, V.23, V.21 with or without V.34 or a
 * V.90 menu of either side or both */
static void vt_all(int cm, int alaw, int *fire, int *four)
{
    static const unsigned M[4] = { V8_MOD_V32, V8_MOD_V22, V8_MOD_V23, V8_MOD_V21 };
    int base, s, k, menus = 0;
    *fire = *four = 0;
    for (base = 0; base < 5; base++) for (s = 0; s < 16; s++) {
        v8_menu_t m;
        int h[6] = { 0, 0, 0, 0, 0, 0 };
        if (!base && !s) continue;
        memset(&m, 0, sizeof m);
        m.call_function = V8_CALLF_DATA; m.n_mod_octets = 3;
        m.has_prot = 1; m.prot = V8_PROT_LAPM;
        for (k = 0; k < 4; k++) if (s >> k & 1) m.modes |= (uint16_t)M[k];
        if (base) m.modes |= V8_MOD_V34;
        if (base > 1) {
            m.has_pcm = m.has_access = 1; m.pcm = (uint8_t)(base - 1);
            m.access = m.pcm & V8_PCM_DIGITAL ? V8_ACC_DIGITAL : 0;
        }
        vt_menu(&m, cm, alaw, h);
        *fire += h[5] > 0; *four += h[4] > 0; menus++;
    }
    CHECK_EQ_I(menus, 79);
}

int main(void)
{
    uint8_t oct[V8_MAX_OCTETS], bits[400];
    v8_menu_t m, d, local, jm;
    int n, nb, i;

    /* a V.34 data caller with LAPM: the well-known menu C1 45 13 90 2A */
    memset(&m, 0, sizeof m);
    m.call_function = V8_CALLF_DATA;
    m.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;
    m.n_mod_octets = 3;
    m.has_prot = 1; m.prot = V8_PROT_LAPM;
    n = v8_encode(&m, oct, V8_MAX_OCTETS);
    CHECK_EQ_I(n, 5);
    CHECK_EQ_I(oct[0], 0xC1);
    CHECK_EQ_I(oct[1], 0x45);
    CHECK_EQ_I(oct[2], 0x13);
    CHECK_EQ_I(oct[3], 0x90);
    CHECK_EQ_I(oct[4], 0x2A);

    /* a V.90 analogue caller: modn0 b5 set, pcm0 + access0 present */
    m.has_pcm = 1; m.pcm = V8_PCM_ANALOG;
    m.has_access = 1; m.access = 0;
    n = v8_encode(&m, oct, V8_MAX_OCTETS);
    CHECK_EQ_I(n, 7);
    CHECK_EQ_I(oct[1], 0x65);            /* PCM-present flag in modn0 */
    CHECK_EQ_I(oct[5], 0x27);            /* pcm0: tag 0111, b5 */
    CHECK_EQ_I(oct[6], 0x0D);            /* access0: tag 1011, analogue */

    /* decode round-trip */
    CHECK_EQ_I(v8_decode(oct, n, &d), 0);
    CHECK_EQ_I(d.call_function, V8_CALLF_DATA);
    CHECK_EQ_I(d.modes, m.modes);
    CHECK_EQ_I(d.n_mod_octets, 3);
    CHECK(d.has_pcm && d.pcm == V8_PCM_ANALOG);
    CHECK(d.has_prot && d.prot == V8_PROT_LAPM);
    CHECK(d.has_access && d.access == 0);

    /* unknown category (T.66 tag 0011... = 0x0C) and its extension are ignored */
    {
        uint8_t o2[6] = {0xC1, 0x0C, 0x13, 0x05 | 0x40, 0x13, 0x90};
        CHECK_EQ_I(v8_decode(o2, 6, &d), 0);
        CHECK_EQ_I(d.modes, V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21);
    }
    /* first category must be the call function */
    CHECK_EQ_I(v8_decode(oct + 1, n - 1, &d), -1);

    /* framing: 10 ones, sync 0000001111, then start + LSB-first octet + stop */
    nb = v8_frame(V8_SYNC_CM_JM, oct, 1, bits, 400);
    CHECK_EQ_I(nb, 30);
    {
        static const uint8_t want[30] = {1,1,1,1,1,1,1,1,1,1, 0,0,0,0,0,0,1,1,1,1,
                                         0, 1,0,0,0,0,0,1,1, 1};
        CHECK(!memcmp(bits, want, 30));
    }

    /* no HDLC flag in any repeated sequence, across all mode/option menus */
    {
        int bad = 0; unsigned mm;
        for (mm = 0; mm < 8192; mm++) {
            int rep;
            memset(&m, 0, sizeof m);
            m.call_function = (uint8_t)(mm & 7);
            m.modes = (uint16_t)(mm & ~1u);
            m.n_mod_octets = 3;
            m.has_pcm = 1; m.pcm = (uint8_t)((mm >> 3) & 7);
            m.has_prot = 1; m.prot = (uint8_t)((mm >> 6) & 7);
            m.has_access = 1; m.access = (uint8_t)((mm >> 9) & 7);
            n = v8_encode(&m, oct, V8_MAX_OCTETS);
            nb = 0;
            for (rep = 0; rep < 2; rep++)
                nb += v8_frame(V8_SYNC_CM_JM, oct, n, bits + nb, 400 - nb);
            if (has_flag(bits, nb)) bad++;
        }
        CHECK_EQ_I(bad, 0);
    }

    /* ---- JM derivation ---- */
    memset(&local, 0, sizeof local);
    local.call_function = V8_CALLF_DATA;
    local.modes = V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21;
    local.pcm = V8_PCM_DIGITAL;
    local.prot = V8_PROT_LAPM;
    local.access = V8_ACC_DIGITAL;

    /* V.90 analogue caller meets our digital modem */
    memset(&m, 0, sizeof m);
    m.call_function = V8_CALLF_DATA;
    m.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22;
    m.n_mod_octets = 3;
    m.has_pcm = 1; m.pcm = V8_PCM_ANALOG;
    m.has_access = 1;
    m.has_prot = 1; m.prot = V8_PROT_LAPM;
    v8_build_jm(&m, &local, &jm);
    CHECK_EQ_I(jm.call_function, V8_CALLF_DATA);
    CHECK_EQ_I(jm.modes, V8_MOD_V34 | V8_MOD_V22);
    CHECK_EQ_I(jm.n_mod_octets, 3);
    CHECK(jm.has_pcm && jm.pcm == V8_PCM_DIGITAL);
    CHECK(jm.has_access && (jm.access & V8_ACC_DIGITAL));
    CHECK(jm.has_prot && jm.prot == V8_PROT_LAPM);
    CHECK_EQ_I(v8_selected(&jm), V8_SEL_V90);

    /* plain V.34 caller (no PCM category): no PCM in JM, lowest item wins */
    m.has_pcm = 0; m.has_access = 0; m.has_prot = 0;
    v8_build_jm(&m, &local, &jm);
    CHECK(!jm.has_pcm && !jm.has_prot && !jm.has_access);
    CHECK_EQ_I(v8_selected(&jm), 1);     /* V.34 */

    /* V.22bis-only caller */
    m.modes = V8_MOD_V22; 
    v8_build_jm(&m, &local, &jm);
    CHECK_EQ_I(v8_selected(&jm), 4);

    /* PCM needs V.34 on both sides (V.8 6.3): without it, no PCM in JM */
    m.modes = V8_MOD_V22; m.has_pcm = 1; m.pcm = V8_PCM_ANALOG; m.has_access = 1;
    v8_build_jm(&m, &local, &jm);
    CHECK(!jm.has_pcm);
    CHECK_EQ_I(v8_selected(&jm), 4);

    /* nothing in common: same number of mod octets, all zero */
    m.modes = V8_MOD_V32; m.has_pcm = 0; m.n_mod_octets = 2;
    v8_build_jm(&m, &local, &jm);
    CHECK_EQ_I(jm.modes, 0);
    CHECK_EQ_I(jm.n_mod_octets, 2);
    CHECK_EQ_I(v8_selected(&jm), 0);

    /* unavailable call function: zero modes, no PCM (V.8 8.2.3) */
    m.call_function = 4; m.modes = V8_MOD_V34; m.n_mod_octets = 3;
    m.has_pcm = 1; m.pcm = V8_PCM_ANALOG;
    v8_build_jm(&m, &local, &jm);
    CHECK_EQ_I(jm.call_function, V8_CALLF_DATA);
    CHECK_EQ_I(jm.modes, 0);
    CHECK(!jm.has_pcm);

    /* the calling (analogue) side: V.90 / V.92 needs a digital modem at the
     * far end, so a JM naming "PCM analogue" only means V.34 */
    {
        v8_menu_t jm_v34_only;
        memset(&jm, 0, sizeof jm);
        jm.call_function = V8_CALLF_DATA; jm.n_mod_octets = 3;
        jm.modes = V8_MOD_V34 | V8_MOD_V22;
        jm_v34_only = jm;
        jm.has_pcm = 1; jm.pcm = V8_PCM_ANALOG;
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), v8_selected(&jm_v34_only));
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), V8_SEL_V34);
        jm.pcm = V8_PCM_DIGITAL;
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), v8_selected(&jm));
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), V8_SEL_V90);
        jm.pcm = V8_PCM_DIGITAL | V8_PCM_ANALOG;
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), V8_SEL_V90);
        jm.has_pcm = 0;
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), V8_SEL_V34);
        jm.modes = 0; jm.has_pcm = 1; jm.pcm = V8_PCM_ANALOG;
        CHECK_EQ_I(v8_selected_caller(&jm, V8_PCM_ANALOG), 0);
    }

    /* V.90 9.1.1: every offer of either end; side: ours when we answer */
    for (i = 0; i < 9; i++) {
        static const int side[9] = { 0, V8_PCM_ANALOG, V8_PCM_ANALOG, V8_PCM_DIGITAL, 0, V8_PCM_DIGITAL,
                                     V8_PCM_DIGITAL, V8_PCM_ANALOG, V8_PCM_DIGITAL };
        int ours = i / 3 + 1, far = i % 3 + 1;
        memset(&m, 0, sizeof m);
        m.call_function = V8_CALLF_DATA; m.modes = V8_MOD_V34; m.n_mod_octets = 3;
        m.has_pcm = m.has_access = 1; m.pcm = (uint8_t)far;
        local.modes = V8_MOD_V34; local.pcm = (uint8_t)ours;
        v8_build_jm(&m, &local, &jm);
        CHECK_EQ_I(jm.has_pcm, side[i] != 0); CHECK_EQ_I(jm.pcm, side[i]); CHECK_EQ_I(jm.has_access, side[i] != 0);
        CHECK_EQ_I(v8_selected(&jm), side[i] ? V8_SEL_V90 : V8_SEL_V34);
        /* the caller comes to the other side from that JM */
        CHECK_EQ_I(v8_pcm_side(far, jm.pcm, 1), side[i] ? V8_PCM_ANALOG + V8_PCM_DIGITAL - side[i] : 0);
        CHECK_EQ_I(v8_selected_caller(&jm, far), side[i] ? V8_SEL_V90 : V8_SEL_V34);
    }
    (void)i;

    /* the CM's order: access before PCM, all else as v8_encode has it */
    memset(&m, 0, sizeof m);
    m.call_function = V8_CALLF_DATA; m.n_mod_octets = 3;
    m.modes = V8_MOD_V34 | V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21;
    m.has_prot = 1; m.prot = V8_PROT_LAPM;
    m.has_pcm = 1; m.pcm = V8_PCM_ANALOG; m.has_access = 1;
    n = v8_encode_cm(&m, oct, V8_MAX_OCTETS);
    CHECK_EQ_I(n, 7);
    CHECK_EQ_I(oct[4], 0x2A); CHECK_EQ_I(oct[5], 0x0D); CHECK_EQ_I(oct[6], 0x27);
    CHECK_EQ_I(v8_decode(oct, n, &d), 0);
    CHECK_EQ_I(d.modes, m.modes);
    CHECK(d.has_pcm && d.pcm == m.pcm && d.has_access && d.access == 0 && d.has_prot && d.prot == V8_PROT_LAPM);

    /* no CM of ours holds the 800 Hz detector for five blocks, wherever its
     * blocks fall; the JM's order would */
    for (i = 0; i < 2; i++) {
        int f0, r0, f1, r1;
        vt_all(0, i, &f0, &r0); vt_all(1, i, &f1, &r1);
        printf("  %s, 79 menus, five blocks of 800 Hz: %d in the JM's order, %d in the CM's (four blocks: %d, %d)\n",
               i ? "A-law" : "mu-law", f0, f1, r0, r1);
        CHECK(f0 > 0); CHECK_EQ_I(f1, 0);
    }

    T_REPORT("v8msg");
}
