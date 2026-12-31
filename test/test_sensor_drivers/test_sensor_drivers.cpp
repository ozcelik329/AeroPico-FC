#include <unity.h>
#include <math.h>

#include "drivers/sensors/baro/BaroDriver.h"
#include "drivers/sensors/gyro/GyroAccelDriver.h"
#include "drivers/sensors/gyro/Mpu6050Backend.h"
#include "drivers/sensors/mag/Hmc5883lBackend.h"
#include "drivers/sensors/mag/MagDriver.h"

#include "../../src/drivers/sensors/baro/Bmp085Backend.cpp"
#include "../../src/drivers/sensors/baro/BaroDriver.cpp"
#include "../../src/drivers/sensors/gyro/Mpu6050Backend.cpp"
#include "../../src/drivers/sensors/gyro/GyroAccelDriver.cpp"
#include "../../src/drivers/sensors/mag/Hmc5883lBackend.cpp"
#include "../../src/drivers/sensors/mag/MagDriver.cpp"

static void writeInt16(uint8_t* raw, int index, int16_t value) {
    raw[index] = (uint8_t)((value >> 8) & 0xFF);
    raw[index + 1] = (uint8_t)(value & 0xFF);
}

void test_gyro_accel_driver_parses_raw_sample() {
    GyroAccelDriver driver;
    uint8_t raw[GyroAccelDriver::RAW_LEN] = {};
    writeInt16(raw, 0, 4096);
    writeInt16(raw, 2, 0);
    writeInt16(raw, 4, 4096);
    writeInt16(raw, 6, 0);
    writeInt16(raw, 8, 65);
    writeInt16(raw, 10, 0);
    writeInt16(raw, 12, -65);

    ImuCalibration calibration = {};
    calibration.gyroTempCoeff = 0.007f;
    calibration.valid = true;
    SensorBuffer buffer = {};
    driver.parseRawSample(raw, calibration, buffer, 1234);

    TEST_ASSERT_TRUE(buffer.valid);
    TEST_ASSERT_EQUAL((int)SensorHealth::Ok, (int)buffer.health);
    TEST_ASSERT_EQUAL_UINT32(1234, buffer.timestamp);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 36.53f, buffer.tempC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.007f, buffer.gyroTempCoeff);
}

void test_accel_first_sample_after_boot_and_reset_has_full_gravity() {
    GyroAccelDriver driver;
    uint8_t raw[GyroAccelDriver::RAW_LEN] = {};
    SensorBuffer buffer = {};
    writeInt16(raw, 4, 4096);
    driver.parseRawSample(raw, {}, buffer, 5000);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, buffer.az);

    driver.resetFilters();
    writeInt16(raw, 4, -4096);
    driver.parseRawSample(raw, {}, buffer, 10000);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, buffer.az);
}

void test_gyro_accel_invalid_frames_do_not_reuse_good_sample() {
    GyroAccelDriver driver;
    uint8_t raw[GyroAccelDriver::RAW_LEN] = {};
    SensorBuffer buffer = {};
    writeInt16(raw, 4, 4096);
    driver.parseRawSample(raw, {}, buffer, 5000);
    TEST_ASSERT_TRUE(buffer.valid);

    writeInt16(raw, 4, 0);
    driver.parseRawSample(raw, {}, buffer, 10000);
    TEST_ASSERT_FALSE(buffer.valid);
    TEST_ASSERT_EQUAL((int)SensorHealth::Invalid, (int)buffer.health);
    TEST_ASSERT_EQUAL_UINT32(10000, buffer.timestamp);

    for (auto& byte : raw) byte = 0xff;
    driver.parseRawSample(raw, {}, buffer, 15000);
    TEST_ASSERT_FALSE(buffer.valid);
    TEST_ASSERT_EQUAL_UINT32(15000, buffer.timestamp);

    ImuCalibration bad = {};
    bad.valid = true;
    bad.gyroBiasX = NAN;
    writeInt16(raw, 4, 4096);
    driver.parseRawSample(raw, bad, buffer, 20000);
    TEST_ASSERT_FALSE(buffer.valid);
    driver.parseRawSample(raw, {}, buffer, 25000);
    TEST_ASSERT_TRUE(buffer.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, buffer.az);
}

void test_mpu6050_backend_parses_device_units() {
    Mpu6050Backend backend;
    uint8_t raw[Mpu6050Backend::RAW_LEN] = {};
    writeInt16(raw, 0, 4096);
    writeInt16(raw, 8, 131);

    ImuCalibration calibration = {};
    calibration.valid = true;
    calibration.gyroTempCoeff = 0.012f;
    Mpu6050Sample sample = {};
    TEST_ASSERT_TRUE(backend.parseRaw(raw, calibration, sample));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, sample.ax);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f, sample.gx);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.012f, sample.gyroTempCoeff);
}

