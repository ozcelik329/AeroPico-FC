#include "SensorDmaBus.h"

bool SensorDmaBus::configureMpu(RP2350I2C& bus) {
    releaseMpu();
    _mpuRxChan = dma_claim_unused_channel(false);
    _mpuTxChan = dma_claim_unused_channel(false);
    if (!hasMpuChannels()) {
        if (_mpuRxChan >= 0) dma_channel_unclaim(_mpuRxChan);
        if (_mpuTxChan >= 0) dma_channel_unclaim(_mpuTxChan);
        _mpuRxChan = -1;
        _mpuTxChan = -1;
        return false;
    }

    dma_channel_config rxCfg = dma_channel_get_default_config(_mpuRxChan);
    channel_config_set_transfer_data_size(&rxCfg, DMA_SIZE_8);
    channel_config_set_read_increment(&rxCfg, false);
    channel_config_set_write_increment(&rxCfg, true);
    channel_config_set_dreq(&rxCfg, bus.dmaDreq(false));

    dma_channel_configure(
        _mpuRxChan,
        &rxCfg,
        _mpuRx,
        bus.dataCommandRegister(),
        MPU_RAW_LEN,
        false
    );

    dma_channel_config txCfg = dma_channel_get_default_config(_mpuTxChan);
    channel_config_set_transfer_data_size(&txCfg, DMA_SIZE_16);
    channel_config_set_read_increment(&txCfg, true);
    channel_config_set_write_increment(&txCfg, false);
    channel_config_set_dreq(&txCfg, bus.dmaDreq(true));

    dma_channel_configure(
        _mpuTxChan,
        &txCfg,
        bus.dataCommandRegister(),
        _mpuCmd,
        1 + MPU_RAW_LEN,
        false
    );

    return true;
}

void SensorDmaBus::prepareMpuCommands(uint8_t reg) {
    _mpuCmd[0] = reg;
    for (size_t i = 0; i < MPU_RAW_LEN; i++) {
        _mpuCmd[1 + i] = READ_CMD |
            (i == 0 ? RESTART_CMD : 0) |
            (i == MPU_RAW_LEN - 1 ? STOP_CMD : 0);
    }
}

void SensorDmaBus::startMpuRead(RP2350I2C& bus, uint8_t address, uint8_t reg, uint32_t nowUs) {
    if (!hasMpuChannels()) {
        return;
    }

    prepareMpuCommands(reg);

    dma_channel_set_write_addr(_mpuRxChan, _mpuRx, false);
    dma_channel_set_trans_count(_mpuRxChan, MPU_RAW_LEN, false);
    dma_channel_set_read_addr(_mpuTxChan, _mpuCmd, false);
    dma_channel_set_write_addr(_mpuTxChan, bus.dataCommandRegister(), false);
    dma_channel_set_trans_count(_mpuTxChan, 1 + MPU_RAW_LEN, false);

    bus.setTarget(address);
    bus.setDmaEnabled(true, true);

    dma_channel_start(_mpuRxChan);
    dma_channel_start(_mpuTxChan);
    _mpuStartUs = nowUs;
    _mpuActive = true;
}

bool SensorDmaBus::isMpuReady() const {
    return _mpuActive && hasMpuChannels() && !dma_channel_is_busy(_mpuRxChan) &&
           !dma_channel_is_busy(_mpuTxChan);
}

bool SensorDmaBus::mpuTimedOut(uint32_t nowUs, uint32_t timeoutUs) const {
    return _mpuActive && hasMpuChannels() && (uint32_t)(nowUs - _mpuStartUs) > timeoutUs;
}

void SensorDmaBus::finishMpu() {
    _mpuActive = false;
}

void SensorDmaBus::abortMpu() {
    if (_mpuRxChan >= 0) dma_channel_abort(_mpuRxChan);
    if (_mpuTxChan >= 0) dma_channel_abort(_mpuTxChan);
    _mpuActive = false;
}

void SensorDmaBus::releaseMpu() {
    if (_mpuActive) abortMpu();
    if (_mpuRxChan >= 0) dma_channel_unclaim(_mpuRxChan);
    if (_mpuTxChan >= 0) dma_channel_unclaim(_mpuTxChan);
    _mpuRxChan = _mpuTxChan = -1;
}
