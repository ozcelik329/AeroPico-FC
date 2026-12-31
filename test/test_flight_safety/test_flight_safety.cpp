#include <unity.h>

// Simulate inputs, clock and hardware registers. Exercise the actual SBUS mapping,
// RC timeout, estimator, arming logic, failsafe policy and published data.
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

void setUp() {
    systemEventBus.reset();
    systemBlackboard = {};
    setMockMillis(100);
    setMockMicros(100000);
    // The mock hardware timer survives across tests, but its clock has just reset.
    if (mockTimer) mockTimer(nullptr);
}

void tearDown() {}

namespace {
constexpr uint16_t SBUS_LOW = 172;
constexpr uint16_t SBUS_CENTER = 992;
constexpr uint16_t SBUS_HIGH = 1811;

struct TestReceiver : ISbusBackend {
    SbusFrameView frame = {};
    bool connected = true;
    bool started = false;
    void begin() override {
        started = true;
        for (auto& ch : frame.channels) ch = SBUS_CENTER;
        frame.channels[RC_THROTTLE_CHANNEL] = SBUS_LOW;
        frame.channels[RC_MODE_CHANNEL] = SBUS_LOW;
    }
    bool readFrame(SbusFrameView& out) override {
        if (!connected) return false;
        out = frame;
        return true;
    }
};

struct TestImu : IImuDriver {
    SensorBuffer sample = {};
    void init() override {
        sample.az = 1.0f;
        sample.tempC = 25.0f;
        sample.health = SensorHealth::Ok;
        sample.qualityScore = 100;
        sample.valid = true;
    }
    void update() override { sample.timestamp = micros(); }
    SensorBuffer getLatest() override { return sample; }
    bool isImuAvailable() const override { return true; }
    bool isDmaOk() const override { return false; }
    bool runBootCalibration() override { return true; }
};

struct Rig {
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    FlightManager flight;
    char reason[80] = {};
    uint32_t lastPreflightMs = millis();
    bool pollPreflight = true;

    Rig() {
        flight.init(&imu, &receiver);
        flight.setPreflightArmAllowed(true);
        tick();
    }
    void tick(uint32_t elapsedMs = 5) {
        setMockMillis(millis() + elapsedMs);
        setMockMicros(micros() + elapsedMs * 1000u);
        flight.update();
        // Model the preflight task at its real 20 Hz cadence. The safety
        // tests can suspend this task independently of sensor/RC updates.
        if (pollPreflight && (uint32_t)(millis() - lastPreflightMs) >= 50u) {
            lastPreflightMs = millis();
            flight.setPreflightArmAllowed(imu.sample.valid && receiver.isValid());
        }
    }
    // Keep the IMU active during long RC holds and receiver timeouts.
    void runFor(uint32_t ms) {
        while (ms >= 5u) {
            tick();
            ms -= 5u;
        }
        if (ms) tick(ms);
    }
    void holdRudder(uint16_t sbusValue) {
        sbus.frame.channels[RC_YAW_CHANNEL] = sbusValue;
        for (unsigned ms = 0; ms <= ARM_HOLD_MS; ms += 10) tick(10);
    }
    bool command(bool arm, bool force = false) {
        return flight.requestArmFromMavlink(arm, force, reason, sizeof(reason));
    }
};
} // namespace

void test_preflight_and_throttle_interlocks_then_normal_disarm() {
    Rig r;
    r.flight.setPreflightArmAllowed(false);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED PREFLIGHT MASK=0x1000", r.reason);
    r.flight.setPreflightArmAllowed(true);
    r.sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_HIGH;
    r.tick();
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED THROTTLE_HIGH MASK=0x4000", r.reason);
    r.sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_LOW;
    r.tick();
    TEST_ASSERT_TRUE(r.command(true));
    TEST_ASSERT_TRUE(r.flight.isArmed());
    TEST_ASSERT_TRUE(r.command(false));
    TEST_ASSERT_FALSE(r.flight.isArmed());
}

