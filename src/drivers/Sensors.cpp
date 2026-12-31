#include "Sensors.h"
#include "../core/safety/ModuleSetupRuntime.h"
#include "../hal/rp2350/RP2350_I2C.h"
#include "../utils/Logger.h"

static RP2350I2C defaultI2cBus(i2c0);
static constexpr uint8_t MPU_DMA_TIMEOUT_FALLBACK_LIMIT = 3;
static constexpr uint32_t MPU_POLL_RETRY_STEP_US = 5000;
static constexpr uint32_t MPU_POLL_RETRY_MAX_US = 50000;

IHALI2C& SensorManager::_bus() {
    return _i2cBus ? *_i2cBus : defaultI2cBus;
}

RP2350I2C* SensorManager::_rpBus() {
    if (_rp2350Bus) {
        return _rp2350Bus;
    }
    return _i2cBus ? nullptr : &defaultI2cBus;
}

void SensorManager::setI2CBus(IHALI2C* bus) {
    _i2cBus = bus;
    _rp2350Bus = nullptr;
    _dmaFastPath = false;
}

void SensorManager::setI2CBus(RP2350I2C* bus) {
    _i2cBus = bus;
    _rp2350Bus = bus;
    _dmaFastPath = false;
}

void SensorManager::configureI2CPins(uint8_t sdaPin, uint8_t sclPin) {
    _sdaPin = sdaPin;
    _sclPin = sclPin;
}

void SensorManager::_setFault(SensorFaultCode code) {
    if (code != SensorFaultCode::None) {
        _faultCode = code;
    }
}

void SensorManager::_clearRecoverableMpuFault() {
    if (_faultCode == SensorFaultCode::I2cRawWriteFailed ||
        _faultCode == SensorFaultCode::I2cRawReadFailed ||
        _faultCode == SensorFaultCode::DmaTransferTimeout) {
        _faultCode = SensorFaultCode::None;
    }
}

bool SensorManager::_mpu_write_reg(uint8_t reg, uint8_t val) {
    const ImuDeviceProfile& imu = *_imuProfile;
    if (!_bus().writeRegister(imu.address, reg, val)) {
        _setFault(SensorFaultCode::I2cRawWriteFailed);
        return false;
    }
    return true;
}

bool SensorManager::_readWhoAmI(uint8_t& whoami) {
    const ImuDeviceProfile& imu = *_imuProfile;
    const uint8_t reg = imu.whoAmIReg;
    if (!_bus().writeRaw(imu.address, &reg, 1, true)) {
        _setFault(SensorFaultCode::I2cWhoamiWriteFailed);
        return false;
    }
    if (!_bus().readRaw(imu.address, &whoami, 1, false)) {
        _setFault(SensorFaultCode::I2cWhoamiReadFailed);
        return false;
    }
    _lastWhoAmI = whoami;
    _seedI2cProbe(imu.address, imu.whoAmIReg, whoami);
    return true;
}

bool SensorManager::_readRawSample(int16_t& raw_ax, int16_t& raw_ay, int16_t& raw_az,
                                   int16_t& raw_gx, int16_t& raw_gy, int16_t& raw_gz,
                                   int16_t* raw_temp) {
    uint8_t raw[GyroAccelDriver::RAW_LEN];
    if (!_readRawFrame(raw)) {
        return false;
    }

    auto to_int16 = [](uint8_t hi, uint8_t lo) -> int16_t {
        return (int16_t)((hi << 8) | lo);
    };

    raw_ax = to_int16(raw[0], raw[1]);
    raw_ay = to_int16(raw[2], raw[3]);
    raw_az = to_int16(raw[4], raw[5]);
    if (raw_temp) {
        *raw_temp = to_int16(raw[6], raw[7]);
    }
    raw_gx = to_int16(raw[8], raw[9]);
    raw_gy = to_int16(raw[10], raw[11]);
    raw_gz = to_int16(raw[12], raw[13]);
    return true;
}

bool SensorManager::_readRawFrame(uint8_t raw[GyroAccelDriver::RAW_LEN]) {
    const ImuDeviceProfile& imu = *_imuProfile;
    uint8_t reg = imu.accelReg;
    if (!_bus().writeRaw(imu.address, &reg, 1, true)) {
        _setFault(SensorFaultCode::I2cRawWriteFailed);
        return false;
    }
    if (!_bus().readRaw(imu.address, raw, imu.rawSampleLen, false)) {
        _setFault(SensorFaultCode::I2cRawReadFailed);
        return false;
    }
    return true;
}

bool SensorManager::isImuAvailable() const { return _imuAvailable; }
bool SensorManager::isDmaOk() const { return _dmaFastPath && _dmaBus.hasMpuChannels(); }

