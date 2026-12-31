#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"/../..
program=$(mktemp)
trap 'rm -f "$program"' EXIT
g++ -std=c++17 -O2 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Isrc -Itest/native_include -DUNIT_TEST tools/simulation/nmea_corruption.cpp \
    src/drivers/gps/GpsParser.cpp -o "$program"
"$program" tools/simulation/gpsd/zed-f9p.nmea
