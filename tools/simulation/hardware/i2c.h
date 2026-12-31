#pragma once

#include <Arduino.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Register-level polling and DMA I2C substitute for the GY-87 on the virtual board.
// The harness owns time. No bus operation advances the simulated clock.
using uint = unsigned int;
constexpr uint16_t I2C_IC_DATA_CMD_CMD_BITS = 1u << 8;
constexpr uint16_t I2C_IC_DATA_CMD_STOP_BITS = 1u << 9;
constexpr uint16_t I2C_IC_DATA_CMD_RESTART_BITS = 1u << 10;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS = 0x40;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_RX_OVER_BITS = 0x02;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_RX_UNDER_BITS = 0x01;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_TX_OVER_BITS = 0x08;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_STOP_DET_BITS = 0x200;
constexpr uint32_t I2C_IC_STATUS_MST_ACTIVITY_BITS = 0x20;
struct i2c_hw_t {
    uint32_t raw_intr_stat=0, status=0, rxflr=0, txflr=0, clr_intr=0;
    uint32_t data_cmd = 0, enable = 0, tar = 0, dma_cr = 0;
};
struct i2c_inst_t { i2c_hw_t* hw; bool restart_on_next = false; };
inline i2c_hw_t simI2cHw{};
inline i2c_inst_t simI2cInstance{&simI2cHw};
inline constexpr i2c_inst_t* i2c0 = &simI2cInstance;
inline constexpr uint i2c_get_dreq(i2c_inst_t*, bool tx) { return tx ? 32u : 33u; }

namespace simI2c {
inline void (*onTransfer)(size_t n, uint32_t timeoutUs, bool failed) = nullptr;
inline int finish(size_t n, uint32_t timeoutUs, int result) {
    if (onTransfer) onTransfer(n, timeoutUs, result < 0);
    return result;
}

struct Device {
    bool online = true;
    uint64_t reads = 0, writes = 0, failures = 0, samples = 0;
    uint32_t lastSampleUs = 0;
    uint8_t reg = 0, regs[256] = {};

    int fail() {
        ++failures;
        return -1;
    }
    void sampled(uint32_t stamp) {
        ++samples;
        lastSampleUs = stamp;
    }
    void word(uint8_t address, int value) {
        const uint16_t raw = static_cast<uint16_t>(value);
        regs[address] = static_cast<uint8_t>(raw >> 8);
        regs[address + 1] = static_cast<uint8_t>(raw);
    }
};

inline Device newMpu() {
    Device d;
    d.regs[0x75] = 0x68;
    d.regs[0x6B] = 0x40; // Sleeping until PWR_MGMT_1 is configured.
    return d;
}
inline Device newMag() {
    Device d;
    d.regs[0x0A] = 'H';
    d.regs[0x0B] = '4';
    d.regs[0x0C] = '3';
    d.regs[0x02] = 0x03; // Idle until continuous mode is selected.
    return d;
}
inline Device newBaro() {
    Device d;
    d.regs[0xD0] = 0x55;
    // The same factory calibration vector as test_sensor_drivers.
    const int trim[] = {408,-72,-14383,32741,32757,23153,6190,4,-32768,-8711,2868};
    for (unsigned i = 0; i < 11; ++i) d.word(0xAA + 2*i, trim[i]);
    return d;
}

inline Device mpu = newMpu(), mag = newMag(), baro = newBaro();
inline uint32_t baud = 0, conversionStartUs = 0;
inline float rollDeg = 0.0f, rollRateDps = 0.0f;
inline uint64_t temperatureReads = 0;
inline void reset() {
    mpu = newMpu();
    mag = newMag();
    baro = newBaro();
    simI2cHw = {};
    baud = conversionStartUs = 0;
    rollDeg = rollRateDps = 0.0f;
    temperatureReads = 0;
}
inline Device* select(uint8_t addr) {
    switch (addr) {
        case 0x68: return &mpu;
        case 0x1E: return &mag;
        case 0x77: return &baro;
        default: return nullptr;
    }
}

inline bool sampleMpu(uint32_t stamp) {
    if ((mpu.regs[0x6B] & 0x40) || (mpu.regs[0x1B] & 0x18) != 0x08 ||
        (mpu.regs[0x1C] & 0x18) != 0x10) return false;
    const float roll = rollDeg * DEG_TO_RAD;
    mpu.word(0x3B, 0);
    mpu.word(0x3D, std::lround(4096.0f * std::sin(roll)));
    mpu.word(0x3F, std::lround(4096.0f * std::cos(roll)));
    mpu.word(0x41, 0); // 36.53 C
    const float counts = constrain(rollRateDps * 65.5f, -32768.0f, 32767.0f);
    mpu.word(0x43, std::lround(counts));
    mpu.word(0x45, 0);
    mpu.word(0x47, 0);
    mpu.sampled(stamp);
    return true;
}
inline bool sampleMag(uint32_t stamp) {
    if ((mag.regs[2] & 3) != 0 || (mag.regs[1] & 0xE0) != 0x20) return false;
    // HMC5883L register order is X, Z, Y. World field is (400,0,260) counts.
    const float roll = rollDeg * DEG_TO_RAD;
    mag.word(0x03, 400);
    mag.word(0x05, std::lround(260.0f * std::cos(roll)));
    mag.word(0x07, std::lround(260.0f * std::sin(roll)));
    mag.sampled(stamp);
    return true;
}
inline bool readConversion(uint32_t stamp, size_t length) {
    const uint8_t command = baro.regs[0xF4];
    const uint32_t elapsed = stamp - conversionStartUs;
    if (command == 0x2E && length == 2 && elapsed >= 4500) {
        baro.word(0xF6, 27898);
        ++temperatureReads;
        return true;
    }
    const uint32_t delayUs[] = {4500,7500,13500,25500};
    const unsigned oss = command >> 6;
    if ((command & 0x3F) != 0x34 || length != 3 || elapsed < delayUs[oss]) return false;
    // OSS=3 gives UP=274643; the production compensator produces 101325 Pa.
    const uint32_t up[] = {34331,68662,137322,274643};
    const uint32_t raw = up[oss] << (8 - oss);
    baro.regs[0xF6] = static_cast<uint8_t>(raw >> 16);
    baro.regs[0xF7] = static_cast<uint8_t>(raw >> 8);
    baro.regs[0xF8] = static_cast<uint8_t>(raw);
    baro.sampled(stamp);
    return true;
}
} // namespace simI2c

