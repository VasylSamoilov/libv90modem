#!/bin/sh
# check.sh [--record] REPLAY: replay every fixture of fixtures.txt (all at
# once; one that is not here is a failure, in another list it is skipped)
# and check what the modem connected with against fixtures.txt, and the
# whole trace against golden/<name>.txt (cxa.raw.xz: golden/cxa.txt). Exit 1 on any difference. --record writes the traces
# to golden/ instead (the connection is still checked); a trace is
# re-recorded only when a change explains it, and the commit says why.
# V90M_FIXTURE_LIST (default fixtures.txt) and V90M_FIXTURE_DIR (default: this
# directory) name another list and the directory its recordings are in: that
# is how `make replay-extra` runs recordings kept out of the tree.
# -p10 among a recording's options: REPLAY-p10 replays it (Makefile).
rec=0
[ "${1:-}" = --record ] && { rec=1; shift; }
[ $# -eq 1 ] || { echo "usage: test/fixtures/check.sh [--record] REPLAY" >&2; exit 2; }
R=$1
case $R in /*) ;; *) R=$(pwd)/$R ;; esac
FD=${V90M_FIXTURE_DIR:-}
case $FD in ""|/*) ;; *) FD=$(pwd)/$FD ;; esac
cd "$(dirname "$0")" || exit 1
[ -n "$FD" ] || FD=$(pwd)
FL=${V90M_FIXTURE_LIST:-fixtures.txt}
tmp=${TMPDIR:-/tmp}/v90m-fixtures.$$
rm -rf "$tmp"; mkdir -p "$tmp" || exit 1
trap 'rm -rf "$tmp"' EXIT
list=$(grep -v '^#' "$FL" | grep .)
[ -n "$list" ] || { echo "fixtures: no recording named in $FL"; echo "FIXTURES FAILED"; exit 1; }

# replay each present fixture in the background: TMP/<name>.txt, .rc
while IFS= read -r line; do
    f=${line%% *}; n=${f%.raw.xz}
    [ -f "$FD/$f" ] || continue
    opts=$(echo "$line" | sed 's/^[^ ]* *//; s/ *modulation.*//')
    P=$R
    case " $opts " in *" -p10 "*) P=$R-p10; opts=$(echo " $opts " | sed 's/ -p10 / /') ;; esac
    # shellcheck disable=SC2086
    # in a directory of its own: v90m-replay writes bits.txt where it runs
    mkdir -p "$tmp/$n" || exit 1
    { xz -dc "$FD/$f" > "$tmp/$n/$n.raw" && (cd "$tmp/$n" && "$P" $opts "$n.raw") > "$tmp/$n.txt" 2>&1
      echo $? > "$tmp/$n.rc"; rm -f "$tmp/$n/$n.raw"; } &
done <<EOT
$list
EOT
wait

fail=0; ran=0; skipped=0
[ $rec -eq 1 ] && mkdir -p golden
while IFS= read -r line; do
    f=${line%% *}; n=${f%.raw.xz}
    if [ ! -f "$FD/$f" ]; then
        # fixtures.txt's recordings are in the repository: one that is not here was never checked
        if [ "$FL" = fixtures.txt ]; then echo "  FAIL $f: not here"; fail=1
        else echo "  $f: not here, skipped"; skipped=$((skipped + 1)); fi
        continue
    fi
    ran=$((ran + 1))
    want=$(echo "$line" | grep -o 'modulation [0-9]*, [0-9]* bit/s down, [0-9]* up')
    got=$(grep -o 'modulation [0-9]*, [0-9]* bit/s down, [0-9]* up' "$tmp/$n.txt" 2>/dev/null)
    rc=$(cat "$tmp/$n.rc" 2>/dev/null || echo none)
    if [ "$rc" != 0 ]; then echo "  FAIL $f: replay exit $rc"; fail=1; continue; fi
    if [ "$got" != "$want" ]; then echo "  FAIL $f: got \"$got\", want \"$want\""; fail=1; continue; fi
    if [ $rec -eq 1 ]; then
        cp "$tmp/$n.txt" "golden/$n.txt" || fail=1
        echo "  $f: $got; trace recorded in test/fixtures/golden/$n.txt"
    elif [ ! -f "golden/$n.txt" ]; then
        echo "  FAIL $f: no test/fixtures/golden/$n.txt"; fail=1
    elif cmp -s "golden/$n.txt" "$tmp/$n.txt"; then
        echo "  $f: $got; trace identical"
    else
        echo "  FAIL $f: $got, but the trace DIFFERS from test/fixtures/golden/$n.txt (- golden, + now; first 10 lines):"
        diff "golden/$n.txt" "$tmp/$n.txt" | grep '^[<>]' | head -10 | sed 's/^</    -/; s/^>/    +/'
        fail=1
    fi
done <<EOT
$list
EOT
if [ $fail -ne 0 ]; then echo "FIXTURES FAILED"; exit 1; fi
if [ $ran -eq 0 ]; then echo "fixtures: nothing replayed; $skipped not here, skipped"; exit 0; fi
echo "fixtures: $ran replayed, all pass$([ $skipped -eq 0 ] || echo "; $skipped not here, skipped")"
