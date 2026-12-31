#pragma once
#include <stdint.h>
using TickType_t = uint32_t;
constexpr TickType_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
