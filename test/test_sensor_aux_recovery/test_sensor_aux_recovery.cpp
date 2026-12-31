#include <unity.h>
#include <cstring>

#include "../../src/drivers/sensors/baro/Bmp085Backend.cpp"
#include "../../src/drivers/sensors/baro/BaroDriver.cpp"
#include "../../src/drivers/sensors/mag/Hmc5883lBackend.cpp"
#include "../../src/drivers/sensors/mag/MagDriver.cpp"
#include "../../src/drivers/sensors/SensorAuxBus.cpp"

// Register-level replay. A successful transaction alone must never make a
// device healthy. Require the right chip ID, configuration and fresh data.
struct AuxBusFake : IHALI2C {
    bool magOnline = true, baroOnline = true, magIdOk = true, magDataOk = true;
    bool qmcOnline = false, qmcReadback = true, hmcReadback = true;
    uint8_t magStatus = 1, qmcStatus = 1, qmcId = 0xFF, baroId = 0x55;
    uint8_t hmc[3] = {}, qmcMode = 0;
    unsigned qmcWrites = 0;
    unsigned transfers = 0, magWrites = 0, trimReads = 0;
    void init(uint8_t, uint8_t, uint32_t) override {}
    bool writeRaw(uint8_t, const uint8_t*, size_t, bool) override { return false; }
    bool readRaw(uint8_t, uint8_t*, size_t, bool) override { return false; }

    bool writeRegister(uint8_t addr, uint8_t reg, uint8_t value) override {
        ++transfers;
        if (addr == 0x1E && magOnline) {
            const uint8_t config[] = {0x70, 0x20, 0};
            if (reg >= sizeof(config) || value != config[reg]) return false;
            hmc[reg] = value;
            ++magWrites;
            return true;
        }
        if (addr == 0x0D && qmcOnline) {
            if (reg == 0x0B && value == 1) qmcMode = 0;
            else if (reg == 9 && value == 5) qmcMode = value;
            else return false;
            ++qmcWrites;
            return true;
        }
        return addr == 0x77 && baroOnline && reg == 0xF4 &&
               (value == 0x2E || value == 0xF4);
    }

    bool readRegisters(uint8_t addr, uint8_t reg, uint8_t* data, size_t n) override {
        ++transfers;
        if (addr == 0x1E && magOnline) {
            if (reg == 0x0A && n == 3) std::memcpy(data, magIdOk ? "H43" : "BAD", n);
            else if (reg == 0 && n == 3 && hmcReadback) std::memcpy(data, hmc, n);
            else if (reg == 9 && n == 1) *data = magStatus;
            else if (reg == 3 && n == 6) {
                const uint8_t mag[] = {1, 0x90, 1, 4, 0, 0};
                if (magDataOk) std::memcpy(data, mag, n);
                else std::memset(data, 0, n);
            } else return false;
            return true;
        }
        if (addr == 0x0D && qmcOnline) {
            if (reg == 0x0D && n == 1) *data = qmcId;
            else if (reg == 9 && n == 1) *data = qmcReadback ? qmcMode : 0xFF;
            else if (reg == 6 && n == 1) *data = qmcStatus;
            else if (reg == 0 && n == 6) {
                const uint8_t bytes[] = {0xc0, 0x12, 0xa0, 0xf6, 0xb0, 4};
                std::memcpy(data, bytes, n);
            } else return false;
            return true;
        }
        if (addr != 0x77 || !baroOnline) return false;
        if (reg == 0xD0 && n == 1) data[0] = baroId;
        else if (reg == 0xAA && n == 22) {
            const uint8_t trim[] = {1,0x98,0xFF,0xB8,0xC7,0xD1,0x7F,0xE5,
                0x7F,0xF5,0x5A,0x71,0x18,0x2E,0,4,0x80,0,0xDD,0xF9,0x0B,0x34};
            std::memcpy(data, trim, n);
            ++trimReads;
        } else if (reg == 0xF6 && n == 2) {
            data[0] = 0x6C; data[1] = 0xFA;
        } else if (reg == 0xF6 && n == 3) {
            data[0] = 0x86; data[1] = 0x1A; data[2] = 0x60;
        } else return false;
        return true;
    }
};

