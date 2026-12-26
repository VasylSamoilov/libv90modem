#!/bin/sh
# Replay proof: every private recording through v90m-replay in eight flag sets
# (the K56flex ones with -K: 0.7.1's CL, as the recordings were answered; the
# V.92 ones with -Q: a caller's QC1a not taken, as they were answered);
# what the tool prints, the bits it decides and its exit code, hashed against
# test/golden/replay.sha256.
#
#   tools/replay-proof.sh check       replay all, compare with the manifest
#   tools/replay-proof.sh record      replay all, write the manifest
#   tools/replay-proof.sh diff REF    replay with this tree and with the tool
#                                     built from git REF (git archive), print
#                                     the first 20 lines of the diff of each
#                                     trace that differs; only the sets REF's
#                                     own proof has (hst: -H, new in 0.7.0)
#   tools/replay-proof.sh gough check|record
#                                     Gough Lui's recordings (GOUGH, default
#                                     ~/modem-research/ext/gough-lui/prepared/
#                                     gough-lui-v90-v92-modem-sounds; owner's
#                                     permission 2026-11-30): checked against
#                                     test/golden/gough-recs.sha256, each pair
#                                     converted (tools/g711pair2rec.py; a WAV's
#                                     two channels encoded to G.711, 0.9.0), the
#                                     Gough sets replayed into BUILD/gough/<set>/
#                                     <rec>.{txt,bits,rc} and hashed against
#                                     test/golden/gough.sha256
#   tools/replay-proof.sh gough-call
#                                     our calling side, open loop, on the
#                                     server channels (_L) of Gough's x2 and
#                                     K56flex recordings (tools/call_replay.c,
#                                     0.8.0 C1): BUILD/gough/call/<set>.txt,
#                                     information only (not hashed: the
#                                     client is not the answering side the
#                                     proofs hold still)
#   tools/replay-proof.sh scan TOOL [ARGS]
#                                     an offline scanner (BUILD/TOOL, made
#                                     here) over every recording of RECS and
#                                     the caller channels (_R) of the Gough
#                                     files listed: BUILD/scan/TOOL/<rec>.txt,
#                                     their hashes in BUILD/scan/TOOL.txt, each
#                                     one's last line printed. The only way a
#                                     scanner reaches a recording
#
# RP_EXTRA: flags added to every replay of this tree's tool (not REF's, in
# diff; record refuses it): RP_EXTRA=-E0 tools/replay-proof.sh diff REF, the
# echo search (0.9.0, #26; on by default since #69) off on every recording,
# against a REF from before #69 (where it was off); RP_EXTRA=-T, V.32's slip
# watch (0.9.0, #58), on every recording against REF without it.
#
# RECS (default /home/georgica/sync-build/live-050) holds the recordings; they
# are private and never in the repository: test/golden/recordings.sha256 is
# checked first. V90M_NO_RECS=1 skips the proof (exit 0). BUILD (default
# build) is where the tool is built and the outputs go: BUILD/replay/<set>/
# <rec>.{txt,bits,rc}. Every replay runs in a directory of its own (a tool
# without -b writes bits.txt where it runs). Manifest lines: "<sha256>  <set>/
# <rec>.<ext>", sorted.
set -u

