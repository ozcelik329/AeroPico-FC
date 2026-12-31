#include "FlightManager.h"
#include <stdarg.h>

namespace {
void copyReason(char* out, size_t outLen, const char* text) {
    if (!out || outLen == 0) return;
    snprintf(out, outLen, "%s", text ? text : "");
}

void formatReason(char* out, size_t outLen, const char* format, ...) {
    if (!out || outLen == 0) return;
    va_list args;
    va_start(args, format);
    vsnprintf(out, outLen, format, args);
    va_end(args);
}
}

void FlightManager::syncArmState() {
    if (isArmed() != _controlPipeline.isArmed()) {
        const uint32_t sequence = __atomic_add_fetch(&_armSequence, 1U, __ATOMIC_RELEASE);
        if ((sequence & 1u) == 0) {
            const auto onDisarm = __atomic_load_n(&_disarmHandler, __ATOMIC_ACQUIRE);
            if (onDisarm) onDisarm();
        }
    }
}

void FlightManager::init() {
    init(nullptr, nullptr);
}

void FlightManager::init(IImuDriver* imuDrv, IRxDriver* rxDrv) {
    __atomic_store_n(&_preflightShared, static_cast<uint8_t>(Gate::Unknown), __ATOMIC_RELEASE);
    __atomic_store_n(&_benchForceArmAuthorizedShared, 0, __ATOMIC_RELEASE);
    _sensorPipeline.init(imuDrv);
    _rcPipeline.init(rxDrv);
    _controlPipeline.init();
    _failsafeManager.init();
    _vehicleState = _sensorPipeline.getState();
    _rcState = _rcPipeline.getState();
    syncArmState();
    __atomic_store_n(&_benchForceArmSessionShared, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&_latestFailsafeReasonsShared, FailsafeNone, __ATOMIC_RELEASE);
}

void FlightManager::attachSensorDriver(IImuDriver* imuDrv) {
    _sensorPipeline.attachImu(imuDrv);
    _vehicleState = _sensorPipeline.getState();
}

void FlightManager::attachRcDriver(IRxDriver* rxDrv) {
    _rcPipeline.init(rxDrv);
    _rcState = _rcPipeline.getState();
}

void FlightManager::update() {
    updateSensors();
    updateRc();
    publishState();
}

void FlightManager::updateSensors() {
    _vehicleState = _sensorPipeline.update();
    systemBlackboard.vehicle.publish(_vehicleState);
    systemBlackboard.sensor.publish(_statePublisher.buildSensorState(_vehicleState));
    if (_vehicleState.sensorHealth != _lastPublishedSensorHealth) {
        _lastPublishedSensorHealth = _vehicleState.sensorHealth;
        if (_vehicleState.sensorHealth != SensorHealth::Ok &&
            _vehicleState.sensorHealth != SensorHealth::WarmingUp) {
            systemEventBus.publish({
                SystemEventType::SensorFault,
                _vehicleState.timestampUs,
                (uint32_t)_vehicleState.sensorHealth
            });
        }
    }
}

void FlightManager::updateRc() {
    const bool previousFailsafe = _rcState.failsafe;
    _rcState = _rcPipeline.update();
    systemBlackboard.rc.publish(_rcState);
    if (previousFailsafe != _rcState.failsafe &&
        __atomic_load_n(&_rcRequiredShared, __ATOMIC_ACQUIRE)) {
        systemEventBus.publish({
            _rcState.failsafe ? SystemEventType::RcLost : SystemEventType::RcRecovered,
            _vehicleState.timestampUs,
            0
        });
    }
}

