#include "FlightControlTask.h"
#include "ControlLoopExecutor.h"
#include "ServoTest.h"
#include <cmath>
#include "../flight/FlightManager.h"
#include "../data/SeqlockTopic.h"
#include "../scheduling/TimingMonitor.h"
#include "board/Config.h"
#include "../../def.h"
#include "../../hal/rp2350/RP2350_GPIO.h"
#include "../../hal/rp2350/RP2350_PWM.h"
#include "../../hal/rp2350/RP2350_Timer.h"
#include <FreeRTOS.h>
#include <task.h>

static TimingMonitor timingMonitor;
static RP2350GPIO gpioBackend;
static RP2350PWM pwmOutput;
static RP2350Timer timerBackend;
static ControlLoopExecutor controlLoop;
static volatile bool timingWindowResetRequested = false;

struct PendingPidGains {
    float angleP;
    float angleI;
    float angleD;
    float rateP;
    float rateI;
    float rateD;
};

static SeqlockTopic<PendingPidGains> pendingPidGains;
static SeqlockTopic<MixerSettings> pendingMixerSettings;
static ServoTest servoTest;

static void applyPendingControlSettings() {
    static uint32_t appliedPidSeq = 0;
    static uint32_t appliedMixerSeq = 0;
    PendingPidGains gains;
    MixerSettings settings;
    if (pendingPidGains.sequence() != appliedPidSeq && pendingPidGains.read(gains, &appliedPidSeq)) {
        controlLoop.applyPidGains(gains.angleP, gains.angleI, gains.angleD,
                                  gains.rateP, gains.rateI, gains.rateD);
    }
    if (pendingMixerSettings.sequence() != appliedMixerSeq &&
        pendingMixerSettings.read(settings, &appliedMixerSeq)) {
        controlLoop.applyMixerSettings(settings);
    }
}

void FlightControlTask::initTimingMeasurements() {
    timingMonitor.init(&timerBackend, &gpioBackend);

    gpioBackend.configure(PIN_DEBUG_CONSUME, HALGpioMode::Output);
    gpioBackend.write(PIN_DEBUG_CONSUME, false);

    gpioBackend.configure(PIN_DEBUG_PID, HALGpioMode::Output);
    gpioBackend.write(PIN_DEBUG_PID, false);

    gpioBackend.configure(PIN_DEBUG_MIXER, HALGpioMode::Output);
    gpioBackend.write(PIN_DEBUG_MIXER, false);
}

void FlightControlTask::beginTiming(SystemTimer::LoopPhase phase) {
    timingMonitor.begin(phase);
    switch (phase) {
        case SystemTimer::PHASE_CONSUME:
            gpioBackend.write(PIN_DEBUG_CONSUME, true);
            break;
        case SystemTimer::PHASE_PID:
            gpioBackend.write(PIN_DEBUG_PID, true);
            break;
        case SystemTimer::PHASE_MIXER:
            gpioBackend.write(PIN_DEBUG_MIXER, true);
            break;
        default:
            break;
    }
}

void FlightControlTask::endTiming(SystemTimer::LoopPhase phase) {
    switch (phase) {
        case SystemTimer::PHASE_CONSUME:
            timingMonitor.end(phase, SystemTimer::PHASE_CONSUME_BUDGET_US, PIN_DEBUG_CONSUME);
            break;
        case SystemTimer::PHASE_PID:
            timingMonitor.end(phase, SystemTimer::PHASE_PID_BUDGET_US, PIN_DEBUG_PID);
            break;
        case SystemTimer::PHASE_MIXER:
            timingMonitor.end(phase, SystemTimer::PHASE_MIXER_BUDGET_US, PIN_DEBUG_MIXER);
            break;
        case SystemTimer::PHASE_TOTAL:
            timingMonitor.end(phase, SystemTimer::PHASE_TOTAL_BUDGET_US);
            break;
        default:
            break;
    }
}

bool FlightControlTask::checkTimingBudgets() {
    return timingMonitor.checkBudgets();
}

TimingBudgetStatus FlightControlTask::getTimingBudgetStatus() {
    return timingMonitor.getStatus();
}

void FlightControlTask::requestTimingWindowReset() {
    __atomic_store_n(&timingWindowResetRequested, true, __ATOMIC_RELEASE);
}

bool FlightControlTask::outputsReady() {
    return controlLoop.outputsReady();
}

bool FlightControlTask::requestServoTest(uint8_t surface, uint16_t pulseUs, uint16_t durationMs) {
    return !flightManager.isArmed() && controlLoop.outputsReady() && checkTimingBudgets() &&
           servoTest.request(surface, pulseUs, durationMs, micros());
}

void FlightControlTask::cancelServoTest() {
    if (!servoTest.active()) return;
    servoTest.cancel();
    // Also invalidate any frame sampled just before the cancellation.
    RP2350PWM::invalidate();
}

bool FlightControlTask::servoTestActive() {
    return servoTest.active();
}

void FlightControlTask::applyPidGains(float angleP, float angleI, float angleD,
                                      float rateP, float rateI, float rateD) {
    pendingPidGains.publish({angleP, angleI, angleD, rateP, rateI, rateD});
}

void FlightControlTask::applyMixerSettings(const MixerSettings& settings) {
    pendingMixerSettings.publish(settings);
}

void FlightControlTask::init() {
    flightManager.setDisarmHandler(RP2350PWM::invalidate);
    controlLoop.init(&pwmOutput);
    initTimingMeasurements();
    __atomic_store_n(&SystemTimer::core1HeartbeatUs, (uint32_t)micros(), __ATOMIC_RELEASE);
    __atomic_store_n(&SystemTimer::is_running, true, __ATOMIC_RELEASE);
}

