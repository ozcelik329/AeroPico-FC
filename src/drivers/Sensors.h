#ifndef SENSORS_H
#define SENSORS_H

#include <Arduino.h>
#include "board/Config.h"
#include "pico/platform.h"
#include "IDrivers.h"
#include "sensors/SensorHealthMonitor.h"
#include "sensors/SensorCalibration.h"
#include "sensors/SensorBackendRegistry.h"
#include "sensors/SensorDmaBus.h"
#include "sensors/SensorAuxBus.h"
#include "sensors/baro/BaroDriver.h"
#include "sensors/gyro/GyroAccelDriver.h"
#include "sensors/mag/MagDriver.h"
#include "../hal/HAL_I2C.h"
#include "../hal/rp2350/RP2350_I2C.h"

#include "../core/data/SeqlockTopic.h"

#define BOOT_CAL_SAMPLES    256

#include "../types.h"

class SensorManager : public IImuDriver, public IMagDriver, public IBaroDriver, public IGpsDriver {
  public:
    void init();
    void setI2CBus(IHALI2C* bus);
    void setI2CBus(RP2350I2C* bus);
    void configureI2CPins(uint8_t sdaPin, uint8_t sclPin);
    // Request only. The sensor task owns all bus transactions.
    void configureAuxSensors(bool baroEnabled, bool magEnabled, uint8_t magType);
    bool baroEnabled() const { return _auxConfig() & BARO_ENABLED; }
    bool magEnabled() const { return _auxConfig() & MAG_ENABLED; }
    bool imuConfigured() const;
    void update();
    SensorBuffer getLatest();

    bool isImuAvailable() const override;
    bool isDmaOk() const override;
    SensorCapabilityStatus capabilities() const;
    SensorFaultCode getFaultCode() const;
    const char* getFaultText() const;
    uint8_t getI2cRegisterScanCount() const { return _i2cRegisterScanCount; }
    uint8_t getI2cRegisterScanAddress(uint8_t index) const {
        return index < _i2cRegisterScanCount ? _i2cRegisterScanAddresses[index] : 0;
    }
    uint8_t getI2cRegisterScanValue(uint8_t index) const {
        return index < _i2cRegisterScanCount ? _i2cRegisterScanValues[index] : 0;
    }
    bool getI2cRegisterProbeValue(uint8_t address, uint8_t reg, uint8_t& value) const;
    uint8_t getI2cAckScanCount() const { return _i2cAckScanCount; }
    uint8_t getI2cAckScanAddress(uint8_t index) const {
        return index < _i2cAckScanCount ? _i2cAckScanAddresses[index] : 0;
    }
    uint8_t getLastWhoAmI() const { return _lastWhoAmI; }
    bool runBootCalibration() override;
    bool beginImuCalibration();
    bool isImuCalibrationActive() const;
    bool takeImuCalibrationResult(ImuCalibration& calibration, bool& success);
    ImuCalibration getImuCalibration() const;
    void setImuCalibration(const ImuCalibration& calibration);

    // Driver capability queries
    bool hasMag() const override;
    bool hasBaro() const override;
    void beginMagCalibration();
    bool observeMagCalibrationSample(float mx, float my, float mz);
    MagCalibration finishMagCalibration();
    MagCalibration getMagCalibration() const;
    void setMagCalibration(const MagCalibration& calibration);

  private:
#ifdef USE_GY87
    bool _hasMag = false, _hasBaro = false; // boot detection, never live health
#endif
    bool _imuAvailable = false;
    uint8_t _lastWhoAmI = 0;
    SensorFaultCode _faultCode = SensorFaultCode::None;