SensorCapabilityStatus SensorManager::capabilities() const {
    SensorCapabilityStatus status = {};
    status.imuAvailable = _imuAvailable;
    status.magAvailable = hasMag();
    status.baroAvailable = hasBaro();
    status.gpsAvailable = false;
    if (status.imuAvailable) status.functionMask |= SENSOR_CAP_IMU;
    if (status.magAvailable) status.functionMask |= SENSOR_CAP_MAG;
    if (status.baroAvailable) status.functionMask |= SENSOR_CAP_BARO;
    return status;
}

SensorFaultCode SensorManager::getFaultCode() const {
    return _faultCode;
}

const char* SensorManager::getFaultText() const {
    switch (_faultCode) {
        case SensorFaultCode::None: return "None";
        case SensorFaultCode::I2cWhoamiWriteFailed: return "I2C WHOAMI write failed";
        case SensorFaultCode::I2cWhoamiReadFailed: return "I2C WHOAMI read failed";
        case SensorFaultCode::WhoamiMismatch: return "MPU6050 WHOAMI mismatch";
        case SensorFaultCode::I2cRawWriteFailed: return "I2C raw write failed";
        case SensorFaultCode::I2cRawReadFailed: return "I2C raw read failed";
        case SensorFaultCode::DmaChannelClaimFailed: return "DMA channel claim failed";
        case SensorFaultCode::DmaTransferTimeout: return "DMA transfer timeout";
        case SensorFaultCode::AuxI2cWriteFailed: return "Aux I2C write failed";
        case SensorFaultCode::AuxDmaTransferTimeout: return "Aux DMA transfer timeout";
        case SensorFaultCode::AuxPollingFallbackFailed: return "Aux polling fallback failed";
        case SensorFaultCode::MagReadFailed: return "Mag read failed";
        case SensorFaultCode::BaroReadFailed: return "Baro read failed";
        default: return "Unknown sensor fault";
    }
}

void SensorManager::init() {
    SensorBuffer initial = {};
    initial.health = SensorHealth::WarmingUp;
    _latest.publish(initial);
    _gyroAccelDriver.resetFilters();
    _mpuPollingFailures = 0;
    _recovery = MpuRecovery::Idle;
    _imuAvailable = false;
    if (!ModuleSetupRuntime::validateI2cPinSetup(_sdaPin, _sclPin)) {
        Logger::log("[SENSOR] Gecersiz I2C pin haritasi, bus devre disi.");
        return;
    }
    _bus().init(_sdaPin, _sclPin, I2C_SENSOR_BAUD_HZ);

    uint8_t whoami = 0;
    const ImuDeviceProfile& imu = *_imuProfile;
    const bool readOk = _readWhoAmI(whoami);
    if (!readOk || whoami != imu.whoAmIValue) {
        _imuAvailable = false;
        if (readOk && whoami != imu.whoAmIValue) {
            _setFault(SensorFaultCode::WhoamiMismatch);
        }
        char line[80];
        snprintf(line, sizeof(line), "[SENSOR] MPU6050 WHOAMI hatasi: 0x%02X (beklenen 0x%02X)",
                 whoami, imu.whoAmIValue);
        Logger::log(line);
    } else {
        _imuAvailable = true;
    }

    if (!_imuAvailable) {
        Logger::log("[SENSOR] MPU6050 devre disi birakildi.");
        scanI2cBus();
        return;
    }

    // The conversion scales in Mpu6050Backend require +/-8 g and +/-500 deg/s.
    // Refuse a partly configured sensor rather than applying the wrong scales.
    _imuAvailable = _mpu_write_reg(imu.powerReg, imu.powerWakeValue);
    delay(10);
    _imuAvailable = _imuAvailable &&
        _mpu_write_reg(imu.accelConfigReg, imu.accelConfigValue) &&
        _mpu_write_reg(imu.gyroConfigReg, imu.gyroConfigValue) &&
        _mpu_write_reg(imu.dlpfReg, imu.dlpfValue);
    if (!_imuAvailable) return;

#ifdef USE_GY87
    // Some GY-87 boards route the magnetometer through the MPU auxiliary bus.
    _mpu_write_reg(0x6A, 0x00); // USER_CTRL: disable I2C master
    _mpu_write_reg(0x37, 0x02); // INT_PIN_CFG: enable bypass
#endif
    Logger::log("[SENSOR] MPU6050 hazir.");

    RP2350I2C* rpBus = _rpBus();
#if AEROPICO_SENSOR_DMA_ENABLED
    _dmaFastPath = rpBus && _dmaBus.configureMpu(*rpBus);
#else
    _dmaFastPath = false;
#endif
    if (!_dmaFastPath) {
#if AEROPICO_SENSOR_DMA_ENABLED
        _setFault(SensorFaultCode::DmaChannelClaimFailed);
#endif
        Logger::log("[SENSOR] MPU6050 HAL I2C polling aktif.");
    }

    #ifdef USE_GY87
        if (!rpBus) {
            Logger::log("[SENSOR] Yardimci I2C bus yok.");
            _hasMag = false;
            _hasBaro = false;
        } else {
            _auxBus.configure(*rpBus, _baroDriver, _hasMag, _hasBaro, _faultCode);
            if (!_hasMag) Logger::log("[SENSOR] HMC5883L bulunamadi!");
            else          Logger::log("[SENSOR] HMC5883L hazir.");

            if (!_hasBaro) Logger::log("[SENSOR] BMP085 bulunamadi!");
            else           Logger::log("[SENSOR] BMP085 hazir.");
        }
    #endif
    scanI2cBus();
    // Start DMA on the first update, after the blocking boot calibration.
}