void test_sbus_failsafe_disarms_publishes_safe_channels_and_stays_disarmed_on_recovery() {
    Rig r;
    TEST_ASSERT_TRUE(r.command(true));
    r.sbus.frame.channels[RC_ROLL_CHANNEL] = SBUS_LOW;
    r.sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_HIGH;
    r.tick();
    FlightData data = {};
    TEST_ASSERT_TRUE(r.flight.consumeLatest(data));
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, data.throttle);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.aileron);

    r.sbus.frame.failsafe = true;
    r.tick();
    TEST_ASSERT_FALSE(r.flight.isArmed());
    TEST_ASSERT_EQUAL_UINT16(FailsafeRcLoss, r.flight.latestFailsafeReasons());
    TEST_ASSERT_TRUE(r.flight.consumeLatest(data));
    TEST_ASSERT_TRUE(data.failsafe);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.throttle);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, data.aileron);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, data.elevator);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, data.rudder);
    TEST_ASSERT_FALSE(r.command(true));

    r.sbus.frame.failsafe = false;
    r.tick();
    TEST_ASSERT_EQUAL_UINT16(FailsafeNone, r.flight.latestFailsafeReasons());
    TEST_ASSERT_FALSE(r.flight.isArmed());
}

void test_timeout_disarms_even_without_protocol_failsafe_bit() {
    Rig r;
    TEST_ASSERT_TRUE(r.command(true));
    r.sbus.connected = false;
    r.runFor(FAILSAFE_TIMEOUT_MS - 1);
    TEST_ASSERT_TRUE(r.flight.isArmed());
    r.tick(2);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    TEST_ASSERT_EQUAL_UINT16(FailsafeRcLoss, r.flight.latestFailsafeReasons());
}

void test_command_checks_new_rc_fault_before_next_state_publish() {
    Rig r;
    r.sbus.frame.failsafe = true;
    r.flight.updateRc();
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_UINT16(FailsafeRcLoss, r.flight.latestFailsafeReasons());
}

void test_physical_arm_and_disarm_gestures_require_a_hold() {
    Rig r;
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_HIGH;
    r.tick();
    r.runFor(ARM_HOLD_MS - 1);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.tick();
    TEST_ASSERT_TRUE(r.flight.isArmed());
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_LOW;
    r.tick();
    TEST_ASSERT_TRUE(r.flight.isArmed());
    r.runFor(ARM_HOLD_MS);
    TEST_ASSERT_FALSE(r.flight.isArmed());
}

void test_cached_rc_cannot_finish_arm_gesture_or_refresh_arm_command() {
    Rig r;
    r.receiver.setFailsafeTimeoutMs(5000);
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_HIGH;
    r.tick();
    for (int i = 0; i < 90; ++i) r.tick(10);
    r.sbus.connected = false;
    for (int i = 0; i < 120; ++i) {
        r.tick(10);
        TEST_ASSERT_FALSE(r.flight.isArmed());
    }
    TEST_ASSERT_TRUE(r.receiver.isValid()); // Configured receiver timeout is longer.
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED STALE_DATA MASK=0x0100", r.reason);
    r.sbus.connected = true;
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_CENTER;
    r.tick();
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_TRUE(r.flight.isArmed());
}

void test_link_recovery_requires_a_new_arm_gesture() {
    Rig r;
    TEST_ASSERT_TRUE(r.command(true));
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_HIGH;
    r.tick();
    r.sbus.connected = false;
    for (int i = 0; i < 110; ++i) r.tick();
    TEST_ASSERT_TRUE(r.receiver.isFailsafe());
    TEST_ASSERT_FALSE(r.flight.isArmed());

    r.flight.setPreflightArmAllowed(false);
    r.sbus.connected = true;
    r.tick();
    r.flight.setPreflightArmAllowed(true);
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_CENTER;
    r.tick();
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_TRUE(r.flight.isArmed());

    // An in-band SBUS failsafe must latch the same protection as silence.
    r.sbus.frame.failsafe = true;
    r.tick();
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.sbus.frame.failsafe = false;
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_FALSE(r.flight.isArmed());
}

void test_held_rudder_cannot_undo_mavlink_disarm_or_bench_jumper_removal() {
    Rig r;
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_TRUE(r.flight.isArmed());
    TEST_ASSERT_TRUE(r.command(false, true));
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_FALSE(r.flight.isArmed());

    r.flight.setBenchForceArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true, true));
    r.tick();
    r.flight.setBenchForceArmAllowed(false);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_FALSE(r.flight.isArmed());
}

