#!/usr/bin/env bash
set -eu
ulimit -c 0
out=${OUT:-out/nav}
mkdir -p "$out"
for test in stale duplicate loss no-fix weak pilot rth glide rc overflow all-modules; do
    ./run "$test" "$out/$test.bin" >"$out/$test.log" 2>&1 || { tail -4 "$out/$test.log"; exit 1; }
    tail -1 "$out/$test.log"
done
