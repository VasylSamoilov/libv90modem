#!/bin/sh
# The check scripts fail when they have checked nothing: a tool that does not
# work, a list that is not there, a share without work must not end as a pass.
set -u
unset PAR_SHARD PAR_SKIP PAR_TIMES PAR_TIMES_OUT PAR_API_KEYS TARGETS GITHUB_ACTIONS
# (set in a git hook: the small repository below must be its own)
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_OBJECT_DIRECTORY GIT_COMMON_DIR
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
# and the nm make finds beside a compiler with a version in its name
want pass "check-fixed, the compiler's nm" sh -c 'unset MAKEFLAGS MFLAGS FIXED_NM
    for c in a-gcc a-gcc-13 a-gcc-12.3; do make -n check-fixed FIXED_CC=/gcc-9/bin/$c | grep -q "check-fixed.sh /gcc-9/bin/a-nm " || exit 1; done'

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
# another list, none of whose recordings is here: no failure, and no "pass" said
echo "none.raw.xz v34 modulation 1, 1 bit/s down, 1 up" > "$d/extra.txt"
want pass "fixtures, another list, no recording here" env V90M_FIXTURE_LIST="$d/extra.txt" test/fixtures/check.sh /bin/true
want pass "fixtures, the same: nothing replayed" sh -c 'V90M_FIXTURE_LIST="$1" test/fixtures/check.sh /bin/true | grep -q "nothing replayed"' sh "$d/extra.txt"

# tools/cost-check.sh: no target (A5: any program, none is run)
want fail "cost-check, no target" env A5=/bin/sh COUNTER=qprof TARGETS=" " tools/cost-check.sh check
# and since: a make that only prints counts stands for both halves, REF's
# (a tree elsewhere) and this tree's. Not outside a git checkout (a release's
# tarball): since has no REF there
if git rev-parse -q --verify HEAD >/dev/null 2>&1; then
    cat > "$d/make" <<'EOF'
#!/bin/sh
p=; for a; do [ "$p" = -C ] && dir=$a; p=$a; done
[ "$dir" = "$(pwd -P)" ] && half=now || half=ref
eval "v=\$$half"
case " $broken " in *" $half "*) case " ${which:-cost-v92a} " in *" $a "*) exit 1 ;; esac ;; esac
A="ARM instructions"
case $a in
cost-x2) echo "x2 data mode: $v $A"; echo "V.90 data mode: $v $A" ;;
cost-k56) echo "k56 data mode: $v $A" ;;
cost-v34) echo "V.34 data mode: $v $A"; echo "V.90 data mode: $v $A"; echo "V.34 data mode, the echo search on: $v $A"
    echo "V.34 data mode, the echo search on, our echo moved 160 samples at 10 s: $v $A" ;;
cost-v90a) for p in 0 100; do echo "V.90 downstream receiver, $p ppm: data mode $v $A; Sd and TRN1d (0.7 s) $v"; done ;;
cost-v90c) for p in 0 100; do echo "V.90 caller, $p ppm: data mode $v $A"; done ;;
cost-v92c) for p in 0 100; do echo "V.92 caller, $p ppm: data mode $v $A"; done ;;
cost-bell) for p in 103 212A; do echo "Bell $p caller: $v $A to data mode, $v in its first second"; done ;;
cost-hst) for p in forward back; do echo "cost-hst: holding $p 1 M/s ($v $A)"; done ;;
cost-hst-fwd) echo "HST forward receiver, 14400 data mode: $v $A"; echo "HST forward receiver, a switch by marks: $v $A, x" ;;
cost-hst-back) for p in 450 300; do echo "HST two back receivers, one band-pass, the caller at $p: $v $A"
    echo "HST back-channel detector, the caller at $p: $v $A"; done ;;