void test_override_cannot_arm_via_gesture_or_normal_command() {
    Rig r;
    for (unsigned i = 0; i < 6; ++i) {
        r.flight.setRCOverride(PWM_NEUTRAL, PWM_NEUTRAL, PWM_MIN, PWM_MAX);
        r.runFor(250);
        TEST_ASSERT_FALSE(r.flight.isArmed());
    }
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED RC_OVERRIDE MASK=0x0400", r.reason);
    r.flight.clearRCOverride();
    r.tick();
    TEST_ASSERT_TRUE(r.command(true));
}

void test_override_pending_before_next_rc_update_cannot_be_armed() {
    Rig r;
    r.flight.setRCOverride(PWM_NEUTRAL, PWM_NEUTRAL, PWM_MAX, PWM_NEUTRAL);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_FALSE(r.flight.isArmed());
}

void test_authorized_bench_session_keeps_throttle_at_idle() {
    Rig r;
    r.flight.setBenchForceArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true, true));
    r.sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_HIGH;
    r.tick();
    FlightData data = {};
    TEST_ASSERT_TRUE(r.flight.consumeLatest(data));
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.throttle);
}

void test_removing_bench_jumper_disarms_with_a_healthy_receiver() {
    Rig r;
    r.flight.setBenchForceArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true, true));
    r.tick();
    TEST_ASSERT_TRUE(r.flight.isArmed());
    r.flight.setBenchForceArmAllowed(false);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.tick();
    TEST_ASSERT_FALSE(r.flight.isArmed());
    TEST_ASSERT_FALSE(r.command(true, true));
}

void test_bench_and_normal_sessions_require_disarm_before_switching() {
    Rig r;
    r.flight.setBenchForceArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true, true));
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_TRUE(r.command(false));
    TEST_ASSERT_TRUE(r.command(true));
    TEST_ASSERT_FALSE(r.command(true, true));
    TEST_ASSERT_TRUE(r.command(false));
}

void test_disabled_receiver_cannot_command_any_axis() {
    Rig r;
    r.flight.setRcRequired(false);
    r.sbus.frame.channels[RC_ROLL_CHANNEL] = SBUS_HIGH;
    r.sbus.frame.channels[RC_PITCH_CHANNEL] = SBUS_LOW;
    r.sbus.frame.channels[RC_YAW_CHANNEL] = SBUS_HIGH;
    r.sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_HIGH;
    r.sbus.frame.channels[RC_MODE_CHANNEL] = SBUS_HIGH;
    r.tick();
    FlightData data = {};
    TEST_ASSERT_TRUE(r.flight.consumeLatest(data));
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.throttle);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, data.aileron);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, data.elevator);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, data.rudder);
    TEST_ASSERT_EQUAL((int)ControlMode::Manual, (int)data.controlMode);
}

void test_disabled_receiver_blocks_normal_arm_but_preserves_authorized_idle_bench() {
    Rig r;
    r.flight.setRcRequired(false);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED RC_DISABLED MASK=0x0080", r.reason);
    r.sbus.connected = false;
    r.runFor(FAILSAFE_TIMEOUT_MS + 1);
    TEST_ASSERT_TRUE(r.receiver.isFailsafe());
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_FALSE(r.command(true, true));

    r.flight.setBenchForceArmAllowed(true);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_TRUE(r.command(true, true));
    r.tick();
    FlightData data = {};
    TEST_ASSERT_TRUE(r.flight.consumeLatest(data));
    TEST_ASSERT_TRUE(data.armed);
    TEST_ASSERT_TRUE(data.benchSession);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.throttle);
    TEST_ASSERT_TRUE(r.command(false));
}

void test_imu_stale_stops_control_with_healthy_receiver() {
    Rig r;
    TEST_ASSERT_TRUE(r.command(true));
    r.imu.sample.health = SensorHealth::Stale;
    r.imu.sample.valid = false;
    r.tick();
    TEST_ASSERT_FALSE(r.flight.isArmed());
    TEST_ASSERT_BITS_HIGH(FailsafeSensorInvalid, r.flight.latestFailsafeReasons());
    TEST_ASSERT_BITS_LOW(FailsafeRcLoss, r.flight.latestFailsafeReasons());
}

