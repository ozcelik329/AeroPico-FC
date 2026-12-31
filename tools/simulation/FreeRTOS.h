#pragma once
#include <stdint.h>
using UBaseType_t = unsigned;
using TickType_t = uint32_t;
using StackType_t = uint32_t;
struct StaticTask_t { void (*entry)(void*); const char *name; uint32_t affinity; unsigned priority; };
using TaskHandle_t = StaticTask_t*;
constexpr TickType_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
