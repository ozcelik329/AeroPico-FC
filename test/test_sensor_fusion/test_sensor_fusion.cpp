#include <math.h>
#include <initializer_list>
#include <unity.h>

#include "core/sensors/SensorFusion.h"

#include "../../src/core/sensors/SensorFusion.cpp"

void test_sensor_fusion_starts_level() {
    SensorFusion fusion;
    fusion.init(0.1f);

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, fusion.getRoll());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, fusion.getPitch());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, fusion.getYaw());
}

void test_first_stationary_gravity_sample_initializes_tilt() {
    for (float bank : {-30.0f, 0.0f, 30.0f}) {
        const float pitch = bank * -0.5f;
        const float sr = sinf(bank * DEG_TO_RAD), cr = cosf(bank * DEG_TO_RAD);
        const float sp = sinf(pitch * DEG_TO_RAD), cp = cosf(pitch * DEG_TO_RAD);
        const float ax = -sp, ay = sr * cp, az = cr * cp;
        for (bool mag : {false, true}) {
            SensorFusion fusion;
            setMockMicros(0);
            fusion.init(0.08f);
            setMockMicros(5000);
            if (mag) {
                fusion.update(0, 0, 0, ax, ay, az, cp, sr * sp, cr * sp);
            } else {
                fusion.updateIMU(0, 0, 0, ax, ay, az);
            }
            TEST_ASSERT_FLOAT_WITHIN(0.05f, bank, fusion.getRoll());
            TEST_ASSERT_FLOAT_WITHIN(0.05f, pitch, fusion.getPitch());
            TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.0f, fusion.getYaw());
        }
    }
}

void test_tilt_initialization_skips_motion_and_does_not_retry_in_flight() {
    for (bool rotating : {false, true}) {
        SensorFusion fusion;
        setMockMicros(0);
        fusion.init(0.08f);
        setMockMicros(5000);
        const float scale = rotating ? 1.0f : 1.2f;
        const float rollRate = rotating ? 15.0f * DEG_TO_RAD : 0.0f;
        fusion.updateIMU(rollRate, 0, 0, 0, scale * 0.5f, scale * 0.8660254f);
        TEST_ASSERT_FLOAT_WITHIN(0.2f, 0.0f, fusion.getRoll());
        // A later quiet sample or a service delay may not trigger a sudden snap.
        setMockMicros(150000);
        fusion.updateIMU(0, 0, 0, 0, 0.5f, 0.8660254f);
        TEST_ASSERT_FLOAT_WITHIN(0.2f, 0.0f, fusion.getRoll());
    }
}

void test_sensor_fusion_known_roll_quaternion() {
    SensorFusion fusion;
    fusion.init(0.1f);

    const float half = 45.0f * DEG_TO_RAD;
    fusion.setQuaternionForTest(cosf(half), sinf(half), 0.0f, 0.0f);

    TEST_ASSERT_FLOAT_WITHIN(0.01f, 90.0f, fusion.getRoll());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, fusion.getPitch());
}

void test_sensor_fusion_known_pitch_quaternion() {
    SensorFusion fusion;
    fusion.init(0.1f);

    const float half = 15.0f * DEG_TO_RAD;
    fusion.setQuaternionForTest(cosf(half), 0.0f, sinf(half), 0.0f);

    TEST_ASSERT_FLOAT_WITHIN(0.01f, 30.0f, fusion.getPitch());
}

void test_sensor_fusion_rejects_zero_accel_update() {
    SensorFusion fusion;
    fusion.init(0.1f);
    setMockMicros(1000);
    fusion.updateIMU(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, fusion.getRoll());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, fusion.getPitch());
}

void test_sensor_fusion_falls_back_to_imu_when_mag_missing() {
    SensorFusion fusion;
    setMockMicros(0);
    fusion.init(0.1f);

    setMockMicros(20000);
    fusion.update(0.0f, 0.0f, 1.0f,
                  0.0f, 0.0f, 1.0f,
                  0.0f, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(fabsf(fusion.getYaw()) > 0.5f);
}

void test_aligned_reference_vectors_do_not_drop_gyro_rotation() {
    SensorFusion fusion;
    setMockMicros(0);
    fusion.init(0.1f);
    setMockMicros(20000);
    // A zero correction gradient must still allow 1 rad/s * 20 ms of yaw.
    fusion.update(0.0f, 0.0f, 1.0f,
                  0.0f, 0.0f, 1.0f,
                  1.0f, 0.0f, 0.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, 0.020f / DEG_TO_RAD, fusion.getYaw());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, fusion.getRoll());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, fusion.getPitch());
}

void test_static_roll_converges_without_pitch_or_yaw_drift() {
    SensorFusion fusion;
    setMockMicros(0);
    fusion.init(0.1f);
    // Exercise convergence from a known wrong attitude, independently of startup.
    fusion.setQuaternionForTest(1.0f, 0.0f, 0.0f, 0.0f);
    // Rotate about the magnetic reference axis. Gravity moves in Y/Z only.
    for (uint32_t i = 1; i <= 12000; ++i) {
        setMockMicros(i * 5000U);
        fusion.update(0.0f, 0.0f, 0.0f,
                      0.0f, 0.5f, 0.8660254f,
                      1.0f, 0.0f, 0.0f);
        if (i == 2000) {
            // Cross-axis errors during convergence matter even if they later settle.
            TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, fusion.getPitch());
            TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, fusion.getYaw());
        }
    }
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 30.0f, fusion.getRoll());
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, fusion.getPitch());
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, fusion.getYaw());
}