void FlightManager::publishState() {
    const bool benchAuthorized =
        __atomic_load_n(&_benchForceArmAuthorizedShared, __ATOMIC_ACQUIRE) != 0;
    bool benchSession =
        __atomic_load_n(&_benchForceArmSessionShared, __ATOMIC_ACQUIRE) != 0;
    if (!benchAuthorized && benchSession) {
        _controlPipeline.requestDisarm(true, PWM_MIN, nullptr);
        benchSession = false;
        __atomic_store_n(&_benchForceArmSessionShared, 0, __ATOMIC_RELEASE);
    }

    FlightData data = {};
    const FailsafeDecision failsafe = evaluateFailsafe(_vehicleState, _rcState, benchSession, data);
    __atomic_store_n(&_latestFailsafeReasonsShared, failsafe.reasons, __ATOMIC_RELEASE);
    if (benchSession && failsafe.active) {
        __atomic_store_n(&_benchForceArmSessionShared, 0, __ATOMIC_RELEASE);
    }
    const bool rcRequired = __atomic_load_n(&_rcRequiredShared, __ATOMIC_ACQUIRE) != 0;
    if (benchSession || !rcRequired || _rcState.overrideActive || failsafe.active) {
        data.throttle = PWM_MIN;
    }

    if (!rcRequired || (benchSession && (failsafe.observedReasons & FailsafeRcLoss))) {
        data.aileron = data.elevator = data.rudder = PWM_NEUTRAL;
        data.controlMode = ControlMode::Manual;
    }

    ControlPipelineInput controlInput;
    controlInput.rc = _rcState;
    if (!rcRequired || _rcState.failsafe) {
        controlInput.rc.aileron = controlInput.rc.elevator = controlInput.rc.rudder = PWM_NEUTRAL;
        controlInput.rc.throttle = PWM_MIN;
        controlInput.rc.controlMode = ControlMode::Manual;
    }
    controlInput.vehicle = _vehicleState;
    controlInput.failsafe = failsafe.active;
    const Gate gate = preflightGate();
    controlInput.preflightArmAllowed = rcRequired && gate == Gate::Allowed;
    controlInput.rcGesturesEnabled = rcRequired && !_rcState.failsafe && !_rcState.overrideActive &&
                                     !_rcPipeline.overrideActive() &&
                                     (uint32_t)(millis() - _rcState.timestampMs) < FAILSAFE_TIMEOUT_MS;
    const bool wasArmed = _controlPipeline.isArmed();
    const bool wasFailsafe = _controlPipeline.isFailsafe();
    const FlightState previousState = _controlPipeline.flightState();
    _controlPipeline.update(controlInput);
    const FlightState currentState = _controlPipeline.flightState();
    if (wasArmed && !_controlPipeline.isArmed()) {
        __atomic_store_n(&_benchForceArmSessionShared, 0u, __ATOMIC_RELEASE);
    }
    syncArmState();
    if (wasArmed != _controlPipeline.isArmed()) {
        systemEventBus.publish({SystemEventType::ArmStateChanged, data.timestamp,
                                _controlPipeline.isArmed() ? 1u : 0u});
    }
    if (wasFailsafe != _controlPipeline.isFailsafe()) {
        systemEventBus.publish({
            _controlPipeline.isFailsafe() ? SystemEventType::FailsafeEntered
                                          : SystemEventType::FailsafeCleared,
            data.timestamp,
            (uint32_t)(_controlPipeline.isFailsafe() ? failsafe.reasons : (uint16_t)FailsafeNone)
        });
    }
    if (previousState != FlightState::PreflightBlocked &&
        currentState == FlightState::PreflightBlocked) {
        const uint16_t reason = !rcRequired ? ArmRcDisabled :
            (gate == Gate::Unknown ? ArmPreflightStale : ArmPreflightFailed);
        systemEventBus.publish({SystemEventType::ArmDenied, data.timestamp, reason});
    }

    data.armed = _controlPipeline.isArmed();
    data.benchSession = data.armed && benchSession;
    data.armSequence = armSequence();
    if (_guidanceHandler) _guidanceHandler(data, _rcState);
    data.publishedUs = micros();
    systemBlackboard.telemetry.publish(data);
}

bool FlightManager::consumeLatest() {
    return systemBlackboard.telemetry.read(_latest);
}

bool FlightManager::consumeLatest(FlightData& out) {
    if (!consumeLatest() &&
        (!_latest.armed || !isArmed() || (uint32_t)(micros() - _latest.publishedUs) >= SENSOR_STALE_TIMEOUT_US)) {
        return false;
    }
    out = _latest;
    return true;
}

bool FlightManager::peekLatest(FlightData& out) const {
    return systemBlackboard.telemetry.read(out);
}

float    FlightManager::getRoll()     { return readLatestSnapshot().roll; }
float    FlightManager::getPitch()    { return readLatestSnapshot().pitch; }
float    FlightManager::getYaw()      { return readLatestSnapshot().yaw; }
float    FlightManager::getGyroX()    { return readLatestSnapshot().gyroX; }
float    FlightManager::getGyroY()    { return readLatestSnapshot().gyroY; }
float    FlightManager::getGyroZ()    { return readLatestSnapshot().gyroZ; }
uint16_t FlightManager::getAileron()  { return readLatestSnapshot().aileron; }
uint16_t FlightManager::getElevator() { return readLatestSnapshot().elevator; }
uint16_t FlightManager::getThrottle() { return readLatestSnapshot().throttle; }
uint16_t FlightManager::getRudder()   { return readLatestSnapshot().rudder; }

void FlightManager::setRCOverride(uint16_t aileron, uint16_t elevator, uint16_t throttle, uint16_t rudder) {
    if (!isArmed()) _rcPipeline.setOverride(aileron, elevator, throttle, rudder);
}