void SensorManager::_mpu_start_dma_read() {
    RP2350I2C* rpBus = _rpBus();
    if (!_dmaFastPath || !rpBus || !_dmaBus.hasMpuChannels()) {
        _setFault(SensorFaultCode::DmaChannelClaimFailed);
        return;
    }

    const ImuDeviceProfile& imu = *_imuProfile;
    _dmaBus.startMpuRead(*rpBus, imu.address, _reg_addr, micros());
}

bool SensorManager::_mpu_dma_ready() {
    return _dmaFastPath && _dmaBus.isMpuReady();
}

void SensorManager::_serviceAuxSensors(SensorBuffer& buffer) {
#ifdef USE_GY87
    if (RP2350I2C* rpBus = _rpBus()) {
        const float imuTemperature = buffer.tempC;
        _auxBus.update(*rpBus, _magDriver, _baroDriver, buffer, _faultCode);
        buffer.tempC = imuTemperature;  // gyro compensation uses the MPU die
        _hasMag = _auxBus.hasMag();
        _hasBaro = _auxBus.hasBaro();
    }
#else
    (void)buffer;
#endif
}

// An unplugged board may return with power-on defaults. Restore the same
// scales and auxiliary bypass as at boot, without delaying the scheduler.
void SensorManager::_recoverMpuStep() {
    const auto& imu = *_imuProfile;
    uint8_t id = 0;
    bool ok = false;
    switch (_recovery) {
        case MpuRecovery::Identity:
            ok = _bus().readRegisters(imu.address, imu.whoAmIReg, &id, 1) && id == imu.whoAmIValue;
            break;
        case MpuRecovery::Wake:
            ok = _mpu_write_reg(imu.powerReg, imu.powerWakeValue);
            break;
        case MpuRecovery::Accel:
            ok = _mpu_write_reg(imu.accelConfigReg, imu.accelConfigValue);
            break;
        case MpuRecovery::Gyro:
            ok = _mpu_write_reg(imu.gyroConfigReg, imu.gyroConfigValue);
            break;
        case MpuRecovery::Filter:
            ok = _mpu_write_reg(imu.dlpfReg, imu.dlpfValue);
            break;
        case MpuRecovery::Master:
            ok = _mpu_write_reg(0x6A, 0x00);
            break;
        case MpuRecovery::Bypass:
            ok = _mpu_write_reg(0x37, 0x02);
            break;
        case MpuRecovery::Idle:
            return;
    }
    if (!ok) {
        _recovery = MpuRecovery::Identity;
        _mpuPollingRetryNotBeforeUs = micros() + MPU_POLL_RETRY_MAX_US;
        SensorBuffer scratch = {};
        _serviceAuxSensors(scratch);
        _setFault(SensorFaultCode::I2cRawReadFailed);
        return;
    }
    _mpuPollingRetryNotBeforeUs = micros() + (_recovery == MpuRecovery::Wake ? 10000U : 0U);
#ifdef USE_GY87
    constexpr auto last = MpuRecovery::Bypass;
#else
    constexpr auto last = MpuRecovery::Filter;
#endif
    if (_recovery == last) {
        _recovery = MpuRecovery::Idle;
        _gyroAccelDriver.resetFilters();
    } else {
        _recovery = static_cast<MpuRecovery>(static_cast<uint8_t>(_recovery) + 1U);
    }
}

