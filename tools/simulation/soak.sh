#!/usr/bin/env bash
# 24 hours of simulated firmware operation. Does not open any serial device.
set -euo pipefail
cd "$(dirname "$0")"
out=${OUT:-"$PWD/out/soak"}
mkdir -p "$out"
make -j"${JOBS:-4}"
./run continuous 86400 "$out/24h.csv" "$out/24h.bin" >"$out/24h.log"
node replay.cjs ../aeropico-configurator/src/renderer/mavlink.js "$out/24h.bin" >"$out/24h.json"
python3 verify_soak.py "$out"
