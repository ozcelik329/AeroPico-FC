#include "FailsafeManager.h"
#include <cmath>

void FailsafeManager::init() {
}

FailsafeDecision FailsafeManager::evaluate(const FlightData& data,
                                           const FailsafePolicy& policy,
                                           bool watchdogFault) const {
    uint16_t reasons = FailsafeNone;
    if (policy.rcRequired && data.failsafe) {
        reasons |= FailsafeRcLoss;
    }

    if (data.sensorHealth != SensorHealth::Ok || data.sensorAgeUs >= SENSOR_STALE_TIMEOUT_US ||
        !std::isfinite(data.gyroX) || !std::isfinite(data.gyroY) || !std::isfinite(data.gyroZ)) {
        reasons |= FailsafeSensorInvalid;
    }

    if (!data.estimatorValid || data.estimatorHealth != SensorHealth::Ok ||
        !std::isfinite(data.roll) || !std::isfinite(data.pitch) || !std::isfinite(data.yaw)) {
        reasons |= FailsafeEstimatorInvalid;
    }

    if (watchdogFault) reasons |= FailsafeWatchdog;

    if (data.timingExceeded) {
        reasons |= FailsafeTiming;
    }

    if (data.batteryCritical) {
        reasons |= FailsafeBatteryCritical;
    }

    if (data.actuatorFault) {
        reasons |= FailsafeActuator;
    }

    // Clamp at the authority boundary, even if a caller supplies all bits.
    const uint16_t bypass = policy.bypassMask & FAILSAFE_BENCH_BYPASS_MASK;
    const uint16_t effectiveReasons = reasons & (uint16_t)~bypass;
    return {
        effectiveReasons != FailsafeNone,
        reasonToken(effectiveReasons),
        effectiveReasons,
        reasons,
        data.timestamp
    };
}

const char* FailsafeManager::reasonToken(uint16_t reasons) {
    if (reasons & FailsafeActuator) return "ACTUATOR_FAULT";
    if (reasons & FailsafeWatchdog) return "WATCHDOG";
    if (reasons & FailsafeTiming) return "TIMING";
    if (reasons & FailsafeBatteryCritical) return "BATTERY_CRITICAL";
    if (reasons & FailsafeRcLoss) return "RC_LOSS";
    if (reasons & FailsafeSensorInvalid) return "SENSOR_INVALID";
    if (reasons & FailsafeEstimatorInvalid) return "ESTIMATOR_INVALID";
    return "NONE";
}