void test_bench_authorization_cannot_bypass_hardware_faults() {
    Rig r;
    TEST_ASSERT_FALSE(r.command(true, true));
    r.flight.setBenchForceArmAllowed(true);
    r.flight.setSystemFaults(true, true, true);
    TEST_ASSERT_FALSE(r.command(true, true));
    TEST_ASSERT_EQUAL_UINT16(FailsafeTiming | FailsafeBatteryCritical | FailsafeActuator,
                             r.flight.latestFailsafeReasons());
}

void test_expired_preflight_blocks_commands_and_gestures_despite_fresh_imu_and_rc() {
    Rig r;
    r.pollPreflight = false;
    r.flight.setBenchForceArmAllowed(true);
    r.runFor(ARM_PREFLIGHT_MAX_AGE_MS);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED PREFLIGHT_STALE MASK=0x8000", r.reason);
    TEST_ASSERT_FALSE(r.command(true, true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED PREFLIGHT_STALE MASK=0x8000", r.reason);
    r.holdRudder(SBUS_HIGH);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    r.flight.setPreflightArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true));
    // A blocked scheduler must never lock out a DISARM request.
    r.runFor(ARM_PREFLIGHT_MAX_AGE_MS);
    TEST_ASSERT_TRUE(r.command(false, true));
}

void test_rc_setup_transition_revokes_old_arm_permission_and_stops_output() {
    Rig r;
    TEST_ASSERT_TRUE(r.command(true));
    const auto before = r.flight.armSequence();
    r.flight.setRcRequired(false);
    TEST_ASSERT_FALSE(r.flight.isArmed());
    TEST_ASSERT_EQUAL_UINT32(before + 1u, r.flight.armSequence());
    r.flight.setRcRequired(true);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED PREFLIGHT MASK=0x1000", r.reason);
    r.flight.setPreflightArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true));
}

void test_stopped_imu_publisher_disarms_even_with_cached_ok_bit() {
    Rig r;
    TEST_ASSERT_TRUE(r.command(true));
    setMockMicros(micros() + SENSOR_STALE_TIMEOUT_US);
    r.flight.updateRc();
    r.flight.publishState();
    FlightData data = {};
    TEST_ASSERT_TRUE(r.flight.peekLatest(data));
    TEST_ASSERT_FALSE(data.armed);
    TEST_ASSERT_TRUE(data.failsafe);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.throttle);
    TEST_ASSERT_EQUAL_UINT16(FailsafeSensorInvalid, r.flight.latestFailsafeReasons());
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED STALE_DATA MASK=0x0102", r.reason);
}

void test_hard_faults_block_normal_and_force_and_end_running_bench_session() {
    for (const auto reason : {FailsafeTiming, FailsafeBatteryCritical, FailsafeActuator, FailsafeWatchdog}) {
        Rig r;
        r.flight.setBenchForceArmAllowed(true);
        TEST_ASSERT_TRUE(r.command(true, true));
        r.flight.setSystemFaults(reason == FailsafeTiming, reason == FailsafeBatteryCritical,
                                 reason == FailsafeActuator, reason == FailsafeWatchdog);
        r.tick();
        FlightData data = {};
        TEST_ASSERT_TRUE(r.flight.peekLatest(data));
        TEST_ASSERT_TRUE(data.failsafe);
        TEST_ASSERT_FALSE(data.armed);
        TEST_ASSERT_FALSE(data.benchSession);
        TEST_ASSERT_EQUAL_UINT16(PWM_MIN, data.throttle);
        TEST_ASSERT_EQUAL_UINT16(reason, r.flight.latestFailsafeReasons());
        TEST_ASSERT_FALSE(r.command(true));
        TEST_ASSERT_FALSE(r.command(true, true));
        if (reason == FailsafeWatchdog)
            TEST_ASSERT_EQUAL_STRING("ARM_DENIED WATCHDOG MASK=0x0040", r.reason);
        r.flight.setSystemFaults(false, false, false, false);
        r.tick();
        TEST_ASSERT_FALSE(r.flight.isArmed());
    }
}

