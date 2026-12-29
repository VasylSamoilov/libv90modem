/* The answerer's Phase 2 begins before our 75 ms of silence after CJ are
 * over, as on a line with next to no delay with an answerer that has taken
 * CJ by its first octets (V.34 11.2.1.1.1, V.90 9.2.2.1.1: the receiver
 * listens for INFO0 in that silence). The library's answerer with its own
 * silence cut short: V.34, V.90 and x2, both laws, reach data with the first
 * INFO0 of each side. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "origpair.h"

#define AMODES (ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | ANS_MODE_X2 | ANS_MODE_X2_ALAW)

/* early: samples taken off the answerer's silence */
static void early_call(const char *what, unsigned omodes, unsigned oopts, int alaw, int early)
{
    int cut = 0, sent = 0, ok;
    memset(&LC, 0, sizeof LC);
    LC.d_ac = LC.d_ca = 1;
    start(AMODES, omodes, oopts, alaw);
    while (L.n < 8000L * 40 && O.phase != ORIG_FAILED && A.phase != ANS_FAILED && !(orig_moving(&O) && answer_moving(&A))) {
        if (!cut && A.phase == ANS_V8 && A.v8.state == V8A_POST) { A.v8.t += early; cut = 1; }
        step();
        if (O.phase == ORIG_V34) sent = O.e.v34.p2.n_info0c;
        else if (O.phase == ORIG_V90 && O.e.v90.state == V90A_P2) sent = O.e.v90.p2.n_info0c;
    }
    ok = orig_moving(&O) && answer_moving(&A);
    printf("  %s, %s, %d samples early: data %d after %.1f s, INFO0 sent %d times, modulation %d\n", what,
           alaw ? "A-law" : "mu-law", early, ok, floor(L.n / 800.0) / 10, sent, O.modulation);
    CHECK(cut); CHECK(ok); CHECK_EQ_I(sent, 1);
}

int main(void)
{
    static const int e[] = { 0, 220, 400 };
    int k, a;
    for (a = 0; a < 2; a++)
        for (k = 0; k < 3; k++) {
            early_call("V.34", V8_MOD_V34, 0, a, e[k]);
            CHECK_EQ_I(O.modulation, ORIG_MOD_V34);
            early_call("V.90", V8_MOD_V34 | ORIG_MODE_V90, 0, a, e[k]);
            CHECK_EQ_I(O.modulation, ORIG_MOD_V90);
            early_call("x2", V8_MOD_V34 | ORIG_MODE_X2, X2C_OPT_ALAW, a, e[k]);
            CHECK_EQ_I(O.modulation, ORIG_MOD_X2);
        }
    T_REPORT("orig_early");
}
