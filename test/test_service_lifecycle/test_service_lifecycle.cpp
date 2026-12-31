#include <unity.h>
#include <Arduino.h>
#include <cstring>
#include <cmath>
#include "drivers/RX.cpp"
#include "drivers/sensors/SensorCalibration.cpp"
#include "drivers/sensors/gyro/Mpu6050Backend.cpp"
#include "drivers/sensors/gyro/GyroAccelDriver.cpp"
#include "drivers/sensors/mag/Hmc5883lBackend.cpp"
#include "drivers/sensors/mag/MagDriver.cpp"
#include "storage/CalibrationStorage.cpp"
#include "drivers/ImuCalibration.cpp"
#include "app/ServiceCommandMailbox.cpp"
#include "app/MavlinkServiceCommands.cpp"
#include "app/ServiceCommandProcessor.cpp"

// Only the physical sample source is replaced. The IMU calibration path,
// mailbox, service processor, MAVLink action validation and storage are real.
void SensorManager::init() { _imuAvailable = true; _hasMag = true; }
void SensorManager::update() {
    const uint8_t levelSample[14] = {0, 0, 0, 0, 0x10, 0};
    _observeCalibrationRawFrame(levelSample);
}
SensorBuffer SensorManager::getLatest() { return {}; }
bool SensorManager::isImuAvailable() const { return _imuAvailable; }
bool SensorManager::isDmaOk() const { return false; }
bool SensorManager::hasMag() const { return _hasMag; }
bool SensorManager::hasBaro() const { return false; }
bool SensorManager::_readRawSample(int16_t&, int16_t&, int16_t&, int16_t&, int16_t&, int16_t&, int16_t*) { return false; }
void Logger::log(const char*) {}

namespace {
bool armed, moving;
bool armState() { return armed; }
bool servoActive() { return moving; }
bool servo(uint8_t, uint16_t, uint16_t) { moving = true; return true; }

struct Store : MemoryCalibrationStorage {
    ServiceCommandMailbox* mailbox = nullptr;
    unsigned writes = 0;
    bool save(const CalibrationBlob& blob) override {
        ++writes;
        if (armed || !mailbox->busy()) return false;
        return MemoryCalibrationStorage::save(blob);
    }
};

struct Rig {
    MavlinkServiceCommands service;
    ServiceCommandProcessor processor;
    ServiceCommandMailbox mailbox;
    SensorManager imu;
    Store store;
    Rig() {
        store.mailbox = &mailbox;
        imu.init();
        MavlinkServiceContext mc = {};
        mc.sensors = &imu;
        mc.mailbox = &mailbox;
        mc.requestServoTest = servo;
        mc.servoTestActive = servoActive;
        mc.isArmed = armState;
        service.init(mc);
        processor.init({&imu, &store, armState, &mailbox});
    }
    uint8_t request(uint16_t action, float channel = 1) {
        char reason[80] = {};
        return service.handle(action, channel, 1600, 700, reason, sizeof(reason));
    }
    void sample() {
        for (int i = 0; i < BOOT_CAL_SAMPLES; ++i) imu.update();
    }
};
}
void setUp() { armed = false; moving = false; setMockMillis(50); }
void tearDown() {}

void test_no_servo_during_calibration_from_enqueue_through_save() {
    Rig r;
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_CAL_IMU));
    TEST_ASSERT_TRUE(r.mailbox.busy());
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_SERVO_TEST));
    r.processor.process();
    TEST_ASSERT_TRUE(r.imu.isImuCalibrationActive());
    TEST_ASSERT_TRUE(r.mailbox.busy());
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_CAL_MAG));
    r.sample();
    TEST_ASSERT_FALSE(r.imu.isImuCalibrationActive());
    TEST_ASSERT_TRUE(r.mailbox.busy());
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_SERVO_TEST));
    TEST_ASSERT_FALSE(moving);
    r.processor.process();
    TEST_ASSERT_FALSE(r.mailbox.busy());
    TEST_ASSERT_EQUAL_UINT(1, r.store.writes);
    ServiceCommandCompletion status = {};
    TEST_ASSERT_TRUE(r.mailbox.takeCompletion(status));
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, status.result);
    TEST_ASSERT_FALSE(r.mailbox.takeCompletion(status));
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_SERVO_TEST));
}

void test_defensive_arm_check_immediately_before_imu_flash_save() {
    Rig r;
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_CAL_IMU));
    r.processor.process();
    r.sample();
    armed = true; // Simulate an unexpected arm change after the final sample.
    r.processor.process();
    TEST_ASSERT_EQUAL_UINT(0, r.store.writes);
    TEST_ASSERT_FALSE(r.mailbox.busy());
    ServiceCommandCompletion status = {};
    TEST_ASSERT_TRUE(r.mailbox.takeCompletion(status));
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, status.result);
}

void test_servo_rejects_calibration_and_motor_until_idle() {
    Rig r;
    TEST_ASSERT_EQUAL(MAV_RESULT_DENIED, r.request(AEROPICO_CMD_SERVO_TEST, 4));
    TEST_ASSERT_EQUAL(MAV_RESULT_DENIED, r.request(AEROPICO_CMD_SERVO_TEST, 1.5f));
    TEST_ASSERT_FALSE(moving);
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_SERVO_TEST));
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_CAL_IMU));
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_CAL_MAG));
    TEST_ASSERT_FALSE(r.mailbox.busy());
}

void test_mag_can_finish_but_not_overlap_other_commands() {
    Rig r;
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_CAL_MAG));
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_CAL_MAG));
    r.processor.process();
    TEST_ASSERT_TRUE(r.mailbox.busy());
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_SERVO_TEST));
    TEST_ASSERT_EQUAL(MAV_RESULT_TEMPORARILY_REJECTED, r.request(AEROPICO_CMD_CAL_IMU));
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_CAL_MAG));
    r.processor.process(); // No magnetic samples, so no writes.
    TEST_ASSERT_FALSE(r.mailbox.busy());
    TEST_ASSERT_EQUAL_UINT(0, r.store.writes);
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_SERVO_TEST));
}

void test_failed_imu_collection_releases_busy_lock() {
    Rig r;
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_CAL_IMU));
    r.processor.process();
    setMockMillis(5200);
    r.processor.process();
    TEST_ASSERT_FALSE(r.mailbox.busy());
    TEST_ASSERT_EQUAL_UINT(0, r.store.writes);
    TEST_ASSERT_EQUAL(MAV_RESULT_ACCEPTED, r.request(AEROPICO_CMD_SERVO_TEST));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_no_servo_during_calibration_from_enqueue_through_save);
    RUN_TEST(test_defensive_arm_check_immediately_before_imu_flash_save);
    RUN_TEST(test_servo_rejects_calibration_and_motor_until_idle);
    RUN_TEST(test_mag_can_finish_but_not_overlap_other_commands);
    RUN_TEST(test_failed_imu_collection_releases_busy_lock);
    return UNITY_END();
}