void test_arm_refresh_can_cancel_jumper_or_report_new_watchdog_failure() {
    Rig r;
    static FlightManager* target;
    target = &r.flight;
    r.flight.setBenchForceArmAllowed(true);
    TEST_ASSERT_TRUE(r.command(true, true));
    r.flight.setArmRefreshHandler([] { target->setBenchForceArmAllowed(false); });
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_FALSE(r.flight.isArmed());
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED DISARM_FIRST MASK=0x0200", r.reason);
    TEST_ASSERT_FALSE(r.command(true, true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED BENCH_JUMPER MASK=0x0800", r.reason);
    r.flight.setArmRefreshHandler([] {
        target->setBenchForceArmAllowed(true);
        target->setSystemFaults(false, false, false, true);
    });
    TEST_ASSERT_FALSE(r.command(true, true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED WATCHDOG MASK=0x0040", r.reason);
    TEST_ASSERT_TRUE(r.command(false, true));
    target = nullptr;
}

void test_preflight_expiry_survives_millis_wrap() {
    setMockMillis(UINT32_MAX - 80u);
    Rig r;
    r.pollPreflight = false;
    r.runFor(100u);
    TEST_ASSERT_TRUE(r.command(true));
    TEST_ASSERT_TRUE(r.command(false));
    r.runFor(50u);
    TEST_ASSERT_FALSE(r.command(true));
    TEST_ASSERT_EQUAL_STRING("ARM_DENIED PREFLIGHT_STALE MASK=0x8000", r.reason);
}

void test_receiver_starts_only_after_deferred_sensor_boot() {
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    FlightManager fc;
    fc.init();
    fc.attachSensorDriver(&imu);
    fc.applyRcMapping({1, 0, 2, 3, 4});
    setMockMicros(1800000);
    setMockMillis(1800);
    fc.update();
    TEST_ASSERT_FALSE(sbus.started);
    TEST_ASSERT_FALSE(receiver.isValid());
    fc.attachRcDriver(&receiver);
    TEST_ASSERT_TRUE(sbus.started);
    TEST_ASSERT_FALSE(receiver.isValid());
    sbus.frame.channels[1] = SBUS_HIGH;
    fc.update();
    TEST_ASSERT_TRUE(receiver.isValid());
    FlightData data = {};
    TEST_ASSERT_TRUE(fc.consumeLatest(data));
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, data.aileron);
    TEST_ASSERT_FALSE(data.armed);
}

void test_complete_control_path_from_sbus_to_pwm_and_stale_data_guard() {
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    char reason[80] = {};
    flightManager.init(&imu, &receiver);
    flightManager.setPreflightArmAllowed(true);
    flightManager.update();
    RP2350PWM::configurePins({16, 17, 18, 19}, true);
    mockAcceptTimer = true;
    SystemTimer::init();
    TEST_ASSERT_TRUE(SystemTimer::outputsReady());
    auto step = [](uint32_t elapsedUs, bool publish) {
        setMockMicros(micros() + elapsedUs);
        setMockMillis(micros() / 1000u);
        if (publish) flightManager.update();
        runControlStep();
        mockTimer(nullptr);
    };
    auto safe = [] {
        TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, mockSlices[0].levels[0]);
        TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, mockSlices[0].levels[1]);
        TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, mockSlices[1].levels[0]);
        TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[1].levels[1]);
    };
    step(2000, true);
    safe();
    TEST_ASSERT_TRUE(SystemTimer::requestServoTest(1, 1600, 100));
    for (int i = 0; i < 49; ++i) {
        step(2000, true);
        TEST_ASSERT_EQUAL_UINT16(1600, mockSlices[0].levels[0]);
        TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[1].levels[1]);
    }
    step(2000, true);
    safe();
    TEST_ASSERT_FALSE(SystemTimer::servoTestActive());
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(true, false, reason, sizeof(reason)));
    TEST_ASSERT_FALSE(SystemTimer::requestServoTest(1, 1650, 100));
    sbus.frame.channels[RC_ROLL_CHANNEL] = SBUS_HIGH;
    sbus.frame.channels[RC_PITCH_CHANNEL] = SBUS_LOW;
    sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_HIGH;
    step(2000, false); // no armed publication yet
    safe();
    step(3000, true);
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, mockSlices[0].levels[0]);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[0].levels[1]);
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, mockSlices[1].levels[1]);
    for (int i = 0; i < 10; ++i) step(2000, false);
    safe();
    step(2000, true);
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, mockSlices[0].levels[0]);
    sbus.frame.failsafe = true;
    flightManager.update();
    TEST_ASSERT_FALSE(flightManager.isArmed());
    safe(); // No further control tick or PWM interrupt needed to clear the compare registers.
    mockTimer(nullptr);
    safe();
    sbus.frame.failsafe = false;
    step(2000, true);
    safe();
}

