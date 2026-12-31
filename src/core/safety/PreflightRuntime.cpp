#include "PreflightRuntime.h"
#include "../sensors/SensorPreflightEvaluator.h"
#include "../../drivers/Sensors.h"
#include "../../drivers/RX.h"
#include "../../drivers/gps/GpsManager.h"

static constexpr uint32_t PREFLIGHT_MIN_FREE_HEAP_BYTES = 24 * 1024;

void PreflightRuntime::init(const PreflightRuntimeContext& context) {
    _context = context;
}

void PreflightRuntime::setMinSensorQuality(uint8_t minQuality) {
    _minSensorQuality = minQuality > 100 ? 100 : minQuality;
}

PreflightResult PreflightRuntime::evaluate(uint32_t freeHeapBytes, bool outputsReady, bool timingHealthy) {
    if (!_context.sensors || !_context.gps || !_context.receiver ||
        !_context.battery || !_context.moduleSetup || !_context.health) {
        return {false, "preflight runtime not initialized", 0};
    }

    BatteryStatus battery = _context.battery->evaluate();
    const bool sensorOk = evaluateSensors();
    const bool moduleSetupOk = evaluateModuleSetup();
    const bool batteryRequired = _context.moduleSetup->batteryRequired();
    const bool rcRequired = _context.moduleSetup->rcRequired();
    const bool batteryOk = !batteryRequired || (battery.configured && battery.healthy);
    const bool rcOk = rcRequired && _context.receiver->isValid() &&
        !_context.receiver->isFailsafe() &&
        (uint32_t)(millis() - _context.receiver->lastValidMs()) < FAILSAFE_TIMEOUT_MS;
    _latestBatteryMv = batteryRequired && battery.configured &&
        battery.voltage > 0.0f && battery.voltage < 65.534f
        ? (uint16_t)(battery.voltage * 1000.0f + 0.5f) : UINT16_MAX;
    _latestBatteryCritical = batteryRequired && battery.configured && battery.brownout;

    _context.health->reset();
    _context.health->setCheck(PreflightCheckId::Boot, true, true, "");
    _context.health->setCheck(PreflightCheckId::Sensor, true, sensorOk, _sensorReason);
    // EN_RC=0 suppresses receiver-loss faults for the bench. It does not
    // give a normal ARM permission with no pilot input.
    _context.health->setCheck(PreflightCheckId::RC,
                              true,
                              rcOk,
                              rcRequired ? "RC signal invalid" : "RC disabled in setup");
    _context.health->setCheck(PreflightCheckId::ModuleSetup, true, moduleSetupOk, _moduleSetupReason);
    _context.health->setCheck(PreflightCheckId::Battery,
                              batteryRequired,
                              batteryOk,
                              batteryRequired ? battery.reason : "Battery disabled in setup");
    _context.health->setCheck(PreflightCheckId::Memory,
                              true,
                              freeHeapBytes >= PREFLIGHT_MIN_FREE_HEAP_BYTES,
                              "Free heap too low");
    _context.health->setCheck(PreflightCheckId::Actuator, true, outputsReady, "Actuator output not ready");
    _context.health->setCheck(PreflightCheckId::Scheduler, true, timingHealthy, "Timing budget exceeded");
    // ModuleSetup already counts a required GPS failure. Publish its actual
    // status here for diagnostics without double-counting that failure.
    const bool gpsEnabled = _context.moduleSetup->snapshot().gpsEnabled;
    _context.health->setCheck(PreflightCheckId::GPS, false, gpsEnabled && _context.gps->isAvailable(millis()),
                              gpsEnabled ? "GPS fix unavailable" : "GPS disabled in setup");
    return _context.health->evaluate();
}

bool PreflightRuntime::evaluateSensors() {
    if (_context.sensors->isImuAvailable() && !_context.sensors->getImuCalibration().valid) {
        snprintf(_sensorReason, sizeof(_sensorReason), "IMU calibration required");
        return false;
    }
    SensorBuffer latest = _context.sensors->getLatest();
    const uint32_t age = (uint32_t)(micros() - latest.timestamp);
    if (age > latest.sampleAgeUs) latest.sampleAgeUs = age;
    if (latest.health == SensorHealth::Ok && latest.sampleAgeUs >= SENSOR_STALE_TIMEOUT_US)
        latest.health = SensorHealth::Stale;
    const SensorPreflightStatus status = SensorPreflightEvaluator::evaluate(
        _context.sensors->isImuAvailable(),
        latest,
        _minSensorQuality
    );
    SensorPreflightEvaluator::formatReason(status, _sensorReason, sizeof(_sensorReason));
    return status.passed;
}

bool PreflightRuntime::evaluateModuleSetup() {
    const SensorCapabilityStatus sensorCaps = _context.sensors->capabilities();
    const SensorCapabilityStatus gpsCaps = _context.gps->capabilities(millis());
    const uint16_t detectedMask = sensorCaps.functionMask | gpsCaps.functionMask;
    const ModuleSetupEvaluation result = _context.moduleSetup->evaluate(detectedMask);
    strncpy(_moduleSetupReason, result.reason, sizeof(_moduleSetupReason) - 1);
    _moduleSetupReason[sizeof(_moduleSetupReason) - 1] = '\0';
    return result.passed;
}
