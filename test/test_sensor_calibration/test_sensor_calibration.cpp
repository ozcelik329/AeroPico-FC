#include <unity.h>

#include "drivers/sensors/SensorCalibration.h"

#include "../../src/drivers/sensors/SensorCalibration.cpp"

static MpuRawCalibrationSample makeSample(int16_t gx, int16_t gy, int16_t gz, int16_t temp) {
    MpuRawCalibrationSample sample = {};
    sample.ax = 0;
    sample.ay = 0;
    sample.az = 4096;
    sample.gx = gx;
    sample.gy = gy;
    sample.gz = gz;
    sample.temp = temp;
    return sample;
}

void test_sensor_calibration_rejects_too_few_samples() {
    SensorCalibration calibration;
    calibration.reset();
    calibration.observeMpuRaw(makeSample(65, 0, 0, 0));

    SensorCalibrationResult result = calibration.finish(2);
    TEST_ASSERT_FALSE(result.valid);
    TEST_ASSERT_FALSE(result.imu.valid);
}

void test_sensor_calibration_computes_imu_biases() {
    SensorCalibration calibration;
    calibration.reset();
    calibration.observeMpuRaw(makeSample(65, -131, 0, 0));
    calibration.observeMpuRaw(makeSample(65, -131, 0, 0));

    SensorCalibrationResult result = calibration.finish(2);
    TEST_ASSERT_TRUE(result.valid);
    TEST_ASSERT_TRUE(result.imu.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, 0.992f, result.imu.gyroBiasX);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, -2.0f, result.imu.gyroBiasY);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, result.imu.accelBiasX);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, result.imu.accelBiasY);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, result.imu.accelBiasZ);
}

void test_sensor_calibration_does_not_invent_a_temperature_slope() {
    SensorCalibration calibration;
    calibration.reset();
    calibration.observeMpuRaw(makeSample(65, 0, 0, 0));
    calibration.observeMpuRaw(makeSample(65, 0, 0, 0));

    SensorCalibrationResult result = calibration.finish(2);
    TEST_ASSERT_TRUE(result.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, result.imu.gyroTempCoeff);
}

void test_calibration_rejects_a_turn_halfway_through_capture() {
    SensorCalibration calibration;
    calibration.reset();
    for (int i = 0; i < 256; ++i) {
        // 16 deg/s is within the individual sample limit, but averaging the
        // two halves would record a fictitious 8 deg/s bias at rest.
        calibration.observeMpuRaw(makeSample(0, 0, i < 128 ? 0 : 1048, 0));
    }
    const auto result = calibration.finish(128);
    TEST_ASSERT_EQUAL_UINT16(256, result.validSamples);
    TEST_ASSERT_FALSE(result.valid);
    TEST_ASSERT_FALSE(result.imu.valid);
}

void test_calibration_rejects_motion_without_rotation() {
    SensorCalibration calibration;
    calibration.reset();
    for (int i = 0; i < 256; ++i) {
        auto sample = makeSample(0, 0, 0, 0);
        sample.ax = i < 128 ? -300 : 300;
        calibration.observeMpuRaw(sample);
    }
    TEST_ASSERT_FALSE(calibration.finish(128).valid);
}

void test_calibration_accepts_stationary_noise_after_a_failed_attempt() {
    SensorCalibration calibration;
    calibration.reset();
    for (int i = 0; i < 256; ++i) {
        calibration.observeMpuRaw(makeSample(i < 128 ? 655 : -655, 0, 0, 0));
    }
    TEST_ASSERT_FALSE(calibration.finish(128).valid);
    calibration.reset();
    for (int i = 0; i < 256; ++i) {
        const int noise = (i % 2 == 0) ? 1 : -1;
        auto sample = makeSample(131 + noise * 6, -131 + noise * 9, noise * 3, i / 2);
        sample.az += noise * 20;
        calibration.observeMpuRaw(sample);
    }
    const auto result = calibration.finish(128);
    TEST_ASSERT_TRUE(result.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.0f, result.imu.gyroBiasX);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -2.0f, result.imu.gyroBiasY);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, result.imu.accelBiasZ);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, result.imu.gyroTempCoeff);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_sensor_calibration_rejects_too_few_samples);
    RUN_TEST(test_sensor_calibration_computes_imu_biases);
    RUN_TEST(test_sensor_calibration_does_not_invent_a_temperature_slope);
    RUN_TEST(test_calibration_rejects_a_turn_halfway_through_capture);
    RUN_TEST(test_calibration_rejects_motion_without_rotation);
    RUN_TEST(test_calibration_accepts_stationary_noise_after_a_failed_attempt);
    return UNITY_END();
}
