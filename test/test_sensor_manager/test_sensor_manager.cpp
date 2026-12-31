#include <unity.h>
#include <cstring>
#include <string>
#include <vector>
#include <Arduino.h>

// Inject register and DMA transactions, never health, calibration or status.
#define AEROPICO_SENSOR_DMA_ENABLED 1
#include "drivers/Sensors.h"
#include "core/safety/ModuleSetupRuntime.cpp"
#include "drivers/sensors/gyro/Mpu6050Backend.cpp"
#include "drivers/sensors/gyro/GyroAccelDriver.cpp"
#include "drivers/sensors/baro/Bmp085Backend.cpp"
#include "drivers/sensors/baro/BaroDriver.cpp"
#include "drivers/sensors/mag/Hmc5883lBackend.cpp"
#include "drivers/sensors/mag/MagDriver.cpp"
#include "drivers/sensors/SensorCalibration.cpp"
#include "drivers/sensors/SensorHealthMonitor.cpp"
#include "drivers/sensors/SensorAuxBus.cpp"
#include "drivers/SensorScan.cpp"
#include "drivers/ImuCalibration.cpp"
#include "app/SensorDiagnostics.cpp"

namespace {
struct RegisterRig {
    bool present = true, ready = true, acceptSettings = true;
    uint8_t reg = 0, mpu[256] = {};
    unsigned transfers = 0, aux = 0, claims = 0, released = 0, aborts = 0;
    bool dma = false, dmaEnabled = false, busy = false;
    uint8_t* burst = nullptr;
    i2c_hw_t hw = {};
    i2c_inst_t instance{&hw};
    void reset() {
        *this = RegisterRig{};
        instance.hw = &hw;
        mpu[0x75] = 0x68;
        mpu[0x6B] = 0x40;
        mpu[0x3F] = 0x10; // 1 g when FS_SEL=2.
    }
    bool ack(uint8_t addr) {
        ++transfers;
        if (addr == 0x1E || addr == 0x0D || addr == 0x2C || addr == 0x77) ++aux;
        return present && addr == 0x68;
    }
} bus;
std::vector<std::string> lines;
}

RP2350I2C::RP2350I2C(i2c_inst_t* instance) : _instance(instance) {}
void RP2350I2C::init(uint8_t, uint8_t, uint32_t) {}
bool RP2350I2C::writeRaw(uint8_t addr, const uint8_t* data, size_t n, bool) {
    if (!bus.ack(addr) || !n) return false;
    bus.reg = data[0];
    if (n == 2 && bus.acceptSettings) bus.mpu[bus.reg] = data[1];
    return n <= 2;
}
bool RP2350I2C::readRaw(uint8_t addr, uint8_t* data, size_t n, bool) {
    if (!bus.ack(addr) || n > 256u - bus.reg) return false;
    bus.mpu[0x3A] = bus.ready && (bus.mpu[0x38] & 1) && !(bus.mpu[0x6B] & 0x40);
    std::memcpy(data, bus.mpu + bus.reg, n);
    return true;
}
bool RP2350I2C::probeAddress(uint8_t addr, uint) { return bus.ack(addr); }
bool RP2350I2C::writeRegister(uint8_t addr, uint8_t reg, uint8_t value) {
    return IHALI2C::writeRegister(addr, reg, value);
}
bool RP2350I2C::readRegisters(uint8_t addr, uint8_t reg, uint8_t* data, size_t n) {
    return IHALI2C::readRegisters(addr, reg, data, n);
}
void RP2350I2C::setDmaEnabled(bool tx, bool rx) { bus.dmaEnabled = tx || rx; }

MavlinkHandler mavlink;
void MavlinkHandler::sendStatusText(const char* text, uint8_t) { lines.emplace_back(text); }
void Logger::log(const char*) {}

