#include "MagDriver.h"
#include "Qmc5883lBackend.h"
#include <Arduino.h>
#include <cmath>

static float minFloat(float a, float b) {
    return a < b ? a : b;
}

static float maxFloat(float a, float b) {
    return a > b ? a : b;
}

void MagDriver::beginCalibration() {
    _collecting = true;
    _minX = _minY = _minZ = 1000000.0f;
    _maxX = _maxY = _maxZ = -1000000.0f;
}

bool MagDriver::observeCalibrationSample(float mx, float my, float mz) {
    if (!_collecting || !std::isfinite(mx) || !std::isfinite(my) || !std::isfinite(mz) ||
        (mx == 0.0f && my == 0.0f && mz == 0.0f)) {
        return false;
    }

    _minX = minFloat(_minX, mx);
    _minY = minFloat(_minY, my);
    _minZ = minFloat(_minZ, mz);
    _maxX = maxFloat(_maxX, mx);
    _maxY = maxFloat(_maxY, my);
    _maxZ = maxFloat(_maxZ, mz);
    return true;
}

MagCalibration MagDriver::finishCalibration() {
    const bool complete = _collecting && _maxX > _minX && _maxY > _minY && _maxZ > _minZ;
    _collecting = false;
    if (!complete) return {}; // Preserve any previously valid calibration.
    _calibration.hardIronX = (_minX + _maxX) * 0.5f;
    _calibration.hardIronY = (_minY + _maxY) * 0.5f;
    _calibration.hardIronZ = (_minZ + _maxZ) * 0.5f;
    _calibration.valid = true;
    return _calibration;
}

MagCalibration MagDriver::getCalibration() const {
    return _calibration;
}

void MagDriver::setCalibration(const MagCalibration& calibration) {
    if (!calibration.valid) {
        return;
    }
    _calibration = calibration;
}

void MagDriver::applySample(int16_t rawX, int16_t rawY, int16_t rawZ, SensorBuffer& buffer) {
    // HMC5883L overflow is -4096. A zero transaction is not a field
    // vector either, even if subtracting a saved bias would make it nonzero.
    if (rawX < -2048 || rawX > 2047 || rawY < -2048 || rawY > 2047 ||
        rawZ < -2048 || rawZ > 2047 || (rawX == -1 && rawY == -1 && rawZ == -1) ||
        (rawX == 0 && rawY == 0 && rawZ == 0)) {
        buffer.mx = buffer.my = buffer.mz = 0.0f;
        return;
    }
    float mxScaled = 0.0f;
    float myScaled = 0.0f;
    float mzScaled = 0.0f;
    _backend.scaleRaw(rawX, rawY, rawZ, mxScaled, myScaled, mzScaled);

    applyScaled(mxScaled, myScaled, mzScaled, buffer);
}

void MagDriver::applyQmcSample(const uint8_t data[6], SensorBuffer& buffer) {
    using namespace Qmc5883lBackend;
    const int16_t x = axis(data), y = axis(data + 2), z = axis(data + 4);
    if (!validAxis(x) || !validAxis(y) || !validAxis(z) ||
        (x == 0 && y == 0 && z == 0) || (x == -1 && y == -1 && z == -1)) {
        buffer.mx = buffer.my = buffer.mz = 0.0f;
        return;
    }
    applyScaled(x * MILLIGAUSS_PER_COUNT, y * MILLIGAUSS_PER_COUNT,
                z * MILLIGAUSS_PER_COUNT, buffer);
}

void MagDriver::applyScaled(float mxScaled, float myScaled, float mzScaled, SensorBuffer& buffer) {
    observeCalibrationSample(mxScaled, myScaled, mzScaled);
    buffer.mx = mxScaled - (_calibration.valid ? _calibration.hardIronX : 0.0f);
    buffer.my = myScaled - (_calibration.valid ? _calibration.hardIronY : 0.0f);
    buffer.mz = mzScaled - (_calibration.valid ? _calibration.hardIronZ : 0.0f);
    if (!std::isfinite(buffer.mx) || !std::isfinite(buffer.my) || !std::isfinite(buffer.mz))
        buffer.mx = buffer.my = buffer.mz = 0.0f;
}
