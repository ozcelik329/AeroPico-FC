#!/usr/bin/env bash
# Compile the isolated shim and actual arm gate with a strict C++ frontend.
set -euo pipefail
cd "$(dirname "$0")/../.."
compiler="${CXX:-c++}"
flags=(-std=c++17 -DUNIT_TEST -Itest/native_include -Isrc -fsyntax-only)
printf '#include "hardware/i2c.h"\nstatic_assert(sizeof(uint) == sizeof(unsigned int));\n' |
    "$compiler" "${flags[@]}" -x c++ -
"$compiler" "${flags[@]}" src/core/flight/FlightManager.cpp
echo "PASS native portability ($compiler)"
