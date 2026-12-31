#include "Output.h"
#include "board/Config.h"

namespace ServoPwm {
HALPwmOutputs safeOutputs() {
    return {PWM_MIN, PWM_NEUTRAL, PWM_NEUTRAL, PWM_NEUTRAL};
}

static uint16_t clampPulse(uint16_t pulse) {
    return constrain(pulse, (uint16_t)PWM_MIN, (uint16_t)PWM_MAX);
}

HALPwmOutputs clampOutputs(const HALPwmOutputs& outputs) {
    return {clampPulse(outputs.throttle), clampPulse(outputs.aileron),
            clampPulse(outputs.elevator), clampPulse(outputs.rudder)};
}

bool expired(uint32_t nowUs, uint32_t lastWriteUs) {
    return (uint32_t)(nowUs - lastWriteUs) >= TIMEOUT_US;
}
}
