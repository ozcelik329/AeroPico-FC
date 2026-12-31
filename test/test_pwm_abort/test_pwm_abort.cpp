#include <unity.h>

#include "drivers/RX.cpp"
#include "estimators/BaroAltitudeEstimator.cpp"
#include "estimators/BaroVerticalKalman.cpp"
#include "estimators/ComplementaryEstimator.cpp"
#include "core/sensors/SensorFusion.cpp"
#include "core/sensors/SensorPipeline.cpp"
#include "core/rc/RCPipeline.cpp"
#include "core/data/SystemBlackboard.cpp"
#include "core/events/SystemEventBus.cpp"
#include "core/safety/FailsafeManager.cpp"
#include "core/control/AltitudeController.cpp"
#include "core/control/NavigationController.cpp"
#include "core/control/FlightModeController.cpp"
#include "core/control/ControlPipeline.cpp"
#include "core/flight/StatePublisher.cpp"
#include "core/flight/FlightManager.cpp"

#include "drivers/Output.cpp"
#include "hal/rp2350/RP2350_PWM.cpp"
#include "hal/rp2350/RP2350_Timer.cpp"
#include "hal/rp2350/RP2350_GPIO.cpp"
#include "core/control/PID.cpp"
#include "core/control/FixedWingMixer.cpp"
#include "core/control/ControlLoopExecutor.cpp"
#include "core/scheduling/TimingMonitor.cpp"
#include "core/scheduling/SystemTimer.cpp"
#include "core/control/FlightControlTask.cpp"

FlightManager flightManager;

namespace {
void tick(uint32_t gapUs = 2000) {
    setMockMicros(micros() + gapUs);
    runControlStep();
    mockTimer(nullptr);
}
void checkSafe() {
    TEST_ASSERT_EQUAL(PWM_NEUTRAL, mockSlices[0].levels[0]);
    TEST_ASSERT_EQUAL(PWM_NEUTRAL, mockSlices[0].levels[1]);
    TEST_ASSERT_EQUAL(PWM_NEUTRAL, mockSlices[1].levels[0]);
    TEST_ASSERT_EQUAL(PWM_MIN, mockSlices[1].levels[1]);
}
void test_disarmed_servo_abort_drops_pending_frames_and_rejects_overlap() {
    RP2350PWM::configurePins({16,17,18,19}, true);
    mockAcceptTimer = true;
    flightManager.init();
    SystemTimer::init();
    TEST_ASSERT_FALSE(flightManager.isArmed());
    TEST_ASSERT_TRUE(SystemTimer::requestServoTest(2, 1730, 1150));
    tick();
    TEST_ASSERT_EQUAL(1730, mockSlices[0].levels[1]);
    TEST_ASSERT_EQUAL(PWM_MIN, mockSlices[1].levels[1]);
    runControlStep(); // queued output to invalidate
    SystemTimer::cancelServoTest();
    checkSafe();
    mockTimer(nullptr);
    checkSafe();
    TEST_ASSERT_FALSE(SystemTimer::requestServoTest(1, 1800, 100));
    tick();
    checkSafe();
    TEST_ASSERT_FALSE(SystemTimer::servoTestActive());
    TEST_ASSERT_TRUE(SystemTimer::requestServoTest(3, 1300, 1500));
    tick();
    TEST_ASSERT_EQUAL(1300, mockSlices[1].levels[0]);
    tick(20000); // timer lost and task recovered
    checkSafe();
    tick();
    checkSafe();
    TEST_ASSERT_FALSE(SystemTimer::servoTestActive());

    TEST_ASSERT_TRUE(SystemTimer::requestServoTest(0, 1800, 500));
    tick();
    TEST_ASSERT_EQUAL(1800, mockSlices[0].levels[0]);
    TEST_ASSERT_EQUAL(1800, mockSlices[0].levels[1]);
    TEST_ASSERT_EQUAL(1800, mockSlices[1].levels[0]);
    TEST_ASSERT_EQUAL(PWM_MIN, mockSlices[1].levels[1]);
    FlightControlTask::beginTiming(SystemTimer::PHASE_TOTAL);
    setMockMicros(micros() + SystemTimer::PHASE_TOTAL_BUDGET_US + 1);
    FlightControlTask::endTiming(SystemTimer::PHASE_TOTAL);
    tick();
    checkSafe();
    TEST_ASSERT_FALSE(SystemTimer::servoTestActive());
    TEST_ASSERT_FALSE(SystemTimer::requestServoTest(2, 1700, 100));
}
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_disarmed_servo_abort_drops_pending_frames_and_rejects_overlap);
    return UNITY_END();
}
