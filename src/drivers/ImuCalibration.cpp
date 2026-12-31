#include "Sensors.h"
#include <cmath>
#include "../utils/Logger.h"

bool SensorManager::runBootCalibration() {
    // Synchronous boot calibration must not issue a polling transaction
    // over a burst already owned by the sensor task.
    if (!_imuAvailable || _dmaBus.mpuActive()) return false;

    Logger::log("[SENSOR] Boot kalibrasyonu basliyor (ucak sabit olmali)...");
    _calibration.reset();

    for (int i = 0; i < BOOT_CAL_SAMPLES; i++) {
        int16_t rax, ray, raz, rgx, rgy, rgz, rtemp;
        if (!_readRawSample(rax, ray, raz, rgx, rgy, rgz, &rtemp)) {
            delay(2);
            continue;
        }
        _calibration.observeMpuRaw({rax, ray, raz, rgx, rgy, rgz, rtemp});
        delay(2);
    }

    const SensorCalibrationResult result = _calibration.finish(BOOT_CAL_SAMPLES / 2);
    if (!result.valid) {
        Logger::log("[SENSOR] Kalibrasyon basarisiz. Karti duz ve hareketsiz tutun.");
        return false;
    }

    _imuCalibration = result.imu;
    _gyroBiasX = _imuCalibration.gyroBiasX;
    _gyroBiasY = _imuCalibration.gyroBiasY;
    _gyroBiasZ = _imuCalibration.gyroBiasZ;
    _accelBiasX = _imuCalibration.accelBiasX;
    _accelBiasY = _imuCalibration.accelBiasY;
    _accelBiasZ = _imuCalibration.accelBiasZ;

    // newlib-nano on Pico 2 omits floating-point printf by default.
    char line[96];
    snprintf(line, sizeof(line), "[SENSOR] Gyro bias: %ld, %ld, %ld mdeg/s",
             std::lround(_gyroBiasX * 1000), std::lround(_gyroBiasY * 1000), std::lround(_gyroBiasZ * 1000));
    Logger::log(line);
    snprintf(line, sizeof(line), "[SENSOR] Accel bias: %ld, %ld, %ld ug",
             std::lround(_accelBiasX * 1e6f), std::lround(_accelBiasY * 1e6f), std::lround(_accelBiasZ * 1e6f));
    Logger::log(line);
    snprintf(line, sizeof(line), "[SENSOR] IMU kalibrasyonu: %u ornek, sicaklik araligi %ld mC",
             (unsigned)result.validSamples, std::lround(result.tempSpanC * 1000));
    Logger::log(line);
    return true;
}

bool SensorManager::beginImuCalibration() {
    if (!_imuAvailable || _imuCalibrationState == ImuCalibrationState::Collecting) {
        return false;
    }
    _calibration.reset();
    _imuCalibrationSamples = 0;
    _imuCalibrationStartMs = millis();
    _lastAsyncImuCalibration = {};
    _imuCalibrationState = ImuCalibrationState::Collecting;
    return true;
}

bool SensorManager::isImuCalibrationActive() const {
    return _imuCalibrationState == ImuCalibrationState::Collecting;
}

bool SensorManager::takeImuCalibrationResult(ImuCalibration& calibration, bool& success) {
    if (isImuCalibrationActive() && (uint32_t)(millis() - _imuCalibrationStartMs) >= 5000U) {
        _imuCalibrationState = ImuCalibrationState::Failed;
    }
    if (_imuCalibrationState != ImuCalibrationState::Complete &&
        _imuCalibrationState != ImuCalibrationState::Failed) {
        return false;
    }
    success = _imuCalibrationState == ImuCalibrationState::Complete;
    calibration = _lastAsyncImuCalibration;
    _imuCalibrationState = ImuCalibrationState::Idle;
    return true;
}

ImuCalibration SensorManager::getImuCalibration() const {
    return _imuCalibration;
}

void SensorManager::setImuCalibration(const ImuCalibration& calibration) {
    if (!calibration.valid) return;
    _imuCalibration = calibration;
    _gyroBiasX = calibration.gyroBiasX;
    _gyroBiasY = calibration.gyroBiasY;
    _gyroBiasZ = calibration.gyroBiasZ;
    _accelBiasX = calibration.accelBiasX;
    _accelBiasY = calibration.accelBiasY;
    _accelBiasZ = calibration.accelBiasZ;
    _gyroAccelDriver.resetFilters();
}

void SensorManager::beginMagCalibration() {
    _magDriver.beginCalibration();
}

bool SensorManager::observeMagCalibrationSample(float mx, float my, float mz) {
    return _magDriver.observeCalibrationSample(mx, my, mz);
}

MagCalibration SensorManager::finishMagCalibration() {
    return _magDriver.finishCalibration();
}

MagCalibration SensorManager::getMagCalibration() const {
    return _magDriver.getCalibration();
}

void SensorManager::setMagCalibration(const MagCalibration& calibration) {
    _magDriver.setCalibration(calibration);
}

void SensorManager::_observeCalibrationRawFrame(const uint8_t raw[GyroAccelDriver::RAW_LEN]) {
    if (_imuCalibrationState != ImuCalibrationState::Collecting) {
        return;
    }
    auto raw16 = [](uint8_t hi, uint8_t lo) -> int16_t {
        return (int16_t)((hi << 8) | lo);
    };
    _calibration.observeMpuRaw({
        raw16(raw[0], raw[1]),
        raw16(raw[2], raw[3]),
        raw16(raw[4], raw[5]),
        raw16(raw[8], raw[9]),
        raw16(raw[10], raw[11]),
        raw16(raw[12], raw[13]),
        raw16(raw[6], raw[7])
    });
    if (++_imuCalibrationSamples >= BOOT_CAL_SAMPLES) {
        _finishAsyncImuCalibration();
    }
}

void SensorManager::_finishAsyncImuCalibration() {
    const SensorCalibrationResult result = _calibration.finish(BOOT_CAL_SAMPLES / 2);
    if (!result.valid) {
        _lastAsyncImuCalibration = {};
        _imuCalibrationState = ImuCalibrationState::Failed;
        return;
    }
    setImuCalibration(result.imu);
    _lastAsyncImuCalibration = result.imu;
    _imuCalibrationState = ImuCalibrationState::Complete;
}