# worker of run_all (xargs): SET REC, with RP_* in the environment
if [ "${1:-}" = --job ]; then
    set=$2; rec=$3
    # -Q: V.92's QC1a not taken (0.7.4's V90M_OPT_NO_QC), as the recordings
    # were answered; RP_Q= (empty) for a tool from before 0.7.4 (diff)
    q=${RP_Q--Q}
    # -O: the codec's offset not learnt (#175), as they were answered; RP_O=
    # (empty) for a tool from before it (diff)
    # -S: SUVd not after the caller's SUVu (#177), likewise; RP_S=
    # -J -J1: the 128 tap prefilter and TRN1d alone for the echo, likewise; RP_J=
    q="$q ${RP_O--O} ${RP_S--S} ${RP_J--J -J1}"
    case $set in
    base) o="" ;;       v92) o="-9 $q" ;;
    x2) o="-x" ;;       x2-v92) o="-x -9 $q" ;;
    # -K: 0.7.1's CL (0x42), as the recordings were answered; RP_K=-k for
    # a tool from before 0.7.2 (diff), whose -k was that CL
    k56) o="${RP_K:--K}" ;;      k56-v92) o="${RP_K:--K} -9 $q" ;;
    hst) o="-H" ;;
    # HST through the V.42 XID offered too (0.8.0): the same as hst for
    # every caller whose XID has no USR set
    hstx) o="-H -X" ;;
    *) exit 2 ;;
    esac
    w=$RP_OUT/$set/$rec.d
    mkdir -p "$w" || exit 2
    if [ "$RP_USEB" = 1 ]; then b="-b $RP_OUT/$set/$rec.bits"; else b=; fi
    # shellcheck disable=SC2086
    if command -v timeout >/dev/null 2>&1; then tm="timeout ${RP_TIMEOUT:-120}"; else tm=; fi
    (cd "$w" && env -u V92_TRACE -u RXBITS -u TXBITS -u TXOWN $tm "$RP_TOOL" $o ${RP_X:-} $b "$RP_RECS/$rec.raw" > "$RP_OUT/$set/$rec.txt" 2>&1
     r=$?; echo $r > "$RP_OUT/$set/$rec.rc"; [ -n "$tm" ] && [ $r -eq 124 ] && : > "$RP_OUT/$set/$rec.timeout")
    [ "$RP_USEB" = 1 ] || mv "$w/bits.txt" "$RP_OUT/$set/$rec.bits" 2>/dev/null || : > "$RP_OUT/$set/$rec.bits"
    [ -f "$RP_OUT/$set/$rec.bits" ] || : > "$RP_OUT/$set/$rec.bits"
    rm -rf "$w"
    exit 0
