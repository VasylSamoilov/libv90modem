#!/bin/sh
# tools/check-deps.sh BUILD
# The Makefile's own dependencies: a changed header (or source) rebuilds
# what is made from it. For each FILE below, `make -n -W FILE TARGETS`
# (FILE taken as new) must name every one of its TARGETS (their compile or
# link line, `-o TARGET `). The targets must be up to date first (make
# check has built them), or every one would be named anyway. Also check
# how many test runners write the sanitizer suite's shared log.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
B=${1:?usage: tools/check-deps.sh BUILD}
MK=${MAKE:-make}
cd "$ROOT" || exit 1
API_T="api_test_api api_test_ec_fields api_test_reneg api_test_restarts api_test_data_end api_test_diag api_test_neg api_test_qc api_test_mnp_call api_test_ec_hstlink api_test_answer_hst_1"
TOOLS="rec_orig rec_hst bench_hst"
fail=0; n=0
deps() {
    f=$1; shift; t=
    for x in "$@"; do t="$t $B/$x"; done
    if ! $MK -q --no-print-directory BUILD="$B" $t 2>/dev/null; then
        echo "deps: $t not up to date (run make check BUILD=$B first)"; fail=1; return
    fi
    out=$($MK -n --no-print-directory BUILD="$B" -W "$f" $t 2>&1) || { echo "deps: make -n -W $f failed"; fail=1; return; }
    for x in $t; do
        n=$((n + 1))
        case $out in *" -o $x "*) ;; *) echo "deps: $f changed, $x not rebuilt"; fail=1 ;; esac
    done
}
# the tools make check runs (test-fixtures) and the bench hashes use
deps include/v90modem.h $TOOLS
deps api/v90modem_fields.h $TOOLS
deps api/v90modem_priv.h $TOOLS
deps v42/v42.h $TOOLS
deps v42/v42.c $TOOLS
# the development archive's simulator objects and the API tests
deps sim/v92call.h obj/sim/v92call.o
deps sim/callpeer.h obj/sim/callpeer.o
deps v90/test/v90_dec.h obj/v90/test/v90_dec.o
deps v92/test/v92_info.h obj/v92/test/v92_info.o
deps test/test.h $API_T
deps sim/mnppeer.h api_test_mnp_call api_test_ec_hstlink
# the cost benches for ARM, each compiled from the sources in one command and
# kept between runs of tools/cost-check.sh: no cross compiler is needed to
# see what make would rebuild, an empty file stands for each
ARM_T="bench_v90.arm bench_v34.arm bench_v90a.arm bench_v90c.arm bench_bell.arm"
B0=$B; B=$B/deps-arm
mkdir -p "$B" || exit 1
for x in $ARM_T; do touch "$B/$x"; done
for h in modem/answer.h v34/v34.h v32/v32.h vfc/vfc.h v42/hst_link.h; do deps $h $ARM_T; done
B=$B0
[ $fail -eq 0 ] && echo "deps: $n rebuilds named, each where its header changed"
# With PAR, test-all already runs the API tests. A second runner can
# replace entries.txt while the first runner is reading it. Check the
# plan so the test needs neither a particular job order nor a full build.
for par in '' 4; do
    plan=$($MK -n --no-print-directory BUILD="$B" PAR="$par" SUBS= TESTS=test_g711 \
        API_TESTS=test_getters_compat check-ubsan 2>&1) || { echo "deps: check-ubsan dry run failed"; exit 1; }
    writers=$(printf '%s\n' "$plan" | grep -c 'tools/par-run[.]sh .*/ubsan/log ')
    if [ "$writers" -ne 1 ]; then
        echo "deps: check-ubsan PAR=$par has $writers runners writing the same log, expected one"
        fail=1
    fi
done
exit $fail
