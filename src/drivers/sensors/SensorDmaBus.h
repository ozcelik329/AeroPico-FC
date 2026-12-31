#ifndef SENSOR_DMA_BUS_H
#define SENSOR_DMA_BUS_H

#include <Arduino.h>
#include "../../hal/rp2350/RP2350_I2C.h"
#include "hardware/dma.h"
#include "hardware/i2c.h"

class SensorDmaBus {
  public:
    static constexpr size_t MPU_RAW_LEN = 15; // INT_STATUS plus 14 sensor bytes

    bool configureMpu(RP2350I2C& bus);

    bool hasMpuChannels() const { return _mpuRxChan >= 0 && _mpuTxChan >= 0; }

    void startMpuRead(RP2350I2C& bus, uint8_t address, uint8_t reg, uint32_t nowUs);
    bool mpuActive() const { return _mpuActive; }
    bool hasMpuError() const;
    bool isMpuReady() const;
    bool mpuTimedOut(uint32_t nowUs, uint32_t timeoutUs) const;
    void finishMpu();
    void abortMpu();
    void releaseMpu();
    uint32_t mpuStartUs() const { return _mpuStartUs; }

    const uint8_t* mpuBuffer() const { return _mpuRx; }

  private:
    static constexpr uint16_t READ_CMD = I2C_IC_DATA_CMD_CMD_BITS;
    static constexpr uint16_t RESTART_CMD = I2C_IC_DATA_CMD_RESTART_BITS;
    static constexpr uint16_t STOP_CMD = I2C_IC_DATA_CMD_STOP_BITS;

    RP2350I2C* _owner = nullptr;
    int _mpuRxChan = -1;
    int _mpuTxChan = -1;
    uint8_t _mpuRx[MPU_RAW_LEN] = {};
    uint16_t _mpuCmd[1 + MPU_RAW_LEN] = {};
    uint32_t _mpuStartUs = 0;
    bool _mpuActive = false;

    void prepareMpuCommands(uint8_t reg);
};

#endif