void test_disarm_clears_live_queued_and_inflight_pwm_then_recovers() {
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    char reason[80] = {};
    flightManager.init(&imu, &receiver);
    flightManager.setPreflightArmAllowed(true);
    flightManager.update();
    RP2350PWM::configurePins({16, 17, 18, 19}, true);
    mockAcceptTimer = true;
    SystemTimer::init();
    TEST_ASSERT_TRUE(SystemTimer::outputsReady());
    auto publish = [&](uint16_t throttle) {
        sbus.frame.channels[RC_THROTTLE_CHANNEL] = throttle;
        setMockMicros(micros() + 5000u);
        setMockMillis(micros() / 1000u);
        flightManager.update();
    };
    auto safe = [] {
        TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[1].levels[1]);
        TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, mockSlices[0].levels[0]);
    };
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(true, false, reason, sizeof(reason)));
    sbus.frame.channels[RC_ROLL_CHANNEL] = SBUS_HIGH;
    publish(SBUS_HIGH);
    runControlStep();
    mockTimer(nullptr);
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, mockSlices[1].levels[1]);
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, mockSlices[0].levels[0]);
    FlightData inFlight = {};
    TEST_ASSERT_TRUE(flightManager.peekLatest(inFlight));
    runControlStep(); // Another full-throttle command pending in the mailbox.
    flightManager.setSystemFaults(false, true, false);
    flightManager.publishState();
    TEST_ASSERT_FALSE(flightManager.isArmed());
    safe();
    mockTimer(nullptr);
    safe();
    flightManager.setSystemFaults(false, false, false);
    publish(SBUS_LOW);
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(true, false, reason, sizeof(reason)));
    // Resume a mixer call interrupted after its final arm check in the old session.
    controlLoop.mixAndWrite(inFlight, {});
    mockTimer(nullptr);
    safe();
    publish(SBUS_HIGH);
    runControlStep();
    mockTimer(nullptr);
    TEST_ASSERT_EQUAL_UINT16(PWM_MAX, mockSlices[1].levels[1]);
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(false, true, reason, sizeof(reason)));
    safe();
    mockTimer(nullptr); // No fresh control step. The IRQ still holds the last high command.
    safe();
}

void test_stabilize_roll_direction_sample_hold_and_mode_reset() {
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    char reason[80] = {};
    flightManager.init(&imu, &receiver);
    flightManager.setPreflightArmAllowed(true);
    flightManager.update();
    RP2350PWM::configurePins({16, 17, 18, 19}, true);
    mockAcceptTimer = true;
    SystemTimer::init();
    TEST_ASSERT_TRUE(SystemTimer::outputsReady());
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(true, false, reason, sizeof(reason)));
    flightManager.update();
    FlightData frame = {};
    TEST_ASSERT_TRUE(flightManager.peekLatest(frame));
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, frame.aileron);

    // Inject post-estimator samples. Run the real control task, PID pair,
    // mixer and PWM service, with only time and the PWM registers simulated.
    auto tick = [&](uint32_t elapsedUs, bool fresh) {
        setMockMicros(micros() + elapsedUs);
        setMockMillis(micros() / 1000u);
        if (fresh) frame.timestamp = micros();
        frame.publishedUs = micros();
        systemBlackboard.telemetry.publish(frame);
        runControlStep();
        mockTimer(nullptr);
        return mockSlices[0].levels[0];
    };
    frame.controlMode = ControlMode::Stabilize;
    frame.roll = 30.0f;
    frame.gyroX = 0.0f;
    const auto rightBank = tick(5000, true);
    TEST_ASSERT_TRUE(rightBank < PWM_NEUTRAL);
    TEST_ASSERT_UINT16_WITHIN(1, 1494, rightBank);

    // A rate step makes a repeated derivative calculation visible in the PWM.
    frame.gyroX = 10.0f;
    const auto rateStep = tick(5000, true);
    TEST_ASSERT_TRUE(rateStep < rightBank);
    TEST_ASSERT_EQUAL_UINT16(rateStep, tick(2000, false));
    for (unsigned age = 4000; age < SENSOR_STALE_TIMEOUT_US; age += 2000) {
        TEST_ASSERT_EQUAL_UINT16(rateStep, tick(2000, false));
    }
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, tick(2000, false));

    frame.roll = -30.0f;
    frame.gyroX = 0.0f;
    const auto leftBank = tick(5000, true);
    TEST_ASSERT_TRUE(leftBank > PWM_NEUTRAL);
    TEST_ASSERT_UINT16_WITHIN(1, 1506, leftBank);
    TEST_ASSERT_EQUAL_INT(2 * PWM_NEUTRAL, leftBank + rightBank);

    // Build a measurable integral with fixed test gains, then require a
    // clean first response when switching back from manual control.
    controlLoop.applyPidGains(2.0f, 0.0f, 0.0f, 0.1f, 0.5f, 0.01f);
    const auto initial = tick(5000, true);
    for (int i = 0; i < 199; ++i) tick(5000, true);
    TEST_ASSERT_TRUE(tick(5000, true) > initial + 20);
    frame.controlMode = ControlMode::Manual;
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, tick(5000, true));
    frame.controlMode = ControlMode::Stabilize;
    TEST_ASSERT_EQUAL_UINT16(initial, tick(5000, true));
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(false, false, reason, sizeof(reason)));
    runControlStep();
    mockTimer(nullptr);
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, mockSlices[0].levels[0]);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[1].levels[1]);
}

