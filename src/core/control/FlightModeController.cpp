#include "FlightModeController.h"
#include "board/Config.h"

static constexpr uint16_t RUDDER_CENTER_TOLERANCE_US = 100;

void FlightModeController::init() {
    _lastRcSampleMs = UINT32_MAX;
    transitionTo(FlightState::Standby, "initialized");
}

void FlightModeController::transitionTo(FlightState state, const char* reason) {
    _state = state;
    _transitionReason = reason;
    _armHoldStart = 0;
    _disarmHoldStart = 0;
    _armGestureReady = false;
}

void FlightModeController::update(uint16_t throttle, uint16_t rudder) {
    update(throttle, rudder, false);
}

void FlightModeController::update(uint16_t throttle, uint16_t rudder, bool failsafe) {
    update(throttle, rudder, failsafe, true);
}

void FlightModeController::update(uint16_t throttle, uint16_t rudder, bool failsafe, bool preflightOk) {
    update(throttle, rudder, failsafe, preflightOk, true);
}

void FlightModeController::update(uint16_t throttle, uint16_t rudder, bool failsafe,
                                  bool preflightOk, bool rcGesturesEnabled, uint32_t sampleMs) {
    const uint32_t now = sampleMs;
    const bool newSample = sampleMs != _lastRcSampleMs;
    _lastRcSampleMs = sampleMs;

    if (failsafe) {
        transitionTo(FlightState::Failsafe, "failsafe active");
        return;
    }

    if (_state == FlightState::Failsafe || _state == FlightState::Standby) {
        transitionTo(preflightOk ? FlightState::ReadyToArm
                                 : FlightState::PreflightBlocked,
                     preflightOk ? "preflight passed" : "preflight blocked");
    }

    if (_state != FlightState::ArmedManual) {
        if (!preflightOk) {
            if (_state != FlightState::PreflightBlocked) {
                transitionTo(FlightState::PreflightBlocked, "preflight blocked");
            }
            return;
        }
        if (_state != FlightState::ReadyToArm) {
            transitionTo(FlightState::ReadyToArm, "ready to arm");
        }
        // A held stick must not rearm after boot, failsafe, disarm or a
        // service operation. Only a fresh physical frame can release this lock.
        if (!rcGesturesEnabled || throttle >= ARM_THROTTLE_MAX) {
            _armGestureReady = false;
        } else if (newSample && rudder >= PWM_NEUTRAL - RUDDER_CENTER_TOLERANCE_US &&
                   rudder <= PWM_NEUTRAL + RUDDER_CENTER_TOLERANCE_US) {
            _armGestureReady = true;
        }
        if (_armGestureReady && rudder >= ARM_RUDDER_MIN) {
            if (_armHoldStart == 0) _armHoldStart = now;
            if (now - _armHoldStart >= ARM_HOLD_MS) {
                transitionTo(FlightState::ArmedManual, "arm gesture");
            }
        } else {
            _armHoldStart = 0;
        }
    } else {
        if (rcGesturesEnabled && throttle < ARM_THROTTLE_MAX && rudder <= DISARM_RUDDER_MAX) {
            if (_disarmHoldStart == 0) _disarmHoldStart = now;
            if (now - _disarmHoldStart >= ARM_HOLD_MS) {
                transitionTo(FlightState::ReadyToArm, "disarm gesture");
            }
        } else {
            _disarmHoldStart = 0;
        }
    }
}

bool FlightModeController::requestArm(bool preflightOk, bool failsafe, uint16_t throttle, const char** reason) {
    if (isArmed()) {
        if (reason) *reason = "already armed";
        return true;
    }
    if (failsafe) {
        if (reason) *reason = "failsafe active";
        return false;
    }
    if (!preflightOk) {
        if (reason) *reason = "preflight blocked";
        transitionTo(FlightState::PreflightBlocked, "mavlink arm denied");
        return false;
    }
    if (throttle >= ARM_THROTTLE_MAX) {
        if (reason) *reason = "throttle too high";
        return false;
    }

    transitionTo(FlightState::ArmedManual, "mavlink arm");
    if (reason) *reason = "armed";
    return true;
}

bool FlightModeController::forceArm(bool benchAuthorized, const FailsafeDecision& decision, const char** reason) {
    // No unguarded state transition even when invoked below FlightManager.
    if (!benchAuthorized || decision.active || decision.reasons != FailsafeNone ||
        (decision.observedReasons & ~FAILSAFE_BENCH_BYPASS_MASK) != 0) {
        if (reason) *reason = "bench authorization or failsafe blocked";
        return false;
    }
    transitionTo(FlightState::ArmedManual, "bench force arm");
    if (reason) *reason = "BENCH_FORCE_ARM active";
    return true;
}

bool FlightModeController::requestDisarm(bool force, uint16_t throttle, const char** reason) {
    if (!isArmed()) {
        if (reason) *reason = "already disarmed";
        transitionTo(FlightState::ReadyToArm, "mavlink disarm");
        return true;
    }
    if (!force && throttle >= ARM_THROTTLE_MAX) {
        if (reason) *reason = "throttle too high";
        return false;
    }

    transitionTo(FlightState::ReadyToArm, force ? "mavlink force disarm" : "mavlink disarm");
    if (reason) *reason = "disarmed";
    return true;
}

// No global instance — managed by FlightManager
