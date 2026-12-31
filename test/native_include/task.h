#pragma once
#include <FreeRTOS.h>
#include <Arduino.h>
// No scheduler runs in the native tests. Call one control step at a time.
inline TickType_t xTaskGetTickCount() { return millis(); }
inline void vTaskDelayUntil(TickType_t* last, TickType_t period) { *last += period; }