struct dma_channel_config {};
enum dma_channel_transfer_size { DMA_SIZE_8, DMA_SIZE_16 };
int dma_claim_unused_channel(bool) { return bus.dma ? int(bus.claims++) : -1; }
void dma_channel_unclaim(unsigned) { ++bus.released; }
dma_channel_config dma_channel_get_default_config(unsigned) { return {}; }
void channel_config_set_transfer_data_size(dma_channel_config*, dma_channel_transfer_size) {}
void channel_config_set_read_increment(dma_channel_config*, bool) {}
void channel_config_set_write_increment(dma_channel_config*, bool) {}
void channel_config_set_dreq(dma_channel_config*, unsigned) {}
void dma_channel_configure(unsigned, const dma_channel_config*, volatile void*,
                           const volatile void*, uint32_t, bool) {}
void dma_channel_set_write_addr(unsigned ch, volatile void* dst, bool) {
    if (ch == 0) bus.burst = static_cast<uint8_t*>(const_cast<void*>(dst));
}
void dma_channel_set_read_addr(unsigned, const volatile void*, bool) {}
void dma_channel_set_trans_count(unsigned, uint32_t, bool) {}
void dma_channel_start(unsigned) {}
bool dma_channel_is_busy(unsigned) { return bus.busy; }
void dma_channel_abort(unsigned) { ++bus.aborts; }

#include "drivers/sensors/SensorDmaBus.cpp"
#include "drivers/Sensors.cpp"

struct Fixture {
    RP2350I2C hal{&bus.instance};
    SensorManager sensor;
    uint32_t us = UINT32_MAX - 100000u;
    Fixture() {
        bus.reset();
        lines.clear();
        setMockMicros(us);
        setMockMillis(0);
        sensor.configureAuxSensors(false, false, 0);
        sensor.setI2CBus(&hal);
    }
    void run(unsigned steps, unsigned period = 5000) {
        for (unsigned i = 0; i < steps; ++i) {
            us += period;
            setMockMicros(us);
            setMockMillis(millis() + period / 1000);
            sensor.update();
        }
    }
};

void test_imu_missing_at_boot_recovers_only_after_verified_settings_and_data() {
    Fixture f;
    bus.present = false;
    f.sensor.init();
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable());
    TEST_ASSERT_FALSE(f.sensor.imuConfigured());
    bus.present = true;
    bus.mpu[0x75] = 0x69;
    f.run(50);
    TEST_ASSERT_TRUE(f.sensor.getFaultCode() == SensorFaultCode::WhoamiMismatch);
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable());
    bus.mpu[0x75] = 0x68;
    bus.acceptSettings = false;
    f.run(50);
    TEST_ASSERT_FALSE(f.sensor.imuConfigured());
    bus.acceptSettings = true;
    bus.ready = false;
    f.run(50);
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable());
    bus.ready = true;
    f.run(50);
    TEST_ASSERT_TRUE(f.sensor.isImuAvailable());
    TEST_ASSERT_TRUE(f.sensor.getFaultCode() == SensorFaultCode::None);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, f.sensor.getLatest().az);
    TEST_ASSERT_FALSE(f.sensor.getImuCalibration().valid);
    TEST_ASSERT_EQUAL_UINT(0, bus.aux);
}

void test_stale_register_image_cannot_renew_availability_or_survive_power_cycle() {
    Fixture f;
    f.sensor.init();
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable()); // WHOAMI is not health.
    f.run(5);
    TEST_ASSERT_TRUE(f.sensor.isImuAvailable());
    const auto first = f.sensor.getLatest();
    bus.ready = false;
    f.run(5);
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable());
    TEST_ASSERT_FALSE(f.sensor.getLatest().valid);
    TEST_ASSERT_EQUAL_UINT32(first.timestamp, f.sensor.getLatest().timestamp);
    bus.present = false;
    f.run(60);
    TEST_ASSERT_FALSE(f.sensor.capabilities().imuAvailable);
    setMockMicros(first.timestamp); // emulate a whole wrap while disconnected
    TEST_ASSERT_FALSE(f.sensor.getLatest().valid);
    bus.reset();
    f.run(50);
    TEST_ASSERT_TRUE(f.sensor.isImuAvailable());
    TEST_ASSERT_EQUAL_UINT8(0x08, bus.mpu[0x1B]);
    TEST_ASSERT_EQUAL_UINT8(0x10, bus.mpu[0x1C]);
    TEST_ASSERT_EQUAL_UINT8(0x02, bus.mpu[0x37]);
}

