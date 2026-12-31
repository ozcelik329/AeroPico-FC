#pragma once
#include "i2c.h"

// Two DREQ channels for the MPU burst. The I2C register model produces
// the same measurements as for polling. DMA does not block the task.
// No IRQ, bus arbitration or sub-byte electrical behavior is modeled.
struct dma_channel_config {
    unsigned dreq = 0, width = 0;
    bool readInc = false, writeInc = false;
};
enum dma_channel_transfer_size { DMA_SIZE_8, DMA_SIZE_16 };
constexpr unsigned DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB = 13;
constexpr uint32_t DMA_CH0_CTRL_TRIG_READ_ERROR_BITS = 1u << 30;
constexpr uint32_t DMA_CH0_CTRL_TRIG_WRITE_ERROR_BITS = 1u << 29;
constexpr uint32_t DMA_CH0_CTRL_TRIG_AHB_ERROR_BITS = 1u << 31;
struct dma_channel_hw_t {
    uint32_t transfer_count = 0, ctrl_trig = 0, al1_ctrl = 0;
};
namespace simDma {
struct Channel {
    dma_channel_config cfg;
    dma_channel_hw_t regs;
    const volatile void* src = nullptr;
    volatile void* dst = nullptr;
    bool claimed = false, busy = false;
};
inline Channel chan[2];
inline uint64_t bursts = 0, aborts = 0;
inline uint32_t start = 0, elapsed = 0;

inline void begin() {
    auto& rx = chan[0];
    auto& tx = chan[1];
    auto& hw = simI2cHw;
    assert(rx.busy && tx.busy && hw.enable && hw.dma_cr == 3);
    assert(rx.src == &hw.data_cmd && tx.dst == &hw.data_cmd);
    assert(rx.cfg.dreq == i2c_get_dreq(i2c0,false) && rx.cfg.width == DMA_SIZE_8);
    assert(tx.cfg.dreq == i2c_get_dreq(i2c0,true) && tx.cfg.width == DMA_SIZE_16);
    assert(!rx.cfg.readInc && rx.cfg.writeInc && tx.cfg.readInc && !tx.cfg.writeInc);
    const auto* cmd = static_cast<const volatile uint16_t*>(tx.src);
    assert(rx.regs.transfer_count == 15 && tx.regs.transfer_count == 16 && cmd[0] == 0x3A);
    for (unsigned n=1; n<=15; ++n)
        assert(cmd[n] == (256 | (n==1 ? 1024 : 0) | (n==15 ? 512 : 0)));

    start = micros();
    hw.raw_intr_stat = 0;
    hw.status = I2C_IC_STATUS_MST_ACTIVITY_BITS;
    elapsed = (18 * 9 + 4) * 1000000u / simI2c::baud;
    // Read the register image at launch. A failed target cannot generate a
    // completed transfer. Both channels stay busy until the wire time expires.
    auto* device = simI2c::select(hw.tar);
    if (!device || device != &simI2c::mpu || !device->online) {
        if (device) device->fail();
        hw.raw_intr_stat = I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS;
        return;
    }
    ++device->writes;
    ++device->reads;
    device->regs[0x3A] = 0;
    if (!(device->regs[0x6B] & 0x40) && (device->regs[0x38] & 1) &&
        uint32_t(start-device->lastSampleUs)>=1000u && simI2c::sampleMpu(start))
        device->regs[0x3A] = 1;
    std::memcpy(const_cast<void*>(rx.dst),device->regs+cmd[0],rx.regs.transfer_count);
}
}
inline int dma_claim_unused_channel(bool) {
    for (int i=0; i<2; ++i) {
        if (!simDma::chan[i].claimed) {
            simDma::chan[i].claimed = true;
            return i;
        }
    }
    return -1;
}
inline void dma_channel_cleanup(unsigned ch) {
    assert(simDma::chan[ch].claimed && !simDma::chan[ch].busy);
}
inline void dma_channel_unclaim(unsigned ch) {
    assert(!simDma::chan[ch].busy);
    simDma::chan[ch] = {};
}
inline dma_channel_config dma_channel_get_default_config(unsigned) { return {}; }
inline void channel_config_set_transfer_data_size(dma_channel_config* c, dma_channel_transfer_size width) { c->width=width; }
inline void channel_config_set_read_increment(dma_channel_config* c, bool on) { c->readInc=on; }
inline void channel_config_set_write_increment(dma_channel_config* c, bool on) { c->writeInc=on; }
inline void channel_config_set_dreq(dma_channel_config* c, unsigned req) { c->dreq=req; }
inline void dma_channel_configure(unsigned ch, const dma_channel_config* c, volatile void* dst,
                                  const volatile void* src, uint32_t count, bool start) {
    assert(!start && simDma::chan[ch].claimed);
    simDma::chan[ch] = {*c, {count,0}, src,dst,true,false};
}
inline void dma_channel_set_write_addr(unsigned ch, volatile void* p, bool) {simDma::chan[ch].dst=p;}
inline void dma_channel_set_read_addr(unsigned ch, const volatile void* p, bool) {simDma::chan[ch].src=p;}
inline void dma_channel_set_trans_count(unsigned ch, uint32_t n, bool) {simDma::chan[ch].regs.transfer_count=n;}
inline void dma_channel_start(unsigned ch) {
    assert(!simDma::chan[ch].busy);
    simDma::chan[ch].busy = true;
    if (ch==1) simDma::begin();
}
inline dma_channel_hw_t* dma_channel_hw_addr(unsigned ch) { return &simDma::chan[ch].regs; }
inline bool dma_channel_is_busy(unsigned ch) {
    using namespace simDma;
    if (chan[0].busy && chan[1].busy && uint32_t(micros()-start)>=elapsed &&
        !(simI2cHw.raw_intr_stat & I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS)) {
        ++bursts;
        for (auto& s:chan) {
            s.busy = false;
            s.regs.transfer_count = 0;
        }
        simI2cHw.raw_intr_stat = I2C_IC_RAW_INTR_STAT_STOP_DET_BITS;
        simI2cHw.status = 0;
    }
    return chan[ch].busy;
}
inline void dma_channel_abort(unsigned ch) {
    if (ch==1) ++simDma::aborts;
    simDma::chan[ch].busy = false;
}
