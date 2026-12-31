#include "FixedWingMixer.h"
#include "../safety/ArmDefs.h"
#include "../../utils/FastMath.h"
#include <cmath>

FixedWingMixer::FixedWingMixer() {
    settings.rollGain = 1.0f;
    settings.pitchGain = 1.0f;
    settings.yawGain = 1.0f;
    settings.aileronTrim = 0;
    settings.elevatorTrim = 0;
    settings.rudderTrim = 0;
    settings.throttleTrim = 0;
    settings.servoMin = PWM_MIN;
    settings.servoMax = PWM_MAX;
    settings.reverseAileron = false;
    settings.reverseElevator = false;
    settings.reverseRudder = false;
}

void FixedWingMixer::init() {
    // outputInit() SystemManager::init() tarafından çağrılıyor,
    // burada tekrar çağırmıyoruz.
}

void FixedWingMixer::setSettings(const MixerSettings& settings) {
    // Match the persisted parameter domain. Never exchange the endpoints
    // of a damaged setting or use an invalid map to produce motor output.
    const auto gainOk = [](float x) { return x >= 0.0f && x <= 2.0f; };
    const auto trimOk = [](int x) { return x >= -300 && x <= 300; };
    _valid = settings.servoMin >= PWM_MIN && settings.servoMin < PWM_NEUTRAL &&
             settings.servoMax <= PWM_MAX && settings.servoMax > PWM_NEUTRAL &&
             gainOk(settings.rollGain) && gainOk(settings.pitchGain) && gainOk(settings.yawGain) &&
             trimOk(settings.aileronTrim) && trimOk(settings.elevatorTrim) &&
             trimOk(settings.rudderTrim) && trimOk(settings.throttleTrim);
    if (_valid) this->settings = settings;
}

int FixedWingMixer::applyServoMix(int baseSignal, float correction, int trim, bool reverse) {
    // Reverse the requested deflection before imposing physical limits.
    // Clipping first would reduce travel at the longer end of an asymmetric range.
    float pulse = (float)(baseSignal + trim) + correction;
    if (reverse) pulse = 2.0f * PWM_NEUTRAL - pulse;
    if (pulse <= settings.servoMin) return settings.servoMin;
    if (pulse >= settings.servoMax) return settings.servoMax;
    return (int)roundf(pulse);
}

int FixedWingMixer::mapThrottle(uint16_t throttle) {
    // Keep the entire arm-gesture region at idle. Blend from idle to the
    // trimmed command at 1200 us so even positive trim has no step at arm.
    constexpr int rampEnd = 1200;
    static_assert(ARM_THROTTLE_MAX < rampEnd, "Throttle ramp requires an active interval");
    if (throttle <= ARM_THROTTLE_MAX) return PWM_MIN;
    if (throttle < rampEnd) {
        const int target = constrain(rampEnd + settings.throttleTrim, PWM_MIN, PWM_MAX);
        return PWM_MIN + (target - PWM_MIN) * ((int)throttle - ARM_THROTTLE_MAX) /
                         (rampEnd - ARM_THROTTLE_MAX);
    }
    return constrain((int)throttle + settings.throttleTrim, PWM_MIN, PWM_MAX);
}

static int mapPulse(uint16_t value) {
    return AeroPicoFastMath::pwmToRange(value, PWM_MIN, PWM_MAX);
}

MixerOutput FixedWingMixer::computeOutputs(uint16_t rawThrottle,
                                           float rollCorrection,
                                           float pitchCorrection,
                                           float yawCorrection,
                                           uint16_t inputAileron,
                                           uint16_t inputElevator,
                                           uint16_t inputRudder) {
    const float roll = rollCorrection * settings.rollGain;
    const float pitch = pitchCorrection * settings.pitchGain;
    const float yaw = yawCorrection * settings.yawGain;
    if (!_valid || !std::isfinite(roll) || !std::isfinite(pitch) || !std::isfinite(yaw))
        return {PWM_MIN, PWM_NEUTRAL, PWM_NEUTRAL, PWM_NEUTRAL};

    MixerOutput out;
    out.aileron = applyServoMix(mapPulse(inputAileron), roll, settings.aileronTrim,
                                settings.reverseAileron);
    out.elevator = applyServoMix(mapPulse(inputElevator), pitch, settings.elevatorTrim,
                                 settings.reverseElevator);
    out.rudder = applyServoMix(mapPulse(inputRudder), yaw, settings.rudderTrim,
                               settings.reverseRudder);
    out.throttle = mapThrottle(rawThrottle);
    return out;
}