inline uint i2c_init(i2c_inst_t* bus, uint frequency) {
    if (bus != i2c0) return 0;
    *bus->hw = {};
    bus->restart_on_next = false;
    bus->hw->enable = 1;
    bus->hw->dma_cr = 3; // Pico SDK initializes both DREQs.
    simI2c::baud = frequency;
    return frequency;
}
inline int i2c_write_timeout_us(i2c_inst_t* bus, uint8_t address, const uint8_t* data,
                                size_t length, bool, uint timeoutUs) {
    assert(!bus->hw->dma_cr); // The polling driver must own the peripheral.
    auto done = [&](int rc) { return simI2c::finish(length, timeoutUs, rc); };
    auto* d = simI2c::select(address);
    if (!d) return done(-1);
    ++d->writes;
    if (!d->online || bus != i2c0 || !bus->hw->enable || !data || !length ||
        length > 257u - data[0]) return done(d->fail());
    d->reg = data[0];
    for (size_t n = 1; n < length; ++n) {
        if (address == 0x77 && d->reg == 0xF4) simI2c::conversionStartUs = micros();
        d->regs[d->reg++] = data[n];
    }
    return done(static_cast<int>(length));
}
inline int i2c_read_timeout_us(i2c_inst_t* bus, uint8_t address, uint8_t* data,
                               size_t length, bool, uint timeoutUs) {
    assert(!bus->hw->dma_cr); // The polling driver must own the peripheral.
    auto done = [&](int rc) { return simI2c::finish(length, timeoutUs, rc); };
    auto* d = simI2c::select(address);
    if (!d) return done(-1);
    ++d->reads;
    if (!d->online || bus != i2c0 || !bus->hw->enable || !data || !length ||
        length > 256u - d->reg) return done(d->fail());
    const uint32_t stamp = micros();
    if (address == 0x68 && d->reg == 0x3A && length == 15) {
        const bool converting = !(d->regs[0x6B] & 0x40) && (d->regs[0x38] & 1);
        const bool fresh = uint32_t(stamp - d->lastSampleUs) >= 1000u;
        d->regs[0x3A] = 0;
        if (converting && fresh) {
            if (!simI2c::sampleMpu(stamp)) return done(d->fail());
            d->regs[0x3A] = 1;
        }
    }
    if (address == 0x1E && d->reg == 0x09 && length == 1) {
        // HMC CRA=0x70 selects 15 Hz. No new conversion while in idle mode.
        d->regs[0x09] = d->regs[0] == 0x70 && !(d->regs[2] & 3) &&
                         uint32_t(stamp - d->lastSampleUs) >= 66667u ? 1 : 0;
    }
    if (address == 0x1E && d->reg == 0x03 && length == 6 && !simI2c::sampleMag(stamp)) return done(d->fail());
    if (address == 0x77 && d->reg == 0xF6 && !simI2c::readConversion(stamp, length)) return done(d->fail());
    std::memcpy(data, d->regs + d->reg, length);
    d->reg = static_cast<uint8_t>(d->reg + length);
    return done(static_cast<int>(length));
}
