#include "SensorPipeline.h"
#include <cmath>

void SensorPipeline::init(IImuDriver* imuDriver, float fusionBeta) {
    _imu = imuDriver;
    if (_imu) {
        _imu->init();
    }
    _fusion.init(fusionBeta);
    _baroAltitude.init();
    _verticalKalman.init();
    _fallbackEstimator.init();
    _hasFusedSample = _recovering = false;
    _lastSampleUs = 0;
    _quietSamples = 0;
    _state = {};
    _state.sensorHealth = SensorHealth::WarmingUp;
    _state.estimatorHealth = SensorHealth::WarmingUp;
    _state.valid = false;
    _state.estimatorValid = false;
}

void SensorPipeline::attachImu(IImuDriver* imuDriver) {
    _imu = imuDriver;
    if (_imu) {
        _imu->init();
    }
}

VehicleState SensorPipeline::update() {
    if (_imu) {
        _imu->update();
    }

    SensorBuffer buffer = _imu ? _imu->getLatest() : SensorBuffer{};
    const float normSq = buffer.ax * buffer.ax + buffer.ay * buffer.ay + buffer.az * buffer.az;
    if (buffer.valid && (!std::isfinite(normSq) || normSq < 1.0e-12f ||
        !std::isfinite(buffer.gx) || !std::isfinite(buffer.gy) || !std::isfinite(buffer.gz))) {
        buffer.valid = false;
        buffer.health = SensorHealth::Invalid;
    }
    if (_state.valid && buffer.valid && buffer.health == SensorHealth::Ok &&
        buffer.timestamp == _state.timestampUs) {
        _state.sensorAgeUs = buffer.sampleAgeUs;
        _state.sensorQualityScore = buffer.qualityScore;
        return _state;
    }
    // Once a prolonged gap has hidden real rotation, do not report the last
    // attitude as a fresh solution. The normal stale/failsafe path remains
    // active until three consecutive, distinct gravity references agree.
    constexpr uint32_t tiltRecoveryUs = 250000U;
    if (buffer.valid && buffer.health == SensorHealth::Ok) {
        const uint32_t elapsed = buffer.timestamp - _lastSampleUs;
        if (_hasFusedSample && elapsed >= tiltRecoveryUs) _recovering = true;
        if (_recovering) {
            if (elapsed >= SENSOR_STALE_TIMEOUT_US) _quietSamples = 0;
            const float rateSq = buffer.gx*buffer.gx + buffer.gy*buffer.gy + buffer.gz*buffer.gz;
            if (fabsf(sqrtf(normSq) - 1.0f) > 0.05f || rateSq > 9.0f) _quietSamples = 0;
            else if (elapsed != 0) ++_quietSamples;
            if (_quietSamples < 3) {
                buffer.valid = false;
                buffer.health = SensorHealth::WarmingUp;
            } else {
                _fusion.recoverTilt(buffer.ax, buffer.ay, buffer.az, buffer.timestamp);
                _verticalKalman.reset();
                _fallbackEstimator.reset();
                _recovering = false;
                _quietSamples = 0;
            }
        }
        _hasFusedSample = true;
        _lastSampleUs = buffer.timestamp;
    } else {
        _quietSamples = 0;
        // Remember a prolonged dropout even if the capture timer wraps.
        if (_hasFusedSample && (uint32_t)(micros() - _lastSampleUs) >= tiltRecoveryUs)
            _recovering = true;
    }
    if (!buffer.valid || buffer.health != SensorHealth::Ok) buffer.baroValid = false;
    updateFusion(buffer);

    _state.rollDeg = _fusion.getRoll();
    _state.pitchDeg = _fusion.getPitch();
    _state.yawDeg = _fusion.getYaw();
    _state.gyroX = buffer.gx;
    _state.gyroY = buffer.gy;
    _state.gyroZ = buffer.gz;
    _state.sensorHealth = buffer.health;
    _state.sensorQualityScore = buffer.qualityScore;
    _state.sensorAgeUs = buffer.sampleAgeUs;
    _state.timestampUs = buffer.timestamp;
    _state.valid = buffer.valid && buffer.health == SensorHealth::Ok;

    float baroAltitudeM = 0.0f;
    const bool baroAltitudeValid = _baroAltitude.update(buffer.pressureHpa, buffer.baroValid, baroAltitudeM);
    const EstimatorInput estimatorInput = buildEstimatorInput();
    EstimatedState estimated = _verticalKalman.update(estimatorInput, baroAltitudeM, baroAltitudeValid);
    EstimatedState fallback = _fallbackEstimator.update(estimatorInput, baroAltitudeM, baroAltitudeValid);
    if (!estimated.valid && fallback.valid) {
        estimated = fallback;
    }
    _state.altitudeM = estimated.altitudeM;
    _state.verticalSpeedMps = estimated.verticalSpeedMps;
    _state.estimatorHealth = estimated.health;
    _state.estimatorValid = estimated.valid && _state.valid;
    return _state;
}

VehicleState SensorPipeline::getState() const {
    return _state;
}

void SensorPipeline::updateFusion(const SensorBuffer& buffer) {
    if (!buffer.valid || buffer.health != SensorHealth::Ok) {
        _lastVerticalAccelMps2 = 0.0f;
        return;
    }

    // The MPU backend has already removed the measured bias. Attitude and
    // rate control must use the same angular rates, in their respective units.
    const float gx = buffer.gx * DEG_TO_RAD;
    const float gy = buffer.gy * DEG_TO_RAD;
    const float gz = buffer.gz * DEG_TO_RAD;

    #ifdef USE_GY87
        const float magNormSq = buffer.mx * buffer.mx + buffer.my * buffer.my + buffer.mz * buffer.mz;
        if (magNormSq > 1.0e-6f) {
            _fusion.update(gx, gy, gz, buffer.ax, buffer.ay, buffer.az,
                           buffer.mx, buffer.my, buffer.mz, buffer.timestamp);
        } else {
            _fusion.updateIMU(gx, gy, gz, buffer.ax, buffer.ay, buffer.az, buffer.timestamp);
        }
    #else
        _fusion.updateIMU(gx, gy, gz, buffer.ax, buffer.ay, buffer.az, buffer.timestamp);
    #endif
    _lastVerticalAccelMps2 = _fusion.getVerticalAccelerationMps2(buffer.ax, buffer.ay, buffer.az);
}

EstimatorInput SensorPipeline::buildEstimatorInput() const {
    EstimatorInput input = {};
    input.rollDeg = _state.rollDeg;
    input.pitchDeg = _state.pitchDeg;
    input.yawDeg = _state.yawDeg;
    input.verticalAccelMps2 = _lastVerticalAccelMps2;
    input.sensorHealth = _state.sensorHealth;
    input.timestampUs = _state.timestampUs;
    input.failsafe = false;
    return input;
}
