#ifndef FLIGHT_MODE_CONTROLLER_H
#define FLIGHT_MODE_CONTROLLER_H

#include <Arduino.h>
#include "../safety/ArmDefs.h"
#include "../safety/FailsafeManager.h"

enum class FlightState : uint8_t {
    Boot = 0,
    Standby,
    PreflightBlocked,
    ReadyToArm,
    ArmedManual,
    Failsafe,
    Safe
};

class FlightModeController {
  public:
    void init();
    void update(uint16_t throttle, uint16_t rudder);
    void update(uint16_t throttle, uint16_t rudder, bool failsafe);
    void update(uint16_t throttle, uint16_t rudder, bool failsafe, bool preflightOk);
    void update(uint16_t throttle, uint16_t rudder, bool failsafe,
                bool preflightOk, bool rcGesturesEnabled, uint32_t sampleMs = millis());
    bool requestArm(bool preflightOk, bool failsafe, uint16_t throttle, const char** reason);
    bool forceArm(bool benchAuthorized, const FailsafeDecision& decision, const char** reason);
    bool requestDisarm(bool force, uint16_t throttle, const char** reason);
    bool isArmed() const { return _state == FlightState::ArmedManual; }
    bool isFailsafe() const { return _state == FlightState::Failsafe; }
    FlightState state() const { return _state; }
    const char* transitionReason() const { return _transitionReason; }

  private:
    FlightState _state = FlightState::Boot;
    const char* _transitionReason = "boot";
    uint32_t _armHoldStart    = 0;
    uint32_t _disarmHoldStart = 0;
    uint32_t _lastRcSampleMs = UINT32_MAX;
    bool _armGestureReady = false;

    void transitionTo(FlightState state, const char* reason);
};

#endif
