#include "RCPipeline.h"

#include "../../utils/FastMath.h"

static uint8_t clampChannel(uint8_t value) {
    return value > 7 ? 7 : value;
}

void RCPipeline::init(IRxDriver* rxDriver) {
    _rx = rxDriver;
    if (_rx) {
        _rx->init();
    }
    clearOverride();
    _state = failsafeState(millis());
}

RcInputState RCPipeline::failsafeState(uint32_t nowMs) const {
    RcInputState state;
    state.aileron = PWM_NEUTRAL;
    state.elevator = PWM_NEUTRAL;
    state.throttle = PWM_MIN;
    state.rudder = PWM_NEUTRAL;
    state.controlMode = getDefaultControlMode();
    state.failsafe = true;
    state.overrideActive = false;
    state.timestampMs = nowMs;
    return state;
}

RcInputState RCPipeline::update() {
    uint32_t nowMs = millis();

    if (_rx) {
        _rx->update();
    }

    if (AEROPICO_UNLIKELY(overrideActive() && (nowMs - _overrideLastMs > MAVLINK_RC_OVERRIDE_TIMEOUT_MS))) {
        clearOverride();
    }

    if (AEROPICO_UNLIKELY(!_rx || !_rx->isValid() || _rx->isFailsafe())) {
        _state = failsafeState(nowMs);
        return _state;
    }

    if (overrideActive()) {
        _state.aileron = _overrideAileron;
        _state.elevator = _overrideElevator;
        _state.throttle = _overrideThrottle;
        _state.rudder = _overrideRudder;
        _state.controlMode = getDefaultControlMode();
        _state.failsafe = false;
        _state.overrideActive = true;
        _state.timestampMs = nowMs;
        return _state;
    }

    _state.aileron = _rx->getChannel(_mapping.rollChannel);
    _state.elevator = _rx->getChannel(_mapping.pitchChannel);
    _state.throttle = _rx->getChannel(_mapping.throttleChannel);
    _state.rudder = _rx->getChannel(_mapping.yawChannel);
    // Retain the previous physical switch state inside the dead band.
    // After receiver loss or override there is no previous switch state.
    const uint16_t mode = _rx->getChannel(_mapping.modeChannel);
    if (mode >= RC_MODE_STABILIZE_THRESHOLD) _state.controlMode = ControlMode::Stabilize;
    else if (mode <= RC_MODE_MANUAL_THRESHOLD || _state.failsafe || _state.overrideActive)
        _state.controlMode = ControlMode::Manual;
    _state.failsafe = false;
    _state.overrideActive = false;
    // Polling a cached channel must never refresh the last physical frame.
    _state.timestampMs = _rx->lastValidMs();
    return _state;
}

RcInputState RCPipeline::getState() const {
    return _state;
}

void RCPipeline::applyMapping(const RcMapping& mapping) {
    _mapping.rollChannel = clampChannel(mapping.rollChannel);
    _mapping.pitchChannel = clampChannel(mapping.pitchChannel);
    _mapping.throttleChannel = clampChannel(mapping.throttleChannel);
    _mapping.yawChannel = clampChannel(mapping.yawChannel);
    if (_mapping.modeChannel != clampChannel(mapping.modeChannel)) {
        _state.controlMode = ControlMode::Manual;
    }
    _mapping.modeChannel = clampChannel(mapping.modeChannel);
}

void RCPipeline::setDefaultControlMode(ControlMode mode) {
    const uint8_t value = mode == ControlMode::Stabilize
        ? (uint8_t)ControlMode::Stabilize
        : (uint8_t)ControlMode::Manual;
    __atomic_store_n(&_defaultControlMode, value, __ATOMIC_RELEASE);
}

ControlMode RCPipeline::getDefaultControlMode() const {
    const uint8_t value = __atomic_load_n(&_defaultControlMode, __ATOMIC_ACQUIRE);
    return value == (uint8_t)ControlMode::Stabilize
        ? ControlMode::Stabilize
        : ControlMode::Manual;
}

void RCPipeline::setOverride(uint16_t aileron, uint16_t elevator, uint16_t throttle, uint16_t rudder) {
    _overrideLastMs = millis();
    _overrideAileron = AeroPicoFastMath::clampPwmUs(aileron);
    _overrideElevator = AeroPicoFastMath::clampPwmUs(elevator);
    _overrideThrottle = AeroPicoFastMath::clampPwmUs(throttle);
    _overrideRudder = AeroPicoFastMath::clampPwmUs(rudder);
    __atomic_store_n(&_overrideActive, true, __ATOMIC_RELEASE);
}

void RCPipeline::clearOverride() {
    __atomic_store_n(&_overrideActive, false, __ATOMIC_RELEASE);
}
