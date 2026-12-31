#include <unity.h>
#include <climits>
#include <limits>
#include "core/safety/ArmDefs.h"

#include "core/control/FixedWingMixer.h"

#include "../../src/core/control/FixedWingMixer.cpp"

void test_mixer_neutral_outputs_stay_neutral() {
    FixedWingMixer mixer;
    MixerOutput out = mixer.computeOutputs(1000, 0.0f, 0.0f, 0.0f, 1500, 1500, 1500);

    TEST_ASSERT_EQUAL_INT(PWM_MIN, out.throttle);
    TEST_ASSERT_EQUAL_INT(PWM_NEUTRAL, out.aileron);
    TEST_ASSERT_EQUAL_INT(PWM_NEUTRAL, out.elevator);
    TEST_ASSERT_EQUAL_INT(PWM_NEUTRAL, out.rudder);
}

void test_mixer_clamps_servo_outputs() {
    FixedWingMixer mixer;
    MixerOutput out = mixer.computeOutputs(2500, 2000.0f, -2000.0f, 2000.0f, 1500, 1500, 1500);

    TEST_ASSERT_EQUAL_INT(PWM_MAX, out.throttle);
    TEST_ASSERT_EQUAL_INT(PWM_MAX, out.aileron);
    TEST_ASSERT_EQUAL_INT(PWM_MIN, out.elevator);
    TEST_ASSERT_EQUAL_INT(PWM_MAX, out.rudder);
}

void test_mixer_applies_trim_and_gains() {
    FixedWingMixer mixer;
    MixerSettings settings;
    settings.rollGain = 0.5f;
    settings.pitchGain = 1.0f;
    settings.yawGain = 1.0f;
    settings.aileronTrim = 10;
    settings.elevatorTrim = -10;
    settings.rudderTrim = 0;
    settings.throttleTrim = 20;
    settings.servoMin = PWM_MIN;
    settings.servoMax = PWM_MAX;
    settings.reverseAileron = false;
    settings.reverseElevator = false;
    settings.reverseRudder = false;
    mixer.setSettings(settings);

    MixerOutput out = mixer.computeOutputs(1200, 100.0f, 100.0f, 0.0f, 1500, 1500, 1500);

    TEST_ASSERT_EQUAL_INT(1220, out.throttle);
    TEST_ASSERT_EQUAL_INT(1560, out.aileron);
    TEST_ASSERT_EQUAL_INT(1590, out.elevator);
    TEST_ASSERT_EQUAL_INT(1500, out.rudder);
}

void test_mixer_applies_reverse_and_servo_limits() {
    FixedWingMixer mixer;
    MixerSettings settings;
    settings.rollGain = 1.0f;
    settings.pitchGain = 1.0f;
    settings.yawGain = 1.0f;
    settings.aileronTrim = 0;
    settings.elevatorTrim = 0;
    settings.rudderTrim = 0;
    settings.throttleTrim = 0;
    settings.servoMin = 1100;
    settings.servoMax = 1900;
    settings.reverseAileron = true;
    settings.reverseElevator = false;
    settings.reverseRudder = false;
    mixer.setSettings(settings);

    MixerOutput out = mixer.computeOutputs(1200, 100.0f, -600.0f, 0.0f, 1500, 1500, 1500);

    TEST_ASSERT_EQUAL_INT(1400, out.aileron);
    TEST_ASSERT_EQUAL_INT(1100, out.elevator);
}

void test_throttle_is_idle_in_arm_range_and_monotonic_for_all_trims() {
    FixedWingMixer mixer;
    MixerSettings settings = {};
    settings.servoMin = PWM_MIN;
    settings.servoMax = PWM_MAX;
    for (int trim = -300; trim <= 300; ++trim) {
        settings.throttleTrim = trim;
        mixer.setSettings(settings);
        int last = PWM_MIN;
        for (int pulse = PWM_MIN; pulse <= PWM_MAX; ++pulse) {
            const int out = mixer.computeOutputs(pulse, 0, 0, 0, 1500, 1500, 1500).throttle;
            if (pulse <= ARM_THROTTLE_MAX) TEST_ASSERT_EQUAL(PWM_MIN, out);
            TEST_ASSERT_TRUE(out >= last && out <= PWM_MAX);
            last = out;
        }
    }
}