cost-v42) for p in "no compression" "V.42 bis" V.44; do echo "V.42, $p: $v $A"; done ;;
cost-x2-v42) for p in 32000 56000; do for c in none v42bis v44; do echo "x2 data mode at $p, V.42 $c: $v $A"; done; done ;;
cost-spec) echo "Spectrogram: $v ARM instructions" ;;
cost-v92a) echo "V.92 answering, PCM upstream: data mode $v ARM instructions" ;;
cost-v92al) echo "V.92 answering, PCM upstream, linear receive: data mode $v ARM instructions" ;;
*) exit 1 ;;
esac
EOF
    chmod +x "$d/make"
    since() { env A5=/bin/sh COUNTER=qprof COST_MAKE="$d/make" COST_DIR="$d/cost" ref=1000 now=1000 broken= "$@" tools/cost-check.sh since HEAD; }
    want pass "cost-check since, equal" since TARGETS="spec v92a"
    want fail "cost-check since, 2 % more" since TARGETS="spec v92a" now=1020
    want pass "cost-check since, REF has not what a bench uses" since TARGETS="spec v92a" broken=ref
    want fail "cost-check since, a bench broken in both" since TARGETS="spec v92a" broken="ref now"
    want fail "cost-check since, a bench broken here" since TARGETS="spec v92a" broken=now
    want fail "cost-check since, no such target" since TARGETS="spec nosuch"
    want fail "cost-check since, counts of 0" since TARGETS="spec v92a" ref=0 now=0
    want fail "cost-check since, no number" since TARGETS="spec v92a" ref= now=
    want fail "cost-check since, 0 here" since TARGETS="spec v92a" now=0
    want pass "cost-check since, a full run" since
    want pass "cost-check since, a full run, REF without one bench" since broken=ref which=cost-x2-v42
    want fail "cost-check since, a full run, most benches not over REF" since broken=ref \
        which="cost-x2 cost-k56 cost-v34 cost-v90a cost-v90c cost-v92c cost-v92a cost-v92al cost-bell cost-hst cost-hst-fwd cost-hst-back cost-x2-v42"
    want fail "cost-check since, its directory is left" sh -c 'ls -d "$1"/cost/since.*/' sh "$d"

    # REF's own lists of library files, not this tree's: a small repository
    # whose Makefile names its files one by one, with real make. Each count
    # needs every file of its directory in the list, as a link does
    g=$d/repo; mkdir -p "$g/tools" "$g/v42" "$g/api"; : > "$g/v42/a.c"; : > "$g/api/a.c"; : > "$g/api/a.h"
    cp tools/cost-check.sh "$g/tools/"
    lists() {       # V42_SRC API_SRC LIB_HDR
        { printf 'V42_SRC := %s\nAPI_SRC := %s\nLIB_HDR := %s\n' "$1" "$2" "$3"; cat <<'EOF'
all = @[ "$(sort $(1))" = "$(sort $(wildcard $(2)))" ] || { echo "$(2): not all in the list"; exit 1; }
cost-v42: $(V42_SRC)
	$(call all,$(V42_SRC),v42/*.c)
	@for p in "no compression" "V.42 bis" V.44; do echo "V.42, $$p: 1000 ARM instructions"; done
cost-hst: $(API_SRC) $(LIB_HDR)
	$(call all,$(API_SRC),api/*.c)
	$(call all,$(LIB_HDR),api/*.h)
	@for p in forward back; do echo "cost-hst: holding $$p 1 M/s (1000 ARM instructions)"; done
EOF
        } > "$g/Makefile"
    }
    commit() { (cd "$g" && git add -A . && git -c user.name=t -c user.email=t@localhost -c commit.gpgsign=false -c core.hooksPath=/dev/null commit -q -m "$1"); }
    small() { env A5=/bin/sh COUNTER=qprof COST_DIR="$d/cost" "$@" "$g/tools/cost-check.sh" since HEAD; }
    lists v42/a.c api/a.c api/a.h; (cd "$g" && git init -q) && commit one
    want pass "cost-check since, REF's lists as here" small TARGETS="v42 hst"
    : > "$g/v42/new.c"; lists "v42/a.c v42/new.c" api/a.c api/a.h
    want pass "cost-check since, a file new in V42_SRC" small TARGETS=v42
    : > "$g/api/new.c"; lists "v42/a.c v42/new.c" "api/a.c api/new.c" api/a.h
    want pass "cost-check since, a file new in API_SRC" small TARGETS=hst
    commit two; rm "$g/api/new.c" "$g/v42/new.c"; lists v42/a.c api/a.c api/a.h
    want pass "cost-check since, a file gone from V42_SRC" small TARGETS=v42
    want pass "cost-check since, a file gone from API_SRC" small TARGETS=hst
    commit three; : > "$g/api/new.h"; lists v42/a.c api/a.c "api/a.h api/new.h"
    want pass "cost-check since, a header new in LIB_HDR" small TARGETS=hst
    echo 'include nosuch.mk' > "$g/Makefile"; commit four; lists v42/a.c api/a.c "api/a.h api/new.h"
    want fail "cost-check since, REF's Makefile cannot be read" small TARGETS="v42 hst"

    # how many counts a full run must give and compare follows from the
    # benches there are: fewer of them, and v42's three counts four times
    full() {
        sed "s/^ALL=.*/ALL=\"$1\"/" tools/cost-check.sh > "$g/tools/cost-check.sh"; shift
        env A5=/bin/sh COUNTER=qprof COST_MAKE="$d/make" COST_DIR="$d/cost" ref=1000 now=1000 broken= "$@" "$g/tools/cost-check.sh" since HEAD
    }
    commit five
    most="x2 k56 v34 v90a v90c v92c v92a v92al bell hst hst-fwd hst-back x2-v42 spec"
    want pass "cost-check since, a full run of fewer benches" full "v42 hst spec"
    want pass "cost-check since, a full run of more benches" full "$most v42 v42 v42 v42"
    want fail "cost-check since, 12 of 48 counts not compared" full "$most v42 v42 v42 v42" broken=ref which=cost-v42
fi

[ $fail -eq 0 ] && echo "check-tools: $n cases, each passes or fails as it must"
exit $fail