void FlightManager::clearRCOverride() {
    _rcPipeline.clearOverride();
}

void FlightManager::applyRcMapping(const RcMapping& mapping) {
    _rcPipeline.applyMapping(mapping);
}

void FlightManager::setDefaultControlMode(ControlMode mode) {
    _rcPipeline.setDefaultControlMode(mode);
}

void FlightManager::setPreflightArmAllowed(bool allowed) {
    // Never extend a previous permission while installing a denial.
    __atomic_store_n(&_preflightShared, static_cast<uint8_t>(Gate::Unknown), __ATOMIC_RELEASE);
    __atomic_store_n(&_preflightMsShared, (uint32_t)millis(), __ATOMIC_RELAXED);
    __atomic_store_n(&_preflightShared, static_cast<uint8_t>(allowed ? Gate::Allowed : Gate::Blocked), __ATOMIC_RELEASE);
}

FlightManager::Gate FlightManager::preflightGate() const {
    const Gate gate = static_cast<Gate>(__atomic_load_n(&_preflightShared, __ATOMIC_ACQUIRE));
    const uint32_t timestamp = __atomic_load_n(&_preflightMsShared, __ATOMIC_RELAXED);
    return (uint32_t)(millis() - timestamp) < ARM_PREFLIGHT_MAX_AGE_MS ? gate : Gate::Unknown;
}

void FlightManager::setBenchForceArmAllowed(bool allowed) {
    __atomic_store_n(&_benchForceArmAuthorizedShared, allowed ? 1u : 0u, __ATOMIC_RELEASE);
    if (!allowed && __atomic_load_n(&_benchForceArmSessionShared, __ATOMIC_ACQUIRE)) {
        _controlPipeline.requestDisarm(true, PWM_MIN, nullptr);
        syncArmState();
        __atomic_store_n(&_benchForceArmSessionShared, 0, __ATOMIC_RELEASE);
    }
}

void FlightManager::setRcRequired(bool required) {
    if (__atomic_exchange_n(&_rcRequiredShared, required ? 1u : 0u, __ATOMIC_ACQ_REL) ==
        (required ? 1u : 0u)) return;
    // A setup change cannot resurrect the old permission or an armed session.
    setPreflightArmAllowed(false);
    if (isArmed()) {
        _controlPipeline.requestDisarm(true, PWM_MIN, nullptr);
        __atomic_store_n(&_benchForceArmSessionShared, 0, __ATOMIC_RELEASE);
        syncArmState();
    }
}