namespace {
bool validAttitude(const FlightData& d) {
    return d.estimatorValid && d.sensorHealth == SensorHealth::Ok &&
           d.estimatorHealth == SensorHealth::Ok &&
           std::isfinite(d.roll) && std::isfinite(d.pitch) &&
           std::isfinite(d.gyroX) && std::isfinite(d.gyroY) && std::isfinite(d.gyroZ);
}

void runControlStep() {
    static bool stabilizing = false;
    static bool lastGuidance = false;
    static uint32_t previousSample = 0;
    static uint32_t sampleArmSequence = 0;
    static ControlCorrections corrections = {};
    // Capture the output generation before checking arm state. A frame
    // already being mixed when disarm arrives must stay invalid forever.
    pwmOutput.beginFrame();
    const bool armed = flightManager.isArmed();
    uint8_t surface;
    uint16_t pulseUs;
    bool test = false;
    if (servoTest.active()) {
        const bool blocked = armed || !controlLoop.outputsReady() || !timingMonitor.checkBudgets();
        test = servoTest.sample(micros(), blocked, surface, pulseUs);
    }
    if (!armed) {
        if (stabilizing) controlLoop.resetControllers();
        stabilizing = false;
        if (test) controlLoop.writeServoTestOutputs(surface, pulseUs);
        else controlLoop.writeSafeOutputs();
        return;
    }

    FlightControlTask::beginTiming(SystemTimer::PHASE_CONSUME);
    FlightData data = {};
    const bool hasData = flightManager.consumeLatest(data);
    FlightControlTask::endTiming(SystemTimer::PHASE_CONSUME);
    const uint32_t now = micros();
    const bool validImu = validAttitude(data) && (uint32_t)(now - data.timestamp) < SENSOR_STALE_TIMEOUT_US;
    if (!hasData || !data.armed || data.failsafe || data.armSequence != flightManager.armSequence() ||
        (uint32_t)(now - data.publishedUs) >= SENSOR_STALE_TIMEOUT_US ||
        (!data.benchSession && !validImu)) {
        if (stabilizing) controlLoop.resetControllers();
        stabilizing = false;
        controlLoop.writeSafeOutputs();
        return;
    }

    const bool useStabilization = data.controlMode == ControlMode::Stabilize && validImu;
    // A complete disarm/rearm can fit between two control steps. Never
    // carry a held correction or PID history across that boundary.
    if (useStabilization && sampleArmSequence != data.armSequence) {
        if (stabilizing) controlLoop.resetControllers();
        stabilizing = false;
        corrections = {};
        // An armed sequence is always odd. Zero means no previous PID sample.
        if (sampleArmSequence != 0 && previousSample == data.timestamp) {
            controlLoop.writeSafeOutputs();
            return;
        }
    }

    // Recompute on takeover, including when the IMU timestamp is unchanged.
    if (lastGuidance != data.guidanceActive) {
        controlLoop.resetControllers();
        corrections = {};
        stabilizing = false;
        lastGuidance = data.guidanceActive;
    }
    FlightControlTask::beginTiming(SystemTimer::PHASE_PID);
    if (useStabilization) {
        // The controller runs at 500 Hz but the sensor task publishes at
        // 200 Hz. Differentiate only fresh samples and hold between samples.
        if (!stabilizing || previousSample != data.timestamp) {
            const uint32_t elapsed = data.timestamp - previousSample;
            if (!stabilizing || elapsed >= SENSOR_STALE_TIMEOUT_US) {
                controlLoop.resetControllers();
                stabilizing = false;
            }
            const float dt = stabilizing ? elapsed * 1.0e-6f : 0.005f;
            corrections = controlLoop.computeCorrections(data, dt);
            previousSample = data.timestamp;
            sampleArmSequence = data.armSequence;
            stabilizing = true;
        }
    } else {
        if (stabilizing) controlLoop.resetControllers();
        stabilizing = false;
        corrections = {};
    }
    FlightControlTask::endTiming(SystemTimer::PHASE_PID);

    FlightControlTask::beginTiming(SystemTimer::PHASE_MIXER);
    if (data.armSequence == flightManager.armSequence()) controlLoop.mixAndWrite(data, corrections);
    else controlLoop.writeSafeOutputs();
    FlightControlTask::endTiming(SystemTimer::PHASE_MIXER);
}
}

void FlightControlTask::runIteration() {
    if (__atomic_exchange_n(&timingWindowResetRequested, false, __ATOMIC_ACQ_REL)) {
        timingMonitor.resetWindow();
    }
    applyPendingControlSettings();
    __atomic_store_n(&SystemTimer::core1HeartbeatUs, (uint32_t)micros(), __ATOMIC_RELEASE);
    beginTiming(SystemTimer::PHASE_TOTAL);
    runControlStep();
    endTiming(SystemTimer::PHASE_TOTAL);
}

void FlightControlTask::run() {
    constexpr TickType_t loopPeriodTicks = pdMS_TO_TICKS(SystemTimer::LOOP_TIME_US / 1000);
    static_assert(loopPeriodTicks > 0, "FreeRTOS tick rate too low for control loop");
    TickType_t nextWake = xTaskGetTickCount();

    while (true) {
        runIteration();
        // Skip missed releases after flash writes instead of spinning to catch up.
        const TickType_t now = xTaskGetTickCount();
        if ((TickType_t)(now - nextWake) >= loopPeriodTicks) nextWake = now;
        vTaskDelayUntil(&nextWake, loopPeriodTicks);
    }
}
