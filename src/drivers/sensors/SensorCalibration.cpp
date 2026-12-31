#include "SensorCalibration.h"

#include "gyro/GyroAccelDriver.h"

namespace {
// RMS vector deviation around the mean, not the absolute sensor bias.
constexpr float MAX_GYRO_RMS_DPS = 1.0f;
constexpr float MAX_ACCEL_RMS_G = 0.035f;

float normSq(float x, float y, float z) {
    return x * x + y * y + z * z;
}
}

void SensorCalibration::reset() {
    _sumGx = 0.0f;
    _sumGy = 0.0f;
    _sumGz = 0.0f;
    _sumAx = 0.0f;
    _sumAy = 0.0f;
    _sumAz = 0.0f;
    _sumGyroNormSq = 0.0f;
    _sumAccelNormSq = 0.0f;
    _minTemp = 1000.0f;
    _maxTemp = -1000.0f;
    _validSamples = 0;
}

void SensorCalibration::observeMpuRaw(const MpuRawCalibrationSample& sample) {
    // Bias calibration assumes the aircraft is stationary and level (+Z up).
    // Reject disconnected-bus frames and large motion/tilt excursions.
    if (sample.az < 3072 || sample.az > 5120 ||
        sample.ax < -1024 || sample.ax > 1024 ||
        sample.ay < -1024 || sample.ay > 1024) return;
    const float gx = sample.gx * GyroAccelDriver::GYRO_SCALE;
    const float gy = sample.gy * GyroAccelDriver::GYRO_SCALE;
    const float gz = sample.gz * GyroAccelDriver::GYRO_SCALE;
    const float tempC = (float)sample.temp / 340.0f + 36.53f;
    const float gyroNormSq = normSq(gx, gy, gz);
    if (gyroNormSq > 20.0f * 20.0f) return;

    const float ax = sample.ax * GyroAccelDriver::ACCEL_SCALE;
    const float ay = sample.ay * GyroAccelDriver::ACCEL_SCALE;
    const float az = sample.az * GyroAccelDriver::ACCEL_SCALE;
    _sumGx += gx;
    _sumGy += gy;
    _sumGz += gz;
    _sumAx += ax;
    _sumAy += ay;
    _sumAz += az;
    _sumGyroNormSq += gyroNormSq;
    _sumAccelNormSq += normSq(ax, ay, az);
    if (tempC < _minTemp) _minTemp = tempC;
    if (tempC > _maxTemp) _maxTemp = tempC;
    _validSamples++;
}

SensorCalibrationResult SensorCalibration::finish(uint16_t minSamples) const {
    SensorCalibrationResult result = {};
    result.validSamples = _validSamples;

    if (_validSamples < minSamples || _validSamples == 0) {
        return result;
    }

    const float samples = (float)_validSamples;
    result.tempSpanC = _maxTemp - _minTemp;

    // Even individually plausible samples can include movement. Check all
    // three axes together so a reversal cannot cancel out in the mean.
    const float gx = _sumGx / samples, gy = _sumGy / samples, gz = _sumGz / samples;
    const float ax = _sumAx / samples, ay = _sumAy / samples, az = _sumAz / samples;
    const float gyroVariance = _sumGyroNormSq / samples - normSq(gx, gy, gz);
    const float accelVariance = _sumAccelNormSq / samples - normSq(ax, ay, az);
    if (gyroVariance > MAX_GYRO_RMS_DPS * MAX_GYRO_RMS_DPS ||
        accelVariance > MAX_ACCEL_RMS_G * MAX_ACCEL_RMS_G) return result;

    // A single stationary capture cannot determine signed per-axis thermal
    // coefficients. Retain the legacy flash field without inventing a slope.
    result.imu = {gx, gy, gz, ax, ay, az - 1.0f, 0.0f, true};
    result.valid = true;
    return result;
}
