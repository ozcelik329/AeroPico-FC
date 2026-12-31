#!/usr/bin/env bash
set -eu
root=${ROOT:-../..}
out=${OUT:-./out}
mkdir -p "$out"
for test in "$@"; do
    case "$test" in
       default|battery|bench|continuous) seconds=7200;;
       overload) seconds=180;;
       combined) seconds=600;;
       *) seconds=60;;
    esac
    time ./run "$test" "$seconds" "$out/$test.csv" "$out/$test.bin" >"$out/$test.log" || { echo "$test exited $?"; tail -28 "$out/$test.log"; exit 1; }
    node replay.cjs "$root/tools/aeropico-configurator/src/renderer/mavlink.js" "$out/$test.bin" > "$out/$test.json"
    grep -E '^RUN|^END|^CALIBRATION' "$out/$test.log"
done