struct AuxRig {
    AuxBusFake bus;
    SensorAuxBus aux;
    MagDriver mag;
    BaroDriver baro;
    SensorBuffer sample = {};
    SensorFaultCode fault = SensorFaultCode::None;
    uint32_t now = 0;
    void start(bool enableBaro = true, bool enableMag = true, uint8_t type = 0) {
        bool detectedMag = false, detectedBaro = false;
        setMockMillis(now);
        setMockMicros(now * 1000U);
        aux.configure(bus, baro, detectedMag, detectedBaro, fault, enableBaro, enableMag, type);
        TEST_ASSERT_FALSE(aux.hasMag());
        TEST_ASSERT_FALSE(aux.hasBaro());
    }
    void run(unsigned ms) {
        for (unsigned t = 0; t < ms; t += 5) {
            now += 5;
            setMockMillis(now);
            setMockMicros(now * 1000U);
            const unsigned before = bus.transfers;
            const bool wasMag = aux.hasMag(), wasBaro = aux.hasBaro();
            aux.update(bus, mag, baro, sample, fault);
            TEST_ASSERT_TRUE(bus.transfers - before <= 1);
            if (!wasMag && aux.hasMag()) TEST_ASSERT_TRUE(sample.mx > 0.0f);
            if (!wasBaro && aux.hasBaro()) TEST_ASSERT_TRUE(sample.baroValid);
            if (!aux.hasMag()) TEST_ASSERT_FLOAT_WITHIN(0.001f, 0, sample.mx);
            if (!aux.hasBaro()) {
                TEST_ASSERT_FALSE(sample.baroValid);
                TEST_ASSERT_FLOAT_WITHIN(0.001f, 0, sample.pressureHpa);
            }
        }
    }
};

void test_joint_outage_requires_reconfiguration_and_real_samples() {
    AuxRig r;
    r.start();
    r.run(200);
    TEST_ASSERT_TRUE(r.aux.hasMag() && r.aux.hasBaro());
    r.bus.magOnline = r.bus.baroOnline = false;
    r.run(2000);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    TEST_ASSERT_FALSE(r.aux.hasBaro());
    TEST_ASSERT_TRUE(r.fault != SensorFaultCode::None);
    r.bus.magOnline = r.bus.baroOnline = true;
    r.run(700);
    TEST_ASSERT_TRUE(r.aux.hasMag() && r.aux.hasBaro());
    TEST_ASSERT_EQUAL_UINT(6, r.bus.magWrites);
    TEST_ASSERT_EQUAL_UINT(2, r.bus.trimReads);
    TEST_ASSERT_TRUE(r.fault == SensorFaultCode::None);
}

void test_wrong_id_and_zero_vector_do_not_hide_outage_after_clock_wrap() {
    AuxRig r;
    r.now = UINT32_MAX - 100U;
    r.bus.magIdOk = false;
    r.start();
    r.run(1100);
    TEST_ASSERT_EQUAL_UINT(0, r.bus.magWrites);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    TEST_ASSERT_TRUE(r.aux.hasBaro());
    r.bus.magIdOk = true;
    r.bus.magDataOk = false;
    r.run(1000);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    TEST_ASSERT_TRUE(r.aux.hasBaro());
    r.bus.magDataOk = true;
    r.bus.baroOnline = false;
    r.run(700);
    TEST_ASSERT_TRUE(r.aux.hasMag());
    TEST_ASSERT_FALSE(r.aux.hasBaro());
    r.bus.baroOnline = true;
    r.run(700);
    TEST_ASSERT_TRUE(r.aux.hasMag() && r.aux.hasBaro());
}

