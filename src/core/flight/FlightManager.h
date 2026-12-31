#ifndef FLIGHT_MANAGER_H
#define FLIGHT_MANAGER_H

#include <Arduino.h>
#include "../../drivers/IDrivers.h"
#include "../data/SystemBlackboard.h"
#include "../events/SystemEventBus.h"
#include "../rc/RCPipeline.h"
#include "../sensors/SensorPipeline.h"
#include "../safety/FailsafeManager.h"
#include "StatePublisher.h"
#include "../control/ControlPipeline.h"

#include "../safety/ArmDefs.h"

class FlightManager {
  public:
    void init();
    // Initialize FlightManager with concrete drivers (dependency injection)
    void init(IImuDriver* imuDrv, IRxDriver* rxDrv);
    void attachSensorDriver(IImuDriver* imuDrv);
    void attachRcDriver(IRxDriver* rxDrv);
    void update();
    void updateSensors();
    void updateRc();
    void publishState();

    float getRoll();
    float getPitch();
    float getYaw();
    float getGyroX();
    float getGyroY();
    float getGyroZ();
    uint16_t getAileron();
    uint16_t getElevator();
    uint16_t getThrottle();
    uint16_t getRudder();
    // Odd generations are armed. Every edge invalidates previous snapshots,
    // even if a disarm and rearm both arrive in a single USB transaction.
    uint32_t armSequence() const { return __atomic_load_n(&_armSequence, __ATOMIC_ACQUIRE); }
    bool isArmed() const { return (armSequence() & 1u) != 0; }
    using DisarmHandler = void (*)();
    void setDisarmHandler(DisarmHandler handler) {
        __atomic_store_n(&_disarmHandler, handler, __ATOMIC_RELEASE);
    }
    using ArmRefreshHandler = void (*)();
    // Registered during startup. Refresh physical jumper and fault inputs
    // at the command boundary, never while processing a disarm.
    void setArmRefreshHandler(ArmRefreshHandler handler) { _armRefresh = handler; }
    bool requestArmFromMavlink(bool arm, bool force, char* reason, size_t reasonLen);
    void setPreflightArmAllowed(bool allowed);
    void setBenchForceArmAllowed(bool allowed);
    void setRcRequired(bool required);
    void setSystemFaults(bool timingExceeded, bool batteryCritical, bool actuatorFault,
                         bool watchdogFault = false);
    uint16_t latestFailsafeReasons() const {
        return __atomic_load_n(&_latestFailsafeReasonsShared, __ATOMIC_ACQUIRE);
    }

    void setRCOverride(uint16_t aileron, uint16_t elevator, uint16_t throttle, uint16_t rudder);
    void clearRCOverride();
    void applyRcMapping(const RcMapping& mapping);
    void setDefaultControlMode(ControlMode mode);

    // Consumer: called by the single consumer (Core 1) to consume pending samples
    bool consumeLatest();
    bool consumeLatest(FlightData& out);

    // Peek latest without consuming — safe for telemetry (secondary reader)
    bool peekLatest(FlightData& out) const;
    using GuidanceHandler = void (*)(FlightData&, const RcInputState&);
    void setGuidanceHandler(GuidanceHandler fn) { _guidanceHandler = fn; }

  private:
    RCPipeline _rcPipeline;
    SensorPipeline _sensorPipeline;
    VehicleState _vehicleState = {};
    GuidanceHandler _guidanceHandler = nullptr;
    RcInputState _rcState = {};

    // Core 1 cache; source is the typed lock-free blackboard topic.
    FlightData _latest = {};

    StatePublisher _statePublisher;
    ControlPipeline _controlPipeline;
    FailsafeManager _failsafeManager;
    ArmRefreshHandler _armRefresh = nullptr;
    uint32_t _preflightMsShared = 0;
    enum class Gate : uint8_t { Unknown, Blocked, Allowed };
    // The scalar atomic builtins need an integral backing type
    // for Clang compatibility. Keep the typed Gate at the API boundary.
    uint8_t _preflightShared = static_cast<uint8_t>(Gate::Unknown);
    Gate preflightGate() const;
    uint8_t _benchForceArmAuthorizedShared = 0;
    uint8_t _benchForceArmSessionShared = 0;
    uint8_t _rcRequiredShared = 1;
    // All hardware fault bits from a single evaluation become visible together.
    uint16_t _systemFaultsShared = FailsafeNone;
    uint32_t _armSequence = 0;
    DisarmHandler _disarmHandler = nullptr;
    void syncArmState();
    uint16_t _latestFailsafeReasonsShared = FailsafeNone;
    SensorHealth _lastPublishedSensorHealth = SensorHealth::Invalid;

    FailsafeDecision evaluateFailsafe(const VehicleState& vehicle,
                                      const RcInputState& rc,
                                      bool applyBenchPolicy,
                                      FlightData& data) const;
    FlightData readLatestSnapshot() const { return _latest; }
    
};

extern FlightManager flightManager;

#endif