void test_diagnostics_read_no_bus_and_never_turn_boot_ack_into_current_health() {
    Fixture f;
    f.sensor.init();
    f.run(5);
    unsigned calls = bus.transfers;
    SensorDiagnostics::sendScan(f.sensor);
    SensorDiagnostics::sendHealth(f.sensor);
    TEST_ASSERT_EQUAL_UINT(calls, bus.transfers);
    TEST_ASSERT_EQUAL_STRING("I2C_ACK 0x68", lines[0].c_str());
    TEST_ASSERT_EQUAL_STRING("SENSOR_CHECK IMU_OK BARO_OFF MAG_OFF", lines[4].c_str());
    TEST_ASSERT_EQUAL_STRING("SENSOR_HEALTH IMU=OK BARO=OFF MAG=OFF", lines[5].c_str());
    lines.clear();
    bus.present = false;
    f.run(50);
    calls = bus.transfers;
    SensorDiagnostics::sendScan(f.sensor);
    SensorDiagnostics::sendHealth(f.sensor);
    TEST_ASSERT_EQUAL_UINT(calls, bus.transfers);
    TEST_ASSERT_EQUAL_STRING("I2C_ACK 0x68", lines[0].c_str());
    TEST_ASSERT_EQUAL_STRING("SENSOR_HEALTH IMU=MISS BARO=OFF MAG=OFF", lines[5].c_str());
    TEST_ASSERT_EQUAL_UINT(0, bus.aux);
}

void test_dma_timeout_releases_channels_and_revalidates_before_polling() {
    Fixture f;
    bus.dma = bus.busy = true;
    f.sensor.init();
    f.run(1);
    TEST_ASSERT_TRUE(f.sensor.isDmaOk() && bus.dmaEnabled);
    f.run(3, 7000);
    TEST_ASSERT_FALSE(f.sensor.isDmaOk() || bus.dmaEnabled);
    TEST_ASSERT_EQUAL_UINT(6, bus.aborts);
    TEST_ASSERT_EQUAL_UINT(2, bus.released);
    TEST_ASSERT_FALSE(f.sensor.getLatest().valid);
    TEST_ASSERT_TRUE(f.sensor.getFaultCode() == SensorFaultCode::DmaTransferTimeout);
    f.run(20);
    TEST_ASSERT_TRUE(f.sensor.isImuAvailable());
    TEST_ASSERT_FALSE(f.sensor.isDmaOk());
    TEST_ASSERT_TRUE(f.sensor.getFaultCode() == SensorFaultCode::None);
}

void test_dma_invalid_or_late_frame_cannot_be_published_as_fresh() {
    Fixture f;
    bus.dma = true;
    f.sensor.init();
    f.run(1);
    TEST_ASSERT_NOT_NULL(bus.burst);
    bus.burst[0] = 1;
    bus.burst[5] = 0x10;
    f.run(1, 7000);
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable());
    bus.burst[0] = 1;
    bus.burst[5] = 0;
    f.run(1);
    TEST_ASSERT_FALSE(f.sensor.isImuAvailable());
    TEST_ASSERT_FALSE(f.sensor.isDmaOk() || bus.dmaEnabled);
    f.run(20);
    TEST_ASSERT_TRUE(f.sensor.isImuAvailable());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_imu_missing_at_boot_recovers_only_after_verified_settings_and_data);
    RUN_TEST(test_stale_register_image_cannot_renew_availability_or_survive_power_cycle);
    RUN_TEST(test_diagnostics_read_no_bus_and_never_turn_boot_ack_into_current_health);
    RUN_TEST(test_dma_timeout_releases_channels_and_revalidates_before_polling);
    RUN_TEST(test_dma_invalid_or_late_frame_cannot_be_published_as_fresh);
    return UNITY_END();
}
