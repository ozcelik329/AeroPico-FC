#pragma once
#include <stdint.h>
using uint = unsigned int;
constexpr int clk_sys = 0;
inline uint32_t mockClockHz = 150000000;
inline uint32_t clock_get_hz(int) { return mockClockHz; }
