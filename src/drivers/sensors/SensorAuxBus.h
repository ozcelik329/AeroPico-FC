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
    bool configure(IHALI2C& bus,
                   BaroDriver& baroDriver,
                   bool& hasMag,
                   bool& hasBaro,
                   SensorFaultCode& faultCode);
    void update(IHALI2C& bus,
                MagDriver& magDriver,
                BaroDriver& baroDriver,
                SensorBuffer& buffer,
                SensorFaultCode& faultCode);
    bool hasMag() const { return _hasMag; }
    bool hasBaro() const { return _hasBaro; }

  private:
    enum class Probe : uint8_t { Idle, MagId, MagA, MagB, MagMode, BaroId, BaroTrim };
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