void test_mag_driver_applies_hard_iron_calibration() {
    MagDriver driver;
    MagCalibration calibration;
    calibration.hardIronX = 10.0f;
    calibration.hardIronY = -5.0f;
    calibration.hardIronZ = 2.0f;
    calibration.valid = true;
    driver.setCalibration(calibration);

    SensorBuffer buffer = {};
    driver.applySample(100, -50, 25, buffer);

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 82.0f, buffer.mx);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -41.0f, buffer.my);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 21.0f, buffer.mz);
}

void test_mag_invalid_raw_data_cannot_reach_fusion_or_calibration() {
    MagDriver driver;
    driver.setCalibration({10.0f, -5.0f, 2.0f, true});
    driver.beginCalibration();
    SensorBuffer buffer = {};
    driver.applySample(100, -50, 25, buffer);
    // Each HMC5883L axis reports -4096 on overflow. Reject the entire
    // vector before subtracting offsets, including an all-zero read.
    const int16_t invalid[][3] = {
        {-4096, 100, 200}, {100, -4096, 200}, {100, 200, -4096},
        {2048, 30, 40}, {-2049, 30, 40}, {0, 0, 0}, {-1, -1, -1}
    };
    for (const auto& sample : invalid) {
        driver.applySample(sample[0], sample[1], sample[2], buffer);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, buffer.mx);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, buffer.my);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, buffer.mz);
    }
    TEST_ASSERT_FALSE(driver.finishCalibration().valid);
    TEST_ASSERT_TRUE(driver.getCalibration().valid);
}

void test_mag_driver_collects_hard_iron_calibration() {
    MagDriver driver;
    driver.beginCalibration();
    TEST_ASSERT_TRUE(driver.observeCalibrationSample(-10.0f, -4.0f, 1.0f));
    TEST_ASSERT_TRUE(driver.observeCalibrationSample(30.0f, 6.0f, 5.0f));

    MagCalibration calibration = driver.finishCalibration();

    TEST_ASSERT_TRUE(calibration.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 10.0f, calibration.hardIronX);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, calibration.hardIronY);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 3.0f, calibration.hardIronZ);
}

void test_mag_driver_rejects_empty_and_stationary_calibration() {
    MagDriver driver;
    driver.beginCalibration();
    TEST_ASSERT_FALSE(driver.finishCalibration().valid);

    driver.beginCalibration();
    for (int i = 0; i < 100; ++i) {
        driver.observeCalibrationSample(11.0f, -20.0f, 18.0f);
    }
    TEST_ASSERT_FALSE(driver.finishCalibration().valid);
    TEST_ASSERT_FALSE(driver.getCalibration().valid);
}

void test_mag_driver_ignores_invalid_calibration_samples() {
    MagDriver driver;
    driver.beginCalibration();
    TEST_ASSERT_FALSE(driver.observeCalibrationSample(NAN, 10.0f, 1.0f));
    TEST_ASSERT_FALSE(driver.observeCalibrationSample(10.0f, INFINITY, 1.0f));
    TEST_ASSERT_FALSE(driver.observeCalibrationSample(10.0f, 1.0f, -INFINITY));
    TEST_ASSERT_FALSE(driver.observeCalibrationSample(0.0f, 0.0f, 0.0f));
    TEST_ASSERT_FALSE(driver.finishCalibration().valid);
}

void test_incomplete_mag_rotation_preserves_the_last_calibration() {
    MagDriver driver;
    driver.setCalibration({10.0f, -5.0f, 2.0f, true});
    driver.beginCalibration();
    // A rotation with constant Z cannot establish the Z hard-iron offset.
    for (int i = 0; i < 50; ++i) {
        driver.observeCalibrationSample(-20.0f, 25.0f, 5.0f);
        driver.observeCalibrationSample(25.0f, -30.0f, 5.0f);
    }
    TEST_ASSERT_FALSE(driver.finishCalibration().valid);
    const MagCalibration saved = driver.getCalibration();
    TEST_ASSERT_TRUE(saved.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 10.0f, saved.hardIronX);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -5.0f, saved.hardIronY);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f, saved.hardIronZ);
}

void test_hmc5883l_backend_scales_raw_counts() {
    Hmc5883lBackend backend;
    float mx = 0.0f;
    float my = 0.0f;
    float mz = 0.0f;
    backend.scaleRaw(10, -20, 30, mx, my, mz);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 9.2f, mx);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -18.4f, my);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 27.6f, mz);
}

void test_baro_driver_rejects_pressure_without_calibration() {
    BaroDriver driver;
    SensorBuffer buffer = {};

    TEST_ASSERT_FALSE(driver.applyRawPressure(23843, buffer));
}

static void loadBaroReference(BaroDriver& driver) {
    const uint8_t calibration[22] = {
        0x01, 0x98, 0xFF, 0xB8, 0xC7, 0xD1, 0x7F, 0xE5,
        0x7F, 0xF5, 0x5A, 0x71, 0x18, 0x2E, 0x00, 0x04,
        0x80, 0x00, 0xDD, 0xF9, 0x0B, 0x34
    };

    TEST_ASSERT_TRUE(driver.loadCalibration(calibration));
    driver.setRawTemperature(27898);
}

