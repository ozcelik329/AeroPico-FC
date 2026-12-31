#include "SensorAuxBus.h"
#include "SensorBackendRegistry.h"

#ifdef USE_GY87

static void setFaultIfNeeded(SensorFaultCode& faultCode, SensorFaultCode code) {
    if (code != SensorFaultCode::None) {
        faultCode = code;
    }
}

static constexpr uint8_t AUX_LIVENESS_FAIL_LIMIT = 8;

// At 200 Hz a healthy pressure conversion plus a magnetic read takes
// about 55 ms. Give both devices headroom for polling and MPU retries.
static constexpr uint32_t AUX_STALE_MS = 350;
static constexpr uint32_t AUX_RETRY_MS = 500;

bool SensorAuxBus::configure(IHALI2C& bus,
                             BaroDriver& baroDriver,
                             bool& hasMag,
                             bool& hasBaro,
                             SensorFaultCode& faultCode) {
    *this = SensorAuxBus{};
    // Only boot performs all setup transactions in a row. A runtime retry
    // advances exactly one register transaction per sensor service call.
    _probe = Probe::MagId;
    while (_probe != Probe::Idle) probeStep(bus, baroDriver, faultCode);
    _probe = Probe::BaroId;
    while (_probe != Probe::Idle) probeStep(bus, baroDriver, faultCode);
    hasMag = _magProfile != nullptr;
    hasBaro = _baroProfile != nullptr;
    return hasMag || hasBaro;
}

void SensorAuxBus::loseMag(SensorFaultCode& faultCode) {
    _magProfile = nullptr;
    _hasMag = false;
    _magFailCount = 0;
    _magRetryMs = millis();
    faultCode = SensorFaultCode::MagReadFailed;
}

void SensorAuxBus::loseBaro(SensorFaultCode& faultCode) {
    _baroProfile = nullptr;
    _hasBaro = false;
    _baroFailCount = 0;
    _bmpState = BMP_IDLE;
    _baroRetryMs = millis();
    faultCode = SensorFaultCode::BaroReadFailed;
}

void SensorAuxBus::probeStep(IHALI2C& bus, BaroDriver& baroDriver, SensorFaultCode& faultCode) {
    const auto& mag = SensorBackendRegistry::hmc5883l();
    const auto& baro = SensorBackendRegistry::bmp085();
    uint8_t bytes[22] = {};
    switch (_probe) {
        case Probe::MagId:
            if (bus.readRegisters(mag.address, 0x0A, bytes, 3) &&
                bytes[0] == 'H' && bytes[1] == '4' && bytes[2] == '3') {
                _probe = Probe::MagA;
                return;
            }
            break;
        case Probe::MagA:
            if (bus.writeRegister(mag.address, mag.configAReg, mag.configAValue)) {
                _probe = Probe::MagB;
                return;
            }
            break;
        case Probe::MagB:
            if (bus.writeRegister(mag.address, mag.configBReg, mag.configBValue)) {
                _probe = Probe::MagMode;
                return;
            }
            break;
        case Probe::MagMode:
            if (bus.writeRegister(mag.address, mag.modeReg, mag.modeValue)) {
                _magProfile = &mag;
                _magGoodMs = millis();
                _probe = Probe::Idle;
                return;
            }
            break;
        case Probe::BaroId:
            if (bus.readRegisters(baro.address, 0xD0, bytes, 1) && bytes[0] == 0x55) {
                _probe = Probe::BaroTrim;
                return;
            }
            break;
        case Probe::BaroTrim:
            if (bus.readRegisters(baro.address, baro.calibrationReg, bytes, sizeof(bytes)) &&
                baroDriver.loadCalibration(bytes)) {
                baroDriver.setOversampling(baro.pressureOversampling);
                _baroProfile = &baro;
                _bmpState = BMP_IDLE;
                _baroGoodMs = millis();
                _probe = Probe::Idle;
                return;
            }
            break;
        case Probe::Idle:
            return;
    }
    if (_probe == Probe::BaroId || _probe == Probe::BaroTrim) loseBaro(faultCode);
    else loseMag(faultCode);
    _probe = Probe::Idle;
}

