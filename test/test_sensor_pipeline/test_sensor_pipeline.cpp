#include <unity.h>
#include <math.h>

#include "core/sensors/SensorPipeline.h"

#include "../../src/drivers/sensors/gyro/Mpu6050Backend.cpp"
#include "../../src/drivers/sensors/gyro/GyroAccelDriver.cpp"
#include "../../src/drivers/sensors/SensorCalibration.cpp"
#include "../../src/estimators/BaroAltitudeEstimator.cpp"
#include "../../src/estimators/BaroVerticalKalman.cpp"
#include "../../src/estimators/ComplementaryEstimator.cpp"
#include "../../src/core/sensors/SensorFusion.cpp"
#include "../../src/core/sensors/SensorPipeline.cpp"

class FakeImuDriver : public IImuDriver {
  public:
    void init() override {
        _sample = {};
        _sample.ax = 0.0f;
        _sample.ay = 0.0f;
        _sample.az = 1.0f;
        _sample.tempC = 25.0f;
        _sample.pressureHpa = 1013.25f;
        _sample.baroValid = true;
        _sample.valid = true;
        _sample.health = SensorHealth::Ok;
        _sample.qualityScore = 100;
    }

    void update() override {
        _sample.timestamp += 10000;
    }

    SensorBuffer getLatest() override {
        return _sample;
    }

    bool isImuAvailable() const override { return true; }
    bool isDmaOk() const override { return true; }
    bool runBootCalibration() override { return true; }

    void setPressure(float pressureHpa, bool valid = true) {
        _sample.pressureHpa = pressureHpa;
        _sample.baroValid = valid;
    }

  private:
    SensorBuffer _sample = {};
};

// Replay the MPU byte stream. Only the physical bus and the clock are mocked.
class ReplayImu : public IImuDriver {
  public:
    void init() override { _driver.resetFilters(); }
    bool isImuAvailable() const override { return true; }
    bool isDmaOk() const override { return false; }
    SensorBuffer getLatest() override { return _sample; }

    bool runBootCalibration() override {
        SensorCalibration calibration;
        calibration.reset();
        for (int i = 0; i < 256; ++i) {
            calibration.observeMpuRaw({0, 0, 4096, 131, -131, 0, rawTemp});
        }
        bias = calibration.finish(128).imu;
        return bias.valid;
    }

    void update() override {
        const int16_t readings[] = {0, rawY, rawZ, rawTemp, 131, -131, rawYawRate};
        uint8_t bytes[GyroAccelDriver::RAW_LEN] = {};
        for (size_t i = 0; i < 7; ++i) {
            bytes[2*i] = (uint16_t)readings[i] >> 8;
            bytes[2*i+1] = (uint8_t)readings[i];
        }
        _sample = {};
        _driver.parseRawSample(bytes, bias, _sample, timestamp);
        if (magAvailable) {
            _sample.mx = cosf(headingRad);
            _sample.my = -sinf(headingRad);
            _sample.mz = 0.65f;
        }
    }

    ImuCalibration bias = {};
    int16_t rawY = 0, rawZ = 4096;
    int16_t rawTemp = 0;
    int16_t rawYawRate = 0;
    uint32_t timestamp = 0;
    bool magAvailable = false;
    float headingRad = 0.0f;

  private:
    GyroAccelDriver _driver;
    SensorBuffer _sample = {};
};

void test_stationary_imu_has_no_temperature_induced_rotation() {
    const int16_t temperatures[] = {0, 4579}; // MPU die temperatures of 36.53 and 50 C.
    for (int16_t rawTemp : temperatures) {
        ReplayImu driver;
        driver.rawTemp = rawTemp;
        setMockMicros(0);
        SensorPipeline pipeline;
        pipeline.init(&driver);
        TEST_ASSERT_TRUE(driver.runBootCalibration());
        // Older flash records can contain a positive scalar coefficient.
        driver.bias.gyroTempCoeff = 0.004f;
        VehicleState state = {};
        for (uint32_t i = 1; i <= 12000; ++i) {
            driver.timestamp = i * 5000U;
            setMockMicros(driver.timestamp);
            state = pipeline.update();
        }
        TEST_ASSERT_TRUE(state.valid);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, state.gyroZ);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, state.rollDeg);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, state.pitchDeg);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, state.yawDeg);
    }
}

void test_yaw_uses_capture_time_despite_variable_auxiliary_delay() {
    ReplayImu driver;
    setMockMicros(0);
    SensorPipeline pipeline;
    pipeline.init(&driver);
    TEST_ASSERT_TRUE(driver.runBootCalibration());
    VehicleState state = {};
    for (uint32_t i = 1; i <= 4000; ++i) {
        const float phase = 2.0f * PI * (i % 100) / 100.0f;
        driver.rawYawRate = (int16_t)lroundf(65.5f * 90.0f * sinf(phase));
        driver.timestamp = i * 5000U;
        const uint32_t delayUs = (uint32_t)lroundf(1000.0f * (1.0f - cosf(phase)));
        setMockMicros(driver.timestamp + delayUs);
        state = pipeline.update();
    }
    // Forty complete cycles have zero net yaw. Allow for median filter startup.
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, state.yawDeg);
}

