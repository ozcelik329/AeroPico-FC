#pragma once
#include <Arduino.h>
struct repeating_timer {};
using TimerFn = bool (*)(repeating_timer*);
static TimerFn mockTimer = nullptr;
static bool mockAcceptTimer = false;
static int64_t mockPeriod = 0;
inline bool add_repeating_timer_us(int64_t period, TimerFn fn, void*, repeating_timer*) {
    if (!mockAcceptTimer) return false;
    mockPeriod = period;
    mockTimer = fn;
    return true;
}
inline uint32_t time_us_32() { return (uint32_t)micros(); }