    const ImuDeviceProfile* _imuProfile = &SensorBackendRegistry::mpu6050();
    static constexpr uint8_t BARO_ENABLED = 1, MAG_ENABLED = 2;
    uint8_t _requestedAuxConfig = BARO_ENABLED | MAG_ENABLED;
    uint8_t _activeAuxConfig = 0;
    uint8_t _auxConfig() const {
        return __atomic_load_n(&_requestedAuxConfig, __ATOMIC_ACQUIRE);
    }
    struct DriverStatus {
        bool configured, dma, mag, baro;
        uint8_t auxConfig;
        uint32_t magMs, baroMs;
        SensorFaultCode fault;
    };
    SeqlockTopic<DriverStatus> _status;
    SensorFaultCode _auxFault = SensorFaultCode::None;
    void _publishStatus();
    void _updateSensors();
    void _fallbackToPolling();
    bool _acceptFrame(const uint8_t* raw, uint32_t sampleUs);

    SensorDmaBus _dmaBus;
#ifdef USE_GY87
    SensorAuxBus _auxBus;
#endif
    GyroAccelDriver _gyroAccelDriver;
    MagDriver _magDriver;
    BaroDriver _baroDriver;
    SensorHealthMonitor _healthMonitor;
    SensorCalibration _calibration;
    enum class ImuCalibrationState : uint8_t {
        Idle = 0,
        Collecting,
        Complete,
        Failed
    };
    ImuCalibrationState _imuCalibrationState = ImuCalibrationState::Idle;
    uint16_t _imuCalibrationSamples = 0;
    uint32_t _imuCalibrationStartMs = 0;
    ImuCalibration _lastAsyncImuCalibration = {};
    IHALI2C* _i2cBus = nullptr;
    RP2350I2C* _rp2350Bus = nullptr;
    uint8_t _sdaPin = PIN_SDA;
    uint8_t _sclPin = PIN_SCL;
    bool _dmaFastPath = false;
    bool _dmaAttempted = false;
    void _configureDmaOnce();
    uint8_t _mpuDmaTimeouts = 0;
    enum class MpuRecovery : uint8_t {
        Idle, Identity, Wake, Accel, Gyro, Filter, ReadyInterrupt,
#ifdef USE_GY87
        Master, Bypass,
#endif
        Verify
    };
    MpuRecovery _recovery = MpuRecovery::Idle;
    bool _recoverMpuStep(bool boot = false);
    uint8_t _mpuPollingFailures = 0;
    uint32_t _mpuPollingRetryNotBeforeUs = 0;
    uint8_t _i2cRegisterScanCount = 0;
    uint8_t _i2cRegisterScanAddresses[16] = {};
    uint8_t _i2cRegisterScanRegisters[16] = {};
    uint8_t _i2cRegisterScanValues[16] = {};
    uint8_t _i2cAckScanCount = 0;
    uint8_t _i2cAckScanAddresses[32] = {};

    // Boot kalibrasyon ofsetleri
    float _gyroBiasX = 0.0f, _gyroBiasY = 0.0f, _gyroBiasZ = 0.0f;
    float _accelBiasX = 0.0f, _accelBiasY = 0.0f, _accelBiasZ = 0.0f;
    ImuCalibration _imuCalibration = {};

    bool _readWhoAmI(uint8_t& whoami);
    bool _readRawSample(int16_t& raw_ax, int16_t& raw_ay, int16_t& raw_az,
                        int16_t& raw_gx, int16_t& raw_gy, int16_t& raw_gz,
                        int16_t* raw_temp = nullptr);

    bool _mpu_write_reg(uint8_t reg, uint8_t val);
    void _mpu_start_dma_read();
    bool _readRawFrame(uint8_t raw[GyroAccelDriver::RAW_LEN]);
    void _observeCalibrationRawFrame(const uint8_t raw[GyroAccelDriver::RAW_LEN]);
    void _serviceAuxSensors(SensorBuffer& buffer);
    void _finishAsyncImuCalibration();
    void _setFault(SensorFaultCode code);
    void scanI2cBus();
    void _scanI2cRegisterProbes();
    void _scanI2cAckBus();
    IHALI2C& _bus();
    RP2350I2C* _rpBus();

    SeqlockTopic<SensorBuffer> _latest;
};

#endif