void test_static_combined_attitudes_with_inclined_magnetic_field() {
    const float rollAngles[] = {-65.0f, -30.0f, 0.0f, 25.0f, 70.0f};
    const float pitchAngles[] = {-40.0f, 0.0f, 30.0f};
    const float yawAngles[] = {-60.0f, -25.0f, 0.0f, 44.0f};
    for (float roll : rollAngles) {
        for (float pitch : pitchAngles) {
            for (float yaw : yawAngles) {
                const float sr = sinf(roll * DEG_TO_RAD), cr = cosf(roll * DEG_TO_RAD);
                const float sp = sinf(pitch * DEG_TO_RAD), cp = cosf(pitch * DEG_TO_RAD);
                const float sy = sinf(yaw * DEG_TO_RAD), cy = cosf(yaw * DEG_TO_RAD);
                // Rotate world gravity (0,0,1) and field (1,0,0.65) into the body frame.
                const float ax = -sp, ay = cp * sr, az = cp * cr;
                const float mx = cy * cp + 0.65f * ax;
                const float my = cy * sp * sr - sy * cr + 0.65f * ay;
                const float mz = cy * sp * cr + sy * sr + 0.65f * az;

                SensorFusion fusion;
                setMockMicros(0);
                fusion.init(0.1f);
                fusion.setQuaternionForTest(1.0f, 0.0f, 0.0f, 0.0f);
                for (uint32_t i = 1; i <= 12000; ++i) {
                    setMockMicros(i * 5000U);
                    fusion.update(0.0f, 0.0f, 0.0f, ax, ay, az, mx, my, mz);
                }
                TEST_ASSERT_FLOAT_WITHIN(0.25f, roll, fusion.getRoll());
                TEST_ASSERT_FLOAT_WITHIN(0.25f, pitch, fusion.getPitch());
                TEST_ASSERT_FLOAT_WITHIN(0.25f, yaw, fusion.getYaw());
            }
        }
    }
}

void test_first_sample_does_not_integrate_the_boot_delay() {
    SensorFusion fusion;
    setMockMicros(0);
    fusion.init(0.1f);
    setMockMicros(1750000);
    fusion.updateIMU(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(3.0f, 0.0f, fusion.getYaw());

    // Verify that the timestamp was re-established and normal integration resumes.
    const float previousYaw = fusion.getYaw();
    setMockMicros(1755000);
    fusion.updateIMU(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.005f / DEG_TO_RAD, fusion.getYaw() - previousYaw);
}

void test_sensor_fusion_micros_rollover_preserves_short_intervals() {
    SensorFusion fusion;
    setMockMicros(UINT32_MAX - 2499U);
    fusion.init(0.1f);
    setMockMicros(2500);
    fusion.updateIMU(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.005f / DEG_TO_RAD, fusion.getYaw());
}

void test_sensor_fusion_adapts_beta_on_high_accel_error() {
    SensorFusion fusion;
    setMockMicros(0);
    fusion.init(0.1f);

    setMockMicros(20000);
    fusion.updateIMU(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f);

    TEST_ASSERT_TRUE(fusion.getCurrentBeta() < 0.1f);
}

void test_sensor_fusion_projects_vertical_acceleration() {
    SensorFusion fusion;
    fusion.init(0.1f);
    fusion.setQuaternionForTest(1.0f, 0.0f, 0.0f, 0.0f);

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, fusion.getVerticalAccelerationMps2(0.0f, 0.0f, 1.0f));
    TEST_ASSERT_TRUE(fusion.getVerticalAccelerationMps2(0.0f, 0.0f, 1.2f) > 1.0f);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_sensor_fusion_starts_level);
    RUN_TEST(test_first_stationary_gravity_sample_initializes_tilt);
    RUN_TEST(test_tilt_initialization_skips_motion_and_does_not_retry_in_flight);
    RUN_TEST(test_sensor_fusion_known_roll_quaternion);
    RUN_TEST(test_sensor_fusion_known_pitch_quaternion);
    RUN_TEST(test_sensor_fusion_rejects_zero_accel_update);
    RUN_TEST(test_sensor_fusion_falls_back_to_imu_when_mag_missing);
    RUN_TEST(test_aligned_reference_vectors_do_not_drop_gyro_rotation);
    RUN_TEST(test_static_roll_converges_without_pitch_or_yaw_drift);
    RUN_TEST(test_static_combined_attitudes_with_inclined_magnetic_field);
    RUN_TEST(test_first_sample_does_not_integrate_the_boot_delay);
    RUN_TEST(test_sensor_fusion_micros_rollover_preserves_short_intervals);
    RUN_TEST(test_sensor_fusion_adapts_beta_on_high_accel_error);
    RUN_TEST(test_sensor_fusion_projects_vertical_acceleration);
    return UNITY_END();
}