void test_baro_driver_computes_pressure_with_calibration() {
    BaroDriver driver;
    loadBaroReference(driver);
    SensorBuffer buffer = {};
    TEST_ASSERT_TRUE(driver.applyRawPressure(23843, buffer));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 699.64f, buffer.pressureHpa);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 15.0f, buffer.tempC);
    TEST_ASSERT_TRUE(buffer.baroValid);
}

void test_baro_invalid_raw_measurements_clear_previous_validity() {
    BaroDriver driver;
    loadBaroReference(driver);
    SensorBuffer buffer = {};
    TEST_ASSERT_TRUE(driver.applyRawPressure(23843, buffer));
    TEST_ASSERT_FALSE(driver.applyRawPressure(-1, buffer));
    TEST_ASSERT_FALSE(buffer.baroValid);
    TEST_ASSERT_FALSE(driver.applyRawPressure(65536, buffer));
    TEST_ASSERT_FALSE(driver.applyRawPressure(0, buffer));
    driver.setRawTemperature(65536);
    TEST_ASSERT_FALSE(driver.applyRawPressure(23843, buffer));
    TEST_ASSERT_FALSE(buffer.baroValid);
}

void test_baro_driver_rejects_zero_temperature_denominator() {
    BaroDriver driver;
    uint8_t calibration[22] = {};
    for (int i = 0; i < 22; i += 2) writeInt16(calibration, i, 1);
    // UT=0, AC6=1, AC5=1 => X1=-1, with MD=1 the denominator is zero.
    TEST_ASSERT_TRUE(driver.loadCalibration(calibration));
    driver.setRawTemperature(0);
    SensorBuffer buffer = {};
    TEST_ASSERT_FALSE(driver.applyRawPressure(23843, buffer));
    TEST_ASSERT_FALSE(buffer.baroValid);
}

void test_baro_trim_rejects_a_single_erased_or_zero_word_and_drops_old_calibration() {
    BaroDriver driver;
    SensorBuffer buffer = {};
    for (int k = 0; k < 22; k += 2) {
        for (int value : {0, -1}) {
            loadBaroReference(driver);
            TEST_ASSERT_TRUE(driver.applyRawPressure(23843, buffer));
            uint8_t trim[22];
            for (int i = 0; i < 22; i += 2) writeInt16(trim, i, 1);
            writeInt16(trim, k, value);
            TEST_ASSERT_FALSE(driver.loadCalibration(trim));
            TEST_ASSERT_FALSE(driver.applyRawPressure(23843, buffer));
            TEST_ASSERT_FALSE(buffer.baroValid);
            TEST_ASSERT_EQUAL_FLOAT(0.0f, buffer.pressureHpa);
        }
    }
}

void test_qmc_xyz_little_endian_overflow_and_hard_iron() {
    MagDriver driver;
    SensorBuffer buffer = {};
    driver.setCalibration({1, -2, 3, true});
    uint8_t data[6] = {0xC0, 0x12, 0xA0, 0xF6, 0xB0, 0x04};
    driver.applyQmcSample(data, buffer);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 399, buffer.mx);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -198, buffer.my);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 97, buffer.mz);
    data[0] = 0;
    data[1] = 0x80;
    driver.applyQmcSample(data, buffer);
    TEST_ASSERT_EQUAL_FLOAT(0, buffer.mx);
    TEST_ASSERT_EQUAL_FLOAT(0, buffer.my);
    TEST_ASSERT_EQUAL_FLOAT(0, buffer.mz);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_gyro_accel_driver_parses_raw_sample);
    RUN_TEST(test_accel_first_sample_after_boot_and_reset_has_full_gravity);
    RUN_TEST(test_gyro_accel_invalid_frames_do_not_reuse_good_sample);
    RUN_TEST(test_mpu6050_backend_parses_device_units);
    RUN_TEST(test_mag_driver_applies_hard_iron_calibration);
    RUN_TEST(test_mag_invalid_raw_data_cannot_reach_fusion_or_calibration);
    RUN_TEST(test_mag_driver_collects_hard_iron_calibration);
    RUN_TEST(test_mag_driver_rejects_empty_and_stationary_calibration);
    RUN_TEST(test_mag_driver_ignores_invalid_calibration_samples);
    RUN_TEST(test_incomplete_mag_rotation_preserves_the_last_calibration);
    RUN_TEST(test_hmc5883l_backend_scales_raw_counts);
    RUN_TEST(test_baro_driver_rejects_pressure_without_calibration);
    RUN_TEST(test_baro_driver_computes_pressure_with_calibration);
    RUN_TEST(test_baro_invalid_raw_measurements_clear_previous_validity);
    RUN_TEST(test_baro_driver_rejects_zero_temperature_denominator);
    RUN_TEST(test_baro_trim_rejects_a_single_erased_or_zero_word_and_drops_old_calibration);
    RUN_TEST(test_qmc_xyz_little_endian_overflow_and_hard_iron);
    return UNITY_END();
}