void SensorAuxBus::update(IHALI2C& bus,
                          MagDriver& magDriver,
                          BaroDriver& baroDriver,
                          SensorBuffer& buffer,
                          SensorFaultCode& faultCode) {
    buffer.mx = buffer.my = buffer.mz = 0.0f;
    buffer.baroValid = false;
    buffer.pressureHpa = 0.0f;
    const uint32_t now = millis();
    if (!_running) {
        // Boot calibration may have occupied the sensor task for a second.
        _magGoodMs = _baroGoodMs = now;
        _running = true;
    }
    if (_magProfile && now - _magGoodMs >= AUX_STALE_MS) loseMag(faultCode);
    if (_baroProfile && now - _baroGoodMs >= AUX_STALE_MS) loseBaro(faultCode);
    if (_probe == Probe::Idle) {
        if (!_magProfile && now - _magRetryMs >= AUX_RETRY_MS) _probe = Probe::MagId;
        else if (!_baroProfile && now - _baroRetryMs >= AUX_RETRY_MS) _probe = Probe::BaroId;
    }
    if (_probe != Probe::Idle) {
        probeStep(bus, baroDriver, faultCode);
        return;
    }
    // Wait one complete HMC conversion after reconfiguration (15 Hz).
    if (_magProfile && _magTurn && _bmpState == BMP_IDLE &&
        (_hasMag || now - _magGoodMs >= 70)) {
        readMag(bus, magDriver, buffer, faultCode);
        _magTurn = false;
    } else {
        if (_baroProfile) readBaro(bus, baroDriver, buffer, faultCode);
        _magTurn = true;
    }
}

bool SensorAuxBus::writeReg(IHALI2C& bus,
                            uint8_t address,
                            uint8_t reg,
                            uint8_t value,
                            SensorFaultCode& faultCode) {
    if (!bus.writeRegister(address, reg, value)) {
        setFaultIfNeeded(faultCode, SensorFaultCode::AuxI2cWriteFailed);
        return false;
    }
    return true;
}

bool SensorAuxBus::readRegsPolling(IHALI2C& bus,
                                   uint8_t address,
                                   uint8_t reg,
                                   uint8_t* dest,
                                   size_t len,
                                   SensorFaultCode& faultCode) {
    if (!dest || len == 0 || !bus.readRegisters(address, reg, dest, len)) {
        setFaultIfNeeded(faultCode, SensorFaultCode::AuxPollingFallbackFailed);
        return false;
    }
    return true;
}

void SensorAuxBus::noteMagReadOk(SensorFaultCode& faultCode) {
    _hasMag = true;
    _magGoodMs = millis();
    _magFailCount = 0;
    if (faultCode == SensorFaultCode::MagReadFailed ||
        faultCode == SensorFaultCode::AuxDmaTransferTimeout ||
        faultCode == SensorFaultCode::AuxPollingFallbackFailed ||
        faultCode == SensorFaultCode::AuxI2cWriteFailed) {
        faultCode = SensorFaultCode::None;
    }
}

void SensorAuxBus::noteMagReadFail(SensorFaultCode& faultCode) {
    setFaultIfNeeded(faultCode, SensorFaultCode::MagReadFailed);
    if (++_magFailCount >= AUX_LIVENESS_FAIL_LIMIT) loseMag(faultCode);
}

void SensorAuxBus::noteBaroReadOk(SensorFaultCode& faultCode) {
    _hasBaro = true;
    _baroGoodMs = millis();
    _baroFailCount = 0;
    if (faultCode == SensorFaultCode::BaroReadFailed ||
        faultCode == SensorFaultCode::AuxDmaTransferTimeout ||
        faultCode == SensorFaultCode::AuxPollingFallbackFailed ||
        faultCode == SensorFaultCode::AuxI2cWriteFailed) {
        faultCode = SensorFaultCode::None;
    }
}

