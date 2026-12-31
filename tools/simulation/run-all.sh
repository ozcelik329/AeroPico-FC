#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
root=${ROOT:-../..}
out=${OUT:-./out}
export ROOT="$root" OUT="$out"
make -j"${JOBS:-4}"
bash suite.sh continuous default battery bench board reset power radio stall overload faults combined
if [ "${CHECK_ELF:-0}" = 1 ]; then
    python3 arm_compare.py "$root" > "$out/arm-comparison.json"
fi
python3 verify.py "$out"
