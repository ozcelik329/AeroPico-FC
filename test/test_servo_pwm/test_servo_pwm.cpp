#include <unity.h>
#include "core/control/ServoTest.h"
#include "../../src/drivers/Output.cpp"
#include "../../src/hal/rp2350/RP2350_PWM.cpp"
#include "../../src/core/control/PID.cpp"
#include "../../src/core/control/FixedWingMixer.cpp"
#include "../../src/core/control/ControlLoopExecutor.cpp"

static void checkHardware(uint16_t ail, uint16_t ele, uint16_t rud, uint16_t thr) {
    TEST_ASSERT_EQUAL_UINT16(ail, mockSlices[0].levels[0]);
    TEST_ASSERT_EQUAL_UINT16(ele, mockSlices[0].levels[1]);
    TEST_ASSERT_EQUAL_UINT16(rud, mockSlices[1].levels[0]);
    TEST_ASSERT_EQUAL_UINT16(thr, mockSlices[1].levels[1]);
}

void test_grouped_compare_writes_follow_remapped_pins() {
    // Exercise the register packing before starting the single hardware driver.
    const ServoPinConfig paired = {19, 17, 16, 18};
    TEST_ASSERT_TRUE(BoardPins::distinctPwmChannels(paired));
    RP2350PWM::configurePins(paired, true);
    setLevels({1750, 1300, 1550, 1600});
    checkHardware(1600, 1550, 1750, 1300);
    setLevels(ServoPwm::safeOutputs());
    checkHardware(1500, 1500, 1000, 1500);

    const ServoPinConfig separate = {17, 15, 19, 22};
    TEST_ASSERT_TRUE(BoardPins::distinctPwmChannels(separate));
    RP2350PWM::configurePins(separate, true);
    setLevels({1750, 1300, 1550, 1600});
    checkHardware(0, 1300, 0, 1600);
    TEST_ASSERT_EQUAL_UINT16(1550, mockSlices[7].levels[1]);
    TEST_ASSERT_EQUAL_UINT16(1750, mockSlices[3].levels[0]);
    TEST_ASSERT_EQUAL_UINT16(0, mockSlices[3].levels[1]);
    setLevels(ServoPwm::safeOutputs());
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[3].levels[0]);
    RP2350PWM::configurePins({}, false);
}

void test_driver_checks_resources_times_out_and_recovers() {
    RP2350PWM pwm;
    pwm.init();
    TEST_ASSERT_FALSE(pwm.isReady());
    RP2350PWM::configurePins({16, 17, 18, 19}, false);
    pwm.init();
    TEST_ASSERT_EQUAL_UINT(0, mockSlices[0].initCount);
    RP2350PWM::configurePins({16, 17, 18, 16}, true);
    pwm.init();
    TEST_ASSERT_EQUAL_UINT(0, mockSlices[0].initCount);

    RP2350PWM::configurePins({16, 17, 18, 19}, true);
    mockClockHz = 300000000;
    pwm.init();
    TEST_ASSERT_FALSE(pwm.isReady());
    mockClockHz = 150000000;
    pwm.init(); // Timer unavailable. No GPIO must be routed or slice enabled.
    TEST_ASSERT_FALSE(pwm.isReady());
    TEST_ASSERT_FALSE(mockSlices[0].enabled);
    TEST_ASSERT_EQUAL(0, mockFunction[19]);

    mockAcceptTimer = true;
    const uint32_t start = UINT32_MAX - 10000;
    setMockMicros(start);
    ControlLoopExecutor control;
    control.init(&pwm);
    TEST_ASSERT_TRUE(control.outputsReady());
    TEST_ASSERT_NOT_NULL(mockTimer);
    TEST_ASSERT_EQUAL_INT(-2000, mockPeriod);
    for (int i = 0; i < 2; ++i) {
        TEST_ASSERT_EQUAL_UINT16(19999, mockSlices[i].config.wrap);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 150.0f, mockSlices[i].config.divider);
        TEST_ASSERT_TRUE(mockSlices[i].enabled);
    }
    for (int pin = 16; pin <= 19; ++pin) TEST_ASSERT_EQUAL(GPIO_FUNC_PWM, mockFunction[pin]);
    checkHardware(1500,1500,1500,1000);

    control.writeServoTestOutputs(1, 1600);
    mockTimer(nullptr);
    checkHardware(1600,1500,1500,1000);
    control.writeServoTestOutputs(2, 1350);
    mockTimer(nullptr);
    checkHardware(1500,1350,1500,1000);
    control.writeServoTestOutputs(3, 1800);
    mockTimer(nullptr);
    checkHardware(1500,1500,1800,1000);
    control.writeServoTestOutputs(4, 2000);
    mockTimer(nullptr);
    checkHardware(1500,1500,1500,1000);
    MixerSettings settings = {};
    settings.servoMin = 1300;
    settings.servoMax = 1700;
    settings.throttleTrim = 200;
    control.applyMixerSettings(settings);
    control.writeServoTestOutputs(0, 1950);
    mockTimer(nullptr);
    checkHardware(1700,1700,1700,1000);
    FlightData manual = {};
    manual.armed = true;
    manual.aileron = 1400;
    manual.elevator = 1600;
    manual.rudder = 1550;
    manual.throttle = 1000;
    manual.controlMode = ControlMode::Manual;
    control.mixAndWrite(manual, {});
    mockTimer(nullptr);
    checkHardware(1400,1600,1550,1000);

    manual.throttle = 2000;
    manual.benchSession = true;
    control.mixAndWrite(manual, {});
    mockTimer(nullptr);
    checkHardware(1400,1600,1550,1000);
    manual.benchSession = false;
    for (bool* fault : {&manual.failsafe, &manual.actuatorFault, &manual.batteryCritical,
                        &manual.timingExceeded}) {
        *fault = true;
        control.mixAndWrite(manual, {});
        mockTimer(nullptr);
        checkHardware(1500,1500,1500,1000);
        *fault = false;
    }
    manual.armed = false;
    control.mixAndWrite(manual, {});
    mockTimer(nullptr);
    checkHardware(1500,1500,1500,1000);
    control.writeServoTestOutputs(1, 65535);
    mockTimer(nullptr);
    checkHardware(1500,1500,1500,1000);

    pwm.write({1800, 99, 2500, 1500});
    setMockMicros(start + 19999u);
    mockTimer(nullptr);
    checkHardware(1000,2000,1500,1800);
    setMockMicros(start + 20000u);
    mockTimer(nullptr);
    checkHardware(1500,1500,1500,1000);
    setMockMicros(start + 10u); // simulate another counter wrap
    mockTimer(nullptr);
    checkHardware(1500,1500,1500,1000);
    setMockMicros(start + 30000u);
    TEST_ASSERT_FALSE(pwm.isReady());
    mockTimer(nullptr);
    TEST_ASSERT_TRUE(pwm.isReady());
    control.writeServoTestOutputs(1, 1250);
    mockTimer(nullptr);
    checkHardware(1300,1500,1500,1000);
    control.writeSafeOutputs();
    mockTimer(nullptr);
    checkHardware(1500,1500,1500,1000);
}