void SensorAuxBus::noteBaroReadFail(SensorFaultCode& faultCode) {
    setFaultIfNeeded(faultCode, SensorFaultCode::BaroReadFailed);
    _bmpState = BMP_IDLE; // Never pair an old temperature with a new pressure.
    if (++_baroFailCount >= AUX_LIVENESS_FAIL_LIMIT) loseBaro(faultCode);
}

void SensorAuxBus::readMag(IHALI2C& bus,
                           MagDriver& magDriver,
                           SensorBuffer& buffer,
                           SensorFaultCode& faultCode) {
    if (_magProfile &&
        readRegsPolling(bus, _magProfile->address, _magProfile->dataReg,
                        _magBytes, _magProfile->sampleLen, faultCode)) {
        const int16_t mx = (int16_t)(_magBytes[0] << 8 | _magBytes[1]);
        const int16_t my = (int16_t)(_magBytes[4] << 8 | _magBytes[5]);
        const int16_t mz = (int16_t)(_magBytes[2] << 8 | _magBytes[3]);
        magDriver.applySample(mx, my, mz, buffer);
        if (buffer.mx == 0.0f && buffer.my == 0.0f && buffer.mz == 0.0f)
            noteMagReadFail(faultCode);
        else
            noteMagReadOk(faultCode);
    } else {
        buffer.mx = buffer.my = buffer.mz = 0.0f;
        noteMagReadFail(faultCode);
    }
}

bool SensorAuxBus::readBaro(IHALI2C& bus,
                            BaroDriver& baroDriver,
                            SensorBuffer& buffer,
                            SensorFaultCode& faultCode) {
    if (!_baroProfile) {
        setFaultIfNeeded(faultCode, SensorFaultCode::BaroReadFailed);
        return false;
    }
    const BaroDeviceProfile& profile = *_baroProfile;
    if (_bmpState == BMP_IDLE) {
        if (!writeReg(bus, profile.address, profile.controlReg, profile.temperatureCommand, faultCode)) {
            noteBaroReadFail(faultCode);
            return false;
        }
        _bmpWaitUntilUs = micros() + profile.temperatureWaitUs;
        _bmpState = BMP_TEMP_PENDING;
        return false;
    }

    if (_bmpState == BMP_TEMP_PENDING) {
        if ((int32_t)(micros() - _bmpWaitUntilUs) < 0) return false;
        if (!readRegsPolling(bus, profile.address, profile.resultReg, _baroBytes, 2, faultCode)) {
            noteBaroReadFail(faultCode);
            return false;
        }
        baroDriver.setRawTemperature((int32_t)(_baroBytes[0] << 8) | _baroBytes[1]);
        _bmpState = BMP_TEMP_READ;
        return false;
    }

    if (_bmpState == BMP_TEMP_READ) {
        if (!writeReg(bus, profile.address, profile.controlReg,
                      profile.pressureCommand + (profile.pressureOversampling << 6), faultCode)) {
            noteBaroReadFail(faultCode);
            return false;
        }
        _bmpWaitUntilUs = micros() + profile.pressureWaitUs;
        _bmpState = BMP_PRESSURE_PENDING;
        return false;
    }

    if (_bmpState == BMP_PRESSURE_PENDING) {
        if ((int32_t)(micros() - _bmpWaitUntilUs) < 0) return false;
        if (!readRegsPolling(bus, profile.address, profile.resultReg, _baroBytes, 3, faultCode)) {
            noteBaroReadFail(faultCode);
            return false;
        }
        const int32_t up = ((int32_t)_baroBytes[0] << 16 | (int32_t)_baroBytes[1] << 8 | _baroBytes[2]) >> (8 - profile.pressureOversampling);
        _bmpState = BMP_IDLE;
        if (!baroDriver.applyRawPressure(up, buffer)) {
            noteBaroReadFail(faultCode);
            return false;
        }
        noteBaroReadOk(faultCode);
        return true;
    }

    return false;
}

#endif
