#include <unity.h>

#include "core/safety/WatchdogGate.h"

#include "../../src/core/safety/WatchdogGate.cpp"

void test_watchdog_gate_feeds_when_flight_loop_is_healthy() {
    WatchdogDecision decision = WatchdogGate::evaluate(
        10000,
        9000,
        true,
        true,
        20000
    );

    TEST_ASSERT_TRUE(decision.shouldFeed);
    TEST_ASSERT_EQUAL_STRING("flight loop healthy", decision.reason);
    TEST_ASSERT_EQUAL_UINT32(1000, decision.heartbeatAgeUs);
}

void test_watchdog_gate_blocks_when_heartbeat_is_stale() {
    WatchdogDecision decision = WatchdogGate::evaluate(
        50000,
        10000,
        true,
        true,
        20000
    );

    TEST_ASSERT_FALSE(decision.shouldFeed);
    TEST_ASSERT_EQUAL_STRING("flight loop heartbeat stale", decision.reason);
}

void test_watchdog_gate_feeds_with_timing_warning() {
    WatchdogDecision decision = WatchdogGate::evaluate(
        10000,
        9000,
        true,
        false,
        20000
    );

    TEST_ASSERT_TRUE(decision.shouldFeed);
    TEST_ASSERT_EQUAL_STRING("flight loop timing warning", decision.reason);
}

void test_watchdog_gate_blocks_when_flight_loop_not_running() {
    WatchdogDecision decision = WatchdogGate::evaluate(
        10000,
        9000,
        false,
        true,
        20000
    );

    TEST_ASSERT_FALSE(decision.shouldFeed);
    TEST_ASSERT_EQUAL_STRING("flight loop not running", decision.reason);
}

void test_watchdog_handles_micros_wrap_without_a_false_trip() {
    const WatchdogDecision before = WatchdogGate::evaluate(19, UINT32_MAX - 80, true, true, 20000);
    TEST_ASSERT_TRUE(before.shouldFeed);
    TEST_ASSERT_EQUAL_UINT32(100, before.heartbeatAgeUs);
    TEST_ASSERT_TRUE(WatchdogGate::evaluate(10, 0, true, true, 20000).shouldFeed);
    TEST_ASSERT_FALSE(WatchdogGate::evaluate(10, 0, false, true, 20000).shouldFeed);
    TEST_ASSERT_FALSE(WatchdogGate::evaluate(20000, 0, true, true, 20000).shouldFeed);
    TEST_ASSERT_FALSE(WatchdogGate::evaluate(19999, UINT32_MAX, true, true, 20000).shouldFeed);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_watchdog_handles_micros_wrap_without_a_false_trip);
    RUN_TEST(test_watchdog_gate_feeds_when_flight_loop_is_healthy);
    RUN_TEST(test_watchdog_gate_blocks_when_heartbeat_is_stale);
    RUN_TEST(test_watchdog_gate_feeds_with_timing_warning);
    RUN_TEST(test_watchdog_gate_blocks_when_flight_loop_not_running);
    return UNITY_END();
}
