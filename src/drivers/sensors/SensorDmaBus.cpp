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

    if (_mpuActive) return;
    _owner = &bus;
    _mpuRx[0] = 0; // DATA_RDY cannot carry over from a previous sample.
    prepareMpuCommands(reg);

    dma_channel_set_write_addr(_mpuRxChan, _mpuRx, false);
    dma_channel_set_trans_count(_mpuRxChan, MPU_RAW_LEN, false);
    dma_channel_set_read_addr(_mpuTxChan, _mpuCmd, false);
    dma_channel_set_write_addr(_mpuTxChan, bus.dataCommandRegister(), false);
    dma_channel_set_trans_count(_mpuTxChan, 1 + MPU_RAW_LEN, false);

    bus.setTarget(address);
    bus.setDmaEnabled(true, true);

    // Publish the command words and cleared status before handing RAM to DMA.
    __atomic_thread_fence(__ATOMIC_RELEASE);
    dma_channel_start(_mpuRxChan);
    dma_channel_start(_mpuTxChan);
    _mpuStartUs = nowUs;
    _mpuActive = true;
}

bool SensorDmaBus::hasMpuError() const {
    if (!_mpuActive) return false;
    constexpr uint32_t errors = I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS |
        I2C_IC_RAW_INTR_STAT_RX_OVER_BITS | I2C_IC_RAW_INTR_STAT_RX_UNDER_BITS |
        I2C_IC_RAW_INTR_STAT_TX_OVER_BITS;
    return (_owner->native()->hw->raw_intr_stat & errors) ||
           (dma_channel_hw_addr(_mpuRxChan)->ctrl_trig & DMA_CH0_CTRL_TRIG_AHB_ERROR_BITS) ||
           (dma_channel_hw_addr(_mpuTxChan)->ctrl_trig & DMA_CH0_CTRL_TRIG_AHB_ERROR_BITS);
}

bool SensorDmaBus::isMpuReady() const {
    if (!_mpuActive || dma_channel_is_busy(_mpuRxChan) || dma_channel_is_busy(_mpuTxChan))
        return false;
    // An idle DMA channel does not imply a complete I2C transaction. Wait
    // for both counters, a new STOP and an idle controller before handing
    // the bus to an auxiliary driver. An incomplete transfer will time out.
    const auto* hw = _owner->native()->hw;
    return dma_channel_hw_addr(_mpuRxChan)->transfer_count == 0 &&
           dma_channel_hw_addr(_mpuTxChan)->transfer_count == 0 &&
           (hw->raw_intr_stat & I2C_IC_RAW_INTR_STAT_STOP_DET_BITS) &&
           !(hw->status & I2C_IC_STATUS_MST_ACTIVITY_BITS) && !hw->rxflr && !hw->txflr &&
           !hasMpuError();
}

bool SensorDmaBus::mpuTimedOut(uint32_t nowUs, uint32_t timeoutUs) const {
    return _mpuActive && hasMpuChannels() && (uint32_t)(nowUs - _mpuStartUs) > timeoutUs;
}

void SensorDmaBus::finishMpu() {
    if (_owner) {
        _owner->setDmaEnabled(false, false);
        (void)_owner->native()->hw->clr_intr;
        _owner = nullptr;
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    _mpuActive = false;
}

void SensorDmaBus::abortMpu() {
    if (_owner) _owner->setDmaEnabled(false, false);
    if (_mpuTxChan >= 0) dma_channel_abort(_mpuTxChan);
    if (_mpuRxChan >= 0) dma_channel_abort(_mpuRxChan);
    finishMpu();
}

namespace {
void releaseChannel(int channel) {
    if (channel < 0) return;
    dma_channel_cleanup(channel);  // disable IRQ sources, chaining and channel
    // READ/WRITE_ERROR latch until acknowledged. The non-triggering alias
    // keeps the channel disabled and chained to itself while clearing W1C bits.
    dma_channel_hw_addr(channel)->al1_ctrl =
        (uint32_t(channel) << DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB) |
        DMA_CH0_CTRL_TRIG_READ_ERROR_BITS | DMA_CH0_CTRL_TRIG_WRITE_ERROR_BITS;
    dma_channel_unclaim(channel);
}
}

void SensorDmaBus::releaseMpu() {
    if (_mpuActive) abortMpu();
    releaseChannel(_mpuRxChan);
    releaseChannel(_mpuTxChan);
    _mpuRxChan = _mpuTxChan = -1;
}