void test_reversing_uses_each_endpoint_even_with_asymmetric_limits() {
    FixedWingMixer mixer;
    MixerSettings settings{1, 1, 1, 0, 0, 0, 0, 1100, 1600, true, true, true};
    mixer.setSettings(settings);
    const auto left = mixer.computeOutputs(1000, 0, 0, 0, 2000, 2000, 2000);
    TEST_ASSERT_EQUAL(1100, left.aileron);
    TEST_ASSERT_EQUAL(1100, left.elevator);
    TEST_ASSERT_EQUAL(1100, left.rudder);
    const auto right = mixer.computeOutputs(1000, 0, 0, 0, 1000, 1000, 1000);
    TEST_ASSERT_EQUAL(1600, right.aileron);
    TEST_ASSERT_EQUAL(1600, right.elevator);
    TEST_ASSERT_EQUAL(1600, right.rudder);

    settings.servoMin = 1400;
    settings.servoMax = 1900;
    mixer.setSettings(settings);
    for (int u = PWM_MIN; u <= PWM_MAX; ++u) {
        const auto mixed = mixer.computeOutputs(1000, 0, 0, 0, u, u, u);
        const int expected = constrain(2 * PWM_NEUTRAL - u, 1400, 1900);
        TEST_ASSERT_EQUAL(expected, mixed.aileron);
        TEST_ASSERT_EQUAL(expected, mixed.elevator);
        TEST_ASSERT_EQUAL(expected, mixed.rudder);
    }
}

void test_damaged_limits_trim_or_nonfinite_corrections_are_safe() {
    FixedWingMixer mixer;
    const MixerSettings good{1, 1, 1, 0, 0, 0, 0, 1100, 1900, false, false, false};
    const auto checkIdle = [](MixerOutput output) {
        TEST_ASSERT_EQUAL(PWM_MIN, output.throttle);
        TEST_ASSERT_EQUAL(PWM_NEUTRAL, output.aileron);
        TEST_ASSERT_EQUAL(PWM_NEUTRAL, output.elevator);
        TEST_ASSERT_EQUAL(PWM_NEUTRAL, output.rudder);
    };
    const auto invalid = [&](MixerSettings settings) {
        mixer.setSettings(settings);
        checkIdle(mixer.computeOutputs(2000, 0, 0, 0, 2000, 1000, 1200));
        TEST_ASSERT_EQUAL(PWM_NEUTRAL, mixer.clampSurface(1700));
    };
    auto s = good;
    s.servoMin = 2050;
    invalid(s);
    s = good;
    s.servoMax = -1;
    invalid(s);
    s = good;
    s.throttleTrim = INT_MAX;
    invalid(s);
    s = good;
    s.yawGain = std::numeric_limits<float>::quiet_NaN();
    invalid(s);
    mixer.setSettings(good);
    checkIdle(mixer.computeOutputs(2000, std::numeric_limits<float>::quiet_NaN(), 0, 0, 1500, 1500, 1500));
    checkIdle(mixer.computeOutputs(2000, 0, std::numeric_limits<float>::infinity(), 0, 1500, 1500, 1500));
    const auto maxPulse = mixer.computeOutputs(1300, std::numeric_limits<float>::max(), 0, 0, 1500, 1500, 1500);
    TEST_ASSERT_EQUAL(1900, maxPulse.aileron);
    TEST_ASSERT_EQUAL(1300, maxPulse.throttle);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_reversing_uses_each_endpoint_even_with_asymmetric_limits);
    RUN_TEST(test_damaged_limits_trim_or_nonfinite_corrections_are_safe);
    RUN_TEST(test_mixer_neutral_outputs_stay_neutral);
    RUN_TEST(test_mixer_clamps_servo_outputs);
    RUN_TEST(test_mixer_applies_trim_and_gains);
    RUN_TEST(test_mixer_applies_reverse_and_servo_limits);
    RUN_TEST(test_throttle_is_idle_in_arm_range_and_monotonic_for_all_trims);
    return UNITY_END();
}
