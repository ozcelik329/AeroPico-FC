#pragma once

#include "../hal/HAL_PWM.h"

// Values are in microseconds. The PIO program consumes three cycles per microsecond.
namespace ServoPwm {
constexpr uint32_t FRAME_US = 20000U;
constexpr uint16_t WRAP = FRAME_US - 1U;
constexpr uint32_t TIMEOUT_US = FRAME_US;

HALPwmOutputs safeOutputs();
HALPwmOutputs clampOutputs(const HALPwmOutputs& outputs);
bool expired(uint32_t nowUs, uint32_t lastWriteUs);
}