static void exerciseRapidRearm(bool republishOldSample) {
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    char reason[80] = {};
    flightManager.init(&imu, &receiver);
    sbus.frame.channels[RC_MODE_CHANNEL] = SBUS_HIGH;
    flightManager.setPreflightArmAllowed(true);
    flightManager.update();
    RP2350PWM::configurePins({16, 17, 18, 19}, true);
    mockAcceptTimer = true;
    SystemTimer::init();
    auto command = [&](bool arm) {
        return flightManager.requestArmFromMavlink(arm, false, reason, sizeof(reason));
    };
    auto step = [&](float gyroX, bool fresh) {
        setMockMicros(micros() + (fresh ? 5000u : 2000u));
        setMockMillis(micros() / 1000u);
        if (fresh) {
            imu.sample.gx = gyroX;
            flightManager.update();
        } else {
            flightManager.publishState();
        }
        runControlStep();
        mockTimer(nullptr);
        return mockSlices[0].levels[0];
    };
    TEST_ASSERT_TRUE(command(true));
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, step(0.0f, true));
    TEST_ASSERT_TRUE(step(30.0f, true) < PWM_NEUTRAL - 40);
    const uint32_t priorArm = flightManager.armSequence();

    // Both commands can arrive in one MAVLink read, with no control step between them.
    TEST_ASSERT_TRUE(command(false));
    TEST_ASSERT_TRUE(command(true));
    TEST_ASSERT_EQUAL_UINT32(priorArm + 2u, flightManager.armSequence());
    if (republishOldSample) {
        TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, step(0.0f, false));
        TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, step(0.0f, false));
        TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[1].levels[1]);
    }
    TEST_ASSERT_EQUAL_UINT16(PWM_NEUTRAL, step(0.0f, true));
    TEST_ASSERT_TRUE(step(30.0f, true) < PWM_NEUTRAL - 40);
    TEST_ASSERT_TRUE(command(false));
    runControlStep();
    mockTimer(nullptr);
}

void test_rapid_rearm_resets_the_previous_derivative() {
    exerciseRapidRearm(false);
}

void test_rapid_rearm_rejects_republished_previous_imu_sample() {
    exerciseRapidRearm(true);
}

