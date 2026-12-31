#include <unity.h>

#include "core/safety/ModuleSetupRuntime.h"

#include "../../src/core/safety/ModuleSetupRuntime.cpp"

static ModuleSetupSnapshot validSnapshot() {
    ModuleSetupSnapshot snapshot = {};
    snapshot.baroEnabled = false;
    snapshot.magEnabled = false;
    snapshot.gpsEnabled = false;
    snapshot.batteryEnabled = false;
    snapshot.rcEnabled = false;
    snapshot.imuType = 1;
    snapshot.baroType = 1;
    snapshot.magType = 0;
    snapshot.gpsType = 1;
    snapshot.rcType = 1;
    snapshot.batteryType = 0;
    snapshot.i2cSda = 4;
    snapshot.i2cScl = 5;
    snapshot.buzzerPin = 22;
    snapshot.servoPins = {16, 17, 18, 19};
    snapshot.bootServoPinConfigValid = true;
    return snapshot;
}

void test_module_setup_accepts_valid_runtime_pin_map() {
    ModuleSetupRuntime runtime;
    runtime.update(validSnapshot());

    ModuleSetupEvaluation result = runtime.evaluate(0);

    TEST_ASSERT_TRUE(result.passed);
}

void test_module_setup_rejects_invalid_i2c_pair() {
    ModuleSetupRuntime runtime;
    ModuleSetupSnapshot snapshot = validSnapshot();
    snapshot.i2cSda = 8;
    snapshot.i2cScl = 5;
    runtime.update(snapshot);

    ModuleSetupEvaluation result = runtime.evaluate(0);

    TEST_ASSERT_FALSE(result.passed);
    TEST_ASSERT_EQUAL_STRING("Setup I2C pin map invalid", result.reason);
}

void test_module_setup_rejects_buzzer_i2c_collision() {
    ModuleSetupRuntime runtime;
    ModuleSetupSnapshot snapshot = validSnapshot();
    snapshot.buzzerPin = 4;
    runtime.update(snapshot);

    ModuleSetupEvaluation result = runtime.evaluate(0);

    TEST_ASSERT_FALSE(result.passed);
    TEST_ASSERT_EQUAL_STRING("Setup buzzer pin invalid", result.reason);
}

void test_module_setup_rejects_servo_buzzer_collision() {
    ModuleSetupRuntime runtime;
    ModuleSetupSnapshot snapshot = validSnapshot();
    snapshot.servoPins.aileron = 22;
    runtime.update(snapshot);

    ModuleSetupEvaluation result = runtime.evaluate(0);

    TEST_ASSERT_FALSE(result.passed);
    TEST_ASSERT_EQUAL_STRING("Setup servo pin map invalid", result.reason);
}

void test_module_setup_rejects_reserved_pins_and_pwm_duplicates() {
    for (int pin : {0, 1, 2, 3, 4, 5, 6, 12, 13, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29}) {
        auto s = validSnapshot();
        s.servoPins.aileron = (uint8_t)pin;
        TEST_ASSERT_FALSE(ModuleSetupRuntime::validateServoPinSetup(s.servoPins));
    }
    TEST_ASSERT_FALSE(ModuleSetupRuntime::validateServoPinSetup({17, 17, 18, 19}));
    TEST_ASSERT_TRUE(ModuleSetupRuntime::validateServoPinSetup({7, 10, 14, 19}));
    TEST_ASSERT_TRUE(ModuleSetupRuntime::validateServoPinSetup({4, 5, 18, 19}, 8, 9, 22));
    TEST_ASSERT_FALSE(ModuleSetupRuntime::validateI2cPinSetup(0, 1));
    TEST_ASSERT_FALSE(ModuleSetupRuntime::validateI2cPinSetup(12, 13));
    TEST_ASSERT_FALSE(ModuleSetupRuntime::validateI2cPinSetup(20, 21));
}

void test_auto_rc_still_requires_receiver() {
    auto s = validSnapshot();
    s.rcEnabled = true;
    s.rcType = 0;
    ModuleSetupRuntime runtime;
    runtime.update(s);
    TEST_ASSERT_TRUE(runtime.rcRequired());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_module_setup_accepts_valid_runtime_pin_map);
    RUN_TEST(test_module_setup_rejects_invalid_i2c_pair);
    RUN_TEST(test_module_setup_rejects_buzzer_i2c_collision);
    RUN_TEST(test_module_setup_rejects_servo_buzzer_collision);
    RUN_TEST(test_module_setup_rejects_reserved_pins_and_pwm_duplicates);
    RUN_TEST(test_auto_rc_still_requires_receiver);
    return UNITY_END();
}