void test_gyro_units_across_magnetic_updates_and_timestamp_rollover() {
    ReplayImu driver;
    ReplayImu immediate;
    const uint32_t start = UINT32_MAX - 499999U;
    setMockMicros(start);
    SensorPipeline pipeline;
    SensorPipeline reference;
    pipeline.init(&driver);
    reference.init(&immediate);
    TEST_ASSERT_TRUE(driver.runBootCalibration());
    TEST_ASSERT_TRUE(immediate.runBootCalibration());
    driver.rawYawRate = 5895; // 90 deg/s at 65.5 counts/(deg/s)
    immediate.rawYawRate = driver.rawYawRate;
    VehicleState state = {};
    for (uint32_t i = 1; i <= 200; ++i) {
        driver.timestamp = immediate.timestamp = start + i * 5000U;
        driver.headingRad = immediate.headingRad = i * 0.45f * DEG_TO_RAD;
        driver.magAvailable = immediate.magAvailable = (i % 5U) == 0;
        setMockMicros(immediate.timestamp);
        const VehicleState expected = reference.update();
        setMockMicros(driver.timestamp + (driver.magAvailable ? 1500U : 0U));
        state = pipeline.update();
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 90.0f, state.gyroZ);
        TEST_ASSERT_FLOAT_WITHIN(0.001f, expected.yawDeg, state.yawDeg);
        // At 90 deg/s an integration step spans 0.45 degrees.
        TEST_ASSERT_FLOAT_WITHIN(0.5f, i * 0.45f, state.yawDeg);
    }
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, state.rollDeg);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, state.pitchDeg);
}

void test_sensor_pipeline_publishes_baro_vertical_kalman_altitude() {
    FakeImuDriver driver;
    SensorPipeline pipeline;

    pipeline.init(&driver);
    VehicleState first = pipeline.update();
    TEST_ASSERT_TRUE(first.estimatorValid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, first.altitudeM);

    driver.setPressure(1012.25f);
    VehicleState second = pipeline.update();

    TEST_ASSERT_TRUE(second.estimatorValid);
    TEST_ASSERT_EQUAL((int)SensorHealth::Ok, (int)second.estimatorHealth);
    TEST_ASSERT_TRUE(second.altitudeM >= 0.0f);
}

void test_sensor_pipeline_keeps_estimator_prediction_without_baro() {
    FakeImuDriver driver;
    SensorPipeline pipeline;

    pipeline.init(&driver);
    pipeline.update();
    driver.setPressure(1012.25f);
    pipeline.update();
    driver.setPressure(0.0f, false);

    VehicleState state = pipeline.update();

    TEST_ASSERT_TRUE(state.estimatorValid);
    TEST_ASSERT_EQUAL((int)SensorHealth::Ok, (int)state.estimatorHealth);
}

void test_reacquires_tilt_after_long_gap_only_after_three_fresh_quiet_samples() {
    ReplayImu driver;
    setMockMicros(0);
    SensorPipeline pipeline;
    pipeline.init(&driver);
    TEST_ASSERT_TRUE(driver.runBootCalibration());
    auto tick = [&](uint32_t dtUs) {
        driver.timestamp += dtUs;
        setMockMicros(driver.timestamp);
        return pipeline.update();
    };
    driver.rawY = -852; // -12 degrees
    driver.rawZ = 4006;
    for (int i = 0; i < 10; ++i) tick(5000);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, -12, pipeline.getState().rollDeg);
    driver.rawY = 852; // Motion during a two-second unplug is unobservable.
    TEST_ASSERT_FALSE(tick(2000000).estimatorValid);
    TEST_ASSERT_FALSE(tick(0).estimatorValid);
    TEST_ASSERT_FALSE(tick(5000).estimatorValid);
    VehicleState recovered = tick(5000);
    TEST_ASSERT_TRUE(recovered.estimatorValid);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 12, recovered.rollDeg);
    driver.rawYawRate = 655;
    TEST_ASSERT_FALSE(tick(250000).estimatorValid); // Exact recovery boundary.
    for (int i = 0; i < 100; ++i) TEST_ASSERT_FALSE(tick(5000).estimatorValid);
    driver.rawYawRate = 0;
    for (int i = 0; i < 5; ++i) recovered = tick(5000);
    TEST_ASSERT_TRUE(recovered.estimatorValid);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 12, recovered.rollDeg);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_reacquires_tilt_after_long_gap_only_after_three_fresh_quiet_samples);
    RUN_TEST(test_stationary_imu_has_no_temperature_induced_rotation);
    RUN_TEST(test_yaw_uses_capture_time_despite_variable_auxiliary_delay);
    RUN_TEST(test_gyro_units_across_magnetic_updates_and_timestamp_rollover);
    RUN_TEST(test_sensor_pipeline_publishes_baro_vertical_kalman_altitude);
    RUN_TEST(test_sensor_pipeline_keeps_estimator_prediction_without_baro);
    return UNITY_END();
}
