#include <unity.h>

#include "core/control/FlightModeController.h"

#include "../../src/core/control/FlightModeController.cpp"

void test_flight_mode_controller_starts_disarmed() {
    FlightModeController m;
    m.init();
    TEST_ASSERT_FALSE(m.isArmed());
}

void test_flight_mode_controller_arms_after_hold() {
    FlightModeController m;
    m.init();

    setMockMillis(90);
    m.update(1000, 1500, false);
    setMockMillis(100);
    m.update(900, 1900, false);
    TEST_ASSERT_FALSE(m.isArmed());

    setMockMillis(100 + ARM_HOLD_MS + 1);
    m.update(900, 1900, false);
    TEST_ASSERT_TRUE(m.isArmed());
}

void test_flight_mode_controller_failsafe_disarms() {
    FlightModeController m;
    m.init();

    setMockMillis(90);
    m.update(1000, 1500, false);
    setMockMillis(100);
    m.update(900, 1900, false);
    setMockMillis(100 + ARM_HOLD_MS + 1);
    m.update(900, 1900, false);
    TEST_ASSERT_TRUE(m.isArmed());

    m.update(1500, 1500, true);
    TEST_ASSERT_FALSE(m.isArmed());
}

void test_boot_requires_low_throttle_and_centered_physical_rudder_before_arm_gesture() {
    FlightModeController m;
    m.init();
    m.update(1000, 2000, false, true, true, 100);
    m.update(1000, 2000, false, true, true, 1100);
    TEST_ASSERT_FALSE(m.isArmed());

    // A virtual center, high throttle or failed preflight cannot qualify the stick.
    m.update(1000, 1500, false, true, false, 1110);
    m.update(1500, 1500, false, true, true, 1120);
    m.update(1000, 1500, false, false, true, 1130);
    m.update(1000, 2000, false, true, true, 1140);
    m.update(1000, 2000, false, true, true, 2140);
    TEST_ASSERT_FALSE(m.isArmed());

    m.update(1000, 1500, false, true, true, 2150);
    m.update(1000, 2000, false, true, true, 2160);
    m.update(1000, 2000, false, true, true, 3160);
    TEST_ASSERT_TRUE(m.isArmed());
}

void test_disarm_does_not_reuse_a_cached_center_sample() {
    FlightModeController m;
    m.init();
    m.update(1000, 1500, false, true, true, 100);
    TEST_ASSERT_TRUE(m.requestArm(true, false, 1000, nullptr));
    TEST_ASSERT_TRUE(m.requestDisarm(true, 1000, nullptr));
    m.update(1000, 1500, false, true, true, 100);
    m.update(1000, 2000, false, true, true, 110);
    m.update(1000, 2000, false, true, true, 1110);
    TEST_ASSERT_FALSE(m.isArmed());
}

void test_flight_mode_controller_blocks_arm_when_preflight_fails() {
    FlightModeController m;
    m.init();

    setMockMillis(100);
    m.update(900, 1900, false, false);
    setMockMillis(100 + ARM_HOLD_MS + 1);
    m.update(900, 1900, false, false);

    TEST_ASSERT_FALSE(m.isArmed());
    TEST_ASSERT_EQUAL((int)FlightState::PreflightBlocked, (int)m.state());
}

void test_flight_mode_controller_reports_ready_reason_after_preflight_recovers() {
    FlightModeController m;
    m.init();

    m.update(1500, 1500, false, false);
    TEST_ASSERT_EQUAL((int)FlightState::PreflightBlocked, (int)m.state());

    m.update(1500, 1500, false, true);
    TEST_ASSERT_EQUAL((int)FlightState::ReadyToArm, (int)m.state());
    TEST_ASSERT_EQUAL_STRING("ready to arm", m.transitionReason());
}

void test_flight_mode_controller_recovers_from_failsafe_to_ready() {
    FlightModeController m;
    m.init();

    m.update(1500, 1500, true, true);
    TEST_ASSERT_EQUAL((int)FlightState::Failsafe, (int)m.state());

    m.update(1500, 1500, false, true);
    TEST_ASSERT_EQUAL((int)FlightState::ReadyToArm, (int)m.state());
}

void test_flight_mode_controller_force_arm_bypasses_preflight_for_bench() {
    FlightModeController m;
    m.init();
    const char* reason = "";

    FailsafeDecision decision;
    decision.observedReasons = FailsafeSensorInvalid | FailsafeRcLoss;
    TEST_ASSERT_FALSE(m.forceArm(false, decision, &reason));
    TEST_ASSERT_FALSE(m.isArmed());
    TEST_ASSERT_TRUE(m.forceArm(true, decision, &reason));
    TEST_ASSERT_TRUE(m.isArmed());
    TEST_ASSERT_EQUAL_STRING("BENCH_FORCE_ARM active", reason);
}

void test_controller_rejects_force_if_a_critical_reason_was_incorrectly_masked() {
    FlightModeController m;
    m.init();
    FailsafeDecision decision;
    for (auto reason : {FailsafeTiming, FailsafeBatteryCritical, FailsafeActuator, FailsafeWatchdog}) {
        decision.observedReasons = reason;
        TEST_ASSERT_FALSE(m.forceArm(true, decision, nullptr));
        TEST_ASSERT_FALSE(m.isArmed());
    }
    decision.observedReasons = FailsafeRcLoss;
    decision.reasons = FailsafeRcLoss;
    decision.active = true;
    TEST_ASSERT_FALSE(m.forceArm(true, decision, nullptr));
    TEST_ASSERT_FALSE(m.isArmed());
}

void test_rc_gestures_are_ignored_when_rc_is_disabled() {
    FlightModeController m;
    m.init();
    const char* reason = "";

    TEST_ASSERT_TRUE(m.requestArm(true, false, 1000, &reason));
    TEST_ASSERT_TRUE(m.isArmed());

    setMockMillis(100);
    m.update(1000, 1000, false, true, false);
    setMockMillis(100 + ARM_HOLD_MS + 1);
    m.update(1000, 1000, false, true, false);

    TEST_ASSERT_TRUE(m.isArmed());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_flight_mode_controller_starts_disarmed);
    RUN_TEST(test_flight_mode_controller_arms_after_hold);
    RUN_TEST(test_flight_mode_controller_failsafe_disarms);
    RUN_TEST(test_boot_requires_low_throttle_and_centered_physical_rudder_before_arm_gesture);
    RUN_TEST(test_disarm_does_not_reuse_a_cached_center_sample);
    RUN_TEST(test_flight_mode_controller_blocks_arm_when_preflight_fails);
    RUN_TEST(test_flight_mode_controller_reports_ready_reason_after_preflight_recovers);
    RUN_TEST(test_flight_mode_controller_recovers_from_failsafe_to_ready);
    RUN_TEST(test_flight_mode_controller_force_arm_bypasses_preflight_for_bench);
    RUN_TEST(test_controller_rejects_force_if_a_critical_reason_was_incorrectly_masked);
    RUN_TEST(test_rc_gestures_are_ignored_when_rc_is_disabled);
    return UNITY_END();
}