void test_two_simulated_hours_of_level_input_across_micros_wrap() {
    // Accelerated deterministic time. No real-time or hardware claims.
    TestReceiver sbus;
    RXManager receiver{&sbus};
    TestImu imu;
    char reason[80] = {};
    flightManager.init(&imu, &receiver);
    flightManager.setPreflightArmAllowed(true);
    flightManager.update();
    RP2350PWM::configurePins({16, 17, 18, 19}, true);
    mockAcceptTimer = true;
    SystemTimer::init();
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(true, false, reason, sizeof(reason)));
    sbus.frame.channels[RC_THROTTLE_CHANNEL] = SBUS_CENTER;
    // 1 ms scheduler ticks. Hold level in alternating mode blocks. Mid
    // throttle makes a spurious return to idle observable in either mode.
    uint32_t receiverPhase = 0;
    uint32_t checked = 0;
    for (uint32_t ms = 0; ms < 7200000u; ++ms) {
        setMockMillis(100u + ms);
        setMockMicros((uint32_t)((100u + ms) * 1000u));
        sbus.frame.channels[RC_MODE_CHANNEL] = (ms / 60000u) % 2 ? SBUS_HIGH : SBUS_LOW;
        if (ms % 5 == 0) flightManager.updateSensors();
        if (receiverPhase < 150) flightManager.updateRc();
        receiverPhase = (receiverPhase + 150) % 1000;
        if (ms % 5 == 0) flightManager.publishState();
        if (ms % 2 == 0) {
            runControlStep();
            mockTimer(nullptr);
            if (!flightManager.isArmed() || mockSlices[1].levels[1] != PWM_NEUTRAL ||
                mockSlices[0].levels[0] != PWM_NEUTRAL || mockSlices[0].levels[1] != PWM_NEUTRAL ||
                mockSlices[1].levels[0] != PWM_NEUTRAL) {
                char failure[80];
                snprintf(failure, sizeof(failure), "Output discontinuity after %lu ms", (unsigned long)ms);
                TEST_FAIL_MESSAGE(failure);
            }
            ++checked;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(3600000u, checked);
    TEST_ASSERT_TRUE(flightManager.requestArmFromMavlink(false, true, reason, sizeof(reason)));
    runControlStep();
    mockTimer(nullptr);
    TEST_ASSERT_EQUAL_UINT16(PWM_MIN, mockSlices[1].levels[1]);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_preflight_and_throttle_interlocks_then_normal_disarm);
    RUN_TEST(test_sbus_failsafe_disarms_publishes_safe_channels_and_stays_disarmed_on_recovery);
    RUN_TEST(test_timeout_disarms_even_without_protocol_failsafe_bit);
    RUN_TEST(test_command_checks_new_rc_fault_before_next_state_publish);
    RUN_TEST(test_physical_arm_and_disarm_gestures_require_a_hold);
    RUN_TEST(test_cached_rc_cannot_finish_arm_gesture_or_refresh_arm_command);
    RUN_TEST(test_link_recovery_requires_a_new_arm_gesture);
    RUN_TEST(test_held_rudder_cannot_undo_mavlink_disarm_or_bench_jumper_removal);
    RUN_TEST(test_override_cannot_arm_via_gesture_or_normal_command);
    RUN_TEST(test_override_pending_before_next_rc_update_cannot_be_armed);
    RUN_TEST(test_authorized_bench_session_keeps_throttle_at_idle);
    RUN_TEST(test_removing_bench_jumper_disarms_with_a_healthy_receiver);
    RUN_TEST(test_bench_and_normal_sessions_require_disarm_before_switching);
    RUN_TEST(test_disabled_receiver_cannot_command_any_axis);
    RUN_TEST(test_disabled_receiver_blocks_normal_arm_but_preserves_authorized_idle_bench);
    RUN_TEST(test_imu_stale_stops_control_with_healthy_receiver);
    RUN_TEST(test_bench_authorization_cannot_bypass_hardware_faults);
    RUN_TEST(test_expired_preflight_blocks_commands_and_gestures_despite_fresh_imu_and_rc);
    RUN_TEST(test_rc_setup_transition_revokes_old_arm_permission_and_stops_output);
    RUN_TEST(test_stopped_imu_publisher_disarms_even_with_cached_ok_bit);
    RUN_TEST(test_hard_faults_block_normal_and_force_and_end_running_bench_session);
    RUN_TEST(test_arm_refresh_can_cancel_jumper_or_report_new_watchdog_failure);
    RUN_TEST(test_preflight_expiry_survives_millis_wrap);
    RUN_TEST(test_receiver_starts_only_after_deferred_sensor_boot);
    RUN_TEST(test_complete_control_path_from_sbus_to_pwm_and_stale_data_guard);
    RUN_TEST(test_disarm_clears_live_queued_and_inflight_pwm_then_recovers);
    RUN_TEST(test_stabilize_roll_direction_sample_hold_and_mode_reset);
    RUN_TEST(test_rapid_rearm_resets_the_previous_derivative);
    RUN_TEST(test_rapid_rearm_rejects_republished_previous_imu_sample);
    RUN_TEST(test_two_simulated_hours_of_level_input_across_micros_wrap);
    return UNITY_END();
}
