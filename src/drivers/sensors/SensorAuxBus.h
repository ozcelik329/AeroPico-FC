#ifndef SENSOR_AUX_BUS_H
#define SENSOR_AUX_BUS_H

#include <Arduino.h>
#include "board/Config.h"
#include "../../types.h"
#include "../../hal/HAL_I2C.h"
#include "SensorDeviceProfile.h"
#include "baro/BaroDriver.h"
#include "mag/MagDriver.h"

#ifdef USE_GY87

class SensorAuxBus {
  public:
    // TYPE_MAG selects 0=Auto, 1=HMC5883L, 2=QMC5883L.
    void setEnabled(bool baroEnabled, bool magEnabled, uint8_t magType, SensorFaultCode& fault);
    bool configure(IHALI2C& bus,
                   BaroDriver& baroDriver,
                   bool& hasMag,
                   bool& hasBaro,
                   SensorFaultCode& faultCode,
                   bool baroEnabled = true, bool magEnabled = true, uint8_t magType = 0);
    void update(IHALI2C& bus,
                MagDriver& magDriver,
                BaroDriver& baroDriver,
                SensorBuffer& buffer,
                SensorFaultCode& faultCode);
    bool hasMag() const { return _hasMag; }
    bool hasBaro() const { return _hasBaro; }
    uint32_t lastMagMs() const { return _magGoodMs; }
    uint32_t lastBaroMs() const { return _baroGoodMs; }
    static constexpr uint32_t STALE_MS = 350;

  private:
    enum class Probe : uint8_t {
        Idle, MagId, MagA, MagB, MagMode, MagVerify,
        QmcId, QmcPeriod, QmcMode, QmcVerify, BaroId, BaroTrim
    };
    bool _magEnabled = true, _baroEnabled = true;
    bool _readMagPending = false, _discardMag = false;
    uint8_t _magType = 0;
    Probe firstMagProbe() const { return _magType == 2 ? Probe::QmcId : Probe::MagId; }
    Probe _probe = Probe::Idle;
    uint32_t _magRetryMs = 0, _baroRetryMs = 0;
    uint32_t _magGoodMs = 0, _baroGoodMs = 0;
    bool _running = false;
    void probeStep(IHALI2C& bus, BaroDriver& baroDriver, SensorFaultCode& faultCode);
    void loseMag(SensorFaultCode& faultCode);
    void loseBaro(SensorFaultCode& faultCode);

    enum BmpState : uint8_t {
        BMP_IDLE,
        BMP_TEMP_PENDING,
        BMP_TEMP_READ,
        BMP_PRESSURE_PENDING
    };

    uint8_t _magBytes[6] = {};
    uint8_t _baroBytes[3] = {};
    const MagDeviceProfile* _magProfile = nullptr;
    const BaroDeviceProfile* _baroProfile = nullptr;
    BmpState _bmpState = BMP_IDLE;
    uint32_t _bmpWaitUntilUs = 0;
    bool _hasMag = false;
    bool _hasBaro = false;
    bool _magTurn = true;
    uint8_t _magFailCount = 0;
    uint8_t _baroFailCount = 0;

    bool writeReg(IHALI2C& bus, uint8_t address, uint8_t reg, uint8_t value, SensorFaultCode& faultCode);
    bool readRegsPolling(IHALI2C& bus,
                         uint8_t address,
                         uint8_t reg,
                         uint8_t* dest,
                         size_t len,
                         SensorFaultCode& faultCode);
    void noteMagReadOk(SensorFaultCode& faultCode);
    void noteMagReadFail(SensorFaultCode& faultCode);
    void noteBaroReadOk(SensorFaultCode& faultCode);
    void noteBaroReadFail(SensorFaultCode& faultCode);
    void readMag(IHALI2C& bus,
                 MagDriver& magDriver,
                 SensorBuffer& buffer,
                 SensorFaultCode& faultCode);
    bool readBaro(IHALI2C& bus,
                  BaroDriver& baroDriver,
                  SensorBuffer& buffer,
                  SensorFaultCode& faultCode);
};

#endif
#endif
