#!/bin/sh
# make check-hot: are the functions that take time marked V90M_HOT
# (modem/compiler.h)? A program for a processor with a small fast memory puts
# the marked functions there; one that is missing still works, but slowly,
# and nothing else would tell.
#
#   tools/hot-check.sh [DIR]      DIR: where it builds (default build/hot)
#
# Builds the library for ARMv5 with the marks in a section of their own,
# replays whole simulated calls (start-up, data, a retrain, a renegotiation)
# and V.42 with its data flowing (rig/bench_hot.c) under qemu, and counts
# with tools/qprof the instructions of every function in every block of
# 10 ms. A program has to be done with each block before the next, so a
# function is judged by its worst block, however rare. Exit 1 when
#
#   - a function of the library without the mark takes more than HOT_ONE
#     instructions of some block, or
#   - all of them together take more than HOT_ALL of one.
#
# It prints too, without failing: the worst block of each part of each call
# and the function that takes most of it; the compiler's and the C library's
# functions that take more than HOT_ONE (no mark of ours can move them); the
# marked code's size; and the marked functions that no replay ran or that
# never took HOT_FEW, which may not need the mark.
#
# NOT COVERED: the calling side of every modulation but V.34, and answering
# every modulation but V.34, V.90, V.92 and x2 with the V.8 and V.42 of such a
# call. Their functions are not judged.
#
#   A5=<armv5 arm-linux-gcc>   default ../toolchains/armv5-eabi--uclibc--*
#   HOT_CFLAGS=...             the library's flags (default: v90d's for the box)
#   JOBS=4                     make -j
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT" || exit 1
unset MAKEFLAGS MFLAGS MAKELEVEL BUILD
A5=${A5:-$(ls -d "$ROOT"/../toolchains/armv5-eabi--uclibc--*/bin/arm-linux-gcc 2>/dev/null | head -1)}
[ -n "$A5" ] && [ -x "$A5" ] || { echo "hot-check: no armv5 compiler (A5=$A5)"; exit 1; }
QEMU=${QEMU:-qemu-arm-static}
JOBS=${JOBS:-4}
HOT_CFLAGS=${HOT_CFLAGS:-"-std=c99 -Os -ffunction-sections -fdata-sections -Wall -Wextra -Werror"}
HOT_ONE=${HOT_ONE:-2000}
HOT_ALL=${HOT_ALL:-15000}
HOT_FEW=${HOT_FEW:-500}
T=${A5%gcc}
W=${1:-build/hot}
mkdir -p "$W" || exit 1

# the host's recorder and counter, the target's library and program
( make -j"$JOBS" BUILD="$W/host" "$W/host/rec_orig" "$W/host/qprof" > "$W/host.log" 2>&1 ) & h=$!
( make -j"$JOBS" BUILD="$W/arm" CC="$A5" CFLAGS="$HOT_CFLAGS" EXTRA_CPPFLAGS="-include $ROOT/tools/hot_section.h" \
      "$W/arm/libv90modem.a" > "$W/arm.log" 2>&1 ) & a=$!
wait $h || { tail -5 "$W/host.log"; echo "hot-check: the host's tools did not build"; exit 1; }
wait $a || { tail -5 "$W/arm.log"; echo "hot-check: the library did not build"; exit 1; }
B=$W/bench_hot
"$A5" $HOT_CFLAGS -Iinclude -static -Wl,--gc-sections -o "$B" rig/bench_hot.c "$W/arm/libv90modem.a" -lm || exit 1