void test_servo_test_validates_request_and_rejects_motor() {
    ServoTest gate;
    TEST_ASSERT_FALSE(gate.request(4, 1800, 700, 0));
    TEST_ASSERT_FALSE(gate.request(255, 1800, 700, 0));
    TEST_ASSERT_FALSE(gate.request(1, 999, 700, 0));
    TEST_ASSERT_FALSE(gate.request(2, 2001, 700, 0));
    TEST_ASSERT_FALSE(gate.request(3, 1600, 99, 0));
    TEST_ASSERT_FALSE(gate.request(0, 1600, 1501, 0));
    TEST_ASSERT_TRUE(gate.request(1, 1600, 700, 0));
    TEST_ASSERT_FALSE(gate.request(2, 1400, 700, 1));
}

void test_servo_test_never_restarts_after_timeout_or_arm() {
    ServoTest gate;
    uint8_t channel;
    uint16_t pulse;
    const uint32_t start = UINT32_MAX - 400000u;
    TEST_ASSERT_FALSE(gate.sample(0x80000001u, false, channel, pulse));
    TEST_ASSERT_TRUE(gate.request(2, 1600, 700, start));
    for (uint32_t us = 0; us < 699999u; us += 2000u)
        TEST_ASSERT_TRUE(gate.sample(start + us, false, channel, pulse));
    TEST_ASSERT_TRUE(gate.sample(start + 699999u, false, channel, pulse));
    TEST_ASSERT_EQUAL_UINT8(2, channel);
    TEST_ASSERT_EQUAL_UINT16(1600, pulse);
    TEST_ASSERT_FALSE(gate.sample(start + 700000u, false, channel, pulse));
    TEST_ASSERT_FALSE(gate.sample(start + 0x90000000u, false, channel, pulse));
    TEST_ASSERT_FALSE(gate.sample(start + 1, false, channel, pulse));
    TEST_ASSERT_TRUE(gate.request(3, 1400, 100, 0));
    TEST_ASSERT_FALSE(gate.sample(1, true, channel, pulse));
    TEST_ASSERT_FALSE(gate.sample(2, false, channel, pulse));
}

void test_cancel_and_control_stall_never_replay_a_test() {
    ServoTest gate;
    uint8_t channel = 0;
    uint16_t pulse = 0;
    TEST_ASSERT_TRUE(gate.request(1, 1700, 700, 0));
    TEST_ASSERT_TRUE(gate.sample(2000, false, channel, pulse));
    gate.cancel();
    TEST_ASSERT_TRUE(gate.active()); // Consumer still owns the old sample.
    TEST_ASSERT_FALSE(gate.request(2, 1900, 700, 2500));
    TEST_ASSERT_FALSE(gate.sample(4000, false, channel, pulse));
    TEST_ASSERT_FALSE(gate.active());
    TEST_ASSERT_TRUE(gate.request(3, 1900, 1500, 4000));
    TEST_ASSERT_TRUE(gate.sample(23999, false, channel, pulse));
    TEST_ASSERT_FALSE(gate.sample(43999, false, channel, pulse));
    TEST_ASSERT_FALSE(gate.sample(44000, false, channel, pulse));
    TEST_ASSERT_TRUE(gate.request(1, 1200, 700, 46000));
    TEST_ASSERT_FALSE(gate.sample(66000, false, channel, pulse));
    TEST_ASSERT_FALSE(gate.active());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_cancel_and_control_stall_never_replay_a_test);
    RUN_TEST(test_grouped_compare_writes_follow_remapped_pins);
    RUN_TEST(test_driver_checks_resources_times_out_and_recovers);
    RUN_TEST(test_servo_test_validates_request_and_rejects_motor);
    RUN_TEST(test_servo_test_never_restarts_after_timeout_or_arm);
    return UNITY_END();
}
