#include "Sensors.h"

bool SensorManager::getI2cRegisterProbeValue(uint8_t address, uint8_t reg, uint8_t& value) const {
    for (uint8_t i = 0; i < _i2cRegisterScanCount; ++i) {
        if (_i2cRegisterScanAddresses[i] == address && _i2cRegisterScanRegisters[i] == reg) {
            value = _i2cRegisterScanValues[i];
            return true;
        }
    }
    return false;
}

void SensorManager::scanI2cBus() {
    // Boot only. Runtime diagnostics read this cache without touching I2C.
    _scanI2cAckBus();
    _scanI2cRegisterProbes();
}

void SensorManager::_scanI2cAckBus() {
    _i2cAckScanCount = 0;
    RP2350I2C* rpBus = _rpBus();
    for (uint8_t address = 0x08; address < 0x78; ++address) {
        uint8_t value = 0;
        const bool present = rpBus ? rpBus->probeAddress(address) : _bus().readRaw(address, &value, 1, false);
        if (present &&
            _i2cAckScanCount < sizeof(_i2cAckScanAddresses)) {
            _i2cAckScanAddresses[_i2cAckScanCount++] = address;
        }
    }
}

void SensorManager::_scanI2cRegisterProbes() {
    struct Probe {
        uint8_t address;
        uint8_t reg;
    };
    static constexpr Probe probes[] = {
        {0x68, 0x75}, // MPU6050 WHOAMI
        {0x77, 0xD0}, // BMP085/BMP180 chip ID
        {0x1E, 0x0A}, // HMC5883L ID A
        {0x0D, 0x00}, // QMC5883 family data/status area
        {0x2C, 0x00}  // GY-87 clone/QMC variant seen on bench
    };

    _i2cRegisterScanCount = 0;
    for (const Probe& probe : probes) {
        uint8_t value = 0;
        if (_bus().readRegisters(probe.address, probe.reg, &value, 1) &&
            _i2cRegisterScanCount < sizeof(_i2cRegisterScanAddresses)) {
            _i2cRegisterScanAddresses[_i2cRegisterScanCount] = probe.address;
            _i2cRegisterScanRegisters[_i2cRegisterScanCount] = probe.reg;
            _i2cRegisterScanCount++;
            _i2cRegisterScanValues[_i2cRegisterScanCount - 1] = value;
        }
    }
}

void SensorManager::_seedI2cProbe(uint8_t address, uint8_t reg, uint8_t value) {
    for (uint8_t i = 0; i < _i2cAckScanCount; ++i) {
        if (_i2cAckScanAddresses[i] == address) {
            goto seed_register;
        }
    }
    if (_i2cAckScanCount < sizeof(_i2cAckScanAddresses)) {
        _i2cAckScanAddresses[_i2cAckScanCount++] = address;
    }

seed_register:
    for (uint8_t i = 0; i < _i2cRegisterScanCount; ++i) {
        if (_i2cRegisterScanAddresses[i] == address && _i2cRegisterScanRegisters[i] == reg) {
            _i2cRegisterScanValues[i] = value;
            return;
        }
    }
    if (_i2cRegisterScanCount < sizeof(_i2cRegisterScanAddresses)) {
        _i2cRegisterScanAddresses[_i2cRegisterScanCount] = address;
        _i2cRegisterScanRegisters[_i2cRegisterScanCount] = reg;
        _i2cRegisterScanValues[_i2cRegisterScanCount] = value;
        _i2cRegisterScanCount++;
    }
}