fi

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SELF=$ROOT/tools/replay-proof.sh
cd "$ROOT" || exit 1
BUILD=${BUILD:-build}
case $BUILD in /*) ;; *) BUILD=$ROOT/$BUILD ;; esac
RECS=${RECS:-/home/georgica/sync-build/live-050}
MAN=$ROOT/test/golden/replay.sha256
RECMAN=$ROOT/test/golden/recordings.sha256
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
SETS="base v92 x2 x2-v92 k56 k56-v92 hst hstx"
NSETS=8
export LC_ALL=C
mode=${1:-}
case $mode in
check|record) [ $# -eq 1 ] || mode= ;;
diff) [ $# -eq 2 ] || mode= ;;
gough) [ $# -eq 2 ] && { [ "$2" = check ] || [ "$2" = record ]; } || mode= ;;
gough-call) [ $# -eq 1 ] || mode= ;;
scan) [ $# -ge 2 ] || mode= ;;
*) mode= ;;
esac
[ -n "$mode" ] || { echo "usage: tools/replay-proof.sh check|record|diff REF|gough check|record|gough-call|scan TOOL [ARGS]" >&2; exit 2; }
GOUGH=${GOUGH:-$HOME/modem-research/ext/gough-lui/prepared/gough-lui-v90-v92-modem-sounds}
GMAN=$ROOT/test/golden/gough-recs.sha256
GOUT=$ROOT/test/golden/gough.sha256
gough_ok() { [ -d "$GOUGH" ] && (cd "$GOUGH" && sha256sum -c --quiet "$GMAN" >/dev/null 2>&1); }

# Gough's recordings as converted: REC LAW HEARD SENT (tools/g711pair2rec.py:
# LAW -a or -; HEARD, SENT under GOUGH, a G.711 file or WAV:channel), into
# BUILD/gough/rec/<rec>.raw. The PCtel's WAV has the caller on the left (the
# 2019 post), the 2016 set's G.711 files the caller on _R; both A-law (the
# PAP2T's G.711a)
GRECS='x2-42667-U - U/x2-42667_R.g711 U/x2-42667_L.g711
pctel-A -a pctel-handshake.wav:0 pctel-handshake.wav:1
agere-sv92-nc-A -a A/Agere-SV92-NC_R.g711 A/Agere-SV92-NC_L.g711'

# Gough's sets: SET RECORDING (BUILD/gough/rec/<rec>.raw) FLAGS. pctel and
# agere-nc (0.9.0): V.90 and V.92 callers whose INFO1a chose the upstream at
# 3429 (the recorded servers allowed it), each from its answer tone's
# onset less 1600
GSETS='x2u x2-42667-U -x -s 18400
pctel pctel-A -a -s 23040
agere-nc agere-sv92-nc-A -a -9 -s 26880'

# the calling side's sets: SET FILE FLAGS (call-replay)
CSETS='x2-call U/x2-42667_L.g711 -x
k56-call U/k56flex-48000_L.g711 -k
k56-call-a A/k56flex-48000_L.g711 -k -a'

if [ "$mode" = gough-call ]; then
    gough_ok || { echo "replay proof: Gough's recordings at $GOUGH are not those of test/golden/gough-recs.sha256"; exit 1; }
    make -s "$BUILD/call-replay" BUILD="$BUILD" >&2 || { echo "replay proof: building call-replay failed"; exit 1; }
    CO=$BUILD/gough/call
    rm -rf "$CO"; mkdir -p "$CO" || exit 1
    echo "$CSETS" | while read -r set f flags; do
        grep -q "  $f\$" "$GMAN" || { echo "replay proof: $f is not in test/golden/gough-recs.sha256"; exit 1; }
        # shellcheck disable=SC2086
        "$BUILD/call-replay" $flags "$GOUGH/$f" > "$CO/$set.txt" 2>&1 || { echo "replay proof: call-replay failed on $f"; exit 1; }
        echo "$set: $(head -1 "$CO/$set.txt"); $(tail -1 "$CO/$set.txt")"
    done
    exit 0
fi

if [ "$mode" = gough ]; then
    gough_ok || { echo "replay proof: Gough's recordings at $GOUGH are not those of test/golden/gough-recs.sha256"; exit 1; }
    case $BUILD in /*) ;; *) BUILD=$ROOT/$BUILD ;; esac
    make -s "$BUILD/v90m-replay" BUILD="$BUILD" >&2 || { echo "replay proof: build failed"; exit 1; }
    GO=$BUILD/gough
    rm -rf "$GO"; mkdir -p "$GO/rec" || exit 1
    echo "$GRECS" | while read -r rec law heard sent; do
        [ "$law" = - ] && law=
        # shellcheck disable=SC2086
        python3 -I "$ROOT/tools/g711pair2rec.py" $law "$GOUGH/$heard" "$GOUGH/$sent" "$GO/rec/$rec.raw" \
            > "$GO/rec/$rec.onset" || exit 1
    done || exit 1
    echo "$GSETS" | while read -r set rec flags; do
        mkdir -p "$GO/$set/$rec.d" || exit 1
        # shellcheck disable=SC2086
        (cd "$GO/$set/$rec.d" && env -u V92_TRACE -u RXBITS -u TXBITS -u TXOWN "$BUILD/v90m-replay" $flags -b "$GO/$set/$rec.bits" \
            "$GO/rec/$rec.raw" > "$GO/$set/$rec.txt" 2>&1; echo $? > "$GO/$set/$rec.rc")
        [ -f "$GO/$set/$rec.bits" ] || : > "$GO/$set/$rec.bits"
        rm -rf "$GO/$set/$rec.d"
    done
    (cd "$GO" && echo "$GSETS" | while read -r set rec flags; do
        echo "rec/$rec.onset"; echo "$set/$rec.txt"; echo "$set/$rec.bits"; echo "$set/$rec.rc"; done | sort -u | xargs sha256sum | sort -k2) \
        > "$BUILD/gough.sha256.now"
    if [ "$2" = record ]; then
        cp "$BUILD/gough.sha256.now" "$GOUT" && echo "replay proof: Gough sets recorded in test/golden/gough.sha256"; exit $?
    fi
    if cmp -s "$BUILD/gough.sha256.now" "$GOUT"; then echo "replay proof: Gough sets identical"; exit 0; fi
    echo "replay proof: Gough sets differ from test/golden/gough.sha256:"
    diff "$GOUT" "$BUILD/gough.sha256.now" | grep '^[<>]' | awk '{ print $3 }' | sort -u | sed 's/^/  /'
    exit 1
fi

if [ "${V90M_NO_RECS:-}" = 1 ]; then echo "replay proof: skipped (V90M_NO_RECS)"; exit 0; fi
if [ "$mode" = check ] && [ ! -f "$MAN" ]; then echo "replay proof: no test/golden/replay.sha256"; exit 1; fi
# a set the manifest has never recorded (a new one: record it first)
if [ "$mode" = check ]; then
    for s in $SETS; do
        grep -q "  $s/" "$MAN" || { echo "replay proof: no manifest lines for $s"; exit 1; }
    done
fi
[ -d "$RECS" ] || { echo "replay proof: no recordings in $RECS (V90M_NO_RECS=1 skips)"; exit 1; }
(cd "$RECS" && sha256sum -c --quiet "$RECMAN" >/dev/null 2>&1) || {
    echo "replay proof: the recordings in $RECS are not those of test/golden/recordings.sha256:"
    (cd "$RECS" && sha256sum -c "$RECMAN" 2>&1 | grep -v ': OK$' | head -10)
    exit 1
}
RECLIST=$(awk '{ sub(/\.raw$/, "", $2); print $2 }' "$RECMAN")

if [ "$mode" = scan ]; then
    tool=$2; shift 2
    case $BUILD in /*) ;; *) BUILD=$ROOT/$BUILD ;; esac
    make -s "$BUILD/$tool" BUILD="$BUILD" >&2 || { echo "replay proof: building $tool failed"; exit 1; }
    SO=$BUILD/scan/$tool
    rm -rf "$SO"; mkdir -p "$SO" || exit 1
    for r in $RECLIST; do
        "$BUILD/$tool" "$@" "$RECS/$r.raw" > "$SO/$r.txt" 2>&1 || { echo "replay proof: $tool failed on $r"; exit 1; }
    done
    if gough_ok; then
        for g in $(awk '{ print $2 }' "$GMAN" | grep '_R\.g711$'); do
            case $g in A/*) a=-a ;; *) a= ;; esac
            n=gough-$(echo "$g" | tr / - | sed 's/\.g711$//')
            # the other direction, when it is listed: -s
            l=$(echo "$g" | sed 's/_R\.g711$/_L.g711/'); grep -q "  $l\$" "$GMAN" && o="-s $GOUGH/$l" || o=
            # shellcheck disable=SC2086
            "$BUILD/$tool" $a -g $o "$@" "$GOUGH/$g" > "$SO/$n.txt" 2>&1 || { echo "replay proof: $tool failed on $g"; exit 1; }
        done
    else
        echo "replay proof: Gough's recordings not checked at $GOUGH: not scanned"
    fi
    (cd "$SO" && sha256sum -- *.txt) > "$BUILD/scan/$tool.txt"
    for f in "$SO"/*.txt; do printf '%s: %s\n' "$(basename "$f" .txt)" "$(tail -1 "$f")"; done
    exit 0
fi
NRUNS=$(( $(echo "$RECLIST" | wc -l) * NSETS ))
TMPDIR=${TMPDIR:-/tmp}; export TMPDIR
mkdir -p "$TMPDIR" "$BUILD" || exit 1

# run_all TOOL OUT USEB: every set and recording, in parallel
run_all() {
    rm -rf "$2"; mkdir -p "$2" || exit 1
    for s in $SETS; do mkdir -p "$2/$s"; done
    for s in $SETS; do for r in $RECLIST; do echo "$s $r"; done; done |
        RP_TOOL=$1 RP_OUT=$2 RP_USEB=$3 RP_X=${4:-} RP_RECS=$RECS xargs -P "$JOBS" -L 1 sh "$SELF" --job ||
        { echo "replay proof: a job failed to run"; exit 1; }
    if [ -n "$(find "$2" -name '*.timeout' | head -1)" ]; then
        echo "replay proof: replays timed out:"; find "$2" -name '*.timeout' | sort | head -10 | sed 's/^/  /'
        exit 1
    fi
}

# hashes OUT: the manifest of an output tree
hashes() {
    (cd "$1" && for s in $SETS; do for r in $RECLIST; do
        echo "$s/$r.txt"; echo "$s/$r.bits"; echo "$s/$r.rc"
    done; done | xargs sha256sum | sort -k2)
}

make -s "$BUILD/v90m-replay" BUILD="$BUILD" >&2 || { echo "replay proof: build failed"; exit 1; }
OUT=$BUILD/replay
run_all "$BUILD/v90m-replay" "$OUT" 1 "${RP_EXTRA:-}"
hashes "$OUT" > "$BUILD/replay.sha256.now"

case $mode in
record)
    [ -z "${RP_EXTRA:-}" ] || { echo "replay proof: RP_EXTRA set, manifest not written"; exit 1; }
    [ "$(wc -l < "$BUILD/replay.sha256.now")" -eq $((NRUNS * 3)) ] || { echo "replay proof: incomplete outputs, manifest not written"; exit 1; }
    cp "$BUILD/replay.sha256.now" "$MAN.new" && mv "$MAN.new" "$MAN" || exit 1
    echo "replay proof: $NRUNS runs recorded in test/golden/replay.sha256"
    ;;
check)
    if cmp -s "$BUILD/replay.sha256.now" "$MAN"; then
        echo "replay proof: $NRUNS runs identical"
        exit 0
    fi
    echo "replay proof: differs from test/golden/replay.sha256:"
    diff "$MAN" "$BUILD/replay.sha256.now" | grep '^[<>]' | awk '{ print $3 }' | sort -u | head -20 | sed 's/^/  /'
    n=$(diff "$MAN" "$BUILD/replay.sha256.now" | grep '^[<>]' | awk '{ print $3 }' | sort -u | wc -l)
    echo "replay proof: $n files differ"
    exit 1
    ;;
diff)
    ref=$2
    rd=$BUILD/replay-ref/$ref
    rm -rf "$rd"; mkdir -p "$rd" || exit 1
    git archive "$ref" | tar -x -C "$rd" || { echo "replay proof: no such ref $ref"; exit 1; }
    env -u BUILD make -s -C "$rd" BUILD=build build/v90m-replay >&2 || { echo "replay proof: building $ref failed"; exit 1; }
    # only the sets REF's own proof has (hst is new in 0.7.0)
    rs=
    for s in $SETS; do
        if grep -Eq "(^|[[:space:]])$s\) o=" "$rd/tools/replay-proof.sh" 2>/dev/null; then rs="$rs $s"
        else echo "replay proof: set $s is not in $ref, not compared"; fi
    done
    SETS=$rs
    NRUNS=$(( $(echo "$RECLIST" | wc -l) * $(echo $SETS | wc -w) ))
    ROUT=$rd/out
    # a tool from before 0.7.2 has no -K: its -k sent 0.7.1's CL
    grep -q -- '"-K"' "$rd/tools/v90m_replay.c" 2>/dev/null || { RP_K=-k; export RP_K; }
    # nor -Q before 0.7.4: it took no QC1a
    grep -q -- '"-Q"' "$rd/tools/v90m_replay.c" 2>/dev/null || { RP_Q=; export RP_Q; }
    # nor -O up to 0.10.2: it always left the offset in
    grep -q -- '"-O"' "$rd/tools/v90m_replay.c" 2>/dev/null || { RP_O=; export RP_O; }
    # nor -J, -J1 up to 0.10.3: 128 taps, and TRN1d alone, were all it had
    grep -q -- '"-J1"' "$rd/tools/v90m_replay.c" 2>/dev/null || { RP_J=; export RP_J; }
    # nor -S: its SUVd never waited
    grep -q -- '"-S"' "$rd/tools/v90m_replay.c" 2>/dev/null || { RP_S=; export RP_S; }
    run_all "$rd/build/v90m-replay" "$ROUT" 0
    hashes "$ROUT" > "$rd/hashes"
    nd=0
    for s in $SETS; do for r in $RECLIST; do
        for e in txt bits rc; do
            f=$s/$r.$e
            if ! cmp -s "$OUT/$f" "$ROUT/$f"; then
                nd=$((nd + 1))
                echo "--- $f differs from $ref"
                diff "$ROUT/$f" "$OUT/$f" | head -20
            fi
        done
    done; done
    # a run differs when any of its three files does
    nr=0
    for s in $SETS; do for r in $RECLIST; do
        for e in txt bits rc; do
            cmp -s "$OUT/$s/$r.$e" "$ROUT/$s/$r.$e" || { nr=$((nr + 1)); break; }
        done
    done; done
    echo "replay proof: $NRUNS runs, $nr differ from $ref"
    [ "$nr" -eq 0 ]
    ;;
esac
