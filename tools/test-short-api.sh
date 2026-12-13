#!/bin/sh
# Reproduce a short comparison with a V.32 API test and an
# explicitly skipped one. A missing, different or failing test must fail.
set -eu
unset PAR_SHARD PAR_TIMES_OUT
cd "$(dirname "$0")/.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/host/log/api" "$d/target/arm_log" "$d/arm"
printf '%s\n' 'api_test_v32_slip api/test_v32_slip' 'api_test_slips api/test_slips' > "$d/host/log/entries.txt"
printf '%s\n' arm/api_test_slips > "$d/skip"
printf '%s\n' 'V.32bis drift' > "$d/host/log/api/test_v32_slip.log"
echo 0 > "$d/host/log/api/test_v32_slip.rc"
for test in v32_slip slips; do
    printf '%s\n' 'echo "V.32bis drift"' > "$d/arm/api_test_$test"
done
PAR_SKIP="$d/skip" PAR_API_KEYS=1 tools/par-run.sh "$d/target/arm_log" "sh" "" "$d/arm"/api_test_* >/dev/null
compare() { tools/short-cmp.sh "$d/host" "$d/target" "$d/skip"; }
compare >/dev/null
test "$(wc -l < "$d/target/arm_log/entries.txt")" -eq 1
log="$d/target/arm_log/api/test_v32_slip"
echo 1 > "$log.rc"
if compare >/dev/null; then exit 1; fi
echo 0 > "$log.rc"
echo different > "$log.log"
if compare >/dev/null; then exit 1; fi
echo "V.32bis drift" > "$log.log"
: > "$d/target/arm_log/entries.txt"
if compare >/dev/null; then exit 1; fi
