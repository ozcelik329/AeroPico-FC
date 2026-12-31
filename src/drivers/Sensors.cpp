#include "Sensors.h"
#include "../core/safety/ModuleSetupRuntime.h"
#include "../hal/rp2350/RP2350_I2C.h"
#include "../utils/Logger.h"

static RP2350I2C defaultI2cBus(i2c0);
static constexpr uint8_t MPU_DMA_TIMEOUT_FALLBACK_LIMIT = 3;
static constexpr uint32_t MPU_POLL_RETRY_STEP_US = 5000;
// Limit repeated failed probes to 40 Hz. Reconfiguration then needs nine
// 5 ms task slots plus the wake-up delay before a new frame is accepted.
static constexpr uint32_t MPU_POLL_RETRY_MAX_US = 25000;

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
    // Binding a replacement HAL ends ownership of the old controller.
    _dmaBus.releaseMpu();
    _i2cBus = bus;
    _rp2350Bus = nullptr;
    _dmaFastPath = false;
}

void SensorManager::setI2CBus(RP2350I2C* bus) {
    setI2CBus(static_cast<IHALI2C*>(bus));
    _rp2350Bus = bus;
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

void SensorManager::configureAuxSensors(bool baroEnabled, bool magEnabled, uint8_t magType) {
    const uint8_t settings = (baroEnabled ? BARO_ENABLED : 0) |
        (magEnabled && magType <= 2 ? MAG_ENABLED : 0) | ((magType & 3u) << 2);
    __atomic_store_n(&_requestedAuxConfig, settings, __ATOMIC_RELEASE);
}

void SensorManager::_publishStatus() {
    DriverStatus report = {};
    report.configured = _imuAvailable;
    report.dma = _dmaFastPath && _dmaBus.hasMpuChannels();
    report.fault = _faultCode != SensorFaultCode::None ? _faultCode : _auxFault;
#ifdef USE_GY87
    report.auxConfig = _activeAuxConfig;
    report.mag = _auxBus.hasMag();
    report.baro = _auxBus.hasBaro();
    report.magMs = _auxBus.lastMagMs();
    report.baroMs = _auxBus.lastBaroMs();
#endif
    _status.publish(report);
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
    // One burst reads INT_STATUS and the corresponding sample. An ACK with
    // an unchanged register image cannot refresh the measurement timestamp.
    uint8_t reg = imu.accelReg - 1u;
    uint8_t frame[SensorDmaBus::MPU_RAW_LEN];
    static_assert(sizeof(frame) == GyroAccelDriver::RAW_LEN + 1, "MPU burst size");
    if (!_bus().writeRaw(imu.address, &reg, 1, true)) {
        _setFault(SensorFaultCode::I2cRawWriteFailed);
        return false;
    }
    if (!_bus().readRaw(imu.address, frame, sizeof(frame), false) || !(frame[0] & 1u)) {
        _setFault(SensorFaultCode::I2cRawReadFailed);
        return false;
    }
    memcpy(raw, frame + 1, GyroAccelDriver::RAW_LEN);
    return true;
}

bool SensorManager::imuConfigured() const {
    DriverStatus report = {};
    return _status.read(report) && report.configured;
}

bool SensorManager::isImuAvailable() const {
    SensorBuffer sample = {};
    return imuConfigured() && _latest.read(sample) && sample.valid &&
           sample.health == SensorHealth::Ok &&
           uint32_t(micros() - sample.timestamp) <= SENSOR_STALE_TIMEOUT_US;
}

bool SensorManager::isDmaOk() const {
    DriverStatus report = {};
    return _status.read(report) && report.dma && isImuAvailable();
}

SensorCapabilityStatus SensorManager::capabilities() const {
    SensorCapabilityStatus status = {};
    status.imuAvailable = isImuAvailable();
    status.magAvailable = hasMag();
    status.baroAvailable = hasBaro();
    status.gpsAvailable = false;
    if (status.imuAvailable) status.functionMask |= SENSOR_CAP_IMU;
    if (status.magAvailable) status.functionMask |= SENSOR_CAP_MAG;
    if (status.baroAvailable) status.functionMask |= SENSOR_CAP_BARO;
    return status;
}

SensorFaultCode SensorManager::getFaultCode() const {
    DriverStatus report = {};
    return _status.read(report) ? report.fault : SensorFaultCode::I2cRawReadFailed;
}

const char* SensorManager::getFaultText() const {
    switch (getFaultCode()) {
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
    _dmaBus.releaseMpu();
    _dmaAttempted = _dmaFastPath = false;
    _mpuDmaTimeouts = 0;
    _faultCode = _auxFault = SensorFaultCode::None;
    _lastWhoAmI = _i2cRegisterScanCount = _i2cAckScanCount = 0;
    _imuAvailable = false;
    _recovery = MpuRecovery::Idle;
    _mpuPollingFailures = 0;
    _gyroAccelDriver.resetFilters();
    SensorBuffer initial = {};
    initial.health = SensorHealth::WarmingUp;
    _latest.publish(initial);
#ifdef USE_GY87
    _auxBus = SensorAuxBus{};
#endif
    if (!ModuleSetupRuntime::validateI2cPinSetup(_sdaPin, _sclPin)) {
        Logger::log("[SENSOR] Gecersiz I2C pin haritasi, bus devre disi.");
        _publishStatus();
        return;
    }
    _bus().init(_sdaPin, _sclPin, I2C_SENSOR_BAUD_HZ);

    // The same identity, scale and interrupt setup applies at boot and after
    // power loss. Only boot can advance all the steps synchronously.
    _recovery = MpuRecovery::Identity;
    while (_recovery != MpuRecovery::Idle) {
        const auto step = _recovery;
        if (!_recoverMpuStep(true)) break;
        if (step == MpuRecovery::Wake) delay(10);
    }
    if (_imuAvailable) {
        _configureDmaOnce();
        if (!_dmaFastPath) Logger::log("[SENSOR] MPU6050 HAL I2C polling aktif.");
    } else {
        Logger::log("[SENSOR] MPU6050 bulunamadi veya ayarlanamadi. Tekrar denenecek.");
    }
#ifdef USE_GY87
    _activeAuxConfig = _auxConfig();
    _auxBus.configure(_bus(), _baroDriver, _hasMag, _hasBaro, _auxFault,
                      _activeAuxConfig & BARO_ENABLED, _activeAuxConfig & MAG_ENABLED,
                      _activeAuxConfig >> 2);
    if (magEnabled() && !_hasMag) Logger::log("[SENSOR] Manyetometre bulunamadi.");
    if (baroEnabled() && !_hasBaro) Logger::log("[SENSOR] BMP085/180 bulunamadi.");
#endif
    scanI2cBus();
    _publishStatus();
}

void SensorManager::_configureDmaOnce() {
#if AEROPICO_SENSOR_DMA_ENABLED
    if (_dmaAttempted) return;
    _dmaAttempted = true;
    RP2350I2C* rpBus = _rpBus();
    _dmaFastPath = rpBus && _dmaBus.configureMpu(*rpBus);
    if (!_dmaFastPath) _setFault(SensorFaultCode::DmaChannelClaimFailed);
#endif
}

void SensorManager::_mpu_start_dma_read() {
    RP2350I2C* rpBus = _rpBus();
    if (!_dmaFastPath || !rpBus || !_dmaBus.hasMpuChannels()) {
        _setFault(SensorFaultCode::DmaChannelClaimFailed);
        _fallbackToPolling();
        return;
    }
    const ImuDeviceProfile& imu = *_imuProfile;
    _dmaBus.startMpuRead(*rpBus, imu.address, imu.accelReg - 1u, micros());
}

void SensorManager::_fallbackToPolling() {
    _dmaBus.releaseMpu();
    // Recover FIFOs and the SDK's repeated-start state after an aborted
    // transfer. Stay in polling until reinitialisation, even after hot-plug.
    if (RP2350I2C* rpBus = _rpBus()) rpBus->init(_sdaPin, _sclPin, I2C_SENSOR_BAUD_HZ);
    _dmaFastPath = false;
    _imuAvailable = false;
    _recovery = MpuRecovery::Identity;
    _mpuPollingFailures = 1;
    _mpuPollingRetryNotBeforeUs = micros() + MPU_POLL_RETRY_STEP_US;
    Logger::log("[SENSOR] DMA iptal edildi. MPU6050 polling ile yeniden aranacak.");
}

void SensorManager::_serviceAuxSensors(SensorBuffer& buffer) {
#ifdef USE_GY87
    _activeAuxConfig = _auxConfig();
    _auxBus.setEnabled(_activeAuxConfig & BARO_ENABLED, _activeAuxConfig & MAG_ENABLED,
                       _activeAuxConfig >> 2, _auxFault);
    const float imuTemperature = buffer.tempC;
    _auxBus.update(_bus(), _magDriver, _baroDriver, buffer, _auxFault);
    buffer.tempC = imuTemperature;
#else
    (void)buffer;
#endif
}

bool SensorManager::_recoverMpuStep(bool boot) {
    const auto& imu = *_imuProfile;
    uint8_t id = 0;
    uint8_t settings[3] = {};
    bool ok = false;
    switch (_recovery) {
        case MpuRecovery::Identity:
            ok = _readWhoAmI(id);
            if (boot && ok) _lastWhoAmI = id;
            if (ok && id != imu.whoAmIValue) {
                _setFault(SensorFaultCode::WhoamiMismatch);
                ok = false;
            }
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
        case MpuRecovery::ReadyInterrupt:
            ok = _mpu_write_reg(0x38, 0x01); // INT_ENABLE.DATA_RDY_EN
            break;
#ifdef USE_GY87
        case MpuRecovery::Master:
            ok = _mpu_write_reg(0x6A, 0x00);
            break;
        case MpuRecovery::Bypass:
            ok = _mpu_write_reg(0x37, 0x02);
            break;
#endif
        case MpuRecovery::Verify:
            // ACK alone is insufficient. The backend assumes +/-8 g and
            // +/-500 deg/s when decoding every sample.
            ok = _bus().readRegisters(imu.address, imu.dlpfReg, settings, sizeof(settings)) &&
                 settings[0] == imu.dlpfValue && settings[1] == imu.gyroConfigValue &&
                 settings[2] == imu.accelConfigValue;
            if (!ok) _setFault(SensorFaultCode::I2cRawReadFailed);
            break;
        case MpuRecovery::Idle:
            return false;
    }
    if (!ok) {
        _imuAvailable = false;
        _recovery = MpuRecovery::Identity;
        _mpuPollingFailures = 1;
        _mpuPollingRetryNotBeforeUs = micros() + MPU_POLL_RETRY_MAX_US;
        return false;
    }
    _mpuPollingRetryNotBeforeUs = micros() + (_recovery == MpuRecovery::Wake ? 10000U : 0U);
    if (_recovery == MpuRecovery::Verify) {
        _recovery = MpuRecovery::Idle;
        _imuAvailable = true;
        _gyroAccelDriver.resetFilters();
    } else {
        _recovery = static_cast<MpuRecovery>(static_cast<uint8_t>(_recovery) + 1U);
    }
    return true;
}

bool SensorManager::_acceptFrame(const uint8_t* raw, uint32_t sampleUs) {
    SensorBuffer buf = {};
    _gyroAccelDriver.parseRawSample(raw, _imuCalibration, buf, sampleUs);
    if (!buf.valid) {
        _latest.publish(buf);
        _setFault(SensorFaultCode::I2cRawReadFailed);
        return false;
    }
    _mpuPollingFailures = 0;
    _mpuDmaTimeouts = 0;
    _faultCode = SensorFaultCode::None;
    _observeCalibrationRawFrame(raw);
    _serviceAuxSensors(buf);
    _latest.publish(buf);
    return true;
}

void SensorManager::update() {
    _updateSensors();
    _publishStatus();
}

void SensorManager::_updateSensors() {
    if (!_imuAvailable && _recovery == MpuRecovery::Idle) return; // invalid pins
    if (!_dmaFastPath) {
        const uint32_t nowUs = micros();
        if (_mpuPollingFailures != 0 && (int32_t)(nowUs - _mpuPollingRetryNotBeforeUs) < 0) {
            SensorBuffer scratch = {};
            _serviceAuxSensors(scratch);
            return;
        }
        if (_recovery != MpuRecovery::Idle) {
            _recoverMpuStep();
            // A device missing at startup may become available later.
            if (_imuAvailable) _configureDmaOnce();
            return;
        }
        uint8_t raw[GyroAccelDriver::RAW_LEN];
        if (!_readRawFrame(raw)) {
            SensorBuffer scratch = {};
            _serviceAuxSensors(scratch);
            if (_mpuPollingFailures < 10) _mpuPollingFailures++;
            if (_mpuPollingFailures >= 4) {
                _recovery = MpuRecovery::Identity;
                _imuAvailable = false;
                // Never let a micros() rollover resurrect the old sample.
                SensorBuffer expired = {};
                expired.health = SensorHealth::Timeout;
                expired.timestamp = nowUs;
                _latest.publish(expired);
            }
            _mpuPollingRetryNotBeforeUs = nowUs + MPU_POLL_RETRY_STEP_US * _mpuPollingFailures;
            return;
        }
        if (!_acceptFrame(raw, micros())) {
            _imuAvailable = false;
            _mpuPollingFailures = 1;
            _mpuPollingRetryNotBeforeUs = nowUs + MPU_POLL_RETRY_STEP_US;
            _recovery = MpuRecovery::Identity;
        }
        return;
    }

    if (!_dmaBus.mpuActive()) {
        _mpu_start_dma_read();
        return;
    }
    // Even a completed transfer is stale if the task resumed too late.
    const uint32_t nowUs = micros();
    if (_dmaBus.hasMpuError()) {
        SensorBuffer invalid = {};
        invalid.health = SensorHealth::Invalid;
        invalid.timestamp = nowUs;
        _latest.publish(invalid);
        _setFault(SensorFaultCode::I2cRawReadFailed);
        _fallbackToPolling();
        return;
    }
    if (_dmaBus.mpuTimedOut(nowUs, I2C_DMA_TIMEOUT_US)) {
        _dmaBus.abortMpu();
        _setFault(SensorFaultCode::DmaTransferTimeout);
        SensorBuffer timedOut = {};
        timedOut.health = SensorHealth::Timeout;
        timedOut.timestamp = nowUs;
        _latest.publish(timedOut);
        if (++_mpuDmaTimeouts >= MPU_DMA_TIMEOUT_FALLBACK_LIMIT) _fallbackToPolling();
        else {
            // Never reuse the controller's RX FIFO after a partial transfer.
            _rpBus()->init(_sdaPin, _sclPin, I2C_SENSOR_BAUD_HZ);
            _mpu_start_dma_read();
        }
        return;
    }
    if (!_dmaBus.isMpuReady()) return;
    _dmaBus.finishMpu();
    const uint8_t* frame = _dmaBus.mpuBuffer();
    if (!(frame[0] & 1u)) {
        SensorBuffer invalid = {};
        invalid.health = SensorHealth::Invalid;
        invalid.timestamp = nowUs;
        _latest.publish(invalid);
        _setFault(SensorFaultCode::I2cRawReadFailed);
        _fallbackToPolling();
        return;
    }
    if (!_acceptFrame(frame + 1, _dmaBus.mpuStartUs())) {
        _fallbackToPolling();
        return;
    }
    _mpu_start_dma_read();
}

SensorBuffer SensorManager::getLatest() {
    SensorBuffer copy = {};
    if (!_latest.read(copy)) return {};
    if (copy.health == SensorHealth::Timeout || copy.health == SensorHealth::Invalid) return copy;

    SensorQuality quality = _healthMonitor.evaluateQuality(
        imuConfigured(),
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
bool SensorManager::hasMag() const {
    DriverStatus s = {};
    const uint8_t cfg = _auxConfig();
    return _status.read(s) && s.mag && (cfg & MAG_ENABLED) &&
           (s.auxConfig >> 2) == (cfg >> 2) && uint32_t(millis() - s.magMs) < SensorAuxBus::STALE_MS;
}
bool SensorManager::hasBaro() const {
    DriverStatus s = {};
    return _status.read(s) && s.baro && baroEnabled() &&
           uint32_t(millis() - s.baroMs) < SensorAuxBus::STALE_MS;
}
#else
bool SensorManager::hasMag() const { return false; }
bool SensorManager::hasBaro() const { return false; }
#endif