# every function of the program: H marked, U the library's without the mark,
# O not the library's
"${T}nm" "$W/arm/libv90modem.a" 2>/dev/null | awk '$2 ~ /^[tTwW]$/ { print $3 }' | sort -u > "$W/lib"
"${T}objdump" -h "$B" | awk '$2 == "v90m_hot" { print $4, $3 }' > "$W/range"
"${T}nm" -n "$B" | awk '$2 ~ /^[tTwW]$/ && $3 !~ /^\$/ { print $1, $3 }' > "$W/all"
# (addresses of eight hex digits: they compare as strings)
end=$(awk '{ print "0x" $1 " 0x" $2 }' "$W/range"); lo= hi=
[ -z "$end" ] || { lo=$(printf %08x "${end% *}"); hi=$(printf %08x $((${end% *} + ${end#* }))); }
awk -v lo="$lo" -v hi="$hi" 'FNR == NR { lib[$1] = 1; next }
     $1 "" != last "" { k = (lo != "" && $1 "" >= lo && $1 "" < hi) ? "H" : ($2 in lib) ? "U" : "O"; print $1, k, $2; last = $1 }' "$W/lib" "$W/all" > "$W/syms"
mark=$(awk '$2 == "bench_hot_mark" { print $1 }' "$W/all")
[ -n "$mark" ] || { echo "hot-check: no bench_hot_mark in $B"; exit 1; }

# replay NAME BENCH-ARGUMENTS
replay() {
    n=$1; shift
    { "$QEMU" -d in_asm,exec,nochain -D /dev/fd/3 "$B" "$@" 3>&1 > "$W/$n.out" 2> "$W/$n.err"; echo $? > "$W/$n.rc"; } \
    | "$W/host/qprof" "$mark" -peak -syms "$W/syms" -per "$W/$n.per" > "$W/$n.peak" || echo 1 > "$W/$n.rc"
}
CALLS="v34 v34-ec v34o v90 v92 x2"
for c in $CALLS; do
    case $c in v34-ec) set -- v34 "$W/$c.rec" ec rt ;; *) set -- $c "$W/$c.rec" rt ;; esac
    "$W/host/rec_orig" "$@" > "$W/$c.rec.log" || { cat "$W/$c.rec.log"; echo "hot-check: no recording of $c"; exit 1; } &
done
wait
for c in $CALLS; do [ -s "$W/$c.rec" ] || exit 1; done
rm -f "$W"/*.rc
replay v34 "$W/v34.rec" &
replay v34-ec -e -g "$W/v34-ec.rec" &
replay v90 "$W/v90.rec" &
replay v92 -9 "$W/v92.rec" &
replay v34o -o "$W/v34o.rec" &
replay x2 -x "$W/x2.rec" &
( for c in 0 1 2; do replay v42-$c -4 $c; done ) &
wait
ALL="$CALLS v42-0 v42-1 v42-2"
bad=0
for c in $ALL; do
    if [ "$(cat "$W/$c.rc" 2>/dev/null)" != 0 ] || ! grep -q '^kind ' "$W/$c.peak"; then
        echo "hot-check: the replay $c failed"; tail -2 "$W/$c.out" "$W/$c.err"; bad=1
    fi
done
[ $bad = 0 ] || exit 1

echo "== the worst 10 ms of each part, and the function that takes most of it"
for c in $ALL; do
    awk -v c="$c" 'FNR == NR { if ($1 == "phase") { at[++n] = $2; p = $0; sub(/^phase [0-9]+ /, "", p); name[n] = p } next }
         { while (i < n && $1 >= at[i + 1]) i++
           p = name[i]; if (!(p in m)) order[++k] = p
           if ($2 > m[p] + 0) { m[p] = $2; t[p] = $1; f[p] = $4; o[p] = $3 } }
         END { for (i = 1; i <= k; i++) { p = order[i]; printf "%-7s %-14s %8d instructions (block %d), %d of them %s\n", c, p, m[p], t[p], o[p], f[p] } }' "$W/$c.out" "$W/$c.per"
done

# "MOST KIND NAME CALL BLOCK", the worst of all replays
for c in $ALL; do awk -v c="$c" '$1 == "peak" { print $3, $5, $6, c, $4 }' "$W/$c.peak"; done \
| sort -rn | awk '!(($2, $3) in s) { s[$2, $3] = 1; print }' > "$W/worst"
echo "== not the library's, more than $HOT_ONE instructions of a block: for the program's own linker file"
awk -v one="$HOT_ONE" '$2 == "O" && $1 > one && $3 !~ /^bench_/ { print "  " $3, $1 }' "$W/worst"
echo "== marked"
"${T}nm" -S "$B" | awk 'NF == 4 { print $1, $2, $4 }' > "$W/sizes"
awk -v few="$HOT_FEW" -v size="$(set -- $end; echo "${2:-0x0}")" '
    function hex(s,  i, v) { s = tolower(s); sub(/^0x/, "", s); for (i = 1; i <= length(s); i++) v = v * 16 + index("0123456789abcdef", substr(s, i, 1)) - 1; return v + 0 }
    FILENAME ~ /sizes$/ { sz[$1] = hex($2); next }
    FILENAME ~ /worst$/ { if ($2 == "H") w[$3] = $1; next }
    $2 == "H" { n++; if (!($3 in w)) { idle = idle " " $3; in_ += sz[$1] } else if (w[$3] < few) few_ = few_ " " $3 }
    END { printf "  %d functions, %d octets in this program (its linker drops none of a marked section)\n", n, hex(size)
          printf "  never ran here, %d octets:%s\n", in_, idle == "" ? " none" : idle
          printf "  never took %d instructions of a block:%s\n", few, few_ == "" ? " none" : few_ }' "$W/sizes" "$W/worst" "$W/syms"

echo "== without the mark"
awk -v one="$HOT_ONE" '$2 == "U" && $1 > one { printf "  %s takes %d instructions of a block (%s, block %d): mark it V90M_HOT\n", $3, $1, $4, $5; n++ }
     $2 == "U" && $1 <= one && !top { top = $3 " " $1 }
     END { if (!n) printf "  none over %d; the most: %s\n", one, top; exit n > 0 }' "$W/worst" || bad=1
m=$(for c in $ALL; do sed -n "s/^kind U \([0-9]*\) \([0-9]*\)/\1 $c, block \2/p" "$W/$c.peak"; done | sort -rn | head -1)
echo "  all together: at most ${m:-0}"
[ "${m%% *}" -le "$HOT_ALL" ] 2>/dev/null || [ -z "$m" ] || { echo "  that is over $HOT_ALL"; bad=1; }
echo "== not covered: calling but for V.34; V.21, V.22, V.23, V.32, V.FC, Bell, HST, K56flex; MNP"
[ $bad = 0 ] && echo "hot-check: passed" || echo "hot-check: FAILED"
exit $bad