void SensorManager::update() {
    if (!_imuAvailable) {
        return;
    }

    if (!_dmaFastPath) {
        const uint32_t nowUs = micros();
        if (_mpuPollingFailures != 0 && (int32_t)(nowUs - _mpuPollingRetryNotBeforeUs) < 0) {
            return;
        }

        if (_recovery != MpuRecovery::Idle) {
            _recoverMpuStep();
            return;
        }
        uint8_t raw[GyroAccelDriver::RAW_LEN];
        if (!_readRawFrame(raw)) {
            // Auxiliary liveness must not depend on receiving a valid IMU frame.
            // A combined board removal makes the IMU path return early; servicing
            // the auxiliary bus here lets BARO/MAG failure counters expire too.
            SensorBuffer auxScratch = {};
            _serviceAuxSensors(auxScratch);
            if (_mpuPollingFailures < 10) {
                _mpuPollingFailures++;
            }
            if (_mpuPollingFailures >= 4) _recovery = MpuRecovery::Identity;
            const uint32_t retryDelayUs = min(
                MPU_POLL_RETRY_MAX_US,
                MPU_POLL_RETRY_STEP_US * (uint32_t)_mpuPollingFailures
            );
            _mpuPollingRetryNotBeforeUs = nowUs + retryDelayUs;
            return;
        }
        SensorBuffer buf = {};
        _gyroAccelDriver.parseRawSample(raw, _imuCalibration, buf, micros());
        if (!buf.valid) {
            _latest.publish(buf);
            _setFault(SensorFaultCode::I2cRawReadFailed);
            _mpuPollingFailures = 1;
            _mpuPollingRetryNotBeforeUs = nowUs + MPU_POLL_RETRY_STEP_US;
            _recovery = MpuRecovery::Identity;
            return;
        }
        _mpuPollingFailures = 0;
        _mpuPollingRetryNotBeforeUs = 0;
        _clearRecoverableMpuFault();
        _observeCalibrationRawFrame(raw);
        buf.baroValid = false;
        buf.pressureHpa = 0.0f;
        _serviceAuxSensors(buf);
        _latest.publish(buf);
        return;
    }

    if (!_dmaBus.mpuActive()) {
        _mpu_start_dma_read();
        return;
    }
    // DMA tamamlandıysa parse et, yeni okuma başlat
    if (!_mpu_dma_ready()) {
        const uint32_t nowUs = micros();
        if (_dmaBus.mpuTimedOut(nowUs, I2C_DMA_TIMEOUT_US)) {
            _dmaBus.abortMpu();
            _setFault(SensorFaultCode::DmaTransferTimeout);
            if (_mpuDmaTimeouts < 255) {
                _mpuDmaTimeouts++;
            }

            SensorBuffer timedOut = {};
            timedOut.health = SensorHealth::Timeout;
            timedOut.timestamp = nowUs;
            _latest.publish(timedOut);

            if (_mpuDmaTimeouts >= MPU_DMA_TIMEOUT_FALLBACK_LIMIT) {
                if (RP2350I2C* rpBus = _rpBus()) {
                    rpBus->setDmaEnabled(false, false);
                }
                _dmaFastPath = false;
                Logger::log("[SENSOR] MPU6050 DMA timeout limit; polling I2C fallback aktif.");
                return;
            }

            _mpu_start_dma_read();
        }
        return;
    }

    SensorBuffer buf = {};

    const uint8_t* raw = _dmaBus.mpuBuffer();
    _gyroAccelDriver.parseRawSample(raw, _imuCalibration, buf, micros());
    _dmaBus.finishMpu();
    _mpuDmaTimeouts = 0;
    _clearRecoverableMpuFault();
    _observeCalibrationRawFrame(raw);
    buf.baroValid = false;
    buf.pressureHpa = 0.0f;

    _serviceAuxSensors(buf);

    _latest.publish(buf);

    // Sonraki okumayı hemen başlat — CPU beklemez
    _mpu_start_dma_read();
}

SensorBuffer SensorManager::getLatest() {
    SensorBuffer copy = {};
    if (!_latest.read(copy)) return {};
    if (copy.health == SensorHealth::Timeout || copy.health == SensorHealth::Invalid) return copy;

    SensorQuality quality = _healthMonitor.evaluateQuality(
        _imuAvailable,
        copy.valid,
        copy.timestamp,
        micros(),
        SENSOR_STALE_TIMEOUT_US
    );
    copy.health = quality.health;
    copy.qualityScore = quality.score;
    copy.sampleAgeUs = quality.ageUs;
    if (copy.health != SensorHealth::Ok) {
        copy.valid = false;
    }

    return copy;
}

#ifdef USE_GY87
bool SensorManager::hasMag() const { return _hasMag; }
bool SensorManager::hasBaro() const { return _hasBaro; }
#else
bool SensorManager::hasMag() const { return false; }
bool SensorManager::hasBaro() const { return false; }
#endif
