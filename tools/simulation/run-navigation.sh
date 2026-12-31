#!/usr/bin/env bash
# Build each profile in a separate directory so monitor and SIL-only
# control objects can never be accidentally reused between configurations.
set -euo pipefail
cd "$(dirname "$0")"
root=$(cd ../.. && pwd)
out=${OUT:-"$PWD/out/navigation"}
mkdir -p "$out"
out=$(cd "$out" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for profile in monitor active bench; do
    flags=''
    case "$profile" in
        active) flags='-DAEROPICO_NAV_OUTPUTS=1' ;;
        bench) flags='-DAEROPICO_BENCH=1' ;;
    esac
    mkdir -p "$work/$profile" "$out/$profile"
    cp -r ./*.h ./hardware ./pico ./gpsd Makefile nav_run.cpp nav_cases.sh "$work/$profile/"
    (
        cd "$work/$profile"
        make -j"${JOBS:-4}" ROOT="$root" RUNNER=nav_run.cpp EXTRA="$flags ${NAV_EXTRA:-}" > "$out/$profile/build.log" 2>&1 ||
            { tail -20 "$out/$profile/build.log"; exit 1; }
        OUT="$out/$profile" bash nav_cases.sh
    )
done
