#!/bin/sh
# replay-v92-upstall.sh REPLAY: two V.92 calls whose PCM upstream slipped
# (#150), each replayed with the slip watch (V90M_OPT_UP_SLIP_REPAIR, -U)
# off and on. Bench calls of 2026-12-16: D-Modem (dmodemd, run as a black
# box) calling a v90d port over SIP and RTP, G.711 mu-law, through a relay
# that took samples out of the upstream (caller to us) once, 60 s after
# the caller's first packet:
#   - v92-up-slip1.raw.xz: one sample (the slip at about 56.7 s of the
#     file), cut from 1.79 to 66.50 s of the recording;
#   - v92-up-hole160.raw.xz: 160 samples, two packets of 10 ms without fill
#     (about 57.0 s), cut from 2.99 to 67.00 s.
# Each connected at V.92 44000/56000 (LC 56, M0 54, one constellation in
# every interval), and in the call every LAPM frame upstream was damaged
# from the slip on, with no retrain: the decoder out of step with the data
# frames, in step with the trellis frames, its error and bad frames too
# low for the point and frames watches. Only what we heard is kept (the
# sent half 0xFF: the replay, started with -s, makes the same decisions),
# and each file ends some 5 s after the slip's decision.
# The checks (v90m-replay -9 -r 3000 -s START, the call's settings):
#   - the watch off: one decision, v92_garbled, a retrain (rx_frames, PCM
#     upstream offered again), 4 to 7 s after the slip (the bits watch's
#     SUP92_GARBLED_S seconds); the replay's caller, as the recording's,
#     never trains again;
#   - the watch on: one decision, v92d_slip, a repair, under 3 s after the
#     slip, and nothing more to the end (with the decoder still out of
#     step the bits watch would ask for a retrain within 5 s): 0 retrains.
# Exit 1 on any failure.
R=${1:-}
[ $# -eq 1 ] || { echo "usage: test/fixtures/replay-v92-upstall.sh REPLAY" >&2; exit 2; }
case $R in /*) ;; *) R=$(pwd)/$R ;; esac
D=$(cd "$(dirname "$0")" && pwd)
tmp=${TMPDIR:-/tmp}/v90m-v92-upstall.$$
rm -rf "$tmp"; mkdir -p "$tmp" || exit 1
trap 'rm -rf "$tmp"' EXIT
cd "$tmp" || exit 1
fail=0
bad() { echo "  FAIL: $*"; fail=1; }

# one: NAME START SLIP_S_x10 OPTS; sets $out
one() {
    out=$1$4.txt
    # shellcheck disable=SC2086
    "$R" $4 -9 -r 3000 -s "$2" "$1.raw" > "$out" || bad "$1 $4: v90m-replay exit $?"
}
# a decision's time in tenths of a second (the first with rule $2 in $1)
dec_t() { sed -n "s/^ *\([0-9]*\)\.\([0-9]\)[0-9]* s    decision [0-9]*: $2,.*/\1\2/p" "$1" | head -1; }

for f in v92-up-slip1:4079:567 v92-up-hole160:4033:570; do
    n=${f%%:*}; r=${f#*:}; s=${r%%:*}; slip=${r#*:}
    xz -dc "$D/$n.raw.xz" > "$n.raw" || exit 1

    one "$n" "$s" "$slip" ""
    [ "$(grep -c 'decision [0-9]*:' "$out")" -eq 1 ] || bad "$n, watch off: not one decision"
    grep -q 'decision 1: v92_garbled, retrain (rx_frames); rx 44000 -> 0, tx 56000' "$out" || bad "$n, watch off: no v92_garbled retrain"
    t=$(dec_t "$out" v92_garbled)
    if [ -n "$t" ] && [ $((t - slip)) -ge 40 ] && [ $((t - slip)) -le 70 ]; then
        echo "  $n, watch off: v92_garbled, a retrain, $((t - slip))/10 s after the slip"
    else bad "$n, watch off: v92_garbled at ${t:-?}/10 s, the slip at $slip/10, want 4 to 7 s after"; fi
    grep -q '^modulation 7, 56000 bit/s down, 44000 up, .* 1 retrains, 0 renegotiations' "$out" || bad "$n, watch off: not V.92 44000 with 1 retrain"

    one "$n" "$s" "$slip" -U
    [ "$(grep -c 'decision [0-9]*:' "$out")" -eq 1 ] || bad "$n, watch on: not one decision"
    grep -q 'decision 1: v92d_slip, repair (rx_frames)' "$out" || bad "$n, watch on: no v92d_slip repair"
    t=$(dec_t "$out" v92d_slip)
    if [ -n "$t" ] && [ $((t - slip)) -ge 0 ] && [ $((t - slip)) -le 30 ]; then
        echo "  $n, watch on: v92d_slip, a repair, $((t - slip))/10 s after the slip; no retrain to the end"
    else bad "$n, watch on: v92d_slip at ${t:-?}/10 s, the slip at $slip/10, want under 3 s after"; fi
    grep -q '^modulation 7, 56000 bit/s down, 44000 up, .* 0 retrains, 0 renegotiations' "$out" || bad "$n, watch on: not V.92 44000 with no retrain"
    rm -f "$n.raw"
done

[ $fail -eq 0 ] && echo "replay V.92 upstream slips: pass"
[ $fail -eq 0 ] || { echo "REPLAY V.92 UPSTREAM SLIPS FAILED"; for o in ./*.txt; do echo "-- $o"; grep -E 'decision|^modulation' "$o"; done; exit 1; }