bool FlightManager::requestArmFromMavlink(bool arm, bool force, char* reason, size_t reasonLen) {
    const uint32_t beforeRefresh = armSequence();
    if (arm && _armRefresh) _armRefresh();
    const char* controllerReason = "";
    bool accepted = false;
    // An in-progress producer copy is never a substitute for a committed sample.
    VehicleState vehicle = {};
    RcInputState rc = {};
    const bool haveVehicle = systemBlackboard.vehicle.read(vehicle);
    const bool haveRc = systemBlackboard.rc.read(rc);
    if (!haveRc) rc.failsafe = true;
    const bool rcRequired = __atomic_load_n(&_rcRequiredShared, __ATOMIC_ACQUIRE) != 0;
    const bool benchAuthorized =
        __atomic_load_n(&_benchForceArmAuthorizedShared, __ATOMIC_ACQUIRE) != 0;
    const bool benchSession = __atomic_load_n(&_benchForceArmSessionShared, __ATOMIC_ACQUIRE) != 0;
    // A refresh that canceled a jumper session must not also re-arm it
    // in normal mode in the very same request.
    const bool switchSession = arm && (beforeRefresh != armSequence() ||
        (isArmed() && force != benchSession));
    const uint16_t throttle = rcRequired && !benchSession ? rc.throttle : PWM_MIN;
    FlightData data = {};
    const bool benchPolicy = benchAuthorized && (isArmed() ? benchSession : arm && force);
    const FailsafeDecision decision = evaluateFailsafe(vehicle, rc, benchPolicy, data);
    __atomic_store_n(&_latestFailsafeReasonsShared, decision.reasons, __ATOMIC_RELEASE);

    uint16_t mask = decision.reasons;
    if (arm) {
        const Gate gate = preflightGate();
        const bool staleData = !haveVehicle || !haveRc ||
            data.sensorAgeUs >= SENSOR_STALE_TIMEOUT_US ||
            (uint32_t)(millis() - rc.timestampMs) >= FAILSAFE_TIMEOUT_MS;
        const char* denial = nullptr;
        if (switchSession) {
            mask |= ArmDisarmFirst;
            denial = "DISARM_FIRST";
        } else if (force && !benchAuthorized) {
            mask |= ArmJumperRequired;
            denial = "BENCH_JUMPER";
        } else if (!force && !rcRequired) {
            mask |= ArmRcDisabled;
            denial = "RC_DISABLED";
        } else if (!force && staleData) {
            mask |= ArmStaleData;
            denial = "STALE_DATA";
        } else if (!force && (rc.overrideActive || _rcPipeline.overrideActive())) {
            mask |= ArmRcOverride;
            denial = "RC_OVERRIDE";
        } else if (decision.active) {
            denial = decision.reason;
        } else if (gate == Gate::Unknown) {
            // Force Arm may bypass a known sensor failure, never missing
            // information about whether the preflight task is still running.
            mask |= ArmPreflightStale;
            denial = "PREFLIGHT_STALE";
        } else if (force) {
            accepted = _controlPipeline.forceArm(benchAuthorized, decision, &controllerReason);
            if (accepted) {
                __atomic_store_n(&_benchForceArmSessionShared, 1u, __ATOMIC_RELEASE);
                copyReason(reason, reasonLen, "ARMED BENCH_FORCE");
            }
        } else {
            accepted = _controlPipeline.requestArm(
                gate == Gate::Allowed, decision.active, throttle, &controllerReason);
            if (accepted) {
                copyReason(reason, reasonLen, "ARMED NORMAL");
            } else if (gate != Gate::Allowed) {
                mask |= ArmPreflightFailed;
                denial = "PREFLIGHT";
            } else {
                mask |= ArmThrottleHigh;
                denial = "THROTTLE_HIGH";
            }
        }
        if (!accepted) {
            formatReason(reason, reasonLen, "ARM_DENIED %s MASK=0x%04X",
                         denial ? denial : "CONTROLLER", (unsigned)mask);
        }
    } else {
        accepted = _controlPipeline.requestDisarm(force, throttle, &controllerReason);
        if (accepted) {
            __atomic_store_n(&_benchForceArmSessionShared, 0u, __ATOMIC_RELEASE);
            copyReason(reason, reasonLen, "DISARMED");
        } else {
            formatReason(reason, reasonLen, "DISARM_DENIED %s", controllerReason);
        }
    }

    syncArmState();
    systemEventBus.publish({
        accepted ? SystemEventType::ArmStateChanged : SystemEventType::ArmDenied,
        vehicle.timestampUs,
        accepted ? (_controlPipeline.isArmed() ? 1u : 0u) : mask
    });
    return accepted;
}

void FlightManager::setSystemFaults(bool timingExceeded, bool batteryCritical,
                                    bool actuatorFault, bool watchdogFault) {
    uint16_t faults = FailsafeNone;
    if (timingExceeded) faults |= FailsafeTiming;
    if (batteryCritical) faults |= FailsafeBatteryCritical;
    if (actuatorFault) faults |= FailsafeActuator;
    if (watchdogFault) faults |= FailsafeWatchdog;
    __atomic_store_n(&_systemFaultsShared, faults, __ATOMIC_RELEASE);
}

FailsafeDecision FlightManager::evaluateFailsafe(const VehicleState& vehicle,
                                                 const RcInputState& rc,
                                                 bool applyBenchPolicy,
                                                 FlightData& data) const {
    // Capture the hardware and vehicle inputs once for both the decision
    // and telemetry. Re-publishing a cached healthy sample must age it.
    data = _statePublisher.buildFlightData(vehicle, rc, {});
    const uint32_t now = micros();
    const uint32_t age = now - vehicle.timestampUs;
    if (age > data.sensorAgeUs) data.sensorAgeUs = age;
    if (data.sensorHealth == SensorHealth::Ok && data.sensorAgeUs >= SENSOR_STALE_TIMEOUT_US)
        data.sensorHealth = SensorHealth::Stale;
    data.failsafe = rc.failsafe;
    const uint16_t faults = __atomic_load_n(&_systemFaultsShared, __ATOMIC_ACQUIRE);
    data.timingExceeded = (faults & FailsafeTiming) != 0;
    data.batteryCritical = (faults & FailsafeBatteryCritical) != 0;
    data.actuatorFault = (faults & FailsafeActuator) != 0;

    FailsafePolicy policy;
    policy.rcRequired = __atomic_load_n(&_rcRequiredShared, __ATOMIC_ACQUIRE) != 0;
    policy.bypassMask = applyBenchPolicy ? FAILSAFE_BENCH_BYPASS_MASK : (uint16_t)FailsafeNone;
    FailsafeDecision decision = _failsafeManager.evaluate(data, policy, (faults & FailsafeWatchdog) != 0);
    decision.timestampUs = now;
    data.failsafe = decision.active;
    return decision;
}