void test_disabled_devices_generate_no_probes_and_reenable_requires_samples() {
    AuxRig r;
    r.start(false, false);
    r.run(2000);
    TEST_ASSERT_EQUAL_UINT(0, r.bus.transfers);
    r.aux.setEnabled(true, true, 1, r.fault);
    r.run(200);
    TEST_ASSERT_TRUE(r.aux.hasMag() && r.aux.hasBaro());
    const unsigned calls = r.bus.transfers;
    r.aux.setEnabled(false, false, 1, r.fault);
    r.run(2500);
    TEST_ASSERT_FALSE(r.aux.hasMag() || r.aux.hasBaro());
    TEST_ASSERT_EQUAL_UINT(calls, r.bus.transfers);
    r.aux.setEnabled(true, true, 1, r.fault);
    r.run(5);
    TEST_ASSERT_FALSE(r.aux.hasMag() || r.aux.hasBaro());
    r.run(200);
    TEST_ASSERT_TRUE(r.aux.hasMag() && r.aux.hasBaro());
}

void test_hmc_requires_readback_and_fresh_status_baro_requires_id() {
    AuxRig r;
    r.bus.hmcReadback = false;
    r.bus.baroId = 0;
    r.start();
    r.run(1000);
    TEST_ASSERT_FALSE(r.aux.hasMag() || r.aux.hasBaro());
    TEST_ASSERT_EQUAL_UINT(0, r.bus.trimReads);
    r.bus.hmcReadback = true;
    r.bus.baroId = 0x55;
    r.run(700);
    TEST_ASSERT_TRUE(r.aux.hasMag() && r.aux.hasBaro());
    r.bus.magStatus = 0;
    r.run(450);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    TEST_ASSERT_TRUE(r.aux.hasBaro());
    r.bus.magStatus = 3;
    r.run(1000);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    r.bus.magStatus = 1;
    r.run(750);
    TEST_ASSERT_TRUE(r.aux.hasMag());
}

void test_qmc_auto_select_rejects_stuck_high_and_overflow() {
    AuxRig r;
    r.bus.magOnline = false;
    r.bus.qmcOnline = true;
    r.bus.qmcReadback = false;
    r.start();
    r.run(1000);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    TEST_ASSERT_TRUE(r.aux.hasBaro());
    r.bus.qmcReadback = true;
    r.bus.qmcStatus = 3; // data ready + overflow
    r.run(1500);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    r.bus.qmcStatus = 1;
    r.run(1000);
    TEST_ASSERT_TRUE(r.aux.hasMag());
    r.bus.qmcStatus = 0;
    r.run(500);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    r.bus.qmcStatus = 1;
    r.run(1000);
    TEST_ASSERT_TRUE(r.aux.hasMag());
    r.aux.setEnabled(false, true, 1, r.fault);
    r.run(1000);
    TEST_ASSERT_FALSE(r.aux.hasMag()); // forced HMC cannot use QMC
}

void test_forced_qmc_refuses_hmc_or_wrong_chip_id() {
    AuxRig r;
    r.bus.qmcOnline = true;
    r.bus.qmcId = 0x01;
    r.start(false, true, 2);
    r.run(1000);
    TEST_ASSERT_FALSE(r.aux.hasMag());
    TEST_ASSERT_EQUAL_UINT(0, r.bus.magWrites + r.bus.qmcWrites);
    r.bus.qmcId = 0xFF;
    r.run(1000);
    TEST_ASSERT_TRUE(r.aux.hasMag());
    TEST_ASSERT_EQUAL_UINT(0, r.bus.magWrites);
    TEST_ASSERT_EQUAL_UINT(2, r.bus.qmcWrites);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_joint_outage_requires_reconfiguration_and_real_samples);
    RUN_TEST(test_wrong_id_and_zero_vector_do_not_hide_outage_after_clock_wrap);
    RUN_TEST(test_disabled_devices_generate_no_probes_and_reenable_requires_samples);
    RUN_TEST(test_hmc_requires_readback_and_fresh_status_baro_requires_id);
    RUN_TEST(test_qmc_auto_select_rejects_stuck_high_and_overflow);
    RUN_TEST(test_forced_qmc_refuses_hmc_or_wrong_chip_id);
    return UNITY_END();
}
