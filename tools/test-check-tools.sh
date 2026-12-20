#!/bin/sh
# The check scripts fail when they have checked nothing: a tool that does not
# work, a list that is not there, a share without work must not end as a pass.
set -u
unset PAR_SHARD PAR_SKIP PAR_TIMES PAR_TIMES_OUT PAR_API_KEYS
cd "$(dirname "$0")/.." || exit 1
d=$(mktemp -d) || exit 1
trap 'rm -rf "$d"' EXIT
fail=0; n=0
# want pass|fail WHAT COMMAND...
want() {
    w=$1; what=$2; shift 2; n=$((n + 1))
    if "$@" > "$d/out" 2>&1; then r=pass; else r=fail; fi
    [ $r = "$w" ] || { echo "check-tools: $what: a $r, want a $w"; tail -2 "$d/out" | sed 's/^/    /'; fail=1; }
}

# tools/check-fixed.sh: an nm that works, none, one that fails, one that
# prints nothing, one that fails on an object's undefined symbols
mkdir "$d/obj"; : > "$d/obj/a.o"
nm() { printf '#!/bin/sh\n%s\n' "$2" > "$d/$1"; chmod +x "$d/$1"; }
nm nm-ok 'if [ "$1" = -u ]; then echo "         U memcpy"; else echo "00000000 T v90m_a"; fi'
nm nm-bad 'exit 1'
nm nm-empty 'exit 0'
nm nm-half 'if [ "$1" = -u ]; then exit 1; else echo "00000000 T v90m_a"; fi'
nm nm-float 'if [ "$1" = -u ]; then echo "         U __aeabi_fadd"; else echo "00000000 T v90m_a"; fi'
want pass "check-fixed" tools/check-fixed.sh "$d/nm-ok" "$d/obj" "$d/obj/a.o"
want fail "check-fixed, a float helper" tools/check-fixed.sh "$d/nm-float" "$d/obj" "$d/obj/a.o"
want fail "check-fixed, no such nm" tools/check-fixed.sh "$d/none" "$d/obj" "$d/obj/a.o"
want fail "check-fixed, nm fails" tools/check-fixed.sh "$d/nm-bad" "$d/obj" "$d/obj/a.o"
want fail "check-fixed, nm prints nothing" tools/check-fixed.sh "$d/nm-empty" "$d/obj" "$d/obj/a.o"
want fail "check-fixed, nm -u fails" tools/check-fixed.sh "$d/nm-half" "$d/obj" "$d/obj/a.o"

# tools/symmap.sh, at each build of the static library: the same nms
want pass "symmap" tools/symmap.sh "$d/nm-ok" "$d/obj/a.o"
want fail "symmap, no such nm" tools/symmap.sh "$d/none" "$d/obj/a.o"
want fail "symmap, nm fails" tools/symmap.sh "$d/nm-bad" "$d/obj/a.o"
want fail "symmap, nm prints nothing" tools/symmap.sh "$d/nm-empty" "$d/obj/a.o"

# tools/par-run.sh: a share, a skip list or a call that leaves no program
echo 'echo ran' > "$d/test_a"; echo test_a > "$d/skip"
want pass "par-run" tools/par-run.sh "$d/log" sh "" "$d/test_a"
want pass "par-run, share 1 of 2 of one program" env PAR_SHARD=1/2 tools/par-run.sh "$d/log" sh "" "$d/test_a"
want fail "par-run, share 2 of 2 of one program" env PAR_SHARD=2/2 tools/par-run.sh "$d/log" sh "" "$d/test_a"
want fail "par-run, all skipped" env PAR_SKIP="$d/skip" tools/par-run.sh "$d/log" sh "" "$d/test_a"
want fail "par-run, no program" tools/par-run.sh "$d/log" sh ""

# test/fixtures/check.sh: a list that is not there, one with no recording
: > "$d/empty.txt"
want fail "fixtures, no list" env V90M_FIXTURE_LIST="$d/none.txt" test/fixtures/check.sh /bin/true
want fail "fixtures, an empty list" env V90M_FIXTURE_LIST="$d/empty.txt" test/fixtures/check.sh /bin/true

# tools/cost-check.sh: no target (A5: any program, none is run)
want fail "cost-check, no target" env A5=/bin/sh COUNTER=qprof TARGETS=" " tools/cost-check.sh check

[ $fail -eq 0 ] && echo "check-tools: $n cases, each passes or fails as it must"
exit $fail
