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
    unsigned transfers = 0, magWrites = 0, trimReads = 0;
    void init(uint8_t, uint8_t, uint32_t) override {}
    bool writeRaw(uint8_t, const uint8_t*, size_t, bool) override { return false; }
    bool readRaw(uint8_t, uint8_t*, size_t, bool) override { return false; }

    bool writeRegister(uint8_t addr, uint8_t reg, uint8_t value) override {
        ++transfers;
        if (addr == 0x1E && magOnline) {
            const uint8_t config[] = {0x70, 0x20, 0};
            if (reg >= sizeof(config) || value != config[reg]) return false;
            ++magWrites;
            return true;
        }
        return addr == 0x77 && baroOnline && reg == 0xF4 &&
               (value == 0x2E || value == 0xF4);
    }

    bool readRegisters(uint8_t addr, uint8_t reg, uint8_t* data, size_t n) override {
        ++transfers;
        if (addr == 0x1E && magOnline) {
            if (reg == 0x0A && n == 3) std::memcpy(data, magIdOk ? "H43" : "BAD", n);
            else if (reg == 3 && n == 6) {
                const uint8_t mag[] = {1, 0x90, 1, 4, 0, 0};
                if (magDataOk) std::memcpy(data, mag, n);
                else std::memset(data, 0, n);
            } else return false;
            return true;
        }
        if (addr != 0x77 || !baroOnline) return false;
        if (reg == 0xD0 && n == 1) data[0] = 0x55;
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
    void start() {
        bool detectedMag = false, detectedBaro = false;
        setMockMillis(now);
        setMockMicros(now * 1000U);
        aux.configure(bus, baro, detectedMag, detectedBaro, fault);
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

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_joint_outage_requires_reconfiguration_and_real_samples);
    RUN_TEST(test_wrong_id_and_zero_vector_do_not_hide_outage_after_clock_wrap);
    return UNITY_END();
}
